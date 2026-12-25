// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/shader_stereo.hpp"
#include <d3d11.h>
#include <wrl/client.h>
#include <unordered_map>

namespace okvr {
// The bytecode attached by rememberShader. Empty if there is none.
std::vector<uint8_t> rememberedCode(ID3D11DeviceChild* shader);

// Stereo versions of the game's shaders, generated at their first draw.
class ShaderCache {
public:
    struct Geometry {
        ID3D11GeometryShader* shader;
        StereoEyeBinding eye;
    };

    struct Pixel {
        ID3D11PixelShader* shader;
        uint32_t arraySlots;
    };

    // What the pass labelled by the game does with depth.
    struct DepthUse {
        bool deferredLighting = false, atmosphereFog = false;
    };

    ShaderCache(ID3D11Device* device, uint64_t& compilations)
        : device_(device), compilations_(compilations) {}

    Geometry geometry(ID3D11VertexShader* vertex, bool screenSpace);
    // A depth-only draw has no pixel shader.
    Pixel pixel(ID3D11PixelShader* original, StereoEyeBinding eye, DepthUse use);
    void clear();

private:
    template <class T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    struct GeometryVariants {
        ComPtr<ID3D11VertexShader> original;
        ComPtr<ID3D11GeometryShader> shader[2];
        StereoEyeBinding eye[2];
    };

    struct PixelVariant {
        ComPtr<ID3D11PixelShader> shader;
        uint32_t arraySlots;
    };

    struct PixelVariants {
        ComPtr<ID3D11PixelShader> original;
        std::unordered_map<unsigned, PixelVariant> byContract;
    };

    PixelVariant makePixel(ID3D11PixelShader* original, StereoEyeBinding eye, DepthUse use);

    ComPtr<ID3D11Device> device_;
    uint64_t& compilations_;
    std::unordered_map<ID3D11VertexShader*, GeometryVariants> vertices_;
    std::unordered_map<ID3D11PixelShader*, PixelVariants> pixels_;
};
} // namespace okvr
