// SPDX-License-Identifier: GPL-3.0-or-later
#include "shader_cache.hpp"
#include "d3d_check.hpp"
#include "okvr/stereo_renderer.hpp"
#include <limits>

namespace okvr {
namespace {
const GUID shaderCodeId = {
    0x9a2a25f1, 0x059e, 0x452b, {0x9e, 0xb9, 0x19, 0x14, 0x86, 0x88, 0x68, 0x36}};

std::vector<uint8_t> originalCode(ID3D11DeviceChild* shader) {
    auto code = rememberedCode(shader);
    if (code.empty())
        throw std::runtime_error("Original shader bytecode was not captured before first use");
    return code;
}
} // namespace

void rememberShader(ID3D11DeviceChild* shader, const void* bytes, size_t length) {
    if (!shader || !bytes || !length || length > std::numeric_limits<UINT>::max())
        throw std::invalid_argument("Invalid shader bytecode");
    check(shader->SetPrivateData(shaderCodeId, static_cast<UINT>(length), bytes),
        "Retain original shader bytecode");
}

std::vector<uint8_t> rememberedCode(ID3D11DeviceChild* shader) {
    UINT size = 0;
    if (!shader || FAILED(shader->GetPrivateData(shaderCodeId, &size, nullptr)) || !size)
        return {};
    std::vector<uint8_t> code(size);
    if (FAILED(shader->GetPrivateData(shaderCodeId, &size, code.data())))
        return {};
    return code;
}

ShaderCache::Geometry ShaderCache::geometry(ID3D11VertexShader* vertex, bool screenSpace) {
    auto& variants = vertices_[vertex];
    auto& shader = variants.shader[screenSpace];
    if (!shader) {
        variants.original = vertex;
        const auto code = originalCode(vertex);
        const auto generated = makeStereoGeometryShader(code.data(), code.size(), screenSpace);
        check(device_->CreateGeometryShader(
                  generated.bytecode.data(), generated.bytecode.size(), nullptr, &shader),
            "Stereo geometry shader");
        variants.eye[screenSpace] = generated.eye;
        ++compilations_;
    }
    return {shader.Get(), variants.eye[screenSpace]};
}

ShaderCache::Pixel ShaderCache::pixel(
    ID3D11PixelShader* original, StereoEyeBinding eye, DepthUse use) {
    if (!original)
        return {};
    const unsigned contract = eye.registerIndex * 4 + eye.component
        + (use.deferredLighting ? 128 : 0) + (use.atmosphereFog ? 256 : 0);
    auto& variants = pixels_[original];
    if (!variants.original)
        variants.original = original;
    auto found = variants.byContract.find(contract);
    if (found == variants.byContract.end())
        found = variants.byContract.emplace(contract, makePixel(original, eye, use)).first;
    return {found->second.shader.Get(), found->second.arraySlots};
}

ShaderCache::PixelVariant ShaderCache::makePixel(
    ID3D11PixelShader* original, StereoEyeBinding eye, DepthUse use) {
    const auto code = originalCode(original);
    const auto generated = makeStereoPixelShader(code.data(), code.size(), eye,
        use.deferredLighting, use.deferredLighting, use.atmosphereFog);
    PixelVariant variant{nullptr, generated.arraySlots};
    check(device_->CreatePixelShader(
              generated.bytecode.data(), generated.bytecode.size(), nullptr, &variant.shader),
        "Stereo pixel shader");
    ++compilations_;
    return variant;
}

void ShaderCache::clear() {
    vertices_.clear();
    pixels_.clear();
}
} // namespace okvr
