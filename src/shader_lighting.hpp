// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "shader_listing.hpp"

// Changes to the game's deferred passes, which rebuild positions from depth.
namespace okvr {
// The native lighting pass rejects normalized radial depths below 1e-5
// (14 cm at the owned game's far plane). VR's near plane is closer. Changes
// only that verified subtract/compare/discard sequence: zero is the cleared
// background; every positive geometry depth needs lighting.
void lightNearSurfaces(std::vector<std::string>& code);

enum class DeferredPass { Lighting, AtmosphereFog };

// Temporaries which reconstructRadialDepth uses.
constexpr unsigned reconstructionTemps = 7;

// Native geometry stores distance from the center camera. Reconstructs the
// intersection of that sphere with the actual eye ray; simply multiplying an
// eye ray by center distance shifts shadows at close range. The eye operand
// is nonzero for the right eye.
void reconstructRadialDepth(std::vector<std::string>& code, ID3D11ShaderReflection* shader,
    DeferredPass pass, unsigned firstTemp, const std::string& eye);
} // namespace okvr
