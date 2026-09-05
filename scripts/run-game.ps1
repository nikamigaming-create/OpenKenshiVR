# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param([string]$RuntimeManifest,[switch]$SkipLauncher,[ValidatePattern('^okvr-test-[A-Za-z0-9_-]+$')][string]$TestSave,[ValidateLength(1,100)][string]$TestStart,[switch]$StockRig)
$ErrorActionPreference='Stop'
$project=Split-Path $PSScriptRoot -Parent
$run=Join-Path $project 'local\game-run'
$saved=@{}
$overrides=@{OKVR_LOG=(Join-Path $run 'OpenKenshiVR.log');OKVR_SKIP_LAUNCHER=[string][int]$SkipLauncher.IsPresent}
$overrides.OKVR_CAPTURE_DIR=Join-Path $run 'captures'
New-Item -ItemType Directory -Force $overrides.OKVR_CAPTURE_DIR | Out-Null
if($TestSave){$overrides.OKVR_TEST_SAVE=$TestSave}
if($TestStart){$overrides.OKVR_TEST_START=$TestStart}
$overrides.OKVR_RIG_STOCK=[string][int]$StockRig.IsPresent
if($TestSave -or $TestStart){
    $overrides.OKVR_RIG_DIAGNOSTIC_FILE=Join-Path $run 'rig-mode.txt'
    $(if($StockRig){'stock'}else{'tracked'}) | Set-Content -LiteralPath $overrides.OKVR_RIG_DIAGNOSTIC_FILE -Encoding ascii
}
if($RuntimeManifest) {
    $overrides.XR_RUNTIME_JSON=(Resolve-Path -LiteralPath $RuntimeManifest).Path
    $overrides.OPENXR_SIMULATOR_HEADLESS='1'
    $overrides.OPENXR_SIMULATOR_DATA_DIR=Join-Path $run 'sim-data'
    $overrides.OPENXR_SIMULATOR_LOG_PATH=Join-Path $run 'sim-runtime.log'
    New-Item -ItemType Directory -Force $overrides.OPENXR_SIMULATOR_DATA_DIR | Out-Null
}
try {
    foreach($name in $overrides.Keys) { $saved[$name]=[Environment]::GetEnvironmentVariable($name,'Process'); [Environment]::SetEnvironmentVariable($name,$overrides[$name],'Process') }
    $gameProcess=Start-Process -FilePath (Join-Path $run 'kenshi_x64.exe') -ArgumentList '--norestart' -WorkingDirectory $run -WindowStyle Hidden -PassThru
    @{pid=$gameProcess.Id;started=$gameProcess.StartTime.ToUniversalTime().ToString('o');path=(Join-Path $run 'kenshi_x64.exe')} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $run 'process.json')
    Write-Output "Kenshi test PID $($gameProcess.Id)"
} finally { foreach($name in $saved.Keys) { [Environment]::SetEnvironmentVariable($name,$saved[$name],'Process') } }
