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
#include "render_audit.hpp"
#include "hook.hpp"
#include "rig_visibility.hpp"
#include "rig_hand_geometry.hpp"
#include "rig_grip.hpp"

namespace okvr_game {
namespace {
typedef bool (*IdentityProjection)(const Ogre::Renderable*);
void (*sceneOriginal)(Ogre::CompositorPassScene*, const Ogre::Camera*) = 0;
void (*quadOriginal)(Ogre::CompositorPassQuad*, const Ogre::Camera*) = 0;
void (*objectOriginal)(Ogre::SceneManager*, Ogre::Renderable*, const Ogre::Pass*, bool, bool) = 0;
void (*bindOriginal)(Ogre::RenderSystem*, Ogre::GpuProgram*) = 0;
void (*operationOriginal)(Ogre::SubEntity*, Ogre::RenderOperation&) = 0;
IdentityProjection identityProjection = 0;
void (*renderCallback)(const OkvrRenderScope*) = 0;
bool initialized = false;

// The frame between beginRenderAudit and endRenderAudit, on its own thread.
volatile LONG rendering = 0;
DWORD renderThread = 0;
uint64_t frameId = 0;
Ogre::Camera* mainCamera = 0;
Ogre::RenderTarget* currentTarget = 0;
Ogre::Camera* currentCamera = 0;
unsigned depth = 0;

// The few frames written out as evidence.
const unsigned AUDITED_LOADED_FRAMES = 3;
const unsigned MAX_AUDIT_LINES = 8192;
volatile LONG active = 0;
DWORD auditThread = 0;
bool wasLoaded = false;
unsigned loadedFrames = 0, lines = 0, dropped = 0;
FILE* file = 0;

bool observing() {
    return InterlockedCompareExchange(&active, 0, 0) != 0 && GetCurrentThreadId() == auditThread;
}

bool inFrame() {
    return InterlockedCompareExchange(&rendering, 0, 0) != 0
        && GetCurrentThreadId() == renderThread;
}

// Runs twice for every object drawn, so names are lent, never copied.
void notify(unsigned event, unsigned kind, Ogre::Camera* camera, const Ogre::Pass* pass,
    bool identityView = false) {
    if (!renderCallback || !inFrame())
        return;
    OkvrRenderScope value = {};
    value.size = sizeof(value);
    value.abi = OKVR_GAME_ABI;
    value.event = event;
    value.kind = kind;
    value.frameId = frameId;
    value.target = reinterpret_cast<uint64_t>(currentTarget);
    value.width = currentTarget ? currentTarget->getWidth() : 0;
    value.height = currentTarget ? currentTarget->getHeight() : 0;
    value.mainCamera = camera && camera == mainCamera;
    value.identityView = identityView;
    value.vertexProgram = pass ? pass->getVertexProgramName().c_str() : "";
    value.pixelProgram = pass ? pass->getFragmentProgramName().c_str() : "";
    renderCallback(&value);
}

std::string quote(const std::string& input) {
    std::string result = "\"";
    for (size_t i = 0; i < input.size(); ++i) {
        char c = input[i];
        if (c == '"')
            result += '"';
        result += (c == '\r' || c == '\n') ? ' ' : c;
    }
    return result + '"';
}

void record(const char* kind, Ogre::RenderTarget* target, Ogre::Camera* camera,
    const Ogre::Pass* pass, Ogre::GpuProgram* program) {
    if (!observing())
        return;
    if (lines >= MAX_AUDIT_LINES) {
        ++dropped;
        return;
    }
    ++lines;
    const std::string targetName = target ? target->getName() : "";
    const std::string vs = pass ? pass->getVertexProgramName() : "";
    const std::string ps = pass ? pass->getFragmentProgramName() : "";
    const std::string bound = program ? program->getName() : "";
    fprintf(file, "%llu,%lu,%u,%s,%s,%u,%u,%p,%u,%s,%s,%s\n", frameId, auditThread, depth, kind,
        quote(targetName).c_str(), target ? target->getWidth() : 0,
        target ? target->getHeight() : 0, camera, camera && camera == mainCamera, quote(vs).c_str(),
        quote(ps).c_str(), quote(bound).c_str());
}

// The target and camera of a compositor pass, for everything drawn inside it.
struct PassScope {
    Ogre::RenderTarget* previousTarget;
    Ogre::Camera* previousCamera;

    PassScope(const Ogre::Viewport* viewport, Ogre::Camera* camera)
        : previousTarget(currentTarget), previousCamera(currentCamera) {
        currentTarget = viewport ? viewport->getTarget() : 0;
        currentCamera = camera;
        ++depth;
    }

    ~PassScope() {
        --depth;
        currentTarget = previousTarget;
        currentCamera = previousCamera;
    }
};

// Tells the renderer what the calls inside belong to, on every way out.
struct ReportedScope {
    unsigned kind;
    Ogre::Camera* camera;

    ReportedScope(unsigned k, Ogre::Camera* c, const Ogre::Pass* pass, bool identityView = false)
        : kind(k), camera(c) {
        notify(OKVR_RENDER_ENTER, kind, camera, pass, identityView);
    }

    ~ReportedScope() { notify(OKVR_RENDER_LEAVE, kind, camera, 0); }
};

void scene(Ogre::CompositorPassScene* pass, const Ogre::Camera* lodCamera) {
    if (!inFrame()) {
        sceneOriginal(pass, lodCamera);
        return;
    }
    Ogre::Camera* camera = pass->getCamera();
    PassScope passScope(pass->getViewport(), camera);
    record("scene_begin", currentTarget, camera, 0, 0);
    {
        ReportedScope reported(
            camera == mainCamera ? OKVR_RENDER_WORLD : OKVR_RENDER_SHARED, camera, 0);
        sceneOriginal(pass, lodCamera);
    }
    record("scene_end", currentTarget, camera, 0, 0);
}

void quad(Ogre::CompositorPassQuad* pass, const Ogre::Camera* lodCamera) {
    if (!inFrame()) {
        quadOriginal(pass, lodCamera);
        return;
    }
    PassScope passScope(pass->getViewport(), currentCamera);
    record("quad_begin", currentTarget, 0, pass->getPass(), 0);
    {
        ReportedScope reported(OKVR_RENDER_SCREEN, 0, pass->getPass());
        quadOriginal(pass, lodCamera);
    }
    record("quad_end", currentTarget, 0, pass->getPass(), 0);
}

void object(Ogre::SceneManager* manager, Ogre::Renderable* renderable, const Ogre::Pass* pass,
    bool lightScissoring, bool lightIteration) {
    if (!inFrame()) {
        objectOriginal(manager, renderable, pass, lightScissoring, lightIteration);
        return;
    }

    struct VisibilityScope {
        const bool hidden;

        VisibilityScope(Ogre::Renderable* r, const Ogre::Pass* p, bool eye)
            : hidden(beginRigVisibility(r, p, eye)) {}

        ~VisibilityScope() { endRigVisibility(); }
    } visibility(renderable, pass, currentCamera == mainCamera);

    if (visibility.hidden)
        return;
    record("object", currentTarget, 0, pass, 0);
    // The detour's booleans control lighting; neither describes the projection.
    // Query the renderable so full-screen deferred lights keep clip coordinates.
    ReportedScope reported(
        OKVR_RENDER_OBJECT, 0, pass, renderable && identityProjection(renderable));
    objectOriginal(manager, renderable, pass, lightScissoring, lightIteration);
}

void operation(Ogre::SubEntity* entity, Ogre::RenderOperation& value) {
    operationOriginal(entity, value);
    if (!inFrame())
        return;
    observeRigHandGeometry(frameId, entity, value);
    applyRigGripOperation(frameId, entity, value);
    filterRigOperation(entity, value);
}

void bind(Ogre::RenderSystem* renderer, Ogre::GpuProgram* program) {
    record("program", currentTarget, 0, 0, program);
    bindOriginal(renderer, program);
    // MyGUI binds directly, outside SceneManager renderable/pass scopes.
    // Report vertex bindings without adding a scope that never receives leave.
    if (renderCallback && inFrame() && program && program->getType() == Ogre::GPT_VERTEX_PROGRAM) {
        OkvrRenderScope value = {};
        value.size = sizeof(value);
        value.abi = OKVR_GAME_ABI;
        value.event = OKVR_RENDER_BIND_VERTEX;
        value.frameId = frameId;
        value.vertexProgram = program->getName().c_str();
        renderCallback(&value);
    }
}

std::string auditPath() {
    char log[4096] = {};
    if (GetEnvironmentVariableA("OKVR_LOG", log, sizeof(log)) >= sizeof(log))
        log[0] = 0;
    const std::string path = log;
    const size_t slash = path.find_last_of("\\/");
    return (slash == std::string::npos ? "" : path.substr(0, slash + 1))
        + "OpenKenshiVR-render-audit.csv";
}

bool openAuditFile() {
    const std::string path = auditPath();
    FILE* existing = 0;
    const bool isNew = fopen_s(&existing, path.c_str(), "rb") != 0;
    if (existing)
        fclose(existing);
    if (fopen_s(&file, path.c_str(), "ab") != 0)
        return false;
    if (isNew)
        fputs("frame,thread,scope,event,target,width,height,camera,is_main_camera,vertex_program,"
              "pixel_program,bound_program\n",
            file);
    return true;
}

// The first frames, and the first after each loading screen.
bool isAuditedFrame(bool loaded) {
    if (loaded && !wasLoaded)
        loadedFrames = 0;
    wasLoaded = loaded;
    const bool audited = frameId <= 2 || (loaded && loadedFrames < AUDITED_LOADED_FRAMES);
    if (loaded)
        ++loadedFrames;
    return audited;
}
} // namespace

bool initializeRenderAudit(void (*scopeCallback)(const OkvrRenderScope*)) {
    renderCallback = scopeCallback;
    if (initialized)
        return true;
    HMODULE ogre = GetModuleHandleW(L"OgreMain_x64.dll");
    if (!ogre)
        return false;
    identityProjection = reinterpret_cast<IdentityProjection>(
        GetProcAddress(ogre, "?getUseIdentityProjection@Renderable@Ogre@@QEBA_NXZ"));
    // An installed hook remains valid for process lifetime, even after the
    // observer stops; its inactive path forwards the original call unchanged.
    initialized = identityProjection
        && hookExport(
            ogre, "?execute@CompositorPassScene@Ogre@@UEAAXPEBVCamera@2@@Z", scene, &sceneOriginal)
        && hookExport(
            ogre, "?execute@CompositorPassQuad@Ogre@@UEAAXPEBVCamera@2@@Z", quad, &quadOriginal)
        && hookExport(ogre,
            "?renderSingleObject@SceneManager@Ogre@@IEAAXPEAVRenderable@2@PEBVPass@2@_N2@Z", object,
            &objectOriginal)
        && hookExport(ogre, "?getRenderOperation@SubEntity@Ogre@@UEAAXAEAVRenderOperation@2@@Z",
            operation, &operationOriginal)
        && hookExport(ogre, "?bindGpuProgram@RenderSystem@Ogre@@UEAAXPEAVGpuProgram@2@@Z", bind,
            &bindOriginal);
    return initialized;
}

void beginRenderAudit(uint64_t frame, bool loaded, Ogre::Camera* camera) {
    endRenderAudit();
    if (!initialized)
        return;
    frameId = frame;
    renderThread = GetCurrentThreadId();
    mainCamera = camera;
    depth = 0;
    currentTarget = 0;
    currentCamera = 0;
    InterlockedExchange(&rendering, 1);
    if (!isAuditedFrame(loaded) || !openAuditFile())
        return;
    auditThread = renderThread;
    lines = 0;
    dropped = 0;
    InterlockedExchange(&active, 1);
    record("frame_begin", 0, camera, 0, 0);
}

void endRenderAudit() {
    InterlockedExchange(&rendering, 0);
    if (!file) {
        InterlockedExchange(&active, 0);
        return;
    }
    record("frame_end", 0, mainCamera, 0, 0);
    if (dropped)
        fprintf(file, "# frame %llu dropped %u rows: incomplete audit\n", frameId, dropped);
    InterlockedExchange(&active, 0);
    fclose(file);
    file = 0;
    currentTarget = 0;
}
} // namespace okvr_game
