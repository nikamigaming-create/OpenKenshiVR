// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
class Character;
class GunClass;
class RangedCombatClass;
class RootObject;

namespace Ogre {
class Vector3;
}

// Passive evidence of how the game itself aims, reloads and fires a mounted
// turret, for one bounded window. It changes nothing. Set OKVR_TURRET_AUDIT=1.
namespace okvr_game {
bool initializeTurretAudit(); // False only when the audit was asked for and cannot run.

// Records a native call from both sides. Only the operator's identity is kept
// while the call runs; the game may destroy any object in the meantime.
class TurretCallAudit {
    OkvrObjectKey operator_;
    const char* resultEvent_;
    char callLabel_[64];
    bool recorded_;

    void begin(
        Character* character, unsigned ordinal, const char* labelFormat, const char* resultEvent);

public:
    TurretCallAudit();
    void beforeRangedUpdate(RangedCombatClass* ranged);
    void beforeRangedMtUpdate(RangedCombatClass* ranged);
    void beforeShot(GunClass* gun, Character* shooter, RootObject* target, unsigned stat,
        const Ogre::Vector3& aim);
    void after() const;
};

// Counts nested native updates, so a record can name the update it came from.
class TurretRangedUpdateScope {
public:
    TurretRangedUpdateScope();
    ~TurretRangedUpdateScope();
};

// Closes the window if this character no longer operates the audited turret.
void recheckTurretAudit(Character* character, GunClass* gun);
} // namespace okvr_game
