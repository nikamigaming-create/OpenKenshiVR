// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <float.h>
#include <kenshi/Character.h>
#include <kenshi/CharMovement.h>
#include <kenshi/Gear.h>
#include <kenshi/Globals.h>
#include <kenshi/GameWorld.h>
#include <kenshi/GunClass.h>
#include <kenshi/PlayerInterface.h>
#include <kenshi/combat/RangedCombatClass.h>
#include "player_actions.hpp"
#include "control_lease.hpp"
#include "drawn_weapon.hpp"
#include "host.hpp"
#include "identity.hpp"
#include "test_aids.hpp"
#include "ui.hpp"
#include "world_trace.hpp"

namespace okvr_game {
namespace {
const float INTERACT_RANGE_METERS = 30.f;
const float PICKUP_RANGE_METERS = 2.f;

bool aimTracked(const OkvrHandInput& hand) {
    return gameplayHandTracked(hand) && hand.aimTracked && poseValid(hand.aim);
}

bool triggerValid(const OkvrHandInput& hand) {
    return _finite(hand.trigger) && hand.trigger >= 0 && hand.trigger <= 1;
}

bool trackingUsable(const OkvrFrameInput& input) {
    return input.active && input.focused && input.worldTrackingValid
        && poseValid(input.worldTrackingOrigin) && poseValid(input.head)
        && _finite(input.unitsPerMeter) && input.unitsPerMeter >= .01f
        && input.unitsPerMeter <= 1000;
}

bool selectedAndAble(Character* self) {
    return ou && ou->player && sameHandle(ou->player->selectedCharacter, self->getHandle())
        && !self->isDestroyed() && self->isPlayerCharacter() && !self->isDead()
        && !self->isUnconcious();
}

// An unused turret handle still reports valid. Only a building that
// exists may take the character's feet and hands away.
bool operatesTurret(Character* self) {
    GunClass* gun = self->rangedCombat ? self->rangedCombat->getGun() : 0;
    return (gun && gun->isTurret()) || self->isUsingTurret.getBuilding() != 0;
}

// Uses what the right controller points at. False when that is nothing.
bool interact(const OkvrFrameInput& input, const TrackingSpace& space, Character* self) {
    const OkvrPose& aim = input.hands[1].aim;
    const Ogre::Vector3 start = space.worldPoint(aim);
    const Ogre::Vector3 motion = space.worldRotation(aim)
        * Ogre::Vector3(0, 0, -INTERACT_RANGE_METERS * space.unitsPerMeter);
    physHit hit(false, true, start.y);
    if (!traceRay(start, motion, hit))
        return false;
    RootObject* target = hit.hitObject.getRootObject();
    if (!target || target == self || !target->isValid())
        return false;
    Item* pickup = hit.hitObject.getItem();
    if (pickup && (hit.position - start).length() < PICKUP_RANGE_METERS * space.unitsPerMeter)
        ou->player->pickupItem(pickup);
    else
        // Native context actions expose talk, loot, use and other
        // installed-game options without guessing a task type.
        requestWorldContext(keyOf(target->getHandle()), input.width, input.height);
    return true;
}

bool weaponPoseCurrent(const OkvrFrameInput& input, Weapon* weapon) {
    return !weapon
        || (input.heldWeaponValid && sameKey(input.heldWeaponKey, weapon->getHandle())
            && poseValid(input.heldWeaponWorld));
}

bool findStrikingEdge(const OkvrFrameInput& input, const OkvrGameState& state,
    const TrackingSpace& space, bool armed, StrikingEdge& edge) {
    edge.isBlade = armed;
    if (armed) {
        if (!input.meleeShapeValid)
            return false;
        edge.start = toVector(input.meleeStart);
        edge.end = toVector(input.meleeEnd);
    } else {
        const bool rightHandReady = (state.handsReady & 2) != 0;
        if (!rightHandReady || !poseValid(state.handActual[1]))
            return false;
        edge.start = edge.end = space.worldPoint(state.handActual[1]);
    }
    return isFinite(edge.start) && isFinite(edge.end);
}
} // namespace

PlayerActions::PlayerActions() : active_(false), previousFrame_(0) {}

bool PlayerActions::commands(Character* character) const {
    return active_ && sameHandle(owner_, character->getHandle());
}

void PlayerActions::cancel() {
    cancelControl();
    locomotion_.stop();
    locomotion_.forgetHeading();
    crossbow_.stop();
    swing_.lower(0);
    active_ = false;
    trigger_.reset();
    interact_.reset();
    weaponButton_.reset();
    previousFrame_ = 0;
}

void PlayerActions::update(
    const OkvrFrameInput& input, const OkvrGameState& state, Character* self) {
    if (!trackingUsable(input) || !selectedAndAble(self)
        || !sameKey(input.rigCharacterKey, self->getHandle())
        || gameplayActionsBlocked(state, input, ou->isPaused())) {
        cancel();
        return;
    }
    if (previousFrame_ && input.frameId <= previousFrame_)
        return;
    if (!commands(self)) {
        cancel();
        owner_ = self->getHandle();
    }
    renewControl(input.rigCharacterKey);
    const Buttons pressed = pressedButtons(input.hands[1]);
    active_ = true;
    previousFrame_ = input.frameId;

    const bool onTurret = operatesTurret(self);
    if (pressed.weapon && !onTurret) {
        swing_.interrupt();
        crossbow_.stop();
        toggleWeapon(self);
    }
    const TrackingSpace space(input.worldTrackingOrigin, input.unitsPerMeter);
    runTestAids(input, space, self, onTurret);
    if (pressed.interact) {
        if (interact(input, space, self)) {
            yieldToGame();
            pulseRightHand(.25f, .025f);
            return;
        }
        pulseRightHand(.1f, .015f);
    }
    // Native context orders own mounting/dismounting. Direct movement or
    // personal-weapon commands must not displace an operating character.
    if (onTurret) {
        yieldToGame();
        return;
    }
    locomotion_.update(input, space, self);
    fight(input, state, space, self, pressed.trigger);
}

PlayerActions::Buttons PlayerActions::pressedButtons(const OkvrHandInput& right) {
    const bool aimed = aimTracked(right);
    Buttons pressed;
    pressed.trigger =
        trigger_.update(aimed && triggerValid(right), right.select || right.trigger > .65f);
    pressed.interact = interact_.update(aimed, right.primary != 0);
    pressed.weapon = weaponButton_.update(gameplayHandTracked(right), right.secondary != 0);
    return pressed;
}

void PlayerActions::yieldToGame() {
    clearCombatControl();
    locomotion_.stop();
    swing_.interrupt();
}

bool PlayerActions::changedWeapon(Weapon* weapon) {
    if (weapon ? sameHandle(weapon_, weapon->getHandle()) : !weapon_.isValid())
        return false;
    crossbow_.stop();
    weapon_ = weapon ? weapon->getHandle() : hand();
    swing_.changeWeapon();
    trigger_.reset();
    return true;
}

void PlayerActions::fight(const OkvrFrameInput& input, const OkvrGameState& state,
    const TrackingSpace& space, Character* self, bool triggerPressed) {
    const OkvrHandInput& right = input.hands[1];
    Weapon* weapon = self->getCurrentWeapon();
    const bool weaponChanged = changedWeapon(weapon);
    Crossbow* bow = weapon ? weapon->isCrossbow() : 0;
    GunClass* gun = bow ? bow->gunClass : 0;
    StrikingEdge edge;

    GameplayCombatInput combat;
    combat.handTracked = gameplayHandTracked(right);
    combat.weaponValid = weaponPoseCurrent(input, weapon);
    combat.crossbow = bow != 0;
    combat.crossbowAvailable =
        gun && !gun->isTurret() && self->rangedCombat && aimTracked(right) && triggerValid(right);
    combat.meleeValid = findStrikingEdge(input, state, space, weapon != 0, edge);
    combat.squeeze = right.squeeze;
    // Updating the gate before early returns makes invalid published weapon
    // poses release armed melee and require neutral after tracking recovers.
    bool armed = false;
    const GameplayCombatMode mode = updateCombatControl(combat, weaponChanged, armed);
    if (armed)
        pulseRightHand(.18f, .018f);

    if (bow || !combat.weaponValid) {
        swing_.interrupt();
        if (mode == GAMEPLAY_COMBAT_CROSSBOW)
            crossbow_.update(input, space, self, bow, triggerPressed && !weaponChanged);
        else {
            trigger_.reset();
            crossbow_.stop();
        }
    } else if (mode == GAMEPLAY_COMBAT_MELEE)
        swing_.update(input, edge, self);
    else
        swing_.lower(input.predictedTime);
}
} // namespace okvr_game
