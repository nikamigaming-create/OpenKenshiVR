// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <ogre/OgreVector3.h>

namespace Ogre {
class Entity;
class SubEntity;
class RenderOperation;
} // namespace Ogre

namespace okvr_game {
struct RigGripHand {
    unsigned short bone;
    Ogre::Vector3 wrist, distal, palm;
    float amount;
    bool valid;

    RigGripHand() : bone(65535), amount(0), valid(false) {}
};

void initializeRigGrip();
bool rigGripEnabled();
void registerRigGrip(uint64_t frame, Ogre::Entity* body, const RigGripHand (&hands)[2]);
void applyRigGripOperation(
    uint64_t frame, Ogre::SubEntity* entity, Ogre::RenderOperation& operation);
void resetRigGripFrame();
void stopRigGrip();
} // namespace okvr_game
