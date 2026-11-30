# Building from source

Use the selected release source and a development SDK matching your installed OBS version. The project uses C++17, Qt6 Core/Widgets/Network and CMake 3.28 or newer. The native updater uses OpenSSL Crypto on Linux, BCrypt on Windows, and libarchive for verified ZIP extraction. No Python runtime is required by the plugin or updater; Python is used by regression tests.

## Linux

Install the matching OBS and frontend API CMake development files, Qt6 development files, a C++ compiler, CMake, Ninja, SIMDe, OpenSSL and libarchive development files. Ubuntu development packages for the last two are `libssl-dev` and `libarchive-dev`; on CachyOS the corresponding libraries are `openssl` and `libarchive`. Avoid installing an OBS SDK from a different OBS version over a working SDK.

From the source root:

```bash
# Replace the tag with the source release you are building.
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DORS_ENABLE_ZIP=ON -DORS_RELEASE_TAG=v0.5.0-beta.2
cmake --build build --parallel 4
./build/updater/obs-remote-studio-updater --archive-support
./build/updater/obs-remote-studio-updater --paired-release-support
```

Both capability checks must succeed for a release build.
The Linux packaging script builds from committed Git source
and rejects an unclean working tree. To build a package from a Git checkout, use the repository's `ci/build-linux.sh` with `PLATFORM` set to `cachyos` or `ubuntu` and `RELEASE_TAG` set to the selected release tag. The script packages the plugin and updater together. Install using the [installation guide](INSTALLATION.md).

## Windows x64

Use Visual Studio 2022 Build Tools with C++ support, a Windows SDK, CMake, matching OBS/frontend API and Qt6 development SDKs, and vcpkg with `libarchive:x64-windows-static-md` installed. The release script compiles the helper separately using the static **Release** libarchive to avoid mixing debug runtimes or changing OBS/Qt dependency resolution.

Set `OBS_CI_SDK_PREFIX` to the semicolon-separated SDK prefixes on your own machine. Set `ORS_VCPKG_ROOT` to your vcpkg installation (the build script defaults to `C:/vcpkg`). From the source root in PowerShell, after setting these paths:

```powershell
$tag = 'v0.5.0-beta.1' # replace with the tag you are building
$output = Join-Path $PWD "obs-remote-studio-$tag-windows-x64.zip"
powershell -NoProfile -File .\ci\build-windows.ps1 -Root "$PWD" -Tag $tag -OutputFile $output
```

Release packaging requires a clean Git checkout or an exported
source archive with its original commit supplied explicitly.

For exported Windows release sources, pass
`-SourceCommit '<original Forgejo commit SHA>'` to the build script.
The original Forgejo commit is recorded in the release description.
A GitHub snapshot commit has a different identity.

Windows release packages must pass archive, handoff, restart
and paired-release capability checks.

Use a clean source/build directory when changing SDKs or versions. A release must include the plugin and matching ZIP-capable updater. See the [installation guide](INSTALLATION.md) for layout.

## Tests

Run automated tests in disposable directories and close real local OBS instances before process-handoff tests. On Linux, from the source root after building:

```bash
ORS_UPDATER="$PWD/build/updater/obs-remote-studio-updater" python3 -m unittest discover -s tests -p 'test_updater*.py' -v
cmake --build build --target ors-github-update-source-test
./build/ors-github-update-source-test
```

On Windows after the release build, run `tests/test_windows_handoff.ps1`, `tests/test_windows_restart.ps1` and `tests/test_windows_pair.ps1`, passing `-Helper` with the path to the release updater in `ci-updater-build/Release/`. Follow your local PowerShell execution policy. The tests use simulated processes and binaries; they do not substitute for actual OBS runtime tests.
