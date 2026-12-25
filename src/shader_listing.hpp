// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <d3dcompiler.h>
#include <d3d11shader.h>
#include <wrl/client.h>
#include <string>
#include <vector>

// Compiling and reading DXBC shaders, and the text D3DDisassemble makes of them.
namespace okvr::dxbc {
using Reflection = Microsoft::WRL::ComPtr<ID3D11ShaderReflection>;

// The name appears in compiler messages.
Microsoft::WRL::ComPtr<ID3DBlob> compile(
    const std::string& hlsl, const char* name, const char* entry, const char* profile);

Reflection reflect(const void* bytecode, size_t size);
D3D11_SHADER_DESC describe(ID3D11ShaderReflection* shader);
D3D11_SIGNATURE_PARAMETER_DESC inputParameter(ID3D11ShaderReflection* shader, unsigned index);
D3D11_SIGNATURE_PARAMETER_DESC outputParameter(ID3D11ShaderReflection* shader, unsigned index);

bool startsWith(const std::string& text, const char* prefix);
std::string trim(const std::string& text);
// Splits at commas outside parentheses and brackets.
std::vector<std::string> operands(const std::string& list);
std::string join(const std::vector<std::string>& operands);
// Appends each line of the text which is not empty.
void appendLines(std::vector<std::string>& lines, const std::string& text);
} // namespace okvr::dxbc
