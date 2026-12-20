// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
namespace okvr_game {
bool initializeUiSurfaces(void (*scope)(uint64_t),void (*log)(const char*));
void updateUiSurfaces(bool inGame,bool loading,uint64_t pointerTarget,void* inventoryRoot,void* bagRoot);
void readUiSurfaces(OkvrGameState& output);
bool selectUiSurface(uint64_t id);
bool matchesUiSurface(uint64_t id,const void* root);
void clearUiSurfaceSelection();
void restoreUiSurfaces();
}
