// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <vector>
#include <ogre/OgreQuaternion.h>
#include <ogre/OgreVector3.h>
#include "rig_body.hpp"

namespace okvr_game {
// Holds a native skeleton still while the rig poses it, for the body and all
// clothing that shares it. Every change is undone by restore().
class PosedSkeleton {
public:
    PosedSkeleton() : skeleton_(0) {}

    // Stops the game's animation from overwriting the pose.
    void hold(const RigBody& body);
    // Records a bone's native state, then takes it from the animation.
    void control(Ogre::OldBone* bone);
    void setDerivedOrientation(Ogre::OldBone* bone, const Ogre::Quaternion& orientation);
    // Hands the current pose to every entity that draws with this skeleton.
    void publish();
    void restore();

    size_t entityCount() const { return entities_.size(); }

    Ogre::Entity* entity(size_t index) const { return entities_[index].entity; }

private:
    struct SavedBone {
        Ogre::OldBone* bone;
        Ogre::Vector3 position, scale;
        Ogre::Quaternion orientation;
        bool manual;
    };

    struct SavedEntity {
        Ogre::Entity* entity;
        bool skipsAnimation;
    };

    void hold(Ogre::Entity* entity);

    Ogre::OldSkeletonInstance* skeleton_;
    std::vector<SavedBone> bones_;
    std::vector<SavedEntity> entities_;
};
} // namespace okvr_game
