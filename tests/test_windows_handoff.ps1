# SPDX-License-Identifier: GPL-2.0-or-later
# Run in Windows PowerShell 5.1 with real OBS closed. Uses only test files.
param([Parameter(Mandatory=$true)][string]$Helper)
$ErrorActionPreference = 'Stop'
$Helper = (Resolve-Path -LiteralPath $Helper).Path
if (Get-Process -Name obs64,obs32 -ErrorAction SilentlyContinue) { throw 'Close all OBS instances first' }
$root = Join-Path $env:TEMP ('ors-handoff-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
$processes = New-Object 'System.Collections.Generic.List[System.Diagnostics.Process]'
$fixture = Join-Path $root 'obs64.exe'
function Assert-True([bool]$Condition, [string]$Message) {
    if (-not $Condition) { throw $Message }
}
function Start-Fixture([string]$Gate) {
    $p = Start-Process -FilePath $fixture -ArgumentList ('"' + $Gate + '"') -PassThru -WindowStyle Hidden
    $processes.Add($p)
    return $p
}
function Start-Helper([string]$Name, [string[]]$Arguments) {
    $out = Join-Path $root ($Name + '.out')
    $err = Join-Path $root ($Name + '.err')
    # All arguments here are trusted fixture paths or ASCII values, with no embedded quotes.
    $quoted = ($Arguments | ForEach-Object { '"' + $_ + '"' }) -join ' '
    $p = Start-Process -FilePath $Helper -ArgumentList $quoted -PassThru -WindowStyle Hidden -RedirectStandardOutput $out -RedirectStandardError $err
    $null = $p.Handle
    $processes.Add($p)
    return @{ Process=$p; Out=$out; Err=$err }
}
function Read-Log($Job) {
    return ((Get-Content -LiteralPath $Job.Out -Raw -ErrorAction SilentlyContinue) + "`n" + (Get-Content -LiteralPath $Job.Err -Raw -ErrorAction SilentlyContinue))
}
function Wait-Ready($Job) {
    $deadline = (Get-Date).AddSeconds(10)
    do {
        $log = Read-Log $Job
        if ($log -match '(?m)^READY\r?$') { return }
        if ($Job.Process.HasExited) { throw "Helper exited before READY: $log" }
        Start-Sleep -Milliseconds 30
    } while ((Get-Date) -lt $deadline)
    throw 'Timed out waiting for helper READY'
}
function Finish-Job($Job, [bool]$Success, [string]$Expected) {
    Assert-True ($Job.Process.WaitForExit(15000)) 'Helper did not exit'
    $log = Read-Log $Job
    Assert-True ($null -ne $Job.Process.ExitCode) "Missing helper exit code"
    Assert-True (($Job.Process.ExitCode -eq 0) -eq $Success) "Unexpected helper exit: $log"
    Assert-True ($log.Contains($Expected)) "Unexpected helper output: $log"
}
function Hash([string]$Path) { return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant() }
function Install-Args($Obs, [string]$Name, [string]$Digest, [string]$Timeout='10000') {
    return @('--install-after-obs', [string]$Obs.Id, $Timeout, $zip, $Digest, $target, $backup, (Join-Path $root ('stage-' + $Name)))
}
function Release-Fixture($Obs, [string]$Gate) {
    New-Item -ItemType File -Path $Gate | Out-Null
    Assert-True ($Obs.WaitForExit(5000)) 'Fixture did not exit'
}
try {
    Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Threading;
public static class ObsFixture {
    public static void Main(string[] args) {
        if (args.Length != 1) Environment.Exit(2);
        for (int i = 0; i < 1800 && !File.Exists(args[0]); ++i) Thread.Sleep(50);
    }
}
'@ -Language CSharp -OutputAssembly $fixture -OutputType ConsoleApplication
    $pluginDir = Join-Path $root 'obs-remote-studio'
    $packageDir = Join-Path $root 'package'
    New-Item -ItemType Directory -Path $pluginDir,(Join-Path $packageDir 'obs-remote-studio') -Force | Out-Null
    $target = Join-Path $pluginDir 'obs-remote-studio.dll'
    $backup = Join-Path $pluginDir '.obs-remote-studio-backup-test'
    $candidate = Join-Path $packageDir 'obs-remote-studio\obs-remote-studio.dll'
    [IO.File]::WriteAllText($target, 'original binary')
    [IO.File]::WriteAllText($candidate, 'candidate binary')
    $original = Hash $target
    $replacement = Hash $candidate
    $zip = Join-Path $root 'candidate.zip'
    Push-Location $packageDir
    try { cmake -E tar cf $zip --format=zip -- .; Assert-True ($LASTEXITCODE -eq 0) 'ZIP creation failed' } finally { Pop-Location }
    $digest = Hash $zip

    $gate = Join-Path $root 'gate1'; $obs = Start-Fixture $gate
    $job = Start-Helper 'bad-digest' (Install-Args $obs 'bad-digest' ('0'*64))
    Finish-Job $job $false 'ZIP SHA-256 mismatch'
    Assert-True ((Hash $target) -eq $original -and -not $obs.HasExited -and -not (Test-Path $backup)) 'Bad digest changed state'
    Write-Host 'PASS: wrong checksum rejected'
    $argsRestart = (Install-Args $obs 'restart' $digest) + @('--restart')
    $job = Start-Helper 'restart' $argsRestart
    Finish-Job $job $false 'Windows automatic restart requires original OBS working directory'
    Assert-True ((Hash $target) -eq $original -and -not $obs.HasExited) 'Restart refusal changed state'
    Write-Host 'PASS: restart without original working directory refused'
    $job = Start-Helper 'timeout' (Install-Args $obs 'timeout' $digest '1500')
    Wait-Ready $job
    Finish-Job $job $false 'Timed out waiting for OBS'
    Assert-True ((Hash $target) -eq $original -and -not $obs.HasExited -and -not (Test-Path $backup)) 'Timeout changed state'
    Write-Host 'PASS: timeout preserves original and OBS'

    $gate2 = Join-Path $root 'gate2'; $other = Start-Fixture $gate2
    $job = Start-Helper 'second' (Install-Args $obs 'second' $digest)
    Wait-Ready $job
    Release-Fixture $obs $gate
    Finish-Job $job $false 'Another OBS instance is running'
    Assert-True ((Hash $target) -eq $original -and -not $other.HasExited -and -not (Test-Path $backup)) 'Second instance changed state'
    Write-Host 'PASS: second OBS blocks installation'
    Release-Fixture $other $gate2

    $gate = Join-Path $root 'gate3'; $obs = Start-Fixture $gate
    $job = Start-Helper 'changed' (Install-Args $obs 'changed' $digest)
    Wait-Ready $job
    [IO.File]::WriteAllText($target, 'modified while waiting')
    $changed = Hash $target
    Release-Fixture $obs $gate
    Finish-Job $job $false 'Installed binary changed while waiting for OBS'
    Assert-True ((Hash $target) -eq $changed -and -not (Test-Path $backup)) 'Changed target overwritten'
    [IO.File]::WriteAllText($target, 'original binary')
    Write-Host 'PASS: changed target preserved'

    $gate = Join-Path $root 'gate4'; $obs = Start-Fixture $gate
    $job = Start-Helper 'install' (Install-Args $obs 'install' $digest)
    Wait-Ready $job
    Assert-True ((Hash $target) -eq $original -and -not (Test-Path $backup)) 'Installed before OBS exited'
    Release-Fixture $obs $gate
    Finish-Job $job $true 'RESULT=SUCCESS'
    Assert-True ((Hash $target) -eq $replacement -and (Hash (Join-Path $backup 'previous.bin')) -eq $original) 'Installation or backup hash mismatch'
    Write-Host 'PASS: install after OBS exit'

    $gate = Join-Path $root 'gate5'; $obs = Start-Fixture $gate
    $job = Start-Helper 'rollback' @('--rollback-after-obs',[string]$obs.Id,'10000',$target,$backup)
    Wait-Ready $job
    Assert-True ((Hash $target) -eq $replacement) 'Rolled back before OBS exited'
    Release-Fixture $obs $gate
    Finish-Job $job $true 'RESULT=SUCCESS'
    Assert-True ((Hash $target) -eq $original -and (Hash (Join-Path $backup 'previous.bin')) -eq $original) 'Rollback hash mismatch'
    Write-Host 'PASS: rollback after OBS exit'
    Write-Host '7/7 Windows handoff tests passed'

    # Version manager: use a separate job directory for every downloaded ZIP.
    & $Helper --version-manager-support
    Assert-True ($LASTEXITCODE -eq 0) 'Version-manager capability missing'
    function Version-Args($Obs, [string]$Name, [string]$SourceZip, [string]$Timeout='10000') {
        $dir = Join-Path $root ('ors-update-' + $Name)
        New-Item -ItemType Directory -Path $dir | Out-Null
        $download = Join-Path $dir 'package.zip'
        Copy-Item -LiteralPath $SourceZip -Destination $download
        return @('--install-version-after-obs', [string]$Obs.Id, $Timeout, $download, (Hash $download), $target, $backup, (Join-Path $dir 'candidate'))
    }
    # The legacy backup from the rollback is genuine. Give the new transaction
    # its own unique backup path so it never overwrites the existing recovery.
    $legacy = $backup
    $backup = Join-Path $pluginDir '.obs-remote-studio-backup-version'
    $unknown = Join-Path $pluginDir '.obs-remote-studio-backup-unknown'
    New-Item -ItemType Directory -Path $unknown | Out-Null
    [IO.File]::WriteAllText((Join-Path $unknown 'keep.txt'), 'unrelated')
    $gate = Join-Path $root 'gate-version1'; $obs = Start-Fixture $gate
    $job = Start-Helper 'version-timeout' (Version-Args $obs 'timeout' $zip '1500')
    Wait-Ready $job
    Finish-Job $job $false 'Timed out waiting for OBS'
    Assert-True ((Hash $target) -eq $original -and (Test-Path $legacy) -and -not (Test-Path $backup) -and -not $obs.HasExited) 'Failed version install changed state'
    Release-Fixture $obs $gate
    Write-Host 'PASS: failed version installation preserves original and recovery'

    $gate = Join-Path $root 'gate-version2'; $obs = Start-Fixture $gate
    $job = Start-Helper 'version-upgrade' (Version-Args $obs 'upgrade' $zip)
    Wait-Ready $job
    Release-Fixture $obs $gate
    Finish-Job $job $true 'RESULT=SUCCESS'
    Assert-True ((Hash $target) -eq $replacement -and -not (Test-Path $legacy) -and -not (Test-Path $backup)) 'Version upgrade retained a verified backup or wrong binary'
    Assert-True (-not (Test-Path (Join-Path $root 'ors-update-upgrade\package.zip')) -and -not (Test-Path (Join-Path $root 'ors-update-upgrade\candidate'))) 'Disposable upgrade files retained'
    Assert-True ((Get-Content -LiteralPath (Join-Path $unknown 'keep.txt') -Raw) -eq 'unrelated') 'Unrecognized backup was modified'
    Write-Host 'PASS: version upgrade cleans verified backups and temporary files'

    # Package the original bytes as a second published version, not a local rollback.
    [IO.File]::WriteAllText($candidate, 'original binary')
    $olderZip = Join-Path $root 'older.zip'
    Push-Location $packageDir
    try { cmake -E tar cf $olderZip --format=zip -- .; Assert-True ($LASTEXITCODE -eq 0) 'Older ZIP creation failed' } finally { Pop-Location }
    $gate = Join-Path $root 'gate-version3'; $obs = Start-Fixture $gate
    $job = Start-Helper 'version-downgrade' (Version-Args $obs 'downgrade' $olderZip)
    Wait-Ready $job
    Release-Fixture $obs $gate
    Finish-Job $job $true 'RESULT=SUCCESS'
    Assert-True ((Hash $target) -eq $original -and -not (Test-Path $backup) -and -not (Test-Path $legacy)) 'Downgrade failed or retained a verified backup'
    Assert-True (-not (Test-Path (Join-Path $root 'ors-update-downgrade\package.zip')) -and -not (Test-Path (Join-Path $root 'ors-update-downgrade\candidate'))) 'Disposable downgrade files retained'
    Write-Host 'PASS: version downgrade works without local backup'

    $gate = Join-Path $root 'gate-version4'; $obs = Start-Fixture $gate
    $job = Start-Helper 'version-identical' (Version-Args $obs 'identical' $olderZip)
    Finish-Job $job $true 'no restart needed'
    Assert-True ((Hash $target) -eq $original -and -not $obs.HasExited -and -not (Test-Path $backup)) 'Identical version changed state'
    Assert-True (-not (Test-Path (Join-Path $root 'ors-update-identical\package.zip')) -and -not (Test-Path (Join-Path $root 'ors-update-identical\candidate'))) 'Disposable identical-version files retained'
    Release-Fixture $obs $gate
    Write-Host 'PASS: identical version is a no-op'
    Write-Host '4/4 Windows version-manager tests passed'
    Write-Host '11/11 Windows handoff and version-manager tests passed'
} finally {
    # Only processes started by this test are cleaned up. Never terminate real OBS.
    foreach ($p in $processes) {
        try { if (-not $p.HasExited) { $p.Kill(); $p.WaitForExit() } } catch { Write-Warning $_ }
        $p.Dispose()
    }
    Write-Host "Test files and logs retained at $root"
}
