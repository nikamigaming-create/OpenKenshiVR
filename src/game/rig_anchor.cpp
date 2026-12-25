// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cmath>
#include <kenshi/Character.h>
#include "rig_anchor.hpp"
#include "host.hpp"

namespace okvr_game {
namespace {
const float snapAngle = .5235987756f; // 30 degrees
const unsigned long long settleTime = 500;
} // namespace

RigAnchor::RigAnchor()
    : anchored_(false), usesAuthoredEyes_(false), character_(0), settlingCharacter_(0),
      settlingHeight_(0), settledSince_(0), head_(Ogre::Vector3::ZERO),
      trackedReference_(Ogre::Vector3::ZERO), eyeHeight_(0) {}

void RigAnchor::release() {
    anchored_ = false;
    snapTurn_.reset();
}

bool RigAnchor::holds(const RigBody& body, const CameraLandmark& landmark) const {
    return anchored_ && character_ == body.character
        && body_.matches(body.appearance, body.entity, body.skeleton)
        && usesAuthoredEyes_ == landmark.authoredEyes;
}

// Appearance proportions and placement settle after the entity first
// exists. Anchoring that first pose put the camera a metre too low.
bool RigAnchor::settled(const RigBody& body, float height, float units, unsigned long long now) {
    if (!settlingBody_.matches(body.appearance, body.entity, body.skeleton)
        || settlingCharacter_ != body.character
        || std::abs(height - settlingHeight_) > units * .01f) {
        settlingBody_.assign(body.appearance, body.entity, body.skeleton);
        settlingCharacter_ = body.character;
        settlingHeight_ = height;
        settledSince_ = now;
    }
    return now - settledSince_ >= settleTime;
}

bool RigAnchor::capture(const RigBody& body, const CameraLandmark& landmark, int posture,
    const Ogre::Vector3& trackedHead, const Ogre::Quaternion& trackedView, float units) {
    const Ogre::Vector3 head = body.world * landmark.position - body.feet;
    const unsigned long long now = GetTickCount64();
    if (!isFinite(head) || head.y < units * .3f || head.y > units * 4.f
        || !settled(body, head.y, units, now))
        return false;
    if (!anchored_ || character_ != body.character) {
        trackedReference_ = trackedHead;
        heading_ = headingTowards(body.facing, trackedView);
    }
    character_ = body.character;
    body_.assign(body.appearance, body.entity, body.skeleton);
    usesAuthoredEyes_ = landmark.authoredEyes;
    posture_.capture(posture, body.facing.Inverse() * head, now);
    anchored_ = true;
    return true;
}

void RigAnchor::followPosture(
    const RigBody& body, const CameraLandmark& landmark, int posture, float units) {
    const unsigned long long now = GetTickCount64();
    if (posture_.sample(posture, body.fromFeet(landmark.position), units, now)) {
        const Ogre::Vector3 target = posture_.target() / units;
        noteFormat("Native rig posture anchor: stealth=%d head-from-feet-local=%.5f,%.5f,%.5f "
                   "measured-window=500ms blend=300ms XR-reference-preserved=1",
            posture, target.x, target.y, target.z);
    }
    head_ = posture_.value(now);
    eyeHeight_ = (body.facing * head_).y;
}

void RigAnchor::turn(float stick, bool enabled, const Ogre::Vector3& trackedHead) {
    const int direction = snapTurn_.update(stick, enabled);
    if (direction)
        turnTrackingOrigin(
            heading_, trackedReference_, trackedHead, direction > 0 ? -snapAngle : snapAngle);
}

RigSpace RigAnchor::trackingSpace(const RigBody& body, float units) const {
    const RigSpace space = {
        headTrackingOrigin(body.feet, body.facing, head_, heading_, trackedReference_, units),
        heading_, units};
    return space;
}
} // namespace okvr_game
