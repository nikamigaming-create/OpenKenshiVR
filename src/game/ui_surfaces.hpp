// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
namespace okvr_game {
bool initializeUiSurfaces(void (*scope)(uint64_t),void (*log)(const char*));
void updateUiSurfaces(bool inGame,bool loading,uint64_t pointerTarget);
void readUiSurfaces(OkvrGameState& output);
bool selectUiSurface(uint64_t id);
void clearUiSurfaceSelection();
void restoreUiSurfaces();
}
