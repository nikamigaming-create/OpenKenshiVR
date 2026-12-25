// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include "okvr/game_bridge.h"

namespace Ogre {
class Camera;
}

namespace okvr_game {
bool initializeRenderAudit(void (*scopeCallback)(const OkvrRenderScope*));
void beginRenderAudit(uint64_t frame, bool loaded, Ogre::Camera* camera);
void endRenderAudit();
} // namespace okvr_game
