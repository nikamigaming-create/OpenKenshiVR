// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <kenshi/Character.h>
#include "control_lease.hpp"
#include "identity.hpp"
#include "lock.hpp"

namespace okvr_game {
namespace {
SRWLOCK controlLock = SRWLOCK_INIT;
OkvrObjectKey controlOwner = {};
GameplayControlState controlState;
} // namespace

void renewControl(const OkvrObjectKey& character) {
    ExclusiveLock lock(controlLock);
    controlOwner = character;
    controlState.beginInput(GetTickCount64());
}

GameplayCombatMode updateCombatControl(
    const GameplayCombatInput& input, bool weaponChanged, bool& armEdge) {
    ExclusiveLock lock(controlLock);
    return controlState.updateCombat(input, weaponChanged, armEdge);
}

void clearCombatControl() {
    ExclusiveLock lock(controlLock);
    controlState.clearCombat();
}

void cancelControl() {
    ExclusiveLock lock(controlLock);
    controlState.cancel();
}

bool lastControlled(const hand& character) {
    SharedLock lock(controlLock);
    return sameKey(controlOwner, character);
}

bool freshControl(Character* character) {
    if (!character)
        return false;
    SharedLock lock(controlLock);
    return controlState.fresh(GetTickCount64()) && sameKey(controlOwner, character->getHandle());
}

bool manualControl(Character* character) {
    if (!character)
        return false;
    SharedLock lock(controlLock);
    return controlState.manualCombat(GetTickCount64())
        && sameKey(controlOwner, character->getHandle());
}
} // namespace okvr_game
