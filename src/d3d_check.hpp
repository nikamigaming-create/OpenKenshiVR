// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <stdexcept>
#include <string>

namespace okvr {
inline void check(HRESULT result, const char* operation) {
    if (FAILED(result))
        throw std::runtime_error(
            std::string(operation) + ": " + std::to_string(static_cast<unsigned>(result)));
}
} // namespace okvr
