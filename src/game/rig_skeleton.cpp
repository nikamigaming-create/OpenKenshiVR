// SPDX-License-Identifier: GPL-3.0-or-later
#include <ogre/OgreEntity.h>
#include <ogre/OgreOldBone.h>
#include <ogre/OgreOldSkeletonInstance.h>
#include "rig_ogre_exports.hpp"
#include "rig_skeleton.hpp"

namespace okvr_game {
void PosedSkeleton::hold(Ogre::Entity* entity) {
    const SavedEntity saved = {entity, engine.entitySkipsAnimation(entity)};
    entities_.push_back(saved);
    setEntitySkipsAnimation(entity, true);
}

void PosedSkeleton::hold(const RigBody& body) {
    skeleton_ = body.skeleton;
    const Ogre::Entity::EntitySet* sharing = engine.entitiesSharingSkeleton(body.entity);
    if (!sharing) {
        hold(body.entity);
        return;
    }
    for (Ogre::Entity::EntitySet::const_iterator i = sharing->begin(); i != sharing->end(); ++i)
        hold(*i);
}

void PosedSkeleton::control(Ogre::OldBone* bone) {
    const SavedBone saved = {bone, bone->getPosition(), bone->getScale(), bone->getOrientation(),
        bone->isManuallyControlled()};
    bones_.push_back(saved);
    bone->setManuallyControlled(true);
}

void PosedSkeleton::setDerivedOrientation(
    Ogre::OldBone* bone, const Ogre::Quaternion& orientation) {
    const Ogre::OldNode* parent = bone->getParent();
    bone->setOrientation(
        parent ? parent->_getDerivedOrientation().Inverse() * orientation : orientation);
    skeleton_->_updateTransforms();
}

void PosedSkeleton::publish() {
    if (entities_.empty())
        return;
    // In this build, _updateAnimation skips cacheBoneMatrices while animation
    // state updates are locked. Refresh the shared model-space palette explicitly,
    // without applying the game's AnimationState over our manual bones.
    skeleton_->_updateTransforms();
    skeleton_->_notifyManualBonesDirty();
    engine.cacheBoneMatrices(entities_[0].entity);
    // Every sharing entity owns a world-space palette. Mark dirty for each so
    // the same-frame cache check cannot leave clothing or the body on old bones.
    for (size_t i = 0; i < entities_.size(); ++i) {
        skeleton_->_notifyManualBonesDirty();
        entities_[i].entity->_updateAnimation();
    }
    // Clear the manual-dirty marker through the engine after all consumers
    // have published, avoiding repeat work in each later draw.
    engine.cacheBoneMatrices(entities_[0].entity);
}

void PosedSkeleton::restore() {
    for (size_t i = bones_.size(); i > 0; --i) {
        const SavedBone& saved = bones_[i - 1];
        saved.bone->setPosition(saved.position);
        saved.bone->setOrientation(saved.orientation);
        saved.bone->setScale(saved.scale);
        saved.bone->setManuallyControlled(saved.manual);
    }
    if (!bones_.empty())
        publish();
    bones_.clear();
    for (size_t i = 0; i < entities_.size(); ++i)
        setEntitySkipsAnimation(entities_[i].entity, entities_[i].skipsAnimation);
    entities_.clear();
    skeleton_ = 0;
}
} // namespace okvr_game
