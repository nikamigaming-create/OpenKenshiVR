// SPDX-License-Identifier: GPL-3.0-or-later
// Native VC100 ABI. Stock skeletons, skin weights, materials and equipped-item
// attachments are consumed in memory; no game assets are exported or embedded.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <float.h>
#include <kenshi/Character.h>
#include <kenshi/Gear.h>
#include <ogre/OgreCamera.h>
#include <ogre/OgreEntity.h>
#include <ogre/OgreOldBone.h>
#include <ogre/OgreOldSkeletonInstance.h>
#include "finite.hpp"
#include "rig.hpp"
#include "rig_anchor.hpp"
#include "rig_arms.hpp"
#include "rig_body.hpp"
#include "rig_camera.hpp"
#include "rig_diagnostics.hpp"
#include "rig_equipment.hpp"
#include "rig_forearms.hpp"
#include "rig_grip.hpp"
#include "rig_grip_policy.hpp"
#include "host.hpp"
#include "rig_metadata.hpp"
#include "rig_ogre_exports.hpp"
#include "rig_skeleton.hpp"
#include "rig_visibility.hpp"
#include "rig_visibility_math.hpp"
#include "rig_weapon.hpp"

namespace okvr_game {
namespace {
// What outlives a frame.
RigMode mode = RIG_TRACKED;
RigAnchor anchor;
RigArms arms;
WornForearms forearms;

// What endRig() must give back to the game.
RigCamera camera;
PosedSkeleton skeleton;
HeldWeapon heldWeapon;

bool engineSupported() {
    return engine.entitySkeleton && engine.entitiesSharingSkeleton && engine.entitySkipsAnimation
        && canSetEntitySkipsAnimation() && engine.cacheBoneMatrices && engine.boneInverseBind
        && engine.boneInverseBindPosition && engine.tagPointVtable && engine.tagChild
        && engine.tagParent && initializeRigVisibility();
}

// Standing is zero and sneaking one. Anything else keeps the current anchor.
int nativePosture(const Character& character, const OkvrGameState& state) {
    const bool stealth = character.isStealthMode();
    const bool steady = character.getProneState() == PS_NORMAL && !character.isRagdoll()
        && stealth == character.isStealthModeOrCrawling() && !state.gamePaused
        && !state.uiCharacterEditor;
    if (!steady)
        return -1;
    return stealth ? 1 : 0;
}

bool mayTurn(const OkvrFrameInput& input, const OkvrGameState& state) {
    return input.active && input.hands[1].tracked && poseValid(input.hands[1].grip)
        && state.characterCanAct && !state.uiCaptured && !state.uiModal && !state.uiDialogue
        && !state.uiCharacterEditor && !input.uiInteractionActive;
}

// Finds the character's body and keeps the headset anchored to its head.
// False while there is nothing settled to look out of.
bool anchorToBody(
    const OkvrFrameInput& input, const OkvrGameState& state, Character* character, RigBody& body) {
    const float units = input.unitsPerMeter;
    if (!_finite(units) || units < .01f || units > 1000.f || !body.select(character)) {
        anchor.disarmTurn();
        return false;
    }
    inventoryRigBones(body);
    inventoryRigMetadata(input.frameId, state.characterKey, body.entity);
    if (!body.head) {
        anchor.disarmTurn();
        return false;
    }
    body.measurePlacement();
    const CameraLandmark landmark = measureCameraLandmark(body);
    const int posture = nativePosture(*character, state);
    if (rigReportDue(input.frameId))
        reportRigBody(body, landmark, anchor, mode, input.head, units);
    const Ogre::Vector3 head = toVector(input.head.position);
    if (!anchor.holds(body, landmark)) {
        anchor.disarmTurn();
        clearRigVisibility();
        if (!anchor.capture(
                body, landmark, posture, head, toRotation(input.head.orientation), units))
            return false;
        arms.forgetRoll();
    }
    anchor.followPosture(body, landmark, posture, units);
    anchor.turn(input.hands[1].stickX, mayTurn(input, state), head, input.snapDegrees);
    return true;
}

RigSpace placeCamera(const OkvrFrameInput& input, const RigBody& body, Ogre::Camera* gameCamera,
    OkvrGameState& output) {
    RigSpace space = anchor.trackingSpace(body, input.unitsPerMeter);
    if (mode == RIG_STOCK || mode == RIG_PALETTE)
        space.origin += space.heading * Ogre::Vector3(0, .15f, 2.f) * space.units;
    camera.place(gameCamera, space.toWorld(toVector(input.head.position)),
        space.heading * toRotation(input.head.orientation), input.centerProjection);
    store(output.trackingOrigin, space.origin, space.heading);
    output.trackingOriginValid = 1;
    output.worldScale = space.units;
    return space;
}

// Native bones and all shadow geometry remain intact. Eye-only selection
// omits the head while retaining connected torso, clothing and limbs.
void hideOwnHead(const RigBody& body) {
    const unsigned short count = body.skeleton->getNumBones();
    Ogre::OldNode* head = body.head;
    RigEyeBones visible;
    for (unsigned short i = 0; i < count; ++i) {
        Ogre::OldBone* bone = body.skeleton->getBone(i);
        if (!eyeBoneVisible<Ogre::OldNode>(bone, head, count))
            continue;
        const size_t handle = bone->getHandle();
        if (visible.size() <= handle)
            visible.resize(handle + 1, false);
        visible[handle] = true;
    }
    setRigEyeBones(visible);
    for (size_t i = 0; i < skeleton.entityCount(); ++i)
        addRigVisibility(skeleton.entity(i));
}

bool wantsSupportGrip(const OkvrFrameInput& input, const Weapon* weapon) {
    return !input.uiInteractionActive && weapon && weapon->is2HandedOnly()
        && input.hands[0].squeeze > .6f;
}

// Draws the weapon at its native socket on the posed hand.
WeaponSocket carryWeapon(Weapon& weapon, bool handFollows, const RigBody& body,
    const OkvrFrameInput& input, OkvrGameState& output) {
    const EquippedItems equipped;
    const WeaponSocket socket = findWeaponSocket(equipped, weapon, body);
    if (!handFollows || !socket.verified())
        return socket;
    const Ogre::Matrix4 transform = heldWeapon.follow(weapon, socket, body);
    if (output.handsReady & 2) {
        publishWeapon(*socket.item.entity, transform, output);
        if (rigReportDue(input.frameId))
            reportHeldWeapon(*socket.item.entity, transform, body, input.unitsPerMeter);
    }
    return socket;
}

void closeHands(const OkvrFrameInput& input, const RigBody& body, const HandTarget (&targets)[2],
    const Weapon* weapon, const WeaponSocket& socket, const OkvrGameState& output) {
    const bool holdsWeapon = socket.inRightHand(body);
    RigGripHand hands[2];
    for (unsigned side = 0; side < 2; ++side) {
        const RigArmBones& bones = body.arms[side];
        if (!bones.hand || !bones.forearm)
            continue;
        const Ogre::Vector3& bindWrist = engine.boneInverseBindPosition(bones.hand);
        // A hand that carries something in the pack holds it nearly closed.
        const bool carries = input.uiInteractionActive && (input.packHeldMask & (1u << side));
        const float squeeze = carries ? .69f : input.hands[side].squeeze;
        RigGripHand& hand = hands[side];
        hand.valid = true;
        hand.bone = bones.hand->getHandle();
        hand.wrist = -bindWrist;
        hand.distal = engine.boneInverseBindPosition(bones.forearm) - bindWrist;
        hand.palm = engine.boneInverseBind(bones.hand).Inverse() * -Ogre::Vector3::UNIT_Z;
        hand.amount = rigGripClosure(targets[side].tracked, squeeze, side == 1 && holdsWeapon,
            side == 0 && output.supportGripReady);
    }
    registerRigGrip(input.frameId, body.entity, hands);
    if (rigReportDue(input.frameId))
        reportRigGrip(input.frameId, body, weapon, socket, holdsWeapon, targets, hands, output);
}

void poseHands(const OkvrFrameInput& input, const RigBody& body, const ForearmShapes& worn,
    const RigSpace& space, OkvrGameState& output) {
    Weapon* weapon = body.character->getCurrentWeapon();
    HandTarget targets[2];
    for (unsigned side = 0; side < 2; ++side)
        targets[side] = controllerTarget(input.hands[side], body.arms[side], space);
    if (wantsSupportGrip(input, weapon) && takeSupportGrip(body, space.units, targets))
        output.supportGripReady = 1;
    bool follows[2];
    for (unsigned side = 0; side < 2; ++side)
        follows[side] =
            arms.follow(skeleton, body, side, targets[side], worn.sides[side], space, output);
    skeleton.publish();
    WeaponSocket socket;
    if (weapon && body.arms[1].hand && (follows[1] || rigGripEnabled()))
        socket = carryWeapon(*weapon, follows[1], body, input, output);
    if (rigGripEnabled())
        closeHands(input, body, targets, weapon, socket, output);
    for (unsigned side = 0; side < 2; ++side)
        if (targets[side].tracked && rigReportDue(input.frameId))
            reportRigHand(side, body, targets[side], space, input.head, skeleton.entityCount(),
                anchor.eyeHeight());
}
} // namespace

bool initializeRig() {
    loadOgreExports();
    initializeRigMetadata();
    initializeRigGrip();
    initializeRigDiagnostics();
    if (!engineSupported()) {
        noteFormat("Unsupported OGRE Entity interface; native rig disabled");
        return false;
    }
    if (!watchEquippedItems())
        return false;
    noteFormat("Stock arm rig and equipped-item attachment callbacks installed");
    return true;
}

void beginRig(const OkvrFrameInput& input, OkvrGameState& output, Character* character,
    Ogre::Camera* gameCamera) {
    endRig();
    const RigMode wanted = currentRigMode();
    if (wanted != mode)
        anchor.release();
    mode = wanted;
    output.rigMode = mode;
    if (!input.renderActive || !input.focused || !character || !gameCamera || output.loading
        || !poseValid(input.head)) {
        anchor.release();
        return;
    }
    RigBody body;
    if (!anchorToBody(input, output, character, body))
        return;
    const RigSpace space = placeCamera(input, body, gameCamera, output);
    // The stock diagnostic is an external camera over the untouched native
    // model. It must not hide bones, lock animation or publish our palettes.
    if (mode == RIG_STOCK || mode == RIG_CAMERA)
        return;
    skeleton.hold(body);
    if (mode == RIG_PALETTE) {
        skeleton.publish();
        return;
    }
    if (mode == RIG_TRACKED)
        hideOwnHead(body);
    poseHands(input, body, forearms.on(body, skeleton), space, output);
}

void endRig() {
    resetRigGripFrame();
    resetRigVisibilityFrame();
    heldWeapon.restore();
    skeleton.restore();
    camera.restore();
}

void stopRig() {
    endRig();
    stopRigGrip();
    stopRigMetadata();
    stopRigDiagnostics();
    clearRigVisibility();
    anchor = RigAnchor();
    stopWatchingEquippedItems();
}
} // namespace okvr_game
