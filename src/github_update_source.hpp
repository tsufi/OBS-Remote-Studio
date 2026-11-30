// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QUrl>
#include <QUrlQuery>
#include <QString>
#include <QJsonArray>
#include <QJsonObject>
#include <QHash>
#include <vector>
#include <utility>
#include "release_version.hpp"
#include "release_assets.hpp"
namespace ors_github {
inline QUrl releasesUrl(int page=1) {
    QUrl url(QStringLiteral("https://api.github.com/repos/tsufi/OBS-Remote-Studio/releases"));
    QUrlQuery query; query.addQueryItem(QStringLiteral("per_page"),QStringLiteral("50"));
    if(page>1)query.addQueryItem(QStringLiteral("page"),QString::number(page));
    url.setQuery(query); return url;
}
inline bool httpsOnly(const QUrl &url) {
    return url.isValid() && url.scheme()==QStringLiteral("https") && url.port(443)==443 &&
        !url.host().isEmpty() && !url.authority().contains(QLatin1Char('@')) && !url.hasFragment();
}
inline QUrl assetUrl(const QUrl &url,const QString &tag,const QString &name) {
    const auto prefix=QStringLiteral("/tsufi/OBS-Remote-Studio");
    const auto suffix=QStringLiteral("/releases/download/")+tag+QLatin1Char('/')+name;
    const auto path=url.path(QUrl::FullyDecoded);
    if(!httpsOnly(url)||url.host()!=QStringLiteral("github.com")||url.hasQuery()||
       !path.startsWith(prefix,Qt::CaseInsensitive)||path.mid(prefix.size())!=suffix)return {};
    return url;
}
inline bool downloadRedirect(const QUrl &url) {
    if(!httpsOnly(url))return false;
    const auto host=url.host();
    return host==QStringLiteral("release-assets.githubusercontent.com")||
        host==QStringLiteral("objects.githubusercontent.com")||
        host==QStringLiteral("github-releases.githubusercontent.com");
}
// A catalog entry is bound to one exact release, platform and verified asset URL.
struct ReleaseChoice {
    remote_release::Version version;
    QString tag, name, digest, notes;
    QUrl package, manifest;
    qint64 size=0;
};
inline std::optional<ReleaseChoice> releaseChoice(const QJsonObject &release,const QString &platform,int channel) {
    if(release.value("draft").toBool())return {};
    const auto tag=release.value("tag_name").toString();
    const auto version=remote_release::parse(tag.toStdString());
    if(!version||!remote_release::accepts(*version,channel,release.value("prerelease").toBool()))return {};
    const auto name=QString::fromStdString(remote_release::package_name(tag.toStdString(),platform.toStdString()));
    if(name.isEmpty())return {};
    const auto combined=QStringLiteral("obs-remote-studio-")+tag+QStringLiteral("-SHA256SUMS.txt");
    const auto sidecar=name+QStringLiteral(".sha256");
    QJsonObject package,manifest,side;
    int packages=0,manifests=0,sides=0;
    for(auto value:release.value("assets").toArray()) {
        const auto asset=value.toObject();const auto n=asset.value("name").toString();
        if(n==name){package=asset;++packages;}
        if(n==combined){manifest=asset;++manifests;}
        if(n==sidecar){side=asset;++sides;}
    }
    if(packages!=1)return {};
    auto url=[&](const QJsonObject &a){return assetUrl(QUrl(a.value("browser_download_url").toString(),QUrl::StrictMode),tag,a.value("name").toString());};
    const auto packageUrl=url(package);
    const auto size=package.value("size").toDouble();
    if(packageUrl.isEmpty()||!(size>0&&size<=64*1024*1024)||size!=static_cast<qint64>(size))return {};
    QString digest;
    const auto raw=package.value("digest").toString();
    if(raw.startsWith("sha256:")) {
        auto normalized=remote_release::normalize_sha256(raw.mid(7).toStdString());
        if(normalized)digest=QString::fromStdString(*normalized);
    }
    QUrl manifestUrl;
    if(manifests==1)manifestUrl=url(manifest);
    else if(manifests==0&&sides==1)manifestUrl=url(side);
    if(digest.isEmpty()&&manifestUrl.isEmpty())return {};
    return ReleaseChoice{*version,tag,name,digest,release.value("body").toString().left(24000),packageUrl,manifestUrl,static_cast<qint64>(size)};
}
inline std::vector<ReleaseChoice> releaseCatalog(const QJsonArray &releases,const QString &platform,int channel) {
    QHash<QString,int> tags;
    for(auto value:releases)++tags[value.toObject().value("tag_name").toString()];
    std::vector<ReleaseChoice> result;
    for(auto value:releases) {
        auto release=value.toObject();
        // A duplicated tag is ambiguous, including duplicates across API pages.
        if(tags.value(release.value("tag_name").toString())!=1)continue;
        auto choice=releaseChoice(release,platform,channel);
        if(choice)result.push_back(std::move(*choice));
    }
    std::sort(result.begin(),result.end(),[](const auto &a,const auto &b){
        return a.version==b.version?a.tag>b.tag:a.version>b.version;
    });
    return result;
}
inline QString versionAction(const remote_release::Version &selected,const remote_release::Version &installed) {
    return selected>installed?QStringLiteral("Update to"):selected<installed?QStringLiteral("Downgrade to"):QStringLiteral("Reinstall");
}
}
