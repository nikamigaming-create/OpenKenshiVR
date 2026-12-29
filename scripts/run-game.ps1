# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param([string]$RuntimeManifest,[switch]$UseSystemRuntime,[switch]$SkipLauncher,[ValidatePattern('^okvr-test-[A-Za-z0-9_-]+$')][string]$TestSave,[ValidateLength(1,100)][string]$TestStart,[switch]$StockRig,[switch]$RigBoneInventory,[switch]$RigHandGeometry,[switch]$RigHandCurl,[switch]$TurretAudit,[switch]$FrameTiming)
$ErrorActionPreference='Stop'
if($TestSave -and $TestStart) { throw 'Choose either -TestSave or -TestStart for one run.' }
if($RuntimeManifest -and $UseSystemRuntime) { throw 'Choose either -RuntimeManifest or -UseSystemRuntime for one run.' }
$project=Split-Path $PSScriptRoot -Parent
$run=Join-Path $project 'local\game-run'
$gamePath=Join-Path $run 'kenshi_x64.exe'
if(!(Test-Path -LiteralPath $gamePath -PathType Leaf)) { throw 'Run stage-game.ps1 and stage-build.ps1 to prepare the isolated installation first.' }
$saved=@{}
$overrides=@{OKVR_LOG=(Join-Path $run 'OpenKenshiVR.log');OKVR_SKIP_LAUNCHER=[string][int]$SkipLauncher.IsPresent}
# Test automation must come from this invocation, never an inherited shell variable.
$overrides.OKVR_TEST_SAVE=$null
$overrides.OKVR_TEST_START=$null
$overrides.OKVR_RIG_DIAGNOSTIC_FILE=$null
$overrides.OKVR_RIG_BONE_INVENTORY=[string][int]$RigBoneInventory.IsPresent
$overrides.OKVR_RIG_HAND_GEOMETRY=[string][int]$RigHandGeometry.IsPresent
$overrides.OKVR_RIG_HAND_CURL=$null
if($PSBoundParameters.ContainsKey('RigHandCurl')){$overrides.OKVR_RIG_HAND_CURL=[string][int]$RigHandCurl.IsPresent}
$overrides.OKVR_TURRET_AUDIT=[string][int]$TurretAudit.IsPresent
$overrides.OKVR_FRAME_TIMING=[string][int]$FrameTiming.IsPresent
$overrides.OKVR_CAPTURE_DIR=Join-Path $run 'captures'
New-Item -ItemType Directory -Force $overrides.OKVR_CAPTURE_DIR | Out-Null
if($TestSave){$overrides.OKVR_TEST_SAVE=$TestSave}
if($TestStart){$overrides.OKVR_TEST_START=$TestStart}
$overrides.OKVR_RIG_STOCK=[string][int]$StockRig.IsPresent
if($TestSave -or $TestStart){
    $overrides.OKVR_RIG_DIAGNOSTIC_FILE=Join-Path $run 'rig-mode.txt'
    $(if($StockRig){'stock'}else{'tracked'}) | Set-Content -LiteralPath $overrides.OKVR_RIG_DIAGNOSTIC_FILE -Encoding ascii
}
if($UseSystemRuntime) {
    foreach($name in @('XR_RUNTIME_JSON','OPENXR_SIMULATOR_HEADLESS','OPENXR_SIMULATOR_DATA_DIR','OPENXR_SIMULATOR_LOG_PATH')) { $overrides[$name]=$null }
} elseif($RuntimeManifest) {
    $overrides.XR_RUNTIME_JSON=(Resolve-Path -LiteralPath $RuntimeManifest).Path
    $overrides.OPENXR_SIMULATOR_HEADLESS='1'
    $overrides.OPENXR_SIMULATOR_DATA_DIR=Join-Path $run 'sim-data'
    $overrides.OPENXR_SIMULATOR_LOG_PATH=Join-Path $run 'sim-runtime.log'
    New-Item -ItemType Directory -Force $overrides.OPENXR_SIMULATOR_DATA_DIR | Out-Null
}
try {
    foreach($name in $overrides.Keys) { $saved[$name]=[Environment]::GetEnvironmentVariable($name,'Process'); [Environment]::SetEnvironmentVariable($name,$overrides[$name],'Process') }
    $gameProcess=Start-Process -FilePath $gamePath -ArgumentList '--norestart' -WorkingDirectory $run -WindowStyle Hidden -PassThru
    @{pid=$gameProcess.Id;started=$gameProcess.StartTime.ToUniversalTime().ToString('o');path=$gamePath} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $run 'process.json')
    Write-Output "Kenshi test PID $($gameProcess.Id)"
} finally { foreach($name in $saved.Keys) { [Environment]::SetEnvironmentVariable($name,$saved[$name],'Process') } }
