// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cmath>
#include <kenshi/Character.h>
#include <kenshi/CharMovement.h>
#include <kenshi/Globals.h>
#include <kenshi/GameWorld.h>
#include <kenshi/HavokCharacter.h>
#include "locomotion.hpp"
#include "gameplay_input.hpp"
#include "host.hpp"
#include "hook.hpp"

// KenshiLib names Havok's four-lane number without describing it.
class hkSimdFloat32 {
public:
    hkVector4f lanes;
};

namespace okvr_game {
namespace {
bool stickIntent(const OkvrFrameInput& input, GameplayMoveIntent& intent) {
    const OkvrHandInput& left = input.hands[0];
    return left.tracked && poseValid(left.grip)
        && gameplayMoveIntent(input.head, left.stickX, left.stickY, intent);
}

void noteStart(CharMovement* movement, const GameplayMoveScale& scale, float unitsPerMeter,
    float stickAmount, bool sprint) {
    noteFormat("VR locomotion started through native collision movement: "
               "maximum_speed=%.6g native_desired_speed=%.6g desired_speed=%.6g "
               "direction_gain=%.6g frame_speed_multiplier=%.6g units_per_meter=%.6g "
               "stick_amount=%.6g sprint=%u",
        movement->maxSpeed, movement->desiredSpeed, scale.expectedSpeed, scale.gain,
        ou ? ou->getFrameSpeedMultiplier() : 0.f, unitsPerMeter, stickAmount, unsigned(sprint));
}

bool mayFaceGaze(Character* self, CharMovement* movement) {
    return gameplayIdleFaceAllowed(movement->isIdle(), self->isInCombatMode(true, true),
        movement->movementMode == MOVE_NORMAL,
        movement->animationOverride || movement->isTrackingAnimationMode(),
        self->inSomething != IN_NOTHING, self->isBeingCarried());
}

int (*avoidanceOriginal)(HavokCharacter*, hkVector4f&, hkSimdFloat32&) = 0;
// The body the player stands in. Written by the UI thread, compared by
// Kenshi's movement workers and never followed.
HavokCharacter* volatile standing = 0;

// Kenshi clears a path through a crowd by sliding people apart, whoever they
// are. Moving the player's eyes without their legs is sickening, so someone
// else has to step round.
int avoidanceHook(HavokCharacter* self, hkVector4f& push, hkSimdFloat32& overlap) {
    const int pushed = avoidanceOriginal(self, push, overlap);
    if (!pushed || self != standing || self->characterState == HavokCharacter::FOLLOWING_PATH)
        return pushed;
    memset(&push, 0, sizeof(push));
    memset(&overlap, 0, sizeof(overlap));
    return 0;
}

HavokCharacter* walkerOf(Character* self) {
    return self->getMovement() ? self->getMovement()->havokCharacter : 0;
}
} // namespace

bool Locomotion::initialize() {
    return hookOnce(KenshiLib::GetRealAddress(&HavokCharacter::calculateAvoidanceVector),
        avoidanceHook, &avoidanceOriginal);
}

Locomotion::Locomotion()
    : moving_(false), turning_(false), headingKnown_(false), modeBefore_(MOVE_NORMAL),
      heading_(Ogre::Quaternion::IDENTITY) {}

void Locomotion::update(const OkvrFrameInput& input, const TrackingSpace& space, Character* self) {
    GameplayMoveIntent intent;
    if (!stickIntent(input, intent) || !self->getMovement()) {
        stop();
        turnBody(input, space, self);
    } else if (!walk(input, space, self, intent))
        stop();
    standing = moving_ ? 0 : walkerOf(self);
    heading_ = space.rotation;
    headingKnown_ = true;
}

bool Locomotion::walk(const OkvrFrameInput& input, const TrackingSpace& space, Character* self,
    const GameplayMoveIntent& intent) {
    Ogre::Vector3 direction = space.rotation * Ogre::Vector3(intent.x, 0, intent.z);
    direction.y = 0;
    if (!(direction.normalise() > .001f))
        return false;
    CharMovement* movement = self->getMovement();
    const bool sprint = input.hands[0].stickClick != 0;
    // Someone who was following keeps the crawl they came to rest with.
    if (!(movement->desiredSpeed >= movement->walkSpeed))
        movement->setDesiredSpeed(JOG);
    GameplayMoveScale scale;
    if (!gameplayMoveScale(
            movement->desiredSpeed, movement->maxSpeed, intent.amount, sprint, scale))
        return false;
    if (!moving_) {
        mover_ = self->getHandle();
        modeBefore_ = movement->movementMode;
    }
    // Native updateVelocity applies desired speed itself. Supplying
    // velocity here multiplies speed twice and hits the travel cap.
    movement->setDirectMovement(direction * scale.gain, scale.travelSquared);
    if (!moving_)
        noteStart(movement, scale, space.unitsPerMeter, intent.amount, sprint);
    moving_ = true;
    return true;
}

// Snap turns move the whole space. Turning on real feet only moves the head,
// so compare the body with where the player looks and let it follow once the
// neck would be strained, as a person standing would.
void Locomotion::turnBody(
    const OkvrFrameInput& input, const TrackingSpace& space, Character* self) {
    const bool snapTurned = headingKnown_ && std::abs(space.rotation.Dot(heading_)) < .999f;
    Ogre::Vector3 gaze = space.worldRotation(input.head) * Ogre::Vector3::NEGATIVE_UNIT_Z;
    gaze.y = 0;
    Ogre::Vector3 chest = self->getOrientation() * Ogre::Vector3::UNIT_Z;
    chest.y = 0;
    const bool level = gaze.normalise() > .35f && chest.normalise() > .5f;
    turning_ = level && gameplayBodyTurn(gaze.dotProduct(chest), turning_);
    CharMovement* movement = snapTurned || turning_ ? self->getMovement() : 0;
    if (!movement || !mayFaceGaze(self, movement))
        return;
    Ogre::Vector3 forward = level ? gaze : space.rotation * Ogre::Vector3::NEGATIVE_UNIT_Z;
    forward.y = 0;
    if (forward.normalise() > .001f)
        movement->faceDirection(forward);
}

void Locomotion::stop() {
    if (!moving_)
        return;
    Character* character = mover_.getCharacter();
    CharMovement* movement = character && !character->isDestroyed() ? character->getMovement() : 0;
    if (movement && movement->movementMode == MOVE_DIRECTION) {
        movement->setDirectMovement(Ogre::Vector3::ZERO, 0);
        movement->setMovementMode(modeBefore_);
    }
    note("VR locomotion stopped; native movement mode restored");
    moving_ = false;
}
} // namespace okvr_game
