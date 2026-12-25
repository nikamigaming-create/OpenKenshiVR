// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
class Character;

namespace okvr_game {
// Where the player's squads are, where they are bound, and the towns the
// player has found. UI thread only.
void snapshotAtlas(Character* owner, OkvrAtlasState& out);
} // namespace okvr_game
