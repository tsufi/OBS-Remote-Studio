# Collect the dependency source inputs for the recorded Beta 1 Windows toolchain.
# This is a separate release asset, not part of the automatic updater ZIP.
param(
    [Parameter(Mandatory=$true)][string]$OutputFile,
    [string]$VcpkgRoot = $(if ($env:ORS_VCPKG_ROOT) { $env:ORS_VCPKG_ROOT } else { 'C:/vcpkg' })
)
$ErrorActionPreference = 'Stop'
$expectedRevision = 'ba33ef1a2fb3c6519e819cd767bb8fd1677f1323'
$inputs = @(
    @{ Port='bzip2'; Version='1.0.8'; Archive='bzip2-1.0.8.tar.gz' },
    @{ Port='libarchive'; Version='3.8.9'; Archive='libarchive-libarchive-v3.8.9.tar.gz' },
    @{ Port='liblzma'; Version='5.8.4'; Archive='tukaani-project-xz-v5.8.4.tar.gz' },
    @{ Port='lz4'; Version='1.11.1'; Archive='lz4-lz4-v1.11.1.tar.gz' },
    @{ Port='openssl'; Version='3.6.5'; Archive='openssl-openssl-openssl-3.6.5.tar.gz' },
    @{ Port='zlib'; Version='1.4'; Archive='madler-zlib-v1.4.tar.gz' },
    @{ Port='zstd'; Version='1.6.0'; Archive='facebook-zstd-v1.6.0.tar.gz' }
)
$OutputFile = [IO.Path]::GetFullPath($OutputFile)
if ((Test-Path -LiteralPath $OutputFile) -or (Test-Path -LiteralPath "$OutputFile.sha256")) { throw 'Output already exists; choose a fresh filename' }
if (-not (Test-Path -LiteralPath ([IO.Path]::GetDirectoryName($OutputFile)) -PathType Container)) { throw 'Output parent directory is missing' }
$revision = & git -C $VcpkgRoot rev-parse HEAD
if ($LASTEXITCODE -ne 0 -or $revision -ne $expectedRevision) { throw 'Unexpected vcpkg revision; review and update the recorded source inputs before proceeding' }
$dirty = & git -C $VcpkgRoot status --porcelain
if ($LASTEXITCODE -ne 0 -or $dirty) { throw 'vcpkg checkout must be clean' }
$installed = & (Join-Path $VcpkgRoot 'vcpkg.exe') list
if ($LASTEXITCODE -ne 0) { throw 'vcpkg package inventory failed' }
$work = Join-Path ([IO.Path]::GetTempPath()) ('ors-dependency-source-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work | Out-Null
try {
    $sources = Join-Path $work 'upstream'
    $notices = Join-Path $work 'licenses'
    New-Item -ItemType Directory -Path $sources,$notices | Out-Null
    $portPaths = @('ports/vcpkg-cmake','ports/vcpkg-cmake-config','ports/vcpkg-cmake-get-vars','scripts','triplets','LICENSE.txt')
    $manifest = @()
    foreach ($inputRecord in $inputs) {
        $port = $inputRecord.Port
        $pattern = '^' + [regex]::Escape($port) + ':x64-windows-static-md\s+' + [regex]::Escape($inputRecord.Version) + '(?:#\d+)?(?:\s|$)'
        if (-not ($installed -match $pattern)) { throw "Installed dependency version differs: $port" }
        $archive = Join-Path $VcpkgRoot ('downloads/' + $inputRecord.Archive)
        $digest = (Get-FileHash -LiteralPath $archive -Algorithm SHA512).Hash.ToLowerInvariant()
        $portDir = Join-Path $VcpkgRoot "ports/$port"
        $recipes = Get-ChildItem -LiteralPath $portDir -Recurse -File -Filter '*.cmake'
        if (-not ($recipes | Select-String -SimpleMatch $digest -Quiet)) { throw "Cached source SHA512 not found in pinned port recipes: $port" }
        Copy-Item -LiteralPath $archive -Destination $sources
        Copy-Item -LiteralPath (Join-Path $VcpkgRoot "installed/x64-windows-static-md/share/$port/copyright") -Destination (Join-Path $notices "$port.txt")
        $manifest += "$digest  upstream/$($inputRecord.Archive)"
        $portPaths += "ports/$port"
    }
    $recipeZip = Join-Path $work 'vcpkg-recipes.zip'
    & git -C $VcpkgRoot archive --format=zip "--output=$recipeZip" $revision -- @portPaths
    if ($LASTEXITCODE -ne 0) { throw 'Cannot archive pinned vcpkg build recipes' }
    @("vcpkg revision: $revision", "Full vcpkg source: https://github.com/microsoft/vcpkg/tree/$revision", 'Triplet: x64-windows-static-md', 'Original upstream archives and port recipes/patches are included.', 'Installed dependency inventory:') + @($installed) | Set-Content -LiteralPath (Join-Path $work 'SOURCE-INFO.txt') -Encoding UTF8
    $manifest | Set-Content -LiteralPath (Join-Path $work 'UPSTREAM-SHA512SUMS.txt') -Encoding ASCII
    Push-Location $work
    try {
        & cmake -E tar cf $OutputFile --format=zip -- .
        if ($LASTEXITCODE -ne 0) { throw 'Dependency source ZIP creation failed' }
    } finally { Pop-Location }
    $hash = (Get-FileHash -LiteralPath $OutputFile -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $([IO.Path]::GetFileName($OutputFile))" | Set-Content -LiteralPath "$OutputFile.sha256" -Encoding ASCII
    Write-Output "Verified source inputs collected: $OutputFile"
    Write-Output 'Review archive contents and build provenance before publication.'
} finally {
    Remove-Item -LiteralPath $work -Recurse -Force
}
