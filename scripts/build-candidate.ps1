# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param([string]$WindowsSdk='C:\Program Files (x86)\Microsoft SDKs\Windows\v7.1A', [string]$Python='python', [string]$Blender)
$ErrorActionPreference='Stop'
$project=Split-Path $PSScriptRoot -Parent
$abi=& (Join-Path $PSScriptRoot 'get-game-abi.ps1')
$status=& git -C $project status --porcelain --untracked-files=all
if($LASTEXITCODE -ne 0 -or $status){throw 'Commit intended source and remove nonignored worktree changes before a candidate build.'}
$revision=& git -C $project rev-parse HEAD
if($LASTEXITCODE -ne 0){throw 'Cannot identify candidate source revision.'}
$receipt=Join-Path $project 'build\Release\candidate-build.json'
if(Test-Path -LiteralPath $receipt){Remove-Item -LiteralPath $receipt}
& $Python (Join-Path $project 'tools\package_candidate.py') --check-build-inputs
if($LASTEXITCODE -ne 0){throw 'Candidate dependency source validation failed.'}
# Bind the actual compiler inputs to the checked source copies, independent of
# any earlier development cache override.
& cmake -S $project -B (Join-Path $project 'build') -G 'Visual Studio 17 2022' -A x64 "-DFETCHCONTENT_SOURCE_DIR_OPENXR=$project\.deps\OpenXR-SDK" "-DFETCHCONTENT_SOURCE_DIR_MINHOOK=$project\.deps\minhook" "-DFETCHCONTENT_SOURCE_DIR_MIGOTO=$project\.deps\3Dmigoto"
if($LASTEXITCODE -ne 0){throw 'Candidate configuration failed.'}
& cmake --build (Join-Path $project 'build') --config Release --parallel
if($LASTEXITCODE -ne 0){throw 'Candidate host build failed.'}
& ctest --test-dir (Join-Path $project 'build') -C Release --output-on-failure
if($LASTEXITCODE -ne 0){throw 'Candidate host tests failed.'}
& (Join-Path $PSScriptRoot 'build-game-adapter.ps1') -WindowsSdk $WindowsSdk
$gearArguments=@((Join-Path $project 'tools\build_gear.py'),'--size','2048')
if($Blender){$gearArguments+=@('--blender',$Blender)}
& $Python @gearArguments
if($LASTEXITCODE -ne 0){throw 'Candidate gear models failed to build.'}
& $Python (Join-Path $project 'tools\package_candidate.py') --check-build-inputs
if($LASTEXITCODE -ne 0){throw 'Candidate dependency sources changed during the build.'}
$status=& git -C $project status --porcelain --untracked-files=all
$after=& git -C $project rev-parse HEAD
if($LASTEXITCODE -ne 0 -or $status -or $after -ne $revision){throw 'Source changed during candidate build; no receipt written.'}
$modules=@()
foreach($name in @('OpenKenshiVR.dll','OpenKenshiVR_Game.dll')) {
    $path=Join-Path $project "build\Release\$name"
    $modules+=@{file=$name;sha256=(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()}
}
$gear=@()
foreach($name in @('book.okg','bracer.okg','case.okg','map.okg','pack.okg','slate.okg')) {
    $path=Join-Path $project "build\Release\gear\$name"
    $gear+=@{file=$name;sha256=(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()}
}
@{schema=1;gitCommit=$revision;abi=$abi;utc=[DateTime]::UtcNow.ToString('o');modules=$modules;gear=$gear;commands=@('scripts/build-candidate.ps1: checked dependency source overrides, modern build and CTest','scripts/build-game-adapter.ps1','tools/build_gear.py --size 2048');acceptance='experimental; native and physical headset acceptance are separate'} |
    ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $receipt -Encoding UTF8
Write-Output "Built candidate pair for $revision. Receipt: $receipt. No game staged or launched."
