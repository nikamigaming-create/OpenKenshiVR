// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// What the module that loaded this adapter does for it. Any thread may call.
namespace okvr_game {
void note(const char* message);
void noteFormat(const char* format, ...); // Cut off after 767 characters.
void pulseRightHand(float amplitude, float seconds);
} // namespace okvr_game
