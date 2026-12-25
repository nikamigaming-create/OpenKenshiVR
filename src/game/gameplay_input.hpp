// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cmath>
#include "okvr/game_bridge.h"
#include "finite.hpp"

namespace okvr_game {

inline bool gameplayHandTracked(const OkvrHandInput& hand) {
    return hand.tracked && poseValid(hand.grip);
}

// The UI-to-simulation queue can predate a native pause transition. Its UI
// status snapshot also does not publish gamePaused, so the native consumer
// must supply the current world pause state before accepting any action.
inline bool gameplayActionsBlocked(
    const OkvrGameState& state, const OkvrFrameInput& input, bool nativePaused) {
    return nativePaused || state.gamePaused || state.loading || state.uiCaptured || state.uiModal
        || state.uiDialogue || state.uiCharacterEditor || input.uiInteractionActive;
}

// Tracking, UI and selection transitions require a neutral sample before a
// held physical button can become an action in the new control context.
class GameplayButtonGate {
    bool ready_, down_;

public:
    GameplayButtonGate() : ready_(false), down_(true) {}

    void reset() {
        ready_ = false;
        down_ = true;
    }

    bool update(bool enabled, bool down) {
        if (!enabled) {
            reset();
            return false;
        }
        if (!down) {
            ready_ = true;
            down_ = false;
            return false;
        }
        const bool edge = ready_ && !down_;
        down_ = true;
        return edge;
    }

    bool held() const { return ready_ && down_; }
};

enum GameplayCombatMode { GAMEPLAY_COMBAT_NATIVE, GAMEPLAY_COMBAT_MELEE, GAMEPLAY_COMBAT_CROSSBOW };

enum { GAMEPLAY_INPUT_TIMEOUT_MS = 200 };

// These facts come from the current native weapon and the matching published
// rig. A missing weapon is valid for fists; a drawn weapon needs its rig pose.
struct GameplayCombatInput {
    bool handTracked, weaponValid, crossbow, crossbowAvailable, meleeValid;
    float squeeze;

    GameplayCombatInput()
        : handTracked(false), weaponValid(false), crossbow(false), crossbowAvailable(false),
          meleeValid(false), squeeze(0) {}
};

// Fresh selected-character input owns the movement watchdog. Combat is a
// separate, deliberate lease: idle packets must leave native AI untouched.
// All runtime reads and writes of this state use the gameplay control lock.
class GameplayControlState {
    uint64_t until_;
    GameplayCombatMode combat_;
    GameplayButtonGate grip_;

public:
    GameplayControlState() : until_(0), combat_(GAMEPLAY_COMBAT_NATIVE) {}

    bool fresh(uint64_t now) const { return now < until_; }

    bool manualCombat(uint64_t now) const {
        return fresh(now) && combat_ != GAMEPLAY_COMBAT_NATIVE;
    }

    GameplayCombatMode combatMode(uint64_t now) const {
        return fresh(now) ? combat_ : GAMEPLAY_COMBAT_NATIVE;
    }

    void clearCombat() {
        combat_ = GAMEPLAY_COMBAT_NATIVE;
        grip_.reset();
    }

    void cancel() {
        until_ = 0;
        clearCombat();
    }

    void beginInput(uint64_t now) {
        if (!fresh(now))
            grip_.reset();
        until_ = now + GAMEPLAY_INPUT_TIMEOUT_MS;
        combat_ = GAMEPLAY_COMBAT_NATIVE;
    }

    GameplayCombatMode updateCombat(
        const GameplayCombatInput& input, bool weaponChanged, bool& armEdge) {
        armEdge = false;
        if (weaponChanged)
            clearCombat();
        if (!input.handTracked || !input.weaponValid) {
            clearCombat();
            return combat_;
        }
        if (input.crossbow) {
            grip_.reset();
            combat_ = input.crossbowAvailable ? GAMEPLAY_COMBAT_CROSSBOW : GAMEPLAY_COMBAT_NATIVE;
            return combat_;
        }
        const bool squeezeValid =
            finiteFloat(input.squeeze) && input.squeeze >= 0 && input.squeeze <= 1;
        armEdge = grip_.update(input.meleeValid && squeezeValid, input.squeeze > .6f);
        combat_ = grip_.held() ? GAMEPLAY_COMBAT_MELEE : GAMEPLAY_COMBAT_NATIVE;
        return combat_;
    }
};

struct GameplayMoveIntent {
    float x, z, amount;

    GameplayMoveIntent() : x(0), z(0), amount(0) {}
};

struct GameplayMoveScale {
    float gain, expectedSpeed, travelSquared;

    GameplayMoveScale() : gain(0), expectedSpeed(0), travelSquared(0) {}
};

inline bool gameplayMoveScale(float nativeDesired, float nativeMaximum, float amount, bool sprint,
    GameplayMoveScale& result) {
    result = GameplayMoveScale();
    if (!finiteFloat(nativeDesired) || !finiteFloat(nativeMaximum) || !finiteFloat(amount)
        || nativeDesired <= 0 || nativeMaximum <= 0 || amount <= 0 || amount > 1)
        return false;
    GameplayMoveScale value;
    value.gain = amount * (sprint ? 1.f : .55f);
    value.expectedSpeed =
        (nativeDesired < nativeMaximum ? nativeDesired : nativeMaximum) * value.gain;
    // Native direct movement multiplies this dimensionless gain by its own
    // desired speed, then integrates native simulation time through collision.
    // Its second argument is squared travel, bounded here by a fresh input's
    // lifetime at the native maximum. Speed orders can change in native update.
    const float travel = nativeMaximum * value.gain * (GAMEPLAY_INPUT_TIMEOUT_MS * .001f);
    value.travelSquared = travel * travel;
    if (!finiteFloat(value.expectedSpeed) || !finiteFloat(value.travelSquared))
        return false;
    result = value;
    return true;
}

// Project the head's forward basis before mixing stick axes. Projecting the
// already mixed vector made head pitch change the direction of diagonal motion.
inline bool gameplayMoveIntent(
    const OkvrPose& head, float sx, float sy, GameplayMoveIntent& intent) {
    intent = GameplayMoveIntent();
    if (!poseValid(head) || !finiteFloat(sx) || !finiteFloat(sy) || std::abs(sx) > 1.f
        || std::abs(sy) > 1.f)
        return false;
    const float magnitude = std::sqrt(sx * sx + sy * sy);
    if (magnitude <= .2f)
        return false;
    const float x = head.orientation[0], y = head.orientation[1], z = head.orientation[2],
                w = head.orientation[3];
    const float norm = x * x + y * y + z * z + w * w;
    float fx = -2.f * (x * z + w * y) / norm, fz = -(1.f - 2.f * (x * x + y * y) / norm);
    float length = std::sqrt(fx * fx + fz * fz);
    if (length < .001f) {
        const float rx = 1.f - 2.f * (y * y + z * z) / norm, rz = 2.f * (x * z - w * y) / norm;
        fx = rz;
        fz = -rx;
        length = std::sqrt(fx * fx + fz * fz);
    }
    if (length < .001f)
        return false;
    fx /= length;
    fz /= length;
    intent.x = -fz * sx + fx * sy;
    intent.z = fx * sx + fz * sy;
    length = std::sqrt(intent.x * intent.x + intent.z * intent.z);
    if (length < .001f)
        return false;
    intent.x /= length;
    intent.z /= length;
    const float clamped = magnitude > 1.f ? 1.f : magnitude;
    intent.amount = (clamped - .2f) / .8f;
    if (intent.amount > 1.f)
        intent.amount = 1.f;
    return true;
}

// Cosine between the chest and the gaze. Start past about 50 degrees and
// carry on until the two nearly agree, so small glances never move the feet.
inline bool gameplayBodyTurn(float cosine, bool turning) {
    return finiteFloat(cosine) && cosine < (turning ? .985f : .64f);
}

inline bool gameplayIdleFaceAllowed(bool isIdle, bool inCombat, bool normalMode,
    bool animationOverride, bool inFurniture, bool beingCarried) {
    return isIdle && !inCombat && normalMode && !animationOverride && !inFurniture && !beingCarried;
}

inline bool gameplaySwingEligible(float displacementMeters, float seconds) {
    return finiteFloat(displacementMeters) && finiteFloat(seconds) && seconds > .001f
        && seconds < .1f && displacementMeters >= 0 && displacementMeters < 1.5f
        && displacementMeters / seconds > .8f;
}

inline void gameplayRotate(const float* q, const float* point, float* rotated) {
    const float inverseLength =
        1.f / std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    const float x = q[0] * inverseLength, y = q[1] * inverseLength, z = q[2] * inverseLength,
                w = q[3] * inverseLength;
    const float tx = 2.f * (y * point[2] - z * point[1]), ty = 2.f * (z * point[0] - x * point[2]),
                tz = 2.f * (x * point[1] - y * point[0]);
    rotated[0] = point[0] + w * tx + y * tz - z * ty;
    rotated[1] = point[1] + w * ty + z * tx - x * tz;
    rotated[2] = point[2] + w * tz + x * ty - y * tx;
}

inline bool gameplayRebasePoint(
    const float* point, const OkvrPose& previous, const OkvrPose& current, float* rebased) {
    if (!poseValid(previous) || !poseValid(current))
        return false;
    float relative[3], local[3], world[3], inverse[4];
    for (unsigned i = 0; i < 3; ++i) {
        if (!finiteFloat(point[i]))
            return false;
        relative[i] = point[i] - previous.position[i];
        inverse[i] = -previous.orientation[i];
    }
    inverse[3] = previous.orientation[3];
    gameplayRotate(inverse, relative, local);
    gameplayRotate(current.orientation, local, world);
    for (unsigned i = 0; i < 3; ++i) {
        rebased[i] = current.position[i] + world[i];
        if (!finiteFloat(rebased[i]))
            return false;
    }
    return true;
}

// Cover the entire blade with bounded parallel sweeps. Three fixed samples
// left large gaps between the hilt, middle and tip of a long weapon.
inline unsigned gameplaySweepSamples(float bladeMeters) {
    if (!finiteFloat(bladeMeters) || bladeMeters <= 0)
        return 1;
    if (bladeMeters >= 2.48f)
        return 32;
    return 1 + unsigned(std::ceil(bladeMeters / .08f));
}

} // namespace okvr_game
