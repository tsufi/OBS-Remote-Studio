#pragma once
#include <string>
#include <regex>
#include <tuple>
#include <optional>
namespace remote_release {
using Version=std::tuple<int,int,int,int,int>;
inline std::optional<Version> parse(const std::string &s) {
 static const std::regex pattern(R"(^v?([0-9]{1,6})\.([0-9]{1,6})\.([0-9]{1,6})(?:-(alpha|beta|rc)\.([0-9]{1,6}))?(?:\+[A-Za-z0-9.-]+)?$)");
 std::smatch m; if(!std::regex_match(s,m,pattern))return {};
 int rank=!m[4].matched?3:m[4]=="alpha"?0:m[4]=="beta"?1:2;
 return Version{std::stoi(m[1]),std::stoi(m[2]),std::stoi(m[3]),rank,m[5].matched?std::stoi(m[5]):0};
}
inline bool accepts(const Version &v,int channel,bool prerelease){int rank=std::get<3>(v);return channel==0?(rank==3&&!prerelease):channel==1?(rank>=1&&!(rank==3&&prerelease)):true;}
}
