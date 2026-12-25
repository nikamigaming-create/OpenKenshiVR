// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"

namespace okvr_game {
struct ReplacedWindows;

// UI thread only. Read the words of a live conversation or order list, and
// the native top-level windows that show them. False leaves those windows
// alone, so anything that cannot be read in full still appears unchanged.
bool snapshotSlate(OkvrSlateState& out, ReplacedWindows& windows);
// Run the handler the game itself bound to this line.
bool chooseSlateLine(const OkvrSlateState& seen, unsigned line);
} // namespace okvr_game
