// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
#include "okvr/ui_interaction.hpp"
#include <string>

namespace okvr {
// Everything known about one submitted frame besides its pixels.
struct CapturedFrame {
    uint64_t frame, submitted;
    unsigned width, height;
    const OkvrFrameInput& input;
    const OkvrGameState& game;
    const UiSurface* surfaces;
    unsigned surfaceCount;
    bool gearDepth;
    float vignette{};
};

// Why this frame cannot be recorded truthfully, or null.
const char* captureProblem(const CapturedFrame& captured);
std::string captureJson(const CapturedFrame& captured);
} // namespace okvr
