// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <core/Functions.h>
#include "host.hpp"

namespace okvr_game {
// A hook stays installed for the life of the process, so a restarted adapter
// keeps the ones it has. original is zero until the hook is in place.
template <class Function>
bool hookOnce(intptr_t address, Function* detour, Function** original) {
    return *original
        || KenshiLib::AddHook(address, reinterpret_cast<void*>(detour), original)
        == KenshiLib::SUCCESS;
}

template <class Function>
bool hookExport(HMODULE module, const char* symbol, Function* detour, Function** original) {
    if (*original)
        return true;
    FARPROC address = module ? GetProcAddress(module, symbol) : 0;
    if (!address) {
        note(symbol);
        return false;
    }
    return hookOnce(reinterpret_cast<intptr_t>(address), detour, original);
}
} // namespace okvr_game
