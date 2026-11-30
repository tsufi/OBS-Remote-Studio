// SPDX-License-Identifier: GPL-2.0-or-later
#include "../src/release_assets.hpp"
#include "../src/release_version.hpp"
#include <iostream>
#include <string>

int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;

    const std::string actual = remote_release::installed_tag;
    const std::string expected = argv[1];

    if (!remote_release::parse(actual) || actual != expected) {
        std::cerr << "Version mismatch: expected " << expected
                  << ", got " << actual << '\n';
        return 1;
    }

    std::cout << "Compiled release version: " << actual << '\n';
    return 0;
}
