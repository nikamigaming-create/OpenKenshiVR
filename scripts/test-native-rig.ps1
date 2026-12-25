# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param([Parameter(Mandatory=$true)][string]$GamePath,
      [string]$WindowsSdk='C:\Program Files (x86)\Microsoft SDKs\Windows\v7.1A')
$ErrorActionPreference='Stop'
$project=Split-Path $PSScriptRoot -Parent
$vc=Join-Path $project '.deps\v100\Program Files\Microsoft Visual Studio 10.0'
$sdk=Join-Path $project '.deps\KenshiLib'
$output=Join-Path $project 'build\Release\okvr_native_rig_tests.exe'
$oldPath=$env:PATH;$oldInclude=$env:INCLUDE;$oldLib=$env:LIB
try {
    $env:PATH="$vc\VC\bin\x86_amd64;$vc\VC\bin;$vc\Common7\IDE;$GamePath;$env:PATH"
    $env:INCLUDE="$project\include;$vc\VC\include;$project\.deps\v100-header-supplement;$WindowsSdk\Include;$sdk\Include;$sdk\Include\ogre"
    $env:LIB="$vc\VC\lib\amd64;$WindowsSdk\Lib\x64;$sdk\Libraries\ogre"
    & "$vc\VC\bin\x86_amd64\cl.exe" /nologo /MD /O2 /EHsc /DNDEBUG /D_ITERATOR_DEBUG_LEVEL=0 "/Fo$project\build\game-adapter\native_rig_tests.obj" "/Fe$output" "$project\tests\native_rig_tests.cpp" /link /MACHINE:X64 OgreMain_x64.lib
    if($LASTEXITCODE -ne 0){throw 'Native rig test build failed'}
    # Console geometry fixture. Loads the owned OGRE math library; creates no
    # game client, render window, device, input receiver or save file.
    & $output
    if($LASTEXITCODE -ne 0){throw "Native rig tests failed: $LASTEXITCODE"}
    $gripOutput=Join-Path $project 'build\Release\okvr_native_grip_tests.exe'
    & "$vc\VC\bin\x86_amd64\cl.exe" /nologo /MD /O2 /EHsc /DNDEBUG /D_ITERATOR_DEBUG_LEVEL=0 "/Fo$project\build\game-adapter\native_grip_tests.obj" "/Fe$gripOutput" "$project\tests\native_grip_tests.cpp" /link /MACHINE:X64 OgreMain_x64.lib
    if($LASTEXITCODE -ne 0){throw 'Native grip test build failed'}
    & $gripOutput
    if($LASTEXITCODE -ne 0){throw "Native grip tests failed: $LASTEXITCODE"}
} finally {$env:PATH=$oldPath;$env:INCLUDE=$oldInclude;$env:LIB=$oldLib}
