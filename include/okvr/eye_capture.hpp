// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <d3d11.h>
#include <cstdint>
#include "game_bridge.h"

namespace okvr {
struct UiSurface;
// Opt-in diagnostic readback, only after xrEndFrame accepted these pixels.
// The normal rendering path performs no readback.
// Optional surfaces are the valid, texture-ready panels composited into this
// exact image, in color-pass order; they never come from a preceding frame.
void captureEyeImages(ID3D11DeviceContext* context, ID3D11Texture2D* eyes, uint64_t frame,
    uint64_t submitted, const OkvrFrameInput& input, const OkvrGameState& game,
    const UiSurface* renderedSurfaces = nullptr, unsigned renderedSurfaceCount = 0,
    bool gearDepth = false, float vignette = 0) noexcept;
// Opt-in recorder: every submitted left eye, through a local pipe that a
// development script owns.
void streamEyeImages(ID3D11DeviceContext* context, ID3D11Texture2D* eyes, uint64_t frame) noexcept;
} // namespace okvr
