# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param([switch]$Stereo)
$ErrorActionPreference='Stop'
$project=Split-Path $PSScriptRoot -Parent
$stage=[IO.Path]::GetFullPath((Join-Path $project 'local\game-run'))
$exe=Join-Path $stage 'kenshi_x64.exe'
if(!(Test-Path -LiteralPath $exe)){throw 'Run stage-game.ps1 once to prepare the isolated installation'}
if((Get-FileHash -LiteralPath $exe -Algorithm MD5).Hash -ne 'DF4A5A7EF8A29DEB24B70E7B7F4A222A'){throw 'Unsupported isolated executable'}
foreach($process in Get-Process -Name kenshi_x64,Kenshi_GOG_x64 -ErrorAction SilentlyContinue) {
    if($process.Path -and [IO.Path]::GetDirectoryName($process.Path) -eq $stage){throw 'Close the isolated game before replacing its paired modules'}
}
$files=@('OpenKenshiVR.dll','OpenKenshiVR_Game.dll')
foreach($name in $files){if(!(Test-Path -LiteralPath (Join-Path $project "build\Release\$name"))){throw "Build is missing $name"}}
foreach($name in $files){Copy-Item -LiteralPath (Join-Path $project "build\Release\$name") -Destination (Join-Path $stage $name) -Force}
$config=Get-Content -LiteralPath (Join-Path $project 'config\OpenKenshiVR.ini') -Raw
if($Stereo){$config=$config -replace 'experimental_stereo=0','experimental_stereo=1'}
[IO.File]::WriteAllText((Join-Path $stage 'OpenKenshiVR.ini'),$config)
$manifest=@{utc=[DateTime]::UtcNow.ToString('o');abi=10;experimental_stereo=$Stereo.IsPresent;game_launched=$false;modules=@()}
foreach($name in $files){$manifest.modules+=@{file=$name;sha256=(Get-FileHash -LiteralPath (Join-Path $stage $name) -Algorithm SHA256).Hash}}
$manifest | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $stage 'build-manifest.json')
Write-Output "Paired x64 modules staged in $stage; experimental stereo=$($Stereo.IsPresent). Game not launched."
