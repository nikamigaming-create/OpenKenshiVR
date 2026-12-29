// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "rig_body.hpp"
#include "rig_math.hpp"
#include "rig_pose.hpp"

namespace okvr_game {
// Ties the headset's space to the character's head. Physical movement stays
// free; the native body only moves the anchor when it changes stance.
class RigAnchor {
public:
    RigAnchor();

    // Start over with the next body, once it has settled.
    void release();

    // A held stick must return to centre before it can turn again.
    void disarmTurn() { snapTurn_.reset(); }

    bool holds(const RigBody& body, const CameraLandmark& landmark) const;
    // False until the body has kept still long enough to be measured.
    // Somebody new looks the way they face, wherever the player's head points.
    // The same person with new clothes keeps the view they had.
    bool capture(const RigBody& body, const CameraLandmark& landmark, int posture,
        const Ogre::Vector3& trackedHead, const Ogre::Quaternion& trackedView, float units);
    void followPosture(
        const RigBody& body, const CameraLandmark& landmark, int posture, float units);
    void turn(float stick, bool enabled, const Ogre::Vector3& trackedHead, unsigned degrees);

    RigSpace trackingSpace(const RigBody& body, float units) const;

    bool anchored() const { return anchored_; }

    // The native eyes from the feet, in the character's axes.
    const Ogre::Vector3& head() const { return head_; }

    float eyeHeight() const { return eyeHeight_; }

private:
    bool settled(const RigBody& body, float height, float units, unsigned long long now);

    bool anchored_, usesAuthoredEyes_;
    // Moving to another squad changes a character's handle, not its body.
    const Character *character_, *settlingCharacter_;
    RigBodyIdentity body_, settlingBody_;
    float settlingHeight_;
    unsigned long long settledSince_;
    RigPostureAnchor posture_;
    SnapTurnLatch snapTurn_;
    Ogre::Vector3 head_, trackedReference_;
    Ogre::Quaternion heading_;
    float eyeHeight_;
};
} // namespace okvr_game
