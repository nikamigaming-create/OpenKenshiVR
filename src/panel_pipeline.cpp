// SPDX-License-Identifier: GPL-3.0-or-later
#include "panel_pipeline.hpp"
#include "d3d_check.hpp"
#include "panel_shader.hpp"
#include "shader_listing.hpp"
#include <d3d11_3.h>

namespace okvr {
PanelPipeline::PanelPipeline(ID3D11Device* device, bool allowInstancing) {
    createShaders(device, allowInstancing);
    D3D11_BUFFER_DESC buffer{};
    buffer.ByteWidth = sizeof(PanelConstants);
    buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    check(device->CreateBuffer(&buffer, nullptr, &constants), "Panel constants");
    createBlending(device);
    createDepth(device);
    createSampling(device);
}

void PanelPipeline::createShaders(ID3D11Device* device, bool allowInstancing) {
    auto compile = [](const char* entry, const char* profile) {
        return dxbc::compile(panelShader, "OpenKenshiVR live menu surface", entry, profile);
    };
    D3D11_FEATURE_DATA_D3D11_OPTIONS3 features{};
    const bool direct = allowInstancing
        && SUCCEEDED(device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS3, &features, sizeof(features)))
        && features.VPAndRTArrayIndexFromAnyShaderFeedingRasterizer;
    const auto gear = direct ? compile("stereoGear", "vs_5_0") : compile("gearVertex", "vs_4_0");
    const auto plane = direct ? compile("stereoPlane", "vs_5_0") : compile("vertex", "vs_4_0");
    const auto pixel = compile("pixel", "ps_4_0"), depth = compile("visibility", "ps_4_0");
    check(device->CreateVertexShader(
              gear->GetBufferPointer(), gear->GetBufferSize(), nullptr, &gearVertex),
        "Gear VS");
    const D3D11_INPUT_ELEMENT_DESC elements[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    check(device->CreateInputLayout(
              elements, 4, gear->GetBufferPointer(), gear->GetBufferSize(), &gearLayout),
        "Gear vertices");
    check(device->CreateVertexShader(
              plane->GetBufferPointer(), plane->GetBufferSize(), nullptr, &planeVertex),
        "Panel VS");
    if (!direct) {
        const auto geometry = compile("geometry", "gs_5_0");
        check(device->CreateGeometryShader(
                  geometry->GetBufferPointer(), geometry->GetBufferSize(), nullptr, &bothEyes),
            "Panel GS");
    }
    check(device->CreatePixelShader(
              depth->GetBufferPointer(), depth->GetBufferSize(), nullptr, &visibility),
        "Panel depth PS");
    check(device->CreatePixelShader(
              pixel->GetBufferPointer(), pixel->GetBufferSize(), nullptr, &surface),
        "Panel PS");
    const auto fade = compile("vignette", "ps_4_0");
    check(device->CreatePixelShader(
              fade->GetBufferPointer(), fade->GetBufferSize(), nullptr, &vignette),
        "Motion vignette PS");
}

// MyGUI draws straight alpha. What it leaves in a capture is premultiplied.
void PanelPipeline::createBlending(ID3D11Device* device) {
    D3D11_BLEND_DESC desc{};
    auto& target = desc.RenderTarget[0];
    target.BlendEnable = TRUE;
    target.SrcBlend = D3D11_BLEND_SRC_ALPHA;
    target.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    target.BlendOp = D3D11_BLEND_OP_ADD;
    target.SrcBlendAlpha = D3D11_BLEND_ONE;
    target.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    check(device->CreateBlendState(&desc, &captureBlend), "GUI alpha capture");
    target.SrcBlend = D3D11_BLEND_ONE;
    check(device->CreateBlendState(&desc, &compositeBlend), "Premultiplied panel composite");
}

void PanelPipeline::createDepth(ID3D11Device* device) {
    D3D11_DEPTH_STENCIL_DESC desc{};
    desc.DepthEnable = FALSE;
    desc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    desc.DepthFunc = D3D11_COMPARISON_ALWAYS;
    check(device->CreateDepthStencilState(&desc, &noDepth), "Panel depth policy");
    desc.DepthEnable = TRUE;
    desc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    desc.DepthFunc = D3D11_COMPARISON_LESS;
    check(device->CreateDepthStencilState(&desc, &writeDepth), "Panel visibility depth");
    desc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    desc.DepthFunc = D3D11_COMPARISON_EQUAL;
    check(device->CreateDepthStencilState(&desc, &matchDepth), "Panel visibility read");
}

void PanelPipeline::createSampling(ID3D11Device* device) {
    D3D11_RASTERIZER_DESC solid{};
    solid.FillMode = D3D11_FILL_SOLID;
    solid.CullMode = D3D11_CULL_NONE;
    solid.DepthClipEnable = TRUE;
    check(device->CreateRasterizerState(&solid, &raster), "Panel rasterizer");
    D3D11_SAMPLER_DESC desc{};
    desc.Filter = D3D11_FILTER_ANISOTROPIC;
    desc.MaxAnisotropy = 4;
    desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    desc.MaxLOD = D3D11_FLOAT32_MAX;
    check(device->CreateSamplerState(&desc, &sampler), "GUI sampling");
}
} // namespace okvr
