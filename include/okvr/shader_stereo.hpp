// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <string>
#include <vector>
namespace okvr {
struct StereoEyeBinding { unsigned registerIndex{},component{}; };
struct StereoPixelShader { std::vector<uint8_t> bytecode; uint32_t arraySlots{}; StereoEyeBinding eye; };
struct StereoGeometryShader { std::vector<uint8_t> bytecode; StereoEyeBinding eye; };
// All transformed bytecode is derived locally at run time. Game shaders are
// neither embedded nor distributed. Unsupported shader constructs throw.
// Pixel variants must be cached by original PS plus the producing GS binding.
StereoPixelShader makeStereoPixelShader(const void* bytecode,size_t bytes,StereoEyeBinding eye);
StereoGeometryShader makeStereoGeometryShader(const void* vertexBytecode,size_t bytes,bool screenSpace);
std::vector<uint8_t> assembleShaderText(const std::string& assembly);
}
