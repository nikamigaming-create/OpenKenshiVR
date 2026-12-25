// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"

namespace okvr_game {
bool initializeUi();
void readUiStatus(OkvrGameState& output);
void submitUi(const OkvrFrameInput& input);
void requestWorldContext(const OkvrObjectKey& target, uint32_t width, uint32_t height);
void stopUi();
} // namespace okvr_game
