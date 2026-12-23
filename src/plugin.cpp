// SPDX-License-Identifier: GPL-3.0-or-later
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include "okvr/eye_size.hpp"
#include "okvr/log.hpp"
#include "okvr/game_bridge.h"
#include "okvr/d3d_hooks.hpp"
#include "okvr/xr_host.hpp"
#include "okvr/ui_interaction.hpp"
#include "okvr/ui_space.hpp"
#include "okvr/eye_capture.hpp"
#include "okvr/frame_timing.hpp"
#include <MinHook.h>
#include <algorithm>
#include <memory>
#include <string>
#include <stdexcept>
#include <vector>
#include <cstring>
namespace {
using namespace okvr;
using Microsoft::WRL::ComPtr;
// Only opaque this-pointers and primitive arguments
// cross the OGRE boundary. No STL objects, SDK classes, allocators or CRT ownership.
using Update=void(*)(void*);
using GetPointer=void*(*)(void*);
using GetUInt=unsigned(*)(void*);
using Present=HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*,UINT,UINT);
using Resize=HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*,UINT,UINT,UINT,DXGI_FORMAT,UINT);
HMODULE module{};
struct Bridge {
    Update manager{},workspace{};
    GetPointer camera{},target{};
    GetUInt width{},height{};
} api;
struct State {
    ComPtr<IDXGISwapChain> swapchain;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    Present present{}; Resize resize{};Update manager{},workspace{};
    void* presentTarget{};void* resizeTarget{};
    bool rendering{},enabled{true},presentFailureReported{};
    uint64_t frames{},workspaces{};
    HMODULE gameModule{};
    OkvrGameStart gameStart{};
    OkvrGameBeginFrame gameBegin{};
    OkvrGameEndFrame gameEnd{};
    OkvrGameStop gameStop{};
    bool gameReady{},gameAttempted{};
    OkvrGameState gameState{};
    OkvrPackState packState{};
    OkvrSlateState slateState{};
    OkvrTradeState tradeState{};
    OkvrRosterState rosterState{};
    std::unique_ptr<StereoRenderer> stereo;
    XrHost xr;
    bool experimentalStereo=false,xrAttempted=false,xrFrame=false,gpuFrame=false,mainWorkspace=false,referenceValid=false;
    Pose referenceHead;
    UINT width=0,height=0;
    float unitsPerMeter=8.55f,gripPitch=0;
    float frameFar=1000.f;
    bool lastFramePresented=false;
    bool uiReady=false;
    UiSpace ui;
    OkvrFrameInput frameInput{};
    XrTime previousInputTime=0;
    FrameTiming timing;
    bool measureTiming=false;
    std::vector<StereoPass> scopes;
    std::string lastVertexProgram,lastPixelProgram;
};
std::unique_ptr<State> state;
struct HapticRequest {uint32_t hand;float amplitude,seconds;};
SRWLOCK hapticLock=SRWLOCK_INIT;
HapticRequest hapticRequests[8]{};unsigned hapticCount=0;
void gameLog(const char* message) { log("Game: %s",message); }
void gameUiDrawScope(uint64_t id){if(state && state->stereo)state->stereo->uiDrawScope(id);}
void gameHaptic(uint32_t hand,float amplitude,float seconds) {
    if(hand>=2 || !std::isfinite(amplitude) || !std::isfinite(seconds) || seconds<=0) return;
    AcquireSRWLockExclusive(&hapticLock);if(hapticCount<8) hapticRequests[hapticCount++]={hand,amplitude,seconds};ReleaseSRWLockExclusive(&hapticLock);
}
void gameRenderScope(const OkvrRenderScope* scope) {
    if(!state || !state->xrFrame || !scope || scope->size!=sizeof(*scope) || scope->abi!=OKVR_GAME_ABI || scope->frameId!=state->frames) return;
    auto& s=*state;
    if(scope->vertexProgram && scope->vertexProgram[0])s.lastVertexProgram=scope->vertexProgram;
    if(scope->pixelProgram && scope->pixelProgram[0])s.lastPixelProgram=scope->pixelProgram;
    if(s.stereo)s.stereo->passLabels(scope->vertexProgram,scope->pixelProgram);
    if(scope->event==OKVR_RENDER_BIND_VERTEX) {
        auto pass=s.scopes.empty()?StereoPass::Shared:s.scopes.back();
        // MyGUI can also render after all compositor workspaces have ended.
        if(scope->vertexProgram && std::strcmp(scope->vertexProgram,"MyGUI_VP")==0) pass=StereoPass::Ui;
        setStereoPass(pass);return;
    }
    if(scope->event==OKVR_RENDER_LEAVE) {if(!s.scopes.empty()) s.scopes.pop_back();setStereoPass(s.scopes.empty()?StereoPass::Shared:s.scopes.back());return;}
    if(scope->event!=OKVR_RENDER_ENTER) return;
    auto pass=StereoPass::Shared;
    if(s.mainWorkspace) {
        if(scope->kind==OKVR_RENDER_WORLD) pass=StereoPass::World;
        else if(scope->kind==OKVR_RENDER_SCREEN) pass=StereoPass::Screen;
        else if(scope->kind==OKVR_RENDER_OBJECT && !s.scopes.empty()) {
            pass=s.scopes.back();
            if(pass!=StereoPass::Shared && scope->identityView) pass=StereoPass::Screen;
            if(scope->vertexProgram && std::strstr(scope->vertexProgram,"MyGUI")) pass=StereoPass::Ui;
        }
        if(scope->vertexProgram && std::strstr(scope->vertexProgram,"MyGUI")) pass=StereoPass::Ui;
    }
    // Kenshi issues its main light and local light volumes directly between
    // compositor scopes. Their observed material programs consume the stereo
    // geometry buffers even though no workspace/scene scope is active here.
    if(scope->kind==OKVR_RENDER_OBJECT && scope->vertexProgram && scope->pixelProgram) {
        const bool mainVertex=std::strcmp(scope->vertexProgram,"Deferred_VP")==0 || std::strcmp(scope->vertexProgram,"Deferred_VP_HLSL")==0;
        const bool mainPixel=std::strcmp(scope->pixelProgram,"Deferred_MainLight_RTW")==0 || std::strcmp(scope->pixelProgram,"Deferred_MainLight_CSM")==0 || std::strcmp(scope->pixelProgram,"Deferred_MainLight_NoShadow")==0;
        if(mainVertex && mainPixel)pass=StereoPass::Screen;
        if(std::strcmp(scope->vertexProgram,"Deferred_Light_VP")==0 &&
           (std::strcmp(scope->pixelProgram,"Deferred_Light_FP")==0 || std::strcmp(scope->pixelProgram,"Deferred_Spotlight_FP")==0))pass=StereoPass::World;
    }
    try {s.scopes.push_back(pass);setStereoPass(pass);} catch(...) {s.experimentalStereo=false;s.gpuFrame=false;endStereoHooks();}
}
void pollGameAdapter() {
    auto& s=*state;
    if(!s.gameAttempted) {
        s.gameAttempted=true;
        wchar_t path[MAX_PATH]; GetModuleFileNameW(module,path,MAX_PATH);
        std::wstring directory=path;
        directory=directory.substr(0,directory.find_last_of(L"\\/"));
        s.gameModule=LoadLibraryW((directory+L"\\OpenKenshiVR_Game.dll").c_str());
        if(!s.gameModule) { log("Game adapter unavailable: loader error %lu",GetLastError()); return; }
        s.gameStart=reinterpret_cast<OkvrGameStart>(GetProcAddress(s.gameModule,"OKVR_Game_Start"));
        s.gameBegin=reinterpret_cast<OkvrGameBeginFrame>(GetProcAddress(s.gameModule,"OKVR_Game_BeginFrame"));
        s.gameEnd=reinterpret_cast<OkvrGameEndFrame>(GetProcAddress(s.gameModule,"OKVR_Game_EndFrame"));
        s.gameStop=reinterpret_cast<OkvrGameStop>(GetProcAddress(s.gameModule,"OKVR_Game_Stop"));
        if(!s.gameStart||!s.gameBegin||!s.gameEnd||!s.gameStop) {
            log("Game adapter is missing the versioned C interface"); s.gameStart=nullptr;
        }
    }
    if(s.gameStart && !s.gameReady) {
        const OkvrHostServices services{sizeof(OkvrHostServices),OKVR_GAME_ABI,gameLog,gameHaptic,gameRenderScope,gameUiDrawScope};
        int result=s.gameStart(&services);
        if(result==1) s.gameReady=true;
        else if(result<0) { log("Game adapter rejected compatibility: %d",result); s.gameStart=nullptr; }
    }
}
template<class T> T resolve(HMODULE ogre, const char* name) {
    auto fn=GetProcAddress(ogre,name);
    if(!fn) throw std::runtime_error(std::string("Missing OGRE interface: ")+name);
    return reinterpret_cast<T>(fn);
}
void loadBridge() {
    HMODULE ogre=GetModuleHandleW(L"OgreMain_x64.dll");
    if(!ogre) throw std::runtime_error("OgreMain_x64.dll is not loaded");
    api.manager=resolve<Update>(ogre,"?_update@CompositorManager2@Ogre@@QEAAXXZ");
    api.workspace=resolve<Update>(ogre,"?_update@CompositorWorkspace@Ogre@@QEAAXXZ");
    api.camera=resolve<GetPointer>(ogre,"?getDefaultCamera@CompositorWorkspace@Ogre@@QEBAPEAVCamera@2@XZ");
    api.target=resolve<GetPointer>(ogre,"?getFinalTarget@CompositorWorkspace@Ogre@@QEBAPEAVRenderTarget@2@XZ");
    api.width=resolve<GetUInt>(ogre,"?getWidth@RenderTarget@Ogre@@UEBAIXZ");
    api.height=resolve<GetUInt>(ogre,"?getHeight@RenderTarget@Ogre@@UEBAIXZ");
}
void logGraphicsFailure(const char* boundary,const HRESULT* result=nullptr) noexcept {
    try {
        const HRESULT reason=state && state->device?state->device->GetDeviceRemovedReason():S_OK;
        if(result)log("D3D11 failure: boundary=%s result=0x%08X removed-reason=0x%08X frame=%llu",boundary,unsigned(*result),unsigned(reason),state?state->frames:0);
        else log("D3D11 state at exception: boundary=%s removed-reason=0x%08X frame=%llu",boundary,unsigned(reason),state?state->frames:0);
    } catch(...) {}
}
HRESULT STDMETHODCALLTYPE presentHook(IDXGISwapChain* chain,UINT interval,UINT flags) {
    if(state && !state->swapchain) {
        DXGI_SWAP_CHAIN_DESC desc{};
        if(SUCCEEDED(chain->GetDesc(&desc)) && desc.BufferDesc.Width>64 && desc.BufferDesc.Height>64) {
            if(FAILED(chain->GetDevice(IID_PPV_ARGS(&state->device))) || !state->device) return state->present(chain,interval,flags);
            state->swapchain=chain;
            state->device->GetImmediateContext(&state->context);
            log("Captured game swapchain: %ux%u",desc.BufferDesc.Width,desc.BufferDesc.Height);
        }
    }
    const HRESULT result=state->present(chain,interval,flags);
    if(FAILED(result) && state->swapchain.Get()==chain && !state->presentFailureReported) {
        state->presentFailureReported=true;logGraphicsFailure("Present",&result);
    }
    return result;
}
void resetRenderer() {
    auto& s=*state;endStereoHooks();selectStereoRenderer(nullptr,nullptr);s.xr.shutdown();s.stereo.reset();
    s.timing.reset(s.context.Get());
    s.xrFrame=false;s.gpuFrame=false;s.xrAttempted=false;s.referenceValid=false;s.scopes.clear();
    s.lastFramePresented=false;s.uiReady=false;s.ui=UiSpace{};s.previousInputTime=0;
    AcquireSRWLockExclusive(&hapticLock);hapticCount=0;ReleaseSRWLockExclusive(&hapticLock);
}
HRESULT STDMETHODCALLTYPE resizeHook(IDXGISwapChain* chain,UINT count,UINT width,UINT height,DXGI_FORMAT format,UINT flags) {
    if(state && state->swapchain.Get()==chain) resetRenderer();
    return state->resize(chain,count,width,height,format,flags);
}
void workspaceHook(void* workspace) {
    auto& s=*state;
    if(s.rendering) {
        ++s.workspaces;
        if(s.frames==1) {
            void* target=api.target(workspace);
            log("Workspace=%p camera=%p target=%p size=%ux%u",workspace,api.camera(workspace),target,target?api.width(target):0,target?api.height(target):0);
        }
    }
    const bool saved=s.mainWorkspace;
    s.mainWorkspace=reinterpret_cast<uint64_t>(api.camera(workspace))==s.gameState.renderCamera && s.gameState.ready;
    try {s.workspace(workspace);} catch(...) {s.mainWorkspace=saved;throw;}
    s.mainWorkspace=saved;
}
void initializeRenderer() {
    auto& s=*state;if(!s.experimentalStereo || s.xrAttempted || !s.device || !s.swapchain) return;
    // OGRE renders construction-time frames while MyGUI rebuilds its fonts.
    // Start XR only after the native title screen has completed initialization.
    if(!s.gameState.uiVisible && !s.gameState.inGame)return;
    s.xrAttempted=true;
    ComPtr<ID3D11Texture2D> backbuffer;
    if(FAILED(s.swapchain->GetBuffer(0,IID_PPV_ARGS(&backbuffer)))) throw std::runtime_error("Cannot read game backbuffer descriptor");
    D3D11_TEXTURE2D_DESC desc{};backbuffer->GetDesc(&desc);s.width=desc.Width;s.height=desc.Height;
    s.xr.initialize(s.device.Get(),desc.Width,desc.Height,desc.Format);
    s.stereo=std::make_unique<StereoRenderer>(s.device.Get());selectStereoRenderer(s.context.Get(),s.stereo.get());
    char measure[8]{};const DWORD measureLength=GetEnvironmentVariableA("OKVR_FRAME_TIMING",measure,sizeof(measure));
    s.measureTiming=measureLength==1 && measure[0]=='1' && s.timing.initialize(s.device.Get());
    if(measureLength==1 && measure[0]=='1')log("Frame timing: enabled=%u; CPU after XR wait through submission; GPU render/UI/copies; capture excluded",unsigned(s.measureTiming));
    log("Experimental game stereo initialized; deferred eye uniforms, culling, first-person rig and interactive GUI remain unverified");
}
void fillPose(OkvrPose& output,const Pose& input) {
    output.position[0]=input.position.x;output.position[1]=input.position.y;output.position[2]=input.position.z;
    output.orientation[0]=input.orientation.x;output.orientation[1]=input.orientation.y;output.orientation[2]=input.orientation.z;output.orientation[3]=input.orientation.w;
}
void fillInput(OkvrFrameInput& input) {
    auto& s=*state;if(!s.xrFrame) return;
    HapticRequest pulses[8];unsigned count=0;
    AcquireSRWLockExclusive(&hapticLock);count=hapticCount;std::copy_n(hapticRequests,count,pulses);hapticCount=0;ReleaseSRWLockExclusive(&hapticLock);
    for(unsigned i=0;i<count;++i) s.xr.haptic(pulses[i].hand,pulses[i].amplitude,pulses[i].seconds);
    input.predictedTime=s.xr.predictedTime();input.focused=s.xr.focused();input.width=s.gameState.uiWidth?s.gameState.uiWidth:s.width;input.height=s.gameState.uiHeight?s.gameState.uiHeight:s.height;fillPose(input.head,s.xr.head());
    input.renderActive=input.focused;input.unitsPerMeter=s.unitsPerMeter;
    // SkyX sizes its dome from the native camera far distance. An arbitrary
    // shorter eye far plane clips that dome and exposes old HDR target pixels.
    s.frameFar=nativeFarMeters(s.gameState.cameraFar,s.unitsPerMeter,s.frameFar);
    const Pose eyePoses[2]{s.xr.eye(0).pose,s.xr.eye(1).pose};const Fov eyeFovs[2]{s.xr.eye(0).fov,s.xr.eye(1).fov};
    const auto envelope=stereoCullingFrustum(s.xr.head(),eyePoses,eyeFovs,.03f,s.frameFar);
    const auto culling=projection(envelope.fov,envelope.nearZ*s.unitsPerMeter,envelope.farZ*s.unitsPerMeter,false);
    std::memcpy(input.centerProjection,&culling,sizeof(culling));
    for(unsigned i=0;i<2;++i) {
        const auto& hand=s.xr.hand(i);auto& out=input.hands[i];fillPose(out.grip,handFromGrip(hand.pose,i,s.gripPitch));fillPose(out.aim,hand.aim);
        out.tracked=hand.tracked;out.aimTracked=hand.aimTracked;out.trigger=hand.trigger;out.squeeze=hand.squeeze;out.stickX=hand.stickX;out.stickY=hand.stickY;
        out.select=hand.select;out.primary=hand.primary;out.secondary=hand.secondary;out.stickClick=hand.stickClick;out.menu=hand.menu;
        fillPose(input.eyePose[i],s.xr.eye(i).pose);const auto p=projection(s.xr.eye(i).fov,.03f,s.frameFar,true);std::memcpy(input.eyeProjection[i],&p,sizeof(p));
    }
    input.active=s.lastFramePresented && input.focused;
    const float seconds=s.previousInputTime && s.xr.predictedTime()>s.previousInputTime?float(s.xr.predictedTime()-s.previousInputTime)*1e-9f:0.f;s.previousInputTime=s.xr.predictedTime();
    s.ui.syncInteraction(s.gameState,input);
    for(auto& p:s.ui.panels)p.second.surface.visible=p.second.surface.visible && s.uiReady && s.stereo->uiSurfaceReady(p.second.surface.captureId);
    s.ui.input(input,seconds);
    if(s.ui.pulse)s.xr.haptic(s.ui.pulseHand,s.ui.carryChange?.65f:.35f,
        s.ui.carryChange?(s.ui.carryOn?.14f:.065f):.032f);
    s.frameInput=input;
}
void beginRenderer() {
    auto& s=*state;s.gpuFrame=false;if(!s.xrFrame || !s.stereo || !s.gameState.ready) return;
    if(!s.referenceValid) {s.referenceHead=s.xr.head();s.referenceValid=true;}
    Mat4 centerView{},centerProjection{};std::memcpy(&centerView,s.gameState.centerView,sizeof(centerView));std::memcpy(&centerProjection,s.gameState.centerProjection,sizeof(centerProjection));
    auto origin=multiply(inverse(centerView),view(s.referenceHead));
    if(s.gameState.trackingOriginValid) {
        const auto& p=s.gameState.trackingOrigin;
        origin=inverse(view({{p.position[0],p.position[1],p.position[2]},{p.orientation[0],p.orientation[1],p.orientation[2],p.orientation[3]}}));
        Mat4 scale{};for(unsigned i=0;i<3;++i) scale.m[i][i]=s.gameState.worldScale;scale.m[3][3]=1;origin=multiply(origin,scale);
    }
    const auto inverseOrigin=inverse(origin);
    StereoLightingGeometry lighting{};
    Mat4 delta[2];for(unsigned i=0;i<2;++i) {
        const auto eyeProjection=projection(s.xr.eye(i).fov,.03f,s.frameFar,true);
        delta[i]=stereoClipDelta(centerView,centerProjection,inverseOrigin,s.xr.eye(i).pose,
                                eyeProjection);
        const auto centerToEye=multiply(view(s.xr.eye(i).pose),multiply(inverseOrigin,inverse(centerView)));
        const auto eyeToCenter=inverse(centerToEye);
        lighting.clipToCenter[i]=multiply(eyeToCenter,inverse(eyeProjection));
        lighting.centerToClip[i]=multiply(eyeProjection,centerToEye);
        for(unsigned row=0;row<3;++row)lighting.eyeOrigin[i][row]=eyeToCenter.m[row][3];
        lighting.eyeOrigin[i][3]=1;
    }
    s.stereo->beginFrame(delta,&lighting);s.scopes.clear();beginStereoHooks();s.gpuFrame=true;
}
void finishRenderer() {
    auto& s=*state;endStereoHooks();
    s.lastFramePresented=false;s.uiReady=false;
    if(!s.xrFrame) return;
    s.xrFrame=false;
    if(!s.gpuFrame) {if(s.measureTiming)s.timing.closeGpu(s.context.Get());s.xr.end();if(s.measureTiming)s.timing.end(s.context.Get(),s.gameState.inGame && !s.gameState.loading,false);return;}
    s.gpuFrame=false;
    if(stereoHooksFailed()) {
        log("Game stereo frame rejected: %s (vertex=%s pixel=%s)",stereoHooksFailure(),s.lastVertexProgram.c_str(),s.lastPixelProgram.c_str());s.experimentalStereo=false;if(s.measureTiming)s.timing.closeGpu(s.context.Get());s.xr.end();if(s.measureTiming)s.timing.end(s.context.Get(),s.gameState.inGame && !s.gameState.loading,false);return;
    }
    ComPtr<ID3D11Texture2D> backbuffer;
    ID3D11Texture2D* submittedEyes=nullptr;
    UiSurface renderedSurfaces[OKVR_MAX_UI_SURFACES];unsigned renderedSurfaceCount=0;
    if(s.stereo && SUCCEEDED(s.swapchain->GetBuffer(0,IID_PPV_ARGS(&backbuffer)))) {
        auto eyes=s.stereo->stereoTexture(backbuffer.Get());
        if(!eyes && (!s.gameState.inGame || s.gameState.loading)) eyes=s.stereo->menuBackdrop(backbuffer.Get());
        if(eyes) {
            // Resource transfer is GPU-only. This is one array copy into XR,
            // plus one eye copied to the desktop mirror, not zero copy.
            selectStereoRenderer(nullptr,nullptr);
            s.uiReady=s.stereo->uiReady() || s.ui.panels.count(OKVR_WRIST_ID)!=0 || s.ui.panels.count(OKVR_SLATE_ID)!=0;
            if(s.uiReady) {
                Mat4 eyeVP[2];for(unsigned i=0;i<2;++i) eyeVP[i]=multiply(projection(s.xr.eye(i).fov,.03f,s.frameFar,true),view(s.xr.eye(i).pose));
                // Join this image's native solved wrist to its XR sample;
                // interaction used fresh aim against the last rendered HUD.
                s.ui.syncRender(s.gameState,s.frameInput);
                std::vector<UiDraw> panels;
                for(const auto& p:s.ui.panels)panels.push_back({p.second.surface,p.first==s.ui.target?s.ui.pointer:UiPointerResult{},p.second.custom()?&p.second.art:nullptr});
                if(s.ui.loose.visible)panels.push_back({s.ui.loose,{}});
                const UiArms arms=uiArms(s.gameState,s.frameInput);
                s.stereo->compositeUi(eyes,eyeVP,panels,&arms);
                // Match compositeOne's inclusion policy and reverse color-pass
                // order, including this image's solved/expanded wrist. Count
                // overflow is rejected by capture rather than silently omitted.
                for(auto panel=panels.rbegin();panel!=panels.rend();++panel)if(uiSurfaceValid(panel->surface) && s.stereo->uiSurfaceReady(panel->surface.captureId)) {
                    if(renderedSurfaceCount<OKVR_MAX_UI_SURFACES)renderedSurfaces[renderedSurfaceCount]=panel->surface;
                    ++renderedSurfaceCount;
                }
            }
            auto target=s.xr.acquireStereoTarget();s.context->CopyResource(target,eyes);
            s.xr.releaseStereoTarget();s.context->CopySubresourceRegion(backbuffer.Get(),0,0,0,0,eyes,0,nullptr);
            selectStereoRenderer(s.context.Get(),s.stereo.get());
            s.lastFramePresented=true;
            submittedEyes=eyes;
            if(s.xr.submittedFrames()==0) log("First experimental game stereo image transferred: world=%llu screen=%llu shared=%llu",s.stereo->stats().worldDraws,s.stereo->stats().screenDraws,s.stereo->stats().sharedDraws);
        }
    }
    if(s.measureTiming)s.timing.closeGpu(s.context.Get());
    s.xr.end();
    if(s.measureTiming)s.timing.end(s.context.Get(),s.gameState.inGame && !s.gameState.loading,s.lastFramePresented);
    if(submittedEyes)streamEyeImages(s.context.Get(),submittedEyes,s.frames);
    if(submittedEyes)captureEyeImages(s.context.Get(),submittedEyes,s.frames,s.xr.submittedFrames(),s.frameInput,s.gameState,renderedSurfaces,renderedSurfaceCount,s.stereo->stats().gearDepth);
}
void managerHook(void* manager) {
    auto& s=*state;
    if(s.rendering) { s.manager(manager); return; }
    ++s.frames; s.workspaces=0; s.rendering=true;
    try {
        pollGameAdapter();
        if(s.gameReady) {initializeRenderer();s.xrFrame=s.experimentalStereo && s.xr.initialized() && s.xr.begin();}
        if(s.gameReady) {
            if(s.measureTiming && s.xrFrame) {
                FrameTimingSample sample;
                while(s.timing.consume(s.context.Get(),sample))log("Frame timing: frame=%llu CPU-render-submit-ms=%.4f GPU-render-ms=%.4f GPU-valid=%u cycle-ms=%.4f omitted=%llu in-game=%u submitted=%u",sample.frame,sample.cpuRenderSubmitMs,sample.gpuRenderMs,unsigned(sample.gpuValid),sample.cycleMs,s.timing.omitted(),unsigned(sample.inGame),unsigned(sample.submitted));
                s.timing.begin(s.context.Get(),s.frames);
            }
            OkvrFrameInput input{}; input.size=sizeof(input); input.abi=OKVR_GAME_ABI; input.frameId=s.frames;
            fillInput(input);
            s.gameState={};s.gameState.size=sizeof(s.gameState);s.gameState.pack=&s.packState;s.gameState.slate=&s.slateState;s.gameState.roster=&s.rosterState;s.gameState.trade=&s.tradeState;
            if(s.gameBegin(&input,&s.gameState)!=1) s.gameState.ready=0;
            if(s.measureTiming)s.timing.openGpu(s.context.Get());
            beginRenderer();
        }
    } catch(const std::exception& e) {
        log("Game/XR frame preparation failed: %s",e.what());
        logGraphicsFailure("frame preparation");
        if(s.gameReady) s.gameEnd();
        s.experimentalStereo=false;resetRenderer();
    }
    // Exactly one traversal; GPU hooks redirect supported draws into two layers.
    try { s.manager(manager); } catch(...) {logGraphicsFailure("native render traversal");s.rendering=false;resetRenderer();if(s.gameReady) s.gameEnd();throw;}
    s.rendering=false;
    if(s.gameReady) s.gameEnd();
    try {finishRenderer();} catch(const std::exception& e) {log("Stereo submission failed: %s",e.what());logGraphicsFailure("stereo submission");s.experimentalStereo=false;resetRenderer();}
    if(s.frames==1) log("Game adapter active: %llu workspaces; experimental stereo=%u",s.workspaces,unsigned(s.experimentalStereo));
}
void hook(void* target,void* replacement,void** original) {
    auto status=MH_CreateHook(target,replacement,original);
    if(status!=MH_OK) throw std::runtime_error(std::string("Create hook: ")+MH_StatusToString(status));
}
// The game sizes every render target from its window's client area. Tell the
// D3D11 module that this area is one eye, and the window on the desktop can
// stay a small mirror. Only the main window is affected, by its class.
using ClientRect=BOOL(WINAPI*)(HWND,LPRECT);
ClientRect clientRect=GetClientRect;
EyeSize eyeTarget;
BOOL WINAPI eyeClientRect(HWND window,LPRECT rect) {
    const BOOL result=clientRect(window,rect);
    if(!result || !rect || !eyeTarget.width || rect->right<64 || rect->bottom<64 || GetParent(window))return result;
    *rect={0,0,LONG(eyeTarget.width),LONG(eyeTarget.height)};
    return result;
}
bool redirectImport(HMODULE image,const char* library,const char* name,void* replacement,void** original) {
    const auto base=reinterpret_cast<uint8_t*>(image);
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS*>(base+dos->e_lfanew);
    const auto& directory=nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if(!directory.VirtualAddress)return false;
    for(auto* entry=reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base+directory.VirtualAddress);entry->Name;++entry) {
        if(_stricmp(reinterpret_cast<const char*>(base+entry->Name),library) || !entry->OriginalFirstThunk)continue;
        auto* names=reinterpret_cast<const IMAGE_THUNK_DATA*>(base+entry->OriginalFirstThunk);
        auto* slots=reinterpret_cast<IMAGE_THUNK_DATA*>(base+entry->FirstThunk);
        for(;names->u1.AddressOfData;++names,++slots) {
            if(IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal))continue;
            const auto* item=reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base+names->u1.AddressOfData);
            if(std::strcmp(reinterpret_cast<const char*>(item->Name),name))continue;
            DWORD old=0;
            if(!VirtualProtect(slots,sizeof(*slots),PAGE_READWRITE,&old))return false;
            *original=reinterpret_cast<void*>(slots->u1.Function);
            slots->u1.Function=reinterpret_cast<ULONGLONG>(replacement);
            VirtualProtect(slots,sizeof(*slots),old,&old);
            return true;
        }
    }
    return false;
}
float iniNumber(const std::string& ini,const char* key,float fallback,float low,float high,const char* section="renderer") {
    char text[32]{};GetPrivateProfileStringA(section,key,"",text,sizeof(text),ini.c_str());
    char* end=nullptr;const float value=std::strtof(text,&end);
    return end!=text && *end==0 && std::isfinite(value) && value>=low && value<=high?value:fallback;
}
void chooseResolution(const std::string& ini) {
    EyeSize wish,limit;
    const float scale=iniNumber(ini,"eye_scale",1.f,0.f,2.f),budget=iniNumber(ini,"eye_megapixels",2.6f,.4f,16.f);
    if(!scale) {log("Eye resolution: following the desktop window (eye_scale=0)");return;}
    if(!XrHost::recommendedSize(wish.width,wish.height,limit.width,limit.height)) {log("Eye resolution: no headset yet; following the desktop window");return;}
    // An exact size replaces the headset's wish, never its limits.
    const EyeSize exact{unsigned(iniNumber(ini,"eye_width",0,640,8192)),unsigned(iniNumber(ini,"eye_height",0,640,8192))};
    const bool forced=exact.width && exact.height;
    const EyeSize size=chooseEyeSize(forced?exact:wish,limit,forced?1.f:scale,forced?70.f:budget);
    HMODULE renderer=GetModuleHandleW(L"RenderSystem_Direct3D11_x64.dll");
    void* original=nullptr;
    if(!size.width || !renderer || !redirectImport(renderer,"USER32.dll","GetClientRect",reinterpret_cast<void*>(eyeClientRect),&original)) {
        log("Eye resolution: cannot size the game's targets (renderer loaded=%u)",unsigned(renderer!=nullptr));return;
    }
    clientRect=reinterpret_cast<ClientRect>(original);eyeTarget=size;
    log("Eye resolution: %ux%u per eye; headset asks for %ux%u, scale=%.2f, budget=%.1f megapixels",size.width,size.height,wish.width,wish.height,scale,budget);
}
void install() {
    loadBridge();
    if(MH_Initialize()!=MH_OK) throw std::runtime_error("Cannot initialize render hooks");
    WNDCLASSW wc{}; wc.lpfnWndProc=DefWindowProcW; wc.hInstance=module; wc.lpszClassName=L"OpenKenshiVRDeviceProbe";
    RegisterClassW(&wc);
    HWND window=CreateWindowW(wc.lpszClassName,L"",WS_OVERLAPPED,0,0,32,32,nullptr,nullptr,module,nullptr);
    if(!window) throw std::runtime_error("Cannot create hidden D3D11 probe window");
    DXGI_SWAP_CHAIN_DESC desc{}; desc.BufferDesc.Width=32; desc.BufferDesc.Height=32; desc.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count=1; desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT; desc.BufferCount=1; desc.OutputWindow=window; desc.Windowed=TRUE;
    ComPtr<ID3D11Device> device; ComPtr<IDXGISwapChain> chain;
    HRESULT result=D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&desc,&chain,&device,nullptr,nullptr);
    if(FAILED(result)) { DestroyWindow(window); throw std::runtime_error("Cannot inspect DXGI Present"); }
    state->presentTarget=(*reinterpret_cast<void***>(chain.Get()))[8]; // IDXGISwapChain::Present, documented COM ABI.
    state->resizeTarget=(*reinterpret_cast<void***>(chain.Get()))[13]; // IDXGISwapChain::ResizeBuffers.
    installD3D11Hooks(device.Get());
    chain.Reset(); device.Reset(); DestroyWindow(window); UnregisterClassW(wc.lpszClassName,module);
    hook(state->presentTarget,reinterpret_cast<void*>(presentHook),reinterpret_cast<void**>(&state->present));
    hook(state->resizeTarget,reinterpret_cast<void*>(resizeHook),reinterpret_cast<void**>(&state->resize));
    hook(reinterpret_cast<void*>(api.workspace),reinterpret_cast<void*>(workspaceHook),reinterpret_cast<void**>(&state->workspace));
    hook(reinterpret_cast<void*>(api.manager),reinterpret_cast<void*>(managerHook),reinterpret_cast<void**>(&state->manager));
    for(void* target:{state->presentTarget,state->resizeTarget,reinterpret_cast<void*>(api.workspace),reinterpret_cast<void*>(api.manager)}) {
        auto status=MH_EnableHook(target); if(status!=MH_OK) throw std::runtime_error(std::string("Enable hook: ")+MH_StatusToString(status));
    }
}
}
extern "C" __declspec(dllexport) void dllStartPlugin() {
    if(state) return;
    state=std::make_unique<State>();
    char config[MAX_PATH]; GetModuleFileNameA(module,config,MAX_PATH);
    std::string ini=config; ini=ini.substr(0,ini.find_last_of('.'))+".ini";
    state->enabled=GetPrivateProfileIntA("observer","enabled",1,ini.c_str())!=0;
    state->experimentalStereo=GetPrivateProfileIntA("renderer","experimental_stereo",0,ini.c_str())!=0;
    char scale[32]{};GetPrivateProfileStringA("renderer","units_per_meter","8.55",scale,sizeof(scale),ini.c_str());
    char* scaleEnd=nullptr;const auto units=std::strtof(scale,&scaleEnd);if(scaleEnd!=scale && *scaleEnd==0 && std::isfinite(units) && units>=.01f && units<=1000) state->unitsPerMeter=units;
    state->gripPitch=iniNumber(ini,"grip_pitch",0.f,-90.f,90.f,"hands")*.01745329252f;
    std::string gearReport;const std::string root=ini.substr(0,ini.find_last_of("\\/"));
    const unsigned models=loadGear(std::wstring(root.begin(),root.end())+L"\\OpenKenshiVR\\gear",gearReport);
    log("VR gear models loaded=%u: %s",models,gearReport.c_str());
    if(!state->enabled) { log("OpenKenshiVR observer disabled in configuration"); return; }
    // The adapter applies it while the game renderer starts.
    if(state->experimentalStereo && GetPrivateProfileIntA("renderer","cascade_shadows",1,ini.c_str()))SetEnvironmentVariableA("OKVR_CASCADE_SHADOWS","1");
    try {install();if(state->experimentalStereo)chooseResolution(ini);pollGameAdapter();log("OpenKenshiVR x64 hooks installed; experimental stereo=%u",unsigned(state->experimentalStereo));}
    catch(const std::exception& e) {
        log("Plugin initialization failed: %s",e.what());
        if(state->gameReady && state->gameStop) state->gameStop();
        stopD3D11Hooks();
        for(void* target:{state->presentTarget,state->resizeTarget,reinterpret_cast<void*>(api.workspace),reinterpret_cast<void*>(api.manager)}) if(target) MH_DisableHook(target);
        MH_Uninitialize();
    }
}
extern "C" __declspec(dllexport) void dllStopPlugin() {
    if(!state) return;
    if(state->gameReady && state->gameStop) state->gameStop();
    resetRenderer();stopD3D11Hooks();
    for(void* target:{state->presentTarget,state->resizeTarget,reinterpret_cast<void*>(api.workspace),reinterpret_cast<void*>(api.manager)}) if(target) MH_DisableHook(target);
    MH_Uninitialize(); state.reset();
}
BOOL WINAPI DllMain(HINSTANCE instance,DWORD reason,LPVOID) {
    if(reason==DLL_PROCESS_ATTACH) { module=instance; DisableThreadLibraryCalls(instance); }
    return TRUE;
}
