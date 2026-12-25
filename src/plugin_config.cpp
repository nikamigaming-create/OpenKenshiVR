// SPDX-License-Identifier: GPL-3.0-or-later
#include "plugin_config.hpp"
#include <windows.h>
#include <cmath>
#include <cstdlib>

namespace okvr {
namespace {
struct Range {
    float low, high;
};

// Anything malformed or out of range keeps the fallback.
float number(
    const std::string& ini, const char* section, const char* key, float fallback, Range allowed) {
    char text[32]{};
    GetPrivateProfileStringA(section, key, "", text, sizeof(text), ini.c_str());
    char* end = nullptr;
    const float value = std::strtof(text, &end);
    const bool valid = end != text && *end == 0 && std::isfinite(value) && value >= allowed.low
        && value <= allowed.high;
    return valid ? value : fallback;
}

bool flag(const std::string& ini, const char* section, const char* key, bool fallback) {
    return GetPrivateProfileIntA(section, key, fallback, ini.c_str()) != 0;
}
} // namespace

PluginConfig readConfig(const std::string& ini) {
    constexpr float degree = .01745329252f;
    constexpr Range eyeSide{640, 8192};
    PluginConfig c;
    c.enabled = flag(ini, "observer", "enabled", c.enabled);
    c.stereo = flag(ini, "renderer", "experimental_stereo", c.stereo);
    c.cascadeShadows = flag(ini, "renderer", "cascade_shadows", c.cascadeShadows);
    c.unitsPerMeter = number(ini, "renderer", "units_per_meter", c.unitsPerMeter, {.01f, 1000});
    c.eyeScale = number(ini, "renderer", "eye_scale", c.eyeScale, {0, 2});
    c.eyeMegapixels = number(ini, "renderer", "eye_megapixels", c.eyeMegapixels, {.4f, 16});
    c.exactEye = {unsigned(number(ini, "renderer", "eye_width", 0, eyeSide)),
        unsigned(number(ini, "renderer", "eye_height", 0, eyeSide))};
    c.gripPitch = number(ini, "hands", "grip_pitch", 0, {-90, 90}) * degree;
    c.gearVolume = number(ini, "sound", "gear_volume", c.gearVolume, {0, 1});
    return c;
}
} // namespace okvr
