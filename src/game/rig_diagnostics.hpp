// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
#include "rig_anchor.hpp"
#include "rig_arms.hpp"
#include "rig_body.hpp"
#include "rig_grip.hpp"
#include "rig_weapon.hpp"

namespace okvr_game {
// What the rig applies. Everything but RIG_TRACKED isolates one part of it for
// inspection. The values are published as OkvrGameState::rigMode.
enum RigMode {
    RIG_TRACKED = 0,
    RIG_STOCK = 1,   // An outside view of the untouched native body
    RIG_CAMERA = 2,  // First person, untouched body
    RIG_PALETTE = 3, // An outside view of the native pose, published by the rig
    RIG_ARMS = 4     // Tracked, with the wearer's own head in view
};

void initializeRigDiagnostics();
void stopRigDiagnostics();

// The mode may be changed while the game runs, through a small text file.
RigMode currentRigMode();

// Lists each new body's bones once, when that was asked for.
void inventoryRigBones(const RigBody& body);

// Periodic measurements share these frames.
inline bool rigReportDue(uint64_t frame) {
    return frame % 600 == 0;
}

void reportRigBody(const RigBody& body, const CameraLandmark& landmark, const RigAnchor& anchor,
    RigMode mode, const OkvrPose& trackedHead, float units);
void reportRigHand(unsigned side, const RigBody& body, const HandTarget& target,
    const RigSpace& space, const OkvrPose& trackedHead, size_t entities, float eyeHeight);
void reportHeldWeapon(
    const Ogre::Entity& weapon, const Ogre::Matrix4& transform, const RigBody& body, float units);
void reportRigGrip(uint64_t frame, const RigBody& body, const Weapon* weapon,
    const WeaponSocket& socket, bool inRightHand, const HandTarget (&targets)[2],
    const RigGripHand (&hands)[2], const OkvrGameState& output);
} // namespace okvr_game
