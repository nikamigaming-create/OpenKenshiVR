// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/stereo_renderer.hpp"
#include "d3d_check.hpp"
#include "eye_targets.hpp"
#include "okvr/render_diagnostic.hpp"
#include "shader_cache.hpp"
#include "stereo_bindings.hpp"
#include <array>

namespace okvr {
using Microsoft::WRL::ComPtr;

namespace {
ComPtr<ID3D11Texture2D> asTexture(ID3D11Resource* resource) {
    ComPtr<ID3D11Texture2D> texture;
    if (resource)
        resource->QueryInterface(IID_PPV_ARGS(&texture));
    return texture;
}
} // namespace

struct StereoRenderer::Impl {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    StereoRenderStats stats;
    StereoBindings bindings;
    RenderDiagnostic diagnostic;
    UiRenderer ui;
    EyeTargets targets;
    ShaderCache shaders;
    ShaderCache::DepthUse depthUse;
    ComPtr<ID3D11Buffer> transforms, pixelConstantBuffer;
    StereoPixelConstants pixelConstants{};
    bool lightingGeometry = false, pixelConstantsUploaded = false;

    // The eye textures which one draw writes.
    struct Written {
        std::array<EyeTargets::Target*, Bindings::colorCount + 1> targets{};
        unsigned count = 0;

        void add(EyeTargets::Target* target) { targets[count++] = target; }
    };

    static ComPtr<ID3D11DeviceContext> immediateContext(ID3D11Device* device) {
        if (!device || device->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0)
            throw std::invalid_argument("Stereo requires a D3D11 feature-level 11 device");
        ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(&context);
        return context;
    }

    Impl(ID3D11Device* d, std::launch panelWork)
        : device(d), context(immediateContext(d)), bindings(context.Get()), ui(d, panelWork),
          targets(d, context.Get(), stats), shaders(d, stats.shaderCompilations) {
        D3D11_BUFFER_DESC desc{};
        desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        desc.ByteWidth = sizeof(Mat4[2]);
        check(d->CreateBuffer(&desc, nullptr, &transforms), "Stereo transform constants");
        desc.ByteWidth = sizeof(StereoPixelConstants);
        check(d->CreateBuffer(&desc, nullptr, &pixelConstantBuffer),
            "Stereo resource and lighting constants");
    }

    void drawUi(void (*invoke)(void*), void* argument) {
        bindings.restore();
        diagnostic.before(context.Get(), unsigned(StereoPass::Ui));
        ui.draw(invoke, argument);
        ++stats.uiDraws;
    }

    void invalidate(ID3D11View* view) {
        if (!view)
            return;
        ComPtr<ID3D11Resource> resource;
        view->GetResource(&resource);
        const auto texture = asTexture(resource.Get());
        auto target = texture ? targets.find(texture.Get()) : nullptr;
        if (!target)
            return;
        target->writtenFlat();
        target->worldDepthDraws = 0;
    }

    void drawShared(void (*invoke)(void*), void* argument) {
        bindings.restore();
        diagnostic.before(context.Get(), unsigned(StereoPass::Shared));
        std::array<ID3D11RenderTargetView*, Bindings::colorCount> colors{};
        ComPtr<ID3D11DepthStencilView> depth;
        context->OMGetRenderTargets(Bindings::colorCount, colors.data(), &depth);
        for (auto view : colors) {
            invalidate(view);
            if (view)
                view->Release();
        }
        invalidate(depth.Get());
        invoke(argument);
        ++stats.sharedDraws;
    }

    // Points the outputs at both eyes.
    Written redirectOutputs(const Bindings& native, Bindings& stereo, bool screenSpace) {
        Written written;
        for (unsigned i = 0; i < Bindings::colorCount; ++i)
            if (native.colors[i]) {
                const auto& output = targets.output(native.colors[i]);
                stereo.colors[i] = output.eyes.Get();
                written.add(output.target);
            }
        if (native.depth) {
            const auto& output = targets.output(native.depth);
            stereo.depth = output.eyes.Get();
            written.add(output.target);
            if (!screenSpace)
                output.target->countWorldDepthDraw(targets.frame());
        }
        if (!written.count)
            throw std::runtime_error("Stereo draw has no color or depth target");
        return written;
    }

    // Points the slots which the pixel shader reads as arrays at array views.
    // Returns the slots which hold a different image for each eye.
    uint32_t redirectInputs(const Bindings& native, Bindings& stereo, uint32_t arraySlots) {
        uint32_t layered = 0;
        stereo.resources = native.resources;
        for (unsigned i = 0; i < Bindings::resourceCount; ++i)
            if (arraySlots & (1u << i)) {
                const auto input = targets.input(native.resources[i]);
                stereo.resources[i] = input.view;
                if (input.stereo)
                    layered |= 1u << i;
            }
        return layered;
    }

    // Eye geometry changes at beginFrame; within this frame only the layer
    // bits change.
    void uploadPixelConstants(uint32_t layered) {
        if (pixelConstantsUploaded && pixelConstants.layerMask[0] == layered)
            return;
        pixelConstants.layerMask[0] = layered;
        context->UpdateSubresource(pixelConstantBuffer.Get(), 0, nullptr, &pixelConstants, 0, 0);
        pixelConstantsUploaded = true;
    }

    void drawStereo(StereoPass pass, void (*invoke)(void*), void* argument) {
        if ((depthUse.deferredLighting || depthUse.atmosphereFog) && !lightingGeometry)
            throw std::runtime_error("Deferred lighting or atmosphere has no current eye geometry");
        const bool screenSpace = pass == StereoPass::Screen;
        const auto& native = bindings.read();

        // All fallible creation/validation happens before changing the state.
        const auto geometry = shaders.geometry(bindings.vertex(), screenSpace);
        const auto pixel = shaders.pixel(native.pixel, geometry.eye, depthUse);
        Bindings stereo;
        stereo.geometry = geometry.shader;
        stereo.pixel = pixel.shader;
        stereo.geometryConstants = transforms.Get();
        stereo.pixelConstants = pixelConstantBuffer.Get();
        const auto written = redirectOutputs(native, stereo, screenSpace);
        uploadPixelConstants(redirectInputs(native, stereo, pixel.arraySlots));

        bindings.replace(stereo);
        diagnostic.before(context.Get(), unsigned(pass), bindings.vertex(), native.pixel);
        invoke(argument);
        diagnostic.after(context.Get());

        for (unsigned i = 0; i < written.count; ++i)
            written.targets[i]->writtenInStereo(targets.frame());
        ++stats.draws;
        ++(screenSpace ? stats.screenDraws : stats.worldDraws);
    }
};

StereoRenderer::StereoRenderer(ID3D11Device* device, std::launch panelWork)
    : impl_(std::make_unique<Impl>(device, panelWork)) {}

StereoRenderer::~StereoRenderer() = default;

void StereoRenderer::beginFrame(
    const Mat4 (&clipDelta)[2], const StereoLightingGeometry* geometry) {
    auto& p = *impl_;
    p.bindings.restore();
    p.stats = {};
    p.targets.beginFrame();
    p.ui.beginFrame();
    // Native program labels describe this frame's scopes. A loading/menu
    // transition may start drawing before publishing another pixel label.
    p.depthUse = {};
    p.pixelConstantsUploaded = false;
    p.lightingGeometry = geometry != nullptr;
    if (geometry)
        p.pixelConstants.geometry = *geometry;
    p.diagnostic.begin(p.targets.frame(), clipDelta, sizeof(clipDelta));
    p.context->UpdateSubresource(p.transforms.Get(), 0, nullptr, clipDelta, 0, 0);
}

void StereoRenderer::passLabels(const char* vertex, const char* pixel) {
    impl_->diagnostic.labels(vertex, pixel);
    if (pixel)
        impl_->depthUse = {isDeferredLightingProgram(pixel), isAtmosphereFogProgram(pixel)};
}

void StereoRenderer::draw(StereoPass pass, void (*invoke)(void*), void* argument) {
    if (!invoke)
        throw std::invalid_argument("Missing original draw");
    if (pass == StereoPass::Ui)
        impl_->drawUi(invoke, argument);
    else if (pass == StereoPass::Shared)
        impl_->drawShared(invoke, argument);
    else
        try {
            impl_->drawStereo(pass, invoke, argument);
        } catch (...) {
            impl_->bindings.restore();
            throw;
        }
}

void StereoRenderer::restore() noexcept {
    impl_->bindings.restore();
}

// A clear may use a new mip/view of an existing texture. Resolve that view,
// rather than only clearing the particular view first seen by draw().
void StereoRenderer::cleared(ID3D11RenderTargetView* original, const float color[4]) {
    auto& p = *impl_;
    if (original && p.targets.find(original))
        p.context->ClearRenderTargetView(p.targets.output(original).eyes.Get(), color);
}

void StereoRenderer::cleared(
    ID3D11DepthStencilView* original, UINT flags, float depth, UINT8 stencil) {
    auto& p = *impl_;
    if (!original || !p.targets.find(original))
        return;
    const auto& output = p.targets.output(original);
    p.context->ClearDepthStencilView(output.eyes.Get(), flags, depth, stencil);
    if (flags & D3D11_CLEAR_DEPTH)
        output.target->worldDepthDraws = 0;
}

void StereoRenderer::copied(ID3D11Resource* destination, ID3D11Resource* source) {
    auto& p = *impl_;
    const auto to = asTexture(destination), from = asTexture(source);
    if (!to || !from)
        return;
    const auto eyes = p.targets.find(from.Get());
    if (!eyes || !eyes->written)
        return updated(destination);
    auto& target = p.targets.promote(to.Get());
    p.context->CopyResource(target.eyes.Get(), eyes->eyes.Get());
    target.writtenInStereo(p.targets.frame());
    ++p.stats.copyOperations;
}

void StereoRenderer::copiedRegion(ID3D11Resource* destination, UINT subresource, UINT x, UINT y,
    UINT z, ID3D11Resource* source, UINT sourceSubresource, const D3D11_BOX* box) {
    auto& p = *impl_;
    const auto to = asTexture(destination), from = asTexture(source);
    if (!to || !from)
        return;
    const auto eyes = p.targets.find(from.Get());
    if (!eyes || !eyes->written)
        return updated(destination);
    auto& target = p.targets.promote(to.Get());
    const auto mips = target.desc.MipLevels, sourceMips = eyes->desc.MipLevels;
    if (subresource >= mips || sourceSubresource >= sourceMips)
        throw std::runtime_error("Stereo copy subresource exceeds original 2D mip range");
    for (unsigned eye = 0; eye < 2; ++eye) {
        p.context->CopySubresourceRegion(target.eyes.Get(),
            D3D11CalcSubresource(subresource, eye, mips), x, y, z, eyes->eyes.Get(),
            D3D11CalcSubresource(sourceSubresource, eye, sourceMips), box);
        ++p.stats.copyOperations;
    }
    target.writtenInStereo(p.targets.frame());
}

void StereoRenderer::updated(ID3D11Resource* destination) {
    if (const auto texture = asTexture(destination))
        if (auto target = impl_->targets.find(texture.Get()))
            target->writtenFlat();
}

void StereoRenderer::generatedMips(ID3D11ShaderResourceView* original) {
    if (!original)
        return;
    auto& p = *impl_;
    const auto target = p.targets.find(original);
    if (target && target->written)
        p.context->GenerateMips(p.targets.input(original).view);
}

ID3D11Texture2D* StereoRenderer::stereoTexture(ID3D11Texture2D* original) const {
    const auto target = impl_->targets.find(original);
    const bool current = target && target->written && target->lastFrame == impl_->targets.frame();
    return current ? target->eyes.Get() : nullptr;
}

ID3D11Texture2D* StereoRenderer::menuBackdrop(ID3D11Texture2D* original) {
    auto& p = *impl_;
    if (!p.ui.ready())
        return nullptr;
    // The flat backbuffer may contain last frame's mirror, including the menu
    // itself. Clear a neutral surround so it cannot recursively reappear.
    auto& target = p.targets.promote(original);
    if (!target.menuSurround)
        check(p.device->CreateRenderTargetView(target.eyes.Get(), nullptr, &target.menuSurround),
            "Menu surround target");
    const float surround[4]{.018f, .024f, .033f, 1.f};
    p.context->ClearRenderTargetView(target.menuSurround.Get(), surround);
    target.writtenInStereo(p.targets.frame());
    return target.eyes.Get();
}

void StereoRenderer::reset() {
    auto& p = *impl_;
    p.bindings.restore();
    p.ui.reset();
    p.targets.clear();
    p.shaders.clear();
    p.stats = {};
    p.depthUse = {};
    p.lightingGeometry = false;
    p.pixelConstantsUploaded = false;
    p.pixelConstants = {};
}

const StereoRenderStats& StereoRenderer::stats() const {
    return impl_->stats;
}

bool StereoRenderer::uiReady() const {
    return impl_->ui.ready();
}

void StereoRenderer::compositeUi(ID3D11Texture2D* eyes, const Mat4 (&eyeVP)[2],
    const UiSurface& surface, const UiPointerResult& pointer) {
    impl_->bindings.restore();
    impl_->ui.composite(eyes, eyeVP, surface, pointer);
}

void StereoRenderer::compositeUi(ID3D11Texture2D* eyes, const Mat4 (&eyeVP)[2],
    const std::vector<UiDraw>& panels, const UiArms* arms, VignetteDraw vignette) {
    impl_->bindings.restore();
    ID3D11ShaderResourceView* scene = nullptr;
    if (eyes) {
        D3D11_TEXTURE2D_DESC desc{};
        eyes->GetDesc(&desc);
        scene = impl_->targets.sceneDepth(desc.Width, desc.Height);
    }
    impl_->stats.gearDepth = scene != nullptr;
    impl_->ui.composite(eyes, eyeVP, panels, scene, arms, vignette);
}

void StereoRenderer::uiDrawScope(uint64_t surfaceId) {
    impl_->ui.select(surfaceId);
}

bool StereoRenderer::uiSurfaceReady(uint64_t surfaceId, const WristState* controls) const {
    return impl_->ui.ready(surfaceId, controls);
}
} // namespace okvr
