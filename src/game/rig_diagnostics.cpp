// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstring>
#include <kenshi/Character.h>
#include <kenshi/Appearance.h>
#include <ogre/OgreEntity.h>
#include <ogre/OgreOldBone.h>
#include <ogre/OgreOldSkeletonInstance.h>
#include "rig_diagnostics.hpp"
#include "environment.hpp"
#include "host.hpp"
#include "rig_identity.hpp"
#include "rig_inventory.hpp"

namespace okvr_game {
namespace {
const struct {
    const char* name;
    RigMode mode;
} modes[] = {{"stock", RIG_STOCK}, {"camera", RIG_CAMERA}, {"palette", RIG_PALETTE},
    {"arms", RIG_ARMS}, {"tracked", RIG_TRACKED}};

RigMode mode = RIG_TRACKED;
wchar_t modePath[MAX_PATH] = {};
ULONGLONG nextModeRead = 0;

bool boneInventory = false;
BoundedInventory<BodyIdentity> inventoriedBodies(64);

bool readModeFile(char (&text)[16]) {
    const HANDLE file = CreateFileW(modePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    DWORD count = 0;
    const bool read = ReadFile(file, text, sizeof(text) - 1, &count, 0) != 0;
    CloseHandle(file);
    return read;
}

void logBone(unsigned index, Ogre::OldBone* bone) {
    if (!bone) {
        noteFormat("Native bone: index=%u missing=1", index);
        return;
    }
    const Ogre::OldNode* parent = bone->getParent();
    char name[96], parentName[96] = "<root>";
    const bool truncated = copyLogName(name, bone->getName()),
               parentTruncated = parent && copyLogName(parentName, parent->getName());
    noteFormat("Native bone: index=%u handle=%u name=\"%s\" parent=\"%s\" name-truncated=%u "
               "parent-truncated=%u",
        index, bone->getHandle(), name, parentName, truncated ? 1 : 0, parentTruncated ? 1 : 0);
}

void reportPosture(const RigBody& body, const Ogre::Vector3& head, float eyeHeight,
    const OkvrPose& trackedHead, float units) {
    const Character& character = *body.character;
    noteFormat(
        "Native rig posture: prone-state=%d stealth=%u stealth-or-crawling=%u ragdoll=%u "
        "current-head-height=%.4fm cached-eye-height=%.4fm head-XR=%.4f,%.4f,%.4f "
        "appearance-height-raw=%.4f normalised-height=%.4f appearance=%p body=%p skeleton=%p",
        int(character.getProneState()), character.isStealthMode() ? 1u : 0u,
        character.isStealthModeOrCrawling() ? 1u : 0u, character.isRagdoll() ? 1u : 0u,
        (head.y - body.feet.y) / units, eyeHeight / units, trackedHead.position[0],
        trackedHead.position[1], trackedHead.position[2], body.appearance->getCharacterHeight(),
        body.appearance->getNormalisedCharacterHeight(), body.appearance, body.entity,
        body.skeleton);
}

void reportAnatomy(const RigBody& body, const CameraLandmark& landmark, const RigAnchor& anchor,
    const Ogre::Vector3& head, float units) {
    const Ogre::Vector3 local = body.fromFeet(body.head->_getDerivedPosition()) / units,
                        anchored = anchor.head() / units,
                        eyes = body.fromFeet(landmark.position) / units;
    noteFormat("Native rig anatomy: head-from-feet-local=%.5f,%.5f,%.5f head-world=%.5f,%.5f,%.5f "
               "feet=%.5f,%.5f,%.5f",
        local.x, local.y, local.z, head.x, head.y, head.z, body.feet.x, body.feet.y, body.feet.z);
    noteFormat("Native rig anatomy: anchored=%u cached-head-from-feet-local=%.5f,%.5f,%.5f "
               "full-native-vector=1",
        anchor.anchored() ? 1u : 0u, anchored.x, anchored.y, anchored.z);
    noteFormat("Native rig camera landmark: source=%s local=%.5f,%.5f,%.5f",
        landmark.authoredEyes ? "authored-narrow-eyes-final-bind" : "head-bone-fallback", eyes.x,
        eyes.y, eyes.z);
    for (unsigned side = 0; side < 2; ++side) {
        const RigArmBones& arm = body.arms[side];
        if (!arm.upper || !arm.forearm || !arm.hand)
            continue;
        const Ogre::Vector3 shoulder = body.fromFeet(arm.upper->_getDerivedPosition()) / units,
                            elbow = body.fromFeet(arm.forearm->_getDerivedPosition()) / units,
                            wrist = body.fromFeet(arm.hand->_getDerivedPosition()) / units;
        noteFormat("Native rig anatomy: side=%u shoulder-local=%.5f,%.5f,%.5f "
                   "elbow-local=%.5f,%.5f,%.5f wrist-local=%.5f,%.5f,%.5f",
            side, shoulder.x, shoulder.y, shoulder.z, elbow.x, elbow.y, elbow.z, wrist.x, wrist.y,
            wrist.z);
    }
}
} // namespace

void initializeRigDiagnostics() {
    boneInventory = environmentIs("OKVR_RIG_BONE_INVENTORY", '1');
    inventoriedBodies.clear();
    char stock[8] = {};
    GetEnvironmentVariableA("OKVR_RIG_STOCK", stock, sizeof(stock));
    mode = stock[0] == '1' ? RIG_STOCK : RIG_TRACKED;
    if (GetEnvironmentVariableW(L"OKVR_RIG_DIAGNOSTIC_FILE", modePath, MAX_PATH) >= MAX_PATH)
        modePath[0] = 0;
}

void stopRigDiagnostics() {
    boneInventory = false;
    inventoriedBodies.clear();
}

RigMode currentRigMode() {
    if (!modePath[0] || GetTickCount64() < nextModeRead)
        return mode;
    nextModeRead = GetTickCount64() + 250;
    char text[16] = {};
    if (!readModeFile(text))
        return mode;
    for (unsigned i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i) {
        if (strncmp(text, modes[i].name, strlen(modes[i].name)) != 0)
            continue;
        if (mode != modes[i].mode)
            noteFormat("Rig diagnostic: %s", modes[i].name);
        mode = modes[i].mode;
        break;
    }
    return mode;
}

void inventoryRigBones(const RigBody& body) {
    if (!boneInventory)
        return;
    const BodyIdentity identity = {
        keyOf(body.character->getHandle()), reinterpret_cast<uintptr_t>(body.entity)};
    const InventoryAnswer answer = inventoriedBodies.add(identity);
    if (answer == INVENTORY_LIMIT_HIT)
        noteFormat(
            "Native bone inventory: 64 body identities reached; further inventories skipped");
    if (answer != INVENTORY_NEW)
        return;
    const OkvrObjectKey& character = identity.character;
    const unsigned total = body.skeleton->getNumBones(), count = std::min(total, 256u);
    noteFormat("Native bone inventory: character=%u,%u,%u,%u,%u body=%p bones=%u logged=%u "
               "name-limit=95 truncated=%u",
        character.type, character.container, character.containerSerial, character.index,
        character.serial, body.entity, total, count, total > count ? 1 : 0);
    for (unsigned i = 0; i < count; ++i)
        logBone(i, body.skeleton->getBone(static_cast<unsigned short>(i)));
}

void reportRigBody(const RigBody& body, const CameraLandmark& landmark, const RigAnchor& anchor,
    RigMode mode, const OkvrPose& trackedHead, float units) {
    const Ogre::Vector3 head = body.world * body.head->_getDerivedPosition();
    Ogre::Vector3 position, scale;
    Ogre::Quaternion orientation;
    body.world.decomposition(position, scale, orientation);
    noteFormat("Native rig baseline: mode=%s current-head-height=%.4fm cached-eye-height=%.4fm "
               "body-scale=%.4f,%.4f,%.4f body-q=%.4f,%.4f,%.4f,%.4f root-q=%.4f,%.4f,%.4f,%.4f",
        mode == RIG_STOCK ? "stock" : "tracked", (head.y - body.feet.y) / units,
        anchor.eyeHeight() / units, scale.x, scale.y, scale.z, orientation.w, orientation.x,
        orientation.y, orientation.z, body.rotation.w, body.rotation.x, body.rotation.y,
        body.rotation.z);
    if (!boneInventory)
        return;
    reportPosture(body, head, anchor.eyeHeight(), trackedHead, units);
    reportAnatomy(body, landmark, anchor, head, units);
}

void reportRigHand(unsigned side, const RigBody& body, const HandTarget& target,
    const RigSpace& space, const OkvrPose& trackedHead, size_t entities, float eyeHeight) {
    const Ogre::Vector3 actual = body.world * body.arms[side].hand->_getDerivedPosition(),
                        head = space.toWorld(toVector(trackedHead.position));
    const Ogre::Quaternion facing = space.heading * toRotation(trackedHead.orientation);
    const Ogre::Vector3 fromHead = facing.Inverse() * (actual - head) / space.units;
    noteFormat("Rig hand %u: target=%.3f,%.3f,%.3f actual=%.3f,%.3f,%.3f error=%.4fm "
               "head-relative=%.3f,%.3f,%.3f entities=%u eyeHeight=%.3fm",
        side, target.position.x, target.position.y, target.position.z, actual.x, actual.y, actual.z,
        (actual - target.position).length() / space.units, fromHead.x, fromHead.y, fromHead.z,
        unsigned(entities), eyeHeight / space.units);
}

void reportHeldWeapon(
    const Ogre::Entity& weapon, const Ogre::Matrix4& transform, const RigBody& body, float units) {
    const Ogre::Vector3 wrist = body.world * body.arms[1].hand->_getDerivedPosition(),
                        position = transform.getTrans();
    const Ogre::Aabb box = weapon.getWorldAabb();
    noteFormat("Weapon socket: wrist-distance=%.4fm position=%.3f,%.3f,%.3f "
               "bounds-center=%.3f,%.3f,%.3f half=%.3f,%.3f,%.3f",
        (position - wrist).length() / units, position.x, position.y, position.z, box.mCenter.x,
        box.mCenter.y, box.mCenter.z, box.mHalfSize.x, box.mHalfSize.y, box.mHalfSize.z);
}

void reportRigGrip(uint64_t frame, const RigBody& body, const Weapon* weapon,
    const WeaponSocket& socket, bool inRightHand, const HandTarget (&targets)[2],
    const RigGripHand (&hands)[2], const OkvrGameState& output) {
    char owner[96] = "<none>";
    if (socket.owner)
        copyLogName(owner, socket.owner->getName());
    const Ogre::OldBone* right = body.arms[1].hand;
    noteFormat("Native grip attachment: frame=%I64u weapon=%p right=%p cache-match=%u entity=%p "
               "node=%p node-match=%u separate-node=%u socket=%p owner=%p owner-handle=%u "
               "owner-name=\"%s\" owner-is-right=%u owner-under-right=%u",
        static_cast<unsigned __int64>(frame), weapon, right, socket.registered ? 1 : 0,
        socket.item.entity, socket.item.node, socket.nodeMatches ? 1 : 0,
        socket.separateNode ? 1 : 0, socket.tag, socket.owner,
        socket.owner ? socket.owner->getHandle() : 65535, owner,
        socket.owner && socket.owner == right ? 1 : 0, inRightHand ? 1 : 0);
    noteFormat("Native grip state: frame=%I64u verified-right-hand-attachment=%u "
               "controller-pose=%u,%u closure=%.3f,%.3f gameplay-hands=%u gameplay-weapon=%u",
        static_cast<unsigned __int64>(frame), inRightHand ? 1 : 0, targets[0].tracked ? 1 : 0,
        targets[1].tracked ? 1 : 0, hands[0].amount, hands[1].amount, output.handsReady,
        output.heldWeaponReady);
}
} // namespace okvr_game
