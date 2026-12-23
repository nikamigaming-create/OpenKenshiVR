// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/xr_host.hpp"
#include "okvr/log.hpp"
#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
namespace okvr {
namespace {
void check(XrResult r, const char* operation) {
    if(XR_FAILED(r)) throw std::runtime_error(std::string(operation)+" failed: "+std::to_string(r));
}
Pose pose(XrPosef p) { return {{p.position.x,p.position.y,p.position.z},{p.orientation.x,p.orientation.y,p.orientation.z,p.orientation.w}}; }
XrPosef identity() { XrPosef p{}; p.orientation.w=1; return p; }
}
XrHost::~XrHost() { shutdown(); }
void XrHost::initialize(ID3D11Device* device, UINT width, UINT height, DXGI_FORMAT format) {
    if(initialized()) throw std::logic_error("XR already initialized");
    if(!device || !width || !height || width>static_cast<UINT>(std::numeric_limits<int32_t>::max()) || height>static_cast<UINT>(std::numeric_limits<int32_t>::max()))
        throw std::invalid_argument("Missing graphics device or invalid dimensions");
    try {
        uint32_t count=0;
        check(xrEnumerateInstanceExtensionProperties(nullptr,0,&count,nullptr),"enumerate extensions");
        std::vector<XrExtensionProperties> extensions(count,{XR_TYPE_EXTENSION_PROPERTIES});
        check(xrEnumerateInstanceExtensionProperties(nullptr,count,&count,extensions.data()),"read extensions");
        if(std::none_of(extensions.begin(),extensions.end(),[](const auto& e){return strcmp(e.extensionName,XR_KHR_D3D11_ENABLE_EXTENSION_NAME)==0;}))
            throw std::runtime_error("The runtime does not support D3D11");
        const char* enabled[]={XR_KHR_D3D11_ENABLE_EXTENSION_NAME};
        XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};
        strcpy_s(ci.applicationInfo.applicationName,"OpenKenshiVR");
        strcpy_s(ci.applicationInfo.engineName,"OpenKenshiVR");
        ci.applicationInfo.apiVersion=XR_MAKE_VERSION(1,0,0);
        ci.enabledExtensionCount=1; ci.enabledExtensionNames=enabled;
        check(xrCreateInstance(&ci,&instance_),"xrCreateInstance");
        XrInstanceProperties properties{XR_TYPE_INSTANCE_PROPERTIES};
        check(xrGetInstanceProperties(instance_,&properties),"runtime properties");
        log("XR runtime: %s",properties.runtimeName);
        XrSystemGetInfo system{XR_TYPE_SYSTEM_GET_INFO}; system.formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        check(xrGetSystem(instance_,&system,&system_),"xrGetSystem");
        PFN_xrGetD3D11GraphicsRequirementsKHR requirementsFn=nullptr;
        check(xrGetInstanceProcAddr(instance_,"xrGetD3D11GraphicsRequirementsKHR",reinterpret_cast<PFN_xrVoidFunction*>(&requirementsFn)),"graphics requirements function");
        if(!requirementsFn) throw std::runtime_error("Runtime returned no D3D11 graphics requirements function");
        XrGraphicsRequirementsD3D11KHR requirements{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
        check(requirementsFn(instance_,system_,&requirements),"graphics requirements");
        ComPtr<IDXGIDevice> dxgiDevice; ComPtr<IDXGIAdapter> adapter;
        if(FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgiDevice))) || FAILED(dxgiDevice->GetAdapter(&adapter))) throw std::runtime_error("Cannot inspect D3D11 adapter");
        DXGI_ADAPTER_DESC desc{}; if(FAILED(adapter->GetDesc(&desc))) throw std::runtime_error("Cannot read D3D11 adapter");
        if(memcmp(&desc.AdapterLuid,&requirements.adapterLuid,sizeof(LUID))!=0 || device->GetFeatureLevel()<requirements.minFeatureLevel)
            throw std::runtime_error("Game GPU does not match OpenXR graphics requirements");
        device_=device; device_->GetImmediateContext(&context_);
        width_=width; height_=height; format_=format;
        XrGraphicsBindingD3D11KHR binding{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR}; binding.device=device;
        XrSessionCreateInfo session{XR_TYPE_SESSION_CREATE_INFO}; session.next=&binding; session.systemId=system_;
        check(xrCreateSession(instance_,&session,&session_),"xrCreateSession");
        XrReferenceSpaceCreateInfo space{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        space.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_LOCAL; space.poseInReferenceSpace=identity();
        check(xrCreateReferenceSpace(session_,&space,&local_),"local space");
        space.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_VIEW;
        check(xrCreateReferenceSpace(session_,&space,&headSpace_),"head view space");
        check(xrEnumerateViewConfigurationViews(instance_,system_,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,0,&count,nullptr),"stereo views");
        if(count!=2) throw std::runtime_error("Runtime does not expose two primary stereo views");
        std::vector<XrViewConfigurationView> configs(count,{XR_TYPE_VIEW_CONFIGURATION_VIEW});
        check(xrEnumerateViewConfigurationViews(instance_,system_,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,count,&count,configs.data()),"view sizes");
        for(const auto& v:configs) if(width>v.maxImageRectWidth || height>v.maxImageRectHeight) throw std::runtime_error("Game resolution exceeds runtime swapchain limits");
        check(xrEnumerateEnvironmentBlendModes(instance_,system_,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,0,&count,nullptr),"blend modes");
        std::vector<XrEnvironmentBlendMode> blends(count);
        check(xrEnumerateEnvironmentBlendModes(instance_,system_,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,count,&count,blends.data()),"read blend modes");
        if(std::find(blends.begin(),blends.end(),XR_ENVIRONMENT_BLEND_MODE_OPAQUE)==blends.end()) throw std::runtime_error("Opaque VR blend mode required");
        check(xrEnumerateSwapchainFormats(session_,0,&count,nullptr),"formats");
        std::vector<int64_t> formats(count);
        check(xrEnumerateSwapchainFormats(session_,count,&count,formats.data()),"read formats");
        if(std::find(formats.begin(),formats.end(),static_cast<int64_t>(format))==formats.end()) throw std::runtime_error("Game backbuffer format is unsupported by runtime");
        {
            XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};
            sc.usageFlags=XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT|XR_SWAPCHAIN_USAGE_TRANSFER_SRC_BIT|XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
            sc.format=format; sc.width=width; sc.height=height; sc.sampleCount=1; sc.faceCount=1; sc.arraySize=2; sc.mipCount=1;
            check(xrCreateSwapchain(session_,&sc,&swapchain_),"xrCreateSwapchain");
            check(xrEnumerateSwapchainImages(swapchain_,0,&count,nullptr),"image count");
            if(!count) throw std::runtime_error("Runtime returned no swapchain images");
            images_.resize(count,{XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
            check(xrEnumerateSwapchainImages(swapchain_,count,&count,reinterpret_cast<XrSwapchainImageBaseHeader*>(images_.data())),"swapchain images");
        }
        actions();
        log("XR initialized: %ux%u per eye, format=%d",width_,height_,format_);
    } catch(...) { shutdown(); throw; }
}
bool XrHost::recommendedSize(UINT& width,UINT& height,UINT& maxWidth,UINT& maxHeight) {
    const char* enabled[]={XR_KHR_D3D11_ENABLE_EXTENSION_NAME};
    XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};
    strcpy_s(ci.applicationInfo.applicationName,"OpenKenshiVR");
    strcpy_s(ci.applicationInfo.engineName,"OpenKenshiVR");
    ci.applicationInfo.apiVersion=XR_MAKE_VERSION(1,0,0);
    ci.enabledExtensionCount=1;ci.enabledExtensionNames=enabled;
    XrInstance instance{};
    if(XR_FAILED(xrCreateInstance(&ci,&instance)))return false;
    XrSystemGetInfo info{XR_TYPE_SYSTEM_GET_INFO};info.formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XrSystemId system{};uint32_t count=0;
    XrViewConfigurationView views[2]{{XR_TYPE_VIEW_CONFIGURATION_VIEW},{XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    const bool found=XR_SUCCEEDED(xrGetSystem(instance,&info,&system)) &&
        XR_SUCCEEDED(xrEnumerateViewConfigurationViews(instance,system,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,2,&count,views)) && count==2;
    if(found) {
        // Both layers share one image size, so take the larger wish and the
        // smaller limit.
        width=std::max(views[0].recommendedImageRectWidth,views[1].recommendedImageRectWidth);
        height=std::max(views[0].recommendedImageRectHeight,views[1].recommendedImageRectHeight);
        maxWidth=std::min(views[0].maxImageRectWidth,views[1].maxImageRectWidth);
        maxHeight=std::min(views[0].maxImageRectHeight,views[1].maxImageRectHeight);
    }
    xrDestroyInstance(instance);
    return found && width && height;
}
XrPath XrHost::path(const char* text) { XrPath result{}; check(xrStringToPath(instance_,text,&result),"xrStringToPath"); return result; }
void XrHost::actions() {
    XrActionSetCreateInfo ci{XR_TYPE_ACTION_SET_CREATE_INFO};
    strcpy_s(ci.actionSetName,"gameplay"); strcpy_s(ci.localizedActionSetName,"Gameplay");
    check(xrCreateActionSet(instance_,&ci,&actionSet_),"action set");
    handPaths_={path("/user/hand/left"),path("/user/hand/right")};
    auto create=[&](const char* name, const char* label, XrActionType type, XrAction& action) {
        XrActionCreateInfo a{XR_TYPE_ACTION_CREATE_INFO}; strcpy_s(a.actionName,name); strcpy_s(a.localizedActionName,label);
        a.actionType=type; a.countSubactionPaths=2; a.subactionPaths=handPaths_.data();
        check(xrCreateAction(actionSet_,&a,&action),"action");
    };
    create("grip","Hand pose",XR_ACTION_TYPE_POSE_INPUT,grip_);
    create("aim_pose","Pointer pose",XR_ACTION_TYPE_POSE_INPUT,aim_);
    create("select","Select",XR_ACTION_TYPE_BOOLEAN_INPUT,select_);
    create("trigger","Trigger",XR_ACTION_TYPE_FLOAT_INPUT,trigger_);
    create("grip_value","Squeeze",XR_ACTION_TYPE_FLOAT_INPUT,squeeze_);
    create("thumbstick","Move and turn",XR_ACTION_TYPE_VECTOR2F_INPUT,stick_);
    create("primary","Primary button",XR_ACTION_TYPE_BOOLEAN_INPUT,primary_);
    create("secondary","Secondary button",XR_ACTION_TYPE_BOOLEAN_INPUT,secondary_);
    create("thumbstick_click","Stick click",XR_ACTION_TYPE_BOOLEAN_INPUT,stickClick_);
    create("menu","Menu",XR_ACTION_TYPE_BOOLEAN_INPUT,menu_);
    create("haptic","Haptic feedback",XR_ACTION_TYPE_VIBRATION_OUTPUT,haptic_);
    auto suggest=[&](const char* profile, unsigned kind) {
        std::vector<XrActionSuggestedBinding> bindings;
        for(const char* hand:{"left","right"}) {
            const std::string root=std::string("/user/hand/")+hand;
            const std::string base=root+"/input/";
            auto bind=[&](XrAction action,const std::string& component) { bindings.push_back({action,path((base+component).c_str())}); };
            bind(grip_,"grip/pose"); bind(aim_,"aim/pose");
            bind(select_,kind?"trigger/value":"select/click");
            bindings.push_back({haptic_,path((root+"/output/haptic").c_str())});
            if(kind) {
                bind(trigger_,"trigger/value"); bind(stick_,"thumbstick"); bind(stickClick_,"thumbstick/click");
                bind(squeeze_,"squeeze/value");
                const bool left=strcmp(hand,"left")==0;
                bind(primary_,kind==1&&left?"x/click":"a/click");
                bind(secondary_,kind==1&&left?"y/click":"b/click");
                if(kind==1 && left) bind(menu_,"menu/click");
                if(kind==2 && left) bind(menu_,"b/click");
            } else bind(menu_,"menu/click");
        }
        XrInteractionProfileSuggestedBinding b{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
        b.interactionProfile=path(profile); b.countSuggestedBindings=static_cast<uint32_t>(bindings.size()); b.suggestedBindings=bindings.data();
        check(xrSuggestInteractionProfileBindings(instance_,&b),"controller bindings");
    };
    suggest("/interaction_profiles/khr/simple_controller",0);
    suggest("/interaction_profiles/oculus/touch_controller",1);
    suggest("/interaction_profiles/valve/index_controller",2);
    XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO}; attach.countActionSets=1; attach.actionSets=&actionSet_;
    check(xrAttachSessionActionSets(session_,&attach),"attach actions");
    for(unsigned i=0;i<2;++i) {
        XrActionSpaceCreateInfo info{XR_TYPE_ACTION_SPACE_CREATE_INFO}; info.action=grip_; info.subactionPath=handPaths_[i]; info.poseInActionSpace=identity();
        check(xrCreateActionSpace(session_,&info,&handSpaces_[i]),"hand space");
        info.action=aim_;
        check(xrCreateActionSpace(session_,&info,&aimSpaces_[i]),"aim space");
    }
}
void XrHost::sampleInput() {
    hands_={};
    XrActiveActionSet active{actionSet_,XR_NULL_PATH};
    XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO}; sync.countActiveActionSets=1; sync.activeActionSets=&active;
    const auto result=xrSyncActions(session_,&sync);
    if(result==XR_SESSION_NOT_FOCUSED) return;
    check(result,"sync input");
    for(unsigned i=0;i<2;++i) {
        XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO}; get.subactionPath=handPaths_[i];
        get.action=grip_; XrActionStatePose activePose{XR_TYPE_ACTION_STATE_POSE};
        check(xrGetActionStatePose(session_,&get,&activePose),"pose active");
        if(activePose.isActive) {
            XrSpaceVelocity velocity{XR_TYPE_SPACE_VELOCITY};
            XrSpaceLocation location{XR_TYPE_SPACE_LOCATION}; location.next=&velocity;
            check(xrLocateSpace(handSpaces_[i],local_,frame_.predictedDisplayTime,&location),"hand pose");
            constexpr auto flags=XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
            hands_[i].tracked=(location.locationFlags&flags)==flags;
            if(hands_[i].tracked) hands_[i].pose=pose(location.pose);
            hands_[i].velocityValid=(velocity.velocityFlags&XR_SPACE_VELOCITY_LINEAR_VALID_BIT)!=0;
            if(hands_[i].velocityValid) hands_[i].linearVelocity={velocity.linearVelocity.x,velocity.linearVelocity.y,velocity.linearVelocity.z};
            if(velocity.velocityFlags&XR_SPACE_VELOCITY_ANGULAR_VALID_BIT) hands_[i].angularVelocity={velocity.angularVelocity.x,velocity.angularVelocity.y,velocity.angularVelocity.z};
        }
        get.action=aim_; XrActionStatePose activeAim{XR_TYPE_ACTION_STATE_POSE};
        check(xrGetActionStatePose(session_,&get,&activeAim),"aim active");
        if(activeAim.isActive) {
            XrSpaceLocation location{XR_TYPE_SPACE_LOCATION};
            check(xrLocateSpace(aimSpaces_[i],local_,frame_.predictedDisplayTime,&location),"aim pose");
            constexpr auto flags=XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
            hands_[i].aimTracked=(location.locationFlags&flags)==flags;
            if(hands_[i].aimTracked) hands_[i].aim=pose(location.pose);
        }
        get.action=select_; XrActionStateBoolean select{XR_TYPE_ACTION_STATE_BOOLEAN};
        check(xrGetActionStateBoolean(session_,&get,&select),"select input"); hands_[i].select=select.isActive && select.currentState;
        get.action=stick_; XrActionStateVector2f stick{XR_TYPE_ACTION_STATE_VECTOR2F};
        check(xrGetActionStateVector2f(session_,&get,&stick),"stick input");
        if(stick.isActive) {
            hands_[i].stickX=std::isfinite(stick.currentState.x)?std::clamp(stick.currentState.x,-1.f,1.f):0;
            hands_[i].stickY=std::isfinite(stick.currentState.y)?std::clamp(stick.currentState.y,-1.f,1.f):0;
        }
        auto boolean=[&](XrAction action) { get.action=action; XrActionStateBoolean value{XR_TYPE_ACTION_STATE_BOOLEAN}; check(xrGetActionStateBoolean(session_,&get,&value),"button input"); return value.isActive && value.currentState; };
        auto analog=[&](XrAction action) { get.action=action; XrActionStateFloat value{XR_TYPE_ACTION_STATE_FLOAT}; check(xrGetActionStateFloat(session_,&get,&value),"analog input"); return value.isActive && std::isfinite(value.currentState)?std::clamp(value.currentState,0.f,1.f):0.f; };
        hands_[i].trigger=analog(trigger_); hands_[i].squeeze=analog(squeeze_);
        hands_[i].primary=boolean(primary_); hands_[i].secondary=boolean(secondary_);
        hands_[i].stickClick=boolean(stickClick_); hands_[i].menu=boolean(menu_);
    }
}
bool XrHost::begin() {
    if(!session_) throw std::logic_error("XR is not initialized");
    if(begun_) throw std::logic_error("Previous XR frame is unfinished");
    hands_={};
    XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
    XrResult poll{};
    while((poll=xrPollEvent(instance_,&event))==XR_SUCCESS) {
        if(event.type==XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            const auto& change=*reinterpret_cast<XrEventDataSessionStateChanged*>(&event);
            if(change.session!=session_) { event={XR_TYPE_EVENT_DATA_BUFFER}; continue; }
            state_=change.state; log("XR session state=%d",state_);
            if(state_==XR_SESSION_STATE_READY && !running_) {
                XrSessionBeginInfo info{XR_TYPE_SESSION_BEGIN_INFO}; info.primaryViewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                check(xrBeginSession(session_,&info),"xrBeginSession"); running_=true;
            } else if(state_==XR_SESSION_STATE_STOPPING && running_) { check(xrEndSession(session_),"xrEndSession"); running_=false; }
            else if(state_==XR_SESSION_STATE_EXITING || state_==XR_SESSION_STATE_LOSS_PENDING) { exit_=true; running_=false; }
        } else if(event.type==XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) { exit_=true; running_=false; }
        event={XR_TYPE_EVENT_DATA_BUFFER};
    }
    check(poll,"xrPollEvent");
    if(!running_ || exit_) return false;
    XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO}; check(xrWaitFrame(session_,&wait,&frame_),"xrWaitFrame");
    XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO}; check(xrBeginFrame(session_,&begin),"xrBeginFrame");
    begun_=true; stereoComplete_=false;
    try {
        if(!frame_.shouldRender) { end(); return false; }
        XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO}; locate.viewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO; locate.displayTime=frame_.predictedDisplayTime; locate.space=local_;
        XrViewState state{XR_TYPE_VIEW_STATE}; uint32_t count=0;
        check(xrLocateViews(session_,&locate,&state,2,&count,views_.data()),"xrLocateViews");
        constexpr auto flags=XR_VIEW_STATE_ORIENTATION_VALID_BIT|XR_VIEW_STATE_POSITION_VALID_BIT;
        if(count!=2 || (state.viewStateFlags&flags)!=flags) { end(); return false; }
        for(unsigned i=0;i<2;++i) { const auto& v=views_[i]; eyes_[i]={pose(v.pose),{v.fov.angleLeft,v.fov.angleRight,v.fov.angleUp,v.fov.angleDown}}; }
        XrSpaceLocation head{XR_TYPE_SPACE_LOCATION};
        check(xrLocateSpace(headSpace_,local_,frame_.predictedDisplayTime,&head),"head pose");
        constexpr auto headFlags=XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        if((head.locationFlags&headFlags)!=headFlags) {end();return false;}
        headPose_=pose(head.pose);
        sampleInput();
        return true;
    } catch(...) { try { end(); } catch(...) {} throw; }
}
Pose XrHost::head() const {
    return headPose_;
}
bool XrHost::haptic(unsigned hand,float amplitude,float seconds) {
    if(hand>=2 || !running_ || !focused() || !std::isfinite(amplitude) || !std::isfinite(seconds) || seconds<=0) return false;
    XrHapticActionInfo action{XR_TYPE_HAPTIC_ACTION_INFO}; action.action=haptic_; action.subactionPath=handPaths_[hand];
    XrHapticVibration vibration{XR_TYPE_HAPTIC_VIBRATION};
    vibration.amplitude=std::clamp(amplitude,0.f,1.f); vibration.frequency=XR_FREQUENCY_UNSPECIFIED;
    vibration.duration=static_cast<XrDuration>(std::clamp(seconds,0.001f,0.5f)*1000000000.0);
    return XR_SUCCEEDED(xrApplyHapticFeedback(session_,&action,reinterpret_cast<const XrHapticBaseHeader*>(&vibration)));
}
ID3D11Texture2D* XrHost::acquireStereoTarget() {
    if(!begun_ || acquired_ || stereoComplete_) throw std::logic_error("Invalid stereo acquisition");
    uint32_t index=0; XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    check(xrAcquireSwapchainImage(swapchain_,&acquire,&index),"acquire stereo image");
    acquired_=true;
    XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO}; wait.timeout=XR_INFINITE_DURATION;
    const auto result=xrWaitSwapchainImage(swapchain_,&wait);
    check(result,"wait stereo image");
    if(result==XR_TIMEOUT_EXPIRED) throw std::runtime_error("Runtime timed out an infinite image wait");
    waited_=true;
    if(index>=images_.size() || !images_[index].texture) throw std::runtime_error("Runtime returned invalid swapchain image");
    return images_[index].texture;
}
void XrHost::releaseStereoTarget() {
    if(!begun_ || !acquired_ || !waited_) throw std::logic_error("No writable stereo image to release");
    XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    check(xrReleaseSwapchainImage(swapchain_,&release),"release stereo image");
    acquired_=false; waited_=false; stereoComplete_=true;
}
void XrHost::end() {
    if(!begun_) return;
    if(acquired_) {
        if(!waited_) throw std::logic_error("Cannot end frame after a failed image wait; destroy session");
        releaseStereoTarget(); stereoComplete_=false;
    }
    std::array<XrCompositionLayerProjectionView,2> projectionViews{};
    for(unsigned i=0;i<2;++i) {
        auto& v=projectionViews[i]; v.type=XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW; v.pose=views_[i].pose; v.fov=views_[i].fov;
        v.subImage.swapchain=swapchain_; v.subImage.imageArrayIndex=i; v.subImage.imageRect.extent={static_cast<int32_t>(width_),static_cast<int32_t>(height_)};
    }
    XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION}; layer.space=local_; layer.viewCount=2; layer.views=projectionViews.data();
    const auto* layerHeader=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&layer);
    const bool complete=stereoComplete_;
    XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO}; end.displayTime=frame_.predictedDisplayTime; end.environmentBlendMode=blend_; end.layerCount=complete?1:0; end.layers=complete?&layerHeader:nullptr;
    const auto result=xrEndFrame(session_,&end); begun_=false;
    check(result,"xrEndFrame"); if(complete) ++submitted_;
}
void XrHost::shutdown() noexcept {
    if(begun_) { try { stereoComplete_=false; end(); } catch(...) {} }
    for(auto& space:handSpaces_) { if(space) xrDestroySpace(space); space=XR_NULL_HANDLE; }
    for(auto& space:aimSpaces_) { if(space) xrDestroySpace(space); space=XR_NULL_HANDLE; }
    if(swapchain_) xrDestroySwapchain(swapchain_); swapchain_=XR_NULL_HANDLE;
    images_.clear(); acquired_=false; waited_=false; stereoComplete_=false;
    if(local_) xrDestroySpace(local_); local_=XR_NULL_HANDLE;
    if(headSpace_) xrDestroySpace(headSpace_); headSpace_=XR_NULL_HANDLE;
    if(session_) xrDestroySession(session_); session_=XR_NULL_HANDLE;
    if(actionSet_) xrDestroyActionSet(actionSet_); actionSet_=XR_NULL_HANDLE;
    if(instance_) xrDestroyInstance(instance_); instance_=XR_NULL_HANDLE;
    context_.Reset(); device_.Reset(); running_=false; begun_=false; exit_=false; state_=XR_SESSION_STATE_UNKNOWN;
    system_=XR_NULL_SYSTEM_ID; submitted_=0; width_=0; height_=0; format_=DXGI_FORMAT_UNKNOWN;
    frame_={XR_TYPE_FRAME_STATE}; views_={{{XR_TYPE_VIEW},{XR_TYPE_VIEW}}}; eyes_={}; hands_={}; headPose_={};
    grip_=aim_=select_=stick_=trigger_=squeeze_=primary_=secondary_=stickClick_=menu_=haptic_=XR_NULL_HANDLE;
    handPaths_={};
}
}
