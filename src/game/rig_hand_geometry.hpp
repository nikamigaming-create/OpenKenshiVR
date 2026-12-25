// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"

namespace Ogre {
class Entity;
class SubEntity;
class RenderOperation;
} // namespace Ogre

namespace okvr_game {
// Opt-in measurements of the selected body's hands, for the log only.
void initializeRigHandGeometry();
void registerRigHandGeometry(uint64_t frame, const OkvrObjectKey& character, Ogre::Entity* body);
// Called after native getRenderOperation and before any eye-only index filter.
void observeRigHandGeometry(
    uint64_t frame, Ogre::SubEntity* entity, const Ogre::RenderOperation& operation);
void stopRigHandGeometry();
} // namespace okvr_game
