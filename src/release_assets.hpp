// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cctype>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
namespace remote_release {
#ifndef ORS_RELEASE_TAG
#define ORS_RELEASE_TAG "v0.0.0-alpha.0"
#endif
inline constexpr char installed_tag[] = ORS_RELEASE_TAG;
inline std::string platform(const std::string &kernel, const std::string &distro, const std::string &arch) {
    if (arch != "x86_64" && arch != "amd64") return {};
    if (kernel == "winnt") return "windows";
    if (kernel == "linux" && (distro == "cachyos" || distro == "ubuntu")) return distro;
    return {};
}
inline std::string package_name(const std::string &tag, const std::string &target) {
    if (target != "windows" && target != "cachyos" && target != "ubuntu") return {};
    return "obs-remote-studio-" + tag + "-" + target + "-x64.zip";
}
inline std::string package_manifest_name(const std::string &package) {
    return package.empty() ? std::string{} : package + ".sha256";
}
inline std::optional<std::string> normalize_sha256(std::string s) {
    if (s.size() != 64 || !std::all_of(s.begin(), s.end(), [](unsigned char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); })) return {};
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}
inline std::optional<std::string> manifest_sha256(const std::string &text, const std::string &filename) {
    std::istringstream input(text); std::string line; std::optional<std::string> result;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() < 67 || line[64] != ' ' || (line[65] != ' ' && line[65] != '*') || line.substr(66) != filename) continue;
        auto hash = normalize_sha256(line.substr(0, 64));
        if (!hash || result) return {};
        result = hash;
    }
    return result;
}
}
