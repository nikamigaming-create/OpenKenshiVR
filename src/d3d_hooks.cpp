// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/d3d_hooks.hpp"
#include <MinHook.h>
#include <wrl/client.h>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace okvr {
namespace {
using Microsoft::WRL::ComPtr;
using CreateVS = HRESULT(STDMETHODCALLTYPE*)(
    ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11VertexShader**);
using CreatePS = HRESULT(STDMETHODCALLTYPE*)(
    ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11PixelShader**);
using Draw = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT);
using DrawIndexed = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, INT);
using DrawInstanced = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, UINT, UINT);
using DrawIndexedInstanced = void(STDMETHODCALLTYPE*)(
    ID3D11DeviceContext*, UINT, UINT, UINT, INT, UINT);
using DrawIndirect = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Buffer*, UINT);
using DrawAuto = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*);
using ClearRT = void(STDMETHODCALLTYPE*)(
    ID3D11DeviceContext*, ID3D11RenderTargetView*, const FLOAT*);
using ClearDS = void(STDMETHODCALLTYPE*)(
    ID3D11DeviceContext*, ID3D11DepthStencilView*, UINT, FLOAT, UINT8);
using Copy = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*, ID3D11Resource*);
using CopyRegion = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*, UINT, UINT, UINT,
    UINT, ID3D11Resource*, UINT, const D3D11_BOX*);
using Update = void(STDMETHODCALLTYPE*)(
    ID3D11DeviceContext*, ID3D11Resource*, UINT, const D3D11_BOX*, const void*, UINT, UINT);
using Unmap = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*, UINT);
using Generate = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11ShaderResourceView*);
using Resolve = void(STDMETHODCALLTYPE*)(
    ID3D11DeviceContext*, ID3D11Resource*, UINT, ID3D11Resource*, UINT, DXGI_FORMAT);
using Execute = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11CommandList*, BOOL);

struct Hooks {
    CreateVS vs{};
    CreatePS ps{};
    Draw draw{};
    DrawIndexed indexed{};
    DrawInstanced instanced{};
    DrawIndexedInstanced indexedInstanced{};
    DrawIndirect indirect{}, indexedIndirect{};
    DrawAuto automatic{};
    ClearRT clearRT{};
    ClearDS clearDS{};
    Copy copy{};
    CopyRegion copyRegion{};
    Update update{};
    Unmap unmap{};
    Generate generate{};
    Resolve resolve{};
    Execute execute{};
    std::vector<void*> addresses;
} hooks;

struct Routing {
    ID3D11DeviceContext* context{};
    StereoRenderer* renderer{};
    StereoPass pass = StereoPass::Shared;
    bool active = false, inside = false, failed = false;
    std::string failure;
};

// Context ownership is deliberately thread-local. Worker/deferred contexts and
// OpenXR's own work cannot accidentally inherit the game's current pass.
thread_local Routing route;

// Keeps the renderer's own D3D11 calls from being routed again.
class InsideRenderer {
    bool previous_ = std::exchange(route.inside, true);

public:
    InsideRenderer() = default;

    ~InsideRenderer() { route.inside = previous_; }

    InsideRenderer(const InsideRenderer&) = delete;
    InsideRenderer& operator=(const InsideRenderer&) = delete;
};

// Later draws go to the game's own targets again.
void restoreGame() noexcept {
    if (route.renderer)
        route.renderer->restore();
}

// The first failure explains all that follow.
void fail(const char* message) {
    restoreGame();
    if (route.failed)
        return;
    route.failed = true;
    route.failure = message;
}

bool isRouted(ID3D11DeviceContext* context) {
    return context == route.context && route.renderer && !route.inside;
}

template <class F>
void notify(ID3D11DeviceContext* context, F callback) {
    if (!isRouted(context) || route.failed)
        return;
    const InsideRenderer guard;
    try {
        callback();
    } catch (const std::exception& e) {
        fail(e.what());
    }
}

template <class F>
void drawCall(ID3D11DeviceContext* context, F callback) {
    if (!isRouted(context) || !route.active || route.failed) {
        callback();
        return;
    }
    const InsideRenderer guard;
    bool invoked = false;
    auto original = [&] {
        invoked = true;
        callback();
    };
    try {
        route.renderer->draw(
            route.pass, [](void* raw) { (*static_cast<decltype(original)*>(raw))(); }, &original);
    } catch (const std::exception& e) {
        fail(e.what());
        // The renderer restores engine state before propagating an error. Do
        // not skip a game draw, or ever duplicate an already issued draw.
        if (!invoked)
            callback();
    }
}

template <class Shader>
HRESULT rememberCreated(HRESULT result, Shader** shader, const void* code, SIZE_T size) {
    if (SUCCEEDED(result) && shader && *shader) {
        try {
            rememberShader(*shader, code, size);
        } catch (...) { /* Missing metadata rejects stereo at first use. */
        }
    }
    return result;
}

HRESULT STDMETHODCALLTYPE createVS(
    ID3D11Device* d, const void* code, SIZE_T n, ID3D11ClassLinkage* l, ID3D11VertexShader** s) {
    return rememberCreated(hooks.vs(d, code, n, l, s), s, code, n);
}

HRESULT STDMETHODCALLTYPE createPS(
    ID3D11Device* d, const void* code, SIZE_T n, ID3D11ClassLinkage* l, ID3D11PixelShader** s) {
    return rememberCreated(hooks.ps(d, code, n, l, s), s, code, n);
}

void STDMETHODCALLTYPE draw(ID3D11DeviceContext* c, UINT n, UINT first) {
    drawCall(c, [&] { hooks.draw(c, n, first); });
}

void STDMETHODCALLTYPE indexed(ID3D11DeviceContext* c, UINT n, UINT first, INT base) {
    drawCall(c, [&] { hooks.indexed(c, n, first, base); });
}

void STDMETHODCALLTYPE instanced(
    ID3D11DeviceContext* c, UINT n, UINT count, UINT first, UINT instance) {
    drawCall(c, [&] { hooks.instanced(c, n, count, first, instance); });
}

void STDMETHODCALLTYPE indexedInstanced(
    ID3D11DeviceContext* c, UINT n, UINT count, UINT first, INT base, UINT instance) {
    drawCall(c, [&] { hooks.indexedInstanced(c, n, count, first, base, instance); });
}

void STDMETHODCALLTYPE indirect(ID3D11DeviceContext* c, ID3D11Buffer* b, UINT offset) {
    drawCall(c, [&] { hooks.indirect(c, b, offset); });
}

void STDMETHODCALLTYPE indexedIndirect(ID3D11DeviceContext* c, ID3D11Buffer* b, UINT offset) {
    drawCall(c, [&] { hooks.indexedIndirect(c, b, offset); });
}

void STDMETHODCALLTYPE automatic(ID3D11DeviceContext* c) {
    drawCall(c, [&] { hooks.automatic(c); });
}

void STDMETHODCALLTYPE clearRT(
    ID3D11DeviceContext* c, ID3D11RenderTargetView* v, const FLOAT* color) {
    hooks.clearRT(c, v, color);
    notify(c, [&] { route.renderer->cleared(v, color); });
}

void STDMETHODCALLTYPE clearDS(
    ID3D11DeviceContext* c, ID3D11DepthStencilView* v, UINT flags, FLOAT depth, UINT8 stencil) {
    hooks.clearDS(c, v, flags, depth, stencil);
    notify(c, [&] { route.renderer->cleared(v, flags, depth, stencil); });
}

void STDMETHODCALLTYPE copy(ID3D11DeviceContext* c, ID3D11Resource* d, ID3D11Resource* s) {
    hooks.copy(c, d, s);
    notify(c, [&] { route.renderer->copied(d, s); });
}

void STDMETHODCALLTYPE copyRegion(ID3D11DeviceContext* c, ID3D11Resource* d, UINT sub, UINT x,
    UINT y, UINT z, ID3D11Resource* s, UINT src, const D3D11_BOX* box) {
    hooks.copyRegion(c, d, sub, x, y, z, s, src, box);
    notify(c, [&] { route.renderer->copiedRegion(d, sub, x, y, z, s, src, box); });
}

void STDMETHODCALLTYPE update(ID3D11DeviceContext* c, ID3D11Resource* d, UINT sub,
    const D3D11_BOX* box, const void* data, UINT pitch, UINT slice) {
    hooks.update(c, d, sub, box, data, pitch, slice);
    notify(c, [&] { route.renderer->updated(d); });
}

void STDMETHODCALLTYPE unmap(ID3D11DeviceContext* c, ID3D11Resource* r, UINT sub) {
    hooks.unmap(c, r, sub);
    notify(c, [&] { route.renderer->updated(r); });
}

void STDMETHODCALLTYPE generate(ID3D11DeviceContext* c, ID3D11ShaderResourceView* v) {
    hooks.generate(c, v);
    notify(c, [&] { route.renderer->generatedMips(v); });
}

void STDMETHODCALLTYPE resolve(ID3D11DeviceContext* c, ID3D11Resource* d, UINT sub,
    ID3D11Resource* s, UINT src, DXGI_FORMAT format) {
    hooks.resolve(c, d, sub, s, src, format);
    notify(c, [&] {
        route.renderer->updated(d);
        if (route.active)
            fail("MSAA resolve requires a stereo adapter");
    });
}

void STDMETHODCALLTYPE execute(ID3D11DeviceContext* c, ID3D11CommandList* commands, BOOL restore) {
    if (isRouted(c) && route.active)
        fail("Deferred command lists require a stereo replay adapter");
    hooks.execute(c, commands, restore);
}

template <class T>
void hook(void* address, void* replacement, T* original) {
    const auto result = MH_CreateHook(address, replacement, reinterpret_cast<void**>(original));
    if (result != MH_OK)
        throw std::runtime_error(std::string("D3D11 hook creation: ") + MH_StatusToString(result));
    hooks.addresses.push_back(address);
}
} // namespace

void installD3D11Hooks(ID3D11Device* device) {
    if (!hooks.addresses.empty())
        throw std::logic_error("D3D11 hooks already installed");
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    auto d = *reinterpret_cast<void***>(device), c = *reinterpret_cast<void***>(context.Get());
    // Indices are the method order in the Windows SDK's documented COM ABI.
    try {
        hook(d[12], reinterpret_cast<void*>(createVS), &hooks.vs);
        hook(d[15], reinterpret_cast<void*>(createPS), &hooks.ps);
        hook(c[12], reinterpret_cast<void*>(indexed), &hooks.indexed);
        hook(c[13], reinterpret_cast<void*>(draw), &hooks.draw);
        hook(c[20], reinterpret_cast<void*>(indexedInstanced), &hooks.indexedInstanced);
        hook(c[21], reinterpret_cast<void*>(instanced), &hooks.instanced);
        hook(c[38], reinterpret_cast<void*>(automatic), &hooks.automatic);
        hook(c[39], reinterpret_cast<void*>(indexedIndirect), &hooks.indexedIndirect);
        hook(c[40], reinterpret_cast<void*>(indirect), &hooks.indirect);
        hook(c[15], reinterpret_cast<void*>(unmap), &hooks.unmap);
        hook(c[46], reinterpret_cast<void*>(copyRegion), &hooks.copyRegion);
        hook(c[47], reinterpret_cast<void*>(copy), &hooks.copy);
        hook(c[48], reinterpret_cast<void*>(update), &hooks.update);
        hook(c[50], reinterpret_cast<void*>(clearRT), &hooks.clearRT);
        hook(c[53], reinterpret_cast<void*>(clearDS), &hooks.clearDS);
        hook(c[54], reinterpret_cast<void*>(generate), &hooks.generate);
        hook(c[57], reinterpret_cast<void*>(resolve), &hooks.resolve);
        hook(c[58], reinterpret_cast<void*>(execute), &hooks.execute);
        for (auto address : hooks.addresses) {
            auto result = MH_EnableHook(address);
            if (result != MH_OK)
                throw std::runtime_error(
                    std::string("D3D11 hook activation: ") + MH_StatusToString(result));
        }
    } catch (...) {
        stopD3D11Hooks();
        throw;
    }
}

void stopD3D11Hooks() noexcept {
    for (auto address : hooks.addresses) {
        MH_DisableHook(address);
        MH_RemoveHook(address);
    }
    hooks = {};
    route = {};
}

void selectStereoRenderer(ID3D11DeviceContext* context, StereoRenderer* renderer) {
    restoreGame();
    route.context = context;
    route.renderer = renderer;
}

void beginStereoHooks(StereoPass pass) {
    route.active = true;
    route.pass = pass;
    route.failed = false;
    route.failure.clear();
}

void setStereoPass(StereoPass pass) {
    route.pass = pass;
}

void endStereoHooks() noexcept {
    route.active = false;
    restoreGame();
}

bool stereoHooksFailed() {
    return route.failed;
}

const char* stereoHooksFailure() {
    return route.failure.c_str();
}
} // namespace okvr
