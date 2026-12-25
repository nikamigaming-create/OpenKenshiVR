// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
class Character;

// What the game shows and holds, looked at on the UI thread and published
// for the render thread, which reads it through readUiStatus in ui.hpp.
namespace okvr_game {
// pointerLive: fresh controller input may be capturing the mouse.
void readNativeUi(OkvrGameState& output, bool pointerLive);
void publishUiStatus(const OkvrGameState& ui, Character* character, uint64_t pointerTarget);
void recordTradeResult(unsigned mode, unsigned result);
void refreshRoster(); // Look again at once, after giving an order.

// The last published state, exactly as the player saw it. UI thread only.
const OkvrPackState& publishedPack();
const OkvrTradeState& publishedTrade();
const OkvrSlateState& publishedSlate();
const OkvrRosterState& publishedRoster();
} // namespace okvr_game
