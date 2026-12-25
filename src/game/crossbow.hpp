// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <kenshi/util/hand.h>
#include "tracking_space.hpp"
class Crossbow;

namespace okvr_game {
// Fires the held crossbow along the controller ray. The game keeps its own
// reload, ammunition and skill rules.
class CrossbowAim {
    hand shooter_; // Whose native ranged mode was started here.
    bool startedRangedMode_;
    ULONGLONG nextShot_;

public:
    CrossbowAim();
    void update(const OkvrFrameInput& input, const TrackingSpace& space, Character* self,
        Crossbow* bow, bool fire);
    void stop();
};

// True inside a shot the player fired, on the firing thread.
bool playerShotInProgress();
} // namespace okvr_game
