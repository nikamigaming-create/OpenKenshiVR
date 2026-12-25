// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <kenshi/Character.h>
#include <kenshi/GunClass.h>
#include <kenshi/Building/TurretBuilding.h>
#include <kenshi/Globals.h>
#include <kenshi/GameWorld.h>
#include <kenshi/PlayerInterface.h>
#include <kenshi/combat/RangedCombatClass.h>
#include "turret_audit.hpp"
#include "environment.hpp"
#include "hook.hpp"
#include "identity.hpp"
#include "lock.hpp"

namespace okvr_game {
namespace {
enum {
    WINDOW_MS = 30000,
    SNAPSHOT_INTERVAL_MS = 1000,
    MAX_RECORDS = 160,
    MAX_SNAPSHOTS = 30,
    MAX_SHOTS = 16,
    MAX_AIMS = 64
};

enum AuditEvent {
    RANGED_UPDATE, // The only event that may open the window.
    RANGED_MT_UPDATE,
    SHOT,
    AIM,
    RESULT
};

// A selected character operating a turret, borrowed for one observation.
struct MountedTurret {
    Character* self;
    GunClassTurret* gun;
    TurretBuilding* building;
};

hand selectedHandle() {
    return ou && ou->player ? ou->player->selectedCharacter : hand();
}

bool findMountedTurret(Character* self, GunClass* gun, MountedTurret& mounted) {
    if (!self || self->isDestroyed() || !gun || !self->rangedCombat
        || !self->rangedCombat->isInRangedCombatMode() || self->rangedCombat->getGun() != gun)
        return false;
    GunClassTurret* turret = gun->isTurret();
    TurretBuilding* building = turret ? turret->turretBuilding : 0;
    if (!building || !building->isValid() || building->gunClass != turret
        || !sameHandle(building->getOccupant(), self->getHandle()))
        return false;
    mounted.self = self;
    mounted.gun = turret;
    mounted.building = building;
    return true;
}

// The one capture window. Every method needs the audit lock.
class AuditWindow {
    struct Pair {
        OkvrObjectKey character, turret;

        bool matches(const Pair& other) const {
            return okvr_pack::same(character, other.character)
                && okvr_pack::same(turret, other.turret);
        }
    };

    enum Stage { WAITING, SEEN_ONCE, OPEN, CLOSED };

    Stage stage_;
    Pair audited_;
    ULONGLONG openedAt_, nextSnapshot_, nextMtSnapshot_;
    unsigned records_, snapshots_, mtSnapshots_, shots_, aims_;

    static Pair pairOf(const MountedTurret& mounted) {
        const Pair pair = {keyOf(mounted.self->getHandle()), keyOf(mounted.building->getHandle())};
        return pair;
    }

    void write(const char* event, const char* detail, ULONGLONG now) {
        char message[1792];
        _snprintf_s(message, sizeof(message), _TRUNCATE,
            "Turret audit: seq=%u elapsed_ms=%llu thread=%lu event=%s %s", ++records_,
            now - openedAt_, GetCurrentThreadId(), event, detail);
        // A logging failure must not escape into the native update/shoot operation.
        try {
            note(message);
        } catch (...) {}
    }

    void close(const char* reason, ULONGLONG now) {
        stage_ = CLOSED;
        char detail[256];
        _snprintf_s(detail, sizeof(detail), _TRUNCATE,
            "reason=%s ranged_pairs_started=%u mt_pairs_started=%u shoot_requests=%u "
            "aim_requests=%u observations_only=1",
            reason, snapshots_, mtSnapshots_, shots_, aims_);
        if (records_ < MAX_RECORDS)
            write("closed", detail, now);
    }

    void closeIfStale(
        const hand& selected, Character* self, const MountedTurret* mounted, ULONGLONG now) {
        if (!sameKey(audited_.character, selected))
            close("selection_changed", now);
        else if (self && sameKey(audited_.character, self->getHandle())
            && (!mounted || !sameKey(audited_.turret, mounted->building->getHandle())))
            close("mounted_ownership_changed", now);
        else if (now - openedAt_ >= WINDOW_MS)
            close("window_elapsed", now);
    }

    // The selected mounted operator must appear in two matching native updateT
    // entries before the window opens. Other characters are ignored.
    void openOnSecondMatch(const MountedTurret& mounted, ULONGLONG now) {
        const Pair pair = pairOf(mounted);
        if (stage_ != SEEN_ONCE || !audited_.matches(pair)) {
            stage_ = SEEN_ONCE;
            audited_ = pair;
            return;
        }
        stage_ = OPEN;
        openedAt_ = now;
        write("started", "window_ms=30000 record_cap=160 observations_only=1", now);
    }

    void seekOperator(const hand& selected, Character* self, const MountedTurret* mounted,
        bool mayOpen, ULONGLONG now) {
        if (stage_ == SEEN_ONCE && !sameKey(audited_.character, selected))
            stage_ = WAITING;
        if (mayOpen && mounted)
            openOnSecondMatch(*mounted, now);
        else if (!mounted && self && stage_ == SEEN_ONCE
            && sameKey(audited_.character, self->getHandle()))
            stage_ = WAITING;
    }

    static bool admitTimed(unsigned& taken, ULONGLONG& next, ULONGLONG now) {
        if (now < next || taken >= MAX_SNAPSHOTS)
            return false;
        next = now + SNAPSHOT_INTERVAL_MS;
        ++taken;
        return true;
    }

    static bool admitCounted(unsigned& taken, unsigned limit) {
        if (taken >= limit)
            return false;
        ++taken;
        return true;
    }

    bool admit(AuditEvent event, ULONGLONG now, unsigned& ordinal) {
        bool admitted = event == RESULT;
        switch (event) {
        case RANGED_UPDATE:
            admitted = admitTimed(snapshots_, nextSnapshot_, now);
            ordinal = snapshots_;
            break;
        case RANGED_MT_UPDATE:
            admitted = admitTimed(mtSnapshots_, nextMtSnapshot_, now);
            ordinal = mtSnapshots_;
            break;
        case SHOT:
            admitted = admitCounted(shots_, MAX_SHOTS);
            ordinal = shots_;
            break;
        case AIM:
            admitted = admitCounted(aims_, MAX_AIMS);
            break;
        case RESULT:
            break;
        }
        return admitted;
    }

public:
    bool closed() const { return stage_ == CLOSED; }

    void countArmedNotice() { records_ = 1; }

    bool observe(const hand& selected, Character* self, const MountedTurret* mounted,
        AuditEvent event, unsigned& ordinal) {
        const ULONGLONG now = GetTickCount64();
        if (stage_ == OPEN)
            closeIfStale(selected, self, mounted, now);
        if (stage_ == WAITING || stage_ == SEEN_ONCE)
            seekOperator(selected, self, mounted, event == RANGED_UPDATE, now);
        return stage_ == OPEN && mounted && audited_.matches(pairOf(*mounted))
            && admit(event, now, ordinal);
    }

    void record(const hand& selected, const MountedTurret& mounted, bool occupied,
        const char* event, const char* detail) {
        if (stage_ == CLOSED)
            return;
        const ULONGLONG now = GetTickCount64();
        // The last record is kept for the reason the window closed.
        if (now - openedAt_ >= WINDOW_MS)
            close("window_elapsed", now);
        else if (records_ >= MAX_RECORDS - 1)
            close("record_cap", now);
        else if (!sameKey(audited_.character, selected))
            close("selection_changed", now);
        else if (!occupied || !audited_.matches(pairOf(mounted)))
            close("mounted_ownership_changed", now);
        else
            write(event, detail, now);
    }

    void operatorGone(const OkvrObjectKey& character) {
        if (stage_ == OPEN && okvr_pack::same(audited_.character, character))
            close("operator_unavailable", GetTickCount64());
    }

    void turretAimed(TurretBuilding* building) {
        if (stage_ == OPEN && sameKey(audited_.turret, building->getHandle())
            && !sameKey(audited_.character, building->getOccupant()))
            close("mounted_ownership_changed", GetTickCount64());
    }
};

bool enabled = false;
SRWLOCK auditLock = SRWLOCK_INIT;
AuditWindow window; // Zero-initialised: waiting, nothing recorded.
__declspec(thread) unsigned rangedDepth = 0;
__declspec(thread) unsigned rangedMtDepth = 0;
void (*aimOriginal)(TurretBuilding*, const Ogre::Vector3&) = 0;
void (*gunAimOriginal)(GunClassTurret*, const Ogre::Vector3&) = 0;
void (*rangedMtOriginal)(RangedCombatClass*, float) = 0;

struct DepthScope {
    unsigned& depth;

    explicit DepthScope(unsigned& d) : depth(d) { ++depth; }

    ~DepthScope() { --depth; }
};

bool windowClosed() {
    SharedLock lock(auditLock);
    return window.closed();
}

// True when this event belongs in the record. mounted is then valid, and
// ordinal numbers the event among its kind.
bool observe(
    Character* self, GunClass* gun, AuditEvent event, MountedTurret& mounted, unsigned& ordinal) {
    if (windowClosed())
        return false;
    const hand selected = selectedHandle();
    const bool operates =
        self && sameHandle(selected, self->getHandle()) && findMountedTurret(self, gun, mounted);
    ExclusiveLock lock(auditLock);
    return window.observe(selected, self, operates ? &mounted : 0, event, ordinal);
}

void record(const MountedTurret& mounted, const char* event, const char* detail) {
    const hand selected = selectedHandle();
    const bool occupied = sameHandle(mounted.building->getOccupant(), mounted.self->getHandle());
    ExclusiveLock lock(auditLock);
    window.record(selected, mounted, occupied, event, detail);
}

void recordSnapshot(const MountedTurret& mounted, const char* event, const char* extra) {
    const OkvrObjectKey operatorKey = keyOf(mounted.self->getHandle()),
                        turretKey = keyOf(mounted.building->getHandle());
    const Ogre::Vector3 barrel = mounted.gun->getBarrelPos(), last = mounted.gun->lastTarget,
                        target = mounted.building->currentAimTarget,
                        direction = mounted.building->currentAimDir;
    char detail[1536];
    _snprintf_s(detail, sizeof(detail), _TRUNCATE,
        "operator=%u:%u:%u:%u:%u turret=%u:%u:%u:%u:%u occupant_match=%u gun_user_match=%u "
        "active=%u reloading=%u animation_ready=%u out_of_power=%u aim_closeness=%.6g ammo=%d "
        "stat=%u barrel=%.6g,%.6g,%.6g last_target=%.6g,%.6g,%.6g building_target=%.6g,%.6g,%.6g "
        "building_direction=%.6g,%.6g,%.6g ranged_depth=%u mt_depth=%u %s",
        operatorKey.type, operatorKey.container, operatorKey.containerSerial, operatorKey.index,
        operatorKey.serial, turretKey.type, turretKey.container, turretKey.containerSerial,
        turretKey.index, turretKey.serial,
        unsigned(sameHandle(mounted.building->getOccupant(), mounted.self->getHandle())),
        unsigned(sameHandle(mounted.gun->user, mounted.self->getHandle())),
        unsigned(mounted.gun->isActive()), unsigned(mounted.gun->isReloading()),
        unsigned(mounted.gun->isAnimationReadyToShoot()), unsigned(mounted.gun->isOutOfPower()),
        mounted.gun->getAimCloseness(), mounted.gun->numShotsCurrent,
        unsigned(mounted.building->getStatUsed()), barrel.x, barrel.y, barrel.z, last.x, last.y,
        last.z, target.x, target.y, target.z, direction.x, direction.y, direction.z, rangedDepth,
        rangedMtDepth, extra);
    record(mounted, event, detail);
}

void recordAimRequest(
    TurretBuilding* building, GunClassTurret* gun, const Ogre::Vector3& aim, const char* origin) {
    if (!enabled || !building || !building->isValid())
        return;
    {
        ExclusiveLock lock(auditLock);
        window.turretAimed(building);
        if (window.closed())
            return;
    }
    MountedTurret mounted;
    unsigned ordinal = 0;
    if (!observe(building->getOccupant().getCharacter(), gun, AIM, mounted, ordinal))
        return;
    char detail[192];
    _snprintf_s(detail, sizeof(detail), _TRUNCATE,
        "origin=%s world_point=%.6g,%.6g,%.6g ranged_depth=%u mt_depth=%u", origin, aim.x, aim.y,
        aim.z, rangedDepth, rangedMtDepth);
    record(mounted, "aim_request", detail);
}

// In every hook below, a diagnostic failure must not skip the native request.
void aimHook(TurretBuilding* building, const Ogre::Vector3& aim) {
    try {
        recordAimRequest(building, building ? building->gunClass : 0, aim, "building");
    } catch (...) {}
    aimOriginal(building, aim);
}

// Native turret gun aim publishes directly without the building wrapper.
// Both passive origins share the existing window and aim-record cap.
void gunAimHook(GunClassTurret* gun, const Ogre::Vector3& aim) {
    try {
        recordAimRequest(gun ? gun->turretBuilding : 0, gun, aim, "gun");
    } catch (...) {}
    gunAimOriginal(gun, aim);
}

// Observe the actual native consumer of aim/reload/fire requests. Never
// simulate this phase by calling it from the movement or render thread.
void rangedMtHook(RangedCombatClass* ranged, float dt) {
    TurretCallAudit audit;
    audit.beforeRangedMtUpdate(ranged);
    {
        DepthScope nested(rangedMtDepth);
        rangedMtOriginal(ranged, dt);
    }
    audit.after();
}

bool installHooks() {
    // These nonvirtual public methods have exported KenshiLib trampolines.
    // GetRealAddress explicitly does not support virtual member pointers.
    const intptr_t aim = KenshiLib::GetRealAddress(&TurretBuilding::aimAt);
    const intptr_t gunAim = KenshiLib::GetRealAddress(&GunClassTurret::_NV_aimAt);
    const intptr_t rangedMt = KenshiLib::GetRealAddress(&RangedCombatClass::updateMT);
    return aim && gunAim && rangedMt && hookOnce(aim, aimHook, &aimOriginal)
        && hookOnce(gunAim, gunAimHook, &gunAimOriginal)
        && hookOnce(rangedMt, rangedMtHook, &rangedMtOriginal);
}
} // namespace

bool initializeTurretAudit() {
    if (!environmentIs("OKVR_TURRET_AUDIT", '1'))
        return true;
    if (!installHooks()) {
        note("Turret audit failed: native building/gun aim/MT hooks or logger unavailable; "
             "requested audit initialization failed");
        return false;
    }
    enabled = true;
    window.countArmedNotice();
    note("Turret audit armed: waiting for two matching selected mounted-operator updates; "
         "one 30-second window, at most 160 observation records; native behavior unchanged");
    return true;
}

TurretRangedUpdateScope::TurretRangedUpdateScope() {
    ++rangedDepth;
}

TurretRangedUpdateScope::~TurretRangedUpdateScope() {
    --rangedDepth;
}

TurretCallAudit::TurretCallAudit() : resultEvent_(0), recorded_(false) {}

void TurretCallAudit::begin(
    Character* character, unsigned ordinal, const char* labelFormat, const char* resultEvent) {
    operator_ = keyOf(character->getHandle());
    resultEvent_ = resultEvent;
    _snprintf_s(callLabel_, sizeof(callLabel_), _TRUNCATE, labelFormat, ordinal);
}

void TurretCallAudit::beforeRangedUpdate(RangedCombatClass* ranged) {
    if (!enabled)
        return;
    try {
        MountedTurret mounted;
        unsigned pair = 0;
        if (!observe(ranged->me, ranged->getGun(), RANGED_UPDATE, mounted, pair))
            return;
        begin(ranged->me, pair, "ranged_pair=%u", "ranged_result");
        recordSnapshot(mounted, "ranged_before", callLabel_);
        recorded_ = true;
    } catch (...) {}
}

void TurretCallAudit::beforeRangedMtUpdate(RangedCombatClass* ranged) {
    if (!enabled)
        return;
    try {
        MountedTurret mounted;
        unsigned pair = 0;
        if (!observe(ranged->me, ranged->getGun(), RANGED_MT_UPDATE, mounted, pair))
            return;
        begin(ranged->me, pair, "mt_pair=%u", "mt_result");
        recordSnapshot(mounted, "mt_before", callLabel_);
        recorded_ = true;
    } catch (...) {}
}

void TurretCallAudit::beforeShot(GunClass* gun, Character* shooter, RootObject* target,
    unsigned stat, const Ogre::Vector3& aim) {
    if (!enabled)
        return;
    try {
        MountedTurret mounted;
        unsigned shot = 0;
        if (!observe(shooter, gun, SHOT, mounted, shot))
            return;
        begin(shooter, shot, "shoot_call=%u", "shoot_result");
        const OkvrObjectKey targetKey = target ? keyOf(target->getHandle()) : OkvrObjectKey();
        char detail[384];
        _snprintf_s(detail, sizeof(detail), _TRUNCATE,
            "%s target_null=%u target=%u:%u:%u:%u:%u requested_stat=%u world_point=%.6g,%.6g,%.6g",
            callLabel_, unsigned(target == 0), targetKey.type, targetKey.container,
            targetKey.containerSerial, targetKey.index, targetKey.serial, stat, aim.x, aim.y,
            aim.z);
        recordSnapshot(mounted, "shoot_request", detail);
        recorded_ = true;
    } catch (...) {}
}

void TurretCallAudit::after() const {
    if (!recorded_)
        return;
    try {
        Character* self = handleOf(operator_).getCharacter();
        if (!self || self->isDestroyed()) {
            ExclusiveLock lock(auditLock);
            window.operatorGone(operator_);
            return;
        }
        MountedTurret mounted;
        unsigned ordinal = 0;
        if (observe(self, self->rangedCombat ? self->rangedCombat->getGun() : 0, RESULT, mounted,
                ordinal))
            recordSnapshot(mounted, resultEvent_, callLabel_);
    } catch (...) {}
}

void recheckTurretAudit(Character* character, GunClass* gun) {
    if (!enabled)
        return;
    try {
        MountedTurret mounted;
        unsigned ordinal = 0;
        observe(character, gun, RESULT, mounted, ordinal);
    } catch (...) {}
}
} // namespace okvr_game
