param(
    [Parameter(Mandatory=$true)][string]$Root,
    [Parameter(Mandatory=$true)][string]$Tag,
    [Parameter(Mandatory=$true)][string]$OutputFile,
    [string]$SourceCommit
)
$ErrorActionPreference = 'Stop'

if (Test-Path -LiteralPath (Join-Path $Root '.git')) {
    $localCommit = & git -C $Root rev-parse HEAD
    if ($LASTEXITCODE -ne 0) { throw 'Cannot identify source commit' }

    $dirty = & git -C $Root status --porcelain
    if ($LASTEXITCODE -ne 0 -or $dirty) {
        throw 'Release builds require a clean Git working tree'
    }

    if ($SourceCommit -and $SourceCommit -ne $localCommit) {
        throw 'Source commit does not match local checkout'
    }

    $SourceCommit = $localCommit
}

if ($SourceCommit -cnotmatch '^[0-9a-f]{40}$') {
    throw 'A valid source commit is required'
}
if ($Tag -notmatch '^[a-zA-Z0-9][a-zA-Z0-9._-]*$') { throw 'Invalid release tag' }
if (-not $env:OBS_CI_SDK_PREFIX) { throw 'Set OBS_CI_SDK_PREFIX to matching OBS 33.x and Qt6 SDK prefixes on the Windows VM' }
$build = Join-Path $Root 'ci-build'
$stage = Join-Path ([IO.Path]::GetTempPath()) ('ors-stage-' + [guid]::NewGuid().ToString('N'))
$generator = if ($env:OBS_CI_VS_GENERATOR) { $env:OBS_CI_VS_GENERATOR } else { 'Visual Studio 17 2022' }
$releaseVersion = if ($Tag -eq 'manual-test') { 'v0.0.0-beta.1' } else { $Tag }
cmake -S $Root -B $build -G $generator -A x64 "-DCMAKE_PREFIX_PATH=$env:OBS_CI_SDK_PREFIX" -DORS_ENABLE_ZIP=OFF "-DORS_RELEASE_TAG=$releaseVersion"
if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed' }
cmake --build $build --config Release --parallel 4
if ($LASTEXITCODE -ne 0) { throw 'CMake build failed' }
ctest --test-dir $build -C Release --output-on-failure --no-tests=error -R '^ors-build-version$'
if ($LASTEXITCODE -ne 0) { throw 'Compiled release version mismatch' }
$dll = Join-Path $build 'Release/obs-remote-studio.dll'
if (-not (Test-Path -LiteralPath $dll)) { throw "Missing expected DLL: $dll" }
New-Item -ItemType Directory -Path $stage | Out-Null
try {
$dest = Join-Path $stage 'obs-remote-studio'
New-Item -ItemType Directory -Force -Path $dest | Out-Null
Copy-Item -LiteralPath $dll -Destination $dest
# Build the ZIP-capable updater separately so vcpkg cannot alter OBS/Qt resolution.
$vcpkg = if ($env:ORS_VCPKG_ROOT) { $env:ORS_VCPKG_ROOT } else { 'C:/vcpkg' }
$toolchain = Join-Path $vcpkg 'scripts/buildsystems/vcpkg.cmake'
$archiveLib = Join-Path $vcpkg 'installed/x64-windows-static-md/lib/archive.lib'
if (-not (Test-Path -LiteralPath $toolchain) -or -not (Test-Path -LiteralPath $archiveLib)) { throw 'Missing vcpkg static-md Release libarchive or toolchain' }
$helperBuild = Join-Path $Root 'ci-updater-build'
cmake -S (Join-Path $Root 'updater') -B $helperBuild -G $generator -A x64 "-DCMAKE_TOOLCHAIN_FILE=$toolchain" '-DVCPKG_TARGET_TRIPLET=x64-windows-static-md' '-DCMAKE_CONFIGURATION_TYPES=Release' '-DCMAKE_BUILD_TYPE=Release' "-DLibArchive_LIBRARY=$archiveLib" '-DORS_ENABLE_ZIP=ON'
if ($LASTEXITCODE -ne 0) { throw 'Updater CMake configuration failed' }
cmake --build $helperBuild --config Release --parallel 4
if ($LASTEXITCODE -ne 0) { throw 'Updater build failed' }
$helper = Join-Path $helperBuild 'Release/obs-remote-studio-updater.exe'
if (-not (Test-Path -LiteralPath $helper)) { throw "Missing expected updater: $helper" }
foreach ($flag in @('--archive-support','--handoff-support','--restart-support','--paired-release-support')) {
    & $helper $flag
    if ($LASTEXITCODE -ne 0) { throw "Updater capability unavailable: $flag" }
}
$helperDest = Join-Path $dest 'updater'
New-Item -ItemType Directory -Force -Path $helperDest | Out-Null
Copy-Item -LiteralPath $helper -Destination $helperDest
Copy-Item -LiteralPath (Join-Path $Root 'LICENSE') -Destination $stage
Copy-Item -LiteralPath (Join-Path $Root 'LICENSE-GPL-3.0.txt') -Destination $stage
Copy-Item -LiteralPath (Join-Path $Root 'THIRD_PARTY_NOTICES.md') -Destination $stage
# Record notices from the same vcpkg installation used to link the helper.
$noticeDir = Join-Path $stage 'licenses'
New-Item -ItemType Directory -Force -Path $noticeDir | Out-Null
$share = Join-Path $vcpkg 'installed/x64-windows-static-md/share'
foreach ($port in @('bzip2','libarchive','liblzma','lz4','openssl','zlib','zstd')) {
    $notice = Join-Path $share "$port/copyright"
    if (-not (Test-Path -LiteralPath $notice -PathType Leaf)) { throw "Missing dependency license: $port" }
    Copy-Item -LiteralPath $notice -Destination (Join-Path $noticeDir "$port.txt") -Force
}
$revision = & git -C $vcpkg rev-parse HEAD
if ($LASTEXITCODE -ne 0 -or $revision -notmatch '^[0-9a-f]{40}$') { throw 'Cannot identify vcpkg revision' }
$dirty = & git -C $vcpkg status --porcelain
if ($LASTEXITCODE -ne 0 -or $dirty) { throw 'vcpkg must be clean to record source provenance' }
$installed = & (Join-Path $vcpkg 'vcpkg.exe') list
if ($LASTEXITCODE -ne 0) { throw 'Cannot identify installed vcpkg packages' }
@("vcpkg revision: $revision", 'Triplet: x64-windows-static-md', 'Installed dependencies (inventory, not linker proof):') + @($installed) | Set-Content -LiteralPath (Join-Path $noticeDir 'DEPENDENCIES.txt') -Encoding UTF8
Copy-Item -LiteralPath (Join-Path $Root 'docs/USER_GUIDE.md') -Destination $stage
@("Tag: $Tag", "Commit: $SourceCommit", 'Platform: Windows x64', "Build: $generator / Release") | Set-Content -LiteralPath (Join-Path $stage 'BUILD-INFO.txt') -Encoding UTF8
# CMake produces portable ZIP member paths instead of PowerShell backslashes.
Push-Location $stage
try {
    cmake -E tar cf $OutputFile --format=zip -- .
    if ($LASTEXITCODE -ne 0) { throw 'ZIP creation failed' }
} finally { Pop-Location }
} finally {
    Remove-Item -LiteralPath $stage -Recurse -Force
}
