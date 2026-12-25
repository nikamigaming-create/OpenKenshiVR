// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "game_bridge.h"
#include "ui_interaction.hpp"

// The player's own arms as the game last solved them, in tracking space.
namespace okvr {
inline float length(Vec3 v) {
    return std::sqrt(gearDot(v, v));
}

inline Pose uiPose(const OkvrPose& p) {
    return {{p.position[0], p.position[1], p.position[2]},
        {p.orientation[0], p.orientation[1], p.orientation[2], p.orientation[3]}};
}

inline Pose relativePose(Pose origin, Pose world, float scale = 1) {
    const auto q = conjugate(origin.orientation);
    return {
        rotate(q, world.position - origin.position) * (1 / scale), multiply(q, world.orientation)};
}

// The head's place and heading, without its pitch or roll.
Pose levelHead(Pose head);

// The controller grip carried by the hand the player sees. False unless game
// and input describe the same frame.
bool uiWristRenderGrip(
    const OkvrGameState& game, const OkvrFrameInput& input, unsigned hand, Pose& grip);

UiArms uiArms(const OkvrGameState& game, const OkvrFrameInput& input);

// The bracer lies on the inside of the solved forearm, over whatever is worn
// there. Local +X runs along the arm, and +Z out of it.
constexpr float bracerHalf = .19f; // Of its width
bool bracerPose(
    const OkvrGameState& game, const OkvrFrameInput& input, unsigned side, UiSurface& surface);

// It swings out on its long edge, from zero, put away, to one.
Pose foldedBracer(Pose open, float width, float unfolded);

// Whether a bracer is held where it can be read. An already open one is let go later.
bool wristInView(Pose head, Pose panel, bool open);
} // namespace okvr
