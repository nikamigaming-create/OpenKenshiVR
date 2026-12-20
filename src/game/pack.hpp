// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include "okvr/game_bridge.h"
class Character;
class InventoryGUI;
namespace okvr_game {
// GUI-thread only. Snapshot data never holds a game pointer.
void snapshotPack(InventoryGUI* window,Character* owner,OkvrPackState& state);
bool movePackItem(InventoryGUI* window,Character* owner,const OkvrPackState& published,const OkvrPackMove& move);
size_t packBytes(const OkvrPackState& state);
}
