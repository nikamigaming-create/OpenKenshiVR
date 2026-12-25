// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "plugin_config.hpp"

namespace okvr {
// The game sizes every render target from its window's client area. Tells the
// D3D11 module that this area is one eye, so the window on the desktop can
// stay a small mirror.
void chooseEyeResolution(const PluginConfig& config);
} // namespace okvr
