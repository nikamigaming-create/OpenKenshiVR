// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
class Character;
namespace okvr_game {
bool initializeGameplay(void (*haptic)(uint32_t,float,float),void (*log)(const char*));
void disableGameplay(); // Immediately ends the cross-thread control lease.
void submitGameplay(const OkvrFrameInput&,const OkvrGameState&);
void requestGameplayCancel(bool preserveDrawIntent=false); // Safe from the UI/render thread.
}
