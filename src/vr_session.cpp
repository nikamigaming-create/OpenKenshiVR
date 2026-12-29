// SPDX-License-Identifier: GPL-3.0-or-later
#include "vr_session.hpp"
#include "okvr/d3d_hooks.hpp"
#include "okvr/eye_capture.hpp"
#include "okvr/log.hpp"
#include <cstring>
#include <stdexcept>
#include <utility>

namespace okvr {
namespace {
constexpr float nearMeters = .03f;

OkvrPose toBridge(const Pose& pose) {
    const auto& p = pose.position;
    const auto& q = pose.orientation;
    return {{p.x, p.y, p.z}, {q.x, q.y, q.z, q.w}};
}

Mat4 fromBridge(const float (&values)[16]) {
    Mat4 result{};
    std::memcpy(&result, values, sizeof(result));
    return result;
}

void copyTo(float (&values)[16], const Mat4& matrix) {
    std::memcpy(values, &matrix, sizeof(values));
}

bool isPlaying(const OkvrGameState& game) {
    return game.inGame && !game.loading;
}
} // namespace

VrSession::VrSession(const GameGraphics& graphics, const PluginConfig& config, std::wstring profile)
    : graphics_(graphics), unitsPerMeter_(config.unitsPerMeter), gripPitch_(config.gripPitch),
      gearVolume_(config.gearVolume), enabled_(config.stereo), profile_(std::move(profile)),
      lastOptions_(readRigOptions(profile_)) {
    ui_.applyOptions(lastOptions_);
}

void VrSession::begin(uint64_t frame, const OkvrGameState& game) {
    frame_ = frame;
    start(game);
    open_ = enabled_ && xr_.initialized() && xr_.begin();
    if (open_) {
        reportTiming();
        timing_.begin(graphics_.context.Get(), frame);
    }
}

void VrSession::start(const OkvrGameState& game) {
    if (!enabled_ || startAttempted_ || !graphics_.device || !graphics_.swapchain)
        return;
    // OGRE renders construction-time frames while MyGUI rebuilds its fonts.
    // Start XR only after the native title screen has completed initialization.
    if (!game.uiVisible && !game.inGame)
        return;
    startAttempted_ = true;
    ComPtr<ID3D11Texture2D> backbuffer;
    if (FAILED(graphics_.swapchain->GetBuffer(0, IID_PPV_ARGS(&backbuffer))))
        throw std::runtime_error("Cannot read game backbuffer descriptor");
    D3D11_TEXTURE2D_DESC desc{};
    backbuffer->GetDesc(&desc);
    width_ = desc.Width;
    height_ = desc.Height;
    xr_.initialize(graphics_.device.Get(), desc.Width, desc.Height, desc.Format);
    stereo_ = std::make_unique<StereoRenderer>(graphics_.device.Get());
    selectStereoRenderer(graphics_.context.Get(), stereo_.get());
    foley_ = std::make_unique<Foley>(gearVolume_);
    startTiming();
    log("Experimental game stereo initialized; deferred eye uniforms, culling, first-person rig "
        "and interactive GUI remain unverified");
}

void VrSession::startTiming() {
    char wanted[8]{};
    if (GetEnvironmentVariableA("OKVR_FRAME_TIMING", wanted, sizeof(wanted)) != 1
        || wanted[0] != '1')
        return;
    const bool measuring = timing_.initialize(graphics_.device.Get());
    log("Frame timing: enabled=%u; CPU after XR wait through submission; GPU render/UI/copies; "
        "capture excluded",
        unsigned(measuring));
}

void VrSession::reportTiming() {
    FrameTimingSample sample;
    while (timing_.consume(graphics_.context.Get(), sample))
        log("Frame timing: frame=%llu CPU-render-submit-ms=%.4f GPU-render-ms=%.4f "
            "GPU-valid=%u cycle-ms=%.4f omitted=%llu in-game=%u submitted=%u "
            "world=%llu screen=%llu shared=%llu compiled=%llu",
            sample.frame, sample.cpuRenderSubmitMs, sample.gpuRenderMs, unsigned(sample.gpuValid),
            sample.cycleMs, timing_.omitted(), unsigned(sample.inGame), unsigned(sample.submitted),
            sample.draws.world, sample.draws.screen, sample.draws.shared,
            sample.draws.compilations);
}

OkvrFrameInput VrSession::input(const OkvrGameState& game) {
    OkvrFrameInput input{};
    input.size = sizeof(input);
    input.abi = OKVR_GAME_ABI;
    input.frameId = frame_;
    if (!open_)
        return input;
    deliverHaptics();
    input.predictedTime = xr_.predictedTime();
    input.focused = xr_.focused();
    input.renderActive = input.focused;
    input.active = presented_ && input.focused;
    input.unitsPerMeter = unitsPerMeter_;
    input.width = game.uiWidth ? game.uiWidth : width_;
    input.height = game.uiHeight ? game.uiHeight : height_;
    input.head = toBridge(xr_.head());
    describeEyes(input, game.cameraFar);
    describeHands(input);
    interact(input, game);
    input_ = input;
    return input;
}

void VrSession::deliverHaptics() {
    for (const auto& pulse : haptics_.take())
        if (const float strength = ui_.options().pulse(pulse.amplitude))
            xr_.haptic(pulse.hand, strength, pulse.seconds);
}

void VrSession::describeEyes(OkvrFrameInput& input, float nativeFar) {
    // SkyX sizes its dome from the native camera far distance. An arbitrary
    // shorter eye far plane clips that dome and exposes old HDR target pixels.
    far_ = nativeFarMeters(nativeFar, unitsPerMeter_, far_);
    const Pose poses[2]{xr_.eye(0).pose, xr_.eye(1).pose};
    const Fov fovs[2]{xr_.eye(0).fov, xr_.eye(1).fov};
    const auto both = stereoCullingFrustum(xr_.head(), poses, fovs, nearMeters, far_);
    copyTo(input.centerProjection,
        projection(both.fov, both.nearZ * unitsPerMeter_, both.farZ * unitsPerMeter_, false));
    for (unsigned eye = 0; eye < 2; ++eye) {
        input.eyePose[eye] = toBridge(poses[eye]);
        copyTo(input.eyeProjection[eye], eyeProjection(eye));
    }
}

void VrSession::describeHands(OkvrFrameInput& input) const {
    for (unsigned side = 0; side < 2; ++side) {
        const auto& hand = xr_.hand(side);
        auto& out = input.hands[side];
        out.grip = toBridge(handFromGrip(hand.pose, side, gripPitch_));
        out.aim = toBridge(hand.aim);
        out.tracked = hand.tracked;
        out.aimTracked = hand.aimTracked;
        out.trigger = hand.trigger;
        out.squeeze = hand.squeeze;
        out.stickX = hand.stickX;
        out.stickY = hand.stickY;
        out.select = hand.select;
        out.primary = hand.primary;
        out.secondary = hand.secondary;
        out.stickClick = hand.stickClick;
        out.menu = hand.menu;
    }
}

void VrSession::interact(OkvrFrameInput& input, const OkvrGameState& game) {
    const XrTime now = xr_.predictedTime();
    const float seconds =
        previousTime_ && now > previousTime_ ? float(now - previousTime_) * 1e-9f : 0.f;
    previousTime_ = now;
    ui_.syncInteraction(game, input);
    for (auto& [id, panel] : ui_.panels) {
        auto& surface = panel.surface;
        surface.visible = surface.visible && uiReady_ && stereo_->uiSurfaceReady(surface.captureId);
        panel.controlsReady = !panel.custom()
            || (surface.visible && stereo_->uiSurfaceReady(surface.captureId, &panel.art));
    }
    ui_.input(input, seconds);
    saveOptions();
    respond(ui_.felt, ui_.feltHand);
}

void VrSession::saveOptions() {
    // Coalesce rapid presses. No file I/O in the render loop.
    if (const auto saved = saving_.take(); saved && !*saved)
        log("Could not save OpenKenshiVR.user.ini, using settings for this session");
    if (saving_.busy() || lastOptions_ == ui_.options())
        return;
    lastOptions_ = ui_.options();
    saving_.start(std::launch::async,
        [path = profile_, options = lastOptions_] { return writeRigOptions(path, options); });
}

void VrSession::respond(Feel feel, unsigned hand) {
    const auto pulse = [&](float amplitude, float seconds) {
        if (const float strength = ui_.options().pulse(amplitude))
            xr_.haptic(hand, strength, seconds);
    };
    switch (feel) {
    case Feel::Nothing:
        return;
    case Feel::Tap:
    case Feel::Page:
        pulse(.35f, .032f);
        break;
    case Feel::Lift:
        pulse(.55f, .045f);
        break;
    case Feel::Leather:
        pulse(.8f, .09f);
        break;
    case Feel::Drop:
    case Feel::Wood:
        pulse(.95f, .055f);
        break;
    case Feel::Buckled:
        pulse(.65f, .14f);
        break;
    default:
        pulse(.65f, .065f);
    }
    foley_->play(feel, hand);
}

Mat4 VrSession::eyeProjection(unsigned eye) const {
    return projection(xr_.eye(eye).fov, nearMeters, far_, true);
}

Mat4 VrSession::trackingToWorld(const OkvrGameState& game, const Mat4& centerView) {
    if (!referenceHead_)
        referenceHead_ = xr_.head();
    if (!game.trackingOriginValid)
        return multiply(inverse(centerView), view(*referenceHead_));
    Mat4 scale{};
    for (unsigned i = 0; i < 3; ++i)
        scale.m[i][i] = game.worldScale;
    scale.m[3][3] = 1;
    return multiply(inverse(view(uiPose(game.trackingOrigin))), scale);
}

void VrSession::redirectDraws(const OkvrGameState& game) {
    timing_.openGpu(graphics_.context.Get());
    redirecting_ = false;
    if (!open_ || !stereo_ || !game.ready)
        return;
    const auto centerView = fromBridge(game.centerView);
    const auto centerProjection = fromBridge(game.centerProjection);
    const auto centerToWorld = inverse(centerView);
    const auto worldToTracking = inverse(trackingToWorld(game, centerView));
    StereoLightingGeometry lighting{};
    Mat4 clipDelta[2];
    for (unsigned eye = 0; eye < 2; ++eye) {
        const auto toClip = eyeProjection(eye);
        const auto pose = xr_.eye(eye).pose;
        clipDelta[eye] =
            stereoClipDelta(centerView, centerProjection, worldToTracking, pose, toClip);
        const auto centerToEye = multiply(view(pose), multiply(worldToTracking, centerToWorld));
        const auto eyeToCenter = inverse(centerToEye);
        lighting.clipToCenter[eye] = multiply(eyeToCenter, inverse(toClip));
        lighting.centerToClip[eye] = multiply(toClip, centerToEye);
        for (unsigned row = 0; row < 3; ++row)
            lighting.eyeOrigin[eye][row] = eyeToCenter.m[row][3];
        lighting.eyeOrigin[eye][3] = 1;
    }
    stereo_->beginFrame(clipDelta, &lighting);
    scopes_.clear();
    beginStereoHooks();
    redirecting_ = true;
}

void VrSession::renderScope(const OkvrRenderScope& scope) {
    if (!open_ || scope.frameId != frame_)
        return;
    if (scope.vertexProgram && scope.vertexProgram[0])
        vertexProgram_ = scope.vertexProgram;
    if (scope.pixelProgram && scope.pixelProgram[0])
        pixelProgram_ = scope.pixelProgram;
    if (stereo_)
        stereo_->passLabels(scope.vertexProgram, scope.pixelProgram);
    try {
        switch (scope.event) {
        case OKVR_RENDER_ENTER:
            return setStereoPass(scopes_.enter(scope));
        case OKVR_RENDER_LEAVE:
            return setStereoPass(scopes_.leave());
        case OKVR_RENDER_BIND_VERTEX:
            return setStereoPass(scopes_.bound(scope));
        }
    } catch (...) {
        enabled_ = false;
        redirecting_ = false;
        endStereoHooks();
    }
}

void VrSession::uiDrawScope(uint64_t surface) {
    if (stereo_)
        stereo_->uiDrawScope(surface);
}

void VrSession::haptic(uint32_t hand, float amplitude, float seconds) {
    haptics_.push({hand, amplitude, seconds});
}

void VrSession::finish(const OkvrGameState& game) {
    endStereoHooks();
    presented_ = false;
    uiReady_ = false;
    if (!std::exchange(open_, false))
        return;
    const bool redirected = std::exchange(redirecting_, false);
    auto* eyes = redirected && drawsSucceeded() ? present(game) : nullptr;
    closeFrame(game);
    if (!eyes)
        return;
    auto* context = graphics_.context.Get();
    streamEyeImages(context, eyes, frame_);
    captureEyeImages(context, eyes, frame_, xr_.submittedFrames(), input_, game,
        drawnSurfaces_.data(), unsigned(drawnSurfaces_.size()), stereo_->stats().gearDepth,
        vignette_.opacity());
}

bool VrSession::drawsSucceeded() {
    if (!stereoHooksFailed())
        return true;
    log("Game stereo frame rejected: %s (vertex=%s pixel=%s)", stereoHooksFailure(),
        vertexProgram_.c_str(), pixelProgram_.c_str());
    enabled_ = false;
    return false;
}

// Returns the image of both eyes, or null when the game did not draw one.
ID3D11Texture2D* VrSession::present(const OkvrGameState& game) {
    ComPtr<ID3D11Texture2D> backbuffer;
    if (FAILED(graphics_.swapchain->GetBuffer(0, IID_PPV_ARGS(&backbuffer))))
        return nullptr;
    auto* eyes = stereo_->stereoTexture(backbuffer.Get());
    if (!eyes && !isPlaying(game))
        eyes = stereo_->menuBackdrop(backbuffer.Get());
    if (!eyes)
        return nullptr;
    auto* context = graphics_.context.Get();
    selectStereoRenderer(nullptr, nullptr);
    drawUi(eyes, game);
    // Resource transfer is GPU-only. This is one array copy into XR,
    // plus one eye copied to the desktop mirror, not zero copy.
    context->CopyResource(xr_.acquireStereoTarget(), eyes);
    xr_.releaseStereoTarget();
    context->CopySubresourceRegion(backbuffer.Get(), 0, 0, 0, 0, eyes, 0, nullptr);
    selectStereoRenderer(context, stereo_.get());
    presented_ = true;
    if (xr_.submittedFrames() == 0) {
        const auto& stats = stereo_->stats();
        log("First experimental game stereo image transferred: world=%llu screen=%llu "
            "shared=%llu",
            stats.worldDraws, stats.screenDraws, stats.sharedDraws);
    }
    return eyes;
}

void VrSession::drawUi(ID3D11Texture2D* eyes, const OkvrGameState& game) {
    drawnSurfaces_.clear();
    uiReady_ =
        stereo_->uiReady() || ui_.panels.count(OKVR_WRIST_ID) || ui_.panels.count(OKVR_SLATE_ID);
    vignette_.update(input_, game, ui_.options().vignette);
    if (!uiReady_ && !vignette_.opacity())
        return;
    Mat4 eyeViewProjection[2];
    for (unsigned eye = 0; eye < 2; ++eye)
        eyeViewProjection[eye] = multiply(eyeProjection(eye), view(xr_.eye(eye).pose));
    // Join this image's native solved wrist to its XR sample;
    // interaction used fresh aim against the last rendered HUD.
    ui_.syncRender(game, input_);
    std::vector<UiDraw> panels;
    panels.reserve(ui_.panels.size() + 1 + ui_.pieces.size());
    for (const auto& [id, panel] : ui_.panels)
        panels.push_back({panel.surface, id == ui_.target ? ui_.pointer : UiPointerResult{},
            panel.custom() ? &panel.art : nullptr});
    if (ui_.loose.visible)
        panels.push_back({ui_.loose, {}});
    for (const auto& piece : ui_.pieces)
        panels.push_back({piece, {}});
    const UiArms arms = uiArms(game, input_);
    const auto forward = rotate(uiPose(input_.head).orientation, {0, 0, -1});
    stereo_->compositeUi(eyes, eyeViewProjection, panels, &arms, {forward, vignette_.opacity()});
    // The panels which the renderer accepts, in the order it colours them.
    for (auto panel = panels.rbegin(); panel != panels.rend(); ++panel)
        if (uiSurfaceValid(panel->surface) && stereo_->uiSurfaceReady(panel->surface.captureId))
            drawnSurfaces_.push_back(panel->surface);
}

void VrSession::closeFrame(const OkvrGameState& game) {
    auto* context = graphics_.context.Get();
    timing_.closeGpu(context);
    xr_.end();
    const auto& stats = stereo_->stats();
    timing_.end(context, isPlaying(game), presented_,
        presented_ ? FrameDrawCounts{stats.worldDraws, stats.screenDraws, stats.sharedDraws,
                         stats.shaderCompilations}
                   : FrameDrawCounts{});
}

void VrSession::reset() {
    endStereoHooks();
    selectStereoRenderer(nullptr, nullptr);
    xr_.shutdown();
    stereo_.reset();
    foley_.reset();
    timing_.reset(graphics_.context.Get());
    open_ = false;
    redirecting_ = false;
    startAttempted_ = false;
    referenceHead_.reset();
    scopes_.clear();
    presented_ = false;
    uiReady_ = false;
    const auto options = ui_.options();
    ui_ = UiSpace{};
    ui_.applyOptions(options);
    previousTime_ = 0;
    vignette_ = {};
    haptics_.take();
}

void VrSession::disable() {
    enabled_ = false;
    reset();
}
} // namespace okvr
