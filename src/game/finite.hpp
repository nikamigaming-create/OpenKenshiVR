// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cmath>
#include <limits>
#include "okvr/game_bridge.h"

namespace okvr_game {
inline bool finiteFloat(float value) {
    return value == value && value <= std::numeric_limits<float>::max()
        && value >= -std::numeric_limits<float>::max();
}

// Finite, and turned by a unit quaternion.
inline bool poseValid(const OkvrPose& pose) {
    for (unsigned i = 0; i < 3; ++i)
        if (!finiteFloat(pose.position[i]))
            return false;
    float norm = 0;
    for (unsigned i = 0; i < 4; ++i) {
        if (!finiteFloat(pose.orientation[i]) || std::abs(pose.orientation[i]) > 1.001f)
            return false;
        norm += pose.orientation[i] * pose.orientation[i];
    }
    return norm > .9f && norm < 1.1f;
}
} // namespace okvr_game
