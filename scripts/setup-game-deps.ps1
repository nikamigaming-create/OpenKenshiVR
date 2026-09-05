# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param([string]$SevenZip='C:\Program Files\7-Zip\7z.exe',[switch]$WithStagingTools)
$ErrorActionPreference='Stop'
$project=Split-Path $PSScriptRoot -Parent
$deps=Join-Path $project '.deps'
$downloads=Join-Path $deps 'downloads'
New-Item -ItemType Directory -Force $downloads | Out-Null
if(!(Test-Path -LiteralPath $SevenZip)) { throw '7-Zip is required to unpack local build dependencies.' }
$source=Join-Path $deps 'KenshiLib'
$revision='11cd65d557dea76c6540239acf467e0e06e09cf7'
if(!(Test-Path -LiteralPath $source)) {
    & git clone --no-checkout 'https://github.com/BFrizzleFoShizzle/KenshiLib.git' $source
    if($LASTEXITCODE -ne 0) { throw 'KenshiLib clone failed' }
    & git -C $source checkout --detach $revision
    if($LASTEXITCODE -ne 0) { throw 'KenshiLib checkout failed' }
}
$actual=& git -C $source rev-parse HEAD
if($LASTEXITCODE -ne 0 -or $actual -ne $revision) { throw "Expected KenshiLib source revision $revision in $source" }
$packages=@(
    @{name='KenshiLib_v0.5.0';url='https://github.com/BFrizzleFoShizzle/KenshiLib/releases/download/v0.5.0/KenshiLib_v0.5.0.zip';hash='AD4534E92A3A244CF25D724D6A695D42EF8770E4B7A1F91ED53AFFCAC171D0C4';marker='KenshiLib.lib'},
    @{name='KenshiLib_Examples_deps';url='https://github.com/BFrizzleFoShizzle/KenshiLib_Examples_deps/releases/download/v0.1/KenshiLib_Examples_deps.zip';hash='50E239981830BA7059CD54A5404E9BE30C5E61C17FD569F5386184AA1215443D';marker='boost_1_60_0\boost.zip'}
)
if($WithStagingTools) {
    $packages+=@{name='RE_Kenshi_v0.3.5_loose';url='https://github.com/BFrizzleFoShizzle/RE_Kenshi/releases/download/v0.3.5/RE_Kenshi_v0.3.5_loose.zip';hash='02245EC39C3A33872579E5D48067619223DFAA63D12B5329AA92D97532A46D6B';marker='tools\courgette64.exe'}
}
foreach($package in $packages) {
    $archive=Join-Path $downloads ($package.name+'.zip')
    if(!(Test-Path -LiteralPath $archive)) { Invoke-WebRequest $package.url -OutFile $archive }
    if((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $package.hash) { throw "Unexpected dependency hash: $archive" }
    $destination=Join-Path $deps $package.name
    if(!(Test-Path -LiteralPath (Join-Path $destination $package.marker))) {
        & $SevenZip x $archive "-o$destination" -y -bso0
        if($LASTEXITCODE -ne 0) { throw "Dependency extraction failed: $archive" }
    }
}
$boost=Join-Path $deps 'KenshiLib_Examples_deps\boost_1_60_0'
if(!(Test-Path -LiteralPath (Join-Path $boost 'boost\version.hpp'))) {
    & $SevenZip x (Join-Path $boost 'boost.zip') "-o$boost" -y -bso0
    if($LASTEXITCODE -ne 0) { throw 'Boost header extraction failed' }
}
Write-Output 'Pinned game SDK and compiler-library dependencies are ready. No installer or game was launched.'
