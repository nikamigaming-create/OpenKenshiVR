# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param([string]$Output='dist\OpenKenshiVR-source.zip')
$ErrorActionPreference='Stop'
$projectRoot=Split-Path -Parent $PSScriptRoot
& python (Join-Path $projectRoot 'tools\source_policy.py') --history
if($LASTEXITCODE -ne 0){throw 'Source audit failed; no archive created'}
& python (Join-Path $projectRoot 'tools\package_source.py') $Output
if($LASTEXITCODE -ne 0){throw 'Source packaging failed'}
