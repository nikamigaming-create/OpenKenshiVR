// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
class Character;

// The controller ray as the game's own GUI pointer. In-process events only,
// never OS input. UI thread.
namespace okvr_game {
bool pointerHeld();
void releasePointer();
void hoverPointer(int x, int y);
void playPointerEvents(const OkvrFrameInput& input, Character* character, bool dialogue);
} // namespace okvr_game
