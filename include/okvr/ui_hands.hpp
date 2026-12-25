// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ui_body.hpp"

namespace okvr {
// Physical button state. A trigger is the native left button, A or X the right.
enum UiButton : uint32_t { UseButton = 1, ContextButton = 2 };

inline bool triggerPulled(const OkvrHandInput& hand) {
    return hand.select || hand.trigger > .6f;
}

// What each controller does this frame, and which of it is newly done. An
// untracked zero is not a neutral sample, so each hand must be seen released
// before its next press counts.
class HandSignals {
public:
    struct Hand {
        bool gripUsable{}, aimUsable{}, squeezed{};
        uint32_t buttons{}, previousButtons{};

    private:
        friend class HandSignals;
        bool wasSqueezed{}, gripReady{};
        uint32_t buttonReady{};
    };

    Hand hands[2];
    bool enabled{}, wasEnabled{};
    bool journalPressed{}; // The left controller's upper face button

    void sample(const OkvrFrameInput& input);

    bool freshGrip(unsigned i) const {
        const Hand& h = hands[i];
        return enabled && wasEnabled && h.gripUsable && h.gripReady && h.squeezed && !h.wasSqueezed;
    }

private:
    bool journalReady_{};
};

// Where each hand was in the last pair of eyes. Reaching for an object is
// judged by that solved hand, moved along with the controller since.
class HandContacts {
public:
    // Drop samples which no longer belong to a tracked hand of this character.
    void expire(const OkvrGameState& game, const OkvrFrameInput& input, bool world);
    void publish(const OkvrGameState& game, const OkvrFrameInput& input);
    bool grip(const OkvrFrameInput& input, unsigned hand, Pose& grip) const;

private:
    struct Sample {
        uint64_t owner{}, frame{};
        Pose correction;
    } samples_[2];
};

// Between the thumb and fingers of a hand holding something.
inline Vec3 graspPoint(unsigned hand) {
    return {hand ? -.045f : .045f, .006f, -.12f};
}

// Places on the body where gear is kept.
enum class Pocket { None, Shoulder, Chest };
Pocket pocketAt(Pose head, Pose grip, unsigned hand);
} // namespace okvr
