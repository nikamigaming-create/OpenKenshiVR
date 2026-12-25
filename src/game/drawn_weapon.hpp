// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
class Character;

// A weapon the player drew stays in the hand until the player puts it away,
// takes it off, or lets go of the controller. The game's idle AI may not.
namespace okvr_game {
bool initializeDrawnWeapon();
void toggleWeapon(Character* self);
void releaseWeaponHold(); // Any thread.
void releaseWeaponHoldUnless(const OkvrObjectKey& character);
} // namespace okvr_game
