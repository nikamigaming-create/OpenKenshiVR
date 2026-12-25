// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gameplay_input.hpp"
class Character;
class hand;

// Which character the player's controllers command, and for how long. The
// native combat hooks ask from any thread; expired input leaves the game's own
// AI in charge.
namespace okvr_game {
void renewControl(const OkvrObjectKey& character);
GameplayCombatMode updateCombatControl(
    const GameplayCombatInput& input, bool weaponChanged, bool& armEdge);
void clearCombatControl();
void cancelControl();
bool lastControlled(const hand& character); // Also true after the lease ran out.
bool freshControl(Character* character);
bool manualControl(Character* character);
} // namespace okvr_game
