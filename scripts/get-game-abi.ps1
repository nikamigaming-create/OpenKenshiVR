# SPDX-License-Identifier: GPL-3.0-or-later
# Staging a prebuilt pair only needs the source archive and PowerShell.
$header=Join-Path (Split-Path $PSScriptRoot -Parent) 'include\okvr\game_bridge.h'
$definitions=@(Select-String -LiteralPath $header -CaseSensitive -Pattern '^\s*#define\s+OKVR_GAME_ABI\s+([1-9][0-9]*)u\s*$' -ErrorAction Stop)
if($definitions.Count -ne 1){throw 'Expected one OKVR_GAME_ABI definition in game_bridge.h.'}
[uint32]$definitions[0].Matches[0].Groups[1].Value
