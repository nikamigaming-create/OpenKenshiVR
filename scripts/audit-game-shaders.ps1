# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param([string]$GameDirectory='D:\SteamLibrary\steamapps\common\Kenshi',[string]$OutputDirectory='local\shader-audit')
$ErrorActionPreference='Stop'
$project=Split-Path $PSScriptRoot -Parent
if(![IO.Path]::IsPathRooted($OutputDirectory)) { $OutputDirectory=Join-Path $project $OutputDirectory }
$materials=Join-Path $GameDirectory 'data\materials'
$manifest=Join-Path $OutputDirectory 'programs.tsv'
$report=Join-Path $OutputDirectory 'report.json'
& python (Join-Path $project 'tools\shader_manifest.py') $materials $manifest
if($LASTEXITCODE -ne 0) { throw 'Shader inventory failed' }
& (Join-Path $project 'build\Release\okvr_shader_audit.exe') $materials $manifest $report
if($LASTEXITCODE -ne 0) { throw 'Shader audit could not run' }
$result=Get-Content -LiteralPath $report -Raw | ConvertFrom-Json
$failed=@($result.programs | Where-Object { $_.original -and !$_.stereo })
if($failed.Count) { throw "$($failed.Count) compilable shaders failed stereo conversion; see $report" }
Write-Output "Shader creation check passed for $($result.stereoCreated)/$($result.originalCompiled) compilable shaders. Gameplay and complete scene rendering remain unverified."
