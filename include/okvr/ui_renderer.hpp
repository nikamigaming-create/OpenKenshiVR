// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ui_interaction.hpp"
#include "wrist.hpp"
#include <d3d11.h>
#include <future>
#include <memory>
#include <vector>

namespace okvr {
struct UiDraw {
    UiSurface surface;
    UiPointerResult pointer;
    const WristState* wrist{};
};

struct VignetteDraw {
    Vec3 forward{0, 0, -1}; // Head forward in the same LOCAL space as the panels
    float opacity{};
};

class UiRenderer {
public:
    // Art is painted and textures are read by workers, unless deferred.
    UiRenderer(ID3D11Device* device, std::launch work, bool allowInstancing = true);
    ~UiRenderer();
    void beginFrame();
    void reset();
    void select(uint64_t surfaceId);
    void draw(void (*invoke)(void*), void* argument);
    // Whether anything, or this surface, was drawn since beginFrame.
    bool ready() const;
    // With controls, also require the displayed layout to match them.
    bool ready(uint64_t surfaceId, const WristState* controls = nullptr) const;
    void composite(ID3D11Texture2D* eyes, const Mat4 (&eyeVP)[2], const UiSurface& surface,
        const UiPointerResult& pointer);
    void composite(ID3D11Texture2D* eyes, const Mat4 (&eyeVP)[2], const std::vector<UiDraw>& panels,
        ID3D11ShaderResourceView* sceneDepth = nullptr, const UiArms* arms = nullptr,
        VignetteDraw vignette = {});

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace okvr
