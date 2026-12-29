// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "game/gameplay_input.hpp"
#include "okvr/ui_body.hpp"

namespace okvr {
// Follow deliberate stick travel, never a lean or a head turn. Use the same
// dead zone and tracking checks as native movement and ease out more slowly.
class MotionVignette {
    float opacity_{};
    int64_t time_{};

public:
    float opacity() const { return opacity_; }

    void update(const OkvrFrameInput& input, const OkvrGameState& game, unsigned setting) {
        const auto& left = input.hands[0];
        const double delta = (double(input.predictedTime) - double(time_)) * 1.e-9;
        time_ = input.predictedTime;
        if (!setting || !input.active || !input.focused || !game.inGame || game.loading
            || !game.trackingOriginValid || !game.characterCanAct || input.frameId != game.frameId
            || !okvr_game::gameplayHandTracked(left) || !uiPoseValid(uiPose(input.head))
            || delta <= 0 || delta > .25) {
            opacity_ = 0;
            return;
        }
        okvr_game::GameplayMoveIntent move;
        const bool walking = !okvr_game::gameplayActionsBlocked(game, input, false)
            && okvr_game::gameplayMoveIntent(input.head, left.stickX, left.stickY, move);
        const float goal = walking ? std::sqrt(move.amount) * (setting == 1 ? .52f : .96f) : 0.f;
        const float rate = goal > opacity_ ? 13.f : 7.f;
        opacity_ += (goal - opacity_) * (1 - std::exp(-rate * std::min(.05f, float(delta))));
        if (std::abs(opacity_ - goal) < .002f)
            opacity_ = goal;
    }
};
} // namespace okvr
