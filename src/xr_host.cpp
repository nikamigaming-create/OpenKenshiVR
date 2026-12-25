// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/xr_host.hpp"
#include "okvr/log.hpp"
#include "xr_support.hpp"
#include <algorithm>
#include <cstring>
#include <limits>

namespace okvr {
namespace {
constexpr auto stereo = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;

XrResult createInstance(XrInstance& instance) {
    const char* extensions[] = {XR_KHR_D3D11_ENABLE_EXTENSION_NAME};
    XrInstanceCreateInfo info{XR_TYPE_INSTANCE_CREATE_INFO};
    strcpy_s(info.applicationInfo.applicationName, "OpenKenshiVR");
    strcpy_s(info.applicationInfo.engineName, "OpenKenshiVR");
    info.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    info.enabledExtensionCount = 1;
    info.enabledExtensionNames = extensions;
    return xrCreateInstance(&info, &instance);
}

XrResult findHeadset(XrInstance instance, XrSystemId& system) {
    XrSystemGetInfo info{XR_TYPE_SYSTEM_GET_INFO};
    info.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    return xrGetSystem(instance, &info, &system);
}

void requireD3D11Extension() {
    uint32_t count = 0;
    check(xrEnumerateInstanceExtensionProperties(nullptr, 0, &count, nullptr),
        "enumerate extensions");
    std::vector<XrExtensionProperties> extensions(count, {XR_TYPE_EXTENSION_PROPERTIES});
    check(xrEnumerateInstanceExtensionProperties(nullptr, count, &count, extensions.data()),
        "read extensions");
    if (std::none_of(extensions.begin(), extensions.end(), [](const auto& e) {
            return strcmp(e.extensionName, XR_KHR_D3D11_ENABLE_EXTENSION_NAME) == 0;
        }))
        throw std::runtime_error("The runtime does not support D3D11");
}

XrGraphicsRequirementsD3D11KHR graphicsRequirements(XrInstance instance, XrSystemId system) {
    PFN_xrGetD3D11GraphicsRequirementsKHR function = nullptr;
    check(xrGetInstanceProcAddr(instance, "xrGetD3D11GraphicsRequirementsKHR",
              reinterpret_cast<PFN_xrVoidFunction*>(&function)),
        "graphics requirements function");
    if (!function)
        throw std::runtime_error("Runtime returned no D3D11 graphics requirements function");
    XrGraphicsRequirementsD3D11KHR requirements{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
    check(function(instance, system, &requirements), "graphics requirements");
    return requirements;
}

void requireHeadsetAdapter(ID3D11Device* device, const XrGraphicsRequirementsD3D11KHR& required) {
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgiDevice)))
        || FAILED(dxgiDevice->GetAdapter(&adapter)))
        throw std::runtime_error("Cannot inspect D3D11 adapter");
    DXGI_ADAPTER_DESC desc{};
    if (FAILED(adapter->GetDesc(&desc)))
        throw std::runtime_error("Cannot read D3D11 adapter");
    if (memcmp(&desc.AdapterLuid, &required.adapterLuid, sizeof(LUID)) != 0
        || device->GetFeatureLevel() < required.minFeatureLevel)
        throw std::runtime_error("Game GPU does not match OpenXR graphics requirements");
}

void requireImageSize(XrInstance instance, XrSystemId system, UINT width, UINT height) {
    uint32_t count = 0;
    check(xrEnumerateViewConfigurationViews(instance, system, stereo, 0, &count, nullptr),
        "stereo views");
    if (count != 2)
        throw std::runtime_error("Runtime does not expose two primary stereo views");
    std::vector<XrViewConfigurationView> views(count, {XR_TYPE_VIEW_CONFIGURATION_VIEW});
    check(xrEnumerateViewConfigurationViews(instance, system, stereo, count, &count, views.data()),
        "view sizes");
    for (const auto& view : views)
        if (width > view.maxImageRectWidth || height > view.maxImageRectHeight)
            throw std::runtime_error("Game resolution exceeds runtime swapchain limits");
}

void requireBlendMode(XrInstance instance, XrSystemId system, XrEnvironmentBlendMode mode) {
    uint32_t count = 0;
    check(xrEnumerateEnvironmentBlendModes(instance, system, stereo, 0, &count, nullptr),
        "blend modes");
    std::vector<XrEnvironmentBlendMode> modes(count);
    check(xrEnumerateEnvironmentBlendModes(instance, system, stereo, count, &count, modes.data()),
        "read blend modes");
    if (std::find(modes.begin(), modes.end(), mode) == modes.end())
        throw std::runtime_error("Opaque VR blend mode required");
}

void requireFormat(XrSession session, DXGI_FORMAT format) {
    uint32_t count = 0;
    check(xrEnumerateSwapchainFormats(session, 0, &count, nullptr), "formats");
    std::vector<int64_t> formats(count);
    check(xrEnumerateSwapchainFormats(session, count, &count, formats.data()), "read formats");
    if (std::find(formats.begin(), formats.end(), static_cast<int64_t>(format)) == formats.end())
        throw std::runtime_error("Game backbuffer format is unsupported by runtime");
}
} // namespace

XrHost::~XrHost() {
    shutdown();
}

void XrHost::initialize(ID3D11Device* device, UINT width, UINT height, DXGI_FORMAT format) {
    constexpr auto largestExtent = static_cast<UINT>(std::numeric_limits<int32_t>::max());
    if (initialized())
        throw std::logic_error("XR already initialized");
    if (!device || !width || !height || width > largestExtent || height > largestExtent)
        throw std::invalid_argument("Missing graphics device or invalid dimensions");
    try {
        openRuntime();
        requireHeadsetAdapter(device, graphicsRequirements(instance_, system_));
        width_ = width;
        height_ = height;
        createSession(device);
        requireImageSize(instance_, system_, width, height);
        requireBlendMode(instance_, system_, blend_);
        requireFormat(session_, format);
        createSwapchain(format);
        controls_.attach(instance_, session_);
        log("XR initialized: %ux%u per eye, format=%d", width, height, format);
    } catch (...) {
        shutdown();
        throw;
    }
}

void XrHost::openRuntime() {
    requireD3D11Extension();
    check(createInstance(instance_), "xrCreateInstance");
    XrInstanceProperties properties{XR_TYPE_INSTANCE_PROPERTIES};
    check(xrGetInstanceProperties(instance_, &properties), "runtime properties");
    log("XR runtime: %s", properties.runtimeName);
    check(findHeadset(instance_, system_), "xrGetSystem");
}

void XrHost::createSession(ID3D11Device* device) {
    device_ = device;
    XrGraphicsBindingD3D11KHR binding{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};
    binding.device = device;
    XrSessionCreateInfo session{XR_TYPE_SESSION_CREATE_INFO};
    session.next = &binding;
    session.systemId = system_;
    check(xrCreateSession(instance_, &session, &session_), "xrCreateSession");
    XrReferenceSpaceCreateInfo space{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    space.poseInReferenceSpace = identityPose();
    check(xrCreateReferenceSpace(session_, &space, &local_), "local space");
    space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    check(xrCreateReferenceSpace(session_, &space, &headSpace_), "head view space");
}

void XrHost::createSwapchain(DXGI_FORMAT format) {
    XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_SRC_BIT
        | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
    info.format = format;
    info.width = width_;
    info.height = height_;
    info.sampleCount = 1;
    info.faceCount = 1;
    info.arraySize = 2;
    info.mipCount = 1;
    check(xrCreateSwapchain(session_, &info, &swapchain_), "xrCreateSwapchain");
    uint32_t count = 0;
    check(xrEnumerateSwapchainImages(swapchain_, 0, &count, nullptr), "image count");
    if (!count)
        throw std::runtime_error("Runtime returned no swapchain images");
    images_.resize(count, {XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
    check(xrEnumerateSwapchainImages(swapchain_, count, &count,
              reinterpret_cast<XrSwapchainImageBaseHeader*>(images_.data())),
        "swapchain images");
}

bool XrHost::recommendedSize(UINT& width, UINT& height, UINT& maxWidth, UINT& maxHeight) {
    XrInstance instance{};
    if (XR_FAILED(createInstance(instance)))
        return false;
    XrSystemId system{};
    uint32_t count = 0;
    XrViewConfigurationView views[2]{
        {XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    const bool found = XR_SUCCEEDED(findHeadset(instance, system))
        && XR_SUCCEEDED(
            xrEnumerateViewConfigurationViews(instance, system, stereo, 2, &count, views))
        && count == 2;
    if (found) {
        // Both layers share one image size, so take the larger wish and the
        // smaller limit.
        width = std::max(views[0].recommendedImageRectWidth, views[1].recommendedImageRectWidth);
        height = std::max(views[0].recommendedImageRectHeight, views[1].recommendedImageRectHeight);
        maxWidth = std::min(views[0].maxImageRectWidth, views[1].maxImageRectWidth);
        maxHeight = std::min(views[0].maxImageRectHeight, views[1].maxImageRectHeight);
    }
    xrDestroyInstance(instance);
    return found && width && height;
}

void XrHost::changeState(XrSessionState state) {
    state_ = state;
    log("XR session state=%d", state_);
    if (state_ == XR_SESSION_STATE_READY && !running_) {
        XrSessionBeginInfo info{XR_TYPE_SESSION_BEGIN_INFO};
        info.primaryViewConfigurationType = stereo;
        check(xrBeginSession(session_, &info), "xrBeginSession");
        running_ = true;
    } else if (state_ == XR_SESSION_STATE_STOPPING && running_) {
        check(xrEndSession(session_), "xrEndSession");
        running_ = false;
    } else if (state_ == XR_SESSION_STATE_EXITING || state_ == XR_SESSION_STATE_LOSS_PENDING) {
        exit_ = true;
        running_ = false;
    }
}

void XrHost::pollEvents() {
    XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
    XrResult result{};
    while ((result = xrPollEvent(instance_, &event)) == XR_SUCCESS) {
        if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            const auto& change = *reinterpret_cast<XrEventDataSessionStateChanged*>(&event);
            if (change.session == session_)
                changeState(change.state);
        } else if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
            exit_ = true;
            running_ = false;
        }
        event = {XR_TYPE_EVENT_DATA_BUFFER};
    }
    check(result, "xrPollEvent");
}

bool XrHost::locateEyes() {
    XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
    locate.viewConfigurationType = stereo;
    locate.displayTime = frame_.predictedDisplayTime;
    locate.space = local_;
    XrViewState state{XR_TYPE_VIEW_STATE};
    uint32_t count = 0;
    check(xrLocateViews(session_, &locate, &state, 2, &count, views_.data()), "xrLocateViews");
    constexpr auto needed = XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_POSITION_VALID_BIT;
    if (count != 2 || (state.viewStateFlags & needed) != needed)
        return false;
    for (unsigned i = 0; i < 2; ++i) {
        const auto& fov = views_[i].fov;
        eyes_[i] = {
            toPose(views_[i].pose), {fov.angleLeft, fov.angleRight, fov.angleUp, fov.angleDown}};
    }
    return true;
}

bool XrHost::locateHead() {
    XrSpaceLocation location{XR_TYPE_SPACE_LOCATION};
    check(xrLocateSpace(headSpace_, local_, frame_.predictedDisplayTime, &location), "head pose");
    if (!isLocated(location))
        return false;
    headPose_ = toPose(location.pose);
    return true;
}

bool XrHost::begin() {
    if (!session_)
        throw std::logic_error("XR is not initialized");
    if (begun_)
        throw std::logic_error("Previous XR frame is unfinished");
    hands_ = {};
    pollEvents();
    if (!running_ || exit_)
        return false;
    XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
    check(xrWaitFrame(session_, &wait, &frame_), "xrWaitFrame");
    XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
    check(xrBeginFrame(session_, &begin), "xrBeginFrame");
    begun_ = true;
    stereoComplete_ = false;
    try {
        if (!frame_.shouldRender || !locateEyes() || !locateHead()) {
            end();
            return false;
        }
        hands_ = controls_.sample(session_, local_, frame_.predictedDisplayTime);
        return true;
    } catch (...) {
        try {
            end();
        } catch (...) {}
        throw;
    }
}

Pose XrHost::head() const {
    return headPose_;
}

bool XrHost::haptic(unsigned hand, float amplitude, float seconds) {
    return running_ && focused() && controls_.haptic(session_, hand, amplitude, seconds);
}

ID3D11Texture2D* XrHost::acquireStereoTarget() {
    if (!begun_ || acquired_ || stereoComplete_)
        throw std::logic_error("Invalid stereo acquisition");
    uint32_t index = 0;
    XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    check(xrAcquireSwapchainImage(swapchain_, &acquire, &index), "acquire stereo image");
    acquired_ = true;
    XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wait.timeout = XR_INFINITE_DURATION;
    const auto result = xrWaitSwapchainImage(swapchain_, &wait);
    check(result, "wait stereo image");
    if (result == XR_TIMEOUT_EXPIRED)
        throw std::runtime_error("Runtime timed out an infinite image wait");
    waited_ = true;
    if (index >= images_.size() || !images_[index].texture)
        throw std::runtime_error("Runtime returned invalid swapchain image");
    return images_[index].texture;
}

void XrHost::releaseStereoTarget() {
    if (!begun_ || !acquired_ || !waited_)
        throw std::logic_error("No writable stereo image to release");
    XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    check(xrReleaseSwapchainImage(swapchain_, &release), "release stereo image");
    acquired_ = false;
    waited_ = false;
    stereoComplete_ = true;
}

void XrHost::end() {
    if (!begun_)
        return;
    if (acquired_) {
        if (!waited_)
            throw std::logic_error("Cannot end frame after a failed image wait; destroy session");
        releaseStereoTarget();
        stereoComplete_ = false;
    }
    std::array<XrCompositionLayerProjectionView, 2> projectionViews{};
    for (unsigned i = 0; i < 2; ++i) {
        auto& v = projectionViews[i];
        v.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
        v.pose = views_[i].pose;
        v.fov = views_[i].fov;
        v.subImage.swapchain = swapchain_;
        v.subImage.imageArrayIndex = i;
        v.subImage.imageRect.extent = {static_cast<int32_t>(width_), static_cast<int32_t>(height_)};
    }
    XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    layer.space = local_;
    layer.viewCount = 2;
    layer.views = projectionViews.data();
    const auto* layerHeader = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&layer);
    const bool complete = stereoComplete_;
    XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
    end.displayTime = frame_.predictedDisplayTime;
    end.environmentBlendMode = blend_;
    end.layerCount = complete ? 1 : 0;
    end.layers = complete ? &layerHeader : nullptr;
    const auto result = xrEndFrame(session_, &end);
    begun_ = false;
    check(result, "xrEndFrame");
    if (complete)
        ++submitted_;
}

void XrHost::shutdown() noexcept {
    if (begun_) {
        try {
            stereoComplete_ = false;
            end();
        } catch (...) {}
    }
    controls_.destroySpaces();
    destroy(swapchain_, xrDestroySwapchain);
    images_.clear();
    acquired_ = false;
    waited_ = false;
    stereoComplete_ = false;
    destroy(local_, xrDestroySpace);
    destroy(headSpace_, xrDestroySpace);
    destroy(session_, xrDestroySession);
    controls_.destroyActions();
    destroy(instance_, xrDestroyInstance);
    device_.Reset();
    running_ = false;
    begun_ = false;
    exit_ = false;
    state_ = XR_SESSION_STATE_UNKNOWN;
    system_ = XR_NULL_SYSTEM_ID;
    submitted_ = 0;
    width_ = 0;
    height_ = 0;
    frame_ = {XR_TYPE_FRAME_STATE};
    views_ = {{{XR_TYPE_VIEW}, {XR_TYPE_VIEW}}};
    eyes_ = {};
    hands_ = {};
    headPose_ = {};
}
} // namespace okvr
