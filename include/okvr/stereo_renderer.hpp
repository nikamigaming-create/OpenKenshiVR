// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <d3d11.h>
#include <cstdint>
#include <memory>
#include "math.hpp"
#include "ui_interaction.hpp"
#include "ui_renderer.hpp"
#include "shader_stereo.hpp"

namespace okvr {
enum class StereoPass { Shared, World, Screen, Ui };

struct StereoRenderStats {
    uint64_t draws{}, worldDraws{}, screenDraws{}, sharedDraws{}, uiDraws{};
    uint64_t resourceAllocations{}, shaderCompilations{}, initializationCopies{}, copyOperations{};
    bool gearDepth{};
};

// Attach the original bytecode when the device creates a shader. Its lifetime
// then follows the shader, including creations on other loader threads.
void rememberShader(ID3D11DeviceChild* shader, const void* bytes, size_t length);

// One original draw is redirected into both eye layers. This class does not
// replay the scene, generate input, present a window, or read images to the CPU.
// Call on the immediate rendering thread; the caller owns exception recovery.
class StereoRenderer {
public:
    // Panel art is made by workers, unless their work is deferred.
    explicit StereoRenderer(ID3D11Device* device, std::launch panelWork = std::launch::async);
    ~StereoRenderer();
    StereoRenderer(const StereoRenderer&) = delete;
    StereoRenderer& operator=(const StereoRenderer&) = delete;
    void beginFrame(const Mat4 (&clipDelta)[2], const StereoLightingGeometry* geometry = nullptr);
    void passLabels(const char* vertex, const char* pixel);
    // invoke must make exactly the original draw call, without intercepting it
    // again. For Shared it is forwarded unchanged and writes invalidate stereo.
    // World and Screen leave the eye targets bound for the next such draw.
    void draw(StereoPass pass, void (*invoke)(void*), void* argument);
    // Gives the game its own pipeline state back. Shared and Ui draws and
    // failed draws do so by themselves.
    void restore() noexcept;
    // Notify after the game's original clear. Existing eye views are cleared
    // too; first-use allocation preserves the original resource on the GPU.
    void cleared(ID3D11RenderTargetView* view, const float color[4]);
    void cleared(ID3D11DepthStencilView* view, UINT flags, float depth, UINT8 stencil);
    void copied(ID3D11Resource* destination, ID3D11Resource* source);
    void copiedRegion(ID3D11Resource* destination, UINT subresource, UINT x, UINT y, UINT z,
        ID3D11Resource* source, UINT sourceSubresource, const D3D11_BOX* box);
    void updated(ID3D11Resource* destination);
    void generatedMips(ID3D11ShaderResourceView* view);
    // Live MyGUI pixels are captured from their original draw calls. UI is
    // composited once into both final eyes using the same panel as raycasts.
    bool uiReady() const;
    void compositeUi(ID3D11Texture2D* eyes, const Mat4 (&eyeVP)[2], const UiSurface& surface,
        const UiPointerResult& pointer);
    void compositeUi(ID3D11Texture2D* eyes, const Mat4 (&eyeVP)[2],
        const std::vector<UiDraw>& panels, const UiArms* arms = nullptr,
        VignetteDraw vignette = {});
    void uiDrawScope(uint64_t surfaceId);
    bool uiSurfaceReady(uint64_t surfaceId, const WristState* controls = nullptr) const;
    // Borrowed pointer, valid while this renderer owns the original resource.
    ID3D11Texture2D* stereoTexture(ID3D11Texture2D* original) const;
    // Menu-only surround behind the game's live panel. Never reuse the flat
    // mirror as a background or use this to certify a loaded stereo world.
    ID3D11Texture2D* menuBackdrop(ID3D11Texture2D* original);
    // Explicitly release resource/shader caches before resize or device loss.
    void reset();
    const StereoRenderStats& stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace okvr
