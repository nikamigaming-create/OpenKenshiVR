// SPDX-License-Identifier: GPL-3.0-or-later
// Semantic actions consumed on the game's update thread, without OS input.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <float.h>
#include <kenshi/Character.h>
#include <kenshi/CharMovement.h>
#include <kenshi/GunClass.h>
#include <kenshi/combat/CombatClass.h>
#include <kenshi/combat/RangedCombatClass.h>
#include "gameplay.hpp"
#include "control_lease.hpp"
#include "drawn_weapon.hpp"
#include "hook.hpp"
#include "identity.hpp"
#include "player_actions.hpp"
#include "lock.hpp"
#include "turret_audit.hpp"

namespace okvr_game {
namespace {
struct ActionPacket {
    OkvrFrameInput input;
    OkvrGameState state;
    ULONGLONG submitted;
};

// Hands packets from the UI thread to the simulation.
class ActionQueue {
public:
    enum { CAPACITY = 32 };

private:
    SRWLOCK lock_;
    ActionPacket packets_[CAPACITY];
    unsigned count_;
    bool cancelled_;

    bool addressedTo(const hand& character) const {
        return count_ && sameKey(packets_[count_ - 1].input.rigCharacterKey, character);
    }

public:
    ActionQueue() : count_(0), cancelled_(true) { InitializeSRWLock(&lock_); }

    void add(const OkvrFrameInput& input, const OkvrGameState& state) {
        ExclusiveLock lock(lock_);
        if (count_ == CAPACITY) {
            count_ = 0;
            cancelled_ = true;
        }
        ActionPacket& packet = packets_[count_++];
        packet.input = input;
        packet.state = state;
        packet.submitted = GetTickCount64();
    }

    void cancel() {
        ExclusiveLock lock(lock_);
        cancelled_ = true;
        count_ = 0;
    }

    bool hasWorkFor(const hand& character) {
        SharedLock lock(lock_);
        return addressedTo(character);
    }

    // A cancellation is reported to anyone who asks, but only the character
    // that receives the packets after it may clear it.
    unsigned take(const hand& character, ActionPacket (&batch)[CAPACITY], bool& cancelled) {
        ExclusiveLock lock(lock_);
        cancelled = cancelled_;
        if (!addressedTo(character))
            return 0;
        const unsigned taken = count_;
        for (unsigned i = 0; i < taken; ++i)
            batch[i] = packets_[i];
        count_ = 0;
        cancelled_ = false;
        return taken;
    }
};

ActionQueue actionQueue;
SRWLOCK actionLock = SRWLOCK_INIT;
PlayerActions playerActions; // Guarded by actionLock.

void (*impactOriginal)(CombatClass*) = 0;
void (*shootOriginal)(
    GunClass*, Character*, RootObject*, StatsEnumerated, const Ogre::Vector3&) = 0;
void (*rangedOriginal)(RangedCombatClass*, float, const hand&, const hand&) = 0;
void (*movementOriginal)(CharMovement*, float) = 0;

void impactHook(CombatClass* combat) {
    if (!manualControl(combat->me)) {
        impactOriginal(combat);
        return;
    }
    // Preserve native technique advancement while suppressing automatic AI
    // contacts for this character. Physical swings own its outgoing damage.
    lektor<hand>& targets = combat->targetsInAttackZone;
    for (unsigned i = 0; i < targets.size(); ++i)
        if (targets[i].type == CHARACTER)
            combat->attackSlots.freeSlotH(targets[i]);

    struct CountGuard {
        lektor<hand>& list;
        uint32_t count;

        CountGuard(lektor<hand>& l) : list(l), count(l.count) { l.count = 0; }

        ~CountGuard() { list.count = count; }
    } guard(targets);

    impactOriginal(combat);
}

void shootHook(GunClass* gun, Character* self, RootObject* target, StatsEnumerated stat,
    const Ogre::Vector3& aim) {
    // Context-selected mounted turrets keep their native operator, targeting,
    // power and reload path until a controller-specific turret contract exists.
    if (!playerShotInProgress() && manualControl(self) && !gun->isTurret())
        return;
    TurretCallAudit audit;
    audit.beforeShot(gun, self, target, unsigned(stat), aim);
    shootOriginal(gun, self, target, stat, aim);
    audit.after();
}

void rangedHook(
    RangedCombatClass* ranged, float dt, const hand& designated, const hand& suggested) {
    GunClass* gun = ranged->getGun();
    if (!manualControl(ranged->me) || (gun && gun->isTurret())) {
        TurretCallAudit audit;
        audit.beforeRangedUpdate(ranged);
        {
            TurretRangedUpdateScope nested;
            rangedOriginal(ranged, dt, designated, suggested);
        }
        audit.after();
        return;
    }
    recheckTurretAudit(ranged->me, gun);
    // Native MT still owns reload timing, inventory charges, string/ammo
    // visuals and skill accounting. VR owns aim and deliberate shot requests;
    // the normal targeting branch must not move this character toward an AI target.
    ranged->updateNeededMsg = true;
    ranged->takeAShotMsg = false;
}

void carryOutActions(Character* self, float dt) {
    ExclusiveLock lock(actionLock);
    try {
        ActionPacket batch[ActionQueue::CAPACITY];
        bool cancelled = false;
        const unsigned count = actionQueue.take(self->getHandle(), batch, cancelled);
        if (playerActions.commands(self) && (cancelled || !freshControl(self)))
            playerActions.cancel();
        const ULONGLONG now = GetTickCount64();
        for (unsigned i = 0; i < count; ++i) {
            if (now - batch[i].submitted > GAMEPLAY_INPUT_TIMEOUT_MS || !_finite(dt) || dt <= 0)
                playerActions.cancel();
            else
                playerActions.update(batch[i].input, batch[i].state, self);
        }
    } catch (...) {
        playerActions.cancel();
        note("Native actions cancelled after update failure");
    }
}

// The GUI never mutates the simulation. Actions are consumed by the
// selected character's native movement update, before its collision step.
void movementHook(CharMovement* movement, float dt) {
    Character* self = movement->getCharacter();
    if (self && (lastControlled(self->getHandle()) || actionQueue.hasWorkFor(self->getHandle())))
        carryOutActions(self, dt);
    movementOriginal(movement, dt);
}
} // namespace

bool initializeGameplay() {
    return hookOnce(KenshiLib::GetRealAddress(&CombatClass::attackImpactCheck), impactHook,
               &impactOriginal)
        && hookOnce(KenshiLib::GetRealAddress(&GunClass::shoot), shootHook, &shootOriginal)
        && hookOnce(
            KenshiLib::GetRealAddress(&CharMovement::_NV_update), movementHook, &movementOriginal)
        && hookOnce(
            KenshiLib::GetRealAddress(&RangedCombatClass::updateT), rangedHook, &rangedOriginal)
        && Locomotion::initialize() && initializeDrawnWeapon() && initializeTurretAudit();
}

void requestGameplayCancel(bool preserveDrawIntent) {
    cancelControl();
    if (!preserveDrawIntent)
        releaseWeaponHold();
    actionQueue.cancel();
}

void submitGameplay(const OkvrFrameInput& input, const OkvrGameState& state) {
    if (!input.active || !input.focused) {
        requestGameplayCancel();
        return;
    }
    const bool rightTracked = gameplayHandTracked(input.hands[1]);
    if (!input.worldTrackingValid) {
        requestGameplayCancel(rightTracked);
        return;
    }
    if (rightTracked)
        releaseWeaponHoldUnless(input.rigCharacterKey);
    else
        releaseWeaponHold();
    actionQueue.add(input, state);
}
} // namespace okvr_game
