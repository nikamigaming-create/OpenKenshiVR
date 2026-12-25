// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"

namespace Ogre {
class Entity;
}

namespace okvr_game {
// Optional metadata only. Missing exports disable diagnostics, not the rig.
void initializeRigMetadata();
void inventoryRigMetadata(uint64_t frame, const OkvrObjectKey& character, Ogre::Entity* body);
void stopRigMetadata();
} // namespace okvr_game
