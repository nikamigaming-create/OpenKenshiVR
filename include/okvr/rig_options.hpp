// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <tuple>

namespace okvr {
// Personal settings from the journal. World anchors, inventory and selections
// belong to a play session and are never written to the profile.
struct RigOptions {
    unsigned arms = 3; // One bit per bracer
    unsigned reach = 1, height = 1, reading = 1;
    unsigned snapDegrees = 30, vibration = 2, vignette = 0;

    bool operator==(const RigOptions& b) const {
        return std::tie(arms, reach, height, reading, snapDegrees, vibration, vignette)
            == std::tie(b.arms, b.reach, b.height, b.reading, b.snapDegrees, b.vibration, b.vignette);
    }

    bool operator!=(const RigOptions& b) const { return !(*this == b); }

    float bookWidthMeters() const { return reading == 0 ? .53f : reading == 2 ? .76f : .65f; }

    float pulse(float amplitude) const {
        if (!vibration || !std::isfinite(amplitude))
            return 0;
        return std::clamp(amplitude, 0.f, 1.f) * (vibration == 1 ? .4f : 1.f);
    }

    void cycleTurn() {
        snapDegrees = snapDegrees == 45 ? 0 : snapDegrees + 15;
    }
};

RigOptions readRigOptions(const std::wstring& path);
bool writeRigOptions(const std::wstring& path, const RigOptions& rig);
} // namespace okvr
