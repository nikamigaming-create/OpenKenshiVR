// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <ogre/OgreMatrix4.h>
#include <ogre/OgreQuaternion.h>
#include <ogre/OgreVector3.h>
#include "okvr/game_bridge.h"
#include "rig_eye_geometry.hpp"

class Character;
class AppearanceBase;

namespace Ogre {
class OldBone;
class OldSkeletonInstance;
} // namespace Ogre

namespace okvr_game {
struct RigArmBones {
    Ogre::OldBone *upper, *forearm, *hand;

    // Some races and creatures lack a joint, or chain them in another way.
    bool connected() const;
};

// The selected character's native body, as this frame's own animation left it.
struct RigBody {
    Character* character;
    AppearanceBase* appearance;
    Ogre::Entity* entity;
    Ogre::OldSkeletonInstance* skeleton;
    Ogre::OldBone* head;
    RigArmBones arms[2];

    Ogre::Matrix4 world, inverseWorld; // Model space to the world and back
    Ogre::Quaternion rotation;         // Of model space
    Ogre::Quaternion facing;           // Of the character
    Ogre::Vector3 feet;

    // Updates the native animation. False while the character has no body.
    bool select(Character* selected);
    void measurePlacement();

    // A model-space point relative to the feet, in the character's own axes.
    Ogre::Vector3 fromFeet(const Ogre::Vector3& model) const {
        return facing.Inverse() * (world * model - feet);
    }
};

// Where the wearer's eyes sit on this body, in model space.
struct CameraLandmark {
    Ogre::Vector3 position;
    bool authoredEyes; // Otherwise the head bone stands in
};

CameraLandmark measureCameraLandmark(const RigBody& body);
} // namespace okvr_game
