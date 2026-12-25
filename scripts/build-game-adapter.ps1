# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param([string]$WindowsSdk='C:\Program Files (x86)\Microsoft SDKs\Windows\v7.1A')
$ErrorActionPreference='Stop'
$project=Split-Path $PSScriptRoot -Parent
$vcBase=Join-Path $project '.deps\v100\Program Files\Microsoft Visual Studio 10.0'
$sdk=Join-Path $project '.deps\KenshiLib'
$boost=Join-Path $project '.deps\KenshiLib_Examples_deps\boost_1_60_0'
$output=Join-Path $project 'build\Release'
$objectDir=Join-Path $project 'build\game-adapter'
New-Item -ItemType Directory -Force $output,$objectDir | Out-Null
$oldPath=$env:PATH; $oldInclude=$env:INCLUDE; $oldLib=$env:LIB
try {
    $env:PATH="$vcBase\VC\bin\x86_amd64;$vcBase\VC\bin;$vcBase\Common7\IDE;$env:PATH"
    $env:INCLUDE="$vcBase\VC\include;$project\.deps\v100-header-supplement;$WindowsSdk\Include;$sdk\Include;$sdk\Include\ogre;$boost;$project\include"
    $env:LIB="$vcBase\VC\lib\amd64;$WindowsSdk\Lib\x64;$project\.deps\KenshiLib_v0.5.0;$sdk\Libraries\ogre;$sdk\Libraries\mygui;$boost\stage\lib"
    $sources=Get-ChildItem -LiteralPath (Join-Path $project 'src\game') -Filter '*.cpp' | ForEach-Object FullName
    & "$vcBase\VC\bin\x86_amd64\cl.exe" /nologo /MP8 /LD /MD /O2 /GL /EHsc /W3 /wd4482 /DNDEBUG /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0601 /D_ITERATOR_DEBUG_LEVEL=0 "/Fo$objectDir\" $sources /link /LTCG /MACHINE:X64 "/OUT:$output\OpenKenshiVR_Game.dll" "/IMPLIB:$output\OpenKenshiVR_Game.lib" KenshiLib.lib OgreMain_x64.lib MyGUIEngine_x64.lib user32.lib
    if($LASTEXITCODE -ne 0) { throw 'VC100 game adapter build failed' }
} finally { $env:PATH=$oldPath; $env:INCLUDE=$oldInclude; $env:LIB=$oldLib }
