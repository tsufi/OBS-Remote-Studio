// SPDX-License-Identifier: GPL-2.0-or-later
#include "../src/github_update_source.hpp"
#include "../src/release_version.hpp"
#include <iostream>
#include <stdexcept>

int main() {
    using namespace ors_github;
    int checks=0;
    auto check=[&](bool ok,const char *label) {
        if(!ok)throw std::runtime_error(label);
        ++checks;
    };
    try {
        check(releasesUrl().toString()==QStringLiteral("https://api.github.com/repos/tsufi/OBS-Remote-Studio/releases?per_page=50"),"fixed public API");
        const QString tag="v0.5.0-beta.1",name="obs-remote-studio-v0.5.0-beta.1-windows-x64.zip";
        const QString path="/tsufi/OBS-Remote-Studio/releases/download/"+tag+"/"+name;
        auto asset=[&](const QString &url){return !assetUrl(QUrl(url,QUrl::StrictMode),tag,name).isEmpty();};
        check(asset("https://github.com"+path),"official asset");
        check(asset("https://github.com/Tsufi/obs-remote-studio/releases/download/"+tag+"/"+name),"case-insensitive repository identity");
        check(!asset("http://github.com"+path),"reject HTTP");
        check(!asset("https://github.com:444"+path),"reject unexpected port");
        check(!asset("https://github.com.evil.example"+path),"reject lookalike host");
        check(!asset("https://evil.example"+path),"reject outside host");
        check(!asset("https://user:secret@github.com"+path),"reject credentials");
        check(!asset("https://github.com/other/OBS-Remote-Studio/releases/download/"+tag+"/"+name),"reject other repo");
        check(!asset("https://github.com"+path+".exe"),"reject wrong file");
        check(!asset("https://github.com"+path+"?download=1"),"reject initial asset query");
        check(!asset("https://github.com"+path+"#fragment"),"reject fragment");
        check(!asset("https://github.com/tsufi/OBS-Remote-Studio/releases/download/v0.5.0-beta.2/"+name),"reject wrong tag");
        for(const auto *host:{"release-assets.githubusercontent.com","objects.githubusercontent.com","github-releases.githubusercontent.com"}) {
            check(downloadRedirect(QUrl("https://"+QString::fromLatin1(host)+"/asset?signature=example")),"allow signed CDN URL");
        }
        check(!downloadRedirect(QUrl("http://release-assets.githubusercontent.com/asset")),"reject HTTPS downgrade");
        check(!downloadRedirect(QUrl("https://release-assets.githubusercontent.com:444/asset")),"reject CDN port");
        check(!downloadRedirect(QUrl("https://release-assets.githubusercontent.com.evil.example/asset")),"reject fake CDN");
        check(!downloadRedirect(QUrl("https://user:secret@release-assets.githubusercontent.com/asset")),"reject CDN credentials");
        check(!downloadRedirect(QUrl("https://github.com/other/repo/releases/download/tag/asset")),"reject arbitrary GitHub redirect");
        check(!downloadRedirect(QUrl("https://api.github.com/repos/other/repo/releases")),"reject API redirect");
        check(!downloadRedirect(QUrl("file:///tmp/plugin.zip")),"reject local redirect");
        using namespace remote_release;
        check(accepts(*parse("v0.5.0-beta.1"),1,true),"beta channel includes beta");
        check(!accepts(*parse("v0.5.0-alpha.5"),1,true),"beta excludes alpha");
        check(!accepts(*parse("v0.5.0-beta.1"),0,true),"stable excludes beta");
        check(accepts(*parse("v0.5.0"),0,false),"stable includes stable");
        check(accepts(*parse("v0.5.0"),1,false),"beta includes stable");
        check(accepts(*parse("v0.5.0-rc.1"),1,true),"beta includes RC");
        check(releasesUrl(2).query().contains("page=2"),"fixed endpoint pagination");
        auto release=[&](const QString &tag,const QString &platform=QStringLiteral("windows")) {
            const auto name=QString::fromStdString(package_name(tag.toStdString(),platform.toStdString()));
            const auto url=QStringLiteral("https://github.com/tsufi/OBS-Remote-Studio/releases/download/")+tag+"/"+name;
            return QJsonObject{{"tag_name",tag},{"prerelease",tag.contains('-')},{"draft",false},
                {"assets",QJsonArray{QJsonObject{{"name",name},{"browser_download_url",url},{"size",123},{"digest",QStringLiteral("sha256:")+QString(64,'a')}}}}};
        };
        const auto older=release("v0.5.0-beta.1"), newer=release("v0.5.0-beta.10"), middle=release("v0.5.0-beta.2");
        auto draft=release("v0.6.0");draft["draft"]=true;
        auto list=releaseCatalog(QJsonArray{middle,newer,older,draft,release("v0.7.0","ubuntu"),release("v0.5.0-alpha.5")},"windows",1);
        check(list.size()==3,"platform, draft and channel filtering");
        check(list[0].tag=="v0.5.0-beta.10"&&list[1].tag=="v0.5.0-beta.2"&&list[2].tag=="v0.5.0-beta.1","semantic descending order");
        check(list[2].package.path().contains("/v0.5.0-beta.1/"),"older selection bound to its asset");
        check(versionAction(list[2].version,list[1].version)=="Downgrade to","downgrade label");
        check(versionAction(list[0].version,list[1].version)=="Update to","update label");
        check(versionAction(list[1].version,list[1].version)=="Reinstall","reinstall label");
        check(releaseCatalog(QJsonArray{older,older},"windows",1).empty(),"duplicate release tags rejected");
        auto bad=older; auto assets=bad["assets"].toArray(); auto item=assets[0].toObject();
        item.remove("digest");bad["assets"]=QJsonArray{item};
        check(!releaseChoice(bad,"windows",1),"missing checksum metadata rejected");
        const auto side=item["name"].toString()+".sha256";
        auto manifest=QJsonObject{{"name",side},{"browser_download_url",item["browser_download_url"].toString()+".sha256"}};
        bad["assets"]=QJsonArray{item,manifest};
        check(bool(releaseChoice(bad,"windows",1)),"sidecar accepted");
        bad["assets"]=QJsonArray{item,item,manifest};
        check(!releaseChoice(bad,"windows",1),"duplicate binary rejected");
        item["size"]=64*1024*1024+1;bad["assets"]=QJsonArray{item,manifest};
        check(!releaseChoice(bad,"windows",1),"oversize package rejected");
        check(releaseCatalog(QJsonArray{older,release("v0.5.0")},"windows",0).size()==1,"stable channel excludes beta");
        std::cout<<checks<<" GitHub update source checks passed\n";
    } catch(const std::exception &error) {
        std::cerr<<"FAIL: "<<error.what()<<'\n'; return 1;
    }
}
