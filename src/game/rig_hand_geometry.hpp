// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
namespace Ogre {class Entity;class SubEntity;class RenderOperation;}
namespace okvr_game {
void initializeRigHandGeometry(void (*log)(const char*));
void registerRigHandGeometry(uint64_t frame,const OkvrObjectKey& character,Ogre::Entity* body);
// Called after native getRenderOperation and before any eye-only index filter.
void observeRigHandGeometry(uint64_t frame,Ogre::SubEntity* entity,const Ogre::RenderOperation& operation);
void stopRigHandGeometry();
}
