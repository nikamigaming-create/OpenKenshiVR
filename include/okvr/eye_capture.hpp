// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <d3d11.h>
#include <cstdint>
#include "game_bridge.h"
namespace okvr {
// Opt-in diagnostic readback, only after xrEndFrame accepted these pixels.
// The normal rendering path performs no readback.
void captureEyeImages(ID3D11DeviceContext* context,ID3D11Texture2D* eyes,
                      uint64_t frame,uint64_t submitted,const OkvrFrameInput& input,const OkvrGameState& game);
}
