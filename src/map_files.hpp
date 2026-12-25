// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/map_sheet.hpp"

// The game's own files, read from the folder it runs in.
namespace okvr {
// Heights from 0 to 1 over a square of points, by rows from the north west.
// Empty when the terrain cannot be read.
std::vector<float> readHeights(const MapView& view, int side);

// The painted map of the same square. Empty when it cannot be read.
std::vector<uint32_t> readPainting(const MapView& view, int side);
} // namespace okvr
