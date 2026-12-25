// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/shader_stereo.hpp"
#include <windows.h>
#include <d3d11.h>
#include <d3d11sdklayers.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
using Microsoft::WRL::ComPtr;

namespace {
void check(HRESULT hr, const char* operation) {
    if (FAILED(hr))
        throw std::runtime_error(
            std::string(operation) + " failed: " + std::to_string(static_cast<unsigned>(hr)));
}

void require(bool condition, const char* reason) {
    if (!condition)
        throw std::runtime_error(reason);
}

ComPtr<ID3DBlob> compile(const char* source, const char* profile) {
    ComPtr<ID3DBlob> code, error;
    HRESULT hr = D3DCompile(source, strlen(source), "independent stereo fixture", nullptr, nullptr,
        "main", profile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &error);
    if (FAILED(hr))
        throw std::runtime_error(error ? static_cast<const char*>(error->GetBufferPointer())
                                       : "Fixture compilation failed");
    return code;
}

constexpr unsigned width = 32;

struct Gpu {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11InfoQueue> messages;
    ComPtr<ID3D11Texture2D> target, readback, depth, depthReadback;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11DepthStencilView> dsv;
    ComPtr<ID3D11Buffer> stereo, mask;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11RasterizerState> raster;
    std::vector<ComPtr<ID3D11ShaderResourceView>> views;
    okvr::StereoPixelConstants pixelConstants{};

    Gpu() {
        D3D_FEATURE_LEVEL requested = D3D_FEATURE_LEVEL_11_0, actual{};
        char warp[8]{};
        GetEnvironmentVariableA("OKVR_TEST_WARP", warp, sizeof(warp));
        const auto driver =
            std::strcmp(warp, "1") == 0 ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;
        std::cout << (driver == D3D_DRIVER_TYPE_WARP ? "Software D3D11 regression device\n"
                                                     : "Hardware D3D11 regression device\n");
        HRESULT hr = D3D11CreateDevice(nullptr, driver, nullptr, D3D11_CREATE_DEVICE_DEBUG,
            &requested, 1, D3D11_SDK_VERSION, &device, &actual, &context);
        if (hr == DXGI_ERROR_SDK_COMPONENT_MISSING)
            hr = D3D11CreateDevice(nullptr, driver, nullptr, 0, &requested, 1, D3D11_SDK_VERSION,
                &device, &actual, &context);
        check(hr, "Headless D3D11 device");
        device.As(&messages);
        D3D11_TEXTURE2D_DESC td{};
        td.Width = width;
        td.Height = width;
        td.MipLevels = 1;
        td.ArraySize = 2;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        check(device->CreateTexture2D(&td, nullptr, &target), "Two-layer target");
        check(device->CreateRenderTargetView(target.Get(), nullptr, &rtv), "Array RTV");
        td.BindFlags = 0;
        td.Usage = D3D11_USAGE_STAGING;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        check(device->CreateTexture2D(&td, nullptr, &readback), "Test-only readback");
        td.Usage = D3D11_USAGE_DEFAULT;
        td.CPUAccessFlags = 0;
        td.Format = DXGI_FORMAT_D32_FLOAT;
        td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        check(device->CreateTexture2D(&td, nullptr, &depth), "Independent eye depth");
        check(device->CreateDepthStencilView(depth.Get(), nullptr, &dsv), "Array DSV");
        td.Usage = D3D11_USAGE_STAGING;
        td.BindFlags = 0;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        check(device->CreateTexture2D(&td, nullptr, &depthReadback), "Eye depth readback");
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = 128;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        check(device->CreateBuffer(&bd, nullptr, &stereo), "Stereo CB");
        bd.ByteWidth = sizeof(okvr::StereoPixelConstants);
        check(device->CreateBuffer(&bd, nullptr, &mask), "Layer-mask CB");
        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        check(device->CreateSamplerState(&sd, &sampler), "Sampler");
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        check(device->CreateRasterizerState(&rd, &raster), "Rasterizer");
        context->RSSetState(raster.Get());
        D3D11_VIEWPORT viewport{0, 0, float(width), float(width), 0, 1};
        context->RSSetViewports(1, &viewport);
        auto s = sampler.Get();
        context->PSSetSamplers(0, 1, &s);
        auto cb = stereo.Get();
        context->GSSetConstantBuffers(13, 1, &cb);
        cb = mask.Get();
        context->PSSetConstantBuffers(13, 1, &cb);
        auto output = rtv.Get();
        context->OMSetRenderTargets(1, &output, dsv.Get());
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    }

    ID3D11ShaderResourceView* texture(const std::vector<std::array<uint32_t, 2>>& mipColors) {
        // Two mip levels per slice. Different colors catch accidental mip changes.
        std::vector<std::array<uint32_t, 4>> pixels(mipColors.size() * 2);
        std::vector<D3D11_SUBRESOURCE_DATA> initial(pixels.size());
        for (size_t layer = 0; layer < mipColors.size(); ++layer)
            for (size_t mip = 0; mip < 2; ++mip) {
                auto i = layer * 2 + mip;
                pixels[i].fill(mipColors[layer][mip]);
                initial[i].pSysMem = pixels[i].data();
                initial[i].SysMemPitch = mip ? 4 : 8;
            }
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = 2;
        td.MipLevels = 2;
        td.ArraySize = static_cast<UINT>(mipColors.size());
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        ComPtr<ID3D11Texture2D> texture;
        check(device->CreateTexture2D(&td, initial.data(), &texture), "Source array");
        D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
        sd.Format = td.Format;
        sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        sd.Texture2DArray.MipLevels = 2;
        sd.Texture2DArray.ArraySize = td.ArraySize;
        ComPtr<ID3D11ShaderResourceView> srv;
        check(device->CreateShaderResourceView(texture.Get(), &sd, &srv), "Source array SRV");
        views.push_back(srv);
        return views.back().Get();
    }

    void shaders(const char* vsSource, const char* psSource, bool screenSpace,
        bool nearGeometry = false, bool radialGeometry = false) {
        auto originalVS = compile(vsSource, "vs_4_0"), originalPS = compile(psSource, "ps_4_0");
        auto geometry = okvr::makeStereoGeometryShader(
            originalVS->GetBufferPointer(), originalVS->GetBufferSize(), screenSpace);
        okvr::StereoPixelShader pixel;
        try {
            pixel = okvr::makeStereoPixelShader(originalPS->GetBufferPointer(),
                originalPS->GetBufferSize(), geometry.eye, nearGeometry, radialGeometry);
        } catch (...) {
            ComPtr<ID3DBlob> assembly;
            D3DDisassemble(
                originalPS->GetBufferPointer(), originalPS->GetBufferSize(), 0, nullptr, &assembly);
            if (radialGeometry && assembly)
                std::cerr << static_cast<const char*>(assembly->GetBufferPointer());
            throw;
        }
        ComPtr<ID3D11VertexShader> vs;
        ComPtr<ID3D11GeometryShader> gs;
        ComPtr<ID3D11PixelShader> ps;
        check(device->CreateVertexShader(
                  originalVS->GetBufferPointer(), originalVS->GetBufferSize(), nullptr, &vs),
            "Original VS creation");
        check(device->CreateGeometryShader(
                  geometry.bytecode.data(), geometry.bytecode.size(), nullptr, &gs),
            "Stereo GS creation");
        auto hr =
            device->CreatePixelShader(pixel.bytecode.data(), pixel.bytecode.size(), nullptr, &ps);
        if (FAILED(hr)) {
            ComPtr<ID3DBlob> assembly;
            if (SUCCEEDED(D3DDisassemble(
                    pixel.bytecode.data(), pixel.bytecode.size(), 0, nullptr, &assembly)))
                std::cerr << static_cast<const char*>(assembly->GetBufferPointer());
            validate();
        }
        check(hr, "Transformed PS creation");
        context->VSSetShader(vs.Get(), nullptr, 0);
        context->GSSetShader(gs.Get(), nullptr, 0);
        context->PSSetShader(ps.Get(), nullptr, 0);
    }

    void draw(uint32_t stereoSlots, float eyeShift = 0, float eyeDepthShift = 0,
        bool clearTarget = true) {
        if (clearTarget) {
            const float clear[]{0, 0, 0, 0};
            context->ClearRenderTargetView(rtv.Get(), clear);
            context->ClearDepthStencilView(dsv.Get(), D3D11_CLEAR_DEPTH, 1, 0);
        }
        float matrices[32]{};
        for (unsigned eye = 0; eye < 2; ++eye) {
            for (unsigned i = 0; i < 4; ++i)
                matrices[eye * 16 + i * 4 + i] = 1;
            matrices[eye * 16 + 3] = eye ? eyeShift : -eyeShift;
            matrices[eye * 16 + 11] = eye ? -eyeDepthShift : eyeDepthShift;
        }
        context->UpdateSubresource(stereo.Get(), 0, nullptr, matrices, 0, 0);
        pixelConstants.layerMask[0] = stereoSlots;
        context->UpdateSubresource(mask.Get(), 0, nullptr, &pixelConstants, 0, 0);
        context->Draw(3, 0);
        // Readback exists only in this verification executable.
        context->CopyResource(readback.Get(), target.Get());
        context->CopyResource(depthReadback.Get(), depth.Get());
    }

    uint32_t pixel(unsigned eye, unsigned x, unsigned y) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(context->Map(readback.Get(), eye, D3D11_MAP_READ, 0, &mapped), "Test pixel map");
        uint32_t value = *reinterpret_cast<uint32_t*>(
            static_cast<uint8_t*>(mapped.pData) + y * mapped.RowPitch + x * 4);
        context->Unmap(readback.Get(), eye);
        return value;
    }

    float pixelDepth(unsigned eye, unsigned x, unsigned y) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(context->Map(depthReadback.Get(), eye, D3D11_MAP_READ, 0, &mapped), "Eye depth map");
        float value = *reinterpret_cast<float*>(
            static_cast<uint8_t*>(mapped.pData) + y * mapped.RowPitch + x * 4);
        context->Unmap(depthReadback.Get(), eye);
        return value;
    }

    void expect(unsigned eye, unsigned x, unsigned y, uint32_t wanted, const char* reason) {
        uint32_t actual = pixel(eye, x, y);
        if (actual != wanted) {
            std::cerr << reason << " eye=" << eye << " actual=0x" << std::hex << actual
                      << " expected=0x" << wanted << std::dec << '\n';
            throw std::runtime_error(reason);
        }
    }

    void expectNear(unsigned eye, unsigned x, unsigned y, uint32_t wanted, const char* reason) {
        uint32_t actual = pixel(eye, x, y);
        for (unsigned shift = 0; shift < 32; shift += 8)
            if (std::abs(int((actual >> shift) & 255) - int((wanted >> shift) & 255)) > 1) {
                std::cerr << reason << " eye=" << eye << " x=" << x << " y=" << y << " actual=0x"
                          << std::hex << actual << " expected=0x" << wanted << std::dec << '\n';
                throw std::runtime_error(reason);
            }
    }

    void validate() {
        if (!messages) {
            std::cout << "D3D11 debug layer unavailable; pixel checks still ran\n";
            return;
        }
        for (UINT64 i = 0; i < messages->GetNumStoredMessagesAllowedByRetrievalFilter(); ++i) {
            SIZE_T bytes = 0;
            messages->GetMessage(i, nullptr, &bytes);
            std::vector<uint8_t> data(bytes);
            auto message = reinterpret_cast<D3D11_MESSAGE*>(data.data());
            messages->GetMessage(i, message, &bytes);
            if (message->Severity <= D3D11_MESSAGE_SEVERITY_WARNING)
                throw std::runtime_error(message->pDescription);
        }
    }
};

const char* fullTriangle = R"(
struct Out { float4 position:SV_POSITION;float2 uv:TEXCOORD; };
Out main(uint id:SV_VertexID) { Out o;o.uv=float2((id<<1)&2,id&2);o.position=float4(o.uv*float2(2,-2)+float2(-1,1),.5,1);return o; }
)";
const char* sampleAndLoad = R"(
Texture2D first:register(t0);Texture2D second:register(t1);SamplerState nearest:register(s0);
float4 main(float4 position:SV_POSITION,float2 uv:TEXCOORD):SV_TARGET {
    float4 a=first.Sample(nearest,uv);float4 b=second.Load(int3(int2(uv),1));return float4(a.r,a.g,b.b,1);
})";
const char* smallTriangle = R"(
struct Out {float4 position:SV_POSITION;float2 uv:TEXCOORD;};
Out main(uint id:SV_VertexID) {float2 p[3]={float2(-.2,-.2),float2(0,.2),float2(.2,-.2)};Out o;o.position=float4(p[id],.5,1);o.uv=p[id];return o;}
)";
const char* flat =
    R"(float4 main(float4 position:SV_POSITION,float2 uv:TEXCOORD):SV_TARGET {return float4(1,1,1,1);})";
const char* dimensions = R"(
Texture2D first:register(t0);
float4 main():SV_TARGET {uint w,h,mips;first.GetDimensions(1,w,h,mips);return float4(w/4.0,h/4.0,mips/4.0,1);}
)";
const char* constantTable = R"(
Texture2D first:register(t0);SamplerState nearest:register(s0);
float4 main(float4 position:SV_POSITION,float2 uv:TEXCOORD):SV_TARGET {
    const float4 colors[3]={float4(1,0,0,1),float4(0,1,0,1),float4(0,0,1,1)};
    return colors[min(uint(uv.x*3),2)]*first.SampleLevel(nearest,uv,0).rrrr;
})";
const char* packedTriangle = R"(
struct Out {float4 position:SV_POSITION;float3 a:TEXCOORD0;float b:TEXCOORD1;float2 c:TEXCOORD2;};
Out main(uint id:SV_VertexID) {Out o;float2 uv=float2((id<<1)&2,id&2);o.position=float4(uv*float2(2,-2)+float2(-1,1),.5,1);o.a=float3(.25,.5,1);o.b=.75;o.c=uv;return o;}
)";
const char* packedPixel = R"(
float4 main(float4 position:SV_POSITION,float3 a:TEXCOORD0,float b:TEXCOORD1,float2 c:TEXCOORD2):SV_TARGET {return float4(a.r,b,a.b,1);}
)";
const char* red = R"(float4 main():SV_TARGET{return float4(1,0,0,1);})";
const char* blue = R"(float4 main():SV_TARGET{return float4(0,0,1,1);})";
const char* noInputLoad =
    R"(Texture2D source:register(t0);float4 main():SV_TARGET{return source.Load(int3(0,0,0));})";
const char* highSlotLoad =
    R"(Texture2D source:register(t31);float4 main():SV_TARGET{return source.Load(int3(0,0,0));})";
const char* unusedPixelInputs =
    R"(Texture2D source:register(t0);float4 main(float4 p:SV_POSITION,float2 uv:TEXCOORD0,float4 unused:TEXCOORD1):SV_TARGET{return source.Load(int3(0,0,0));})";
const char* frontFacePixel =
    R"(Texture2D source:register(t0);float4 main(float4 p:SV_POSITION,float2 uv:TEXCOORD0,bool front:SV_IsFrontFace):SV_TARGET{return front?source.Load(int3(0,0,0)):float4(0,0,1,1);})";
} // namespace

int main() {
    try {
        Gpu gpu;
        const char* nearLight = R"(cbuffer DepthFixture:register(b0){float4 depths;}
            float4 main(float4 p:SV_POSITION,float2 uv:TEXCOORD):SV_TARGET {
            float depth=uv.x<.333?depths.x:uv.x<.666?depths.y:depths.z;
            clip(depth-.00001);return float4(1,1,1,1);})";
        D3D11_BUFFER_DESC depthDesc{};
        depthDesc.ByteWidth = 16;
        depthDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        const float depthValues[]{0, .000004f, .00002f, 0};
        D3D11_SUBRESOURCE_DATA depthData{};
        depthData.pSysMem = depthValues;
        ComPtr<ID3D11Buffer> depthFixture;
        check(
            gpu.device->CreateBuffer(&depthDesc, &depthData, &depthFixture), "Near depth fixture");
        auto depthBuffer = depthFixture.Get();
        gpu.context->PSSetConstantBuffers(0, 1, &depthBuffer);
        gpu.shaders(fullTriangle, nearLight, true);
        gpu.draw(0);
        gpu.expect(0, 16, 16, 0, "Native threshold reproduces discarded near geometry");
        gpu.shaders(fullTriangle, nearLight, true, true);
        gpu.draw(0);
        for (unsigned eye = 0; eye < 2; ++eye) {
            gpu.expect(eye, 4, 16, 0, "Cleared depth must remain background");
            gpu.expect(eye, 16, 16, 0xffffffff, "Near geometry must replace previous lighting");
            gpu.expect(eye, 28, 16, 0xffffffff, "Distant geometry lighting must remain intact");
        }
        bool unknownDepth = false;
        try {
            gpu.shaders(fullTriangle, flat, true, true);
        } catch (const std::runtime_error&) {
            unknownDepth = true;
        }
        require(unknownDepth, "Unrecognized lighting shader must reject the depth adapter");
        const char* radialTriangle = R"(
            struct Out {float4 position:SV_POSITION;float2 uv:TEXCOORD0;float3 ray:TEXCOORD1;};
            Out main(uint id:SV_VertexID) {Out o;o.uv=float2((id<<1)&2,id&2);
                o.position=float4(o.uv*float2(2,-2)+float2(-1,1),.5,1);
                o.ray=float3(o.position.xy*.1,-1);return o;})";
        const char* radialLight = R"(
            Texture2D gBuf2:register(t2);SamplerState nearest:register(s2);
            cbuffer Camera:register(b0){float4x4 inverseView;float farClip;float3 unused;float4x4 proj;}
            float4 main(float4 pixel:SV_POSITION,float2 uv:TEXCOORD0,float3 ray:TEXCOORD1,out float outputDepth:SV_DEPTH):SV_TARGET {
                float depth=gBuf2.Sample(nearest,uv).x;clip(depth-.00001);
                float distance=depth*farClip;
                float4 viewPosition=float4(normalize(ray)*distance,1);
                float3 world=mul(viewPosition,inverseView).xyz;
                float4 clipPoint=mul(proj,viewPosition);outputDepth=clipPoint.z/clipPoint.w;
                return float4(world*.2+.5,1);
            })";
        float nativeCamera[36]{};
        for (unsigned i = 0; i < 4; ++i)
            nativeCamera[i * 4 + i] = 1;
        nativeCamera[16] = 10;
        const auto nativeProjection = okvr::projection({-.1f, .1f, .1f, -.1f}, .15f, 100, true);
        for (unsigned i = 0; i < 4; ++i)
            for (unsigned j = 0; j < 4; ++j)
                nativeCamera[20 + i * 4 + j] = nativeProjection.m[j][i];
        D3D11_BUFFER_DESC cameraDesc{};
        cameraDesc.ByteWidth = sizeof(nativeCamera);
        cameraDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SUBRESOURCE_DATA cameraData{};
        cameraData.pSysMem = nativeCamera;
        ComPtr<ID3D11Buffer> cameraBuffer;
        check(gpu.device->CreateBuffer(&cameraDesc, &cameraData, &cameraBuffer),
            "Native lighting fixture");
        auto nativeBuffer = cameraBuffer.Get();
        gpu.context->PSSetConstantBuffers(0, 1, &nativeBuffer);
        auto radialTexture = gpu.texture({{0xff333333, 0xff333333}});
        gpu.context->PSSetShaderResources(2, 1, &radialTexture);
        auto radialSampler = gpu.sampler.Get();
        gpu.context->PSSetSamplers(2, 1, &radialSampler);
        const okvr::Fov eyeFov[2] = {{-.95f, .65f, .75f, -.85f}, {-.65f, .95f, .75f, -.85f}};
        okvr::Pose eyePose[2];
        for (unsigned eye = 0; eye < 2; ++eye) {
            eyePose[eye] = {{eye ? .032f : -.032f, 0, 0}, okvr::yaw(eye ? .08f : -.08f)};
            const auto p = okvr::projection(eyeFov[eye], .03f, 100, true),
                       v = okvr::view(eyePose[eye]);
            gpu.pixelConstants.geometry.clipToCenter[eye] =
                okvr::multiply(okvr::inverse(v), okvr::inverse(p));
            gpu.pixelConstants.geometry.centerToClip[eye] = okvr::multiply(p, v);
            gpu.pixelConstants.geometry.eyeOrigin[eye][0] = eyePose[eye].position.x;
            gpu.pixelConstants.geometry.eyeOrigin[eye][3] = 1;
        }
        gpu.shaders(radialTriangle, radialLight, true);
        gpu.draw(0);
        const uint32_t wrongRay = gpu.pixel(0, 4, 10);
        gpu.shaders(radialTriangle, radialLight, true, false, true);
        gpu.draw(0);
        require(gpu.pixel(0, 4, 10) != wrongRay,
            "Narrow native rays must reproduce the lighting error");
        for (unsigned eye = 0; eye < 2; ++eye)
            for (const auto xy : {std::array<unsigned, 2>{4, 10}, {24, 20}, {16, 16}}) {
                const float u = (xy[0] + .5f) / width, v = 1 - (xy[1] + .5f) / width;
                auto direction = okvr::rotate(eyePose[eye].orientation,
                    {std::tan(eyeFov[eye].left) * (1 - u) + std::tan(eyeFov[eye].right) * u,
                        std::tan(eyeFov[eye].down) * (1 - v) + std::tan(eyeFov[eye].up) * v, -1});
                auto dot = [](okvr::Vec3 a, okvr::Vec3 b) {
                    return a.x * b.x + a.y * b.y + a.z * b.z;
                };
                direction = direction * (1 / std::sqrt(dot(direction, direction)));
                const auto origin = eyePose[eye].position;
                const float b = dot(origin, direction);
                const auto point =
                    origin + direction * (-b + std::sqrt(b * b + 4 - dot(origin, origin)));
                uint32_t expected = 0xff000000;
                const float components[] = {point.x, point.y, point.z};
                for (unsigned i = 0; i < 3; ++i)
                    expected |= uint32_t(std::lround((components[i] * .2f + .5f) * 255)) << (i * 8);
                gpu.expectNear(eye, xy[0], xy[1], expected,
                    "Eye rays must meet the center-distance sphere at the correct world position");
                const auto& p = gpu.pixelConstants.geometry.centerToClip[eye];
                const float z =
                    p.m[2][0] * point.x + p.m[2][1] * point.y + p.m[2][2] * point.z + p.m[2][3];
                const float w =
                    p.m[3][0] * point.x + p.m[3][1] * point.y + p.m[3][2] * point.z + p.m[3][3];
                require(std::abs(gpu.pixelDepth(eye, xy[0], xy[1]) - z / w) < .000005f,
                    "Lighting writes depth from the actual eye projection");
            }
        ID3D11ShaderResourceView* textures[]{
            gpu.texture({{0xff0000ff, 0xff000000}, {0xff00ff00, 0xff000000}}),
            gpu.texture({{0xff000000, 0xff400000}})};
        gpu.context->PSSetShaderResources(0, 2, textures);
        gpu.shaders(fullTriangle, sampleAndLoad, true);
        gpu.draw(1);
        gpu.expect(0, 16, 16, 0xff4000ff, "Left-eye sample plus shared mip load");
        gpu.expect(1, 16, 16, 0xff40ff00, "Right-eye sample plus shared mip load");
        gpu.shaders(fullTriangle, noInputLoad, true);
        gpu.draw(1);
        gpu.expect(0, 16, 16, 0xff0000ff, "Eye semantic links with no original PS inputs");
        gpu.expect(1, 16, 16, 0xff00ff00, "No-input pixel shader selects right layer");
        gpu.shaders(fullTriangle, unusedPixelInputs, true);
        gpu.draw(1);
        gpu.expect(0, 16, 16, 0xff0000ff, "Unused pixel signature cannot occupy eye binding");
        gpu.expect(1, 16, 16, 0xff00ff00, "Unused signature removal preserves array sampling");
        gpu.shaders(fullTriangle, frontFacePixel, true);
        gpu.draw(1);
        gpu.expect(0, 16, 16, 0xff0000ff, "Rasterizer front-face survives eye binding relocation");
        gpu.expect(1, 16, 16, 0xff00ff00, "Front-face and eye layer use distinct inputs");
        gpu.context->PSSetShaderResources(31, 1, textures);
        gpu.shaders(fullTriangle, highSlotLoad, true);
        gpu.draw(1u << 31);
        gpu.expect(0, 16, 16, 0xff0000ff, "Texture slot 31 left layer");
        gpu.expect(1, 16, 16, 0xff00ff00, "Texture slot 31 unsigned mask");
        gpu.shaders(fullTriangle, sampleAndLoad, true);
        gpu.draw(0);
        for (unsigned eye = 0; eye < 2; ++eye)
            gpu.expect(eye, 16, 16, 0xff4000ff, "Shared mask selects layer zero");
        gpu.shaders(fullTriangle, dimensions, true);
        gpu.draw(1);
        for (unsigned eye = 0; eye < 2; ++eye)
            gpu.expectNear(
                eye, 16, 16, 0xff804040, "2D dimensions and mip count survive array conversion");
        gpu.shaders(fullTriangle, constantTable, true);
        gpu.draw(1);
        gpu.expect(0, 2, 16, 0xff0000ff, "Immediate constant table red entry");
        gpu.expect(0, 16, 16, 0xff00ff00, "Immediate constant table green entry");
        gpu.expect(0, 30, 16, 0xffff0000, "Immediate constant table blue entry");
        gpu.expect(1, 16, 16, 0, "Explicit mip sample respects right-eye layer");
        gpu.shaders(smallTriangle, flat, false);
        gpu.draw(0, .5f);
        gpu.expect(0, 8, 16, 0xffffffff, "Left projection translation");
        gpu.expect(0, 24, 16, 0, "No right geometry in left layer");
        gpu.expect(1, 24, 16, 0xffffffff, "Right projection translation");
        gpu.expect(1, 8, 16, 0, "No left geometry in right layer");
        gpu.shaders(packedTriangle, packedPixel, true);
        gpu.draw(0);
        for (unsigned eye = 0; eye < 2; ++eye)
            gpu.expectNear(eye, 16, 16, 0xffffbf40, "Packed shader semantics preserve values");
        gpu.shaders(fullTriangle, red, false);
        gpu.draw(0, 0, .1f);
        gpu.shaders(fullTriangle, blue, false);
        gpu.draw(0, 0, 0, false);
        gpu.expect(0, 16, 16, 0xffff0000, "Closer blue surface occludes red in left eye");
        gpu.expect(1, 16, 16, 0xff0000ff, "Red surface occludes blue in right eye");
        gpu.validate();
        std::cout << "Single-draw stereo layers, sampling, loads, mip levels, dimensions, "
                     "immediate constants, packed semantics, clip transforms and independent depth "
                     "occlusion passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
