// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>

namespace okvr_game {
// True when the variable holds exactly this one character.
inline bool environmentIs(const char* name, char value) {
    char text[8] = {};
    return GetEnvironmentVariableA(name, text, sizeof(text)) == 1 && text[0] == value;
}
} // namespace okvr_game
