// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
class Character;
namespace okvr_game {
// UI thread only. Read the words of a live conversation or order list, and
// the native top-level windows that show them. False leaves those windows
// alone, so anything that cannot be read in full still appears unchanged.
bool snapshotSlate(OkvrSlateState& out,void* (&roots)[2],unsigned& rootCount);
void snapshotRoster(Character* character,OkvrRosterState& out);
// Run the handler the game itself bound to this line.
bool chooseSlateLine(const OkvrSlateState& seen,unsigned line);
bool selectSquadMember(const OkvrObjectKey& key);
size_t slateBytes(const OkvrSlateState& state);
void initializeSlate(void (*log)(const char*));
}
