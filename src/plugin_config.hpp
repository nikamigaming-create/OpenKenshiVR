// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/eye_size.hpp"
#include <string>

namespace okvr {
// OpenKenshiVR.ini, beside the plugin.
struct PluginConfig {
    bool enabled = true, stereo = false, cascadeShadows = true;
    float unitsPerMeter = 8.55f;
    float gripPitch = 0;    // radians
    float gearVolume = .6f; // of the sounds which VR gear makes

    // Zero follows the size of the desktop window.
    float eyeScale = 1;
    float eyeMegapixels = 2.6f;
    // Replaces the headset's own wish when both sides are given.
    EyeSize exactEye;
};

PluginConfig readConfig(const std::string& ini);
} // namespace okvr
