// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <array>

namespace okvr {
// The part of the pipeline which a stereo draw replaces. Borrowed pointers.
struct Bindings {
    static constexpr unsigned colorCount = D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;
    static constexpr unsigned resourceCount = 32;

    std::array<ID3D11RenderTargetView*, colorCount> colors{};
    ID3D11DepthStencilView* depth{};
    std::array<ID3D11ShaderResourceView*, resourceCount> resources{};
    ID3D11GeometryShader* geometry{};
    ID3D11PixelShader* pixel{};
    ID3D11Buffer* geometryConstants{};
    ID3D11Buffer* pixelConstants{};
};

// Keeps the stereo state bound from one draw to the next, and changes only
// what the game changed in between. The game's own state is worked out by
// comparison: whatever still holds our object stands for the one it replaced.
class StereoBindings {
public:
    explicit StereoBindings(ID3D11DeviceContext* context) : context_(context) {}

    ~StereoBindings();
    StereoBindings(const StereoBindings&) = delete;
    StereoBindings& operator=(const StereoBindings&) = delete;

    // The game's state for the coming draw, valid until the next call. Throws
    // if the draw cannot be repeated for a second eye.
    const Bindings& read();

    ID3D11VertexShader* vertex() const { return vertex_.Get(); }

    // Call after read(). The game's views and shaders must outlive restore().
    void replace(const Bindings& stereo);
    // Gives the game its state back. Does nothing if it has it already.
    void restore() noexcept;

private:
    template <class T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    void readCurrent(UINT* pixelInstances = nullptr);
    void releaseCurrent();
    void bind(const Bindings& wanted);

    ID3D11DeviceContext* context_;
    ComPtr<ID3D11VertexShader> vertex_;
    Bindings current_; // What D3D11 holds; owns a reference to each.
    Bindings native_;  // What the game believes it holds.
    Bindings stereo_;  // What the last replace() put in its place.
    // The caches keep every other replaced object alive, but not these.
    ComPtr<ID3D11Buffer> geometryConstants_, pixelConstants_;
    bool replaced_ = false;
};
} // namespace okvr
