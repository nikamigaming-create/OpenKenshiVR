// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/shader_stereo.hpp"
#include "shader_listing.hpp"
#include <cstring>
#include <stdexcept>

namespace okvr {
using namespace dxbc;

namespace {
// HLSL for the values which pass from the vertex to the pixel shader.
struct Varyings {
    std::string fields, copies, position;
};

std::string declaration(const D3D11_SIGNATURE_PARAMETER_DESC& p, const std::string& field) {
    unsigned components = 0;
    for (unsigned mask = p.Mask; mask; mask >>= 1)
        components += mask & 1;
    const std::string type = p.ComponentType == D3D_REGISTER_COMPONENT_UINT32
        ? "nointerpolation uint"
        : p.ComponentType == D3D_REGISTER_COMPONENT_SINT32 ? "nointerpolation int"
                                                           : "float";
    const std::string semantic = p.SystemValueType == D3D_NAME_POSITION
        ? "SV_POSITION"
        : std::string(p.SemanticName) + std::to_string(p.SemanticIndex);
    return type + std::to_string(components) + " " + field + " : " + semantic + ";\n";
}

Varyings describeVaryings(ID3D11ShaderReflection* vertex) {
    Varyings out;
    const auto desc = describe(vertex);
    for (unsigned i = 0; i < desc.OutputParameters; ++i) {
        const auto p = outputParameter(vertex, i);
        if (p.SystemValueType == D3D_NAME_CLIP_DISTANCE
            || p.SystemValueType == D3D_NAME_CULL_DISTANCE)
            throw std::runtime_error("Clip-distance stereo requires a dedicated shader adapter");
        const std::string field = "a" + std::to_string(i);
        out.fields += declaration(p, field);
        out.copies += "o." + field + "=v[j]." + field + ";\n";
        if (p.SystemValueType == D3D_NAME_POSITION)
            out.position = field;
    }
    if (out.position.empty())
        throw std::runtime_error("Vertex shader has no clip position");
    return out;
}

// Draws each triangle once into each slice of the eye array.
std::string geometrySource(const Varyings& varyings, bool screenSpace) {
    std::string source =
        "cbuffer Stereo : register(b13) { row_major float4x4 clipDelta[2]; };\nstruct In {"
        + varyings.fields + "};\nstruct Out {" + varyings.fields
        + "nointerpolation uint eye : OKVR_EYE; uint slice : SV_RenderTargetArrayIndex;};\n"
          "[maxvertexcount(6)] void main(triangle In v[3], inout TriangleStream<Out> stream) { "
          "for(uint eye=0;eye<2;++eye) { for(uint j=0;j<3;++j) { Out o; "
        + varyings.copies;
    if (!screenSpace)
        source += "o." + varyings.position + "=mul(clipDelta[eye],o." + varyings.position + ");\n";
    return source + "o.eye=eye;o.slice=eye;stream.Append(o);} stream.RestartStrip();}}";
}

using ParameterOf = D3D11_SIGNATURE_PARAMETER_DESC (*)(ID3D11ShaderReflection*, unsigned);

void requireSameRegister(const D3D11_SIGNATURE_PARAMETER_DESC& original,
    ID3D11ShaderReflection* generated, ParameterOf parameter, unsigned count, const char* side) {
    for (unsigned i = 0; i < count; ++i) {
        const auto linked = parameter(generated, i);
        if (original.SemanticIndex != linked.SemanticIndex
            || _stricmp(original.SemanticName, linked.SemanticName) != 0)
            continue;
        if (original.Register == linked.Register && original.Mask == linked.Mask)
            return;
        throw std::runtime_error(std::string("Stereo geometry signature repacked ") + side + " "
            + original.SemanticName + std::to_string(original.SemanticIndex)
            + " original=" + std::to_string(original.Register) + ":" + std::to_string(original.Mask)
            + " generated=" + std::to_string(linked.Register) + ":" + std::to_string(linked.Mask));
    }
    throw std::runtime_error("Stereo geometry signature lost an original semantic");
}

// The geometry shader sits between two stages compiled to match each other.
void requireSameLinkage(ID3D11ShaderReflection* vertex, ID3D11ShaderReflection* generated) {
    const auto desc = describe(generated);
    const unsigned outputs = describe(vertex).OutputParameters;
    for (unsigned i = 0; i < outputs; ++i) {
        const auto original = outputParameter(vertex, i);
        requireSameRegister(original, generated, inputParameter, desc.InputParameters, "input");
        requireSameRegister(original, generated, outputParameter, desc.OutputParameters, "output");
    }
}

StereoEyeBinding findEye(ID3D11ShaderReflection* generated) {
    const unsigned outputs = describe(generated).OutputParameters;
    for (unsigned i = 0; i < outputs; ++i) {
        const auto p = outputParameter(generated, i);
        if (std::strcmp(p.SemanticName, "OKVR_EYE"))
            continue;
        for (unsigned component = 0; component < 4; ++component)
            if (p.Mask & (1 << component))
                return {p.Register, component};
        throw std::runtime_error("Generated eye output has no component");
    }
    throw std::runtime_error("Generated geometry shader lost eye output");
}
} // namespace

StereoGeometryShader makeStereoGeometryShader(
    const void* vertexBytecode, size_t bytes, bool screenSpace) {
    const auto vertex = reflect(vertexBytecode, bytes);
    if (D3D11_SHVER_GET_TYPE(describe(vertex.Get()).Version) != D3D11_SHVER_VERTEX_SHADER)
        throw std::runtime_error("Vertex shader expected");
    const auto code = compile(geometrySource(describeVaryings(vertex.Get()), screenSpace),
        "OpenKenshiVR generated stereo", "main", "gs_5_0");
    const auto generated = reflect(code->GetBufferPointer(), code->GetBufferSize());
    requireSameLinkage(vertex.Get(), generated.Get());
    const auto begin = static_cast<const uint8_t*>(code->GetBufferPointer());
    return {{begin, begin + code->GetBufferSize()}, findEye(generated.Get())};
}
} // namespace okvr
