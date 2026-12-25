// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <kenshi/Character.h>
#include <kenshi/CharMovement.h>
#include <kenshi/CharStats.h>
#include <kenshi/Damages.h>
#include <kenshi/Globals.h>
#include <kenshi/combat/CombatClass.h>
#include "melee.hpp"
#include "gameplay_input.hpp"
#include "host.hpp"
#include "world_trace.hpp"

namespace okvr_game {
namespace {
const float EDGE_RADIUS_METERS = .045f;

Character* traceContact(
    Character* self, const Ogre::Vector3& start, const Ogre::Vector3& finish, float radius) {
    const Ogre::Vector3 motion = finish - start;
    if (!isFinite(start) || !isFinite(finish) || motion.squaredLength() < .000001f)
        return 0;
    physHit hit(false, true, start.y);
    if (!traceSphere(start, motion, radius, hit))
        return 0;
    Character* target = hit.hitObject.getCharacter();
    if (!target || target == self || target->isDestroyed() || target->isDead())
        return 0;
    return target;
}

CombatTechniqueData* chooseTechnique(Character* self, CharStats* stats, Character* target) {
    CombatClass* combat = self->getCombatClass();
    CombatTechniqueData* current = combat ? combat->getCurrentTechnique() : 0;
    if (current)
        return current;
    return stats->chooseAttack((target->getPosition() - self->getPosition()).length(),
        stats->getCurrentWeaponLength(), 0, target->getMovementSpeed() < .1f);
}

CutDirection cutDirection(Character* self, const Ogre::Vector3& motion) {
    const Ogre::Vector3 local = self->getOrientation().Inverse() * motion;
    if (std::abs(local.y) > std::abs(local.x))
        return local.y > 0 ? CUT_UPWARDS : CUT_DOWNWARD;
    return local.x > 0 ? CUT_RIGHT : CUT_LEFT;
}

ULONGLONG recoveryMs(float deadTime) {
    const float seconds = _finite(deadTime) ? deadTime : .4f;
    return ULONGLONG(std::max(.15f, std::min(2.f, seconds)) * 1000);
}
} // namespace

MeleeSwing::MeleeSwing() : tracked_(false), previousTime_(0), nextStrike_(0) {}

void MeleeSwing::update(const OkvrFrameInput& input, const StrikingEdge& edge, Character* self) {
    const float seconds = previousTime_ && input.predictedTime > previousTime_
        ? float(input.predictedTime - previousTime_) * 1e-9f
        : 0;
    if (tracked_ && GetTickCount64() >= nextStrike_) {
        // Rebase the old hand geometry into the current tracking origin.
        // Walking or snap turning with a motionless controller is not a swing.
        float start[3], end[3];
        if (!gameplayRebasePoint(
                previous_.start.ptr(), previousRoom_, input.worldTrackingOrigin, start)
            || !gameplayRebasePoint(
                previous_.end.ptr(), previousRoom_, input.worldTrackingOrigin, end)) {
            interrupt();
            return;
        }
        const StrikingEdge from = {toVector(start), toVector(end), edge.isBlade};
        const float displacement =
            std::max((edge.start - from.start).length(), (edge.end - from.end).length())
            / input.unitsPerMeter;
        if (gameplaySwingEligible(displacement, seconds))
            sweep(self, from, edge, input.unitsPerMeter);
    }
    previous_ = edge;
    previousRoom_ = input.worldTrackingOrigin;
    previousTime_ = input.predictedTime;
    tracked_ = true;
}

void MeleeSwing::sweep(
    Character* self, const StrikingEdge& from, const StrikingEdge& to, float units) {
    const Ogre::Vector3 oldEdge = from.end - from.start, newEdge = to.end - to.start;
    const unsigned samples =
        to.isBlade ? gameplaySweepSamples(std::max(oldEdge.length(), newEdge.length()) / units) : 1;
    for (unsigned i = 0; i < samples; ++i) {
        const float along = samples > 1 ? float(i) / float(samples - 1) : 0;
        if (strike(self, from.start + oldEdge * along, to.start + newEdge * along, units))
            return;
    }
}

bool MeleeSwing::strike(
    Character* self, const Ogre::Vector3& from, const Ogre::Vector3& to, float units) {
    Character* target = traceContact(self, from, to, EDGE_RADIUS_METERS * units);
    CharStats* stats = target ? self->getStats() : 0;
    CombatTechniqueData* technique = stats ? chooseTechnique(self, stats, target) : 0;
    if (!technique)
        return false;
    // Stats, the equipped item, victim anatomy, armor and native hit reactions
    // remain authoritative. Controller speed is an arming gate, not a damage multiplier.
    Damages damage = stats->getTotalAttackDamageFor(target);
    const HitMaterialType hit =
        target->hitByMeleeAttack(cutDirection(self, to - from), damage, self, technique, 0);
    if (hit == HIT_MISSED)
        return false;
    const auto outcome = hit == HIT_SWORD ? CharStats::ATTACK_WAS_BLOCKED : CharStats::ATTACK_HIT;
    stats->xpMelee(outcome, target, damage);
    const ULONGLONG recovery = recoveryMs(stats->calculateDeadTime(outcome));
    nextStrike_ = GetTickCount64() + recovery;
    pulseRightHand(.65f, .035f);
    note("VR melee contact accepted by native damage path");
    return true;
}
} // namespace okvr_game
