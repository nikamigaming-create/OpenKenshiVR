// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/rig_options.hpp"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <iterator>

namespace okvr {
namespace {
// The journal is the editor. Reject an incomplete or out-of-range value
// independently so the other settings can still be recovered.
struct Field {
    const wchar_t* key;
    unsigned RigOptions::*member;
    unsigned maximum;
};

constexpr Field fields[] = {{L"bracers", &RigOptions::arms, 3}, {L"reach", &RigOptions::reach, 2},
    {L"height", &RigOptions::height, 2}, {L"book_size", &RigOptions::reading, 2},
    {L"snap_degrees", &RigOptions::snapDegrees, 45}, {L"vibration", &RigOptions::vibration, 2},
    {L"vignette", &RigOptions::vignette, 2}};
} // namespace

RigOptions readRigOptions(const std::wstring& path) {
    RigOptions rig;
    for (const auto& field : fields) {
        wchar_t text[16]{};
        const auto n = GetPrivateProfileStringW(L"rig", field.key, L"", text,
            DWORD(std::size(text)), path.c_str());
        if (!n || n > 2 || std::wcsspn(text, L"0123456789") != n)
            continue;
        const unsigned value = unsigned(std::wcstoul(text, nullptr, 10));
        if (value <= field.maximum)
            rig.*field.member = value;
    }
    if (rig.snapDegrees % 15)
        rig.snapDegrees = RigOptions{}.snapDegrees;
    return rig;
}

bool writeRigOptions(const std::wstring& path, const RigOptions& rig) {
    std::wstring section;
    for (const auto& field : fields) {
        section += field.key;
        section += L'=';
        section += std::to_wstring(rig.*field.member);
        section += L'\0';
    }
    return WritePrivateProfileSectionW(L"rig", section.c_str(), path.c_str()) != FALSE;
}
} // namespace okvr
