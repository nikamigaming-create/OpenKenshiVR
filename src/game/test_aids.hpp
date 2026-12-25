// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "tracking_space.hpp"
class Character;

namespace okvr_game {
// Disposable runs only (OKVR_TEST_SAVE): lets a recording script change the
// speed of time, tells it who stands where, and arranges meetings.
void runTestAids(
    const OkvrFrameInput& input, const TrackingSpace& space, Character* self, bool operatesTurret);
} // namespace okvr_game
