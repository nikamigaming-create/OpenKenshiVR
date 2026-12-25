// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <kenshi/Character.h>
#include <kenshi/Appearance.h>
#include <kenshi/Globals.h>
#include <kenshi/KingOfRenderThread.h>
#include <kenshi/Renderer.h>
#include <ogre/OgreEntity.h>
#include <ogre/OgreSceneNode.h>
#include <ogre/OgreOldSkeletonInstance.h>
#include <ogre/OgreOldBone.h>
#include "rig_body.hpp"
#include "rig_ogre_exports.hpp"

namespace okvr_game {
namespace {
Ogre::OldBone* findBone(Ogre::OldSkeletonInstance& skeleton, const char* name) {
    return skeleton.hasBone(name) ? skeleton.getBone(name) : 0;
}
} // namespace

bool RigArmBones::connected() const {
    return upper && forearm && hand && forearm->getParent() == upper
        && hand->getParent() == forearm;
}

bool RigBody::select(Character* selected) {
    character = selected;
    appearance = character->getAppearance();
    if (!appearance || appearance->failedToLoad() || !appearance->getSceneNode())
        return false;
    entity = appearance->getBody();
    if (!entity || !engine.entitySkeleton(entity))
        return false;
    entity->_updateAnimation();
    skeleton = engine.entitySkeleton(entity);
    skeleton->_updateTransforms();
    head = findBone(*skeleton, "Bip01 Head");
    arms[0].upper = findBone(*skeleton, "Bip01 L UpperArm");
    arms[0].forearm = findBone(*skeleton, "Bip01 L Forearm");
    arms[0].hand = findBone(*skeleton, "Bip01 L Hand");
    arms[1].upper = findBone(*skeleton, "Bip01 R UpperArm");
    arms[1].forearm = findBone(*skeleton, "Bip01 R Forearm");
    arms[1].hand = findBone(*skeleton, "Bip01 R Hand");
    return true;
}

void RigBody::measurePlacement() {
    world = entity->_getParentNodeFullTransform();
    inverseWorld = world.inverseAffine();
    rotation = appearance->getSceneNode()->_getDerivedOrientationUpdated();
    facing = character->getOrientation();
    feet = character->getPosition() - au->render->getSceneRelativeOrigin();
}

CameraLandmark measureCameraLandmark(const RigBody& body) {
    CameraLandmark landmark;
    landmark.position = body.head->_getDerivedPosition();
    Ogre::Vector3 eyes;
    landmark.authoredEyes = rigBindEyes(body.entity, eyes);
    if (!landmark.authoredEyes)
        return landmark;
    // The same native skin transform used by rigid Head-weighted vertices
    // carries the post-morph eye region into the current animated model.
    Ogre::Matrix4 headSkin;
    body.head->_getOffsetTransform(headSkin);
    landmark.position = headSkin * eyes;
    return landmark;
}
} // namespace okvr_game
