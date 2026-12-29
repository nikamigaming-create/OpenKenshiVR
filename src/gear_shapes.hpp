// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/gear_mesh.hpp"

namespace okvr::gear {
// Built-in shapes, worn while the modelled gear is missing.
Mesh buildBracer();
Mesh buildBand();
Mesh buildBook();
Mesh buildSlate();
Mesh buildPeg(float height); // A piece on the map, standing at the origin
} // namespace okvr::gear
