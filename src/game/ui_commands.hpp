// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
class Character;

// What one controller packet does to the game's interface. UI thread.
namespace okvr_game {
// Brings ui up to date. True when the packet was spent here, so that the
// simulation must not act on it too.
bool applyUiPacket(const OkvrFrameInput& input, OkvrGameState& ui, Character* character);
void resetUiShortcuts();
} // namespace okvr_game
