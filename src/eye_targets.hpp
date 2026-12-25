// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/stereo_renderer.hpp"
#include <wrl/client.h>
#include <memory>
#include <unordered_map>

namespace okvr {
// A two-slice twin, one slice per eye, for each texture the game renders to,
// and the views which stand in for the game's own.
class EyeTargets {
    template <class T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

public:
    struct Target {
        ComPtr<ID3D11Texture2D> original, eyes;
        D3D11_TEXTURE2D_DESC desc{};

        // Stereo is authoritative only after an accepted write. A shared write
        // invalidates it, so old eye data cannot silently survive resource reuse.
        bool written = false, needsRefresh = false;
        uint64_t lastFrame = 0;

        uint64_t worldFrame = 0;
        unsigned worldDepthDraws = 0;

        ComPtr<ID3D11RenderTargetView> menuSurround;
        ComPtr<ID3D11ShaderResourceView> sceneDepth;

        void writtenInStereo(uint64_t frame) {
            written = true;
            lastFrame = frame;
        }

        void writtenFlat() {
            written = false;
            needsRefresh = true;
        }

        void countWorldDepthDraw(uint64_t frame) {
            if (worldFrame != frame) {
                worldFrame = frame;
                worldDepthDraws = 0;
            }
            ++worldDepthDraws;
        }
    };

    template <class T>
    struct Output {
        ComPtr<T> original, eyes;
        Target* target{};
    };

    struct Input {
        ID3D11ShaderResourceView* view{};
        bool stereo = false;
    };

    EyeTargets(ID3D11Device* device, ID3D11DeviceContext* context, StereoRenderStats& stats)
        : device_(device), context_(context), stats_(stats) {}

    void beginFrame();

    uint64_t frame() const { return frame_; }

    void clear();

    Target* find(ID3D11Texture2D* original) const;
    Target* find(ID3D11View* original) const;
    // Creates the twin on first use, holding the original's current contents.
    Target& promote(ID3D11Texture2D* original);
    const Output<ID3D11RenderTargetView>& output(ID3D11RenderTargetView* original);
    const Output<ID3D11DepthStencilView>& output(ID3D11DepthStencilView* original);
    // An array view, of both eyes if the last write was in stereo.
    Input input(ID3D11ShaderResourceView* original);
    // The depth buffer which most of this frame's world was drawn against.
    ID3D11ShaderResourceView* sceneDepth(unsigned width, unsigned height);

private:
    struct CachedInput {
        ComPtr<ID3D11ShaderResourceView> original, shared, stereo;
        ComPtr<ID3D11Texture2D> source;
        D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
        Target* target{};
        size_t targetsSearched = 0;
        uint64_t touched = 0;
    };

    void refresh(Target& target);
    void releaseIdleInputs();
    void open(CachedInput& cached, ID3D11ShaderResourceView* original);

    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    StereoRenderStats& stats_;
    uint64_t frame_ = 0;
    std::unordered_map<ID3D11Texture2D*, std::unique_ptr<Target>> targets_;
    std::unordered_map<ID3D11RenderTargetView*, Output<ID3D11RenderTargetView>> colors_;
    std::unordered_map<ID3D11DepthStencilView*, Output<ID3D11DepthStencilView>> depths_;
    std::unordered_map<ID3D11ShaderResourceView*, CachedInput> inputs_;
};
} // namespace okvr
