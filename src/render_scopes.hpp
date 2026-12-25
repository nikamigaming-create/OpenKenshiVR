// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
#include "okvr/stereo_renderer.hpp"
#include <vector>

namespace okvr {
// Follows the game through its nested compositor passes, to know how the
// next draw becomes stereo.
class RenderScopes {
public:
    // Set while the workspace of the player's camera is being rendered.
    bool mainWorkspace = false;

    void clear() { passes_.clear(); }

    StereoPass current() const { return passes_.empty() ? StereoPass::Shared : passes_.back(); }

    StereoPass enter(const OkvrRenderScope& scope);
    StereoPass leave();
    // A vertex program bound within the current scope.
    StereoPass bound(const OkvrRenderScope& scope) const;

private:
    StereoPass classify(const OkvrRenderScope& scope) const;

    std::vector<StereoPass> passes_;
};
} // namespace okvr
