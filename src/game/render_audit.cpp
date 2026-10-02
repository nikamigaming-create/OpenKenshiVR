// SPDX-License-Identifier: GPL-3.0-or-later
// Bounded observations and versioned native pass scopes. The modern renderer
// decides whether to redirect GPU calls; no desktop input is generated here.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <string>
#include <ogre/OgreCamera.h>
#include <ogre/OgrePass.h>
#include <ogre/OgreGpuProgram.h>
#include <ogre/OgreRenderSystem.h>
#include <ogre/OgreSceneManager.h>
#include <ogre/OgreRenderTarget.h>
#include <ogre/OgreViewport.h>
#include <ogre/OgreSubEntity.h>
#include <ogre/OgreRenderOperation.h>
#include <ogre/Compositor/Pass/PassScene/OgreCompositorPassScene.h>
#include <ogre/Compositor/Pass/PassQuad/OgreCompositorPassQuad.h>
#include <core/Functions.h>
#include "render_audit.hpp"
#include "rig_visibility.hpp"
#include "rig_hand_geometry.hpp"
#include "rig_grip.hpp"
namespace okvr_game {
namespace {
typedef void (*SceneExecute)(Ogre::CompositorPassScene*,const Ogre::Camera*);
typedef void (*QuadExecute)(Ogre::CompositorPassQuad*,const Ogre::Camera*);
typedef void (*RenderObject)(Ogre::SceneManager*,Ogre::Renderable*,const Ogre::Pass*,bool,bool);
typedef void (*BindProgram)(Ogre::RenderSystem*,Ogre::GpuProgram*);
typedef bool (*IdentityProjection)(const Ogre::Renderable*);
SceneExecute sceneOriginal=0;QuadExecute quadOriginal=0;RenderObject objectOriginal=0;BindProgram bindOriginal=0;
IdentityProjection identityProjection=0;
void (*operationOriginal)(Ogre::SubEntity*,Ogre::RenderOperation&)=0;
bool initialized=false,wasLoaded=false;
volatile LONG active=0;
volatile LONG rendering=0;
void (*renderCallback)(const OkvrRenderScope*)=0;
unsigned loadedFrames=0,lines=0,dropped=0,scope=0;
uint64_t frameId=0;
DWORD auditThread=0;
DWORD renderThread=0;
FILE* file=0;
Ogre::Camera* mainCamera=0;
Ogre::RenderTarget* currentTarget=0;
Ogre::Camera* currentCamera=0;
bool observing() {return InterlockedCompareExchange(&active,0,0)!=0 && GetCurrentThreadId()==auditThread;}
bool inFrame() {return InterlockedCompareExchange(&rendering,0,0)!=0 && GetCurrentThreadId()==renderThread;}
void notify(unsigned event,unsigned kind,Ogre::RenderTarget* target,Ogre::Camera* camera,const Ogre::Pass* pass,bool identityView=false) {
    if(!renderCallback || !inFrame()) return;
    const std::string vs=pass?pass->getVertexProgramName():"",ps=pass?pass->getFragmentProgramName():"";
    OkvrRenderScope value={};value.size=sizeof(value);value.abi=OKVR_GAME_ABI;value.event=event;value.kind=kind;
    value.frameId=frameId;value.target=reinterpret_cast<uint64_t>(target);value.width=target?target->getWidth():0;value.height=target?target->getHeight():0;
    value.mainCamera=camera && camera==mainCamera;value.identityView=identityView;
    value.vertexProgram=vs.c_str();value.pixelProgram=ps.c_str();renderCallback(&value);
}
std::string quote(const std::string& input) {
    std::string result="\"";for(size_t i=0;i<input.size();++i) {char c=input[i];if(c=='"') result+='"';result+=(c=='\r'||c=='\n')?' ':c;}return result+'"';
}
void record(const char* kind,Ogre::RenderTarget* target,Ogre::Camera* camera,const Ogre::Pass* pass,Ogre::GpuProgram* program) {
    if(!observing()) return;
    if(lines>=8192) {++dropped;return;}
    ++lines;
    const std::string targetName=target?target->getName():"";
    const std::string vs=pass?pass->getVertexProgramName():"";
    const std::string ps=pass?pass->getFragmentProgramName():"";
    const std::string bound=program?program->getName():"";
    fprintf(file,"%llu,%lu,%u,%s,%s,%u,%u,%p,%u,%s,%s,%s\n",frameId,auditThread,scope,kind,quote(targetName).c_str(),target?target->getWidth():0,target?target->getHeight():0,camera,camera && camera==mainCamera,quote(vs).c_str(),quote(ps).c_str(),quote(bound).c_str());
}
void scene(Ogre::CompositorPassScene* pass,const Ogre::Camera* lodCamera) {
    if(!inFrame()) {sceneOriginal(pass,lodCamera);return;}
    Ogre::RenderTarget* saved=currentTarget;
    Ogre::Camera* savedCamera=currentCamera;currentCamera=pass->getCamera();
    currentTarget=pass->getViewport()?pass->getViewport()->getTarget():0;
    ++scope;record("scene_begin",currentTarget,pass->getCamera(),0,0);
    const unsigned kind=pass->getCamera()==mainCamera?OKVR_RENDER_WORLD:OKVR_RENDER_SHARED;
    notify(OKVR_RENDER_ENTER,kind,currentTarget,pass->getCamera(),0);
    try {sceneOriginal(pass,lodCamera);} catch(...) {notify(OKVR_RENDER_LEAVE,kind,currentTarget,pass->getCamera(),0);--scope;currentTarget=saved;currentCamera=savedCamera;throw;}
    notify(OKVR_RENDER_LEAVE,kind,currentTarget,pass->getCamera(),0);
    record("scene_end",currentTarget,pass->getCamera(),0,0);--scope;currentTarget=saved;currentCamera=savedCamera;
}
void quad(Ogre::CompositorPassQuad* pass,const Ogre::Camera* lodCamera) {
    if(!inFrame()) {quadOriginal(pass,lodCamera);return;}
    Ogre::RenderTarget* saved=currentTarget;
    currentTarget=pass->getViewport()?pass->getViewport()->getTarget():0;
    ++scope;record("quad_begin",currentTarget,0,pass->getPass(),0);
    notify(OKVR_RENDER_ENTER,OKVR_RENDER_SCREEN,currentTarget,0,pass->getPass());
    try {quadOriginal(pass,lodCamera);} catch(...) {notify(OKVR_RENDER_LEAVE,OKVR_RENDER_SCREEN,currentTarget,0,0);--scope;currentTarget=saved;throw;}
    notify(OKVR_RENDER_LEAVE,OKVR_RENDER_SCREEN,currentTarget,0,0);
    record("quad_end",currentTarget,0,pass->getPass(),0);--scope;currentTarget=saved;
}
void object(Ogre::SceneManager* manager,Ogre::Renderable* renderable,const Ogre::Pass* pass,bool lightScissoring,bool lightIteration) {
    if(!inFrame()) {objectOriginal(manager,renderable,pass,lightScissoring,lightIteration);return;}
    struct VisibilityScope {
        unsigned token;
        VisibilityScope(Ogre::Renderable* r,const Ogre::Pass* p,bool eye):token(beginRigVisibility(r,p,eye)){}
        ~VisibilityScope(){endRigVisibility(token);}
    } visibility(renderable,pass,currentCamera==mainCamera);
    if(visibility.token==1)return;
    // The detour's booleans control lighting; neither describes the projection.
    // Query the renderable so full-screen deferred lights keep clip coordinates.
    record("object",currentTarget,0,pass,0);notify(OKVR_RENDER_ENTER,OKVR_RENDER_OBJECT,currentTarget,0,pass,renderable && identityProjection(renderable));
    try {objectOriginal(manager,renderable,pass,lightScissoring,lightIteration);} catch(...) {notify(OKVR_RENDER_LEAVE,OKVR_RENDER_OBJECT,currentTarget,0,0);throw;}
    notify(OKVR_RENDER_LEAVE,OKVR_RENDER_OBJECT,currentTarget,0,0);
}
void operation(Ogre::SubEntity* entity,Ogre::RenderOperation& value) {
    operationOriginal(entity,value);
    if(inFrame())observeRigHandGeometry(frameId,entity,value);
    if(inFrame())applyRigGripOperation(frameId,entity,value);
    if(inFrame())filterRigOperation(entity,value);
}
void bind(Ogre::RenderSystem* renderer,Ogre::GpuProgram* program) {
    record("program",currentTarget,0,0,program);bindOriginal(renderer,program);
    // MyGUI binds directly, outside SceneManager renderable/pass scopes.
    // Report vertex bindings without adding a scope that never receives leave.
    if(renderCallback && inFrame() && program && program->getType()==Ogre::GPT_VERTEX_PROGRAM) {
        OkvrRenderScope value={};value.size=sizeof(value);value.abi=OKVR_GAME_ABI;
        value.event=OKVR_RENDER_BIND_VERTEX;value.frameId=frameId;
        const std::string name=program->getName();value.vertexProgram=name.c_str();
        renderCallback(&value);
    }
}
template<class T> bool hook(HMODULE ogre,const char* symbol,void* detour,T* original) {
    FARPROC address=GetProcAddress(ogre,symbol);
    return address && KenshiLib::AddHook(reinterpret_cast<void*>(address),detour,reinterpret_cast<void**>(original))==KenshiLib::SUCCESS;
}
}
bool initializeRenderAudit(void (*scopeCallback)(const OkvrRenderScope*)) {
    renderCallback=scopeCallback;if(initialized) return true;
    HMODULE ogre=GetModuleHandleW(L"OgreMain_x64.dll");if(!ogre) return false;
    identityProjection=reinterpret_cast<IdentityProjection>(GetProcAddress(ogre,"?getUseIdentityProjection@Renderable@Ogre@@QEBA_NXZ"));if(!identityProjection)return false;
    // An installed hook remains valid for process lifetime, even after the
    // observer stops; its inactive path forwards the original call unchanged.
    if(!sceneOriginal && !hook(ogre,"?execute@CompositorPassScene@Ogre@@UEAAXPEBVCamera@2@@Z",scene,&sceneOriginal)) return false;
    if(!quadOriginal && !hook(ogre,"?execute@CompositorPassQuad@Ogre@@UEAAXPEBVCamera@2@@Z",quad,&quadOriginal)) return false;
    if(!objectOriginal && !hook(ogre,"?renderSingleObject@SceneManager@Ogre@@IEAAXPEAVRenderable@2@PEBVPass@2@_N2@Z",object,&objectOriginal)) return false;
    if(!operationOriginal && !hook(ogre,"?getRenderOperation@SubEntity@Ogre@@UEAAXAEAVRenderOperation@2@@Z",operation,&operationOriginal)) return false;
    if(!bindOriginal && !hook(ogre,"?bindGpuProgram@RenderSystem@Ogre@@UEAAXPEAVGpuProgram@2@@Z",bind,&bindOriginal)) return false;
    initialized=true;return true;
}
void beginRenderAudit(uint64_t frame,bool loaded,Ogre::Camera* camera) {
    endRenderAudit();if(!initialized) return;
    frameId=frame;renderThread=GetCurrentThreadId();mainCamera=camera;scope=0;currentTarget=0;currentCamera=0;InterlockedExchange(&rendering,1);
    if(loaded && !wasLoaded) loadedFrames=0;
    wasLoaded=loaded;
    bool capture=frame<=2 || (loaded && loadedFrames<3);
    if(loaded) ++loadedFrames;
    if(!capture) return;
    char logPath[4096]={};if(GetEnvironmentVariableA("OKVR_LOG",logPath,sizeof(logPath))>=sizeof(logPath)) logPath[0]=0;
    std::string path=logPath;size_t slash=path.find_last_of("\\/");
    path=slash==std::string::npos?"":path.substr(0,slash+1);path+="OpenKenshiVR-render-audit.csv";
    FILE* existing=0;bool header=fopen_s(&existing,path.c_str(),"rb")!=0;if(existing) fclose(existing);
    if(fopen_s(&file,path.c_str(),"ab")!=0) return;
    if(header) fputs("frame,thread,scope,event,target,width,height,camera,is_main_camera,vertex_program,pixel_program,bound_program\n",file);
    auditThread=GetCurrentThreadId();lines=0;dropped=0;InterlockedExchange(&active,1);
    record("frame_begin",0,camera,0,0);
}
void endRenderAudit() {
    InterlockedExchange(&rendering,0);
    if(!file) {InterlockedExchange(&active,0);return;}
    record("frame_end",0,mainCamera,0,0);
    if(dropped) fprintf(file,"# frame %llu dropped %u rows: incomplete audit\n",frameId,dropped);
    InterlockedExchange(&active,0);fclose(file);file=0;currentTarget=0;
}
}
