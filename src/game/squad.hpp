// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <vector>
#include <kenshi/Enums.h>
#include "okvr/game_bridge.h"
class ActivePlatoon;
class Character;

// Leading a company from inside one of its bodies. Everything here is a
// native job, order or squad, so Kenshi's own screens and saves agree.
// UI thread only.
namespace okvr_game {
bool initializeSquad();

// The player's squads in Kenshi's order, without the one that holds the dead.
std::vector<ActivePlatoon*> playerSquads();

bool follows(Character* character, Character* leader);
MessageForB::StandingOrder standingOrder(unsigned order);

// The player always leads somebody. When their body dies, the nearest of
// their people steps forward after a last look round.
void succeedTheDead(bool loading);

// Carries out a request made against exactly this roster.
bool commandSquad(const OkvrSquadRequest& request, const OkvrRosterState& seen);
} // namespace okvr_game
