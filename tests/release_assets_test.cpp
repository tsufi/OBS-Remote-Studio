#include "../src/release_assets.hpp"
#include <cassert>
int main(){using namespace remote_release;
assert(platform("linux","cachyos","x86_64")=="cachyos");
assert(platform("linux","ubuntu","x86_64")=="ubuntu");
assert(platform("winnt","windows","x86_64")=="windows");
assert(platform("linux","arch","x86_64").empty());
assert(platform("linux","ubuntu","arm64").empty());
assert(package_name("v0.5.0-alpha.3","windows")=="obs-remote-studio-v0.5.0-alpha.3-windows-x64.zip");
assert(package_name("v0.5.0-alpha.3","").empty());
assert(package_manifest_name(package_name("v0.5.0-alpha.4","windows"))=="obs-remote-studio-v0.5.0-alpha.4-windows-x64.zip.sha256");
assert(package_manifest_name("").empty());
std::string hash(64,'A'),lower(64,'a'),name="package.zip";
assert(normalize_sha256(hash)==lower);
assert(!normalize_sha256("bad"));
assert(!normalize_sha256(std::string(64,'g')));
assert(manifest_sha256(hash+"  "+name+"\n",name)==lower);
assert(manifest_sha256(hash+" *"+name+"\r\n",name)==lower);
assert(!manifest_sha256(hash+"  other.zip\n",name));
assert(!manifest_sha256(hash+"  ./"+name+"\n",name));
assert(!manifest_sha256(hash+"  "+name+"\n"+hash+"  "+name+"\n",name));
assert(!manifest_sha256(std::string(64,'g')+"  "+name+"\n",name));
}
