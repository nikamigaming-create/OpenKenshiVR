// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "rig_body.hpp"
#include "rig_math.hpp"
#include "rig_pose.hpp"
#include "rig_skeleton.hpp"

namespace okvr_game {
// Where a tracked controller, or the weapon it supports, wants a wrist.
struct HandTarget {
    bool tracked;
    RigControllerWrist controller; // In tracking space, before any support grip
    Ogre::Vector3 position;        // In the world
    Ogre::Quaternion orientation;

    HandTarget() : tracked(false) {}
};

HandTarget controllerTarget(
    const OkvrHandInput& input, const RigArmBones& bones, const RigSpace& space);

// Rests the left hand on the native support grip of a weapon held in the right
// hand. False, with both targets unchanged, when it is not close enough.
bool takeSupportGrip(const RigBody& body, float units, HandTarget (&targets)[2]);

class RigArms {
public:
    void forgetRoll();
    // Poses one native arm and reports where its hand ended up. False when the
    // arm cannot follow its controller.
    bool follow(PosedSkeleton& skeleton, const RigBody& body, unsigned side,
        const HandTarget& target, const ForearmShape& worn, const RigSpace& space,
        OkvrGameState& output);

private:
    bool solve(PosedSkeleton& skeleton, const RigArmBones& bones, unsigned side,
        const Ogre::Vector3& target, const Ogre::Quaternion& wristOrientation,
        Ogre::Vector3& reachableWrist);
    void spreadRoll(PosedSkeleton& skeleton, const RigArmBones& bones, unsigned side,
        const Ogre::Quaternion& wristOrientation);

    ArmRoll roll_[2];
};
} // namespace okvr_game
