# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param([string]$RuntimeManifest,[switch]$UseSystemRuntime)
$ErrorActionPreference='Stop'
if($RuntimeManifest -and $UseSystemRuntime){throw 'Choose either -RuntimeManifest or -UseSystemRuntime.'}
$project=Split-Path $PSScriptRoot -Parent
$abi=& (Join-Path $PSScriptRoot 'get-game-abi.ps1')
$run=Join-Path $project 'local\game-run'
$issues=New-Object 'System.Collections.Generic.List[string]'
$exe=Join-Path $run 'kenshi_x64.exe'
if(!(Test-Path -LiteralPath $exe -PathType Leaf)) { $issues.Add('Isolated game is missing; run stage-game.ps1 first.') }
elseif((Get-FileHash -LiteralPath $exe -Algorithm MD5).Hash -ne 'DF4A5A7EF8A29DEB24B70E7B7F4A222A') { $issues.Add('Isolated executable is unsupported.') }
$manifestPath=Join-Path $run 'build-manifest.json'
$manifest=$null
if(Test-Path -LiteralPath $manifestPath -PathType Leaf) { $manifest=Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json }
if(!$manifest -or $manifest.abi -ne $abi -or !$manifest.experimental_stereo) { $issues.Add("Expected a paired stereo build for ABI $abi. Run stage-build.ps1 -Stereo.") }
foreach($name in @('OpenKenshiVR.dll','OpenKenshiVR_Game.dll')) {
    $module=Join-Path $run $name
    $record=@($manifest.modules | Where-Object { $_.file -eq $name })
    if(!(Test-Path -LiteralPath $module -PathType Leaf) -or $record.Count -ne 1) { $issues.Add("Missing staged module or manifest entry: $name");continue }
    if((Get-FileHash -LiteralPath $module -Algorithm SHA256).Hash -ne $record[0].sha256) { $issues.Add("Staged module does not match its manifest: $name") }
}
$configPath=Join-Path $run 'OpenKenshiVR.ini'
if(!(Test-Path -LiteralPath $configPath -PathType Leaf) -or (Get-Content -LiteralPath $configPath -Raw) -notmatch '(?m)^\s*experimental_stereo\s*=\s*1\s*$') { $issues.Add('Experimental stereo is disabled in the staged configuration.') }
$steam=Get-ItemProperty 'HKCU:\Software\Valve\Steam\ActiveProcess' -ErrorAction SilentlyContinue
$steamState='unavailable_in_this_user_context'
if($steam -and $steam.pid) {
    $client=Get-Process -Id $steam.pid -ErrorAction SilentlyContinue
    if($client -and $client.ProcessName -eq 'steam') { $steamState='registered_client_running' }
    else { $steamState='stale_registration';$issues.Add('Steam registers a client PID that is no longer running. Restart Steam normally when other game sessions can be closed.') }
} else { $issues.Add('No Steam user registration is visible. Run this check and the isolated launcher as the same Windows user as Steam.') }
$runtime=$RuntimeManifest
if(!$runtime -and !$UseSystemRuntime){$runtime=[Environment]::GetEnvironmentVariable('XR_RUNTIME_JSON','Process')}
if(!$runtime){$registry=Get-ItemProperty 'HKLM:\SOFTWARE\Khronos\OpenXR\1' -ErrorAction SilentlyContinue;$runtime=$registry.ActiveRuntime}
if(!$runtime -or !(Test-Path -LiteralPath $runtime -PathType Leaf)) { $issues.Add('No readable OpenXR runtime manifest is selected.') }
else {
    try {
        $runtimeData=Get-Content -LiteralPath $runtime -Raw | ConvertFrom-Json
        $library=$runtimeData.runtime.library_path
        if(!$library){throw 'Manifest has no runtime library.'}
        if(![IO.Path]::IsPathRooted($library)){$library=Join-Path (Split-Path $runtime -Parent) $library}
        if(!(Test-Path -LiteralPath $library -PathType Leaf)){throw 'Runtime library is missing.'}
    } catch { $issues.Add("Invalid OpenXR runtime: $($_.Exception.Message)") }
}
[PSCustomObject]@{
    isolated_path=$run
    steam_state=$steamState
    openxr_manifest=$runtime
    launch_checks_passed=($issues.Count -eq 0)
    native_game_acceptance='unproven'
    physical_headset_acceptance='unproven'
    issues=@($issues.ToArray())
} | ConvertTo-Json -Depth 4
if($issues.Count){exit 1}
