// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef OKVR_GAME_BRIDGE_H
#define OKVR_GAME_BRIDGE_H
#include <stdint.h>
#pragma pack(push, 8)
// This header is shared with the VS2010 adapter. No C++ library objects or
// ownership cross the module boundary. All matrices are row-major.
#define OKVR_GAME_ABI 16u
#define OKVR_MAX_UI_SURFACES 24u

enum OkvrUiSurfaceKind {
    OKVR_SURFACE_WINDOW = 1,
    OKVR_SURFACE_WRIST = 2,
    OKVR_SURFACE_ADORNMENT = 3,
    OKVR_SURFACE_DRAG = 4,
    OKVR_SURFACE_HUD = 5,
    OKVR_SURFACE_PACK = 6,
    OKVR_SURFACE_BOOK = 7,
    OKVR_SURFACE_BAG = 8,
    // A native window whose content is fully published in OkvrSlateState.
    OKVR_SURFACE_REPLACED = 9,
    OKVR_SURFACE_SLATE = 10,
    OKVR_SURFACE_SPEECH = 11, // Words over a speaker's head, at anchor in the world
    OKVR_SURFACE_TRADE = 12,  // The other side of a trade, a body or a chest
    OKVR_SURFACE_MAP = 13
};

#define OKVR_WRIST_ID 0x7fffffffu
#define OKVR_RIGHT_WRIST_ID 0x7ffffffeu
#define OKVR_BOOK_ID 0x7ffffffdu

enum OkvrWristAction { OKVR_PACK = 1, OKVR_STATS = 2, OKVR_PAUSE = 3, OKVR_HUD = 4 };

struct OkvrUiSurfaceInfo {
    uint64_t id;
    uint32_t kind;
    int32_t x, y, width, height;
    char name[96];
    uint64_t ownerId;
    float anchor[3]; // Absolute game units, for speech only
};

struct OkvrObjectKey {
    uint32_t type, container, containerSerial, index, serial;
};

#define OKVR_PACK_ID 0x7ffffffcu
#define OKVR_ITEM_ID 0x7ffffffbu
#define OKVR_SLATE_ID 0x7ffffffau
#define OKVR_TRADE_ID 0x7ffffff9u
#define OKVR_MAP_ID 0x7ffffff8u
#define OKVR_SLATE_LINES 16u
#define OKVR_SKILLS 40u
#define OKVR_MEMBERS 128u
#define OKVR_SQUADS 32u
#define OKVR_TOWNS 256u
#define OKVR_FOREARM_SECTORS 16u
// The side of the world, a square about the origin, in game units.
#define OKVR_WORLD_SPAN 294912.f

enum OkvrSlateMode { OKVR_SLATE_NONE = 0, OKVR_SLATE_TALK = 1, OKVR_SLATE_ORDERS = 2 };

// Text of the live conversation or order list, UTF-8, colour codes removed.
struct OkvrSlateState {
    uint64_t revision;
    uint32_t mode, lineCount;
    char title[96], speaker[96], body[1024];
    char lines[OKVR_SLATE_LINES][256];
};

struct OkvrSkill {
    char name[40];
    int32_t base, current;
};

// What a companion can be told. The first is a lasting job, the others are the
// switches on Kenshi's own order bar.
enum OkvrOrder {
    OKVR_ORDER_FOLLOW,
    OKVR_ORDER_HOLD,
    OKVR_ORDER_PASSIVE,
    OKVR_ORDER_CHASE,
    OKVR_ORDER_RANGED,
    OKVR_ORDERS
};

struct OkvrSquadMember {
    OkvrObjectKey key;
    char name[48];
    int32_t blood, hunger; // percent and native hunger, -1 when unknown
    uint32_t down, dead;
    uint32_t squad;  // Index among the roster's squads
    uint32_t orders; // One bit for each OkvrOrder. Following means the owner.
};

struct OkvrRosterState {
    uint64_t revision;
    uint64_t company; // Changes only when people come, go or move.
    OkvrObjectKey owner;
    uint32_t skillCount, memberCount;
    int32_t money, day, minute;
    char ownerName[48];
    OkvrSkill skills[OKVR_SKILLS];
    OkvrSquadMember members[OKVR_MEMBERS];
    uint32_t squadCount, squadLimit, squadRoom; // Room is for people in one squad.
    char squads[OKVR_SQUADS][48];
};

enum OkvrSquadAct {
    OKVR_SQUAD_NONE,
    OKVR_SQUAD_BECOME,  // Continue as the one marked member
    OKVR_SQUAD_ORDER,   // Give or lift an order
    OKVR_SQUAD_MOVE,    // Into a squad, or into a new one past the last
    OKVR_SQUAD_DISBAND, // An empty squad
    OKVR_SQUAD_SEND     // Walk to a place and stay there
};

struct OkvrSquadRequest {
    uint64_t company; // The marks below count in exactly this company.
    uint32_t act, order, on, squad;
    uint32_t members[OKVR_MEMBERS / 32];
    float x, z; // Where to send them
};

// Where the first living member of a squad stands, and where they are bound.
struct OkvrMarch {
    float x, z, facing; // Radians about the vertical, from +Z towards +X
    float goalX, goalZ;
    uint32_t present, travelling;
};

struct OkvrTown {
    char name[48];
    float x, z;
    uint32_t detail; // 0 for the towns which even a map of the world names
};

// What a traveller can put on a map: the known towns and their own people.
// Squads are numbered as in the roster.
struct OkvrAtlasState {
    uint64_t revision;
    OkvrMarch owner;
    uint32_t squadCount, townCount;
    OkvrMarch squads[OKVR_SQUADS];
    OkvrTown towns[OKVR_TOWNS];
};

#define OKVR_PACK_SECTIONS 24u
#define OKVR_PACK_ITEMS 512u

struct OkvrPackSection {
    int32_t width, height, slot, limit;
    uint32_t enabled, equipped, bag;
    char name[48];
};

struct OkvrPackItem {
    OkvrObjectKey key;
    uint32_t section, compatible;
    int32_t x, y, width, height, quantity, function, slot;
    char name[96], model[224], diffuse[224];
    // One-based sole compatible stack in each section. Zero forbids a
    // merge, including ambiguous or partial automatic distribution.
    uint16_t stackInto[OKVR_PACK_SECTIONS];
};

struct OkvrPackState {
    // One revision covers the selection, equipped bag, sections and contents.
    uint64_t revision;
    OkvrObjectKey owner, bag;
    uint32_t sectionCount, itemCount, overflow;
    OkvrPackSection sections[OKVR_PACK_SECTIONS];
    OkvrPackItem items[OKVR_PACK_ITEMS];
};

// What stands open beside the pack. Stock has the pack's own form so both are
// drawn, aimed at and lifted from by the same code. Results use Kenshi's own
// numbering, plus one for goods which need the full menu.
enum OkvrTradeResult { OKVR_TRADE_DONE = 0, OKVR_TRADE_STOLEN = 100, OKVR_TRADE_OPEN_BAG = 101 };

struct OkvrTradeState {
    uint32_t paid, resultSerial, result, resultMode;
    int32_t myMoney, theirMoney;
    char title[64];
    // Offers for the pack's items, valid for exactly this pack revision.
    uint64_t offerRevision;
    int32_t offer[OKVR_PACK_ITEMS], price[OKVR_PACK_ITEMS];
    OkvrPackState stock; // Last, so a short stock is copied short.
};

enum OkvrTradeMode {
    OKVR_TRADE_NONE = 0,
    OKVR_TRADE_TAKE = 1,
    OKVR_TRADE_GIVE = 2,
    OKVR_TRADE_CLOSE = 3
};

struct OkvrPackMove {
    uint64_t revision;
    OkvrObjectKey item;
    uint32_t index, destination;
    int32_t x, y;
};

enum OkvrUiEventKind { OKVR_UI_MOVE = 1, OKVR_UI_DOWN = 2, OKVR_UI_UP = 3, OKVR_UI_SCROLL = 4 };

struct OkvrUiEvent {
    uint32_t kind;
    int32_t x, y, value;
};

struct OkvrPose {
    float position[3];
    float orientation[4];
};

struct OkvrHandInput {
    OkvrPose grip, aim;
    uint32_t tracked, aimTracked;
    float trigger, squeeze, stickX, stickY;
    uint32_t select, primary, secondary, stickClick, menu;
};

struct OkvrFrameInput {
    uint32_t size, abi;
    uint64_t frameId;
    int64_t predictedTime;
    OkvrPose head;
    OkvrHandInput hands[2];
    float eyeProjection[2][16];
    OkvrPose eyePose[2];
    uint32_t active, focused, width, height;
    // Events originate from tracked VR actions. No desktop input is generated.
    uint32_t uiSurfaceVisible, uiEventCount;
    OkvrUiEvent uiEvents[8];
    uint32_t renderActive;
    float unitsPerMeter;
    float centerProjection[16];   // OGRE/OpenGL depth convention for culling
    OkvrPose worldTrackingOrigin; // Native game world, for simulation-thread actions
    uint32_t worldTrackingValid, meleeShapeValid;
    float meleeStart[3], meleeEnd[3];
    // Identity-bound render snapshot; stale equipment/selection cannot fire.
    OkvrObjectKey rigCharacterKey, heldWeaponKey;
    uint32_t heldWeaponValid;
    OkvrPose heldWeaponWorld;
    uint64_t uiTargetId;
    uint32_t uiInteractionActive;
    uint32_t uiResting; // A pointer only rests on VR gear; nothing is pressed or held.
    uint32_t wristAction, wristWasOpen, gearHand, packHeldMask;
    OkvrObjectKey wristOwner;
    OkvrPackMove packMove;
    // Lifted out of one container and let go over the other. The revision
    // belongs to the container it came from.
    uint32_t tradeMode;
    OkvrPackMove tradeMove;
    // One-based answer or order on exactly this slate revision. Dismiss
    // puts an order list away. Neither can reach a later conversation.
    uint64_t slateRevision;
    uint32_t slateLine, slateDismiss;
    OkvrSquadRequest squadRequest;
    uint32_t speedRequest; // 1, 2 or 5
    uint32_t snapDegrees; // Right stick, 0 off or 15, 30, 45 degrees
};

// What the skin and clothes take up around a solved forearm, in XR local axes
// and meters.
struct OkvrForearm {
    float zero[3]; // Direction of the first sector, or no length when unknown
    // How far they reach from the wrist-to-elbow axis, in its half next to
    // the wrist and then the other. Sectors turn right-handed around the axis.
    float clearance[2][OKVR_FOREARM_SECTORS];
};

struct OkvrGameState {
    uint32_t size, abi;
    uint64_t frameId;
    uint32_t ready, inGame, loading, uiVisible, uiCaptured;
    uint32_t weaponCategory, weaponPresent, rangedReady;
    uint64_t characterId, itemId;
    float worldScale, centerView[16], centerProjection[16];
    float headWorld[3], characterWorld[3];
    char weaponName[256], modelName[512];
    OkvrObjectKey characterKey, weaponKey;
    uint32_t characterCanAct, weaponTwoHanded, weaponIsMelee, weaponIsCrossbow;
    uint32_t uiDialogue, uiModal, uiInventory, uiCharacterEditor;
    float weaponWeight, weaponCut, weaponBlunt, weaponBleed, weaponRange;
    int32_t weaponShotsRemaining;
    uint64_t renderCamera;
    OkvrPose trackingOrigin;
    uint32_t trackingOriginValid, handsReady, heldWeaponReady;
    uint32_t meleeShapeValid;
    float meleeStart[3], meleeEnd[3];
    OkvrPose heldWeaponWorld;
    uint32_t supportGripReady, uiContext;
    // Layout size of the native GUI. It keeps a desktop shape while the eye
    // image follows the headset. Zero means the eye image size.
    uint32_t uiWidth, uiHeight;
    float cameraFar; // Native configured far distance, before the VR override.
    uint32_t uiStats;
    uint32_t uiSurfaceCount;
    OkvrUiSurfaceInfo uiSurfaces[OKVR_MAX_UI_SURFACES];
    OkvrPose absoluteTrackingOrigin;
    // Final solver targets and native wrists, XR LOCAL metres, native wrist axes.
    OkvrPose handTarget[2], handActual[2];
    float handReachClamp[2], handSolveError[2];
    uint32_t rigMode, gamePaused;
    // Raw controller grips in calibrated native wrist axes, XR LOCAL metres,
    // before support-grip/reach correction; published with the solved wrists.
    OkvrPose handControllerWrist[2];
    float blood, maxBlood, hunger;
    uint32_t vitalsValid;
    OkvrPose elbowActual[2];
    OkvrForearm forearm[2];
    // Optional host-owned output storage. Only written during BeginFrame.
    // Keep large item arrays out of the native action queue and its stack.
    OkvrPackState* pack;
    float limbHealth[4], limbMax[4];
    // Host-owned storage with the same contract as pack.
    OkvrSlateState* slate;
    OkvrRosterState* roster;
    OkvrTradeState* trade;
    OkvrAtlasState* atlas;
    float gameSpeed;
};

enum OkvrRenderEvent { OKVR_RENDER_ENTER = 1, OKVR_RENDER_LEAVE = 2, OKVR_RENDER_BIND_VERTEX = 3 };

enum OkvrRenderKind {
    OKVR_RENDER_SHARED = 0,
    OKVR_RENDER_WORLD = 1,
    OKVR_RENDER_SCREEN = 2,
    OKVR_RENDER_OBJECT = 3
};

struct OkvrRenderScope {
    uint32_t size, abi, event, kind;
    uint64_t frameId, target;
    uint32_t width, height, mainCamera, identityView;
    // Borrowed strings are valid only during the callback. No allocation or
    // ownership crosses the compiler-runtime boundary.
    const char* vertexProgram;
    const char* pixelProgram;
};

struct OkvrHostServices {
    uint32_t size, abi;
    void (*log)(const char* message);
    void (*haptic)(uint32_t hand, float amplitude, float seconds);
    void (*renderScope)(const OkvrRenderScope* scope);
    void (*uiDrawScope)(uint64_t surfaceId);
};

typedef int (*OkvrGameStart)(const OkvrHostServices*);
typedef int (*OkvrGameBeginFrame)(const OkvrFrameInput*, OkvrGameState*);
typedef void (*OkvrGameEndFrame)();
typedef void (*OkvrGameStop)();
#pragma pack(pop)
#endif
