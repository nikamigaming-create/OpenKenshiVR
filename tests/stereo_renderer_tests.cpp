// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/stereo_renderer.hpp"
#include "okvr/d3d_hooks.hpp"
#include <MinHook.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>
using Microsoft::WRL::ComPtr;

namespace {
void require(bool value, const char* message) {
    if (!value)
        throw std::runtime_error(message);
}

void check(HRESULT value, const char* message) {
    if (FAILED(value))
        throw std::runtime_error(
            std::string(message) + ": " + std::to_string(static_cast<unsigned>(value)));
}

ComPtr<ID3DBlob> compile(const char* source, const char* target) {
    ComPtr<ID3DBlob> code, error;
    auto hr = D3DCompile(source, strlen(source), "independent compositor fixture", nullptr, nullptr,
        "main", target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &error);
    if (FAILED(hr))
        throw std::runtime_error(
            error ? static_cast<const char*>(error->GetBufferPointer()) : "Compile fixture");
    return code;
}

const char* full = R"(
struct Out{float4 position:SV_POSITION;float2 uv:TEXCOORD;};
Out main(uint id:SV_VertexID){Out o;o.uv=float2((id<<1)&2,id&2);o.position=float4(o.uv*float2(2,-2)+float2(-1,1),.5,1);return o;})";
const char* smallTriangle = R"(
struct Out{float4 position:SV_POSITION;float2 uv:TEXCOORD;};
Out main(uint id:SV_VertexID){float2 p[3]={float2(-.2,-.2),float2(0,.2),float2(.2,-.2)};Out o;o.position=float4(p[id],.5,1);o.uv=p[id];return o;})";
const char* red = "float4 main():SV_TARGET{return float4(1,0,0,1);}";
const char* green = "float4 main():SV_TARGET{return float4(0,1,0,1);}";
const char* blue = "float4 main():SV_TARGET{return float4(0,0,1,1);}";
const char* post =
    R"(Texture2D image:register(t0);SamplerState nearest:register(s0);float4 main(float4 p:SV_POSITION,float2 uv:TEXCOORD):SV_TARGET{return image.Sample(nearest,uv);})";

struct Surface {
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11DepthStencilView> dsv;
    ComPtr<ID3D11ShaderResourceView> srv;
};

class TextureLifetime final : public IUnknown {
    std::atomic<ULONG> references{1};
    std::shared_ptr<std::atomic<bool>> destroyed;

public:
    explicit TextureLifetime(std::shared_ptr<std::atomic<bool>> result)
        : destroyed(std::move(result)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        if (id != __uuidof(IUnknown))
            return E_NOINTERFACE;
        *out = static_cast<IUnknown*>(this);
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++references; }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG count = --references;
        if (!count) {
            destroyed->store(true);
            delete this;
        }
        return count;
    }
};

struct Gpu {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    std::unique_ptr<okvr::StereoRenderer> renderer;
    unsigned calls = 0;
    bool intercepted = false;
    // Leaves the eye targets bound between draws, as the game does.
    bool keepBound = false;

    Gpu(bool hooks, bool keep) : intercepted(hooks), keepBound(keep) {
        D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
        const char* warp = std::getenv("OKVR_TEST_WARP");
        const auto driver =
            warp && std::strcmp(warp, "1") == 0 ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;
        std::cout << (driver == D3D_DRIVER_TYPE_WARP ? "Software D3D11 regression device\n"
                                                     : "Hardware D3D11 regression device\n");
        check(D3D11CreateDevice(nullptr, driver, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &device,
                  nullptr, &context),
            "Windowless D3D11");
        renderer = std::make_unique<okvr::StereoRenderer>(device.Get(), std::launch::deferred);
        if (intercepted) {
            require(MH_Initialize() == MH_OK, "Initialize hooks");
            okvr::installD3D11Hooks(device.Get());
            okvr::selectStereoRenderer(context.Get(), renderer.get());
        }
        D3D11_VIEWPORT v{0, 0, 32, 32, 0, 1};
        context->RSSetViewports(1, &v);
        D3D11_RASTERIZER_DESC r{};
        r.FillMode = D3D11_FILL_SOLID;
        r.CullMode = D3D11_CULL_NONE;
        r.DepthClipEnable = true;
        ComPtr<ID3D11RasterizerState> raster;
        check(device->CreateRasterizerState(&r, &raster), "Rasterizer");
        context->RSSetState(raster.Get());
        D3D11_SAMPLER_DESC s{};
        s.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        s.MaxLOD = D3D11_FLOAT32_MAX;
        ComPtr<ID3D11SamplerState> sampler;
        check(device->CreateSamplerState(&s, &sampler), "Sampler");
        auto sp = sampler.Get();
        context->PSSetSamplers(0, 1, &sp);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    }

    ~Gpu() {
        if (intercepted) {
            okvr::endStereoHooks();
            okvr::selectStereoRenderer(nullptr, nullptr);
            okvr::stopD3D11Hooks();
            MH_Uninitialize();
        }
    }

    Surface surface(bool depth = false) {
        Surface result;
        D3D11_TEXTURE2D_DESC d{};
        d.Width = d.Height = 32;
        d.MipLevels = d.ArraySize = 1;
        d.SampleDesc.Count = 1;
        d.Format = depth ? DXGI_FORMAT_D32_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM;
        d.BindFlags = depth ? D3D11_BIND_DEPTH_STENCIL
                            : D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        check(device->CreateTexture2D(&d, nullptr, &result.texture), "Original mono target");
        if (depth)
            check(device->CreateDepthStencilView(result.texture.Get(), nullptr, &result.dsv),
                "Original mono depth");
        else {
            check(device->CreateRenderTargetView(result.texture.Get(), nullptr, &result.rtv),
                "Original mono RTV");
            check(device->CreateShaderResourceView(result.texture.Get(), nullptr, &result.srv),
                "Original mono SRV");
        }
        return result;
    }

    void shaders(const char* vsSource, const char* psSource) {
        auto vc = compile(vsSource, "vs_4_0"), pc = compile(psSource, "ps_4_0");
        ComPtr<ID3D11VertexShader> v;
        ComPtr<ID3D11PixelShader> p;
        check(device->CreateVertexShader(vc->GetBufferPointer(), vc->GetBufferSize(), nullptr, &v),
            "Original VS");
        check(device->CreatePixelShader(pc->GetBufferPointer(), pc->GetBufferSize(), nullptr, &p),
            "Original PS");
        if (!intercepted) {
            okvr::rememberShader(v.Get(), vc->GetBufferPointer(), vc->GetBufferSize());
            okvr::rememberShader(p.Get(), pc->GetBufferPointer(), pc->GetBufferSize());
        }
        context->VSSetShader(v.Get(), nullptr, 0);
        context->PSSetShader(p.Get(), nullptr, 0);
    }

    void clear(Surface& surface, const float* color = nullptr) {
        const float zero[4]{};
        if (!color)
            color = zero;
        if (surface.rtv) {
            context->ClearRenderTargetView(surface.rtv.Get(), color);
            if (!intercepted)
                renderer->cleared(surface.rtv.Get(), color);
        } else {
            context->ClearDepthStencilView(surface.dsv.Get(), D3D11_CLEAR_DEPTH, 1, 0);
            if (!intercepted)
                renderer->cleared(surface.dsv.Get(), D3D11_CLEAR_DEPTH, 1, 0);
        }
    }

    void target(Surface& s, Surface* depth = nullptr) {
        ID3D11ShaderResourceView* empty = nullptr;
        context->PSSetShaderResources(0, 1, &empty);
        auto rt = s.rtv.Get();
        context->OMSetRenderTargets(1, &rt, depth ? depth->dsv.Get() : nullptr);
    }

    void begin(
        float shift = 0, float depth = 0, const okvr::StereoLightingGeometry* lighting = nullptr) {
        okvr::Mat4 transforms[2]{};
        for (unsigned eye = 0; eye < 2; ++eye) {
            for (unsigned i = 0; i < 4; ++i)
                transforms[eye].m[i][i] = 1;
            transforms[eye].m[0][3] = eye ? shift : -shift;
            transforms[eye].m[2][3] = eye ? -depth : depth;
        }
        renderer->beginFrame(transforms, lighting);
        if (intercepted)
            okvr::beginStereoHooks();
    }

    void draw(okvr::StereoPass pass) {
        ComPtr<ID3D11PixelShader> before, after;
        ComPtr<ID3D11RenderTargetView> rtBefore, rtAfter;
        context->PSGetShader(&before, nullptr, nullptr);
        context->OMGetRenderTargets(1, &rtBefore, nullptr);
        if (intercepted) {
            okvr::setStereoPass(pass);
            ++calls;
            context->Draw(3, 0);
            if (okvr::stereoHooksFailed())
                throw std::runtime_error(okvr::stereoHooksFailure());
        } else
            renderer->draw(
                pass,
                [](void* raw) {
                    auto self = static_cast<Gpu*>(raw);
                    ++self->calls;
                    self->context->Draw(3, 0);
                },
                this);
        if (keepBound)
            return;
        renderer->restore();
        context->PSGetShader(&after, nullptr, nullptr);
        context->OMGetRenderTargets(1, &rtAfter, nullptr);
        require(before == after && rtBefore == rtAfter,
            "Original engine state not restored after draw");
        ComPtr<ID3D11GeometryShader> gs;
        context->GSGetShader(&gs, nullptr, nullptr);
        require(!gs, "Stereo GS leaked into original engine state");
    }

    uint32_t pixel(ID3D11Texture2D* texture, unsigned eye, unsigned x, unsigned y) {
        require(texture != nullptr, "Expected current stereo output");
        D3D11_TEXTURE2D_DESC d{};
        texture->GetDesc(&d);
        require(eye < d.ArraySize, "Readback eye exists");
        d.BindFlags = 0;
        d.MiscFlags = 0;
        d.Usage = D3D11_USAGE_STAGING;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> readback;
        check(device->CreateTexture2D(&d, nullptr, &readback), "Verification-only staging texture");
        context->CopyResource(readback.Get(), texture);
        D3D11_MAPPED_SUBRESOURCE map{};
        const auto sub = D3D11CalcSubresource(0, eye, d.MipLevels);
        check(context->Map(readback.Get(), sub, D3D11_MAP_READ, 0, &map),
            "Verification-only readback");
        auto value = *reinterpret_cast<uint32_t*>(
            static_cast<uint8_t*>(map.pData) + y * map.RowPitch + x * 4);
        context->Unmap(readback.Get(), sub);
        return value;
    }

    void expect(
        Surface& s, unsigned eye, unsigned x, unsigned y, uint32_t expected, const char* why) {
        auto actual = pixel(renderer->stereoTexture(s.texture.Get()), eye, x, y);
        if (actual != expected) {
            std::cerr << why << " eye " << eye << " actual " << std::hex << actual << " expected "
                      << expected << std::dec << '\n';
            throw std::runtime_error(why);
        }
    }

    void expectNear(
        Surface& s, unsigned eye, unsigned x, unsigned y, uint32_t expected, const char* why) {
        const auto actual = pixel(renderer->stereoTexture(s.texture.Get()), eye, x, y);
        for (unsigned channel = 0; channel < 4; ++channel)
            require(std::abs(int((actual >> (channel * 8)) & 255)
                        - int((expected >> (channel * 8)) & 255))
                    <= 2,
                why);
    }
};

void cachedSourceTransitions(Gpu& g) {
    auto source = g.surface(), output = g.surface();
    g.begin(.5f);
    g.target(source);
    g.shaders(full, green);
    g.draw(okvr::StereoPass::Shared);
    require(!g.renderer->stereoTexture(source.texture.Get()),
        "Source must be unpromoted on its first cached bind");
    auto view = source.srv.Get();
    auto sample = [&] {
        g.target(output);
        g.context->PSSetShaderResources(0, 1, &view);
        g.shaders(full, post);
        g.draw(okvr::StereoPass::Screen);
    };
    sample();
    for (unsigned eye = 0; eye < 2; ++eye)
        g.expect(output, eye, 16, 16, 0xff00ff00,
            "Cached mono view samples the original source in both eyes");
    // The same SRV is cached before its source becomes an eye render target.
    // Its metadata remains immutable; its stereo routing must change now.
    g.target(source);
    g.shaders(smallTriangle, red);
    g.draw(okvr::StereoPass::World);
    sample();
    g.expect(output, 0, 8, 16, 0xff0000ff, "Cached view discovers later left-eye promotion");
    g.expect(output, 1, 24, 16, 0xff0000ff, "Cached view discovers later right-eye promotion");
    g.expect(output, 0, 24, 16, 0xff00ff00, "Cached promoted view preserves the left layer mask");
    g.expect(output, 1, 8, 16, 0xff00ff00, "Cached promoted view cannot repeat the left layer");
    // A shared write switches the same view and mask back to mono.
    g.target(source);
    g.shaders(full, blue);
    g.draw(okvr::StereoPass::Shared);
    sample();
    for (unsigned eye = 0; eye < 2; ++eye)
        g.expect(output, eye, 16, 16, 0xffff0000,
            "Cached view observes authoritative shared invalidation");
    g.target(source);
    g.shaders(smallTriangle, red);
    g.draw(okvr::StereoPass::World);
    sample();
    g.expect(
        output, 0, 8, 16, 0xff0000ff, "Layer bits update when a cached source is stereo again");
    g.expect(output, 1, 24, 16, 0xff0000ff, "Re-promoted right source remains independent");
    g.target(output);
    for (unsigned frame = 0; frame < 180; ++frame)
        g.begin();
    sample();
    g.expect(output, 0, 8, 16, 0xff0000ff,
        "Expired input view rebuilds from retained left stereo history");
    g.expect(output, 1, 24, 16, 0xff0000ff,
        "Expired input view rebuilds from retained right stereo history");
    // The mask buffer still holds a stereo bit before reset. With no new frame,
    // the first post-reset mono draw must upload zero rather than reuse it.
    g.renderer->reset();
    if (g.intercepted)
        okvr::beginStereoHooks();
    sample();
    for (unsigned eye = 0; eye < 2; ++eye)
        g.expect(output, eye, 16, 16, 0xffff0000,
            "Reset invalidates uploaded layer bits before a mono bind");
}

void streamedTextureLifetime(Gpu& g) {
    auto source = g.surface(), output = g.surface();
    const float greenColor[4]{0, 1, 0, 1};
    g.clear(source, greenColor);
    auto destroyed = std::make_shared<std::atomic<bool>>(false);
    const GUID lifetimeId = {
        0x4e8e3c52, 0x9324, 0x4ed0, {0x9c, 0x57, 0x40, 0x8c, 0xf8, 0x39, 0x72, 0x20}};
    auto sentinel = new TextureLifetime(destroyed);
    const auto attached = source.texture->SetPrivateDataInterface(lifetimeId, sentinel);
    sentinel->Release();
    check(attached, "Track streamed texture destruction");
    auto sample = [&] {
        g.target(output);
        auto view = source.srv.Get();
        g.context->PSSetShaderResources(0, 1, &view);
        g.shaders(full, post);
        g.draw(okvr::StereoPass::Screen);
        for (unsigned eye = 0; eye < 2; ++eye)
            g.expect(output, eye, 16, 16, 0xff00ff00,
                "Streamed texture remains correct after view recreation");
    };
    g.begin();
    sample();
    // The game still owns this texture after its cached view expires. A later
    // bind must rebuild the array view and preserve the sampled pixels.
    g.target(output);
    for (unsigned frame = 0; frame < 180; ++frame)
        g.begin();
    sample();
    // Unbind and discard every native reference, leaving only the renderer
    // cache. Readback above completed the GPU work before testing COM lifetime.
    g.target(output);
    source = {};
    g.context->Flush();
    require(!destroyed->load(), "Recent source remains cached before its idle deadline");
    for (unsigned frame = 0; frame < 180; ++frame)
        g.begin();
    g.context->Flush();
    require(destroyed->load(), "Idle stereo view cache must release an unloaded native texture");
}

void frameLightingFreshness(Gpu& g) {
    auto source = g.surface(), output = g.surface();
    const float distanceColor[4]{.2f, .2f, .2f, 1};
    g.clear(source, distanceColor);
    const char* vertex = R"(
        struct Out {float4 position:SV_POSITION;float2 uv:TEXCOORD0;float3 ray:TEXCOORD1;};
        Out main(uint id:SV_VertexID) {Out o;o.uv=float2((id<<1)&2,id&2);
            o.position=float4(o.uv*float2(2,-2)+float2(-1,1),.5,1);
            o.ray=float3(o.position.xy*.1,-1);return o;})";
    const char* light = R"(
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
    const okvr::Fov fov{-.7853982f, .7853982f, .7853982f, -.7853982f};
    const auto projection = okvr::projection(fov, .03f, 100, true);
    for (unsigned i = 0; i < 4; ++i)
        for (unsigned j = 0; j < 4; ++j)
            nativeCamera[20 + i * 4 + j] = projection.m[j][i];
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = sizeof(nativeCamera);
    desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SUBRESOURCE_DATA data{};
    data.pSysMem = nativeCamera;
    ComPtr<ID3D11Buffer> camera;
    check(g.device->CreateBuffer(&desc, &data, &camera), "Lighting freshness camera");
    auto buffer = camera.Get();
    g.context->PSSetConstantBuffers(0, 1, &buffer);
    ComPtr<ID3D11SamplerState> sampler;
    g.context->PSGetSamplers(0, 1, &sampler);
    auto nearest = sampler.Get();
    g.context->PSSetSamplers(2, 1, &nearest);
    auto sourceView = source.srv.Get();
    g.context->PSSetShaderResources(2, 1, &sourceView);
    g.shaders(vertex, light);
    uint32_t previous[2]{};
    for (unsigned frame = 0; frame < 2; ++frame) {
        okvr::StereoLightingGeometry geometry{};
        okvr::Pose poses[2];
        for (unsigned eye = 0; eye < 2; ++eye) {
            poses[eye] = {
                {eye ? .032f : -.032f, 0, 0}, okvr::yaw(frame ? (eye ? .32f : -.32f) : 0)};
            const auto eyeView = okvr::view(poses[eye]);
            geometry.clipToCenter[eye] =
                okvr::multiply(okvr::inverse(eyeView), okvr::inverse(projection));
            geometry.centerToClip[eye] = okvr::multiply(projection, eyeView);
            geometry.eyeOrigin[eye][0] = poses[eye].position.x;
            geometry.eyeOrigin[eye][3] = 1;
        }
        // Both frames sample the same mono view, so layer bits remain zero.
        // Only the frame's eye geometry can change these world-position pixels.
        g.begin(0, 0, &geometry);
        g.clear(output);
        g.target(output);
        g.renderer->passLabels("Deferred_VP", "Deferred_MainLight_NoShadow");
        g.draw(okvr::StereoPass::Screen);
        for (unsigned eye = 0; eye < 2; ++eye) {
            for (const auto xy :
                std::array<std::array<unsigned, 2>, 3>{{{4, 10}, {24, 20}, {16, 16}}}) {
                const float u = (xy[0] + .5f) / 32, v = 1 - (xy[1] + .5f) / 32;
                auto direction = okvr::rotate(poses[eye].orientation,
                    {std::tan(fov.left) * (1 - u) + std::tan(fov.right) * u,
                        std::tan(fov.down) * (1 - v) + std::tan(fov.up) * v, -1});
                auto dot = [](okvr::Vec3 a, okvr::Vec3 b) {
                    return a.x * b.x + a.y * b.y + a.z * b.z;
                };
                direction = direction * (1 / std::sqrt(dot(direction, direction)));
                const auto origin = poses[eye].position;
                const float b = dot(origin, direction);
                const auto point =
                    origin + direction * (-b + std::sqrt(b * b + 4 - dot(origin, origin)));
                uint32_t expected = 0xff000000;
                const float components[]{point.x, point.y, point.z};
                for (unsigned channel = 0; channel < 3; ++channel)
                    expected |= uint32_t(std::lround((components[channel] * .2f + .5f) * 255))
                        << (channel * 8);
                g.expectNear(output, eye, xy[0], xy[1], expected,
                    "Current-frame lighting constants reconstruct the expected eye ray");
            }
            const auto current =
                g.pixel(g.renderer->stereoTexture(output.texture.Get()), eye, 16, 16);
            if (frame)
                require(current != previous[eye],
                    "Unchanged layer mask must not retain previous-frame eye geometry");
            previous[eye] = current;
        }
    }
    ID3D11ShaderResourceView* empty = nullptr;
    g.context->PSSetShaderResources(2, 1, &empty);
}

void skyCoverage(Gpu& g) {
    const float nativeFar = 120000.f, units = 8.55f, distance = .95f * nativeFar / units;
    const okvr::Fov fov{-.7853982f, .7853982f, .5123895f, -.5123895f};
    const okvr::Pose eyePose[2] = {{{-.032f, 0, 0}, {}}, {{.032f, 0, 0}, {}}};
    const okvr::Fov fovs[2] = {fov, fov};
    const char* sky = R"(
cbuffer Sky : register(b0) {row_major float4x4 center;float distance;float3 pad;};
float4 main(uint id:SV_VertexID):SV_POSITION {
    float2 p[3]={float2(-3,-3),float2(-3,5),float2(5,-3)};
    return mul(center,float4(p[id]*distance,-distance,1));})";
    for (const auto& sceneOrigin : std::array<okvr::Vec3, 3>{
             {{0, 0, 0}, {0, 1534.74731f, 0}, {-249.136719f, 1560.84045f, -122.735107f}}})
        for (bool oldCap : {true, false}) {
            auto colour = g.surface(), depth = g.surface(true);
            g.begin();
            g.clear(colour);
            g.target(colour);
            g.shaders(full, red);
            g.draw(okvr::StereoPass::Screen);
            const float farDistance =
                oldCap ? 10000.f : okvr::nativeFarMeters(nativeFar, units, 10000.f);
            const auto envelope = okvr::stereoCullingFrustum({}, eyePose, fovs, .03f, farDistance);
            const auto center =
                okvr::projection(envelope.fov, envelope.nearZ * units, envelope.farZ * units, true);
            const okvr::Pose tracking{sceneOrigin, okvr::yaw(.7f)}, head{{0, 1.7f, 0}, {}};
            const auto centerView = okvr::view(okvr::compose(tracking, head, units));
            okvr::Mat4 scale{};
            for (unsigned i = 0; i < 3; ++i)
                scale.m[i][i] = units;
            scale.m[3][3] = 1;
            const auto worldToTracking =
                okvr::inverse(okvr::multiply(okvr::inverse(okvr::view(tracking)), scale));
            okvr::Mat4 delta[2];
            for (unsigned eye = 0; eye < 2; ++eye)
                delta[eye] = okvr::stereoClipDelta(centerView, center, worldToTracking,
                    okvr::compose(head, eyePose[eye]),
                    okvr::projection(fov, .03f, farDistance, true));
            // Optional fault injection reproduces the former projected-world
            // inversion. The normal sky coverage expectations must reject it.
            const char* legacy = std::getenv("OKVR_TEST_LEGACY_CLIP");
            if (legacy && std::strcmp(legacy, "1") == 0)
                for (unsigned eye = 0; eye < 2; ++eye) {
                    const auto eyeVP =
                        okvr::multiply(okvr::projection(fov, .03f, farDistance, true),
                            okvr::multiply(
                                okvr::view(okvr::compose(head, eyePose[eye])), worldToTracking));
                    delta[eye] =
                        okvr::multiply(eyeVP, okvr::inverse(okvr::multiply(center, centerView)));
                }
            g.renderer->beginFrame(delta);
            if (g.intercepted)
                okvr::beginStereoHooks();
            // The native HDR target relies on opaque sky coverage. No colour clear
            // occurs here: clipping the sky must expose the previous red frame.
            g.clear(depth);
            g.target(colour, &depth);
            g.context->OMSetBlendState(nullptr, nullptr, ~0u);
            D3D11_DEPTH_STENCIL_DESC skyDepth{};
            skyDepth.DepthEnable = true;
            skyDepth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
            skyDepth.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
            ComPtr<ID3D11DepthStencilState> depthState;
            check(g.device->CreateDepthStencilState(&skyDepth, &depthState),
                "Native sky depth policy");
            g.context->OMSetDepthStencilState(depthState.Get(), 0);

            struct Constants {
                okvr::Mat4 center;
                float distance, pad[3];
            } constants{center, distance * units, {}};

            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth = sizeof(constants);
            desc.Usage = D3D11_USAGE_IMMUTABLE;
            desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            D3D11_SUBRESOURCE_DATA data{&constants, 0, 0};
            ComPtr<ID3D11Buffer> buffer;
            check(g.device->CreateBuffer(&desc, &data, &buffer), "Sky coverage constants");
            auto cb = buffer.Get();
            g.context->VSSetConstantBuffers(0, 1, &cb);
            g.shaders(sky, blue);
            g.draw(okvr::StereoPass::World);
            for (unsigned eye = 0; eye < 2; ++eye)
                for (const auto& sample :
                    std::array<std::array<unsigned, 2>, 3>{{{16, 16}, {2, 2}, {29, 29}}})
                    g.expect(colour, eye, sample[0], sample[1], oldCap ? 0xff0000ff : 0xffff0000,
                        oldCap ? "Old far cap reproduces stale HDR sky"
                               : "Native far replaces stale HDR sky in both eyes");
        }
}

void atmosphereEyeRays(Gpu& g) {
    auto source = g.surface(), output = g.surface();
    const char* vertex = R"(
        struct Out {float4 position:SV_POSITION;float2 uv:TEXCOORD0;float3 ray:TEXCOORD1;};
        Out main(uint id:SV_VertexID) {Out o;o.uv=float2((id<<1)&2,id&2);
            o.position=float4(o.uv*float2(2,-2)+float2(-1,1),.5,1);
            o.ray=float3(o.position.x*3,o.position.y*.1-.8,-1);return o;})";
    // Independent atmosphere contract: zero radial depth means the far sky,
    // then native rotation consumes a position reconstructed from that ray.
    const char* fog = R"(
        Texture2D gBuf2:register(t0);SamplerState nearest:register(s0);
        cbuffer Camera:register(b0){float4 mat0;float4 mat1;float4 mat2;float farClip;float3 unused;}
        float4 main(float4 pixel:SV_POSITION,float2 uv:TEXCOORD0,float3 ray:TEXCOORD1):SV_TARGET {
            float distance=gBuf2.Sample(nearest,uv).x*farClip;
            if(distance==0)distance=farClip;
            float3 position=normalize(ray)*distance;
            float3 world=position.y*mat1.xyz+position.x*mat0.xyz+position.z*mat2.xyz;
            return float4(world*.02+.5,1);
        })";
    const float constants[]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 10, 0, 0, 0};
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = sizeof(constants);
    desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SUBRESOURCE_DATA data{};
    data.pSysMem = constants;
    ComPtr<ID3D11Buffer> camera;
    check(g.device->CreateBuffer(&desc, &data, &camera), "Atmosphere camera fixture");
    auto cb = camera.Get();
    g.context->PSSetConstantBuffers(0, 1, &cb);
    const okvr::Fov fovs[2] = {{-.95f, .65f, .75f, -.85f}, {-.65f, .95f, .75f, -.85f}};
    okvr::Pose poses[2];
    okvr::StereoLightingGeometry geometry{};
    for (unsigned eye = 0; eye < 2; ++eye) {
        const float pitch = .14f;
        poses[eye] = {
            {eye ? .032f : -.032f, .015f, 0}, {std::sin(pitch / 2), 0, 0, std::cos(pitch / 2)}};
        const auto view = okvr::view(poses[eye]),
                   projection = okvr::projection(fovs[eye], .03f, 100, true);
        geometry.clipToCenter[eye] = okvr::multiply(okvr::inverse(view), okvr::inverse(projection));
        geometry.centerToClip[eye] = okvr::multiply(projection, view);
        geometry.eyeOrigin[eye][0] = poses[eye].position.x;
        geometry.eyeOrigin[eye][1] = poses[eye].position.y;
        geometry.eyeOrigin[eye][3] = 1;
    }
    g.shaders(vertex, fog);
    for (bool sky : {true, false}) {
        const float depth[]{sky ? 0.f : .2f, 0, 0, 1};
        g.clear(source, depth);
        uint32_t legacy = 0;
        for (bool adapted : {false, true}) {
            g.begin(0, 0, &geometry);
            g.clear(output);
            g.target(output);
            auto srv = source.srv.Get();
            g.context->PSSetShaderResources(0, 1, &srv);
            const char* fault = std::getenv("OKVR_TEST_LEGACY_FOG");
            g.renderer->passLabels("fixture",
                adapted && !(fault && std::strcmp(fault, "1") == 0) ? "Deferred_AtmosphereFog"
                                                                    : "fixture");
            g.draw(okvr::StereoPass::Screen);
            if (!adapted) {
                legacy = g.pixel(g.renderer->stereoTexture(output.texture.Get()), 0, 4, 10);
                continue;
            }
            require(legacy != g.pixel(g.renderer->stereoTexture(output.texture.Get()), 0, 4, 10),
                "Native center fog rays must reproduce the wrong horizon");
            for (unsigned eye = 0; eye < 2; ++eye)
                for (const auto xy :
                    std::array<std::array<unsigned, 2>, 3>{{{4, 10}, {24, 20}, {16, 16}}}) {
                    const float u = (xy[0] + .5f) / 32, v = 1 - (xy[1] + .5f) / 32;
                    auto direction = okvr::rotate(poses[eye].orientation,
                        {std::tan(fovs[eye].left) * (1 - u) + std::tan(fovs[eye].right) * u,
                            std::tan(fovs[eye].down) * (1 - v) + std::tan(fovs[eye].up) * v, -1});
                    auto dot = [](okvr::Vec3 a, okvr::Vec3 b) {
                        return a.x * b.x + a.y * b.y + a.z * b.z;
                    };
                    direction = direction * (1 / std::sqrt(dot(direction, direction)));
                    const auto origin = poses[eye].position;
                    const float b = dot(origin, direction), radius = sky ? 10.f : 2.f;
                    const auto point = origin
                        + direction
                            * (-b + std::sqrt(b * b + radius * radius - dot(origin, origin)));
                    uint32_t expected = 0xff000000;
                    const float components[]{point.x, point.y, point.z};
                    for (unsigned channel = 0; channel < 3; ++channel)
                        expected |= uint32_t(std::lround((components[channel] * .02f + .5f) * 255))
                            << (channel * 8);
                    g.expectNear(output, eye, xy[0], xy[1], expected,
                        "Atmosphere uses each eye ray for sky and finite radial geometry");
                }
        }
    }
    g.shaders(vertex, green);
    g.renderer->passLabels("fixture", "Deferred_AtmosphereFog");
    bool rejected = false;
    try {
        g.draw(okvr::StereoPass::Screen);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, "Unknown atmosphere reconstruction must fail closed");
    ID3D11ShaderResourceView* empty = nullptr;
    g.context->PSSetShaderResources(0, 1, &empty);
}

void frameLightingIsolation(Gpu& g) {
    auto colour = g.surface();
    g.begin();
    g.target(colour);
    g.shaders(full, green);
    g.renderer->passLabels("Deferred_VP", "Deferred_MainLight_NoShadow");
    const auto before = g.calls;
    bool rejected = false;
    try {
        g.draw(okvr::StereoPass::Screen);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected && g.calls == before + (g.intercepted ? 1 : 0),
        "Current deferred light still requires current eye geometry");
    // A loading or menu frame can draw before emitting a new program label.
    // That first draw must not inherit the previous frame's light adapter.
    g.begin();
    g.clear(colour);
    g.target(colour);
    g.draw(okvr::StereoPass::Screen);
    for (unsigned eye = 0; eye < 2; ++eye)
        g.expect(colour, eye, 16, 16, 0xff00ff00,
            "New frame discards stale deferred lighting classification");
    g.renderer->passLabels("Deferred_VP", "Deferred_MainLight_NoShadow");
    g.renderer->reset();
    if (g.intercepted)
        okvr::beginStereoHooks();
    g.draw(okvr::StereoPass::Screen);
    for (unsigned eye = 0; eye < 2; ++eye)
        g.expect(colour, eye, 16, 16, 0xff00ff00,
            "Renderer reset discards deferred lighting classification");
}

// Painting takes many frames. Until then there is nothing to show, and later
// the previous art stays up.
void artArrivesLate(Gpu& g) {
    okvr::StereoRenderer renderer(g.device.Get(), std::launch::async);
    ComPtr<ID3D11Texture2D> eyes;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = desc.Height = 32;
    desc.ArraySize = 2;
    desc.MipLevels = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    check(g.device->CreateTexture2D(&desc, nullptr, &eyes), "Eyes");
    okvr::UiSurface page;
    page.captureId = OKVR_BOOK_ID;
    page.widthPixels = okvr::bookWidth;
    page.heightPixels = okvr::bookHeight;
    page.widthMeters = page.heightMeters = 2;
    okvr::WristState text;
    text.book = true;
    okvr::Mat4 identity[2]{};
    for (auto& eye : identity)
        for (int i = 0; i < 4; ++i)
            eye.m[i][i] = 1;
    const auto frame = [&] {
        renderer.beginFrame(identity, nullptr);
        renderer.compositeUi(eyes.Get(), identity, std::vector<okvr::UiDraw>{{page, {}, &text}});
        return renderer.uiSurfaceReady(page.captureId);
    };
    int frames = 0;
    while (!frame()) {
        require(++frames < 2000, "The page was never painted");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    text.hover = 1;
    for (int i = 0; i < 50; ++i) {
        require(frame(), "The page vanished while it was painted again");
        require(renderer.uiSurfaceReady(page.captureId, &text),
            "A highlight blocked the keys on an unchanged page");
    }
    const auto first = text;
    text.page = okvr::SquadPage;
    require(!renderer.uiSurfaceReady(page.captureId, &text),
        "A new page accepted a press through the old lettering");
    while (!renderer.uiSurfaceReady(page.captureId, &text)) {
        require(frame() && ++frames < 4000, "The visible page never caught up to the keys");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    require(!renderer.uiSurfaceReady(page.captureId, &first), "The old page remained actionable");
}

// Magnify a small patch of the bracer and map. Project it to different
// halves of the two layers, then turn the needle and move the destination
// without changing a single pixel in the painted texture.
void liveNavigation(Gpu& g) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = desc.Height = 32;
    desc.ArraySize = 2;
    desc.MipLevels = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> eyes;
    ComPtr<ID3D11RenderTargetView> out;
    check(g.device->CreateTexture2D(&desc, nullptr, &eyes), "Navigation eyes");
    check(g.device->CreateRenderTargetView(eyes.Get(), nullptr, &out), "Navigation layers");
    okvr::Mat4 view[2]{};
    for (auto& matrix : view)
        for (int i = 0; i < 4; ++i)
            matrix.m[i][i] = 1;
    view[0].m[0][3] = -.5f;
    view[1].m[0][3] = .5f;
    const auto samples = [&](bool instanced) {
        okvr::UiRenderer renderer(g.device.Get(), std::launch::deferred, instanced);
        std::vector<uint32_t> colors;
        // Deliberately offset lens centres. A vignette around the middle
        // pixel of each layer would obscure the same forward direction.
        okvr::Mat4 asymmetric[2];
        for (unsigned i = 0; i < 2; ++i) {
            const okvr::Fov lens{i ? -.27f : -1.08f, i ? 1.08f : .27f, .8f, -.8f};
            asymmetric[i] = multiply(
                projection(lens, .03f, 100.f, true), okvr::view({{i ? .032f : -.032f, 0, 0}, {}}));
        }
        const float white[4] = {1, 1, 1, 1};
        g.context->ClearRenderTargetView(out.Get(), white);
        renderer.beginFrame();
        renderer.composite(eyes.Get(), asymmetric, {}, nullptr, nullptr, {{0, 0, -1}, .96f});
        for (unsigned i = 0; i < 2; ++i) {
            const auto middle = g.pixel(eyes.Get(), i, i ? 4 : 27, 16);
            const auto rim = g.pixel(eyes.Get(), i, i ? 31 : 0, 16);
            require(middle == 0xffffffff && (rim & 255) < 28 && (rim >> 24) == 255,
                "The moving vignette covered the gaze or missed the lens edge");
            colors.push_back(rim);
        }
        g.context->ClearRenderTargetView(out.Get(), white);
        renderer.beginFrame();
        renderer.composite(eyes.Get(), asymmetric, std::vector<okvr::UiDraw>{});
        for (unsigned i = 0; i < 2; ++i)
            require(g.pixel(eyes.Get(), i, i ? 31 : 0, 16) == 0xffffffff,
                "An idle frame inherited a motion vignette");
        for (bool map : {false, true}) {
            okvr::UiSurface s;
            s.shape = map ? okvr::Shape::Map : okvr::Shape::Bracer;
            s.id = s.captureId = map ? OKVR_MAP_ID : OKVR_WRIST_ID;
            s.widthMeters = s.heightMeters = 1;
            s.widthPixels = map ? okvr::mapWidth : okvr::wristWidth;
            s.heightPixels = map ? okvr::mapHeight : okvr::wristHeight;
            auto patch = std::make_shared<okvr::Mesh>();
            for (int corner : {0, 1, 2, 2, 1, 3}) {
                const float x = float(corner & 1) - .5f, y = float(corner >> 1) - .5f;
                patch->push_back({{x, -y, .5f}, ((map ? 428 : 705) + 16 * x) / s.widthPixels,
                    ((map ? 400 : 90) + 16 * y) / s.heightPixels, 0});
            }
            s.mesh = patch;
            okvr::WristState face;
            if (map)
                face.map = std::make_shared<okvr::MapSheet>();
            face.pinMeters = 300;
            for (bool moved : {false, true}) {
                if (map)
                    s.course = {100, 100, moved ? 700.f : 400.f, 400, 1};
                else
                    s.needle = {0, moved ? -1.f : 1.f};
                renderer.beginFrame();
                const float empty[4]{};
                g.context->ClearRenderTargetView(out.Get(), empty);
                renderer.composite(eyes.Get(), view, std::vector<okvr::UiDraw>{{s, {}, &face}});
                for (unsigned eye = 0; eye < 2; ++eye) {
                    const unsigned x = eye ? 24 : 8;
                    const auto color = g.pixel(eyes.Get(), eye, x, 16);
                    require((color >> 24) == 255 && !g.pixel(eyes.Get(), eye, 32 - x, 16),
                        "Navigation appeared in the wrong eye or at the wrong projection");
                    if (moved)
                        require(
                            color != colors[colors.size() - 2], "Navigation froze on a repaint");
                    colors.push_back(color);
                }
            }
        }
        return colors;
    };
    require(samples(false) == samples(true), "Vertex and geometry stereo navigation disagree");
}

// What the game would read back from the pipeline.
struct NativeState {
    ComPtr<ID3D11RenderTargetView> color;
    ComPtr<ID3D11DepthStencilView> depth;
    ComPtr<ID3D11ShaderResourceView> resources[3];
    ComPtr<ID3D11PixelShader> pixel;
    ComPtr<ID3D11GeometryShader> geometry;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11Buffer> vertexConstants, geometryConstants;

    explicit NativeState(ID3D11DeviceContext* context) {
        context->OMGetRenderTargets(1, &color, &depth);
        context->PSGetShaderResources(0, 3, resources[0].GetAddressOf());
        context->PSGetShader(&pixel, nullptr, nullptr);
        context->GSGetShader(&geometry, nullptr, nullptr);
        context->PSGetConstantBuffers(13, 1, &constants);
        context->VSGetShader(&vertex, nullptr, nullptr);
        context->VSGetConstantBuffers(13, 1, &vertexConstants);
        context->GSGetConstantBuffers(13, 1, &geometryConstants);
    }

    bool operator==(const NativeState& o) const {
        return color == o.color && depth == o.depth && resources[0] == o.resources[0]
            && resources[1] == o.resources[1] && resources[2] == o.resources[2] && pixel == o.pixel
            && geometry == o.geometry && constants == o.constants && vertex == o.vertex
            && vertexConstants == o.vertexConstants && geometryConstants == o.geometryConstants;
    }
};

// The game sets only what differs from its previous draw. Everything it left
// alone must still count as its own state, both for the draw and afterwards.
void changesBetweenDraws(Gpu& g) {
    const float redColor[4]{1, 0, 0, 1}, blueColor[4]{0, 0, 1, 1};
    auto first = g.surface(), second = g.surface(), redImage = g.surface(), blueImage = g.surface(),
         depth = g.surface(true);
    ComPtr<ID3D11Buffer> constants;
    const D3D11_BUFFER_DESC desc{16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER};
    check(g.device->CreateBuffer(&desc, nullptr, &constants), "Constants of the game");
    g.begin();
    for (auto* image : {&first, &second, &depth})
        g.clear(*image);
    g.clear(redImage, redColor);
    g.clear(blueImage, blueColor);
    const auto drawKept = [&](okvr::StereoPass pass = okvr::StereoPass::Screen) {
        const bool before = std::exchange(g.keepBound, true);
        g.draw(pass);
        g.keepBound = before;
    };
    const auto useImage = [&](unsigned slot, const Surface& image) {
        g.context->PSSetShaderResources(slot, 1, image.srv.GetAddressOf());
    };
    g.target(first, &depth);
    g.shaders(full, post);
    g.context->PSSetConstantBuffers(13, 1, constants.GetAddressOf());
    useImage(0, redImage);
    useImage(2, blueImage);
    NativeState expected(g.context.Get());

    drawKept();
    drawKept(); // Nothing changed.
    useImage(0, blueImage);
    drawKept(); // Only the image changed.
    g.expect(first, 1, 16, 16, 0xffff0000, "New image under a kept shader and target");

    g.context->OMSetRenderTargets(1, second.rtv.GetAddressOf(), depth.dsv.Get());
    drawKept(); // Only the target changed.
    g.expect(second, 0, 16, 16, 0xffff0000, "New target under a kept image");
    g.expect(first, 0, 16, 16, 0xffff0000, "The previous target is left alone");

    // The first target now becomes the image, as in any chain of effects.
    g.context->OMSetRenderTargets(1, redImage.rtv.GetAddressOf(), depth.dsv.Get());
    useImage(0, first);
    drawKept();
    g.expect(redImage, 1, 16, 16, 0xffff0000, "A drawn target can be read by the next draw");

    g.renderer->restore();
    expected.color = redImage.rtv;
    expected.resources[0] = first.srv;
    require(expected == NativeState(g.context.Get()), "The game's own state after kept draws");
    g.renderer->restore();
    require(expected == NativeState(g.context.Get()), "Restoring again changes nothing");

    // A shared draw must write the game's target, not the eyes'.
    g.target(first);
    g.shaders(full, green);
    drawKept();
    drawKept(okvr::StereoPass::Shared);
    require(!g.renderer->stereoTexture(first.texture.Get()), "A shared draw after a kept one");
    ID3D11Buffer* none = nullptr;
    g.context->PSSetConstantBuffers(13, 1, &none);

    // A failure outside a draw also hands the game its own targets.
    if (!g.intercepted)
        return;
    drawKept();
    g.context->ResolveSubresource(
        second.texture.Get(), 0, redImage.texture.Get(), 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    ComPtr<ID3D11RenderTargetView> bound;
    g.context->OMGetRenderTargets(1, &bound, nullptr);
    require(okvr::stereoHooksFailed() && bound == first.rtv, "Eye targets outlived a failure");
    okvr::endStereoHooks();
    g.begin();
}
} // namespace

int main(int argc, char** argv) {
    try {
        const std::vector<std::string> options(argv + 1, argv + argc);
        const auto wants = [&](const char* option) {
            return std::find(options.begin(), options.end(), option) != options.end();
        };
        Gpu g(wants("--hooks"), wants("--keep-bound"));
        auto geometry = g.surface(), depth = g.surface(true), lighting = g.surface(),
             history = g.surface();
        g.begin(.5f);
        g.clear(geometry);
        g.clear(depth);
        g.target(geometry, &depth);
        g.shaders(smallTriangle, red);
        g.draw(okvr::StereoPass::World);
        g.expect(geometry, 0, 8, 16, 0xff0000ff, "World left layer");
        g.expect(geometry, 1, 24, 16, 0xff0000ff, "World right layer");
        g.expect(geometry, 0, 24, 16, 0, "Left eye has separate geometry");
        g.expect(geometry, 1, 8, 16, 0, "Right eye has separate geometry");
        g.clear(lighting);
        g.target(lighting);
        auto srv = geometry.srv.Get();
        g.context->PSSetShaderResources(0, 1, &srv);
        g.shaders(full, post);
        g.draw(okvr::StereoPass::Screen);
        g.expect(lighting, 0, 8, 16, 0xff0000ff, "Postprocess follows left GBuffer");
        g.expect(lighting, 1, 24, 16, 0xff0000ff, "Postprocess follows right GBuffer");
        g.expect(lighting, 0, 24, 16, 0, "Postprocess does not mix eye layers");
        g.expect(lighting, 1, 8, 16, 0, "Postprocess does not repeat left eye");
        require(g.calls == 2 && g.renderer->stats().draws == 2,
            "Exactly one original invocation per world and postprocess draw");
        g.context->CopyResource(history.texture.Get(), lighting.texture.Get());
        if (!g.intercepted)
            g.renderer->copied(history.texture.Get(), lighting.texture.Get());
        g.expect(history, 1, 24, 16, 0xff0000ff, "Game history copy carries stereo data");
        // A resource repurposed by a shared pass must sample its new mono
        // contents in both eyes, instead of an earlier stereo allocation.
        g.target(geometry);
        g.shaders(full, green);
        g.draw(okvr::StereoPass::Shared);
        g.target(lighting);
        g.context->PSSetShaderResources(0, 1, &srv);
        g.shaders(full, post);
        g.draw(okvr::StereoPass::Screen);
        for (unsigned eye = 0; eye < 2; ++eye)
            g.expect(
                lighting, eye, 16, 16, 0xff00ff00, "Shared write invalidates stale stereo source");
        // Re-promotion preserves shared contents under a small stereo overlay.
        g.target(geometry);
        g.shaders(smallTriangle, red);
        g.draw(okvr::StereoPass::World);
        g.expect(geometry, 0, 8, 16, 0xff0000ff, "Re-promoted left overlay");
        g.expect(geometry, 1, 24, 16, 0xff0000ff, "Re-promoted right overlay");
        for (unsigned eye = 0; eye < 2; ++eye)
            g.expect(
                geometry, eye, 16, 2, 0xff00ff00, "Shared background retained on re-promotion");
        // Original clear calls must reach already allocated eye color/depth.
        g.begin(0, .1f);
        g.clear(geometry);
        g.clear(depth);
        g.target(geometry, &depth);
        g.shaders(full, red);
        g.draw(okvr::StereoPass::World);
        g.begin();
        g.shaders(full, blue);
        g.draw(okvr::StereoPass::World);
        g.expect(geometry, 0, 16, 16, 0xffff0000, "Depth ordering differs between eyes");
        g.expect(geometry, 1, 16, 16, 0xff0000ff, "Independent right depth retained");
        g.clear(geometry);
        g.clear(depth);
        g.shaders(full, green);
        g.draw(okvr::StereoPass::World);
        for (unsigned eye = 0; eye < 2; ++eye)
            g.expect(
                geometry, eye, 16, 16, 0xff00ff00, "Clear reaches both color and depth layers");
        g.begin();
        g.draw(okvr::StereoPass::World);
        require(g.renderer->stats().resourceAllocations == 0
                && g.renderer->stats().shaderCompilations == 0
                && g.renderer->stats().initializationCopies == 0,
            "Steady-state draw must reuse resources and shaders without eye copies");
        // Feed changing, opaque UI pixels through the original UI draw path,
        // then project that surface over an existing world in both final eyes.
        g.shaders(full, red);
        g.draw(okvr::StereoPass::Ui);
        require(g.renderer->uiReady(), "UI draws produce current content");
        for (unsigned eye = 0; eye < 2; ++eye)
            g.expect(geometry, eye, 16, 16, 0xff00ff00, "UI capture does not overwrite the world");
        okvr::UiSurface panel;
        panel.pose.position = {0, 0, -2};
        panel.widthMeters = panel.heightMeters = 1;
        panel.widthPixels = panel.heightPixels = 32;
        okvr::Mat4 eyes[2];
        for (unsigned i = 0; i < 2; ++i)
            eyes[i] = okvr::multiply(
                okvr::projection({-.785398f, .785398f, .785398f, -.785398f}, .1f, 10, true),
                okvr::view({{i ? .05f : -.05f, 0, 0}, {}}));
        if (g.intercepted)
            okvr::selectStereoRenderer(nullptr, nullptr);
        g.renderer->compositeUi(g.renderer->stereoTexture(geometry.texture.Get()), eyes, panel, {});
        if (g.intercepted)
            okvr::selectStereoRenderer(g.context.Get(), g.renderer.get());
        for (unsigned eye = 0; eye < 2; ++eye) {
            g.expect(geometry, eye, 16, 16, 0xff0000ff, "Live UI content reaches final eyes");
            g.expect(geometry, eye, 1, 16, 0xff00ff00, "World remains around the live panel");
        }
        g.shaders(full, blue);
        g.draw(okvr::StereoPass::Ui);
        if (g.intercepted)
            okvr::selectStereoRenderer(nullptr, nullptr);
        g.renderer->compositeUi(g.renderer->stereoTexture(geometry.texture.Get()), eyes, panel, {});
        if (g.intercepted)
            okvr::selectStereoRenderer(g.context.Get(), g.renderer.get());
        for (unsigned eye = 0; eye < 2; ++eye)
            g.expect(
                geometry, eye, 16, 16, 0xffff0000, "Changed UI content replaces old menu pixels");
        // Two windows occupy identical native screen coordinates. Separate
        // draw scopes must keep their pixels independent when moved in 3D.
        g.renderer->uiDrawScope(17);
        g.shaders(full, red);
        g.draw(okvr::StereoPass::Ui);
        g.renderer->uiDrawScope(18);
        g.shaders(full, blue);
        g.draw(okvr::StereoPass::Ui);
        auto leftPanel = panel, rightPanel = panel;
        leftPanel.captureId = 17;
        leftPanel.pose.position.x = -.75f;
        rightPanel.captureId = 18;
        rightPanel.pose.position.x = .75f;
        leftPanel.cropX = rightPanel.cropX = 8;
        leftPanel.cropWidth = rightPanel.cropWidth = 16;
        leftPanel.cropY = rightPanel.cropY = 8;
        leftPanel.cropHeight = rightPanel.cropHeight = 16;
        if (g.intercepted)
            okvr::selectStereoRenderer(nullptr, nullptr);
        auto finalEyes = g.renderer->stereoTexture(geometry.texture.Get());
        g.renderer->compositeUi(
            finalEyes, eyes, std::vector<okvr::UiDraw>{{leftPanel, {}}, {rightPanel, {}}});
        if (g.intercepted)
            okvr::selectStereoRenderer(g.context.Get(), g.renderer.get());
        for (unsigned eye = 0; eye < 2; ++eye) {
            g.expect(geometry, eye, 10, 16, 0xff0000ff,
                "Moved first window retains only its native pixels");
            g.expect(geometry, eye, 22, 16, 0xffff0000,
                "Moved second window cannot duplicate first window pixels");
        }
        // Reproduce the reported mismatch: the nearer window has the lower
        // capture ID, so ID-order blending used to display the farther one.
        leftPanel.pose.position = {0, 0, -1};
        rightPanel.pose.position = {0, 0, -2};
        require(okvr::uiHit(leftPanel, {}) < okvr::uiHit(rightPanel, {}),
            "Input selects the nearer overlapping window");
        if (g.intercepted)
            okvr::selectStereoRenderer(nullptr, nullptr);
        g.renderer->compositeUi(
            finalEyes, eyes, std::vector<okvr::UiDraw>{{leftPanel, {}}, {rightPanel, {}}});
        if (g.intercepted)
            okvr::selectStereoRenderer(g.context.Get(), g.renderer.get());
        for (unsigned eye = 0; eye < 2; ++eye)
            g.expect(geometry, eye, 16, 16, 0xff0000ff,
                "Visible overlapping window agrees with nearest input in both eyes");
        // Crossing a window through the other also invalidates last batch's
        // depth; ordering must not depend on creation ID or previous position.
        rightPanel.pose.position.z = -.7f;
        if (g.intercepted)
            okvr::selectStereoRenderer(nullptr, nullptr);
        g.renderer->compositeUi(
            finalEyes, eyes, std::vector<okvr::UiDraw>{{rightPanel, {}}, {leftPanel, {}}});
        if (g.intercepted)
            okvr::selectStereoRenderer(g.context.Get(), g.renderer.get());
        for (unsigned eye = 0; eye < 2; ++eye)
            g.expect(geometry, eye, 16, 16, 0xffff0000,
                "Moving a window forward replaces previous overlap depth in both eyes");
        // Malformed nearby panels must neither throw during matrix inversion
        // nor write depth that hides a valid panel's pixels.
        auto invalidPose = leftPanel, invalidPixels = leftPanel, invalidCrop = leftPanel;
        invalidPose.pose.orientation.x = std::numeric_limits<float>::quiet_NaN();
        invalidPixels.pose.position.z = invalidCrop.pose.position.z = -.3f;
        invalidPixels.widthPixels = 0;
        invalidCrop.cropX = invalidCrop.widthPixels;
        if (g.intercepted)
            okvr::selectStereoRenderer(nullptr, nullptr);
        g.renderer->compositeUi(finalEyes, eyes,
            std::vector<okvr::UiDraw>{
                {invalidPose, {}}, {invalidPixels, {}}, {invalidCrop, {}}, {rightPanel, {}}});
        if (g.intercepted)
            okvr::selectStereoRenderer(g.context.Get(), g.renderer.get());
        for (unsigned eye = 0; eye < 2; ++eye)
            g.expect(geometry, eye, 16, 16, 0xffff0000,
                "Invalid UI surfaces cannot obscure valid panels in either eye");
        // The full-screen world surface is closer than this physical object.
        // Its actual geometry should obscure the object but not a flat menu.
        auto prop = panel;
        prop.id = prop.captureId = OKVR_WRIST_ID;
        prop.shape = okvr::Shape::Bracer;
        prop.heightMeters = prop.widthMeters / 2.25f;
        prop.widthPixels = okvr::wristWidth;
        prop.heightPixels = okvr::wristHeight;
        okvr::WristState face;
        if (g.intercepted)
            okvr::selectStereoRenderer(nullptr, nullptr);
        g.renderer->compositeUi(finalEyes, eyes, std::vector<okvr::UiDraw>{{prop, {}, &face}});
        if (g.intercepted)
            okvr::selectStereoRenderer(g.context.Get(), g.renderer.get());
        require(g.renderer->stats().gearDepth, "Missing current scene depth");
        for (unsigned eye = 0; eye < 2; ++eye)
            g.expect(geometry, eye, 16, 16, 0xffff0000, "World depth should hide physical gear");
        // An open book is read in front of furniture, but the reader's own
        // hand still passes in front of the page. Half depth lies at -.2 m.
        auto page = prop;
        page.shape = okvr::Shape::Book;
        page.id = page.captureId = OKVR_BOOK_ID;
        page.widthPixels = okvr::bookWidth;
        page.heightPixels = okvr::bookHeight;
        page.heightMeters = page.widthMeters / 1.5f;
        okvr::WristState text;
        text.book = true;
        okvr::UiArms arms;
        auto look = [&](bool hidden, const char* what) {
            if (g.intercepted)
                okvr::selectStereoRenderer(nullptr, nullptr);
            g.renderer->compositeUi(
                finalEyes, eyes, std::vector<okvr::UiDraw>{{page, {}, &text}}, &arms);
            if (g.intercepted)
                okvr::selectStereoRenderer(g.context.Get(), g.renderer.get());
            for (unsigned eye = 0; eye < 2; ++eye)
                require((g.pixel(finalEyes, eye, 16, 16) == 0xffff0000) == hidden, what);
        };
        arms.arm[1] = {{0, -.3f, -.15f}, {0, -.02f, -.2f}, {0, .1f, -.2f}, true};
        look(true, "The player's hand vanished behind a page");
        arms.arm[1].valid = false;
        look(false, "Furniture cut through an open book");
        if (g.intercepted)
            okvr::selectStereoRenderer(nullptr, nullptr);
        g.renderer->compositeUi(finalEyes, eyes, std::vector<okvr::UiDraw>{{rightPanel, {}}});
        if (g.intercepted)
            okvr::selectStereoRenderer(g.context.Get(), g.renderer.get());
        g.clear(depth);
        auto bracer = panel;
        bracer.shape = okvr::Shape::Bracer;
        bracer.id = bracer.captureId = OKVR_WRIST_ID;
        bracer.widthPixels = okvr::wristWidth;
        bracer.heightPixels = okvr::wristHeight;
        bracer.heightMeters = bracer.widthMeters / 2.25f;
        okvr::WristState vitals;
        vitals.hunger = 216;
        vitals.blood = 74;
        if (g.intercepted)
            okvr::selectStereoRenderer(nullptr, nullptr);
        g.renderer->compositeUi(finalEyes, eyes, std::vector<okvr::UiDraw>{{bracer, {}, &vitals}});
        if (g.intercepted)
            okvr::selectStereoRenderer(g.context.Get(), g.renderer.get());
        for (unsigned eye = 0; eye < 2; ++eye) {
            const uint32_t c = g.pixel(finalEyes, eye, 16, 16);
            require(c != 0xffff0000 && c != 0xff0000ff && (c >> 24) == 255,
                "The bracer must render opaque artwork in both eyes");
        }
        // A menu-only frame has no stereo world draw. It still needs its
        // current native background and captured UI to reach the compositor.
        g.begin();
        g.target(lighting);
        g.shaders(full, green);
        g.draw(okvr::StereoPass::Shared);
        require(!g.renderer->uiSurfaceReady(17) && !g.renderer->uiSurfaceReady(18),
            "Closed or undrawn windows cannot submit stale pixels");
        require(!g.renderer->menuBackdrop(lighting.texture.Get()),
            "Menu backdrop requires a current GUI draw");
        g.shaders(full, red);
        g.draw(okvr::StereoPass::Ui);
        require(g.renderer->menuBackdrop(lighting.texture.Get()) != nullptr,
            "Menu-only GUI can be presented");
        for (unsigned eye = 0; eye < 2; ++eye)
            g.expect(lighting, eye, 16, 16, 0xff080605,
                "Menu surround cannot repeat the desktop mirror");
        g.renderer->reset();
        require(!g.renderer->uiReady(), "Reset discards captured GUI readiness and references");
        g.begin();
        require(!g.renderer->uiReady(), "Missing UI draw cannot reuse stale menu content");
        skyCoverage(g);
        atmosphereEyeRays(g);
        frameLightingIsolation(g);
        cachedSourceTransitions(g);
        streamedTextureLifetime(g);
        frameLightingFreshness(g);
        changesBetweenDraws(g);
        artArrivesLate(g);
        if (!g.intercepted)
            liveNavigation(g);
        const auto before = g.calls;
        g.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
        bool rejected = false;
        try {
            g.draw(okvr::StereoPass::World);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        require(rejected && g.calls == before + (g.intercepted ? 1 : 0),
            "Unsupported primitive rejects stereo, with exactly one fallback draw through hooks");
        g.renderer->reset();
        require(!g.renderer->stereoTexture(geometry.texture.Get()),
            "Resize reset releases stereo mappings");
        std::cout << "Automatic mono-to-stereo targets, postprocess linkage, shared resource "
                     "invalidation, depth, clears, copies, state restoration and steady-state "
                     "reuse passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
