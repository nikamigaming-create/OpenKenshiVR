// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <kenshi/Character.h>
#include <kenshi/Gear.h>
#include <kenshi/GunClass.h>
#include <kenshi/combat/RangedCombatClass.h>
#include "crossbow.hpp"
#include "host.hpp"

namespace okvr_game {
namespace {
__declspec(thread) bool playerShot = false;

// Shoots from the tracked weapon instead of the animated one.
struct TrackedShotScope {
    GunClass* gun;
    Ogre::Vector3 position;
    Ogre::Quaternion orientation;
    bool previous;

    TrackedShotScope(GunClass* g, const OkvrPose& pose)
        : gun(g), position(g->position), orientation(g->orientation), previous(playerShot) {
        g->position = toVector(pose.position);
        g->orientation = Ogre::Quaternion(
            pose.orientation[3], pose.orientation[0], pose.orientation[1], pose.orientation[2]);
        playerShot = true;
    }

    ~TrackedShotScope() {
        gun->position = position;
        gun->orientation = orientation;
        playerShot = previous;
    }
};

bool loaded(GunClass* gun, RangedCombatClass* ranged) {
    return gun->isActive() && !gun->isReloading() && !ranged->_isReloading
        && gun->numShotsCurrent > 0;
}

ULONGLONG recoveryMs(float aimTimer) {
    const float seconds = _finite(aimTimer) && aimTimer > 0 ? std::min(5.f, aimTimer) : .4f;
    return ULONGLONG(seconds * 1000);
}
} // namespace

CrossbowAim::CrossbowAim() : startedRangedMode_(false), nextShot_(0) {}

void CrossbowAim::update(const OkvrFrameInput& input, const TrackingSpace& space, Character* self,
    Crossbow* bow, bool fire) {
    RangedCombatClass* ranged = self->rangedCombat;
    GunClass* gun = bow->gunClass;
    if (!ranged->isInRangedCombatMode()) {
        ranged->setup(0, STAT_CROSSBOWS);
        shooter_ = self->getHandle();
        startedRangedMode_ = true;
    }
    ranged->updateNeededMsg = true;
    if (!fire || GetTickCount64() < nextShot_ || !loaded(gun, ranged))
        return;
    const Ogre::Vector3 direction =
        space.worldRotation(input.hands[1].aim) * Ogre::Vector3::NEGATIVE_UNIT_Z;
    const Ogre::Vector3 target =
        toVector(input.heldWeaponWorld.position) + direction * bow->getRangeInUnits();
    TrackedShotScope tracked(gun, input.heldWeaponWorld);
    const int before = gun->numShotsCurrent;
    // The verified 1.0.65 shoot path explicitly permits a null target
    // for free aim. It retains native projectile, ammo and stat logic.
    gun->shoot(self, 0, STAT_CROSSBOWS, target);
    if (gun->numShotsCurrent >= before)
        return;
    ranged->resetShotTimer();
    nextShot_ = GetTickCount64() + recoveryMs(ranged->aimTimer);
    pulseRightHand(.8f, .045f);
    note("VR crossbow shot accepted by native ammo path");
}

void CrossbowAim::stop() {
    if (startedRangedMode_) {
        Character* self = shooter_.getCharacter();
        if (self && !self->isDestroyed() && self->rangedCombat) {
            GunClass* gun = self->rangedCombat->getGun();
            if (!gun || !gun->isTurret())
                self->rangedCombat->end();
        }
    }
    startedRangedMode_ = false;
    nextShot_ = 0;
}

bool playerShotInProgress() {
    return playerShot;
}
} // namespace okvr_game
