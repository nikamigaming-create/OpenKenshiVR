// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <array>
#include <vector>
#include "math.hpp"
#include "xr_controls.hpp"

namespace okvr {
using Microsoft::WRL::ComPtr;

struct Eye {
    Pose pose;
    Fov fov;
};

class XrHost {
public:
    XrHost() = default;
    XrHost(const XrHost&) = delete;
    XrHost& operator=(const XrHost&) = delete;
    XrHost(XrHost&&) = delete;
    XrHost& operator=(XrHost&&) = delete;
    ~XrHost();
    void initialize(ID3D11Device* device, UINT width, UINT height, DXGI_FORMAT format);
    bool begin(); // true only for a frame with valid stereo views that needs images
    // One runtime-owned two-slice image for a single instanced stereo pass.
    ID3D11Texture2D* acquireStereoTarget();
    void releaseStereoTarget();
    void end(); // also valid on partially rendered frames; submits zero layers
    void shutdown() noexcept;

    const Eye& eye(unsigned index) const { return eyes_.at(index); }

    const Hand& hand(unsigned index) const { return hands_.at(index); }

    // Ask the runtime, before any session exists, how large one eye wants to be.
    static bool recommendedSize(UINT& width, UINT& height, UINT& maxWidth, UINT& maxHeight);
    Pose head() const;

    bool initialized() const { return instance_ != XR_NULL_HANDLE; }

    bool exiting() const { return exit_; }

    uint64_t submittedFrames() const { return submitted_; }

    XrTime predictedTime() const { return frame_.predictedDisplayTime; }

    bool focused() const { return state_ == XR_SESSION_STATE_FOCUSED; }

    bool haptic(unsigned hand, float amplitude, float seconds);

private:
    void openRuntime();
    void createSession(ID3D11Device* device);
    void createSwapchain(DXGI_FORMAT format);
    void pollEvents();
    void changeState(XrSessionState state);
    bool locateEyes();
    bool locateHead();

    XrInstance instance_{};
    XrSystemId system_{};
    XrSession session_{};
    XrSpace local_{};
    XrSpace headSpace_{};
    Pose headPose_;
    XrSessionState state_{XR_SESSION_STATE_UNKNOWN};
    bool running_{}, begun_{}, exit_{};
    uint64_t submitted_{};
    UINT width_{}, height_{};
    XrFrameState frame_{XR_TYPE_FRAME_STATE};
    XrEnvironmentBlendMode blend_{XR_ENVIRONMENT_BLEND_MODE_OPAQUE};
    std::array<XrView, 2> views_{{{XR_TYPE_VIEW}, {XR_TYPE_VIEW}}};
    std::array<Eye, 2> eyes_{};
    Hands hands_{};
    bool acquired_{}, waited_{}, stereoComplete_{};
    XrSwapchain swapchain_{};
    std::vector<XrSwapchainImageD3D11KHR> images_;
    XrControls controls_;
    ComPtr<ID3D11Device> device_;
};
} // namespace okvr
