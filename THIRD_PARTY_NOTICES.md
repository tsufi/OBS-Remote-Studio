# License and third-party dependencies

OBS Remote Studio project source is licensed under GPL-2.0-or-later, as
indicated by its source headers. `LICENSE` contains the GPL version 2 text;
`LICENSE-GPL-3.0.txt` contains the GPL version 3 text. Release binaries
combining the updater with Apache-2.0-licensed OpenSSL 3 are conveyed under
GPL version 3. This does not change the original source license or the
licenses of third-party components.

## Windows updater

The Windows Release updater uses the vcpkg `x64-windows-static-md` triplet
for libarchive and its dependency set. The binary package includes the
copyright notices supplied by vcpkg for bzip2, libarchive, liblzma (XZ Utils),
LZ4, OpenSSL, zlib and Zstandard, in `licenses/`. This inventory includes
installed build dependencies and is not a claim that every library is
linked into the executable. The exact vcpkg revision and package inventory
are recorded in `licenses/DEPENDENCIES.txt`.

## OBS and Linux dependencies

The plugin uses OBS Studio and Qt 6. Linux updater builds use libarchive
and OpenSSL. These libraries are supplied by the OBS installation or the
operating system, not copied into the binary ZIP by the release scripts.
Linux packages record their direct ELF library dependencies in
`DEPENDENCIES.txt`.

Upstream projects:

- OBS Studio: https://github.com/obsproject/obs-studio
- Qt: https://www.qt.io/development/open-source-lgpl-obligations
- Libarchive: https://github.com/libarchive/libarchive
- OpenSSL: https://github.com/openssl/openssl
- Bzip2: https://sourceware.org/bzip2/
- XZ Utils: https://github.com/tukaani-project/xz
- LZ4: https://github.com/lz4/lz4
- Zlib: https://github.com/madler/zlib
- Zstandard: https://github.com/facebook/zstd
- vcpkg: https://github.com/microsoft/vcpkg

## Corresponding source

Public releases must provide corresponding source for the distributed
binaries, including applicable dependency source and build recipes/patches.
The project source and separate dependency source materials are to be made
available alongside the matching binary release at
https://github.com/tsufi/OBS-Remote-Studio/releases . General upstream links
above are informational, not a substitute for matching corresponding source.

Third-party components remain subject to their own license terms and
copyright notices. The project is independent of OBS Studio and its
upstream dependency projects.
