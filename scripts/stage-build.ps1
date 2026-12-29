# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param([switch]$Stereo)
$ErrorActionPreference='Stop'
$project=Split-Path $PSScriptRoot -Parent
$abi=& (Join-Path $PSScriptRoot 'get-game-abi.ps1')
$stage=[IO.Path]::GetFullPath((Join-Path $project 'local\game-run'))
$exe=Join-Path $stage 'kenshi_x64.exe'
if(!(Test-Path -LiteralPath $exe)){throw 'Run stage-game.ps1 once to prepare the isolated installation'}
if((Get-FileHash -LiteralPath $exe -Algorithm MD5).Hash -ne 'DF4A5A7EF8A29DEB24B70E7B7F4A222A'){throw 'Unsupported isolated executable'}
foreach($process in Get-Process -Name kenshi_x64,Kenshi_GOG_x64 -ErrorAction SilentlyContinue) {
    if(!$process.HasExited -and $process.Path -and [IO.Path]::GetDirectoryName($process.Path) -eq $stage){throw 'Close the isolated game before replacing its paired modules'}
}
$files=@('OpenKenshiVR.dll','OpenKenshiVR_Game.dll')
foreach($name in $files){if(!(Test-Path -LiteralPath (Join-Path $project "build\Release\$name"))){throw "Build is missing $name"}}
# Prepare the complete pair before replacing either module. Analysis tools can
# retain read mappings after a game exits: rename the old files into a local
# rollback archive instead of overwriting their mapped contents.
$transaction=Join-Path $project ('local\stage-history\'+[DateTime]::UtcNow.ToString('yyyyMMddTHHmmssfff')+'-'+[Guid]::NewGuid().ToString('N'))
$candidate=Join-Path $transaction 'candidate'
$previous=Join-Path $transaction 'previous'
New-Item -ItemType Directory -Path $candidate,$previous -Force | Out-Null
foreach($name in $files){
    $source=Join-Path $project "build\Release\$name"
    $destination=Join-Path $candidate $name
    Copy-Item -LiteralPath $source -Destination $destination
    if((Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash -ne (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash){throw "Candidate hash mismatch: $name"}
}
$config=Get-Content -LiteralPath (Join-Path $project 'config\OpenKenshiVR.ini') -Raw
if($Stereo){$config=$config -replace 'experimental_stereo=0','experimental_stereo=1'}
[IO.File]::WriteAllText((Join-Path $candidate 'OpenKenshiVR.ini'),$config)
$manifest=@{utc=[DateTime]::UtcNow.ToString('o');abi=$abi;experimental_stereo=$Stereo.IsPresent;game_launched=$false;modules=@()}
foreach($name in $files){$manifest.modules+=@{file=$name;sha256=(Get-FileHash -LiteralPath (Join-Path $candidate $name) -Algorithm SHA256).Hash}}
$manifest | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $candidate 'build-manifest.json')
# Generated models have one fixed slot and are rebuilt, never archived. The
# plugin checks each file and falls back to its built-in shape if one is bad.
$gear=Join-Path $project 'build\Release\gear'
$gearStage=Join-Path $stage 'OpenKenshiVR\gear'
$models=@(Get-ChildItem -LiteralPath $gear -Filter '*.okg' -File -ErrorAction SilentlyContinue)
if($models.Count){New-Item -ItemType Directory -Path $gearStage -Force | Out-Null}
foreach($model in $models){Copy-Item -LiteralPath $model.FullName -Destination (Join-Path $gearStage $model.Name) -Force}
if(!$models.Count){Write-Warning 'No VR gear models staged. Run: python tools/build_gear.py'}
$saved=@();$installed=@()
try {
    foreach($name in @($files)+@('OpenKenshiVR.ini','build-manifest.json')) {
        $destination=Join-Path $stage $name
        if(Test-Path -LiteralPath $destination){Move-Item -LiteralPath $destination -Destination (Join-Path $previous $name);$saved+=,$name}
        Move-Item -LiteralPath (Join-Path $candidate $name) -Destination $destination
        $installed+=,$name
    }
} catch {
    $failure=$_
    foreach($name in $installed){Move-Item -LiteralPath (Join-Path $stage $name) -Destination (Join-Path $candidate $name)}
    foreach($name in $saved){Move-Item -LiteralPath (Join-Path $previous $name) -Destination (Join-Path $stage $name)}
    throw $failure
}
Write-Output "Paired x64 modules staged in $stage; experimental stereo=$($Stereo.IsPresent). Game not launched."
Write-Output "Previous paired files retained in $previous"
