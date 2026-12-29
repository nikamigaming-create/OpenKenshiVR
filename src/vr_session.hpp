// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "foley.hpp"
#include "comfort.hpp"
#include "haptic_queue.hpp"
#include "plugin_config.hpp"
#include "render_scopes.hpp"
#include "okvr/frame_timing.hpp"
#include "okvr/ui_space.hpp"
#include "okvr/xr_host.hpp"
#include <memory>
#include <optional>
#include <string>

namespace okvr {
// The game's own window and device, once it has presented to them.
struct GameGraphics {
    ComPtr<IDXGISwapChain> swapchain;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
};

// Shows the game in the headset. Each frame goes through begin, input,
// redirectDraws and finish, in that order, around the game's own rendering.
class VrSession {
public:
    VrSession(const GameGraphics& graphics, const PluginConfig& config, std::wstring profile);

    // Starts XR when the game is ready for it, and opens the next frame.
    void begin(uint64_t frame, const OkvrGameState& game);
    // What the player does this frame, against the panels of the last one.
    OkvrFrameInput input(const OkvrGameState& game);
    // From here to finish, the game's draws go into both eyes.
    void redirectDraws(const OkvrGameState& game);
    void finish(const OkvrGameState& game);

    // Releases everything; the next frame may start again.
    void reset();
    // Releases everything and leaves the game on its own.
    void disable();

    bool enabled() const { return enabled_; }

    // Set while the workspace of the player's camera is being rendered.
    bool& mainWorkspace() { return scopes_.mainWorkspace; }

    // Called by the game adapter.
    void renderScope(const OkvrRenderScope& scope);
    void uiDrawScope(uint64_t surface);
    void haptic(uint32_t hand, float amplitude, float seconds);

private:
    void start(const OkvrGameState& game);
    void startTiming();
    void reportTiming();
    void deliverHaptics();
    void saveOptions();
    void describeEyes(OkvrFrameInput& input, float nativeFar);
    void describeHands(OkvrFrameInput& input) const;
    void interact(OkvrFrameInput& input, const OkvrGameState& game);
    void respond(Feel feel, unsigned hand);
    Mat4 eyeProjection(unsigned eye) const;
    Mat4 trackingToWorld(const OkvrGameState& game, const Mat4& centerView);
    bool drawsSucceeded();
    ID3D11Texture2D* present(const OkvrGameState& game);
    void drawUi(ID3D11Texture2D* eyes, const OkvrGameState& game);
    void closeFrame(const OkvrGameState& game);

    const GameGraphics& graphics_;
    const float unitsPerMeter_, gripPitch_, gearVolume_;
    bool enabled_;
    bool startAttempted_ = false;

    XrHost xr_;
    std::unique_ptr<StereoRenderer> stereo_;
    FrameTiming timing_;
    UiSpace ui_;
    const std::wstring profile_;
    RigOptions lastOptions_;
    Background<bool> saving_;
    MotionVignette vignette_;
    RenderScopes scopes_;
    HapticQueue haptics_;
    std::unique_ptr<Foley> foley_;
    unsigned width_ = 0, height_ = 0;

    uint64_t frame_ = 0;
    bool open_ = false, redirecting_ = false;
    float far_ = 1000;
    OkvrFrameInput input_{};
    XrTime previousTime_ = 0;
    std::string vertexProgram_, pixelProgram_; // The latest named, for error reports

    // Of the last finished frame
    bool presented_ = false, uiReady_ = false;
    std::vector<UiSurface> drawnSurfaces_;

    // Where the head was at first, until the game gives a tracking origin
    std::optional<Pose> referenceHead_;
};
} // namespace okvr
