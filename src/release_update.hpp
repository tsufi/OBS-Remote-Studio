// SPDX-License-Identifier: GPL-2.0-or-later
// Included within Client; the detached helper alone replaces a binary after OBS exits.
    QPushButton *updateBrowser5=nullptr, *updateDownload5=nullptr, *updateCheck5=nullptr;
    QPushButton *updateInstall5=nullptr,*updateLog5=nullptr;
    QComboBox *updateVersions5=nullptr;
    std::vector<ors_github::ReleaseChoice> updateCatalog5;
    bool updateCatalogLimited5=false;
    bool updateQueued5=false;
    QCheckBox *updateRestart5=nullptr;
    bool updateRestartJob5=false,updateCloseAttempted5=false;
    QElapsedTimer updateJobAge5;
    QString updateCleanupPath5;
    int updateCleanupAttempts5=0;
    QProgressBar *updateProgress5=nullptr;
    QTextBrowser *updateNotes5=nullptr;
    QUrl updateBrowserUrl5, updatePackageUrl5, updateManifestUrl5;
    QString updatePackageName5, updateDigest5;
    qint64 updatePackageSize5=0;
    using UpdateDone5=std::function<void(bool,QByteArray,QString)>;
    QString installedVersion5() const { return QString::fromLatin1(remote_release::installed_tag); }
    QString platform5() const { return QString::fromStdString(remote_release::platform(QSysInfo::kernelType().toStdString(),QSysInfo::productType().toStdString(),QSysInfo::currentCpuArchitecture().toStdString())); }
    bool localOutputActive5() const {
        return obs_frontend_streaming_active()||obs_frontend_recording_active()||obs_frontend_replay_buffer_active()||obs_frontend_virtualcam_active();
    }
    QString updateTarget5() const {
#if defined(Q_OS_LINUX) || defined(Q_OS_WIN)
        const char *path=obs_get_module_binary_path(obs_current_module());
        if(!path)return {};
        QFileInfo info(QString::fromUtf8(path));
        auto target=info.canonicalFilePath();
        if(target.isEmpty()||info.isSymLink()||!info.isFile()||!info.isWritable()||!QFileInfo(info.absolutePath()).isWritable())return {};
        target=QDir::fromNativeSeparators(target);
#ifdef Q_OS_WIN
        if(!target.endsWith("/obs-remote-studio/obs-remote-studio.dll",Qt::CaseInsensitive))return {};
#else
        if(!target.endsWith("/obs-remote-studio/bin/64bit/obs-remote-studio.so"))return {};
#endif
        return target;
#else
        return {};
#endif
    }
    QString updateHelper5() const {
        auto target=updateTarget5();if(target.isEmpty())return {};
        QDir root=QFileInfo(target).absoluteDir();
#ifdef Q_OS_WIN
        QFileInfo helper(root.filePath("updater/obs-remote-studio-updater.exe"));
#else
        if(!root.cdUp()||!root.cdUp())return {};
        QFileInfo helper(root.filePath("updater/obs-remote-studio-updater"));
#endif
        return helper.isFile()&&!helper.isSymLink()&&helper.isExecutable()?helper.absoluteFilePath():QString();
    }
    QString lastUpdateLog5() const {
        const auto path=settings.value("production/updateJobLog").toString();
        QFile f(path);
        if(!path.isEmpty()&&f.open(QIODevice::ReadOnly)){
            auto log=QString::fromUtf8(f.read(16384));return log.replace("\r\n","\n");
        }
        if(path.isEmpty()||path==settings.value("production/updateLastResultPath").toString())
            return settings.value("production/updateLastResult").toString();
        return {};
    }
    void cleanupFinishedUpdate5() {
        if(updateQueued5)return;
        const auto path=settings.value("production/updateJobLog").toString();
        if(path.isEmpty())return;
        if(path!=updateCleanupPath5){updateCleanupPath5=path;updateCleanupAttempts5=0;}
        if(updateCleanupAttempts5>=3)return;
        QFileInfo info(path);
        if(info.fileName()!="result.log"||!info.isFile()||info.isSymLink()||info.size()>16384)return;
        const auto job=info.absolutePath();
        const auto root=QFileInfo(QDir::tempPath()).canonicalFilePath();
        if(root.isEmpty()||QFileInfo(job).absolutePath()!=root||!QFileInfo(job).fileName().startsWith("ors-update-"))return;
        QFile file(path);if(!file.open(QIODevice::ReadOnly))return;
        const auto raw=file.read(16385);file.close();
        if(raw.size()>16384)return;
        auto text=QString::fromUtf8(raw);text.replace("\r\n","\n");
        if(!text.contains("RESULT=SUCCESS\n")||!text.endsWith("JOB=FINISHED\n")||text.contains("CLEANUP=WARNING")||text.contains("Updater refused:"))return;
        const auto helper=updateHelper5();if(helper.isEmpty())return;
        // Persist the result before deleting the job. A settings write failure
        // must never lose the only copy of the log.
        settings.setValue("production/updateLastResult",text);
        settings.setValue("production/updateLastResultPath",path);settings.sync();
        if(settings.status()!=QSettings::NoError)return;
        ++updateCleanupAttempts5;
        const auto hash=QString::fromLatin1(QCryptographicHash::hash(raw,QCryptographicHash::Sha256).toHex());
        QProcess cleaner;cleaner.start(helper,QStringList{"--cleanup-finished-job",root,job,hash});
        if(!cleaner.waitForStarted(1000)||!cleaner.waitForFinished(1500)||cleaner.exitStatus()!=QProcess::NormalExit||cleaner.exitCode()!=0)return;
        settings.remove("production/updateJobLog");settings.remove("production/updateLastResultPath");settings.sync();
        updateButtons5();
    }
    void showUpdateLog5() {
        const auto log=lastUpdateLog5();
        updateState->setText(log.isEmpty()?"No updater result available.":log);
    }
    void pollUpdateJob5() {
        if(!updateQueued5)return;
        auto log=lastUpdateLog5();
        if(log.contains("RESULT=SUCCESS\n")||log.contains("Updater refused:")){
            updateQueued5=false;updateBusy5=false;
            updateState->setText(log.isEmpty()?"No result received. Inspect the updater log before retrying.":log);
            updateButtons5();return;
        }
        if(updateJobAge5.elapsed()>330000){updateState->setText("No terminal updater result yet. Do not retry until you have inspected the helper log.\nLog: "+settings.value("production/updateJobLog").toString());return;}
        if(log.contains("READY\n")){
            auto path=settings.value("production/updateJobLog").toString();
            if(!updateRestartJob5){updateState->setText("Verified update job ready. Close OBS normally within five minutes. Do not start another stream or reopen OBS until the updater finishes.\nLog: "+path);return;}
            if(updateCloseAttempted5)return;
            updateCloseAttempted5=true;
            updateState->setText("Verified job ready. Requesting normal OBS shutdown; restart only after successful replacement.\nLog: "+path);
            QTimer::singleShot(0,this,[this,path]{
                if(!updateQueued5)return;
                auto log=lastUpdateLog5();
                if(log.contains("Updater refused:")||log.contains("RESULT=SUCCESS\n"))return;
                if(localOutputActive5()){updateState->setText("Automatic shutdown skipped: local output active. Stop outputs and close OBS normally within five minutes, or let the job time out.\nLog: "+path);return;}
                auto *main=static_cast<QWidget*>(obs_frontend_get_main_window());
                if(!main){updateState->setText("Cannot request normal shutdown. Close OBS manually within five minutes.\nLog: "+path);return;}
                // Normal OBS close event, not quit(), terminate(), or a forced kill.
                // OBS may ask for confirmation or refuse to close; the helper times out.
                main->close();
            });
        }
    }
    bool queueUpdateJob5(const std::shared_ptr<QTemporaryDir> &job,QStringList args,bool restart=false) {
        cleanupFinishedUpdate5();
        const auto oldLog=settings.value("production/updateJobLog").toString();
        if(!oldLog.isEmpty()&&QFileInfo::exists(oldLog)){
            auto old=lastUpdateLog5();
            if(!old.contains("RESULT=SUCCESS\n")&&!old.contains("Updater refused:")){
                finishUpdateDownload5("Previous updater outcome is unknown. Inspect its log and ensure the helper has stopped before another update: "+oldLog);return false;
            }
        }
        if(localOutputActive5()){finishUpdateDownload5("Stop local streaming, recording, replay buffer and virtual camera before updating.");return false;}
        auto helper=updateHelper5();if(helper.isEmpty()){finishUpdateDownload5("Updater helper missing or installation is not writable. Install the matching helper manually first.");return false;}
        {
            QProcess probe;probe.start(helper,QStringList{"--paired-release-support"});
            if(!probe.waitForStarted(1000)||!probe.waitForFinished(1500)||probe.exitStatus()!=QProcess::NormalExit||probe.exitCode()!=0){finishUpdateDownload5("Matching paired-release helper required. Close OBS and install the new helper manually first.");return false;}
        }
#ifdef Q_OS_WIN
        {
            QProcess probe;probe.start(helper,QStringList{"--handoff-support"});
            if(!probe.waitForStarted(1000)||!probe.waitForFinished(1500)||probe.exitStatus()!=QProcess::NormalExit||probe.exitCode()!=0){finishUpdateDownload5("Matching Windows handoff-capable helper required. Close OBS and install the new helper manually first.");return false;}
        }
        if(restart && !orsWindowsPlainLaunch()){
            finishUpdateDownload5("Automatic restart requires OBS launched without custom arguments. Uncheck automatic restart and close OBS manually.");return false;
        }
#endif
        if(restart){
            QProcess probe;probe.start(helper,QStringList{"--restart-support"});
            if(!probe.waitForStarted(1000)||!probe.waitForFinished(1500)||probe.exitStatus()!=QProcess::NormalExit||probe.exitCode()!=0){finishUpdateDownload5("Matching restart-capable helper required. Close OBS and install the new helper manually first, or uncheck automatic restart.");return false;}
            args<<"--restart";
#ifdef Q_OS_WIN
            // Capture OBS's current working directory, not the helper's job directory.
            args<<QDir::cleanPath(QDir::currentPath());
#endif
        }
        // Launch a verified copy, never the installed executable that the job
        // must replace. QFile::copy refuses an existing destination.
        const auto runner=job->filePath(QFileInfo(helper).fileName());
        QFile source(helper);QCryptographicHash before(QCryptographicHash::Sha256);
        if(!source.open(QIODevice::ReadOnly)||source.size()<=0||source.size()>64*1024*1024||!before.addData(&source)){
            finishUpdateDownload5("Cannot verify installed updater helper.");return false;
        }
        source.close();
        if(!QFile::copy(helper,runner)) {finishUpdateDownload5("Cannot create temporary updater copy.");return false;}
        QFile copy(runner);QCryptographicHash after(QCryptographicHash::Sha256);
        if(!copy.open(QIODevice::ReadOnly)||copy.size()<=0||copy.size()>64*1024*1024||!after.addData(&copy)||before.result()!=after.result()||!QFileInfo(runner).isExecutable()){
            finishUpdateDownload5("Temporary updater verification failed.");return false;
        }
        copy.close();
        auto log=job->filePath("result.log");QProcess process;process.setProgram(runner);process.setArguments(args);
        process.setWorkingDirectory(job->path());process.setProcessChannelMode(QProcess::MergedChannels);process.setStandardInputFile(QProcess::nullDevice());process.setStandardOutputFile(log);
        if(!process.startDetached()){finishUpdateDownload5("Could not start updater helper.");return false;}
        job->setAutoRemove(false);settings.setValue("production/updateJobLog",log);settings.sync();
        updateRestartJob5=restart;updateCloseAttempted5=false;updateQueued5=true;updateBusy5=true;updateJobAge5.restart();updateProgress5->hide();updateButtons5();
        updateState->setText("Preparing updater. Wait for the READY message before closing OBS.\nLog: "+log);return true;
    }
    void updateButtons5() {
        updateCheck5->setEnabled(!updateBusy5);
        updateChannel->setEnabled(!updateBusy5);
        updateVersions5->setEnabled(!updateBusy5&&!updateCatalog5.empty());
        updateBrowser5->setEnabled(!updateBusy5 && !updateBrowserUrl5.isEmpty());
        updateDownload5->setEnabled(!updateBusy5 && !updatePackageUrl5.isEmpty() && (!updateDigest5.isEmpty() || !updateManifestUrl5.isEmpty()));
        const bool helper=!updateHelper5().isEmpty();
        updateInstall5->setEnabled(!updateBusy5&&helper&&updateDownload5->isEnabled());
        if(updateRestart5)updateRestart5->setEnabled(!updateBusy5&&helper);
        updateLog5->setEnabled(!settings.value("production/updateJobLog").toString().isEmpty()||!settings.value("production/updateLastResult").toString().isEmpty());
    }
    void resetUpdateSelection5() {
        updateBrowserUrl5=QUrl(); updatePackageUrl5=QUrl(); updateManifestUrl5=QUrl();
        updatePackageName5.clear(); updateDigest5.clear(); updatePackageSize5=0;
        updateCatalog5.clear();updateCatalogLimited5=false;
        {QSignalBlocker block(updateVersions5);updateVersions5->clear();}
        updateInstall5->setText("Install selected version");
        updateNotes5->clear(); updateProgress5->hide(); updateButtons5();
        updateState->setText("Installed: "+installedVersion5()+"\nCheck for updates.");
    }
    QString updateHttpError5(int code, const QString &fallback) const {
        if(code==401) return "GitHub public release access denied (HTTP 401).";
        if(code==403) return "Access forbidden or API rate limit reached (HTTP 403).";
        if(code==404) return "Public GitHub repository or release not available (HTTP 404).";
        if(code==429) return "API rate limit reached (HTTP 429). Try again later.";
        if(code>=300&&code<400) return "Unexpected or unsafe redirect (HTTP "+QString::number(code)+").";
        if(code>0) return "HTTP "+QString::number(code)+": "+fallback;
        return "Network error: "+fallback;
    }
    // Bounded, unauthenticated HTTPS GET; only GitHub asset CDN redirects are allowed.
    void fetchUpdate5(const QUrl &url,const QByteArray &accept,qint64 limit,int redirects,bool progress,UpdateDone5 done) {
        if(!ors_github::httpsOnly(url)){done(false,{},"Unsafe update URL refused.");return;}
        QNetworkRequest req(url);
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
        req.setTransferTimeout(20000);
        req.setRawHeader("User-Agent","OBS-Remote-Studio"); req.setRawHeader("Accept",accept);
        req.setAttribute(QNetworkRequest::AuthenticationReuseAttribute,QNetworkRequest::Manual);
        auto *reply=updateNetwork->get(req);
        auto bytes=std::make_shared<QByteArray>(); auto tooBig=std::make_shared<bool>(false);
        connect(reply,&QNetworkReply::readyRead,this,[reply,bytes,tooBig,limit]{
            if(reply->bytesAvailable()>limit-bytes->size()) {*tooBig=true;reply->abort();return;}
            bytes->append(reply->readAll());
        });
        if(progress) connect(reply,&QNetworkReply::downloadProgress,this,[this](qint64 received,qint64 total){
            if(total>0){updateProgress5->setRange(0,100);updateProgress5->setValue(qBound(0,int(100.0*received/total),100));}
            else updateProgress5->setRange(0,0);
        });
        connect(reply,&QNetworkReply::finished,this,[this,reply,bytes,tooBig,limit,redirects,progress,done,accept]{
            int code=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            QUrl next=reply->url().resolved(reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl());
            auto redirect=reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
            auto error=reply->error(); auto reason=reply->errorString();
            if(reply->bytesAvailable()>limit-bytes->size()) *tooBig=true;
            if(!*tooBig) bytes->append(reply->readAll());
            reply->deleteLater();
            if(*tooBig){done(false,{},"Response exceeds the download size limit.");return;}
            if(code>=300&&code<400&&!redirect.isEmpty()) {
                if(redirects>0&&ors_github::downloadRedirect(next)) {
                    fetchUpdate5(next,accept,limit,redirects-1,progress,done);return;
                }
            }
            if(error!=QNetworkReply::NoError||code!=200){done(false,{},updateHttpError5(code,reason));return;}
            done(true,*bytes,{});
        });
    }
    void selectUpdateVersion5(int index) {
        if(updateBusy5||index<0||static_cast<std::size_t>(index)>=updateCatalog5.size())return;
        const auto &selected=updateCatalog5[static_cast<std::size_t>(index)];
        const auto installed=remote_release::parse(remote_release::installed_tag);
        if(!installed)return;
        updateBrowserUrl5=selected.package;updatePackageUrl5=selected.package;updateManifestUrl5=selected.manifest;
        updatePackageName5=selected.name;updateDigest5=selected.digest;updatePackageSize5=selected.size;
        const auto &latest=updateCatalog5.front();
        updateState->setText("Installed: "+installedVersion5()+"\nLatest installable: "+latest.tag+
            (latest.version>*installed?" — update available":" — no newer version")+
            "\nSelected: "+selected.tag+"\nPlatform: "+platform5()+" x64\nPackage: "+selected.name+
            "\nSHA-256 verification available."+(updateCatalogLimited5?"\nCatalog limited to the first 500 releases.":""));
        updateNotes5->document()->setMarkdown(selected.notes,QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML);
        updateInstall5->setText(ors_github::versionAction(selected.version,*installed)+" "+selected.tag);
        updateButtons5();
    }
    void fetchUpdateCatalog5(int channel,int page,QJsonArray releases) {
        fetchUpdate5(ors_github::releasesUrl(page),"application/json",4*1024*1024,0,false,[this,channel,page,releases](bool ok,QByteArray raw,QString err) mutable {
            if(!ok){finishUpdateDownload5("Update check failed: "+err);return;}
            QJsonParseError error;auto doc=QJsonDocument::fromJson(raw,&error);
            if(error.error!=QJsonParseError::NoError||!doc.isArray()){finishUpdateDownload5("Invalid release list JSON.");return;}
            const auto entries=doc.array();
            if(entries.size()>50){finishUpdateDownload5("Unexpected release page size.");return;}
            for(auto entry:entries)releases.append(entry);
            if(entries.size()==50&&page<10){fetchUpdateCatalog5(channel,page+1,releases);return;}
            updateCatalogLimited5=entries.size()==50&&page==10;
            const auto installed=remote_release::parse(remote_release::installed_tag);
            if(!installed){finishUpdateDownload5("Invalid installed version.");return;}
            updateCatalog5=ors_github::releaseCatalog(releases,platform5(),channel);
            if(updateCatalog5.empty()){finishUpdateDownload5("No matching published release with a verified package for this platform and channel.");return;}
            {
                QSignalBlocker block(updateVersions5);
                for(const auto &choice:updateCatalog5){
                    QString label=choice.tag;
                    if(choice.version==*installed)label+=" (installed version)";
                    if(&choice==&updateCatalog5.front())label+=" (latest installable)";
                    updateVersions5->addItem(label);
                }
                updateVersions5->setCurrentIndex(0);
            }
            updateBusy5=false;selectUpdateVersion5(0);
        });
    }
    void checkUpdate5(){
        if(updateBusy5)return;
        resetUpdateSelection5();updateBusy5=true;updateButtons5();updateState->setText("Checking GitHub release history…");
        fetchUpdateCatalog5(updateChannel->currentIndex(),1,{});
    }
    void finishUpdateDownload5(const QString &message) {updateBusy5=false;updateProgress5->hide();updateState->setText(message);updateButtons5();}
    using VerifiedSaved5=std::function<void(QString)>;
    void downloadUpdateBytes5(const QString &file,const QString &digest,VerifiedSaved5 saved={}) {
        if(updatePackageSize5<=0){finishUpdateDownload5("Package size missing, invalid or exceeds 64 MiB; download refused.");return;}
        updateState->setText("Downloading "+updatePackageName5+"…");updateProgress5->setRange(0,0);updateProgress5->show();
        fetchUpdate5(updatePackageUrl5,"application/octet-stream",updatePackageSize5,5,true,[this,file,digest,saved](bool ok,QByteArray data,QString err){
            if(!ok){finishUpdateDownload5("Download failed: "+err);return;}
            if(data.size()!=updatePackageSize5||QString::fromLatin1(QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex())!=digest){finishUpdateDownload5("Download rejected: size or SHA-256 mismatch. No file saved.");return;}
            QSaveFile out(file);out.setDirectWriteFallback(false);
            if(!out.open(QIODevice::WriteOnly)||out.write(data)!=data.size()||!out.commit()){finishUpdateDownload5("Could not save verified package: "+out.errorString());return;}
            if(saved){saved(digest);return;}
            finishUpdateDownload5("SHA-256 verified. Saved: "+file+"\nNot installed. Close OBS before manually installing this package.");
        });
    }
    void downloadUpdate5(){
        if(updateBusy5||updatePackageUrl5.isEmpty()||(updateDigest5.isEmpty()&&updateManifestUrl5.isEmpty()))return;
        updateBusy5=true;updateButtons5();
        auto file=QFileDialog::getSaveFileName(updatePanel,"Save verified plugin package",QDir(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)).filePath(updatePackageName5),"ZIP archive (*.zip)");
        if(file.isEmpty()){updateBusy5=false;updateButtons5();return;}
        if(!file.endsWith(".zip",Qt::CaseInsensitive)){finishUpdateDownload5("Save the package as a .zip file.");return;}
        downloadUpdateTo5(file);
    }
    void downloadUpdateTo5(const QString &file,VerifiedSaved5 saved={}) {
        if(!updateDigest5.isEmpty()){downloadUpdateBytes5(file,updateDigest5,saved);return;}
        updateState->setText("Downloading checksum manifest…");
        fetchUpdate5(updateManifestUrl5,"application/octet-stream",64*1024,5,false,[this,file,saved](bool ok,QByteArray raw,QString err){
            if(!ok){finishUpdateDownload5("Checksum download failed: "+err);return;}
            auto hash=remote_release::manifest_sha256(raw.toStdString(),updatePackageName5.toStdString());
            if(!hash){finishUpdateDownload5("Checksum missing, invalid or duplicated; package not downloaded.");return;}
            downloadUpdateBytes5(file,QString::fromStdString(*hash),saved);
        });
    }
    void installUpdate5() {
        if(updateBusy5||!updateInstall5->isEnabled())return;
        const auto index=updateVersions5->currentIndex();
        if(index<0||static_cast<std::size_t>(index)>=updateCatalog5.size())return;
        const auto installed=remote_release::parse(remote_release::installed_tag);
        if(!installed)return;
        const auto selected=updateCatalog5[static_cast<std::size_t>(index)];
        if(localOutputActive5()){updateState->setText("Stop local streaming, recording, replay buffer and virtual camera before updating.");return;}
        const bool restart=updateRestart5->isChecked();
        QString message=ors_github::versionAction(selected.version,*installed)+" "+selected.tag+" using "+updatePackageName5+"? Both the plugin and its updater will be installed. Recovery copies are kept only until installation succeeds. Older versions can be downloaded again from GitHub. ";
        if(selected.version<*installed)message+="\nOlder versions may not understand newer settings or support your OBS version. ";
        message+=restart?"After verification, OBS will be asked to close normally and will relaunch only after successful installation. Custom OBS launch arguments are not supported.":"Wait for READY, then close OBS normally. Do not reopen OBS until the updater finishes. No automatic restart.";
        updateBusy5=true;updateButtons5();
        if(QMessageBox::question(updatePanel,"Install selected plugin version",message,QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes){updateBusy5=false;updateButtons5();return;}
        auto job=std::make_shared<QTemporaryDir>(QDir::tempPath()+"/ors-update-XXXXXX");
        if(!job->isValid()){finishUpdateDownload5("Cannot create private updater directory.");return;}
        const auto target=updateTarget5();if(target.isEmpty()){finishUpdateDownload5("Cannot identify writable installed plugin.");return;}
        const auto zip=job->filePath("package.zip");
        updateBusy5=true;updateButtons5();
        downloadUpdateTo5(zip,[this,job,zip,target,restart](QString digest){
            if(updateTarget5()!=target){finishUpdateDownload5("Installed plugin location changed; update cancelled.");return;}
            queueUpdateJob5(job,{"--install-release-after-obs",QString::number(QCoreApplication::applicationPid()),"300000",zip,digest,target},restart);
        });
    }
    void buildUpdate5(){
        auto *up=new QVBoxLayout(updatePanel);
        // Discard the obsolete source setting; never read it into a network request.
        settings.remove("production/updateApi");
        up->addWidget(new QLabel("Update source: GitHub — tsufi/OBS-Remote-Studio"));
        updateChannel=new QComboBox;updateChannel->addItems({"Stable","Beta"});
        updateChannel->setCurrentText(settings.value("production/updateChannel","Beta").toString()=="Stable"?"Stable":"Beta");
        settings.setValue("production/updateChannel",updateChannel->currentText());
        up->addWidget(updateChannel);
        up->addWidget(new QLabel("Available versions (newest first)"));
        updateVersions5=new QComboBox;up->addWidget(updateVersions5);
        updateState=new QLabel;updateState->setTextFormat(Qt::PlainText);updateState->setWordWrap(true);updateState->setTextInteractionFlags(Qt::TextSelectableByMouse);up->addWidget(updateState);
        updateNotes5=new UpdateNotesBrowser;updateNotes5->setOpenLinks(false);updateNotes5->setOpenExternalLinks(false);up->addWidget(updateNotes5,1);
        updateNetwork=new QNetworkAccessManager(this);updateProgress5=new QProgressBar;up->addWidget(updateProgress5);
        updateCheck5=button(up,"Check for updates",[this]{checkUpdate5();},false);
        updateBrowser5=button(up,"Open package in browser",[this]{if(!updateBrowserUrl5.isEmpty()&&!QDesktopServices::openUrl(updateBrowserUrl5))updateState->setText("Could not open browser.");},false);
        updateDownload5=button(up,"Save SHA-256 verified package",[this]{downloadUpdate5();},false);
        updateInstall5=button(up,"Install selected version",[this]{installUpdate5();},false);
        updateRestart5=new QCheckBox("Automatically close and restart OBS after successful version installation");up->addWidget(updateRestart5);
        updateLog5=button(up,"View last updater result",[this]{showUpdateLog5();},false);
        auto *helperInfo=new QLabel(updateHelper5().isEmpty()?"Automatic installation unavailable: matching helper and writable plugin installation required.":"Native updater: optional normal shutdown and restart; otherwise wait for READY, close OBS, and check the log before restarting.");helperInfo->setWordWrap(true);up->addWidget(helperInfo);
        auto *jobTimer=new QTimer(this);connect(jobTimer,&QTimer::timeout,this,[this]{pollUpdateJob5();});jobTimer->start(500);
        auto *cleanupTimer=new QTimer(this);connect(cleanupTimer,&QTimer::timeout,this,[this]{cleanupFinishedUpdate5();});cleanupTimer->start(5000);
        QTimer::singleShot(1000,this,[this]{cleanupFinishedUpdate5();});
        auto *autoCheck=new QCheckBox("Check on OBS startup / hourly");autoCheck->setChecked(settings.value("production/autoUpdate",false).toBool());up->addWidget(autoCheck);
        connect(updateVersions5,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int index){selectUpdateVersion5(index);});
        connect(updateChannel,&QComboBox::currentTextChanged,this,[this](const QString &v){settings.setValue("production/updateChannel",v);resetUpdateSelection5();});
        connect(autoCheck,&QCheckBox::toggled,this,[this](bool on){settings.setValue("production/autoUpdate",on);});
        if(autoCheck->isChecked())QTimer::singleShot(3000,this,[this]{checkUpdate5();});
        auto *timer=new QTimer(this);connect(timer,&QTimer::timeout,this,[this,autoCheck]{if(autoCheck->isChecked())checkUpdate5();});timer->start(3600000);
        resetUpdateSelection5();
    }
