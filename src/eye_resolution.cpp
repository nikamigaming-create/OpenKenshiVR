// SPDX-License-Identifier: GPL-3.0-or-later
#include "eye_resolution.hpp"
#include "okvr/log.hpp"
#include "okvr/xr_host.hpp"
#include <windows.h>
#include <cstring>

namespace okvr {
namespace {
using ClientRect = BOOL(WINAPI*)(HWND, LPRECT);
ClientRect nativeClientRect = GetClientRect;
EyeSize eyeSize;

BOOL WINAPI eyeClientRect(HWND window, LPRECT rect) {
    // Hidden probe windows and child controls keep their own size.
    constexpr LONG smallestMainWindow = 64;
    const BOOL result = nativeClientRect(window, rect);
    if (result && rect && eyeSize.width && rect->right >= smallestMainWindow
        && rect->bottom >= smallestMainWindow && !GetParent(window))
        *rect = {0, 0, LONG(eyeSize.width), LONG(eyeSize.height)};
    return result;
}

// The address through which a loaded module calls an imported function.
ULONGLONG* findImport(HMODULE image, const char* library, const char* name) {
    const auto base = reinterpret_cast<uint8_t*>(image);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!directory.VirtualAddress)
        return nullptr;
    auto* entry = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + directory.VirtualAddress);
    for (; entry->Name; ++entry) {
        if (_stricmp(reinterpret_cast<const char*>(base + entry->Name), library)
            || !entry->OriginalFirstThunk)
            continue;
        auto* names = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + entry->OriginalFirstThunk);
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA*>(base + entry->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal))
                continue;
            const auto* item =
                reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (!std::strcmp(item->Name, name))
                return &slots->u1.Function;
        }
    }
    return nullptr;
}

bool redirectClientRect(HMODULE renderer) {
    auto* slot = findImport(renderer, "USER32.dll", "GetClientRect");
    DWORD protection = 0;
    if (!slot || !VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protection))
        return false;
    nativeClientRect = reinterpret_cast<ClientRect>(*slot);
    *slot = reinterpret_cast<ULONGLONG>(eyeClientRect);
    VirtualProtect(slot, sizeof(*slot), protection, &protection);
    return true;
}

EyeSize sizeFor(const PluginConfig& config, EyeSize wish, EyeSize limit) {
    // An exact size replaces the headset's wish, never its limits.
    constexpr float unlimitedMegapixels = 70;
    if (config.exactEye.width && config.exactEye.height)
        return chooseEyeSize(config.exactEye, limit, 1, unlimitedMegapixels);
    return chooseEyeSize(wish, limit, config.eyeScale, config.eyeMegapixels);
}
} // namespace

void chooseEyeResolution(const PluginConfig& config) {
    if (!config.eyeScale)
        return log("Eye resolution: following the desktop window (eye_scale=0)");
    EyeSize wish, limit;
    if (!XrHost::recommendedSize(wish.width, wish.height, limit.width, limit.height))
        return log("Eye resolution: no headset yet; following the desktop window");
    const auto size = sizeFor(config, wish, limit);
    const HMODULE renderer = GetModuleHandleW(L"RenderSystem_Direct3D11_x64.dll");
    if (!size.width || !renderer || !redirectClientRect(renderer))
        return log("Eye resolution: cannot size the game's targets (renderer loaded=%u)",
            unsigned(renderer != nullptr));
    eyeSize = size;
    log("Eye resolution: %ux%u per eye; headset asks for %ux%u, scale=%.2f, budget=%.1f megapixels",
        size.width, size.height, wish.width, wish.height, config.eyeScale, config.eyeMegapixels);
}
} // namespace okvr
