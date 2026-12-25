// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include "okvr/game_bridge.h"
class Character;
class InventoryGUI;

namespace okvr_game {
// GUI-thread only. Snapshot data never holds a game pointer.
void snapshotPack(InventoryGUI* window, Character* owner, OkvrPackState& state);
// The container Kenshi has opened against the player's, if there is one.
InventoryGUI* tradePartner(InventoryGUI* mine);
void snapshotTrade(
    InventoryGUI* mine, InventoryGUI* theirs, const OkvrPackState& pack, OkvrTradeState& state);
size_t tradeBytes(const OkvrTradeState& state);
// Returns Kenshi's own trade result, or one of ours above 99.
unsigned tradeItem(InventoryGUI* mine, InventoryGUI* theirs, Character* owner,
    const OkvrPackState& pack, const OkvrTradeState& published, unsigned mode,
    const OkvrPackMove& move);
bool movePackItem(InventoryGUI* window, Character* owner, const OkvrPackState& published,
    const OkvrPackMove& move);
size_t packBytes(const OkvrPackState& state);
} // namespace okvr_game
