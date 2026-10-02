// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef OKVR_GAME_BRIDGE_H
#define OKVR_GAME_BRIDGE_H
#include <stdint.h>
#pragma pack(push,8)
// This header is shared with the VS2010 adapter. No C++ library objects or
// ownership cross the module boundary. All matrices are row-major.
#define OKVR_GAME_ABI 10u
#define OKVR_MAX_UI_SURFACES 24u
enum OkvrUiSurfaceKind { OKVR_SURFACE_WINDOW=1,OKVR_SURFACE_WRIST=2,OKVR_SURFACE_ADORNMENT=3,OKVR_SURFACE_DRAG=4 };
struct OkvrUiSurfaceInfo {
    uint64_t id;
    uint32_t kind;
    int32_t x,y,width,height;
    char name[96];
    uint64_t ownerId;
};
struct OkvrObjectKey { uint32_t type,container,containerSerial,index,serial; };
enum OkvrUiEventKind { OKVR_UI_MOVE=1,OKVR_UI_DOWN=2,OKVR_UI_UP=3,OKVR_UI_SCROLL=4 };
struct OkvrUiEvent { uint32_t kind;int32_t x,y,value; };
struct OkvrPose { float position[3]; float orientation[4]; };
struct OkvrHandInput {
    OkvrPose grip,aim;
    uint32_t tracked,aimTracked;
    float trigger,squeeze,stickX,stickY;
    uint32_t select,primary,secondary,stickClick,menu;
};
struct OkvrFrameInput {
    uint32_t size,abi;
    uint64_t frameId;
    int64_t predictedTime;
    OkvrPose head;
    OkvrHandInput hands[2];
    float eyeProjection[2][16];
    OkvrPose eyePose[2];
    uint32_t active,focused,width,height;
    // Events originate from tracked VR actions. No desktop input is generated.
    uint32_t uiSurfaceVisible,uiEventCount;
    OkvrUiEvent uiEvents[8];
    uint32_t renderActive;
    float unitsPerMeter;
    float centerProjection[16]; // OGRE/OpenGL depth convention for culling
    OkvrPose worldTrackingOrigin; // Native game world, for simulation-thread actions
    uint32_t worldTrackingValid,meleeShapeValid;
    float meleeStart[3],meleeEnd[3];
    // Identity-bound render snapshot; stale equipment/selection cannot fire.
    OkvrObjectKey rigCharacterKey,heldWeaponKey;
    uint32_t heldWeaponValid;
    OkvrPose heldWeaponWorld;
    uint64_t uiTargetId;
    uint32_t uiInteractionActive;
};
struct OkvrGameState {
    uint32_t size,abi;
    uint64_t frameId;
    uint32_t ready,inGame,loading,uiVisible,uiCaptured;
    uint32_t weaponCategory,weaponPresent,rangedReady;
    uint64_t characterId,itemId;
    float worldScale,centerView[16],centerProjection[16];
    float headWorld[3],characterWorld[3];
    char weaponName[256],modelName[512];
    OkvrObjectKey characterKey,weaponKey;
    uint32_t characterCanAct,weaponTwoHanded,weaponIsMelee,weaponIsCrossbow;
    uint32_t uiDialogue,uiModal,uiInventory,uiCharacterEditor;
    float weaponWeight,weaponCut,weaponBlunt,weaponBleed,weaponRange;
    int32_t weaponShotsRemaining;
    uint64_t renderCamera;
    OkvrPose trackingOrigin;
    uint32_t trackingOriginValid,handsReady,heldWeaponReady;
    uint32_t meleeShapeValid;
    float meleeStart[3],meleeEnd[3];
    OkvrPose heldWeaponWorld;
    uint32_t supportGripReady,uiContext;
    float cameraFar; // Native configured far distance, before the VR override.
    uint32_t uiStats;
    uint32_t uiSurfaceCount;
    OkvrUiSurfaceInfo uiSurfaces[OKVR_MAX_UI_SURFACES];
    OkvrPose absoluteTrackingOrigin;
    // Final solver targets and native wrists, XR LOCAL metres, native wrist axes.
    OkvrPose handTarget[2],handActual[2];
    float handReachClamp[2],handSolveError[2];
    uint32_t rigMode,gamePaused;
    // Raw controller grips in calibrated native wrist axes, XR LOCAL metres,
    // before support-grip/reach correction; published with the solved wrists.
    OkvrPose handControllerWrist[2];
};
enum OkvrRenderEvent {OKVR_RENDER_ENTER=1,OKVR_RENDER_LEAVE=2,OKVR_RENDER_BIND_VERTEX=3};
enum OkvrRenderKind {OKVR_RENDER_SHARED=0,OKVR_RENDER_WORLD=1,OKVR_RENDER_SCREEN=2,OKVR_RENDER_OBJECT=3};
struct OkvrRenderScope {
    uint32_t size,abi,event,kind;
    uint64_t frameId,target;
    uint32_t width,height,mainCamera,identityView;
    // Borrowed strings are valid only during the callback. No allocation or
    // ownership crosses the compiler-runtime boundary.
    const char* vertexProgram;
    const char* pixelProgram;
};
struct OkvrHostServices {
    uint32_t size,abi;
    void (*log)(const char* message);
    void (*haptic)(uint32_t hand,float amplitude,float seconds);
    void (*renderScope)(const OkvrRenderScope* scope);
    void (*uiDrawScope)(uint64_t surfaceId);
};
typedef int (*OkvrGameStart)(const OkvrHostServices*);
typedef int (*OkvrGameBeginFrame)(const OkvrFrameInput*,OkvrGameState*);
typedef void (*OkvrGameEndFrame)();
typedef void (*OkvrGameStop)();
#pragma pack(pop)
#endif
