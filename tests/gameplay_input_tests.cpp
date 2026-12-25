// SPDX-License-Identifier: GPL-3.0-or-later
#include "game/gameplay_input.hpp"
#include <cstdlib>
#include <iostream>
#include <limits>

namespace {
void require(bool value, const char* message) {
    if (!value) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

bool close(float a, float b) {
    return std::abs(a - b) < .0001f;
}

OkvrPose head(float yaw = 0, float pitch = 0) {
    OkvrPose pose = {};
    const float cy = std::cos(yaw * .5f), sy = std::sin(yaw * .5f), cp = std::cos(pitch * .5f),
                sp = std::sin(pitch * .5f);
    pose.orientation[0] = cy * sp;
    pose.orientation[1] = sy * cp;
    pose.orientation[2] = -sy * sp;
    pose.orientation[3] = cy * cp;
    return pose;
}

okvr_game::GameplayCombatMode combatPacket(okvr_game::GameplayControlState& control,
    const okvr_game::GameplayCombatInput& input, uint64_t now, bool& armEdge,
    bool weaponChanged = false) {
    control.beginInput(now);
    return control.updateCombat(input, weaponChanged, armEdge);
}

void combatOwnership() {
    using namespace okvr_game;
    GameplayControlState control;
    GameplayCombatInput input;
    input.handTracked = true;
    input.weaponValid = true;
    input.meleeValid = true;
    bool edge = false;
    require(!control.fresh(1000) && !control.manualCombat(1000),
        "No input must leave native movement and combat available");
    // Repeated idle packets exercise the same neutral latch used by the
    // adapter; movement freshness cannot cancel it merely for lacking combat.
    for (uint64_t now = 1000; now < 1100; ++now) {
        require(combatPacket(control, input, now, edge) == GAMEPLAY_COMBAT_NATIVE && !edge,
            "Idle/unarmed input must not take native combat");
        require(control.fresh(now) && !control.manualCombat(now),
            "Idle input must refresh movement independently of combat");
    }
    input.squeeze = .8f;
    require(combatPacket(control, input, 1100, edge) == GAMEPLAY_COMBAT_MELEE && edge
            && control.manualCombat(1100),
        "A squeeze after idle neutral packets must arm deliberate melee");
    require(combatPacket(control, input, 1101, edge) == GAMEPLAY_COMBAT_MELEE && !edge,
        "Armed melee must hold ownership without repeating its arm edge");
    input.squeeze = 0;
    require(combatPacket(control, input, 1102, edge) == GAMEPLAY_COMBAT_NATIVE
            && !control.manualCombat(1102) && control.fresh(1102),
        "Releasing melee must restore native combat while keeping input fresh");

    input.squeeze = .8f;
    combatPacket(control, input, 1103, edge);
    input.weaponValid = false;
    require(combatPacket(control, input, 1104, edge) == GAMEPLAY_COMBAT_NATIVE
            && !control.manualCombat(1104),
        "Missing or mismatched drawn-weapon poses must release armed melee");
    input.weaponValid = true;
    require(combatPacket(control, input, 1105, edge) == GAMEPLAY_COMBAT_NATIVE && !edge,
        "A held squeeze after weapon-pose recovery must wait for neutral");
    input.squeeze = 0;
    combatPacket(control, input, 1106, edge);
    input.squeeze = .8f;
    require(combatPacket(control, input, 1107, edge) == GAMEPLAY_COMBAT_MELEE && edge,
        "Neutral and repress must recover melee after weapon-pose loss");
    input.handTracked = false;
    require(combatPacket(control, input, 1108, edge) == GAMEPLAY_COMBAT_NATIVE,
        "Lost controller tracking must release manual combat");
    input.handTracked = true;
    require(combatPacket(control, input, 1109, edge) == GAMEPLAY_COMBAT_NATIVE,
        "Tracking recovery cannot inherit an armed squeeze");
    input.squeeze = 0;
    combatPacket(control, input, 1110, edge);
    input.squeeze = .8f;
    combatPacket(control, input, 1111, edge);
    input.meleeValid = false;
    require(combatPacket(control, input, 1112, edge) == GAMEPLAY_COMBAT_NATIVE,
        "Invalid blade geometry must release combat and reset its grip latch");
    input.meleeValid = true;
    require(combatPacket(control, input, 1113, edge) == GAMEPLAY_COMBAT_NATIVE,
        "Recovered blade geometry with held squeeze must require neutral");

    input.crossbow = true;
    input.crossbowAvailable = true;
    require(combatPacket(control, input, 1120, edge, true) == GAMEPLAY_COMBAT_CROSSBOW
            && control.manualCombat(1120) && !edge,
        "A drawn tracked crossbow with native gun and valid aim must own personal ranged combat");
    input.crossbowAvailable = false;
    require(
        combatPacket(control, input, 1121, edge) == GAMEPLAY_COMBAT_NATIVE && control.fresh(1121),
        "Lost aim, trigger validity or native gun must restore native combat without cancelling "
        "movement");
    input.crossbowAvailable = true;
    input.weaponValid = false;
    require(combatPacket(control, input, 1122, edge) == GAMEPLAY_COMBAT_NATIVE,
        "A crossbow without a matching held pose must not own combat");
    input.weaponValid = true;
    input.handTracked = false;
    require(combatPacket(control, input, 1123, edge) == GAMEPLAY_COMBAT_NATIVE,
        "An untracked crossbow controller must not suppress native combat");
    input.handTracked = true;
    require(combatPacket(control, input, 1124, edge) == GAMEPLAY_COMBAT_CROSSBOW,
        "Fully tracked crossbow recovery must restore deliberate ranged ownership");
    input.crossbow = false;
    require(combatPacket(control, input, 1125, edge, true) == GAMEPLAY_COMBAT_NATIVE,
        "Changing from crossbow to melee with grip held must wait for neutral");
    input.squeeze = 0;
    combatPacket(control, input, 1126, edge);
    input.squeeze = .8f;
    require(combatPacket(control, input, 1127, edge) == GAMEPLAY_COMBAT_MELEE,
        "Melee can arm after neutral following a crossbow transition");
    require(combatPacket(control, input, 1128, edge, true) == GAMEPLAY_COMBAT_NATIVE,
        "Changing armed melee equipment must reset the grip latch");
    input.squeeze = 0;
    combatPacket(control, input, 1129, edge);
    input.squeeze = .8f;
    combatPacket(control, input, 1130, edge);
    require(control.fresh(1329) && control.manualCombat(1329),
        "The watchdog must preserve fresh deliberate combat before its deadline");
    require(!control.fresh(1330) && !control.manualCombat(1330)
            && control.combatMode(1330) == GAMEPLAY_COMBAT_NATIVE,
        "Watchdog expiry must release both movement freshness and combat ownership");
    require(combatPacket(control, input, 1330, edge) == GAMEPLAY_COMBAT_NATIVE && !edge,
        "A held squeeze after watchdog expiry must require neutral");
    input.squeeze = 0;
    combatPacket(control, input, 1331, edge);
    input.squeeze = .8f;
    combatPacket(control, input, 1332, edge);
    control.clearCombat();
    require(control.fresh(1332) && !control.manualCombat(1332),
        "Native context/turret handoff must release combat independently of input freshness");
    require(combatPacket(control, input, 1333, edge) == GAMEPLAY_COMBAT_NATIVE,
        "Returning from context/turret handoff with grip held must require neutral");
    control.cancel();
    require(!control.fresh(1333) && !control.manualCombat(1333),
        "Focus/UI/selection cancellation must release all leases");
    require(combatPacket(control, input, 1334, edge) == GAMEPLAY_COMBAT_NATIVE,
        "Held melee input cannot replay after cancellation");
    input.squeeze = std::numeric_limits<float>::quiet_NaN();
    require(combatPacket(control, input, 1335, edge) == GAMEPLAY_COMBAT_NATIVE,
        "Invalid squeeze input must never own melee combat");
}

void nativePauseBlocking() {
    using namespace okvr_game;
    OkvrGameState queued = {};
    OkvrFrameInput input = {};
    // This is the actual UI consumer's zero gamePaused snapshot, including
    // packets queued before a pause command or native pause transition.
    require(!gameplayActionsBlocked(queued, input, false),
        "An unpaused native world without captured UI must permit gameplay eligibility");
    require(gameplayActionsBlocked(queued, input, true),
        "Current native pause must block a stale queued packet whose gamePaused field is zero");
    queued.gamePaused = 1;
    require(gameplayActionsBlocked(queued, input, false),
        "A queued paused snapshot must remain blocked until fresh unpaused input arrives");
    queued = {};
    input.uiInteractionActive = 1;
    require(gameplayActionsBlocked(queued, input, false),
        "Current wrist interaction must block gameplay independently of native pause");
    input.uiInteractionActive = 0;
    uint32_t* flags[] = {&queued.loading, &queued.uiCaptured, &queued.uiModal, &queued.uiDialogue,
        &queued.uiCharacterEditor};
    for (unsigned i = 0; i < sizeof(flags) / sizeof(flags[0]); ++i) {
        *flags[i] = 1;
        require(gameplayActionsBlocked(queued, input, false),
            "Loading, captured UI, modal, dialogue and editor snapshots must retain their action "
            "block");
        *flags[i] = 0;
    }
    require(!gameplayActionsBlocked(queued, input, false),
        "Fresh unpaused uncaptured context must restore gameplay eligibility");
}
} // namespace

int main() {
    using namespace okvr_game;
    combatOwnership();
    nativePauseBlocking();
    GameplayMoveScale scaling;
    require(gameplayMoveScale(20, 20, .375f, false, scaling) && close(scaling.gain, .20625f)
            && close(scaling.expectedSpeed, 4.125f),
        "Half stick must apply native speed exactly once");
    // Independent native-consumer contract: Ogre speed becomes Havok speed
    // at 0.1, multiplies direct direction, and converts back at 10. Different
    // update partitions must cover the same unobstructed, settled-velocity path.
    for (unsigned steps = 30; steps <= 120; steps *= 2) {
        const float dt = 1.f / steps;
        const float nativeVelocity = (20.f * .1f) * scaling.gain * 10.f;
        const float distance = nativeVelocity * dt, limit = std::sqrt(scaling.travelSquared);
        float travelled = 0;
        for (unsigned i = 0; i < steps; ++i)
            travelled += distance < limit ? distance : limit;
        require(std::abs(travelled - 4.125f) < .0001f,
            "Direct movement must not multiply speed twice or depend on update cadence");
    }
    require(
        gameplayMoveScale(3, 20, .375f, false, scaling) && close(scaling.expectedSpeed, .61875f),
        "Native walking speed order must remain authoritative");
    require(
        gameplayMoveScale(20, 6, .375f, false, scaling) && close(scaling.expectedSpeed, 1.2375f),
        "Native posture or stat speed cap must remain authoritative");
    require(gameplayMoveScale(20, 6, 1, true, scaling) && close(scaling.gain, 1)
            && close(scaling.expectedSpeed, 6),
        "Sprint must not exceed the native speed cap");
    require(!gameplayMoveScale(0, 20, 1, false, scaling)
            && !gameplayMoveScale(20, 0, 1, false, scaling),
        "Zero native speed must stop direct movement");
    require(!gameplayMoveScale(20, 20, 1.1f, false, scaling)
            && !gameplayMoveScale(-1, 20, 1, false, scaling),
        "Invalid native speed or stick scale must stop direct movement");
    require(!gameplayMoveScale(std::numeric_limits<float>::quiet_NaN(), 20, 1, false, scaling)
            && !gameplayMoveScale(20, std::numeric_limits<float>::infinity(), 1, false, scaling),
        "Nonfinite native speeds must fail closed");
    require(!gameplayMoveScale(std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                1, true, scaling)
            && scaling.gain == 0,
        "Overflowed travel bounds must not publish a movement command");
    GameplayButtonGate button;
    require(!button.update(true, true) && !button.held(),
        "A held startup action must wait for neutral");
    require(!button.update(true, false) && !button.held(), "Neutral must not emit an action");
    require(button.update(true, true) && button.held(), "A fresh press must emit one action");
    require(!button.update(true, true) && button.held(), "A held action must not repeat");
    require(!button.update(false, true) && !button.held(),
        "Lost tracking/focus must release an action");
    require(!button.update(true, true) && !button.held(),
        "Tracking/focus recovery must not replay a held action");
    require(!button.update(true, false) && button.update(true, true),
        "Release and repress must recover an action");
    button.reset();
    require(!button.update(true, true), "Selection/UI context cancellation must require neutral");

    GameplayMoveIntent intent;
    require(!gameplayMoveIntent(head(), .2f, 0, intent) && intent.amount == 0,
        "Dead zone must produce zero movement");
    require(gameplayMoveIntent(head(), 0, 1, intent) && close(intent.x, 0) && close(intent.z, -1)
            && close(intent.amount, 1),
        "Forward stick must follow XR forward");
    require(gameplayMoveIntent(head(), 1, 0, intent) && close(intent.x, 1) && close(intent.z, 0),
        "Right stick must strafe right");
    for (int yaw = -8; yaw <= 8; ++yaw)
        for (int pitch = -7; pitch <= 7; ++pitch) {
            GameplayMoveIntent flat, tilted;
            require(gameplayMoveIntent(head(yaw * .2f), .6f, .8f, flat),
                "Flat diagonal movement failed");
            require(gameplayMoveIntent(head(yaw * .2f, pitch * .2f), .6f, .8f, tilted),
                "Pitched diagonal movement failed");
            require(close(flat.x, tilted.x) && close(flat.z, tilted.z),
                "Head pitch must not steer diagonal locomotion");
            require(close(tilted.x * tilted.x + tilted.z * tilted.z, 1),
                "Locomotion direction must stay normalized");
        }
    for (int side = -1; side <= 1; side += 2) {
        require(gameplayMoveIntent(head(.9f, side * 1.5707963268f), 0, 1, intent),
            "Looking vertically must not disable locomotion");
        require(close(intent.x, -std::sin(.9f)) && close(intent.z, -std::cos(.9f)),
            "Vertical-look fallback must preserve horizontal heading");
    }
    require(gameplayMoveIntent(head(), 1, 1, intent) && close(intent.amount, 1),
        "Diagonal movement must not exceed maximum speed");
    require(gameplayMoveIntent(head(), .8f, .8f, intent) && close(intent.amount, 1),
        "Intermediate diagonal movement past unit radius must clamp cleanly");
    require(!gameplayBodyTurn(.8f, false) && gameplayBodyTurn(.5f, false)
            && gameplayBodyTurn(-1.f, false),
        "The body must ignore glances and follow a real turn");
    require(gameplayBodyTurn(.8f, true) && !gameplayBodyTurn(.99f, true),
        "A started turn must finish facing the gaze");
    require(!gameplayBodyTurn(std::numeric_limits<float>::quiet_NaN(), true),
        "An invalid heading must not turn the body");
    require(gameplayIdleFaceAllowed(true, false, true, false, false, false),
        "Idle normal movement must permit snap-turn facing alignment");
    require(!gameplayIdleFaceAllowed(false, false, true, false, false, false),
        "Active AI pathing must not be overridden by idle facing");
    require(!gameplayIdleFaceAllowed(true, true, true, false, false, false),
        "Combat mode must not be overridden by idle facing");
    require(!gameplayIdleFaceAllowed(true, false, false, false, false, false),
        "Non-normal movement modes must not be overridden by idle facing");
    require(!gameplayIdleFaceAllowed(true, false, true, true, false, false),
        "Animation overrides must not be overridden by idle facing");
    require(!gameplayIdleFaceAllowed(true, false, true, false, true, false),
        "Furniture/cage states must not be overridden by idle facing");
    require(!gameplayIdleFaceAllowed(true, false, true, false, false, true),
        "Being carried must not be overridden by idle facing");
    require(gameplayMoveIntent(head(), 0, .6f, intent) && close(intent.amount, .5f),
        "Analog dead-zone remap must preserve intermediate speed");
    require(!gameplayMoveIntent(head(), std::numeric_limits<float>::max(), 1, intent),
        "Out-of-range finite stick values must be rejected");
    require(!gameplayMoveIntent(head(), std::numeric_limits<float>::quiet_NaN(), 1, intent),
        "NaN stick values must be rejected");
    OkvrPose invalid = head();
    invalid.orientation[0] = std::numeric_limits<float>::infinity();
    require(!poseValid(invalid) && !gameplayMoveIntent(invalid, 0, 1, intent),
        "Malformed tracked orientation must be rejected");

    require(
        gameplaySwingEligible(.04f, .02f), "A deliberate 2m/s controller swing must be eligible");
    require(!gameplaySwingEligible(.005f, .02f), "A stationary held weapon must not attack");
    require(!gameplaySwingEligible(2, .02f) && !gameplaySwingEligible(.1f, .2f),
        "Teleport or stale samples must not attack");
    OkvrPose oldOrigin = head(), newOrigin = head(.5235987756f);
    newOrigin.position[0] = 4;
    newOrigin.position[1] = 3;
    newOrigin.position[2] = -2;
    const float oldPoint[3] = {.25f, 1.2f, -.4f};
    float rebased[3], rotated[3];
    require(gameplayRebasePoint(oldPoint, oldOrigin, newOrigin, rebased),
        "Valid tracking-origin rebasing failed");
    gameplayRotate(newOrigin.orientation, oldPoint, rotated);
    for (unsigned i = 0; i < 3; ++i)
        require(close(rebased[i], rotated[i] + newOrigin.position[i]),
            "Walking/snap turning must not become physical controller velocity");
    require(!gameplayRebasePoint(oldPoint, invalid, newOrigin, rebased),
        "Malformed previous tracking origin must not generate a swing");
    require(gameplaySweepSamples(0) == 1 && gameplaySweepSamples(.16f) == 3
            && gameplaySweepSamples(1.5f) == 20 && gameplaySweepSamples(100) == 32,
        "Blade sweep coverage must be bounded and gap-free for ordinary weapon lengths");
    std::cout << "Native gameplay pause/UI blocking, idle/combat ownership, tracking/equipment "
                 "recovery, watchdog, 255 horizontal headings and swept-contact gates passed\n";
}
