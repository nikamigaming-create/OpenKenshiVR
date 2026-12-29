// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <d3d11.h>
#include <wrl/client.h>

namespace okvr {
// The fixed shaders and states with which panels and gear are drawn.
struct PanelPipeline {
    template <class T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    ComPtr<ID3D11VertexShader> planeVertex, gearVertex;
    ComPtr<ID3D11InputLayout> gearLayout;
    ComPtr<ID3D11GeometryShader> bothEyes;
    ComPtr<ID3D11PixelShader> surface, visibility, vignette;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11BlendState> captureBlend, compositeBlend;
    ComPtr<ID3D11DepthStencilState> noDepth, writeDepth, matchDepth;
    ComPtr<ID3D11RasterizerState> raster;

    PanelPipeline(ID3D11Device* device, bool allowInstancing);

private:
    void createShaders(ID3D11Device* device, bool allowInstancing);
    void createBlending(ID3D11Device* device);
    void createDepth(ID3D11Device* device);
    void createSampling(ID3D11Device* device);
};
} // namespace okvr
