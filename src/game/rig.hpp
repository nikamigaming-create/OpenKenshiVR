// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
class Character;
namespace Ogre {class Camera;class Renderable;class Pass;}
namespace okvr_game {
bool initializeRig(void (*log)(const char*));
void beginRig(const OkvrFrameInput& input,OkvrGameState& output,Character* character,Ogre::Camera* camera);
void endRig();
void stopRig();
}
