# SPDX-License-Identifier: GPL-2.0-or-later
# Run with real OBS closed. All transactions use dummy files in a unique temp directory.
param([Parameter(Mandatory=$true)][string]$Helper)
$ErrorActionPreference = 'Stop'
$Helper = (Resolve-Path -LiteralPath $Helper).Path
if (Get-Process -Name obs64,obs32 -ErrorAction SilentlyContinue) { throw 'Close all OBS instances first' }
$root = Join-Path $env:TEMP ('ors-restart-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
$processes = New-Object 'System.Collections.Generic.List[System.Diagnostics.Process]'
$oldEnv = $env:ORS_RESTART_TEST
$env:ORS_RESTART_TEST = [guid]::NewGuid().ToString('N')
function Assert-True([bool]$Condition, [string]$Message) { if (-not $Condition) { throw $Message } }
function Hash([string]$Path) { (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant() }
function Start-JobHelper([string]$Name,[string[]]$Arguments) {
    $out = Join-Path $root ($Name + '.out'); $err = Join-Path $root ($Name + '.err')
    $quoted = ($Arguments | ForEach-Object { '"' + $_ + '"' }) -join ' '
    $p = Start-Process -FilePath $Helper -ArgumentList $quoted -PassThru -WindowStyle Hidden -RedirectStandardOutput $out -RedirectStandardError $err
    $null = $p.Handle; $processes.Add($p)
    @{ Process=$p; Out=$out; Err=$err }
}
function Read-Log($Job) { (Get-Content -LiteralPath $Job.Out -Raw -ErrorAction SilentlyContinue) + "`n" + (Get-Content -LiteralPath $Job.Err -Raw -ErrorAction SilentlyContinue) }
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
function Finish-Helper($Job,[bool]$Success,[string]$Expected) {
    Assert-True ($Job.Process.WaitForExit(15000)) 'Helper did not exit'
    $log = Read-Log $Job
    Assert-True ($null -ne $Job.Process.ExitCode) 'Missing helper exit code'
    Assert-True (($Job.Process.ExitCode -eq 0) -eq $Success) "Unexpected helper exit: $log"
    Assert-True ($log.Contains($Expected)) "Unexpected helper output: $log"
    $log
}
function New-Fixture([string]$Name) {
    $dir = Join-Path $root $Name; $cwd = Join-Path $dir 'original working directory'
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
function Wait-Restart($Obs) {
    $deadline = (Get-Date).AddSeconds(10)
    do {
        if (Test-Path -LiteralPath $Obs.Marker) {
            $lines = @(Get-Content -LiteralPath $Obs.Marker -ErrorAction SilentlyContinue)
            if ($lines.Count -eq 3) {
                Assert-True ($lines[0] -eq $Obs.Cwd -and $lines[1] -eq $env:ORS_RESTART_TEST -and $lines[2] -eq '0') 'Restart did not preserve cwd/environment or passed extra arguments'
                # Wait until the short-lived restarted fixture exits before the next test.
                $until = (Get-Date).AddSeconds(5)
                while ((Get-Process -Name obs64,obs32 -ErrorAction SilentlyContinue) -and (Get-Date) -lt $until) { Start-Sleep -Milliseconds 30 }
                Assert-True (-not (Get-Process -Name obs64,obs32 -ErrorAction SilentlyContinue)) 'Restarted fixture did not exit'
                return
            }
        }
        Start-Sleep -Milliseconds 30
    } while ((Get-Date) -lt $deadline)
    throw 'Restarted fixture marker not received'
}
try {
    $template = Join-Path $root 'fixture-template.exe'
    Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Threading;
using System.Reflection;
public static class ObsRestartFixture {
    public static void Main(string[] args) {
        string dir = Path.GetDirectoryName(Assembly.GetExecutingAssembly().Location);
        string gate = Path.Combine(dir, "gate");
        if (File.Exists(gate)) {
            File.WriteAllLines(Path.Combine(dir,"restarted.txt"),new string[] { Environment.CurrentDirectory, Environment.GetEnvironmentVariable("ORS_RESTART_TEST"), args.Length.ToString() });
            return;
        }
        for (int i=0; i<1800 && !File.Exists(gate); ++i) Thread.Sleep(50);
    }
}
'@ -Language CSharp -OutputAssembly $template -OutputType ConsoleApplication
    $plugin = Join-Path $root 'obs-remote-studio'; $package = Join-Path $root 'package'
    New-Item -ItemType Directory -Path $plugin,(Join-Path $package 'obs-remote-studio') -Force | Out-Null
    $target = Join-Path $plugin 'obs-remote-studio.dll'
    $backup = Join-Path $plugin '.obs-remote-studio-backup-test'
    $candidate = Join-Path $package 'obs-remote-studio\obs-remote-studio.dll'
    [IO.File]::WriteAllText($target,'original'); [IO.File]::WriteAllText($candidate,'replacement')
    $original = Hash $target; $replacement = Hash $candidate; $zip = Join-Path $root 'candidate.zip'
    Push-Location $package
    try { cmake -E tar cf $zip --format=zip -- .; Assert-True ($LASTEXITCODE -eq 0) 'ZIP creation failed' } finally { Pop-Location }
    $digest = Hash $zip
    function Install-Args($Obs,[string]$Name,[string]$Cwd) {
        @('--install-after-obs',[string]$Obs.Process.Id,'10000',$zip,$digest,$target,$backup,(Join-Path $root ('stage-'+$Name)),'--restart',$Cwd)
    }
    $obs = New-Fixture 'invalid'
    $job = Start-JobHelper 'invalid' (Install-Args $obs 'invalid' (Join-Path $root 'missing'))
    $log = Finish-Helper $job $false 'Missing path or symlink component'
    Assert-True (-not $log.Contains('READY') -and -not $obs.Process.HasExited -and (Hash $target) -eq $original) 'Invalid cwd changed state'
    Release-Fixture $obs
    Write-Host 'PASS: invalid restart working directory refused before READY'

    $obs = New-Fixture 'changed'
    $job = Start-JobHelper 'changed' (Install-Args $obs 'changed' $obs.Cwd)
    Wait-Ready $job
    [IO.File]::WriteAllText($target,'changed')
    $changed = Hash $target; Release-Fixture $obs
    $log = Finish-Helper $job $false 'Installed binary changed while waiting for OBS'
    Assert-True (-not $log.Contains('RESTART=') -and (Hash $target) -eq $changed -and -not (Test-Path $obs.Marker)) 'Failed transaction restarted OBS or replaced target'
    [IO.File]::WriteAllText($target,'original')
    Write-Host 'PASS: failed installation does not restart'

    $obs = New-Fixture 'install'
    $job = Start-JobHelper 'install' (Install-Args $obs 'install' $obs.Cwd)
    Wait-Ready $job
    Assert-True ((Hash $target) -eq $original -and -not (Test-Path $obs.Marker)) 'Changed target or restarted too early'
    Release-Fixture $obs
    $log = Finish-Helper $job $true 'RESTART=LAUNCHED'
    Assert-True ($log.Contains('RESULT=SUCCESS') -and (Hash $target) -eq $replacement -and (Hash (Join-Path $backup 'previous.bin')) -eq $original) 'Install hash or result mismatch'
    Wait-Restart $obs
    Write-Host 'PASS: restart after successful installation, cwd and environment preserved'

    $obs = New-Fixture 'rollback'
    $job = Start-JobHelper 'rollback' @('--rollback-after-obs',[string]$obs.Process.Id,'10000',$target,$backup,'--restart',$obs.Cwd)
    Wait-Ready $job; Release-Fixture $obs
    $log = Finish-Helper $job $true 'RESTART=LAUNCHED'
    Assert-True ($log.Contains('RESULT=SUCCESS') -and (Hash $target) -eq $original) 'Rollback hash or result mismatch'
    Wait-Restart $obs
    Write-Host 'PASS: restart after successful rollback'

    $backup = Join-Path $plugin '.obs-remote-studio-backup-failure'
    $obs = New-Fixture 'launch-failure'
    # Supply a separate valid directory initially, then remove it before replacement.
    $vanish = Join-Path $root 'vanishing cwd'; New-Item -ItemType Directory -Path $vanish | Out-Null
    $job = Start-JobHelper 'launch-failure' (Install-Args $obs 'launch-failure' $vanish)
    Wait-Ready $job; Remove-Item -LiteralPath $vanish; Release-Fixture $obs
    $log = Finish-Helper $job $true 'RESTART=FAILED:'
    Assert-True ($log.Contains('RESULT=SUCCESS') -and (Hash $target) -eq $replacement -and (Hash (Join-Path $backup 'previous.bin')) -eq $original) 'Launch failure damaged successful installation'
    Write-Host 'PASS: restart failure retains successful installation and backup'
    Write-Host '5/5 Windows restart tests passed'
} finally {
    foreach ($p in $processes) {
        try { if (-not $p.HasExited) { $p.Kill(); $p.WaitForExit() } } catch { Write-Warning $_ }
        $p.Dispose()
    }
    $env:ORS_RESTART_TEST = $oldEnv
    Write-Host "Test files and logs retained at $root"
}
