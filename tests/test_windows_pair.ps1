# SPDX-License-Identifier: GPL-2.0-or-later
# Windows PowerShell 5.1; real OBS must be closed. Only disposable files are used.
param([Parameter(Mandatory=$true)][string]$Helper)
$ErrorActionPreference = 'Stop'
$Helper = (Resolve-Path -LiteralPath $Helper).Path
if (Get-Process -Name obs64,obs32 -ErrorAction SilentlyContinue) { throw 'Close all OBS instances first' }
$root = Join-Path $env:TEMP ('ors-pair-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
$processes = New-Object 'System.Collections.Generic.List[System.Diagnostics.Process]'
$oldEnv = $env:ORS_PAIR_TEST
$env:ORS_PAIR_TEST = [guid]::NewGuid().ToString('N')
function Assert-True([bool]$Condition,[string]$Message) { if (-not $Condition) { throw $Message } }
function Hash([string]$Path) { (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant() }
function New-Case([string]$Name) {
    $dir = Join-Path $root $Name
    $plugin = Join-Path $dir 'obs-remote-studio'
    $updater = Join-Path $plugin 'updater'
    New-Item -ItemType Directory -Path $updater -Force | Out-Null
    $target = Join-Path $plugin 'obs-remote-studio.dll'
    $installed = Join-Path $updater 'obs-remote-studio-updater.exe'
    [IO.File]::WriteAllText($target,'original plugin')
    Copy-Item -LiteralPath $Helper -Destination $installed
    @{ Dir=$dir; Target=$target; Installed=$installed; Lock=(Join-Path $plugin '.obs-remote-studio-update-lock') }
}
function New-Package($Case,[string]$Name,[string]$PluginText,[string]$NextHelper,[bool]$OmitHelper=$false) {
    $dir = Join-Path $Case.Dir ('ors-update-' + $Name)
    $stage = Join-Path $Case.Dir ('package-' + $Name)
    New-Item -ItemType Directory -Path $dir,(Join-Path $stage 'obs-remote-studio'),(Join-Path $stage 'updater') -Force | Out-Null
    $runner = Join-Path $dir 'obs-remote-studio-updater.exe'
    Copy-Item -LiteralPath $Case.Installed -Destination $runner
    [IO.File]::WriteAllText((Join-Path $stage 'obs-remote-studio\obs-remote-studio.dll'),$PluginText)
    if (-not $OmitHelper) { Copy-Item -LiteralPath $NextHelper -Destination (Join-Path $stage 'updater\obs-remote-studio-updater.exe') }
    $zip = Join-Path $dir 'package.zip'
    Push-Location $stage
    try { cmake -E tar cf $zip --format=zip -- .; Assert-True ($LASTEXITCODE -eq 0) 'ZIP creation failed' } finally { Pop-Location }
    @{ Dir=$dir; Runner=$runner; Zip=$zip; Digest=(Hash $zip); Log=(Join-Path $dir 'result.log'); Err=(Join-Path $Case.Dir ($Name+'.err')) }
}
function New-Fixture($Case,[string]$Name) {
    $dir = Join-Path $Case.Dir ('obs-'+$Name); $cwd = Join-Path $dir 'original working directory'
    New-Item -ItemType Directory -Path $cwd -Force | Out-Null
    $exe = Join-Path $dir 'obs64.exe'; Copy-Item -LiteralPath $template -Destination $exe
    $p = Start-Process -FilePath $exe -WorkingDirectory $cwd -PassThru -WindowStyle Hidden
    $null = $p.Handle; $processes.Add($p)
    @{ Process=$p; Cwd=$cwd; Gate=(Join-Path $dir 'gate'); Marker=(Join-Path $dir 'restarted.txt') }
}
function Release-Fixture($Obs) {
    New-Item -ItemType File -Path $Obs.Gate | Out-Null
    Assert-True ($Obs.Process.WaitForExit(5000)) 'Fixture did not exit'
}
function Start-Pair($Case,$Package,$Obs,[string]$Timeout='10000',[bool]$Restart=$false,[string]$Digest='',[bool]$UseInstalled=$false) {
    if (-not $Digest) { $Digest = $Package.Digest }
    $arguments = @('--install-release-after-obs',[string]$Obs.Process.Id,$Timeout,$Package.Zip,$Digest,$Case.Target)
    if ($Restart) { $arguments += @('--restart',$Obs.Cwd) }
    $quoted = ($arguments | ForEach-Object { '"'+$_+'"' }) -join ' '
    $exe = if ($UseInstalled) { $Case.Installed } else { $Package.Runner }
    $p = Start-Process -FilePath $exe -ArgumentList $quoted -PassThru -WindowStyle Hidden -RedirectStandardOutput $Package.Log -RedirectStandardError $Package.Err
    $null = $p.Handle; $processes.Add($p)
    @{ Process=$p; Package=$Package }
}
function Read-Result($Job) { (Get-Content -LiteralPath $Job.Package.Log -Raw -ErrorAction SilentlyContinue) + "`n" + (Get-Content -LiteralPath $Job.Package.Err -Raw -ErrorAction SilentlyContinue) }
function Wait-Ready($Job) {
    $deadline = (Get-Date).AddSeconds(10)
    do {
        $log = Read-Result $Job
        if ($log -match '(?m)^READY\r?$') { Assert-True (-not $Job.Process.HasExited) 'Helper exited after READY'; return }
        if ($Job.Process.HasExited) { throw "Helper exited before READY: $log" }
        Start-Sleep -Milliseconds 30
    } while ((Get-Date) -lt $deadline)
    throw 'Timed out waiting for READY'
}
function Finish-Pair($Job,[bool]$Success,[string]$Expected) {
    Assert-True ($Job.Process.WaitForExit(15000)) 'Helper did not exit'
    $log = Read-Result $Job
    Assert-True ($null -ne $Job.Process.ExitCode) 'Missing helper exit code'
    Assert-True (($Job.Process.ExitCode -eq 0) -eq $Success) "Unexpected exit: $log"
    Assert-True ($log.Contains($Expected)) "Unexpected log: $log"
    Assert-True ($log.Contains('RESULT=SUCCESS') -eq $Success) "Unexpected result: $log"
    if ($Success) { Assert-True ($log -match '(?m)^JOB=FINISHED\r?$') 'Missing completion marker' }
    $log
}
function Assert-Pair($Case,[string]$PluginText,[string]$HelperHash) {
    Assert-True (([IO.File]::ReadAllText($Case.Target) -ceq $PluginText) -and ((Hash $Case.Installed) -eq $HelperHash)) 'Installed pair mismatch'
    Assert-True (-not (Test-Path -LiteralPath $Case.Lock)) 'Unexpected transaction lock'
    $backups = @(Get-ChildItem -LiteralPath (Split-Path -Parent $Case.Target) -Directory -Force -Filter '.obs-remote-studio-backup-*')
    Assert-True ($backups.Count -eq 0) 'Permanent backup retained'
}
function Clean-Job($Case,$Package) {
    Assert-True (-not (Test-Path -LiteralPath $Package.Zip)) 'Completed ZIP was retained'
    $logHash = Hash $Package.Log
    $result = & $Case.Installed --cleanup-finished-job $Case.Dir $Package.Dir $logHash
    Assert-True ($LASTEXITCODE -eq 0 -and ($result -contains 'CLEANUP=SUCCESS')) 'Cleanup failed'
    Assert-True (-not (Test-Path -LiteralPath $Package.Dir)) 'Completed job remains'
}
function Wait-Restart($Obs) {
    $deadline = (Get-Date).AddSeconds(10)
    do {
        if (Test-Path -LiteralPath $Obs.Marker) {
            $lines = @(Get-Content -LiteralPath $Obs.Marker -ErrorAction SilentlyContinue)
            if ($lines.Count -eq 3) {
                Assert-True ($lines[0] -eq $Obs.Cwd -and $lines[1] -eq $env:ORS_PAIR_TEST -and $lines[2] -eq '0') 'Restart did not preserve cwd/environment'
                while ((Get-Process -Name obs64,obs32 -ErrorAction SilentlyContinue) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 30 }
                Assert-True (-not (Get-Process -Name obs64,obs32 -ErrorAction SilentlyContinue)) 'Restarted fixture still running'
                return
            }
        }
        Start-Sleep -Milliseconds 30
    } while ((Get-Date) -lt $deadline)
    throw 'Restart marker not received'
}
try {
    $template = Join-Path $root 'fixture-template.exe'
    Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Threading;
using System.Reflection;
public static class ObsPairFixture {
    public static void Main(string[] args) {
        string dir = Path.GetDirectoryName(Assembly.GetExecutingAssembly().Location);
        string gate = Path.Combine(dir,"gate");
        if (File.Exists(gate)) {
            File.WriteAllLines(Path.Combine(dir,"restarted.txt"),new string[] { Environment.CurrentDirectory, Environment.GetEnvironmentVariable("ORS_PAIR_TEST"), args.Length.ToString() });
            return;
        }
        for (int i=0; i<1800 && !File.Exists(gate); ++i) Thread.Sleep(50);
    }
}
'@ -Language CSharp -OutputAssembly $template -OutputType ConsoleApplication
    # A disposable PE overlay gives us a second executable with different bytes.
    # Verify it runs before using it as a candidate; never modify the real helper.
    $next = Join-Path $root 'candidate-helper.exe'
    Copy-Item -LiteralPath $Helper -Destination $next
    $stream = [IO.File]::Open($next,[IO.FileMode]::Append)
    try { $stream.WriteByte(42) } finally { $stream.Dispose() }
    $oldHash = Hash $Helper; $newHash = Hash $next
    Assert-True ($oldHash -ne $newHash) 'Fixture helpers must differ'
    & $next --paired-release-support
    Assert-True ($LASTEXITCODE -eq 0) 'Candidate fixture executable cannot run'

    $case = New-Case 'upgrade-downgrade'
    $pkg = New-Package $case 'upgrade' 'new plugin' $next
    $obs = New-Fixture $case 'upgrade'; $job = Start-Pair $case $pkg $obs -Restart $true
    Wait-Ready $job
    Assert-True ((Hash $case.Installed) -eq $oldHash -and [IO.File]::ReadAllText($case.Target) -ceq 'original plugin') 'Pair changed before OBS exited'
    Release-Fixture $obs
    $null = Finish-Pair $job $true 'RESTART=LAUNCHED'
    Wait-Restart $obs; Assert-Pair $case 'new plugin' $newHash; Clean-Job $case $pkg
    Write-Host 'PASS: paired upgrade, restart and cleanup'

    $pkg = New-Package $case 'downgrade' 'original plugin' $Helper
    $obs = New-Fixture $case 'downgrade'; $job = Start-Pair $case $pkg $obs
    Wait-Ready $job; Release-Fixture $obs
    $null = Finish-Pair $job $true 'Plugin and updater installed'
    Assert-Pair $case 'original plugin' $oldHash; Clean-Job $case $pkg
    Write-Host 'PASS: paired downgrade without retained backups'

    $pkg = New-Package $case 'identical' 'original plugin' $Helper
    $obs = New-Fixture $case 'identical'; $job = Start-Pair $case $pkg $obs -Restart $true
    $log = Finish-Pair $job $true 'already installed'
    Assert-True (-not $log.Contains('READY') -and -not $log.Contains('RESTART=') -and -not $obs.Process.HasExited) 'Identical version requested shutdown/restart'
    Assert-Pair $case 'original plugin' $oldHash; Clean-Job $case $pkg; Release-Fixture $obs
    Write-Host 'PASS: identical pair is a no-op'

    $case = New-Case 'bad-digest'; $pkg = New-Package $case 'bad' 'new plugin' $next
    $obs = New-Fixture $case 'bad'; $job = Start-Pair $case $pkg $obs -Digest ('0'*64)
    $log = Finish-Pair $job $false 'ZIP SHA-256 mismatch'
    Assert-True (-not $log.Contains('READY') -and -not $obs.Process.HasExited) 'Bad digest requested shutdown'
    Assert-Pair $case 'original plugin' $oldHash; Release-Fixture $obs
    Write-Host 'PASS: bad checksum preserves pair'

    $case = New-Case 'missing'; $pkg = New-Package $case 'missing' 'new plugin' $next -OmitHelper $true
    $obs = New-Fixture $case 'missing'; $job = Start-Pair $case $pkg $obs
    $log = Finish-Pair $job $false 'Updater refused:'
    Assert-True (-not $log.Contains('READY') -and -not $obs.Process.HasExited) 'Missing helper requested shutdown'
    Assert-Pair $case 'original plugin' $oldHash; Release-Fixture $obs
    Write-Host 'PASS: missing helper refused'

    $case = New-Case 'timeout'; $pkg = New-Package $case 'timeout' 'new plugin' $next
    $obs = New-Fixture $case 'timeout'; $job = Start-Pair $case $pkg $obs -Timeout '1500'
    Wait-Ready $job; $null = Finish-Pair $job $false 'Timed out waiting for OBS'
    Assert-True (-not $obs.Process.HasExited) 'Timeout stopped OBS'
    Assert-Pair $case 'original plugin' $oldHash; Release-Fixture $obs
    Write-Host 'PASS: timeout preserves pair and OBS'

    $case = New-Case 'installed-runner'; $pkg = New-Package $case 'installed' 'new plugin' $next
    $obs = New-Fixture $case 'installed'; $job = Start-Pair $case $pkg $obs -UseInstalled $true
    $log = Finish-Pair $job $false 'separate temporary helper copy'
    Assert-True (-not $log.Contains('READY') -and -not $obs.Process.HasExited) 'Installed runner requested shutdown'
    Assert-Pair $case 'original plugin' $oldHash; Release-Fixture $obs
    Write-Host 'PASS: installed executable cannot update itself directly'

    $case = New-Case 'changed-helper'; $pkg = New-Package $case 'changed' 'new plugin' $next
    $obs = New-Fixture $case 'changed'; $job = Start-Pair $case $pkg $obs
    Wait-Ready $job
    Copy-Item -LiteralPath $next -Destination $case.Installed -Force
    Release-Fixture $obs
    $null = Finish-Pair $job $false 'Paired files changed before replacement'
    Assert-Pair $case 'original plugin' $newHash
    Write-Host 'PASS: externally changed helper is not overwritten'

    $case = New-Case 'second-obs'; $pkg = New-Package $case 'second' 'new plugin' $next
    $obs = New-Fixture $case 'first'; $other = New-Fixture $case 'other'
    $job = Start-Pair $case $pkg $obs
    Wait-Ready $job; Release-Fixture $obs
    $null = Finish-Pair $job $false 'Another OBS instance is running'
    Assert-True (-not $other.Process.HasExited) 'Second OBS was stopped'
    Assert-Pair $case 'original plugin' $oldHash; Release-Fixture $other
    Write-Host 'PASS: second OBS blocks paired replacement'

    $case = New-Case 'locked-plugin'; $pkg = New-Package $case 'locked' 'new plugin' $next
    $obs = New-Fixture $case 'locked'; $job = Start-Pair $case $pkg $obs -Restart $true
    Wait-Ready $job
    # Keep read/write sharing but deny deletion/rename of the dummy DLL.
    $file = [IO.File]::Open($case.Target,[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite)
    try { Release-Fixture $obs; $log = Finish-Pair $job $false 'Windows replacement failed' } finally { $file.Dispose() }
    Assert-True (-not $log.Contains('RESTART=') -and -not (Test-Path -LiteralPath $obs.Marker)) 'Failed replacement restarted OBS'
    Assert-Pair $case 'original plugin' $oldHash
    Assert-True (Test-Path -LiteralPath $pkg.Zip) 'Failed job removed its package'
    Write-Host 'PASS: blocked DLL replacement restores helper and does not restart'
    Write-Host '10/10 Windows paired handoff tests passed'
} finally {
    foreach ($p in $processes) {
        try { if (-not $p.HasExited) { $p.Kill(); $p.WaitForExit() } } catch { Write-Warning $_ }
        $p.Dispose()
    }
    $env:ORS_PAIR_TEST = $oldEnv
    Write-Host "Test files and logs retained at $root"
}
