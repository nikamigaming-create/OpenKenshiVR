// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <ogre/OgreOldBone.h>
#include "finite.hpp"
#include "rig_arms.hpp"
#include "rig_ogre_exports.hpp"

namespace okvr_game {
namespace {
struct ArmReach {
    Ogre::Vector3 lean; // How far the shoulder follows the hand
    Ogre::Vector3 elbow, wrist;
};

bool planReach(
    const RigArmBones& bones, const Ogre::Vector3& target, unsigned side, ArmReach& reach) {
    const Ogre::Vector3 shoulder = bones.upper->_getDerivedPosition(),
                        elbow = bones.forearm->_getDerivedPosition(),
                        wrist = bones.hand->_getDerivedPosition();
    reach.lean = reachingShoulder(shoulder, elbow, wrist, target) - shoulder;
    return solveArm(shoulder + reach.lean, elbow + reach.lean, wrist + reach.lean, target, side,
        reach.elbow, reach.wrist);
}

void moveShoulder(Ogre::OldBone* upper, const Ogre::Vector3& shoulder) {
    const Ogre::OldNode* parent = upper->getParent();
    upper->setPosition(parent ? parent->_getDerivedOrientation().Inverse()
                * (shoulder - parent->_getDerivedPosition()) / parent->_getDerivedScale()
                              : shoulder);
    upper->_update(true, false);
}

Ogre::Quaternion skinRotation(const Ogre::OldBone* bone, const Ogre::Quaternion& orientation) {
    return orientation * engine.boneInverseBind(bone);
}

OkvrForearm describeForearm(const ForearmShape& worn, const RigBody& body,
    const Ogre::OldBone* forearm, const RigSpace& space) {
    Ogre::Matrix4 skin;
    forearm->_getOffsetTransform(skin);
    const Ogre::Matrix4 model = body.world * skin;
    Ogre::Vector3 translation, scale;
    Ogre::Quaternion rotation;
    model.decomposition(translation, scale, rotation);
    const float thickness = std::max(scale.x, std::max(scale.y, scale.z)) / space.units;
    OkvrForearm result;
    store(result.zero, space.directionToLocal(model * worn.zero - translation).normalisedCopy());
    for (unsigned half = 0; half < 2; ++half)
        for (unsigned i = 0; i < OKVR_FOREARM_SECTORS; ++i)
            result.clearance[half][i] = worn.clearance[half][i] * thickness;
    return result;
}
} // namespace

HandTarget controllerTarget(
    const OkvrHandInput& input, const RigArmBones& bones, const RigSpace& space) {
    HandTarget target;
    if (!input.tracked || !poseValid(input.grip) || !bones.hand || !bones.forearm)
        return target;
    // Orient the actual bind hand's long axis into the controller's grip
    // frame, instead of holding each wrist in its sideways T-pose basis.
    const Ogre::Quaternion inverseBind = engine.boneInverseBind(bones.hand);
    const Ogre::Vector3 forward = inverseBind
        * (engine.boneInverseBindPosition(bones.forearm)
            - engine.boneInverseBindPosition(bones.hand));
    Ogre::Quaternion calibration;
    if (!wristCalibration(forward, inverseBind * Ogre::Vector3::UNIT_Y, calibration))
        return target;
    target.controller.capture(
        toVector(input.grip.position), toRotation(input.grip.orientation), calibration);
    target.position = target.controller.worldPosition(space.origin, space.heading, space.units);
    target.orientation = target.controller.worldOrientation(space.heading);
    target.tracked = true;
    return target;
}

bool takeSupportGrip(const RigBody& body, float units, HandTarget (&targets)[2]) {
    HandTarget &left = targets[0], &right = targets[1];
    if (!left.tracked || !right.tracked)
        return false;
    const RigArmBones& rightArm = body.arms[1];
    const Ogre::OldBone *rightHand = rightArm.hand, *leftHand = body.arms[0].hand;
    // The support hand belongs on the weapon where the right arm can really
    // bring it, so plan that reach on the untouched stock bones first.
    Ogre::Vector3 anchor = right.position;
    ArmReach reach;
    if (rightArm.connected() && planReach(rightArm, body.inverseWorld * right.position, 1, reach))
        anchor = body.world * reach.wrist;
    const Ogre::Matrix4 stockWrist = body.world * rightHand->_getFullTransform();
    const Ogre::Matrix4 stockSpan =
        stockWrist.inverseAffine() * body.world * leftHand->_getFullTransform();
    Ogre::Vector3 support;
    if (!supportGrip(
            anchor, left.position, stockSpan.getTrans(), .18f * units, right.orientation, support))
        return false;
    left.position = support;
    left.orientation = right.orientation * rightHand->_getDerivedOrientation().Inverse()
        * leftHand->_getDerivedOrientation();
    return true;
}

void RigArms::forgetRoll() {
    roll_[0].reset();
    roll_[1].reset();
}

bool RigArms::follow(PosedSkeleton& skeleton, const RigBody& body, unsigned side,
    const HandTarget& target, const ForearmShape& worn, const RigSpace& space,
    OkvrGameState& output) {
    const RigArmBones& bones = body.arms[side];
    Ogre::Vector3 reachable;
    if (!target.tracked
        || !solve(skeleton, bones, side, body.inverseWorld * target.position,
            body.rotation.Inverse() * target.orientation, reachable)) {
        roll_[side].reset();
        return false;
    }
    const Ogre::Vector3 actual = body.world * bones.hand->_getDerivedPosition(),
                        goal = body.world * reachable;
    const Ogre::Quaternion bodyInTracking = space.toLocal(body.rotation);
    store(
        output.handTarget[side], space.toLocal(target.position), space.toLocal(target.orientation));
    store(output.handActual[side], space.toLocal(actual),
        bodyInTracking * bones.hand->_getDerivedOrientation());
    store(output.elbowActual[side],
        space.toLocal(body.world * bones.forearm->_getDerivedPosition()),
        bodyInTracking * bones.forearm->_getDerivedOrientation());
    store(output.handControllerWrist[side], target.controller.position,
        target.controller.orientation);
    if (worn.measured)
        output.forearm[side] = describeForearm(worn, body, bones.forearm, space);
    output.handReachClamp[side] = (goal - target.position).length() / space.units;
    output.handSolveError[side] = (actual - goal).length() / space.units;
    const Ogre::Vector3 controller = space.toWorld(target.controller.position);
    if (output.handSolveError[side] <= .01f && (actual - controller).length() <= space.units * .45f)
        output.handsReady |= 1u << side;
    return true;
}

// Works in model space. A failure after the shoulder has moved leaves it so;
// the skeleton still restores every bone at the end of the frame.
bool RigArms::solve(PosedSkeleton& skeleton, const RigArmBones& bones, unsigned side,
    const Ogre::Vector3& target, const Ogre::Quaternion& wristOrientation,
    Ogre::Vector3& reachableWrist) {
    ArmReach reach;
    if (!bones.connected() || !planReach(bones, target, side, reach))
        return false;
    skeleton.control(bones.upper);
    skeleton.control(bones.forearm);
    skeleton.control(bones.hand);
    if (reach.lean.squaredLength() > 0) {
        moveShoulder(bones.upper, bones.upper->_getDerivedPosition() + reach.lean);
        if (!solveArm(bones.upper->_getDerivedPosition(), bones.forearm->_getDerivedPosition(),
                bones.hand->_getDerivedPosition(), target, side, reach.elbow, reach.wrist))
            return false;
    }
    const Ogre::Vector3 shoulder = bones.upper->_getDerivedPosition(),
                        oldElbow = bones.forearm->_getDerivedPosition();
    skeleton.setDerivedOrientation(bones.upper,
        (oldElbow - shoulder).getRotationTo(reach.elbow - shoulder)
            * bones.upper->_getDerivedOrientation());
    const Ogre::Vector3 elbow = bones.forearm->_getDerivedPosition();
    skeleton.setDerivedOrientation(bones.forearm,
        (bones.hand->_getDerivedPosition() - elbow).getRotationTo(reach.wrist - elbow)
            * bones.forearm->_getDerivedOrientation());
    spreadRoll(skeleton, bones, side, wristOrientation);
    reachableWrist = reach.wrist;
    return true;
}

// Start with a pure bend relative to the upper arm. Share the axial
// rotation across all three joints so neither skin blend folds in half.
void RigArms::spreadRoll(PosedSkeleton& skeleton, const RigArmBones& bones, unsigned side,
    const Ogre::Quaternion& wristOrientation) {
    const Ogre::Vector3 elbow = bones.forearm->_getDerivedPosition();
    const Ogre::Vector3 upperAxis = (elbow - bones.upper->_getDerivedPosition()).normalisedCopy();
    const Ogre::Vector3 forearmAxis = (bones.hand->_getDerivedPosition() - elbow).normalisedCopy();
    const Ogre::Quaternion upper = bones.upper->_getDerivedOrientation(),
                           forearm = bones.forearm->_getDerivedOrientation();
    const Ogre::Quaternion bend = forearmRoll(forearmAxis, skinRotation(bones.forearm, forearm),
                                      skinRotation(bones.upper, upper))
        * forearm;
    const Ogre::Quaternion twist = forearmRoll(
        forearmAxis, skinRotation(bones.forearm, bend), skinRotation(bones.hand, wristOrientation));
    const float roll = roll_[side].angle(forearmAxis, twist);
    skeleton.setDerivedOrientation(
        bones.upper, Ogre::Quaternion(Ogre::Radian(roll / 3), upperAxis) * upper);
    skeleton.setDerivedOrientation(
        bones.forearm, Ogre::Quaternion(Ogre::Radian(roll * 2 / 3), forearmAxis) * bend);
    skeleton.setDerivedOrientation(bones.hand, wristOrientation);
}
} // namespace okvr_game
