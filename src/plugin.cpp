// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
// Qt may consume its own arguments. Inspect the actual process command line.
static bool orsWindowsPlainLaunch() {
    int argc=0;
    auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!argv)return false;
    const bool plain=argc==1 && argv[0] && argv[0][0];
    LocalFree(argv);
    return plain;
}
#endif
#include <obs-module.h>
#include <obs-frontend-api.h>
#include <QWidget>
#include <QMainWindow>
#include <QStackedWidget>
#include <QToolBar>
#include <QMenuBar>
#include <QStatusBar>
#include <QDockWidget>
#include <QColorDialog>
#include <QTransform>
#include <QPolygonF>
#include <QToolButton>
#include <QMenu>
#include <QStyle>
#include <QFontComboBox>
#include <QIcon>
#include "transform_math.hpp"
#include "scene_follow.hpp"
#include "preview_refresh.hpp"
#include "reconnect_policy.hpp"
#include <QDialog>
#include <QInputDialog>
#include <QPlainTextEdit>
#include <QDoubleSpinBox>
#include <QProgressBar>
#include <QSlider>
#include <QScrollArea>
#include <QMouseEvent>
#include <QShortcut>
#include <QKeySequence>
#include <QKeySequenceEdit>
#include <QSet>
#include <cmath>
#include <QDialogButtonBox>
#include <QCheckBox>
#include <QListWidget>
#include <QSignalBlocker>
#include <QJsonArray>
#include <QStringList>
#include <QAction>
#include <QList>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QComboBox>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QTabWidget>
#include <QTimer>
#include <QTcpSocket>
#include <QCryptographicHash>
#include <QRandomGenerator>
#include <QJsonDocument>
#include <QJsonObject>
#include <QImage>
#include <QPainter>
#include <QUrl>
#include <QSettings>
#include <QElapsedTimer>
#include <QHash>
#include <QPointer>
#include <QPaintEvent>
#include <QMessageBox>
#include <QUuid>
#include <functional>
#include <memory>
#include <QLineF>
#include <algorithm>
#include <cstdint>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QTemporaryDir>
#include <QFileDialog>
#include <QRegularExpression>
#include <QGridLayout>
#include <QPixmap>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QVersionNumber>
#include <QSizePolicy>
#include <QTextCursor>
#include <QUrlQuery>
#include <QDesktopServices>
#include <QColor>
#include "release_version.hpp"
#include "release_assets.hpp"
#include "github_update_source.hpp"
#include <QTextBrowser>
#include <QTextDocument>
#include <QSysInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QProcess>
#include <QCoreApplication>

// Release notes are untrusted content: never load their embedded resources.
class UpdateNotesDocument : public QTextDocument {
public:
    explicit UpdateNotesDocument(QObject *parent) : QTextDocument(parent) {}
protected:
    QVariant loadResource(int,const QUrl &) override { return {}; }
};
class UpdateNotesBrowser : public QTextBrowser {
public:
    UpdateNotesBrowser() { setDocument(new UpdateNotesDocument(this)); }
protected:
    QVariant loadResource(int,const QUrl &) override { return {}; }
};

OBS_DECLARE_MODULE()
MODULE_EXPORT const char *obs_module_description(void) { return "Remote OBS controls, scene management and WebSocket scene preview"; }

// Minimal RFC 6455 client for trusted LAN ws:// connections. No TLS support.
class Wire : public QObject {
public:
    QTcpSocket socket;
    std::function<void(QJsonObject)> message;
    std::function<void(QString,bool)> closed;
    QString closeReason;
    bool permanentFailure=false;
    QByteArray buffer, key, fragments;
    QString host;
    quint16 port = 4455;
    bool upgraded = false, fragmented = false;
    explicit Wire(QObject *p) : QObject(p) {
        connect(&socket, &QTcpSocket::connected, this, [this] {
            QByteArray random(16, '\0');
            for (auto &c : random) c = char(QRandomGenerator::global()->generate() & 255);
            key = random.toBase64();
            QByteArray h = host.toUtf8();
            if (h.contains(':')) h = '[' + h + ']';
            socket.write("GET / HTTP/1.1\r\nHost: " + h + ':' + QByteArray::number(port) +
                "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + key +
                "\r\nSec-WebSocket-Version: 13\r\n\r\n");
        });
        connect(&socket, &QTcpSocket::readyRead, this, [this] { read(); });
        connect(&socket, &QTcpSocket::disconnected, this, [this] {
            upgraded = fragmented = false; buffer.clear(); fragments.clear(); notifyClosed();
        });
        connect(&socket, &QTcpSocket::errorOccurred, this, [this](auto) {
            if(closeReason.isEmpty())closeReason=socket.errorString();
            if (socket.state() == QAbstractSocket::UnconnectedState) notifyClosed();
        });
    }
    void open(const QString &h, quint16 p) {
        buffer.clear(); fragments.clear(); upgraded = fragmented = false;
        closeReason.clear(); permanentFailure=false;
        host = h; port = p; socket.connectToHost(h, p);
    }
    void abort() { socket.abort(); }
    void frame(quint8 op, const QByteArray &data) {
        if (!upgraded || socket.state() != QAbstractSocket::ConnectedState) return;
        QByteArray b; b.append(char(0x80 | op)); quint64 n = quint64(data.size());
        if (n < 126) b.append(char(0x80 | n));
        else if (n <= 65535) { b.append(char(0xfe)); b.append(char(n >> 8)); b.append(char(n)); }
        else { b.append(char(0xff)); for (int i=7;i>=0;--i) b.append(char(n >> (8*i))); }
        quint32 mask = QRandomGenerator::global()->generate();
        char m[4]; for(int i=0;i<4;++i) { m[i]=char(mask >> (8*i)); b.append(m[i]); }
        for(qsizetype i=0;i<data.size();++i) b.append(char(data[i] ^ m[i%4]));
        socket.write(b);
    }
    void send(const QJsonObject &o) { frame(1, QJsonDocument(o).toJson(QJsonDocument::Compact)); }
    void notifyClosed(){if(closed)closed(closeReason.isEmpty()?QString("Remote connection closed"):closeReason,permanentFailure);}
    void fail(const QString &s) { closeReason=s; permanentFailure=true; socket.abort(); notifyClosed(); }
    void deliver(const QByteArray &bytes) {
        QJsonParseError e; auto doc=QJsonDocument::fromJson(bytes,&e);
        if(e.error != QJsonParseError::NoError || !doc.isObject()) { fail("Invalid WebSocket JSON"); return; }
        if(message) message(doc.object());
    }
    void read() {
        buffer += socket.readAll();
        if(buffer.size() > 16*1024*1024) { fail("WebSocket receive limit exceeded"); return; }
        if(!upgraded) {
            qsizetype end=buffer.indexOf("\r\n\r\n");
            if(end<0) { if(buffer.size()>16384) fail("Invalid handshake"); return; }
            auto headers=buffer.left(end).split('\n'); buffer.remove(0,end+4);
            QByteArray accept=QCryptographicHash::hash(key+"258EAFA5-E914-47DA-95CA-C5AB0DC85B11",QCryptographicHash::Sha1).toBase64();
            bool valid=false;
            for(auto line: headers) { auto idx=line.indexOf(':'); if(idx>0 && line.left(idx).trimmed().toLower()=="sec-websocket-accept" && line.mid(idx+1).trimmed()==accept) valid=true; }
            if(headers.isEmpty() || !headers.first().startsWith("HTTP/1.1 101 ") || !valid) { fail("WebSocket handshake rejected"); return; }
            upgraded=true;
        }
        while(upgraded && buffer.size()>=2) {
            quint8 a=quint8(buffer[0]), b=quint8(buffer[1]); bool fin=a&128; quint8 op=a&15;
            if((a&0x70)||(b&128)) { fail("Unsupported WebSocket frame"); return; }
            quint64 len=b&127; qsizetype pos=2;
            if(len==126 || len==127) { int count=len==126?2:8; if(buffer.size()<2+count) return; len=0; for(int i=0;i<count;++i) len=(len<<8)|quint8(buffer[2+i]); pos+=count; }
            if(len>8*1024*1024 || (op>=8 && (!fin || len>125))) { fail("Invalid WebSocket frame size"); return; }
            if(quint64(buffer.size()-pos)<len) return;
            auto payload=buffer.mid(pos,qsizetype(len)); buffer.remove(0,pos+qsizetype(len));
            if(op==8) {
                if(payload.size()==1){fail("Invalid WebSocket close frame");return;}
                if(payload.size()>=2){
                    unsigned code=(unsigned(quint8(payload[0]))<<8)|unsigned(quint8(payload[1]));
                    permanentFailure=remote_connection::permanentCloseCode(code);
                    if(code==4009)closeReason="Authentication failed — check the remote OBS password";
                    else if(code==4010)closeReason="Unsupported remote OBS WebSocket protocol";
                    else if(code==4011)closeReason="Remote OBS invalidated this session";
                    else closeReason=QString("Remote WebSocket closed (%1)").arg(code);
                }
                frame(8,payload); socket.disconnectFromHost(); return;
            }
            if(op==9) { frame(10,payload); continue; } if(op==10) continue;
            if(op==1 && !fragmented) { if(fin) deliver(payload); else { fragments=payload; fragmented=true; } }
            else if(op==0 && fragmented) { fragments+=payload; if(fragments.size()>8*1024*1024) { fail("Message too large"); return; } if(fin) { fragmented=false; auto all=fragments; fragments.clear(); deliver(all); } }
            else { fail("Unexpected WebSocket frame"); return; }
        }
    }
};

class Picture : public QWidget {
    QImage image; QPointF startPoint, currentPoint; bool dragging=false, alt=false; int handle=-1;
    QPolygonF outline; bool handles=false;
    QPointF screenPoint(QPointF n) const {auto r=imageRect();return {r.x()+n.x()*r.width(),r.y()+n.y()*r.height()};}
    QPolygonF screenOutline() const {QPolygonF out;for(auto p:outline)out<<screenPoint(p);return out;}
    QList<QPointF> points() const {auto p=screenOutline();if(p.size()!=4)return {};return {p[0],(p[0]+p[1])/2,p[1],(p[1]+p[2])/2,p[2],(p[2]+p[3])/2,p[3],(p[3]+p[0])/2};}
public:
    std::function<void(QPointF,int,bool)> edited;
    QRect imageRect() const {if(image.isNull())return {};QSize s=image.size().scaled(size(),Qt::KeepAspectRatio);QRect r(QPoint(0,0),s);r.moveCenter(rect().center());return r;}
    explicit Picture(QWidget *p=nullptr):QWidget(p) {setMinimumSize(240,135);setMouseTracking(true);}
    void setImage(const QImage &i) {image=i;if(i.isNull())dragging=false;update();}
    void setOutline(const QPolygonF &p,bool resize){if(outline!=p||handles!=resize){outline=p;handles=resize;dragging=false;update();}}
    void mousePressEvent(QMouseEvent *e) override {
        if(!edited||image.isNull()||e->button()!=Qt::LeftButton)return;
        auto poly=screenOutline();handle=-1;auto pts=points();if(handles)for(int i=0;i<pts.size();++i)if(QLineF(pts[i],e->position()).length()<=10){handle=i;break;}
        if(handle<0&&!poly.containsPoint(e->position(),Qt::OddEvenFill))return;
        alt=e->modifiers().testFlag(Qt::AltModifier);if(alt&&handle<0)return;dragging=true;startPoint=currentPoint=e->position();e->accept();
    }
    void mouseMoveEvent(QMouseEvent *e) override {if(dragging){currentPoint=e->position();update();e->accept();return;}if(!edited)return;auto pts=points();if(handles)for(auto p:pts)if(QLineF(p,e->position()).length()<=10){setCursor(Qt::CrossCursor);return;}setCursor(screenOutline().containsPoint(e->position(),Qt::OddEvenFill)?Qt::SizeAllCursor:Qt::ArrowCursor);}
    void mouseReleaseEvent(QMouseEvent *e) override {if(!dragging||e->button()!=Qt::LeftButton)return;dragging=false;auto r=imageRect();auto d=e->position()-startPoint;update();if(edited&&r.width()>0&&r.height()>0&&QLineF(QPointF(),d).length()>1)edited({d.x()/r.width(),d.y()/r.height()},handle,alt);e->accept();}
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);p.fillRect(rect(),Qt::black);if(image.isNull()){p.setPen(Qt::lightGray);p.drawText(rect(),Qt::AlignCenter,"No remote scene snapshot");return;}
        auto r=imageRect();p.setRenderHint(QPainter::SmoothPixmapTransform);p.drawImage(r,image);auto poly=screenOutline();if(poly.size()!=4)return;p.setRenderHint(QPainter::Antialiasing);p.setClipRect(r);p.setPen(QPen(QColor(255,65,65),2));p.setBrush(Qt::NoBrush);p.drawPolygon(poly);
        if(handles){p.setBrush(QColor(255,65,65));for(auto h:points())p.drawRect(QRectF(h-QPointF(4,4),QSizeF(8,8)));}
        if(dragging){p.setPen(QPen(Qt::white,1,Qt::DashLine));if(handle<0)p.drawPolygon(poly.translated(currentPoint-startPoint));else p.drawLine(startPoint,currentPoint);}
    }
};

// One shared client, independently dockable views. No local OBS output calls here.
class Client : public QObject {
    Wire wire{this}; QTimer timer{this}, previewTimer{this}, retryTimer{this};
    QSettings settings{"OBSRemoteStudio","RemoteStudio"};
    int previewFps=remote_preview::normalizeFps(settings.value("preview/fps",2).toInt());
    QElapsedTimer previewRequestAge; quint64 previewRequestEpoch=0;
    QString host, password; int port=4455;
    bool autoConnect=false, autoReconnect=true, rememberPassword=false, wantConnection=false, startupAttemptAllowed=true;
    remote_connection::Backoff reconnectBackoff;
    int retryDelayMs=0; QString retryReason;
    QElapsedTimer connectionAge, frameAge, retryAge;
    bool ready=false, waiting=false, live=false, rec=false, knownStream=false, knownRecord=false, pendingStream=false, pendingRec=false;
    QHash<QString,QString> pending, contexts; QHash<QString,qint64> sent;
    QLabel *state,*videoState,*stats,*sceneState,*sourceState;
    QPushButton *link,*stream,*record,*switchScene,*visibility,*locking;
    QListWidget *scenes,*sources; Picture *picture;
    QString programScene, displayedScene; bool sourceMutation=false;
    remote_scene::Follow<QString> sceneFollow;
    bool sceneListDirty=false; quint64 selectionEpoch=0;
    QPointer<QDialog> dialog;
    using Reply=std::function<void(bool,QJsonObject,QString)>;
    QHash<QString,Reply> replies; quint64 generation=0;
    QLabel *detailStats=nullptr,*studioLabel=nullptr,*editorLabel=nullptr,*transitionLabel=nullptr;
    QPushButton *replayToggle=nullptr,*replaySave=nullptr,*studioToggle=nullptr,*previewSelect=nullptr,*transitionGo=nullptr,*applyTransform=nullptr,*undoTransform=nullptr,*redoTransform=nullptr;
    QComboBox *transitionChoice=nullptr;QSpinBox *transitionMs=nullptr;
    QHash<QString,QDoubleSpinBox*> fields; QComboBox *boundsChoice=nullptr; QCheckBox *cropBounds=nullptr; QJsonObject initialFields;
    QWidget *audioRows=nullptr; QVBoxLayout *audioLayout=nullptr;
    struct AudioRow{QWidget *widget;QSlider *volume;QPushButton *mute;QProgressBar *meter;QLabel *value;bool muted=false;};
    QHash<QString,AudioRow> audio; QSet<QString> audioProbed; QSet<QString> currentInputs;
    QString editorScene, editorKey, previewScene, transitionName; QJsonObject editorTransform;
    int canvasW=0,canvasH=0;bool studioKnown=false,studioOn=false,replayKnown=false,replayOn=false,transformDirty=false;
    struct Edit {QString scene;int id=-1;QJsonObject before,after;};QList<Edit> undoStack,redoStack;
    QString streamClock="—",recordClock="—";qint64 lastBytes=0,lastDuration=0;double bitrateKbps=0;bool haveBytes=false;
    QElapsedTimer extraAge; QList<QWidget*> gated; QPointer<QDialog> fullDialog; QPointer<Picture> fullPicture; QHash<QString,QPointer<QShortcut>> shortcuts;
    QPointer<QMainWindow> workspaceMain;
    QPointer<QWidget> originalCenter, remoteCenter;
    QPointer<QStackedWidget> workspaceStack;
    QPointer<QToolBar> workspaceBar;
    QPointer<QAction> workspaceAction;
    QPointer<Picture> workspacePicture;
    QPointer<QLabel> workspaceStatus;
    QPointer<QStatusBar> localStatusBar; bool localStatusWasHidden=false;
    QByteArray localLayout;
    QImage editorFrame;
    bool remoteMode=false, workspaceChanging=false;
    bool startRemote=settings.value("workspace/startRemote",false).toBool();
    bool connectInRemote=settings.value("workspace/connect",true).toBool();
    void updateWorkspace(){
        if(workspaceStatus)workspaceStatus->setText(QString("REMOTE • %1 • %2\n%3 • %4").arg(host,state->text(),stats->text().replace('\n'," | "),videoState->text()));
    }
    void clearEditorFrame(){editorFrame=QImage();frameAge.invalidate();picture->setImage({});picture->setOutline({},false);if(workspacePicture){workspacePicture->setImage({});workspacePicture->setOutline({},false);}if(fullPicture)fullPicture->setImage({});videoState->setText(ready?"Waiting for scene snapshot":"Disconnected");}
    void showEditorFrame(const QImage &img){editorFrame=img;frameAge.start();picture->setImage(img);if(workspacePicture)workspacePicture->setImage(img);if(fullPicture)fullPicture->setImage(img);videoState->setText("Selected scene: "+selectedScene()+" • WebSocket snapshots");}
    void setEditorOutline(const QPolygonF &poly,bool handles){picture->setOutline(poly,handles);if(workspacePicture)workspacePicture->setOutline(poly,handles);}

    #include "production.hpp"
    void controls() {
        link->setText(ready?"Disconnect":waiting||wantConnection?"Cancel connection":"Connect");
        stream->setEnabled(ready&&knownStream&&!pendingStream); record->setEnabled(ready&&knownRecord&&!pendingRec);
        stream->setText(live?"Stop Streaming":"Start Streaming"); record->setText(rec?"Stop Recording":"Start Recording");
        switchScene->setEnabled(ready&&scenes->currentItem()&&selectedScene()!=programScene&&!hasPending("SetCurrentProgramScene"));
        auto *item=sources->currentItem(); bool enabled=ready&&item&&!sourceMutation&&displayedScene==selectedScene()&&!hasPending("GetSceneItemList",displayedScene);
        visibility->setEnabled(enabled); locking->setEnabled(enabled);
        for(auto *w:gated)w->setEnabled(ready);
        if(replayToggle){replayToggle->setEnabled(ready&&replayKnown&&!hasPending("StartReplayBuffer")&&!hasPending("StopReplayBuffer"));replayToggle->setText(replayOn?"Stop Replay Buffer":"Start Replay Buffer");replaySave->setEnabled(ready&&replayKnown&&replayOn);}
        if(studioToggle){studioToggle->setEnabled(ready&&studioKnown&&!hasPending("SetStudioModeEnabled"));studioToggle->setText(studioOn?"Disable Studio Mode":"Enable Studio Mode");previewSelect->setEnabled(ready&&studioOn&&!selectedScene().isEmpty());transitionGo->setEnabled(ready&&studioOn);}
        if(applyTransform){bool editable=ready&&item&&!sourceMutation&&displayedScene==selectedScene()&&!editorKey.isEmpty()&&editorKey==itemKey()&&!item->data(Qt::UserRole+2).toBool()&&!hasPending("SetSceneItemTransform");applyTransform->setEnabled(editable&&transformDirty);for(auto spin:fields)spin->setEnabled(editable);if(boundsChoice)boundsChoice->setEnabled(editable);if(cropBounds)cropBounds->setEnabled(editable);updateOutline();undoTransform->setEnabled(ready&&!undoStack.isEmpty());redoTransform->setEnabled(ready&&!redoStack.isEmpty());}
        visibility->setText(item&&item->data(Qt::UserRole+1).toBool()?"Hide source":"Show source");
        locking->setText(item&&item->data(Qt::UserRole+2).toBool()?"Unlock source":"Lock source");visibility->setIcon(QIcon::fromTheme(item&&item->data(Qt::UserRole+1).toBool()?"view-visible":"view-hidden"));locking->setIcon(QIcon::fromTheme(item&&item->data(Qt::UserRole+2).toBool()?"object-locked":"object-unlocked"));
    }
    QString selectedScene() const { auto *i=scenes->currentItem();return i?i->data(Qt::UserRole).toString():QString(); }
    void clearSources() { ++selectionEpoch; clearEditorFrame(); QSignalBlocker b(sources); sources->clear(); displayedScene.clear();editorKey.clear();transformDirty=false;sourceState->setText("Select a remote scene"); if(editorLabel)editorLabel->setText("Select a remote source"); controls(); }
    void disconnected(const QString &reason,bool permanent=false) {
        // Both socket error and disconnected signals can report the same loss.
        // Only the active attempt may clear state or advance backoff.
        if(!ready&&!waiting)return;
        resetProduction5();
        ready=waiting=live=rec=knownStream=knownRecord=pendingStream=pendingRec=sourceMutation=false;
        ++generation;pending.clear(); contexts.clear(); sent.clear(); replies.clear(); programScene.clear();previewScene.clear();sceneFollow.reset();sceneListDirty=false;
        studioKnown=studioOn=replayKnown=replayOn=false;haveBytes=false;streamClock=recordClock="—";undoStack.clear();redoStack.clear();editorKey.clear();editorTransform={};transformDirty=false;extraAge.invalidate();previewRequestAge.invalidate();canvasW=canvasH=0;clearAudio();
        if(detailStats)detailStats->setText("Disconnected");if(studioLabel)studioLabel->setText("Disconnected");if(editorLabel)editorLabel->setText("Disconnected");
        {QSignalBlocker b(scenes);scenes->clear();} clearSources();
        stats->setText("Remote state unknown"); sceneState->setText("Disconnected");
        retryAge.invalidate();
        wantConnection=remote_connection::shouldRetry(wantConnection,autoReconnect,permanent);
        if(wantConnection){
            retryReason=reason;retryDelayMs=reconnectBackoff.nextDelayMs();retryAge.start();
            showRetryCountdown();
        }else{
            reconnectBackoff.reset();state->setText(reason.isEmpty()?QString("Disconnected"):reason);
        }
        controls();
    }
    void showRetryCountdown(){
        state->setText(QString("%1 — reconnecting in %2 s").arg(retryReason).arg(remote_connection::secondsRemaining(retryDelayMs,retryAge.elapsed())));
    }
    void retryTick(){
        if(!wantConnection||!autoReconnect||ready||waiting||!retryAge.isValid())return;
        if(retryAge.elapsed()>=retryDelayMs&&wire.socket.state()==QAbstractSocket::UnconnectedState)connectNow();
        else showRetryCountdown();
    }
    void connectNow() {
        if(!wantConnection||ready||waiting||wire.socket.state()!=QAbstractSocket::UnconnectedState)return;
        startupAttemptAllowed=false;retryAge.invalidate();
        auto h=host.trimmed(); if(h.isEmpty()||h.contains('\r')||h.contains('\n')||h.contains('/')||port<1||port>65535){wantConnection=false;reconnectBackoff.reset();state->setText("Set a valid host and port in Remote Studio Settings");controls();return;}
        // Set the attempt state before opening the socket: errors can be synchronous.
        waiting=true; connectionAge.start(); state->setText("Connecting…"); controls();
        wire.open(h,quint16(port));
    }
    void startConnection(){
        if(ready||waiting||wantConnection||wire.socket.state()!=QAbstractSocket::UnconnectedState)return;
        reconnectBackoff.reset();wantConnection=true;connectNow();
    }
    void disconnectNow() {
        startupAttemptAllowed=false;wantConnection=false;retryAge.invalidate();reconnectBackoff.reset();
        disconnected("Disconnected",true);wire.abort();state->setText("Disconnected");controls();
    }
    void connectionTimeout(const QString &reason){
        // Clear the active attempt before aborting; any resulting socket signals
        // are ignored by disconnected() and cannot reset the countdown.
        disconnected(wire.permanentFailure?wire.closeReason:reason,wire.permanentFailure);wire.abort();
    }
    void request(const QString &type,const QJsonObject &args={},const QString &context={},Reply cb={}) {
        if(!ready)return;
        QString id=QUuid::createUuid().toString(QUuid::WithoutBraces);pending[id]=type;contexts[id]=context;sent[id]=connectionAge.elapsed();if(cb)replies.insert(id,std::move(cb));
        QJsonObject d{{"requestType",type},{"requestId",id}}; if(!args.isEmpty())d["requestData"]=args;
        wire.send({{"op",6},{"d",d}});
    }
    bool hasPending(const QString &type,const QString &context={}) const {
        for(auto i=pending.cbegin();i!=pending.cend();++i)if(i.value()==type&&(context.isEmpty()||contexts.value(i.key())==context))return true;
        return false;
    }
    void refreshSources() {auto name=selectedScene();if(ready&&!name.isEmpty()&&!sourceMutation&&!hasPending("GetSceneItemList",name))request("GetSceneItemList",{{"sceneName",name}},name);controls();}
    void refreshSceneList(bool changed=false) {
        if(!ready)return;
        if(hasPending("GetSceneList")){if(changed)sceneListDirty=true;return;}
        sceneListDirty=false;request("GetSceneList");
    }
    void refresh() {if(!hasPending("GetStreamStatus"))request("GetStreamStatus");if(!hasPending("GetRecordStatus"))request("GetRecordStatus");refreshSceneList();refreshSources();refreshExtras();}
    void applyScenes(const QJsonObject &data) {
        const QString previousSelection=selectedScene();
        programScene=data.value("currentProgramSceneName").toString();
        const auto confirmedPreview=data.value("currentPreviewSceneName").toString();
        QString keep=sceneFollow.observe(previousSelection,programScene,confirmedPreview);
        auto list=data.value("scenes").toArray(); QStringList names;
        for(const auto &v:list)names<<v.toObject().value("sceneName").toString();
        // OBS returns scenes in reverse UI order. Reverse for a familiar list.
        std::reverse(names.begin(),names.end());
        if(!names.contains(keep)&&names.contains(previousSelection))keep=previousSelection;
        {QSignalBlocker blocker(scenes);scenes->clear();for(const auto &name:names){auto *i=new QListWidgetItem(name==programScene?"● "+name:name,scenes);i->setData(Qt::UserRole,name);if(name==programScene)i->setToolTip("Current program scene");if(name==keep)scenes->setCurrentItem(i);}
        if(!scenes->currentItem()){for(int n=0;n<scenes->count();++n)if(scenes->item(n)->data(Qt::UserRole).toString()==programScene){scenes->setCurrentRow(n);break;}if(!scenes->currentItem()&&scenes->count())scenes->setCurrentRow(0);}}
        sceneState->setText("Program: "+(programScene.isEmpty()?QString("Unknown"):programScene));
        const bool selectionChanged=previousSelection!=selectedScene();
        if(selectionChanged||(!displayedScene.isEmpty()&&displayedScene!=selectedScene()))clearSources();
        refreshSources();if(selectionChanged)screenshot();controls();
    }
    void applySources(const QJsonObject &data,const QString &context) {
        if(context!=selectedScene()||sourceMutation)return;
        auto *old=sources->currentItem(); int keep=old?old->data(Qt::UserRole).toInt():-1;
        auto list=data.value("sceneItems").toArray();QList<QJsonObject> items;for(const auto &v:list)items.append(v.toObject());
        std::sort(items.begin(),items.end(),[](const auto &a,const auto &b){return a.value("sceneItemIndex").toInt()>b.value("sceneItemIndex").toInt();});
        {QSignalBlocker blocker(sources);sources->clear();for(const auto &o:items){bool vis=o.value("sceneItemEnabled").toBool(), lock=o.value("sceneItemLocked").toBool();int id=o.value("sceneItemId").toInt(-1);if(id<0)continue;
            QString name=o.value("sourceName").toString();auto *i=new QListWidgetItem(QString("%1  %2%3").arg(vis?"●":"○",name,lock?"  [locked]":""),sources);i->setIcon(QIcon::fromTheme(vis?"view-visible":"view-hidden",sources->style()->standardIcon(vis?QStyle::SP_DialogYesButton:QStyle::SP_DialogNoButton)));i->setData(Qt::UserRole,id);i->setData(Qt::UserRole+1,vis);i->setData(Qt::UserRole+2,lock);i->setData(Qt::UserRole+3,name);i->setData(Qt::UserRole+4,o.value("sceneItemIndex").toInt());if(id==keep)sources->setCurrentItem(i);}}
        displayedScene=context;sourceState->setText("Sources in: "+context);if(itemKey()!=editorKey)loadTransform();controls();
    }
    void changeSource(bool lock) {
        auto *i=sources->currentItem();if(!ready||!i||sourceMutation||displayedScene!=selectedScene()||hasPending("GetSceneItemList",displayedScene))return;
        sourceMutation=true;request(lock?"SetSceneItemLocked":"SetSceneItemEnabled",{{"sceneName",displayedScene},{"sceneItemId",i->data(Qt::UserRole).toInt()},{lock?"sceneItemLocked":"sceneItemEnabled",!i->data(Qt::UserRole+(lock?2:1)).toBool()}},displayedScene);controls();
    }
    void receive(const QJsonObject &o) {
        int op=o.value("op").toInt(-1); auto d=o.value("d").toObject();
        if(op==0&&waiting){QJsonObject id{{"rpcVersion",1},{"eventSubscriptions",64|4|128|8|16|1024|(1<<16)}};auto a=d.value("authentication").toObject();if(!a.isEmpty()){
            auto hash=[](const QByteArray &v){return QCryptographicHash::hash(v,QCryptographicHash::Sha256).toBase64();};
            auto secret=hash(password.toUtf8()+a.value("salt").toString().toUtf8());id["authentication"]=QString::fromLatin1(hash(secret+a.value("challenge").toString().toUtf8()));}wire.send({{"op",1},{"d",id}});
        }else if(op==2&&waiting){ready=true;waiting=false;retryAge.invalidate();reconnectBackoff.reset();state->setText("Connected to remote OBS");refresh();controls();}
        else if(op==5&&ready){auto t=d.value("eventType").toString();auto data=d.value("eventData").toObject();
            if(t=="StreamStateChanged")live=data.value("outputActive").toBool();if(t=="RecordStateChanged")rec=data.value("outputActive").toBool();
            if(t=="CurrentProgramSceneChanged"||t=="CurrentPreviewSceneChanged"||t=="StudioModeStateChanged"||t=="SceneListChanged"||t=="SceneNameChanged"||t=="SceneCreated"||t=="SceneRemoved")refreshSceneList(true);
            if(t.startsWith("SceneItem"))refreshSources();if(t=="InputVolumeMeters"){meterProduction5(data);meters(data);}controls();
        }else if(op==7&&ready){QString id=d.value("requestId").toString();if(!pending.contains(id))return;auto type=pending.take(id),context=contexts.take(id);sent.remove(id);auto result=d.value("requestStatus").toObject(),data=d.value("responseData").toObject();
            bool ok=result.value("result").toBool();auto callback=replies.take(id);QString err=type+": "+result.value("comment").toString("Request failed")+" ("+QString::number(result.value("code").toInt())+")";
            if(type=="StartStream"||type=="StopStream"){pendingStream=false;request("GetStreamStatus");}
            else if(type=="StartRecord"||type=="StopRecord"){pendingRec=false;request("GetRecordStatus");}
            else if(type=="SetSceneItemLocked"||type=="SetSceneItemEnabled"){sourceMutation=false;refreshSources();if(!ok)sourceState->setText(err);}
            else if(type=="SetCurrentProgramScene"||type=="SetCurrentPreviewScene"||type=="TriggerStudioModeTransition"){if(ok)refreshSceneList(true);else sceneState->setText(err);}
            else if(ok&&type=="GetStreamStatus"){live=data.value("outputActive").toBool();knownStream=true;streamClock=live?data.value("outputTimecode").toString():"—";qint64 bytes=qint64(data.value("outputBytes").toDouble()),duration=qint64(data.value("outputDuration").toDouble());if(live&&haveBytes&&duration>lastDuration&&bytes>=lastBytes)bitrateKbps=8.0*(bytes-lastBytes)/(duration-lastDuration);else bitrateKbps=0;lastBytes=bytes;lastDuration=duration;haveBytes=live;}
            else if(ok&&type=="GetRecordStatus"){rec=data.value("outputActive").toBool();knownRecord=true;recordClock=rec?data.value("outputTimecode").toString():"—";}
            else if(type=="GetSceneList"){
                // A scene event or successful switch arrived while this list was in flight.
                // Fetch a fresh authoritative list instead of applying an older snapshot.
                if(sceneListDirty)refreshSceneList();else if(ok)applyScenes(data);
            }
            else if(ok&&type=="GetSceneItemList")applySources(data,context);
            if(callback){auto g=generation;QTimer::singleShot(0,this,[this,g,callback,ok,data,err]{if(ready&&generation==g)callback(ok,data,err);});}else if(!ok)state->setText(err);
            stats->setText(QString("Stream: %1  %2\nRecording: %3  %4").arg(knownStream?(live?"LIVE":"Idle"):"Unknown",streamClock,knownRecord?(rec?"REC":"Idle"):"Unknown",recordClock));controls();
        }
    }
    QString itemKey() const {auto *i=sources->currentItem();return i&&displayedScene==selectedScene()?displayedScene+QChar(31)+QString::number(i->data(Qt::UserRole).toInt()):QString();}
    QJsonObject itemArgs() const {auto *i=sources->currentItem();if(!ready||!i||displayedScene!=selectedScene())return {};return {{"sceneName",displayedScene},{"sceneItemId",i->data(Qt::UserRole).toInt()}};}
    QString sourceName() const {auto *i=sources->currentItem();return itemArgs().isEmpty()?QString():i->data(Qt::UserRole+3).toString();}
    void command(const QString &type,const QJsonObject &args={},std::function<void()> done={}) {if(!ready||hasPending(type))return;request(type,args,{},[this,done](bool ok,QJsonObject,QString error){if(!ok){state->setText(error);QMessageBox::warning(controlsPanel,"Remote OBS request",error);}else if(done)done();refresh();});}
    QPushButton *button(QLayout *l,const QString &name,std::function<void()> fn,bool gate=true){auto *b=new QPushButton(name);l->addWidget(b);if(gate)gated.append(b);connect(b,&QPushButton::clicked,this,[fn]{fn();});return b;}
    QString ask(const QString &title,const QString &label,const QString &initial={}) {bool ok=false;QString value=QInputDialog::getText(controlsPanel,title,label,QLineEdit::Normal,initial,&ok).trimmed();return ok?value:QString();}
    bool confirm(const QString &message){return QMessageBox::question(controlsPanel,"Remote OBS",message)==QMessageBox::Yes;}
    bool editJson(const QString &title,const QJsonObject &data,QJsonObject &out){QDialog d(controlsPanel);d.setWindowTitle(title);d.resize(600,440);QVBoxLayout l(&d);auto *note=new QLabel("Advanced OBS settings JSON. Paths and device identifiers refer to StreamPC. Changes can affect the live output.");note->setWordWrap(true);l.addWidget(note);auto *e=new QPlainTextEdit(QString::fromUtf8(QJsonDocument(data).toJson(QJsonDocument::Indented)));l.addWidget(e);auto *b=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);l.addWidget(b);connect(b,&QDialogButtonBox::accepted,&d,&QDialog::accept);connect(b,&QDialogButtonBox::rejected,&d,&QDialog::reject);if(d.exec()!=QDialog::Accepted)return false;QJsonParseError err;auto doc=QJsonDocument::fromJson(e->toPlainText().toUtf8(),&err);if(err.error!=QJsonParseError::NoError||!doc.isObject()){QMessageBox::warning(controlsPanel,"Invalid JSON",err.errorString());return false;}out=doc.object();return true;}
    bool editProperties(const QString &title,const QJsonObject &original,QJsonObject &out){
        QDialog d(controlsPanel);d.setWindowTitle(title);d.resize(580,600);QVBoxLayout l(&d);auto *note=new QLabel("Settings are for StreamPC. File paths and devices must exist there. Only changed values are sent.");note->setWordWrap(true);l.addWidget(note);
        auto *scroll=new QScrollArea;scroll->setWidgetResizable(true);auto *body=new QWidget;auto *form=new QFormLayout(body);scroll->setWidget(body);l.addWidget(scroll,1);
        QHash<QString,std::function<QJsonValue()>> readers;
        for(auto i=original.begin();i!=original.end();++i){auto k=i.key();auto v=i.value();auto name=k;name.replace('_',' ');
            if(v.isBool()){auto *w=new QCheckBox;w->setChecked(v.toBool());form->addRow(name,w);readers[k]=[w]{return QJsonValue(w->isChecked());};}
            else if(v.isDouble()&&(k=="color"||k.endsWith("_color")||k=="color1"||k=="color2")&&v.toDouble()>=0&&v.toDouble()<=4294967295.0){auto rgba=quint32(v.toDouble());auto *w=new QPushButton;auto color=std::make_shared<QColor>(rgba&255,(rgba>>8)&255,(rgba>>16)&255,(rgba>>24)&255);w->setText(color->name(QColor::HexArgb));form->addRow(name,w);connect(w,&QPushButton::clicked,&d,[w,color,&d]{auto c=QColorDialog::getColor(*color,&d,"Remote source color",QColorDialog::ShowAlphaChannel);if(c.isValid()){*color=c;w->setText(c.name(QColor::HexArgb));}});readers[k]=[color]{return QJsonValue(double(quint32(color->red())|(quint32(color->green())<<8)|(quint32(color->blue())<<16)|(quint32(color->alpha())<<24)));};}
            else if(v.isDouble()){auto *w=new QLineEdit(QString::number(v.toDouble(),'g',17));form->addRow(name,w);readers[k]=[w,v]{bool ok=false;double n=w->text().toDouble(&ok);return ok&&std::isfinite(n)?QJsonValue(n):v;};}
            else if(v.isString()){auto *w=new QPlainTextEdit(v.toString());w->setMaximumHeight(k=="text"||k.contains("css")?100:45);form->addRow(name,w);readers[k]=[w]{return QJsonValue(w->toPlainText());};}
            else if(k=="font"&&v.isObject()){auto font=v.toObject();auto *w=new QWidget;auto *fl=new QVBoxLayout(w);fl->setContentsMargins(0,0,0,0);auto *face=new QLineEdit(font.value("face").toString());auto *style=new QLineEdit(font.value("style").toString());auto *size=new QSpinBox;size->setRange(1,1000);size->setValue(font.value("size").toInt(36));fl->addWidget(new QLabel("Font family installed on StreamPC"));fl->addWidget(face);fl->addWidget(new QLabel("Style"));fl->addWidget(style);fl->addWidget(size);form->addRow(name,w);readers[k]=[font,face,style,size]()mutable{font["face"]=face->text();font["style"]=style->text();font["size"]=size->value();return QJsonValue(font);};}
            else {auto *w=new QLabel("Advanced value — use JSON editor");form->addRow(name,w);}
        }
        auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);auto *advanced=buttons->addButton("Advanced JSON…",QDialogButtonBox::ActionRole);l.addWidget(buttons);connect(buttons,&QDialogButtonBox::accepted,&d,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);connect(advanced,&QPushButton::clicked,&d,[&d]{d.done(2);});int choice=d.exec();if(choice==2){QJsonObject edited;if(!editJson(title,original,edited))return false;out={};for(auto i=edited.begin();i!=edited.end();++i)if(i.value()!=original.value(i.key()))out[i.key()]=i.value();return true;}if(choice!=QDialog::Accepted)return false;
        out={};for(auto i=readers.begin();i!=readers.end();++i){auto v=i.value()();if(v!=original.value(i.key()))out[i.key()]=v;}return true;
    }
    void editInput(){auto name=sourceName();if(name.isEmpty())return;request("GetInputSettings",{{"inputName",name}},{},[this,name](bool ok,QJsonObject d,QString err){if(!ok){QMessageBox::warning(controlsPanel,"Source properties",err);return;}auto current=d.value("inputSettings").toObject();auto kind=d.value("inputKind").toString();auto open=[this,name,current](QJsonObject defaults){for(auto i=current.begin();i!=current.end();++i)defaults[i.key()]=i.value();auto g=generation;QJsonObject result;if(editProperties("Properties: "+name,defaults,result)&&ready&&generation==g&&!result.isEmpty())command("SetInputSettings",{{"inputName",name},{"inputSettings",result},{"overlay",true}});};if(kind.isEmpty()){open({});return;}request("GetInputDefaultSettings",{{"inputKind",kind}},{},[open](bool success,QJsonObject data,QString){open(success?data.value("defaultInputSettings").toObject():QJsonObject{});});});}
    void editFilters(QString name={}){if(name.isEmpty())name=sourceName();if(name.isEmpty())return;request("GetSourceFilterList",{{"sourceName",name}},{},[this,name](bool ok,QJsonObject d,QString err){if(!ok){QMessageBox::warning(controlsPanel,"Filters",err);return;}auto list=d.value("filters").toArray();QStringList names;for(auto v:list)names<<v.toObject().value("filterName").toString();names<<"+ Add filter";bool accepted=false;auto choice=QInputDialog::getItem(controlsPanel,"Remote filters",name,names,0,false,&accepted);if(!accepted||!ready)return;if(choice=="+ Add filter"){request("GetSourceFilterKindList",{}, {},[this,name](bool success,QJsonObject kinds,QString e){if(!success){state->setText(e);return;}QStringList options;for(auto k:kinds.value("sourceFilterKinds").toArray())options<<k.toString();if(options.isEmpty())return;bool chosen=false;auto kind=QInputDialog::getItem(controlsPanel,"Filter type","Type",options,0,false,&chosen);if(!chosen)return;auto filter=ask("New filter","Name");QJsonObject cfg;if(!filter.isEmpty()&&editJson("Filter settings",{},cfg))command("CreateSourceFilter",{{"sourceName",name},{"filterName",filter},{"filterKind",kind},{"filterSettings",cfg}});});return;}QJsonObject f;for(auto v:list)if(v.toObject().value("filterName").toString()==choice)f=v.toObject();QStringList actions{"Edit settings","Toggle enabled","Remove filter"};auto action=QInputDialog::getItem(controlsPanel,"Filter: "+choice,"Action",actions,0,false,&accepted);if(!accepted||!ready)return;QJsonObject args{{"sourceName",name},{"filterName",choice}};if(action==actions[0]){QJsonObject cfg;if(editProperties("Filter settings",f.value("filterSettings").toObject(),cfg)&&!cfg.isEmpty()){args["filterSettings"]=cfg;args["overlay"]=true;command("SetSourceFilterSettings",args);}}else if(action==actions[1]){args["filterEnabled"]=!f.value("filterEnabled").toBool();command("SetSourceFilterEnabled",args);}else if(confirm("Remove remote filter "+choice+"?"))command("RemoveSourceFilter",args);});}
    void addInput(bool existing){auto scene=selectedScene();if(!ready||scene.isEmpty())return;if(existing){request("GetInputList",{}, {},[this,scene](bool ok,QJsonObject d,QString err){if(!ok){state->setText(err);return;}QStringList names;for(auto v:d.value("inputs").toArray())names<<v.toObject().value("inputName").toString();if(names.isEmpty())return;bool chosen=false;auto name=QInputDialog::getItem(controlsPanel,"Existing input","Input to add",names,0,false,&chosen);if(chosen&&ready)command("CreateSceneItem",{{"sceneName",scene},{"sourceName",name},{"sceneItemEnabled",false}});});}else request("GetInputKindList",{}, {},[this,scene](bool ok,QJsonObject d,QString err){if(!ok){state->setText(err);return;}QStringList kinds;for(auto v:d.value("inputKinds").toArray())kinds<<v.toString();if(kinds.isEmpty())return;bool chosen=false;auto kind=QInputDialog::getItem(controlsPanel,"New remote input","Input kind",kinds,0,false,&chosen);if(!chosen)return;auto name=ask("New remote input","Unique name");QJsonObject cfg;if(!name.isEmpty()&&editJson("Initial settings (empty uses defaults)",{},cfg)&&ready)command("CreateInput",{{"sceneName",scene},{"inputName",name},{"inputKind",kind},{"inputSettings",cfg},{"sceneItemEnabled",false}});});}
    static bool bounded(const QJsonObject &t){return t.value("boundsType").toString("OBS_BOUNDS_NONE")!="OBS_BOUNDS_NONE";}
    static QPointF anchor(const QJsonObject &t){int a=t.value("alignment").toInt(5);return {a&1?0.0:a&2?1.0:0.5,a&4?0.0:a&8?1.0:0.5};}
    static QPointF rotate(QPointF p,double angle){QTransform r;r.rotate(angle);return r.map(p);}
    static double extent(const QJsonObject &t,bool x){return remote_transform::extent(t.value(x?"sourceWidth":"sourceHeight").toDouble(),t.value(x?"cropLeft":"cropTop").toDouble(),t.value(x?"cropRight":"cropBottom").toDouble());}
    static QPointF sizeOf(const QJsonObject &t){if(bounded(t))return {t.value("boundsWidth").toDouble(),t.value("boundsHeight").toDouble()};return {extent(t,true)*t.value("scaleX").toDouble(),extent(t,false)*t.value("scaleY").toDouble()};}
    static QPointF position(const QJsonObject &t){return {t.value("positionX").toDouble(),t.value("positionY").toDouble()};}
    static QPointF multiply(QPointF a,QPointF b){return {a.x()*b.x(),a.y()*b.y()};}
    static QPointF origin(const QJsonObject &t){return position(t)-rotate(multiply(anchor(t),sizeOf(t)),t.value("rotation").toDouble());}
    QJsonObject fieldValues() const {QJsonObject t;for(auto k:fields.keys()){if(k.startsWith("crop"))t[k]=qRound(fields[k]->value());else t[k]=fields[k]->value();}if(boundsChoice)t["boundsType"]=boundsChoice->currentData().toString();if(cropBounds&&editorTransform.contains("cropToBounds"))t["cropToBounds"]=cropBounds->isChecked();return t;}
    QJsonObject editableTransform(const QJsonObject &o) const {QJsonObject t;for(auto k:fields.keys())if(o.contains(k)&&(!k.startsWith("bounds")||o.value(k).toDouble()>=1))t[k]=o.value(k);for(auto k:{"boundsType","cropToBounds"})if(o.contains(k))t[k]=o.value(k);return t;}
    void updateOutline(){if(!picture)return;auto *i=sources->currentItem();if(!ready||!i||editorKey.isEmpty()||editorKey!=itemKey()||editorScene!=selectedScene()||canvasW<=0||canvasH<=0||i->data(Qt::UserRole+2).toBool()){setEditorOutline({},false);return;}auto t=editorTransform;auto sz=sizeOf(t);if(sz.x()==0||sz.y()==0){setEditorOutline({},false);return;}auto o=origin(t);QPolygonF poly;for(auto p:{QPointF(0,0),QPointF(sz.x(),0),sz,QPointF(0,sz.y())}){auto c=o+rotate(p,t.value("rotation").toDouble());poly<<QPointF(c.x()/canvasW,c.y()/canvasH);}setEditorOutline(poly,!bounded(t)&&sz.x()>0&&sz.y()>0);}
    void showTransform(const QJsonObject &t){for(auto i=fields.begin();i!=fields.end();++i){QSignalBlocker b(i.value());i.value()->setValue(t.value(i.key()).toDouble());}if(boundsChoice){QSignalBlocker b(boundsChoice);int n=boundsChoice->findData(t.value("boundsType").toString("OBS_BOUNDS_NONE"));boundsChoice->setCurrentIndex(n<0?0:n);}if(cropBounds){QSignalBlocker b(cropBounds);cropBounds->setChecked(t.value("cropToBounds").toBool());cropBounds->setVisible(t.contains("cropToBounds"));}initialFields=fieldValues();transformDirty=false;updateOutline();}
    void loadTransform(){auto args=itemArgs();editorKey.clear();editorTransform={};transformDirty=false;if(!editorLabel)return;updateOutline();if(args.isEmpty()){editorLabel->setText("Select a source in Remote Sources");controls();return;}auto key=itemKey();if(hasPending("GetSceneItemTransform",key))return;request("GetSceneItemTransform",args,key,[this,key](bool ok,QJsonObject d,QString err){if(key!=itemKey())return;if(!ok){editorLabel->setText(err);controls();return;}editorKey=key;editorTransform=d.value("sceneItemTransform").toObject();showTransform(editorTransform);editorLabel->setText("Editing: "+sourceName()+(bounded(editorTransform)?" — bounded: edit bounds dimensions, or select No bounds for scale handles. Cropping may be rescaled to fit.":" — drag outline to move; handles resize; Alt + handle crops."));controls();});}
    void commitTransform(const QJsonObject &proposed){auto args=itemArgs();if(args.isEmpty()||editorKey!=itemKey()||sources->currentItem()->data(Qt::UserRole+2).toBool()||hasPending("SetSceneItemTransform"))return;
        auto before=editableTransform(editorTransform);QJsonObject merged=editorTransform;QJsonObject next,previous;
        for(auto i=proposed.begin();i!=proposed.end();++i){if(i.key().startsWith("bounds")&&i.key()!="boundsType"&&i.value().toDouble()<1){if(proposed.value("boundsType").toString(editorTransform.value("boundsType").toString("OBS_BOUNDS_NONE"))!="OBS_BOUNDS_NONE"){editorLabel->setText("Bounds dimensions must be at least 1 pixel.");return;}continue;}if((!before.contains(i.key())||before.value(i.key())!=i.value())){next[i.key()]=i.value();if(before.contains(i.key()))previous[i.key()]=before.value(i.key());merged[i.key()]=i.value();}}
        if(next.isEmpty()){transformDirty=false;controls();return;}
        // Never submit crop values that consume the entire known source, or zero-size scales.
        for(bool x:{true,false}){double dim=merged.value(x?"sourceWidth":"sourceHeight").toDouble(),scale=merged.value(x?"scaleX":"scaleY").toDouble();if(dim>0&&(extent(merged,x)<1||std::abs(scale)<0.00001||std::abs(scale)*dim>=90001)){editorLabel->setText("Invalid scale/crop: retain at least one source pixel and a nonzero valid scale.");return;}}
        if(bounded(merged)&&(next.contains("scaleX")||next.contains("scaleY"))){editorLabel->setText("Scale is controlled by bounds. Change bounds width/height or select No bounds, then Apply.");return;}
        if(bounded(merged)&&(merged.value("boundsWidth").toDouble()<1||merged.value("boundsHeight").toDouble()<1)){editorLabel->setText("Set positive bounds width and height before applying.");return;}
        Edit e{displayedScene,args.value("sceneItemId").toInt(),previous,next};auto key=editorKey;args["sceneItemTransform"]=next;request("SetSceneItemTransform",args,key,[this,e,key](bool ok,QJsonObject,QString err){if(!ok){editorLabel->setText(err);controls();return;}undoStack.append(e);if(undoStack.size()>30)undoStack.removeFirst();redoStack.clear();if(itemKey()==key)loadTransform();controls();});controls();}
    void dragTransform(QPointF delta,int handle,bool crop){if(!ready||hasPending("SetSceneItemTransform")||canvasW<=0||canvasH<=0||editorScene!=selectedScene()||editorKey!=itemKey()||editorKey.isEmpty()||transformDirty)return;auto t=editorTransform;QPointF d(delta.x()*canvasW,delta.y()*canvasH);auto pos=position(t);if(handle<0){commitTransform({{"positionX",pos.x()+d.x()},{"positionY",pos.y()+d.y()}});return;}if(bounded(t))return;auto sz=sizeOf(t);if(sz.x()<=0||sz.y()<=0)return;double angle=t.value("rotation").toDouble();auto local=rotate(d,-angle);bool left=handle==0||handle==6||handle==7,right=handle==2||handle==3||handle==4,top=handle<=2,bottom=handle>=4&&handle<=6;double sx=t.value("scaleX").toDouble(),sy=t.value("scaleY").toDouble();QPointF shift;
        if(crop){if(sx<=0||sy<=0)return;auto change=[&](const char *key,const char *other,double amount,double dim){double old=t.value(key).toDouble();double val=remote_transform::cropValue(old,amount,t.value(other).toDouble(),dim);t[key]=qRound(val);return val-old;};double w=t.value("sourceWidth").toDouble(),h=t.value("sourceHeight").toDouble();if(left)shift.setX(change("cropLeft","cropRight",local.x()/sx,w)*sx);if(right)change("cropRight","cropLeft",-local.x()/sx,w);if(top)shift.setY(change("cropTop","cropBottom",local.y()/sy,h)*sy);if(bottom)change("cropBottom","cropTop",-local.y()/sy,h);}
        else{double w=remote_transform::resized(sz.x(),local.x(),left,right),h=remote_transform::resized(sz.y(),local.y(),top,bottom);if(left)shift.setX(sz.x()-w);if(top)shift.setY(sz.y()-h);t["scaleX"]=sx*w/sz.x();t["scaleY"]=sy*h/sz.y();}
        auto newPos=origin(editorTransform)+rotate(shift+multiply(anchor(t),sizeOf(t)),angle);t["positionX"]=newPos.x();t["positionY"]=newPos.y();commitTransform(editableTransform(t));}
    void history(bool undo){auto &stack=undo?undoStack:redoStack;if(!ready||stack.isEmpty()||hasPending("SetSceneItemTransform"))return;auto e=stack.last();if(!confirm(QString("%1 transform in %2? This may overwrite edits made directly on StreamPC.").arg(undo?"Undo":"Redo",e.scene)))return;request("SetSceneItemTransform",{{"sceneName",e.scene},{"sceneItemId",e.id},{"sceneItemTransform",undo?e.before:e.after}},{},[this,undo,e](bool ok,QJsonObject,QString err){if(!ok){editorLabel->setText(err);return;}auto &from=undo?undoStack:redoStack;auto &to=undo?redoStack:undoStack;if(!from.isEmpty())from.removeLast();to.append(e);loadTransform();controls();});}
    bool mainPreviewVisible() const {
        const auto visible=[](const QWidget *w){return w&&w->isVisible()&&!w->window()->isMinimized()&&!w->visibleRegion().isEmpty();};
        return visible(picture)||visible(workspacePicture.data())||visible(fullPicture.data());
    }
    void screenshot(){
        auto scene=selectedScene();
        if(!ready||scene.isEmpty()||!mainPreviewVisible())return;
        if(scene!=editorScene){editorScene=scene;clearEditorFrame();}
        if(frameAge.isValid()&&frameAge.elapsed()>5000){clearEditorFrame();videoState->setText("Scene snapshot stalled");}
        const bool pendingFrame=hasPending("GetSourceScreenshot","main-scene-preview");
        if(!remote_preview::shouldRequest(ready,true,pendingFrame,previewRequestAge.isValid()&&previewRequestEpoch==selectionEpoch,previewRequestAge.isValid()?previewRequestAge.elapsed():0,previewFps))return;
        const auto epoch=selectionEpoch;
        previewRequestEpoch=epoch;previewRequestAge.start();
        request("GetSourceScreenshot",{{"sourceName",scene},{"imageFormat","jpg"},{"imageWidth",640},{"imageCompressionQuality",70}},"main-scene-preview",[this,scene,epoch](bool ok,QJsonObject d,QString err){
            if(epoch!=selectionEpoch||scene!=selectedScene())return;
            if(!ok){clearEditorFrame();videoState->setText("Snapshot unavailable: "+err);return;}
            auto bytes=d.value("imageData").toString().toLatin1();auto comma=bytes.indexOf(',');if(comma>=0)bytes=bytes.mid(comma+1);
            QImage img;if(!img.loadFromData(QByteArray::fromBase64(bytes))){clearEditorFrame();videoState->setText("Invalid scene snapshot");return;}
            showEditorFrame(img);updateOutline();
        });
    }
    void clearAudio(){for(auto a:audio)delete a.widget;audio.clear();audioProbed.clear();currentInputs.clear();}
    void addAudioRow(const QString &name,double mul){if(audio.contains(name)||!currentInputs.contains(name))return;auto *w=new QWidget;auto *l=new QVBoxLayout(w);l->setContentsMargins(0,2,0,2);auto *r=new QHBoxLayout;auto *label=new QLabel(name);auto *value=new QLabel;auto *mute=new QPushButton("Mute");mute->setMaximumWidth(80);mute->setEnabled(false);r->addWidget(label,1);r->addWidget(value);r->addWidget(mute);l->addLayout(r);auto *meter=new QProgressBar;meter->setRange(0,100);meter->setTextVisible(false);meter->setFixedHeight(10);meter->setStyleSheet("QProgressBar{border:0;background:#292929;border-radius:2px} QProgressBar::chunk{background:#39a85d;border-radius:2px}");l->addWidget(meter);auto *fader=new QSlider(Qt::Horizontal);fader->setRange(0,200);fader->setValue(qRound(mul*100));l->addWidget(fader);value->setText(QString::number(fader->value())+"%");audioLayout->addWidget(w);audio.insert(name,{w,fader,mute,meter,value,false});connect(fader,&QSlider::valueChanged,this,[value](int v){value->setText(QString::number(v)+"%");});connect(fader,&QSlider::sliderReleased,this,[this,name,fader]{if(ready)command("SetInputVolume",{{"inputName",name},{"inputVolumeMul",fader->value()/100.0}});});connect(mute,&QPushButton::clicked,this,[this,name]{if(!ready||!audio.contains(name))return;auto a=audio.value(name);a.mute->setEnabled(false);request("SetInputMute",{{"inputName",name},{"inputMuted",!a.muted}},{},[this,name](bool ok,QJsonObject,QString err){if(!ok)state->setText(err);pollMute(name);});});pollMute(name);}
    void pollMute(const QString &name){request("GetInputMute",{{"inputName",name}},name,[this,name](bool ok,QJsonObject d,QString){if(!audio.contains(name))return;auto &a=audio[name];if(ok){a.muted=d.value("inputMuted").toBool();a.mute->setText(a.muted?"Unmute":"Mute");a.mute->setEnabled(true);}});}
    void pollAudio(){if(hasPending("GetInputList"))return;request("GetInputList",{}, {},[this](bool ok,QJsonObject d,QString){if(!ok)return;QSet<QString> names;for(auto v:d.value("inputs").toArray()){auto n=v.toObject().value("inputName").toString();if(!n.isEmpty())names.insert(n);}currentInputs=names;for(auto n:audio.keys())if(!names.contains(n)){delete audio.take(n).widget;audioProbed.remove(n);}for(auto n:audioProbed.values())if(!names.contains(n))audioProbed.remove(n);for(auto n:names){if(!audioProbed.contains(n)||audio.contains(n)){if(!hasPending("GetInputVolume",n)){audioProbed.insert(n);request("GetInputVolume",{{"inputName",n}},n,[this,n](bool valid,QJsonObject v,QString){if(!valid||!currentInputs.contains(n))return;double mul=v.value("inputVolumeMul").toDouble();if(!audio.contains(n))addAudioRow(n,mul);else{auto a=audio.value(n);if(!a.volume->isSliderDown())a.volume->setValue(qBound(0,qRound(mul*100),200));}});}if(audio.contains(n)&&!hasPending("GetInputMute",n)&&!hasPending("SetInputMute"))pollMute(n);}}});}
    void meters(const QJsonObject &d){if(!audioPanel->isVisible())return;for(auto a:audio)a.meter->setValue(0);for(auto v:d.value("inputs").toArray()){auto i=v.toObject();auto n=i.value("inputName").toString();if(!audio.contains(n))continue;double peak=0;for(auto ch:i.value("inputLevelsMul").toArray()){auto levels=ch.toArray();if(levels.size()>1)peak=qMax(peak,levels[1].toDouble());}double db=20*std::log10(qMax(peak,0.000001));audio[n].meter->setValue(qBound(0,qRound((db+60)*100/60),100));}}
    void refreshExtras(){if(!ready||!detailStats)return;auto poll=[this](const QString &type,Reply cb){if(!hasPending(type))request(type,{}, {},std::move(cb));};
        poll("GetStats",[this](bool ok,QJsonObject d,QString){if(!ok)return;healthStats=d;detailStats->setText(QString("CPU: %1%\nFPS: %2\nMemory: %3 MB\nRecording disk: %4 MB free\nRender skipped: %5 / %6\nOutput skipped: %7 / %8\nStream bitrate: %9 kb/s").arg(d.value("cpuUsage").toDouble(),0,'f',1).arg(d.value("activeFps").toDouble(),0,'f',1).arg(d.value("memoryUsage").toDouble(),0,'f',0).arg(d.value("availableDiskSpace").toDouble(),0,'f',0).arg(d.value("renderSkippedFrames").toDouble(),0,'f',0).arg(d.value("renderTotalFrames").toDouble(),0,'f',0).arg(d.value("outputSkippedFrames").toDouble(),0,'f',0).arg(d.value("outputTotalFrames").toDouble(),0,'f',0).arg(bitrateKbps,0,'f',0));});
        poll("GetReplayBufferStatus",[this](bool ok,QJsonObject d,QString){replayKnown=ok;replayOn=d.value("outputActive").toBool();controls();});
        poll("GetStudioModeEnabled",[this](bool ok,QJsonObject d,QString){studioKnown=ok;studioOn=d.value("studioModeEnabled").toBool();studioLabel->setText(studioOn?"Studio Mode active — Program: "+programScene+"\nPreview: "+previewScene:"Studio Mode inactive");if(studioOn&&!hasPending("GetCurrentPreviewScene"))request("GetCurrentPreviewScene",{}, {},[this](bool good,QJsonObject data,QString){if(good){previewScene=data.value("sceneName").toString(data.value("currentPreviewSceneName").toString());studioLabel->setText("Program: "+programScene+"\nPreview: "+previewScene);}});controls();});
        if(!extraAge.isValid()||extraAge.elapsed()>4000){extraAge.restart();pollAudio();poll("GetSceneTransitionList",[this](bool ok,QJsonObject d,QString){if(!ok)return;transitionName=d.value("currentSceneTransitionName").toString();QString keep=transitionChoice->currentText();QSignalBlocker b(transitionChoice);transitionChoice->clear();for(auto v:d.value("transitions").toArray())transitionChoice->addItem(v.toObject().value("transitionName").toString());transitionChoice->setCurrentText(keep.isEmpty()?transitionName:keep);transitionLabel->setText("Current: "+transitionName);});poll("GetVideoSettings",[this](bool ok,QJsonObject d,QString){if(ok){canvasW=d.value("baseWidth").toInt();canvasH=d.value("baseHeight").toInt();updateOutline();}});}
    }
    void buildExtras(QVBoxLayout *c,QVBoxLayout *s,QVBoxLayout *u){
        replayToggle=button(c,"Start Replay Buffer",[this]{if(ready&&replayKnown)command(replayOn?"StopReplayBuffer":"StartReplayBuffer");});replaySave=button(c,"Save Replay",[this]{if(ready&&replayOn)command("SaveReplayBuffer");});button(c,"Pause / Resume Recording",[this]{if(ready&&rec)command("ToggleRecordPause");});
        auto *sr=new QHBoxLayout;s->addLayout(sr);button(sr,"+",[this]{auto n=ask("New remote scene","Scene name");if(!n.isEmpty())command("CreateScene",{{"sceneName",n}});});button(sr,"Rename",[this]{auto old=selectedScene();if(old.isEmpty())return;auto n=ask("Rename scene","New name",old);if(!n.isEmpty()&&n!=old)command("SetSceneName",{{"sceneName",old},{"newSceneName",n}});});button(sr,"Remove",[this]{auto n=selectedScene();if(!n.isEmpty()&&confirm("Delete remote scene "+n+"?"))command("RemoveScene",{{"sceneName",n}});});
        auto *ur=new QHBoxLayout;u->addLayout(ur);button(ur,"+ New",[this]{addInput(false);});button(ur,"+ Existing",[this]{addInput(true);});button(ur,"Remove",[this]{auto args=itemArgs();if(!args.isEmpty()&&confirm("Remove "+sourceName()+" from "+displayedScene+"?"))command("RemoveSceneItem",args);});auto *order=new QHBoxLayout;u->addLayout(order);for(int delta:{1,-1})button(order,delta>0?"Move up":"Move down",[this,delta]{auto args=itemArgs();if(args.isEmpty())return;int index=sources->currentItem()->data(Qt::UserRole+4).toInt()+delta;if(index<0||index>=sources->count())return;args["sceneItemIndex"]=index;command("SetSceneItemIndex",args);});button(u,"Source Properties…",[this]{editInput();});button(u,"Filters",[this]{editFilters();});
        auto *a=new QVBoxLayout(audioPanel);auto *info=new QLabel("Remote input volume and mute — meters in dBFS, faders in % linear gain. Drag a fader and release to apply.");info->setWordWrap(true);a->addWidget(info);auto *scroll=new QScrollArea;scroll->setWidgetResizable(true);audioRows=new QWidget;audioLayout=new QVBoxLayout(audioRows);audioLayout->setAlignment(Qt::AlignTop);scroll->setWidget(audioRows);a->addWidget(scroll);
        auto *st=new QVBoxLayout(statsPanel);detailStats=new QLabel("Disconnected");detailStats->setWordWrap(true);st->addWidget(detailStats);st->addStretch();
        auto *tr=new QVBoxLayout(transitionPanel);transitionLabel=new QLabel("Current transition unknown");tr->addWidget(transitionLabel);transitionChoice=new QComboBox;tr->addWidget(transitionChoice);button(tr,"Set transition",[this]{auto n=transitionChoice->currentText();if(!n.isEmpty())command("SetCurrentSceneTransition",{{"transitionName",n}});});transitionMs=new QSpinBox;transitionMs->setRange(50,20000);transitionMs->setSuffix(" ms");transitionMs->setValue(300);tr->addWidget(transitionMs);button(tr,"Set duration",[this]{command("SetCurrentSceneTransitionDuration",{{"transitionDuration",transitionMs->value()}});});tr->addStretch();
        auto *sm=new QVBoxLayout(studioPanel);studioLabel=new QLabel("Disconnected");studioLabel->setWordWrap(true);sm->addWidget(studioLabel);studioToggle=button(sm,"Enable Studio Mode",[this]{if(studioKnown)command("SetStudioModeEnabled",{{"studioModeEnabled",!studioOn}});});previewSelect=button(sm,"Set selected scene as preview",[this]{if(studioOn&&!selectedScene().isEmpty())command("SetCurrentPreviewScene",{{"sceneName",selectedScene()}});});transitionGo=button(sm,"Transition preview to program",[this]{if(studioOn&&confirm("Transition remote preview to program?"))command("TriggerStudioModeTransition");});sm->addStretch();
        auto *ed=new QVBoxLayout(editorPanel);editorLabel=new QLabel("Select a remote source");editorLabel->setWordWrap(true);ed->addWidget(editorLabel);ed->addWidget(new QLabel("Edit sources directly in Remote Preview / Remote Workspace."));auto *scrollEditor=new QScrollArea;scrollEditor->setWidgetResizable(true);scrollEditor->setMaximumHeight(250);auto *formBody=new QWidget;auto *form=new QFormLayout(formBody);scrollEditor->setWidget(formBody);ed->addWidget(scrollEditor);for(auto key:QStringList{"positionX","positionY","scaleX","scaleY","rotation","cropLeft","cropTop","cropRight","cropBottom","boundsWidth","boundsHeight"}){auto *spin=new QDoubleSpinBox;bool crop=key.startsWith("crop"),bounds=key.startsWith("bounds"),scale=key.startsWith("scale");spin->setDecimals(crop?0:scale?6:3);spin->setRange(crop||bounds?0:key=="rotation"?-360:-90000,key=="rotation"?360:crop?100000:90000);spin->setSingleStep(scale?0.05:1);spin->setKeyboardTracking(true);fields.insert(key,spin);form->addRow(key,spin);connect(spin,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double){transformDirty=true;controls();});}
        boundsChoice=new QComboBox;for(auto pair:QList<QPair<QString,QString>>{{"No bounds","OBS_BOUNDS_NONE"},{"Stretch","OBS_BOUNDS_STRETCH"},{"Scale inner","OBS_BOUNDS_SCALE_INNER"},{"Scale outer","OBS_BOUNDS_SCALE_OUTER"},{"Scale to width","OBS_BOUNDS_SCALE_TO_WIDTH"},{"Scale to height","OBS_BOUNDS_SCALE_TO_HEIGHT"},{"Max only","OBS_BOUNDS_MAX_ONLY"}})boundsChoice->addItem(pair.first,pair.second);form->addRow("Bounds type",boundsChoice);connect(boundsChoice,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int){transformDirty=true;controls();});cropBounds=new QCheckBox("Crop to bounds");form->addRow(cropBounds);connect(cropBounds,&QCheckBox::toggled,this,[this](bool){transformDirty=true;controls();});
        applyTransform=button(ed,"Apply numeric transform",[this]{auto values=fieldValues();QJsonObject changed;for(auto i=values.begin();i!=values.end();++i)if(i.value()!=initialFields.value(i.key()))changed[i.key()]=i.value();if(changed.value("boundsType").toString("OBS_BOUNDS_NONE")!="OBS_BOUNDS_NONE"){changed["boundsWidth"]=values.value("boundsWidth");changed["boundsHeight"]=values.value("boundsHeight");}commitTransform(changed);});auto *hist=new QHBoxLayout;ed->addLayout(hist);undoTransform=button(hist,"Undo",[this]{history(true);});redoTransform=button(hist,"Redo",[this]{history(false);});button(ed,"Refresh source transform",[this]{loadTransform();});

    }
public:
    QWidget *controlsPanel=new QWidget, *connectionPanel=new QWidget, *previewPanel=new QWidget, *scenesPanel=new QWidget, *sourcesPanel=new QWidget, *audioPanel=new QWidget, *statsPanel=new QWidget, *transitionPanel=new QWidget, *studioPanel=new QWidget, *editorPanel=new QWidget;
    QWidget *healthDock5() const{return healthPanel;} QWidget *productionDock5() const{return productionPanel;} QWidget *hardwareDock5() const{return hardwarePanel;} QWidget *macroDock5() const{return macroPanel;} QWidget *historyDock5() const{return historyPanel;} QWidget *updateDock5() const{return updatePanel;}
    Client(){
        host=settings.value("host","").toString();port=settings.value("port",4455).toInt();
        rememberPassword=settings.value("rememberPassword",false).toBool();if(rememberPassword)password=settings.value("password").toString();autoConnect=settings.value("autoConnect",false).toBool();autoReconnect=settings.value("autoReconnect",true).toBool();
        auto *c=new QVBoxLayout(controlsPanel);stream=new QPushButton;record=new QPushButton;stats=new QLabel("Remote state unknown");stats->setWordWrap(true);c->addWidget(stream);c->addWidget(record);c->addWidget(stats);c->addStretch();
        auto *n=new QVBoxLayout(connectionPanel);state=new QLabel("Disconnected");state->setWordWrap(true);link=new QPushButton("Connect");auto *config=new QPushButton("Remote Studio Settings…");n->addWidget(state);n->addWidget(link);n->addWidget(config);n->addStretch();
        auto *v=new QVBoxLayout(previewPanel);picture=new Picture;picture->edited=[this](QPointF d,int h,bool crop){if(!editorFrame.isNull())dragTransform(d,h,crop);};videoState=new QLabel("Disconnected");videoState->setWordWrap(true);v->addWidget(picture,1);v->addWidget(videoState);button(v,"Fullscreen Preview",[this]{if(fullDialog){fullDialog->raise();return;}auto *d=new QDialog(static_cast<QWidget*>(obs_frontend_get_main_window()));fullDialog=d;d->setAttribute(Qt::WA_DeleteOnClose);d->setWindowTitle("Remote Preview — Esc to close");auto *l=new QVBoxLayout(d);l->setContentsMargins(0,0,0,0);auto *pic=new Picture;fullPicture=pic;l->addWidget(pic);pic->setImage(editorFrame);auto *esc=new QShortcut(QKeySequence(Qt::Key_Escape),d);connect(esc,&QShortcut::activated,d,&QDialog::close);d->showFullScreen();},false);
        auto *s=new QVBoxLayout(scenesPanel);sceneState=new QLabel("Disconnected");sceneState->setWordWrap(true);scenes=new QListWidget;switchScene=new QPushButton("Switch to selected scene");s->addWidget(sceneState);s->addWidget(scenes,1);s->addWidget(switchScene);
        auto *u=new QVBoxLayout(sourcesPanel);sourceState=new QLabel("Select a remote scene");sourceState->setWordWrap(true);sources=new QListWidget;visibility=new QPushButton("Show source");locking=new QPushButton("Lock source");u->addWidget(sourceState);u->addWidget(sources,1);u->addWidget(visibility);u->addWidget(locking);
        buildExtras(c,s,u);
        buildProduction5();
        wire.message=[this](auto o){receive(o);};wire.closed=[this](QString reason,bool permanent){disconnected(reason,permanent);};
        connect(config,&QPushButton::clicked,this,[this]{showSettings();});
        connect(link,&QPushButton::clicked,this,[this]{if(ready||waiting||wantConnection){disconnectNow();return;}startConnection();});
        connect(stream,&QPushButton::clicked,this,[this]{if(!ready||!knownStream||pendingStream)return;bool wasLive=live;if(QMessageBox::question(controlsPanel,"Remote stream",wasLive?"Stop streaming on remote OBS?":"Start streaming on remote OBS?")!=QMessageBox::Yes)return;if(!ready||!knownStream||pendingStream||wasLive!=live)return;pendingStream=true;knownStream=false;request(live?"StopStream":"StartStream");controls();});
        connect(record,&QPushButton::clicked,this,[this]{if(!ready||!knownRecord||pendingRec)return;pendingRec=true;knownRecord=false;request(rec?"StopRecord":"StartRecord");controls();});
        connect(scenes,&QListWidget::currentItemChanged,this,[this]{clearSources();refreshSources();screenshot();controls();});
        connect(scenes,&QListWidget::itemDoubleClicked,this,[this](QListWidgetItem*){switchScene->click();});
        connect(switchScene,&QPushButton::clicked,this,[this]{auto name=selectedScene();if(ready&&!name.isEmpty()&&name!=programScene&&!hasPending("SetCurrentProgramScene"))request("SetCurrentProgramScene",{{"sceneName",name}});controls();});
        connect(sources,&QListWidget::currentItemChanged,this,[this]{loadTransform();controls();});sources->setContextMenuPolicy(Qt::CustomContextMenu);connect(sources,&QWidget::customContextMenuRequested,this,[this](QPoint p){auto *i=sources->itemAt(p);if(!i||!ready)return;sources->setCurrentItem(i);QMenu m;auto *v=m.addAction(visibility->text());auto *lock=m.addAction(locking->text());auto *prop=m.addAction("Properties…");auto *f=m.addAction("Filters…");auto key=itemKey();auto *a=m.exec(sources->viewport()->mapToGlobal(p));if(key!=itemKey())return;if(a==v)changeSource(false);else if(a==lock)changeSource(true);else if(a==prop)editInput();else if(a==f)editFilters();});connect(visibility,&QPushButton::clicked,this,[this]{changeSource(false);});connect(locking,&QPushButton::clicked,this,[this]{changeSource(true);});
        connect(&timer,&QTimer::timeout,this,[this]{if(waiting&&connectionAge.elapsed()>10000)connectionTimeout("Connection/authentication timed out");if(ready){bool expired=false;for(auto t:sent)if(connectionAge.elapsed()-t>10000){expired=true;break;}if(expired)connectionTimeout("Request timed out; remote state unknown");else {refresh();productionTick5();}}});timer.start(2000);controls();
        connect(&retryTimer,&QTimer::timeout,this,[this]{retryTick();});retryTimer.start(250);
        previewTimer.setTimerType(Qt::PreciseTimer);connect(&previewTimer,&QTimer::timeout,this,[this]{screenshot();});previewTimer.start(remote_preview::intervalMs(previewFps));
        auto *workspaceTimer=new QTimer(this);connect(workspaceTimer,&QTimer::timeout,this,[this]{updateWorkspace();});workspaceTimer->start(500);
        for(auto key:QStringList{"Stream","Record","Replay"}){auto *shortcut=new QShortcut(QKeySequence::fromString(settings.value("hotkey/"+key).toString(),QKeySequence::PortableText),static_cast<QWidget*>(obs_frontend_get_main_window()));shortcut->setContext(Qt::ApplicationShortcut);shortcuts.insert(key,shortcut);connect(shortcut,&QShortcut::activated,this,[this,key]{if(!remoteMode)return;if(key=="Stream"&&stream->isEnabled())stream->click();else if(key=="Record"&&record->isEnabled())record->click();else if(key=="Replay"&&replaySave->isEnabled())replaySave->click();});}
        if(autoConnect&&rememberPassword&&!host.isEmpty())QTimer::singleShot(1000,this,[this]{if(startupAttemptAllowed&&autoConnect&&rememberPassword)startConnection();});
    }
    void showSettings(){
        if(dialog){dialog->raise();dialog->activateWindow();return;}
        auto *dlg=new QDialog(static_cast<QWidget*>(obs_frontend_get_main_window()));dialog=dlg;dlg->setAttribute(Qt::WA_DeleteOnClose);dlg->setWindowTitle("OBS Remote Studio Settings");dlg->resize(560,350);auto *l=new QVBoxLayout(dlg);auto *tabs=new QTabWidget;l->addWidget(tabs);
        auto *connection=new QWidget;auto *f=new QFormLayout(connection);auto *h=new QLineEdit(host);auto *p=new QSpinBox;p->setRange(1,65535);p->setValue(port);auto *pw=new QLineEdit(password);pw->setEchoMode(QLineEdit::Password);
        auto *remember=new QCheckBox("Save password on this computer (plain text)");remember->setChecked(rememberPassword);auto *startup=new QCheckBox("Connect on OBS startup");startup->setChecked(autoConnect);startup->setEnabled(rememberPassword);auto *reconnect=new QCheckBox("Automatically retry failed connections and connection loss");reconnect->setChecked(autoReconnect);
        connect(remember,&QCheckBox::toggled,dlg,[startup](bool on){startup->setEnabled(on);if(!on)startup->setChecked(false);});
        f->addRow("OBS host",h);f->addRow("WebSocket port",p);f->addRow("Password",pw);f->addRow(remember);f->addRow(startup);f->addRow(reconnect);auto *warning=new QLabel("Trusted LAN only. Saved passwords are not encrypted. Leave password saving off to keep it only in memory.");warning->setWordWrap(true);f->addRow(warning);tabs->addTab(connection,"Connection");
        auto *hotPage=new QWidget;auto *hf=new QFormLayout(hotPage);QHash<QString,QKeySequenceEdit*> hotFields;for(auto key:QStringList{"Stream","Record","Replay"}){auto *edit=new QKeySequenceEdit(shortcuts.value(key)->key());hotFields.insert(key,edit);hf->addRow(key,edit);}hf->addRow(new QLabel("Remote shortcuts work while OBS is focused in Remote Mode; not global system hotkeys."));tabs->addTab(hotPage,"Hotkeys");
        auto *workspacePage=new QWidget;auto *wf=new QFormLayout(workspacePage);auto *wsStart=new QCheckBox("Start OBS in Remote Mode");wsStart->setChecked(startRemote);auto *wsConnect=new QCheckBox("Connect when entering Remote Mode");wsConnect->setChecked(connectInRemote);wf->addRow(wsStart);wf->addRow(wsConnect);auto *wsNote=new QLabel("Local and remote dock layouts are saved separately. Switching modes never stops a stream or recording. Native OBS menus and hotkeys remain local; use remote controls for remote outputs. Ctrl+Alt+Shift+R returns to Local Mode.");wsNote->setWordWrap(true);wf->addRow(wsNote);tabs->addTab(workspacePage,"Workspace");
        auto *previewPage=new QWidget;auto *pf=new QFormLayout(previewPage);auto *fpsChoice=new QComboBox;
        fpsChoice->addItem("Economy — 1 FPS",1);fpsChoice->addItem("Balanced — 2 FPS",2);fpsChoice->addItem("Smooth — 5 FPS",5);fpsChoice->addItem("High — 10 FPS",10);
        fpsChoice->setCurrentIndex(fpsChoice->findData(previewFps));pf->addRow("Main preview refresh",fpsChoice);
        auto *previewNote=new QLabel("Target snapshot rate, not guaranteed video FPS. Higher rates may increase remote OBS load and network traffic. The main preview pauses when hidden. Multiview and control polling are unchanged.");previewNote->setWordWrap(true);pf->addRow(previewNote);tabs->addTab(previewPage,"Preview");
        auto *about=new QLabel(QString("OBS Remote Studio %1\nLinux / Windows • C++17 / Qt6\nRemote scene selection, visibility and locking.\nNative scenes, sources, mixer, statistics, transitions and editor. No browser interface.").arg(QString::fromLatin1(remote_release::installed_tag)));about->setWordWrap(true);tabs->addTab(about,"About");
        auto *buttons=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel);l->addWidget(buttons);connect(buttons,&QDialogButtonBox::rejected,dlg,&QDialog::reject);connect(buttons,&QDialogButtonBox::accepted,this,[this,dlg,h,p,pw,remember,startup,reconnect,hotFields,wsStart,wsConnect,fpsChoice]{auto newHost=h->text().trimmed();if(newHost.contains('/')||newHost.contains('\r')||newHost.contains('\n')){QMessageBox::warning(dlg,"Invalid settings","Check OBS host.");return;}if(remember->isChecked()&&!rememberPassword&&QMessageBox::warning(dlg,"Save password?","The WebSocket password will be saved unencrypted in your user settings. Continue?",QMessageBox::Yes|QMessageBox::No)!=QMessageBox::Yes)return;bool changed=host!=h->text().trimmed()||port!=p->value()||password!=pw->text();if(changed)disconnectNow();host=h->text().trimmed();port=p->value();password=pw->text();rememberPassword=remember->isChecked();autoConnect=startup->isChecked();autoReconnect=reconnect->isChecked();settings.setValue("host",host);settings.setValue("port",port);settings.setValue("rememberPassword",rememberPassword);settings.setValue("autoConnect",autoConnect);settings.setValue("autoReconnect",autoReconnect);if(rememberPassword)settings.setValue("password",password);else settings.remove("password");for(auto key:hotFields.keys()){auto seq=hotFields.value(key)->keySequence();shortcuts.value(key)->setKey(seq);settings.setValue("hotkey/"+key,seq.toString(QKeySequence::PortableText));}startRemote=wsStart->isChecked();connectInRemote=wsConnect->isChecked();settings.setValue("workspace/startRemote",startRemote);settings.setValue("workspace/connect",connectInRemote);previewFps=remote_preview::normalizeFps(fpsChoice->currentData().toInt());settings.setValue("preview/fps",previewFps);previewTimer.setInterval(remote_preview::intervalMs(previewFps));settings.sync();if(!autoReconnect&&!ready&&!waiting&&wantConnection)disconnectNow();controls();dlg->accept();});
        dlg->show();
    }
    // Only workspace presentation changes. Never destroy or replace the underlying OBS preview object.
    bool isRemoteDock(QDockWidget *dock) const {return dock->objectName().startsWith("obs-remote-studio-");}
    bool isLocalDock(QDockWidget *dock) const {return QStringList{"scenesDock","sourcesDock","mixerDock","transitionsDock","controlsDock"}.contains(dock->objectName());}
    void setWorkspace(bool on){
        auto *main=workspaceMain.data();if(!main||workspaceChanging||on==remoteMode)return;
        workspaceChanging=true;
        if(on){
            if(!main->centralWidget()){workspaceChanging=false;return;}
            localLayout=main->saveState();settings.setValue("workspace/localLayout",localLayout);
            // Save recovery state before changing anything. OBS may persist its own layout on exit.
            settings.setValue("workspace/interrupted",true);settings.setValue("workspace/cleanExit",false);settings.sync();
            originalCenter=main->takeCentralWidget();
            auto *stack=new QStackedWidget(main);workspaceStack=stack;stack->setObjectName("obsRemoteWorkspaceStack");
            stack->addWidget(originalCenter.data());
            auto *page=new QWidget;remoteCenter=page;auto *l=new QVBoxLayout(page);l->setContentsMargins(6,6,6,6);
            auto *top=new QHBoxLayout;auto *title=new QLabel("REMOTE WORKSPACE");top->addWidget(title,1);auto *back=new QPushButton("Return to Local Mode");top->addWidget(back);l->addLayout(top);
            workspacePicture=new Picture;workspacePicture->edited=[this](QPointF d,int h,bool crop){if(remoteMode&&!editorFrame.isNull())dragTransform(d,h,crop);};l->addWidget(workspacePicture.data(),1);
            auto *bottom=new QHBoxLayout;auto *cfg=new QPushButton("Remote Settings");bottom->addWidget(cfg);bottom->addStretch();l->addLayout(bottom);workspaceStatus=new QLabel;workspaceStatus->setWordWrap(true);l->addWidget(workspaceStatus.data());
            connect(back,&QPushButton::clicked,this,[this]{setWorkspace(false);});connect(cfg,&QPushButton::clicked,this,[this]{showSettings();});
            stack->addWidget(page);main->setCentralWidget(stack);stack->setCurrentWidget(page);remoteMode=true;
            localStatusBar=main->findChild<QStatusBar*>(QString(),Qt::FindDirectChildrenOnly);if(localStatusBar){localStatusWasHidden=localStatusBar->isHidden();localStatusBar->hide();}
            auto saved=settings.value("workspace/remoteLayout").toByteArray();bool restored=!saved.isEmpty()&&main->restoreState(saved);
            for(auto *dock:main->findChildren<QDockWidget*>(QString(),Qt::FindDirectChildrenOnly)){
                if(isLocalDock(dock)||dock->objectName()=="obs-remote-studio-preview")dock->hide();
                else if(!restored&&isRemoteDock(dock)){
                    const auto name=dock->objectName();bool primary=QStringList{"obs-remote-studio-scenes","obs-remote-studio-sources","obs-remote-studio-controls","obs-remote-studio-audio","obs-remote-studio-connection"}.contains(name);
                    dock->setVisible(primary);
                }
            }
            if(connectInRemote&&!host.isEmpty())startConnection();
            workspacePicture->setImage(editorFrame);updateOutline();screenshot();
            updateWorkspace();
        }else{
            settings.setValue("workspace/remoteLayout",main->saveState());
            remoteMode=false;
            // Take both widgets out of the temporary stack before deleting it.
            if(workspaceStack&&main->centralWidget()==workspaceStack.data()&&originalCenter){
                auto *stack=workspaceStack.data();auto *original=originalCenter.data();main->takeCentralWidget();stack->removeWidget(original);original->setParent(nullptr);main->setCentralWidget(original);original->show();delete stack;
            }else if(originalCenter){blog(LOG_WARNING,"[obs-remote-studio] Central widget changed externally; not replacing another plugin's widget");}
            workspaceStack=nullptr;originalCenter=nullptr;remoteCenter=nullptr;workspacePicture=nullptr;workspaceStatus=nullptr;
            if(!localLayout.isEmpty())main->restoreState(localLayout);
            if(localStatusBar)localStatusBar->setVisible(!localStatusWasHidden);localStatusBar=nullptr;
            settings.setValue("workspace/interrupted",false);settings.sync();
        }
        if(workspaceBar)workspaceBar->show();
        if(workspaceAction){QSignalBlocker blocker(workspaceAction.data());workspaceAction->setChecked(remoteMode);workspaceAction->setText(remoteMode?"Return to Local Mode":"Enter Remote Mode");}
        workspaceChanging=false;
    }
    void setupWorkspace(QAction *action){
        workspaceMain=qobject_cast<QMainWindow*>(static_cast<QWidget*>(obs_frontend_get_main_window()));if(!workspaceMain||!action)return;
        workspaceAction=action;action->setCheckable(true);action->setText("Enter Remote Mode");
        auto *bar=new QToolBar("OBS Remote Workspace",workspaceMain.data());workspaceBar=bar;bar->setObjectName("obsRemoteWorkspaceToolbar");bar->setMovable(false);bar->setFloatable(false);bar->addAction(action);workspaceMain->addToolBar(Qt::TopToolBarArea,bar);
        connect(action,&QAction::toggled,this,[this](bool on){setWorkspace(on);if(workspaceAction&&workspaceAction->isChecked()!=remoteMode){QSignalBlocker b(workspaceAction.data());workspaceAction->setChecked(remoteMode);}});
        auto *escape=new QShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+Shift+R")),workspaceMain.data());escape->setContext(Qt::ApplicationShortcut);shortcuts.insert("ReturnLocal",escape);connect(escape,&QShortcut::activated,this,[this]{setWorkspace(false);});
        bool recoveredAfterCrash=settings.value("workspace/interrupted",false).toBool()&&!settings.value("workspace/cleanExit",false).toBool();
        if(settings.value("workspace/interrupted",false).toBool()){auto layout=settings.value("workspace/localLayout").toByteArray();if(!layout.isEmpty())workspaceMain->restoreState(layout);settings.setValue("workspace/interrupted",false);settings.sync();}
        if(!settings.value("workspace/initialized",false).toBool()){
            bool haveRemote=false;for(auto *dock:workspaceMain->findChildren<QDockWidget*>(QString(),Qt::FindDirectChildrenOnly))if(isRemoteDock(dock)&&!dock->isHidden())haveRemote=true;
            if(haveRemote)settings.setValue("workspace/remoteLayout",workspaceMain->saveState());
            for(auto *dock:workspaceMain->findChildren<QDockWidget*>(QString(),Qt::FindDirectChildrenOnly))if(isRemoteDock(dock))dock->hide();
            settings.setValue("workspace/initialized",true);settings.sync();
        }
        bar->show();
        if(startRemote&&!recoveredAfterCrash)QTimer::singleShot(800,this,[this]{setWorkspace(true);});
    }
    void shutdownWorkspace(){bool wasRemote=remoteMode;setWorkspace(false);if(wasRemote){settings.setValue("workspace/interrupted",true);settings.setValue("workspace/cleanExit",true);settings.sync();}if(workspaceBar)delete workspaceBar.data();workspaceBar=nullptr;}
    ~Client() override {closeSession5("Client closed; end unknown");shutdownWorkspace();for(auto shortcut:shortcuts)if(shortcut)delete shortcut.data();shortcuts.clear();if(fullDialog)delete fullDialog.data();if(dialog)delete dialog.data();timer.stop();previewTimer.stop();retryTimer.stop();wire.message={};wire.closed={};wire.abort();}
};

struct DockEntry { const char *id; const char *title; QPointer<QWidget> widget; bool registered=false; };
static QList<DockEntry> docks;
static Client *client=nullptr;
static QPointer<QAction> settingsAction, remoteOnlyAction;
static void removeDocks(){
    if(client)client->shutdownWorkspace();
    if(settingsAction){delete settingsAction.data();settingsAction=nullptr;}if(remoteOnlyAction){delete remoteOnlyAction.data();remoteOnlyAction=nullptr;}
    // Stop client processes and timers before removing any views they reference.
    delete client;client=nullptr;
    for(auto &entry:docks){if(entry.registered)obs_frontend_remove_dock(entry.id);if(entry.widget)delete entry.widget.data();}
    docks.clear();
}
static void frontendEvent(enum obs_frontend_event event,void*){
    if(event==OBS_FRONTEND_EVENT_FINISHED_LOADING&&!client){
        client=new Client;
        docks={{"obs-remote-studio-controls","Remote Controls",client->controlsPanel},
               {"obs-remote-studio-connection","Remote Connection",client->connectionPanel},
               {"obs-remote-studio-preview","Remote Preview",client->previewPanel},
               {"obs-remote-studio-scenes","Remote Scenes",client->scenesPanel},
               {"obs-remote-studio-sources","Remote Sources",client->sourcesPanel},
               {"obs-remote-studio-audio","Remote Audio Mixer",client->audioPanel},
               {"obs-remote-studio-stats","Remote Statistics",client->statsPanel},
               {"obs-remote-studio-transitions","Remote Transitions",client->transitionPanel},
               {"obs-remote-studio-mode","Remote Studio Mode",client->studioPanel},
               {"obs-remote-studio-editor","Remote Scene Editor",client->editorPanel},
               {"obs-remote-studio-health","Remote Health and Readiness",client->healthDock5()},
               {"obs-remote-studio-production","Remote Multiview and Profiles",client->productionDock5()},
               {"obs-remote-studio-hardware","Remote Hardware Manager",client->hardwareDock5()},
               {"obs-remote-studio-macros","Remote Macro Pad",client->macroDock5()},
               {"obs-remote-studio-history","Remote Session History",client->historyDock5()},
               {"obs-remote-studio-updates","Remote Update Checker",client->updateDock5()}};
        for(auto &entry:docks){entry.registered=obs_frontend_add_dock_by_id(entry.id,entry.title,entry.widget.data());if(!entry.registered){blog(LOG_ERROR,"[obs-remote-studio] Could not register dock %s",entry.id);removeDocks();return;}}
        settingsAction=static_cast<QAction*>(obs_frontend_add_tools_menu_qaction("OBS Remote Studio Settings"));
        if(settingsAction)QObject::connect(settingsAction.data(),&QAction::triggered,client,[]{if(client)client->showSettings();});remoteOnlyAction=static_cast<QAction*>(obs_frontend_add_tools_menu_qaction("Enter Remote Mode"));if(remoteOnlyAction)client->setupWorkspace(remoteOnlyAction.data());
    }
    if(event==OBS_FRONTEND_EVENT_EXIT){removeDocks();}
}
extern "C" bool obs_module_load(void){obs_frontend_add_event_callback(frontendEvent,nullptr);blog(LOG_INFO,"[obs-remote-studio] %s loaded",remote_release::installed_tag);return true;}
extern "C" void obs_module_unload(void){obs_frontend_remove_event_callback(frontendEvent,nullptr);removeDocks();}
