# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param([Parameter(Mandatory=$true)][string]$GameDirectory)
$ErrorActionPreference='Stop'
$project=Split-Path $PSScriptRoot -Parent
$stage=[IO.Path]::GetFullPath((Join-Path $project 'local\game-run'))
foreach($process in Get-Process -Name kenshi_x64,Kenshi_GOG_x64 -ErrorAction SilentlyContinue) {
    if(!$process.HasExited -and $process.Path -and [IO.Path]::GetDirectoryName($process.Path) -eq $stage){throw 'Close the isolated game before preparing its installation'}
}
# Initial preparation also installs a complete pair through stage-build. Fail
# before copying game files when either half of the built adapter is missing.
foreach($name in @('OpenKenshiVR.dll','OpenKenshiVR_Game.dll')) {
    if(!(Test-Path -LiteralPath (Join-Path $project "build\Release\$name") -PathType Leaf)){throw "Build is missing $name"}
}
$release=Join-Path $project '.deps\RE_Kenshi_v0.3.5_loose'
$exe=Join-Path $GameDirectory 'kenshi_x64.exe'
if ((Get-FileHash -LiteralPath $exe -Algorithm MD5).Hash -ne '8A03C256F0DA1555D9CCEB939B41530A') { throw 'Expected the supported Steam 1.0.68 executable' }
New-Item -ItemType Directory -Force $stage | Out-Null
$compatible=Join-Path $stage 'kenshi_x64.exe'
if (!(Test-Path -LiteralPath $compatible)) {
    & (Join-Path $release 'tools\courgette64.exe') -apply $exe (Join-Path $release 'tools\kenshi_x64.exe.patch') $compatible
    if ($LASTEXITCODE -ne 0) { throw 'RE_Kenshi compatibility patch failed' }
}
if ((Get-FileHash -LiteralPath $compatible -Algorithm MD5).Hash -ne 'DF4A5A7EF8A29DEB24B70E7B7F4A222A') { throw 'Unexpected compatibility executable hash' }
# Copy dependencies. Avoid loading the user's unrelated proxy/injector DLLs.
foreach($file in Get-ChildItem -LiteralPath $GameDirectory -File) {
    if ($file.Extension -eq '.dll' -and $file.Name -notin @('dinput8.dll','dxgi.dll','d3d11.dll','RE_Kenshi.dll','KenshiLib.dll','CompressToolsLib.dll')) {
        Copy-Item -LiteralPath $file.FullName -Destination (Join-Path $stage $file.Name) -Force
    }
}
foreach($name in @('resources.cfg','controls.cfg','currentVersion.txt','steam_appid.txt','settings.cfg','kenshi.cfg')) {
    Copy-Item -LiteralPath (Join-Path $GameDirectory $name) -Destination (Join-Path $stage $name) -Force
}
foreach($name in @('RE_Kenshi.dll','KenshiLib.dll','CompressToolsLib.dll','RE_Kenshi')) {
    Copy-Item -LiteralPath (Join-Path $release "install\$name") -Destination $stage -Recurse -Force
}
foreach($name in @('data','mods','save','logs','_screens')) { New-Item -ItemType Directory -Force (Join-Path $stage $name) | Out-Null }
foreach($folder in Get-ChildItem -LiteralPath (Join-Path $GameDirectory 'data') -Directory) {
    $link=Join-Path $stage "data\$($folder.Name)"
    if (!(Test-Path -LiteralPath $link)) { New-Item -ItemType Junction -Path $link -Target $folder.FullName | Out-Null }
}
foreach($file in Get-ChildItem -LiteralPath (Join-Path $GameDirectory 'data') -File) {
    Copy-Item -LiteralPath $file.FullName -Destination (Join-Path $stage "data\$($file.Name)") -Force
}
foreach($name in @('locale','dependencies')) {
    $link=Join-Path $stage $name
    if (!(Test-Path -LiteralPath $link)) { New-Item -ItemType Junction -Path $link -Target (Join-Path $GameDirectory $name) | Out-Null }
}
# The first compatibility run uses base-game data and local disposable saves.
[IO.File]::WriteAllText((Join-Path $stage 'data\mods.cfg'),'')
[IO.File]::WriteAllText((Join-Path $stage 'data\__mods.list'),'')
$settings=[IO.File]::ReadAllText((Join-Path $stage 'settings.cfg'))
$settings=$settings -replace '(?m)^Auto save=\d+','Auto save=0' -replace '(?m)^User save location=\d+','User save location=0'
[IO.File]::WriteAllText((Join-Path $stage 'settings.cfg'),$settings)
$video=[IO.File]::ReadAllText((Join-Path $stage 'kenshi.cfg'))
$video=$video -replace '(?m)^Full Screen=.*','Full Screen=No' -replace '(?m)^Video Mode=.*','Video Mode=1280 x 720 @ 32-bit colour [0]' -replace '(?m)^VSync=.*','VSync=No'
[IO.File]::WriteAllText((Join-Path $stage 'kenshi.cfg'),$video)
[IO.File]::WriteAllText((Join-Path $stage 'Plugins_x64.cfg'),@"
PluginFolder=.\
Plugin=RE_Kenshi
Plugin=RenderSystem_Direct3D11_x64
Plugin=Plugin_ParticleUniverse_x64
Plugin=Plugin_Terrain_x64
Plugin=OpenKenshiVR
"@)
# Reuse the guarded pair/config/manifest transaction instead of overwriting a
# mapped module or leaving the previous adapter beside a newly copied host.
& (Join-Path $PSScriptRoot 'stage-build.ps1')
$manifest=@{game_source=$GameDirectory;test_directory=$stage;compatible_exe_md5=(Get-FileHash $compatible -Algorithm MD5).Hash;source_exe_sha256=(Get-FileHash $exe -Algorithm SHA256).Hash;game_assets='Junctions to owned data; do not write through them';save_location='Local test folder';autosave=$false}
$manifest | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $stage 'stage-manifest.json')
Write-Output "Staged isolated Kenshi test at $stage"
