// SPDX-License-Identifier: GPL-3.0-or-later
// The upstream assembler is built as C++14 (Windows byte vs C++17 std::byte).
#include "stdafx.h"
#include <mutex>
#include <stdexcept>
#include "okvr/shader_stereo.hpp"
FILE* LogFile = nullptr;
bool gLogDebug = false;

namespace okvr {
std::vector<uint8_t> assembleShaderText(const std::string& text) {
    static std::mutex mutex;
    std::lock_guard<std::mutex> lock(mutex);
    std::vector<char> source(text.begin(), text.end());
    std::vector<byte> result;
    std::vector<AssemblerParseError> errors;
    HRESULT hr = AssembleFluganWithSignatureParsing(&source, &result, &errors);
    if (FAILED(hr) || !errors.empty() || result.empty())
        throw std::runtime_error(errors.empty() ? "Shader assembly failed" : errors.front().what());
    return result;
}
} // namespace okvr
