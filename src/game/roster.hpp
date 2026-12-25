// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
class Character;

namespace okvr_game {
// What the journal knows about its owner and everybody travelling along.
// UI thread only.
void snapshotRoster(Character* owner, OkvrRosterState& out);

// Whether both snapshots show the same people in the same places, so a mark
// against one of them means the same person in the other.
bool sameCompany(const OkvrRosterState& a, const OkvrRosterState& b);
} // namespace okvr_game
