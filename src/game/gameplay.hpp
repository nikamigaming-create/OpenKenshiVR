// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"

namespace okvr_game {
bool initializeGameplay();
void submitGameplay(const OkvrFrameInput&, const OkvrGameState&);
void requestGameplayCancel(bool preserveDrawIntent = false); // Safe from the UI/render thread.
} // namespace okvr_game
