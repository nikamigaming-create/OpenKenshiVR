// SPDX-License-Identifier: GPL-3.0-or-later
// Deterministic OpenXR lifecycle fixture. No installed runtime or game is used.
#include "okvr/xr_host.hpp"
#include "okvr/eye_capture.hpp"
#include "okvr/ui_interaction.hpp"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
using Microsoft::WRL::ComPtr;

namespace {
void require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

template <class Function>
void rejects(Function operation, const char* message) {
    bool rejected = false;
    try {
        operation();
    } catch (const std::exception&) {
        rejected = true;
    }
    require(rejected, message);
}

template <class Handle>
Handle handle(uintptr_t value) {
    return reinterpret_cast<Handle>(value);
}

struct Runtime {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11Texture2D> image;
    LUID adapter{};
    uintptr_t nextHandle = 10;
    unsigned event{}, releases{}, endFrames{}, lastLayers{}, destroyedSessions{};
    bool running{}, frameOpen{}, acquired{}, waited{};
    bool validViews = true, shouldRender = true, emptyImages{}, nullImage{},
         noRequirementsFunction{};
    XrResult imageWait = XR_SUCCESS, endResult = XR_SUCCESS;
} runtime;

XrPosef samplePose() {
    return {{0, 0, 0, 1}, {.1f, 1.6f, -.2f}};
}

XrResult XRAPI_CALL graphicsRequirements(
    XrInstance, XrSystemId, XrGraphicsRequirementsD3D11KHR* value) {
    value->adapterLuid = runtime.adapter;
    value->minFeatureLevel = D3D_FEATURE_LEVEL_11_0;
    return XR_SUCCESS;
}
} // namespace

// Export all functions used by xr_host.cpp so the test never enters the loader.
extern "C" {
XRAPI_ATTR XrResult XRAPI_CALL xrEnumerateInstanceExtensionProperties(
    const char*, uint32_t capacity, uint32_t* count, XrExtensionProperties* values) {
    *count = 1;
    if (capacity)
        strcpy_s(values[0].extensionName, XR_KHR_D3D11_ENABLE_EXTENSION_NAME);
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrCreateInstance(const XrInstanceCreateInfo*, XrInstance* value) {
    *value = handle<XrInstance>(1);
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrDestroyInstance(XrInstance) {
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrGetInstanceProperties(XrInstance, XrInstanceProperties* value) {
    strcpy_s(value->runtimeName, "Deterministic regression fixture");
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrGetSystem(XrInstance, const XrSystemGetInfo*, XrSystemId* value) {
    *value = 1;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrGetInstanceProcAddr(
    XrInstance, const char*, PFN_xrVoidFunction* value) {
    *value = runtime.noRequirementsFunction
        ? nullptr
        : reinterpret_cast<PFN_xrVoidFunction>(graphicsRequirements);
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrCreateSession(
    XrInstance, const XrSessionCreateInfo*, XrSession* value) {
    *value = handle<XrSession>(2);
    runtime.event = 0;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrDestroySession(XrSession) {
    ++runtime.destroyedSessions;
    runtime.running = false;
    runtime.frameOpen = false;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrCreateReferenceSpace(
    XrSession, const XrReferenceSpaceCreateInfo*, XrSpace* value) {
    *value = handle<XrSpace>(runtime.nextHandle++);
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrCreateActionSpace(
    XrSession, const XrActionSpaceCreateInfo*, XrSpace* value) {
    *value = handle<XrSpace>(runtime.nextHandle++);
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrDestroySpace(XrSpace) {
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrEnumerateViewConfigurationViews(XrInstance, XrSystemId,
    XrViewConfigurationType, uint32_t capacity, uint32_t* count, XrViewConfigurationView* values) {
    *count = 2;
    for (unsigned i = 0; i < capacity; ++i) {
        values[i].maxImageRectWidth = 8192;
        values[i].maxImageRectHeight = 8192;
    }
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrEnumerateEnvironmentBlendModes(XrInstance, XrSystemId,
    XrViewConfigurationType, uint32_t capacity, uint32_t* count, XrEnvironmentBlendMode* values) {
    *count = 1;
    if (capacity)
        values[0] = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrEnumerateSwapchainFormats(
    XrSession, uint32_t capacity, uint32_t* count, int64_t* values) {
    *count = 1;
    if (capacity)
        values[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrCreateSwapchain(
    XrSession, const XrSwapchainCreateInfo* info, XrSwapchain* value) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = info->width;
    desc.Height = info->height;
    desc.MipLevels = 1;
    desc.ArraySize = 2;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(runtime.device->CreateTexture2D(
            &desc, nullptr, runtime.image.ReleaseAndGetAddressOf())))
        return XR_ERROR_RUNTIME_FAILURE;
    *value = handle<XrSwapchain>(3);
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrDestroySwapchain(XrSwapchain) {
    runtime.acquired = false;
    runtime.waited = false;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrEnumerateSwapchainImages(
    XrSwapchain, uint32_t capacity, uint32_t* count, XrSwapchainImageBaseHeader* values) {
    *count = runtime.emptyImages ? 0 : 1;
    if (capacity && *count)
        reinterpret_cast<XrSwapchainImageD3D11KHR*>(values)[0].texture =
            runtime.nullImage ? nullptr : runtime.image.Get();
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrStringToPath(XrInstance, const char*, XrPath* value) {
    *value = runtime.nextHandle++;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrCreateActionSet(
    XrInstance, const XrActionSetCreateInfo*, XrActionSet* value) {
    *value = handle<XrActionSet>(runtime.nextHandle++);
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrDestroyActionSet(XrActionSet) {
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrCreateAction(
    XrActionSet, const XrActionCreateInfo*, XrAction* value) {
    *value = handle<XrAction>(runtime.nextHandle++);
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrSuggestInteractionProfileBindings(
    XrInstance, const XrInteractionProfileSuggestedBinding*) {
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrAttachSessionActionSets(
    XrSession, const XrSessionActionSetsAttachInfo*) {
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrPollEvent(XrInstance, XrEventDataBuffer* buffer) {
    if (runtime.event >= 3)
        return XR_EVENT_UNAVAILABLE;
    auto& event = *reinterpret_cast<XrEventDataSessionStateChanged*>(buffer);
    event.type = XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED;
    // A queued event belonging to another session must not exit this host.
    event.session = handle<XrSession>(runtime.event ? 2 : 999);
    event.state = runtime.event == 0 ? XR_SESSION_STATE_EXITING
        : runtime.event == 1         ? XR_SESSION_STATE_READY
                                     : XR_SESSION_STATE_FOCUSED;
    ++runtime.event;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrBeginSession(XrSession, const XrSessionBeginInfo*) {
    runtime.running = true;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrEndSession(XrSession) {
    runtime.running = false;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrWaitFrame(XrSession, const XrFrameWaitInfo*, XrFrameState* value) {
    if (!runtime.running)
        return XR_ERROR_SESSION_NOT_RUNNING;
    value->predictedDisplayTime = 1234567;
    value->predictedDisplayPeriod = 11111111;
    value->shouldRender = runtime.shouldRender;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrBeginFrame(XrSession, const XrFrameBeginInfo*) {
    if (runtime.frameOpen)
        return XR_ERROR_CALL_ORDER_INVALID;
    runtime.frameOpen = true;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrLocateViews(XrSession, const XrViewLocateInfo*, XrViewState* state,
    uint32_t, uint32_t* count, XrView* values) {
    *count = 2;
    state->viewStateFlags = runtime.validViews
        ? XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT
        : 0;
    for (unsigned i = 0; i < 2; ++i) {
        values[i].pose = samplePose();
        values[i].pose.position.x = i ? .13f : .07f;
        values[i].fov = {-.6f, .6f, .6f, -.6f};
    }
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrLocateSpace(XrSpace, XrSpace, XrTime, XrSpaceLocation* value) {
    value->locationFlags =
        XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    value->pose = samplePose();
    if (value->next) {
        auto* velocity = static_cast<XrSpaceVelocity*>(value->next);
        velocity->velocityFlags = XR_SPACE_VELOCITY_LINEAR_VALID_BIT;
        velocity->linearVelocity = {1, 0, 0};
    }
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrSyncActions(XrSession, const XrActionsSyncInfo*) {
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrGetActionStatePose(
    XrSession, const XrActionStateGetInfo*, XrActionStatePose* value) {
    value->isActive = XR_TRUE;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrGetActionStateBoolean(
    XrSession, const XrActionStateGetInfo*, XrActionStateBoolean* value) {
    value->isActive = XR_TRUE;
    value->currentState = XR_TRUE;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrGetActionStateFloat(
    XrSession, const XrActionStateGetInfo*, XrActionStateFloat* value) {
    value->isActive = XR_TRUE;
    value->currentState = .75f;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrGetActionStateVector2f(
    XrSession, const XrActionStateGetInfo*, XrActionStateVector2f* value) {
    value->isActive = XR_TRUE;
    value->currentState = {.25f, -.5f};
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrApplyHapticFeedback(
    XrSession, const XrHapticActionInfo*, const XrHapticBaseHeader*) {
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrAcquireSwapchainImage(
    XrSwapchain, const XrSwapchainImageAcquireInfo*, uint32_t* index) {
    if (!runtime.frameOpen || runtime.acquired)
        return XR_ERROR_CALL_ORDER_INVALID;
    runtime.acquired = true;
    *index = 0;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrWaitSwapchainImage(XrSwapchain, const XrSwapchainImageWaitInfo*) {
    if (!runtime.acquired)
        return XR_ERROR_CALL_ORDER_INVALID;
    runtime.waited = runtime.imageWait == XR_SUCCESS;
    return runtime.imageWait;
}

XRAPI_ATTR XrResult XRAPI_CALL xrReleaseSwapchainImage(
    XrSwapchain, const XrSwapchainImageReleaseInfo*) {
    if (!runtime.acquired || !runtime.waited)
        return XR_ERROR_CALL_ORDER_INVALID;
    runtime.acquired = false;
    runtime.waited = false;
    ++runtime.releases;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrEndFrame(XrSession, const XrFrameEndInfo* value) {
    if (!runtime.frameOpen || runtime.acquired)
        return XR_ERROR_CALL_ORDER_INVALID;
    runtime.frameOpen = false;
    ++runtime.endFrames;
    runtime.lastLayers = value->layerCount;
    return runtime.endResult;
}
}

namespace {
void initialize(okvr::XrHost& host) {
    host.initialize(runtime.device.Get(), 32, 16, DXGI_FORMAT_R8G8B8A8_UNORM);
}

void submit(okvr::XrHost& host) {
    require(host.begin(), "Valid focused fixture frame must begin");
    require(!host.exiting() && host.focused(), "Another session's exit event must be ignored");
    require(host.acquireStereoTarget() == runtime.image.Get(), "Acquire runtime-owned image");
    host.releaseStereoTarget();
    host.end();
}

void lifecycleTests() {
    static_assert(
        !std::is_copy_constructible_v<okvr::XrHost> && !std::is_copy_assignable_v<okvr::XrHost>,
        "OpenXR ownership cannot be copied");
    static_assert(
        !std::is_move_constructible_v<okvr::XrHost> && !std::is_move_assignable_v<okvr::XrHost>,
        "Implicit movement cannot duplicate handles");
    okvr::XrHost host;
    rejects([&] { host.begin(); }, "Uninitialized begin must reject before entering runtime");
    initialize(host);
    submit(host);
    require(host.submittedFrames() == 1 && host.predictedTime() != 0 && host.hand(0).tracked,
        "Fixture must populate session state");
    host.shutdown();
    host.shutdown();
    require(!host.initialized() && !host.focused() && !host.exiting(),
        "Shutdown resets session status");
    require(host.submittedFrames() == 0 && host.predictedTime() == 0,
        "Shutdown resets counters and frame clock");
    require(host.head().position.y == 0 && host.head().orientation.w == 1
            && host.eye(0).pose.position.x == 0 && !host.hand(0).tracked,
        "Shutdown resets poses and input");
    rejects([&] { host.begin(); }, "Shutdown host cannot begin a frame");
    initialize(host);
    submit(host);
    require(host.submittedFrames() == 1, "Reinitialized session begins a fresh submission counter");
    require(host.begin(), "Begin partially rendered frame");
    host.acquireStereoTarget();
    const auto releases = runtime.releases;
    host.end();
    require(
        runtime.releases == releases + 1 && runtime.lastLayers == 0 && host.submittedFrames() == 1,
        "Unfinished image is released without submitting unrendered pixels");
    runtime.validViews = false;
    require(!host.begin() && runtime.lastLayers == 0,
        "Invalid stereo views must end a zero-layer frame");
    runtime.validViews = true;
    runtime.shouldRender = false;
    require(!host.begin() && !host.hand(0).tracked && !host.hand(0).select,
        "No-render frame must not retain old tracked input");
    runtime.shouldRender = true;
    require(host.begin(), "Begin a frame for submission failure");
    host.acquireStereoTarget();
    host.releaseStereoTarget();
    runtime.endResult = XR_ERROR_RUNTIME_FAILURE;
    rejects([&] { host.end(); }, "Rejected compositor submission must be surfaced");
    require(host.submittedFrames() == 1, "Rejected submission cannot advance evidence counter");
    runtime.endResult = XR_SUCCESS;
    require(host.begin(), "Begin frame for failed image wait");
    runtime.imageWait = XR_TIMEOUT_EXPIRED;
    rejects([&] { host.acquireStereoTarget(); },
        "An infinite image wait timeout is not a writable image");
    const auto sessions = runtime.destroyedSessions;
    host.shutdown();
    require(runtime.destroyedSessions == sessions + 1 && !runtime.frameOpen,
        "Failed-wait cleanup destroys the session");
    runtime.imageWait = XR_SUCCESS;
    runtime.emptyImages = true;
    rejects([&] { initialize(host); }, "Empty runtime image enumeration must fail initialization");
    runtime.emptyImages = false;
    require(!host.initialized() && host.submittedFrames() == 0,
        "Partial initialization failure must reset host");
    runtime.noRequirementsFunction = true;
    rejects([&] { initialize(host); }, "Null graphics requirements function must be rejected");
    runtime.noRequirementsFunction = false;
    runtime.nullImage = true;
    initialize(host);
    require(host.begin(), "Begin frame with malformed runtime image");
    rejects([&] { host.acquireStereoTarget(); }, "Null runtime texture must be rejected");
    host.end();
    require(runtime.lastLayers == 0, "Invalid texture cannot submit a layer");
    runtime.nullImage = false;
    host.shutdown();
}

struct CaptureDirectory {
    std::filesystem::path path;
    std::wstring previous;

    CaptureDirectory() {
        const auto length = GetEnvironmentVariableW(L"OKVR_CAPTURE_DIR", nullptr, 0);
        if (length) {
            previous.resize(length);
            GetEnvironmentVariableW(L"OKVR_CAPTURE_DIR", previous.data(), length);
            previous.resize(length - 1);
        }
        path = std::filesystem::temp_directory_path()
            / (L"okvr-xr-test-" + std::to_wstring(GetCurrentProcessId()) + L"-"
                + std::to_wstring(GetTickCount64()));
        require(std::filesystem::create_directory(path), "Create private capture test directory");
        require(SetEnvironmentVariableW(L"OKVR_CAPTURE_DIR", path.c_str()) != 0,
            "Configure private capture test directory");
    }

    ~CaptureDirectory() {
        SetEnvironmentVariableW(L"OKVR_CAPTURE_DIR", previous.empty() ? nullptr : previous.c_str());
        // Remove only this fixture's individual files; never recursively delete.
        std::error_code error;
        for (const auto& item : std::filesystem::directory_iterator(path, error))
            if (item.is_regular_file(error))
                std::filesystem::remove(item.path(), error);
        std::filesystem::remove(path, error);
    }
};

void captureTests(ID3D11DeviceContext* context) {
    CaptureDirectory directory;
    const auto request = directory.path / "capture-request.txt";
    std::ofstream(request) << "capture\n";
    OkvrFrameInput input{};
    input.size = sizeof(input);
    input.abi = OKVR_GAME_ABI;
    input.frameId = 57;
    input.predictedTime = 1234567;
    input.width = 32;
    input.height = 16;
    OkvrGameState game{};
    game.size = sizeof(game);
    game.abi = OKVR_GAME_ABI;
    game.frameId = 57;
    game.worldScale = 1;
    okvr::captureEyeImages(nullptr, runtime.image.Get(), 57, 3, input, game);
    require(std::filesystem::exists(request), "Null context leaves capture request pending");
    auto invalid = [&](const OkvrFrameInput& badInput, const OkvrGameState& badGame,
                       const char* message) {
        Sleep(210);
        okvr::captureEyeImages(context, runtime.image.Get(), 57, 3, badInput, badGame);
        require(std::filesystem::exists(request), message);
        require(!std::filesystem::exists(directory.path / "latest.json"),
            "Rejected capture cannot publish metadata");
    };
    auto badInput = input;
    badInput.frameId = 56;
    invalid(badInput, game, "Stale input frame cannot consume capture request");
    auto badGame = game;
    badGame.size = 0;
    invalid(input, badGame, "Mismatched POD size cannot consume capture request");
    badGame = game;
    badGame.abi = 0;
    invalid(input, badGame, "Mismatched ABI cannot consume capture request");
    badInput = input;
    badInput.width = 31;
    invalid(badInput, game, "Mismatched image extent cannot consume capture request");
    using Mutation = void (*)(OkvrFrameInput&, OkvrGameState&);
    const Mutation mutations[] = {
        [](auto& i, auto&) { i.head.position[0] = std::numeric_limits<float>::quiet_NaN(); },
        [](auto& i, auto&) {
            i.hands[0].grip.orientation[1] = std::numeric_limits<float>::infinity();
        },
        [](auto& i, auto&) { i.hands[1].aim.position[2] = std::numeric_limits<float>::infinity(); },
        [](auto& i, auto&) { i.hands[0].trigger = std::numeric_limits<float>::infinity(); },
        [](auto& i, auto&) { i.hands[1].squeeze = std::numeric_limits<float>::quiet_NaN(); },
        [](auto& i, auto&) { i.eyePose[0].position[0] = std::numeric_limits<float>::infinity(); },
        [](auto& i, auto&) { i.eyeProjection[1][15] = std::numeric_limits<float>::quiet_NaN(); },
        [](auto&, auto& g) {
            g.handTarget[1].position[0] = std::numeric_limits<float>::infinity();
        },
        [](auto&, auto& g) {
            g.handActual[0].orientation[3] = std::numeric_limits<float>::infinity();
        },
        [](auto&, auto& g) {
            g.elbowActual[1].position[0] = std::numeric_limits<float>::quiet_NaN();
        },
        [](auto&, auto& g) {
            g.handControllerWrist[0].position[1] = std::numeric_limits<float>::quiet_NaN();
        },
        [](auto&, auto& g) {
            g.handControllerWrist[1].orientation[2] = std::numeric_limits<float>::infinity();
        },
        [](auto&, auto& g) { g.handReachClamp[0] = std::numeric_limits<float>::quiet_NaN(); },
        [](auto&, auto& g) { g.handSolveError[1] = std::numeric_limits<float>::infinity(); },
        [](auto&, auto& g) { g.worldScale = std::numeric_limits<float>::infinity(); },
        [](auto&, auto& g) {
            g.trackingOrigin.position[0] = std::numeric_limits<float>::quiet_NaN();
        },
        [](auto&, auto& g) {
            g.absoluteTrackingOrigin.orientation[1] = std::numeric_limits<float>::infinity();
        },
        [](auto&, auto& g) {
            g.heldWeaponWorld.position[2] = std::numeric_limits<float>::quiet_NaN();
        }};
    for (const auto mutate : mutations) {
        badInput = input;
        badGame = game;
        mutate(badInput, badGame);
        invalid(badInput, badGame, "Non-finite numeric metadata cannot consume capture request");
    }
    okvr::UiSurface surfaces[2];
    surfaces[0].id = 91;
    surfaces[0].captureId = 17;
    surfaces[0].interactionGroup = 42;
    surfaces[0].pose = {{.25f, -.5f, -1.25f}, {-.5f, .5f, .5f, .5f}};
    surfaces[0].widthMeters = .5f;
    surfaces[0].heightMeters = .25f;
    surfaces[0].widthPixels = 32;
    surfaces[0].heightPixels = 16;
    surfaces[0].cropX = 2;
    surfaces[0].cropY = 1;
    surfaces[0].cropWidth = 20;
    surfaces[0].cropHeight = 10;
    surfaces[1].id = 92;
    surfaces[1].captureId = 0;
    surfaces[1].interactionGroup = 42;
    surfaces[1].pose = {{-.125f, .375f, -.75f}, {0, 0, 0, 1}};
    surfaces[1].widthMeters = .25f;
    surfaces[1].heightMeters = .125f;
    surfaces[1].widthPixels = 32;
    surfaces[1].heightPixels = 16;
    auto invalidSurfaces = [&](const okvr::UiSurface* values, unsigned count, const char* message) {
        Sleep(210);
        okvr::captureEyeImages(context, runtime.image.Get(), 57, 3, input, game, values, count);
        require(std::filesystem::exists(request), message);
        require(!std::filesystem::exists(directory.path / "latest.json"),
            "Rejected surface metadata cannot publish a capture");
    };
    invalidSurfaces(nullptr, 1, "Missing nonempty rendered surface array leaves request pending");
    invalidSurfaces(surfaces, OKVR_MAX_UI_SURFACES + 1,
        "Oversized rendered surface count leaves request pending before array access");
    using SurfaceMutation = void (*)(okvr::UiSurface&);
    const SurfaceMutation surfaceMutations[] = {
        [](auto& s) { s.pose.position.x = std::numeric_limits<float>::quiet_NaN(); },
        [](auto& s) { s.pose.orientation.w = std::numeric_limits<float>::infinity(); },
        [](auto& s) { s.pose.orientation = {0, 0, 0, 0}; },
        [](auto& s) { s.preview.right = std::numeric_limits<float>::infinity(); },
        [](auto& s) { s.preview.mode = std::numeric_limits<float>::quiet_NaN(); },
        [](auto& s) { s.course.toX = std::numeric_limits<float>::infinity(); },
        [](auto& s) { s.needle.ahead = std::numeric_limits<float>::quiet_NaN(); },
        [](auto& s) { s.bands[0].size.y = std::numeric_limits<float>::quiet_NaN(); },
        [](auto& s) { s.contactHand = 3; },
        [](auto& s) { s.widthMeters = std::numeric_limits<float>::quiet_NaN(); },
        [](auto& s) { s.heightMeters = std::numeric_limits<float>::infinity(); },
        [](auto& s) { s.widthMeters = 0; }, [](auto& s) { s.visible = false; },
        [](auto& s) { s.widthPixels = 0; }, [](auto& s) { s.heightPixels = 32769; },
        [](auto& s) { s.cropX = s.widthPixels; }, [](auto& s) { s.cropY = s.heightPixels; },
        [](auto& s) { s.cropWidth = s.widthPixels - s.cropX + 1; },
        [](auto& s) { s.cropHeight = std::numeric_limits<unsigned>::max(); },
        [](auto& s) {
            s.cropWidth = 0;
        }};
    for (const auto mutate : surfaceMutations) {
        auto badSurface = surfaces[0];
        mutate(badSurface);
        invalidSurfaces(&badSurface, 1,
            "Invalid rendered surface pose/size/crop cannot consume capture request");
    }
    std::memset(game.weaponName, 'q', sizeof(game.weaponName));
    std::memset(game.modelName, 'Z', sizeof(game.modelName));
    game.weaponName[0] = '"';
    game.weaponName[1] = '\\';
    game.weaponName[2] = '\1';
    game.handControllerWrist[0].position[0] = .25f;
    game.handControllerWrist[0].orientation[3] = 1;
    game.uiSurfaceCount = 3;
    input.snapDegrees = 45;
    surfaces[0].shape = okvr::Shape::Bracer;
    surfaces[0].needle = {0, -1};
    surfaces[1].shape = okvr::Shape::Pack;
    surfaces[1].contactHand = 2;
    surfaces[1].mesh = std::make_shared<okvr::Mesh>(6);
    surfaces[1].preview = {4, 0, 16, 8, 3};
    auto pack = std::make_unique<OkvrPackState>();
    pack->revision = 18;
    pack->sectionCount = 1;
    pack->itemCount = 1;
    pack->sections[0] = {8, 4, 7, 0, 1, 0, 1, "bag"};
    pack->items[0] = {{1, 0, 0, 11, 93}, 0, 1, 1, 0, 3, 2, 4, 7, 7, "Bundle"};
    game.pack = pack.get();
    Sleep(210);
    okvr::captureEyeImages(
        context, runtime.image.Get(), 57, 3, input, game, surfaces, 2, true, .5f);
    require(!std::filesystem::exists(request), "Valid joined frame consumes request");
    std::ifstream metadata(directory.path / "latest.json");
    const std::string json{
        std::istreambuf_iterator<char>(metadata), std::istreambuf_iterator<char>()};
    const std::string expected = "\"weapon_name\":\"\\\"\\\\\\u0001" + std::string(253, 'q') + '"';
    require(json.find(expected) != std::string::npos,
        "Capture JSON escapes and bounds an unterminated native name");
    require(json.find("\"source_input_frame\":57,\"source_game_frame\":57") != std::string::npos,
        "Published metadata preserves joined frame IDs");
    require(json.find("\"controller_wrist_reference_xr_local\":{\"position\":[0.25,0,0],"
                      "\"orientation_xyzw\":[0,0,0,1]}")
            != std::string::npos,
        "Capture retains the original calibrated controller wrist reference separately from the "
        "final solver target");
    const std::string expectedSurfaces =
        R"("ui_rendered_surfaces":[)"
        R"({"id":91,"shape":1,"capture_id":17,"interaction_group":42,"pose_xr_local":{"position":[0.25,-0.5,-1.25],"orientation_xyzw":[-0.5,0.5,0.5,0.5]},)"
        R"("size_meters":[0.5,0.25],"pixel_extent":[32,16],"crop_pixels":[2,1,20,10],)"
        R"("compass_right_ahead":[0,-1]},)"
        R"({"id":92,"shape":2,"capture_id":0,"interaction_group":42,"pose_xr_local":{"position":[-0.125,0.375,-0.75],"orientation_xyzw":[0,0,0,1]},)"
        R"("size_meters":[0.25,0.125],"pixel_extent":[32,16],"crop_pixels":[0,0,32,16],)"
        R"("mesh_vertices":6,"pack_contact_hand":2,"footprint":[4,0,16,8,3]}])";
    require(json.find(expectedSurfaces) != std::string::npos,
        "Capture retains this image's ordered rendered surface identity/pose/size and effective "
        "crop");
    require(json.find(R"("snap_degrees":45,"vignette_opacity":0.5)") != std::string::npos,
        "Capture lost the comfort controls for this frame");
    const std::string expectedItems =
        R"("inventory":{"revision":18,"sections":[{"section":"bag","cells":[8,4],"bag":1}],)"
        R"("items":[{"id":11,"serial":93,"section":0,"rect":[1,0,3,2],"quantity":4}]},"gear_scene_depth":true)";
    require(json.find(expectedItems) != std::string::npos,
        "Capture lost the occupied cells, quantity, identity or depth flag");
    require(json.find("\"ui_surface_count\":3") != std::string::npos,
        "Native descriptor count remains distinct from the two rendered surfaces");
    const auto prefix = "pid-" + std::to_string(GetCurrentProcessId()) + "-frame-57";
    for (const auto* suffix : {"-left.bmp", "-right.bmp"}) {
        std::ifstream pixels(directory.path / (prefix + suffix), std::ios::binary);
        BITMAPFILEHEADER file{};
        BITMAPINFOHEADER info{};
        pixels.read(reinterpret_cast<char*>(&file), sizeof(file));
        pixels.read(reinterpret_cast<char*>(&info), sizeof(info));
        require(
            pixels.good() && file.bfType == 0x4d42 && info.biWidth == 32 && info.biHeight == -16,
            "Both final array slices produce bounded BMPs");
        require(std::filesystem::file_size(directory.path / (prefix + suffix)) == file.bfSize,
            "Published BMP size matches fully written image");
    }
    require(std::filesystem::exists(directory.path / (prefix + ".json")),
        "Capture keeps per-frame immutable metadata");
    require(!std::filesystem::exists(directory.path / ("latest-" + prefix + ".tmp")),
        "Atomic metadata publication leaves no pending temp file");
    metadata.close();
    game.pack = nullptr;
    input.frameId = game.frameId = 58;
    std::ofstream(request) << "capture\n";
    Sleep(210);
    okvr::captureEyeImages(context, runtime.image.Get(), 58, 4, input, game);
    require(!std::filesystem::exists(request),
        "Default no-composite snapshot consumes a valid next-frame request");
    std::ifstream emptyMetadata(directory.path / "latest.json");
    const std::string emptyJson{
        std::istreambuf_iterator<char>(emptyMetadata), std::istreambuf_iterator<char>()};
    require(
        emptyJson.find("\"source_input_frame\":58,\"source_game_frame\":58") != std::string::npos,
        "Empty UI capture remains joined to the next source frame");
    require(emptyJson.find("\"ui_rendered_surfaces\":[]") != std::string::npos
            && emptyJson.find("\"capture_id\":17") == std::string::npos,
        "No-composite capture never serializes the preceding rendered panels");
    require(emptyJson.find("\"inventory\"") == std::string::npos
            && emptyJson.find("\"gear_scene_depth\":false") != std::string::npos,
        "An empty frame retained inventory or scene depth from a previous frame");
    emptyMetadata.close();
    // A live viewer may open latest without FILE_SHARE_DELETE. The new
    // immutable frame must remain usable even if both retries expire.
    const auto latest = directory.path / "latest.json";
    HANDLE reader = CreateFileW(
        latest.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    require(reader != INVALID_HANDLE_VALUE, "Cannot simulate a capture reader");
    input.frameId = game.frameId = 59;
    std::ofstream(request) << "capture\n";
    surfaces[1].turningFlap = true;
    Sleep(210);
    okvr::captureEyeImages(context, runtime.image.Get(), 59, 5, input, game, surfaces, 2, true);
    CloseHandle(reader);
    const auto locked = "pid-" + std::to_string(GetCurrentProcessId()) + "-frame-59";
    std::ifstream frameRecord(directory.path / (locked + ".json"));
    const std::string frameJson{
        std::istreambuf_iterator<char>(frameRecord), std::istreambuf_iterator<char>()};
    require(frameJson.find("\"turning_flap\":true") != std::string::npos
            && frameJson.find("\"footprint\"") == std::string::npos,
        "A locked latest file lost the per-frame record or a flap dwell retained a placement");
    require(!std::filesystem::exists(directory.path / ("latest-" + locked + ".tmp")),
        "A locked publication left a pending file");
    input.frameId = game.frameId = 60;
    std::ofstream(request) << "capture\n";
    Sleep(210);
    okvr::captureEyeImages(context, runtime.image.Get(), 60, 6, input, game);
    std::ifstream recovered(latest);
    const std::string recoveredJson{
        std::istreambuf_iterator<char>(recovered), std::istreambuf_iterator<char>()};
    require(recoveredJson.find("\"source_input_frame\":60,\"source_game_frame\":60")
            != std::string::npos,
        "A capture reader blocked subsequent publication");
}
} // namespace

int main() {
    try {
        D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
        ComPtr<ID3D11DeviceContext> context;
        require(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &level, 1,
                    D3D11_SDK_VERSION, &runtime.device, nullptr, &context)),
            "Create windowless WARP regression device");
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC desc{};
        require(SUCCEEDED(runtime.device.As(&dxgi)) && SUCCEEDED(dxgi->GetAdapter(&adapter))
                && SUCCEEDED(adapter->GetDesc(&desc)),
            "Inspect WARP adapter for fake graphics requirements");
        runtime.adapter = desc.AdapterLuid;
        lifecycleTests();
        captureTests(context.Get());
        std::cout << "OpenXR lifecycle and capture regression fixtures passed (fake runtime, WARP "
                     "pixels; no headset acceptance).\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
