// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "stereo_renderer.hpp"

namespace okvr {
// MinHook must already be initialized. All device hooks capture shader code;
// draw/resource redirection is restricted to the selected immediate context.
void installD3D11Hooks(ID3D11Device* probeDevice);
void stopD3D11Hooks() noexcept;
void selectStereoRenderer(ID3D11DeviceContext* context, StereoRenderer* renderer);
void beginStereoHooks(StereoPass pass = StereoPass::Shared);
void setStereoPass(StereoPass pass);
void endStereoHooks() noexcept;
bool stereoHooksFailed();
const char* stereoHooksFailure();
} // namespace okvr
