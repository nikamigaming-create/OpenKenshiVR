// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/ui_hands.hpp"

namespace okvr {
void HandSignals::sample(const OkvrFrameInput& input) {
    wasEnabled = enabled;
    enabled = input.active && input.focused;
    for (unsigned i = 0; i < 2; ++i) {
        const auto& source = input.hands[i];
        Hand& hand = hands[i];
        hand.wasSqueezed = hand.squeezed;
        hand.previousButtons = hand.buttons;
        hand.gripUsable = source.tracked && uiPoseValid(uiPose(source.grip)) && source.squeeze >= 0
            && source.squeeze <= 1;
        hand.aimUsable = source.aimTracked && uiPoseValid(uiPose(source.aim));
        hand.squeezed = source.squeeze > .65f;
        if (!enabled || !hand.gripUsable)
            hand.gripReady = false;
        else if (!hand.squeezed)
            hand.gripReady = true;
        const uint32_t physical =
            (triggerPulled(source) ? UseButton : 0u) | (source.primary ? ContextButton : 0u);
        if (!enabled || !hand.aimUsable)
            hand.buttonReady = 0;
        else {
            hand.buttonReady |= ~physical & (UseButton | ContextButton);
            if (!(source.trigger >= 0 && source.trigger <= 1))
                hand.buttonReady &= ~uint32_t(UseButton);
        }
        hand.buttons = physical & hand.buttonReady;
    }
    const auto& left = input.hands[0];
    const bool usable = enabled && left.tracked;
    journalPressed = usable && left.secondary && journalReady_;
    journalReady_ = usable && !left.secondary;
}

void HandContacts::expire(const OkvrGameState& game, const OkvrFrameInput& input, bool world) {
    for (unsigned hand = 0; hand < 2; ++hand)
        if (!world || !input.active || !input.focused || !input.hands[hand].tracked
            || samples_[hand].owner != game.characterId)
            samples_[hand] = {};
}

void HandContacts::publish(const OkvrGameState& game, const OkvrFrameInput& input) {
    for (unsigned hand = 0; hand < 2; ++hand) {
        Pose grip;
        samples_[hand] = {};
        // Keep the reach clamp and controller calibration of the hand
        // actually seen in the last submitted pair of eyes.
        if (input.active && input.focused && uiWristRenderGrip(game, input, hand, grip))
            samples_[hand] = {game.characterId, input.frameId,
                relativePose(uiPose(input.hands[hand].grip), grip)};
    }
}

bool HandContacts::grip(const OkvrFrameInput& input, unsigned hand, Pose& grip) const {
    const Sample& sample = samples_[hand];
    if (!sample.frame || input.frameId < sample.frame || input.frameId - sample.frame > 1
        || !input.hands[hand].tracked)
        return false;
    grip = compose(uiPose(input.hands[hand].grip), sample.correction);
    return uiPoseValid(grip);
}

Pocket pocketAt(Pose head, Pose grip, unsigned hand) {
    const Vec3 palm = relativePose(levelHead(head), compose(grip, {palmPoint(hand), {}})).position;
    const float outward = palm.x * (hand ? 1.f : -1.f);
    if (outward > .115f && outward < .45f && palm.y > -.35f && palm.y < .07f && palm.z > -.09f
        && palm.z < .27f)
        return Pocket::Shoulder;
    if (std::abs(palm.x) < .175f && palm.y > -.49f && palm.y < -.19f && palm.z > -.24f
        && palm.z < -.09f)
        return Pocket::Chest;
    return Pocket::None;
}
} // namespace okvr
