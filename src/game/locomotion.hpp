// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <kenshi/CharMovement.h>
#include <kenshi/util/hand.h>
#include "gameplay_input.hpp"
#include "tracking_space.hpp"

namespace okvr_game {
// Walks the selected character with the left stick and lets the body follow
// the player's gaze while standing, through native movement and collision.
class Locomotion {
    hand mover_;
    bool moving_, turning_, headingKnown_;
    MovementMode modeBefore_;
    Ogre::Quaternion heading_;

    bool walk(const OkvrFrameInput& input, const TrackingSpace& space, Character* self,
        const GameplayMoveIntent& intent);
    void turnBody(const OkvrFrameInput& input, const TrackingSpace& space, Character* self);

public:
    static bool initialize();

    Locomotion();
    void update(const OkvrFrameInput& input, const TrackingSpace& space, Character* self);
    void stop();

    void forgetHeading() { headingKnown_ = false; }
};
} // namespace okvr_game
