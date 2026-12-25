// SPDX-License-Identifier: GPL-3.0-or-later
#include "shader_listing.hpp"
#include <cstring>
#include <sstream>
#include <stdexcept>

namespace okvr::dxbc {
Microsoft::WRL::ComPtr<ID3DBlob> compile(
    const std::string& hlsl, const char* name, const char* entry, const char* profile) {
    Microsoft::WRL::ComPtr<ID3DBlob> code, error;
    if (FAILED(D3DCompile(hlsl.data(), hlsl.size(), name, nullptr, nullptr, entry, profile,
            D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &error)))
        throw std::runtime_error(error ? static_cast<const char*>(error->GetBufferPointer())
                                       : std::string(name) + ": shader compilation failed");
    return code;
}

Reflection reflect(const void* bytecode, size_t size) {
    Reflection shader;
    if (FAILED(D3DReflect(bytecode, size, IID_PPV_ARGS(&shader))))
        throw std::runtime_error("Invalid DXBC shader");
    return shader;
}

D3D11_SHADER_DESC describe(ID3D11ShaderReflection* shader) {
    D3D11_SHADER_DESC desc{};
    shader->GetDesc(&desc);
    return desc;
}

D3D11_SIGNATURE_PARAMETER_DESC inputParameter(ID3D11ShaderReflection* shader, unsigned index) {
    D3D11_SIGNATURE_PARAMETER_DESC parameter{};
    shader->GetInputParameterDesc(index, &parameter);
    return parameter;
}

D3D11_SIGNATURE_PARAMETER_DESC outputParameter(ID3D11ShaderReflection* shader, unsigned index) {
    D3D11_SIGNATURE_PARAMETER_DESC parameter{};
    shader->GetOutputParameterDesc(index, &parameter);
    return parameter;
}

bool startsWith(const std::string& text, const char* prefix) {
    return text.compare(0, std::strlen(prefix), prefix) == 0;
}

std::string trim(const std::string& text) {
    const auto first = text.find_first_not_of(" \r\n\t");
    return first == text.npos ? ""
                              : text.substr(first, text.find_last_not_of(" \r\n\t") - first + 1);
}

std::vector<std::string> operands(const std::string& list) {
    std::vector<std::string> out;
    size_t begin = 0;
    int nesting = 0;
    for (size_t i = 0; i < list.size(); ++i) {
        const char c = list[i];
        if (c == '(' || c == '[')
            ++nesting;
        if (c == ')' || c == ']')
            --nesting;
        if (!nesting && c == ',') {
            out.push_back(trim(list.substr(begin, i - begin)));
            begin = i + 1;
        }
    }
    out.push_back(trim(list.substr(begin)));
    return out;
}

std::string join(const std::vector<std::string>& operands) {
    std::string out;
    for (const auto& operand : operands) {
        if (!out.empty())
            out += ", ";
        out += operand;
    }
    return out;
}

void appendLines(std::vector<std::string>& lines, const std::string& text) {
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line))
        if (!line.empty())
            lines.push_back(line);
}
} // namespace okvr::dxbc
