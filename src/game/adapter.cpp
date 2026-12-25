// SPDX-License-Identifier: GPL-3.0-or-later
// Compiled with VC++ 2010 to match Kenshi, OGRE and MyGUI object layouts.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <kenshi/Kenshi.h>
#include <kenshi/Globals.h>
#include <kenshi/GameWorld.h>
#include <kenshi/Character.h>
#include <kenshi/KingOfRenderThread.h>
#include <kenshi/Renderer.h>
#include <kenshi/OptionsHolder.h>
#include <kenshi/CameraClass.h>
#include <kenshi/MedicalSystem.h>
#include <kenshi/Gear.h>
#include <kenshi/GunClass.h>
#include <kenshi/combat/RangedCombatClass.h>
#include <kenshi/gui/ForgottenGUI.h>
#include <ogre/OgreRoot.h>
#include "okvr/game_bridge.h"
#include "ui_surfaces.hpp"
#include "ui.hpp"
#include "render_audit.hpp"
#include "rig.hpp"
#include "squad.hpp"
#include "gameplay.hpp"
#include "control_lease.hpp"
#include "environment.hpp"
#include "hook.hpp"
#include "host.hpp"
#include "identity.hpp"

namespace {
OkvrHostServices services = {};
bool started = false;
} // namespace

namespace okvr_game {
void note(const char* message) {
    if (services.log)
        services.log(message);
}

void noteFormat(const char* format, ...) {
    char message[768];
    va_list values;
    va_start(values, format);
    _vsnprintf_s(message, sizeof(message), _TRUNCATE, format, values);
    va_end(values);
    note(message);
}

void pulseRightHand(float amplitude, float seconds) {
    if (services.haptic)
        services.haptic(1, amplitude, seconds);
}
} // namespace okvr_game

namespace {
using okvr_game::keyOf;
using okvr_game::note;
using okvr_game::noteFormat;

uint64_t objectId(const OkvrObjectKey& key) {
    return (uint64_t(key.serial) << 32) | key.index;
}

// The names of the weapon in hand. Native names are built anew on every call,
// so ask only when the weapon changes.
struct WeaponNames {
    OkvrObjectKey weapon;
    char name[256], model[512];
} weaponNames = {};

void describeCrossbow(Character* character, Crossbow* bow, OkvrGameState& output) {
    output.weaponIsCrossbow = 1;
    output.weaponRange = bow->getRangeInUnits();
    if (GunClass* gun = bow->gunClass) {
        output.weaponShotsRemaining = gun->numShotsCurrent;
        output.rangedReady = gun->isActive() && !gun->isReloading()
            && !(character->rangedCombat && character->rangedCombat->_isReloading)
            && gun->numShotsCurrent > 0;
    }
}

void describeWeapon(Character* character, OkvrGameState& output) {
    Weapon* weapon = character ? character->getCurrentWeapon() : 0;
    output.weaponCategory = SKILL_UNARMED;
    if (!weapon) {
        memset(&weaponNames, 0, sizeof(weaponNames));
        return;
    }
    output.weaponPresent = 1;
    output.weaponKey = keyOf(weapon->getHandle());
    output.itemId = objectId(output.weaponKey);
    output.weaponCategory = weapon->getCategory();
    output.weaponTwoHanded = weapon->is2HandedOnly();
    output.weaponWeight = weapon->getCombatWeight();
    output.weaponBleed = weapon->bleedDamage;
    if (!okvr_pack::same(weaponNames.weapon, output.weaponKey)) {
        weaponNames.weapon = output.weaponKey;
        strncpy_s(weaponNames.name, weapon->getName().c_str(), _TRUNCATE);
        strncpy_s(weaponNames.model, weapon->getModelName().c_str(), _TRUNCATE);
    }
    memcpy(output.weaponName, weaponNames.name, sizeof(output.weaponName));
    memcpy(output.modelName, weaponNames.model, sizeof(output.modelName));
    if (Sword* sword = weapon->isSword()) {
        output.weaponIsMelee = 1;
        output.weaponCut = sword->cutDamage;
        output.weaponBlunt = sword->bluntDamage;
    }
    if (Crossbow* bow = weapon->isCrossbow())
        describeCrossbow(character, bow, output);
}

bool (*originalSetupConfig)(Renderer*) = 0;

// Kenshi's warped shadow map puts the player in its corner and covers about 45
// degrees to each side of the view, so a headset sees where it ends. Cascades
// follow the view instead. The renderer reads this once, while it starts.
void chooseShadows() {
    if (!okvr_game::environmentIs("OKVR_CASCADE_SHADOWS", '1'))
        return;
    if (!options) {
        note("Shadow method unchanged: game options are not loaded yet");
        return;
    }
    if (options->shadowMode != 2)
        return;
    options->shadowMode = 1;
    note("Shadow method: cascades for this session (settings.cfg asks for warped)");
}

bool setupConfig(Renderer* renderer) {
    struct Shadows {
        ~Shadows() { chooseShadows(); }
    } afterwards;

    if (!okvr_game::environmentIs("OKVR_SKIP_LAUNCHER", '1'))
        return originalSetupConfig(renderer);
    // Opt-in test/VR bootstrap using OGRE's saved renderer settings. This does
    // not generate a mouse/key event or count as a launcher interaction test.
    if (!started)
        return originalSetupConfig(renderer);
    bool restored = renderer && renderer->getRoot() && renderer->getRoot()->restoreConfig();
    note(restored ? "Saved render configuration accepted; launcher bypass enabled"
                  : "Saved render configuration rejected; using normal launcher");
    return restored ? true : originalSetupConfig(renderer);
}
} // namespace

extern "C" __declspec(dllexport) int OKVR_Game_Start(const OkvrHostServices* host) {
    if (!host || host->abi != OKVR_GAME_ABI || host->size != sizeof(*host))
        return -1;
    if (started)
        return 1;
    // Pointer stubs remain zero until RE_Kenshi has initialized its matching RVA table.
    if (!KenshiLib::GetRealAddress(&KingOfRenderThread::mainloop))
        return 0;
    if (KenshiLib::GetKenshiVersion().GetVersion() != "1.0.65")
        return -2;
    services = *host;
    noteFormat("VC100 game adapter ready: string=%u hand=%u CameraClass=%u Renderer=%u",
        unsigned(sizeof(std::string)), unsigned(sizeof(hand)), unsigned(sizeof(CameraClass)),
        unsigned(sizeof(Renderer)));
    if ((okvr_game::environmentIs("OKVR_SKIP_LAUNCHER", '1')
            || okvr_game::environmentIs("OKVR_CASCADE_SHADOWS", '1'))
        && !okvr_game::hookOnce(
            KenshiLib::GetRealAddress(&Renderer::setupConfig), setupConfig, &originalSetupConfig)) {
        note("Cannot install saved-configuration bootstrap");
        return -3;
    }
    if (!okvr_game::initializeUi()) {
        note("Cannot install UI-thread input consumer");
        return -4;
    }
    if (!okvr_game::initializeUiSurfaces(services.uiDrawScope)) {
        note("Native window capture hooks unavailable");
        return -8;
    }
    if (!okvr_game::initializeRenderAudit(services.renderScope)) {
        note("Render pass scopes unavailable; one or more OGRE exports did not match");
        return -5;
    }
    if (!okvr_game::initializeRig()) {
        note("Equipped-item rig callbacks unavailable");
        return -6;
    }
    if (!okvr_game::initializeSquad()) {
        note("Recruiting hook unavailable");
        return -9;
    }
    if (!okvr_game::initializeGameplay()) {
        note("Cannot install manual combat ownership");
        return -7;
    }
    started = true;
    return 1;
}

namespace {
// Clears the frame's output but for the storage the host lends it.
void resetOutput(OkvrGameState& output, uint64_t frameId) {
    OkvrPackState* pack = output.pack;
    OkvrSlateState* slate = output.slate;
    OkvrRosterState* roster = output.roster;
    OkvrTradeState* trade = output.trade;
    OkvrAtlasState* atlas = output.atlas;
    memset(&output, 0, sizeof(output));
    output.pack = pack;
    output.slate = slate;
    output.roster = roster;
    output.trade = trade;
    output.atlas = atlas;
    output.size = sizeof(output);
    output.abi = OKVR_GAME_ABI;
    output.frameId = frameId;
}

// Tells the consumers that the controllers are at rest.
void submitIdle(const OkvrFrameInput& input) {
    OkvrFrameInput idle = input;
    idle.active = 0;
    okvr_game::submitUi(idle);
}

void addGear(OkvrGameState& output, uint64_t id, unsigned kind, const char* name) {
    if (output.uiSurfaceCount == OKVR_MAX_UI_SURFACES)
        return;
    OkvrUiSurfaceInfo& surface = output.uiSurfaces[output.uiSurfaceCount++];
    memset(&surface, 0, sizeof(surface));
    surface.id = id;
    surface.kind = kind;
    strcpy_s(surface.name, name);
}

void describeVitals(Character* character, OkvrGameState& output) {
    MedicalSystem* medical = character->getMedical();
    if (!medical)
        return;
    MedicalSystem::HealthPartStatus* limbs[] = {
        medical->leftArm, medical->rightArm, medical->leftLeg, medical->rightLeg};
    for (unsigned i = 0; i < 4; ++i)
        if (limbs[i]) {
            output.limbHealth[i] = limbs[i]->flesh;
            output.limbMax[i] = limbs[i]->maxHealth();
        }
    output.blood = medical->blood;
    output.maxBlood = medical->getMaxBlood();
    output.hunger = 100.f * medical->hunger;
    output.vitalsValid = 1;
}

// The VR gear the player may use now, listed like the native windows.
void describeGear(Character* character, OkvrGameState& output) {
    if (output.loading || output.uiModal || output.uiCharacterEditor)
        return;
    const bool slate = output.slate && output.slate->mode;
    const bool talking = output.uiDialogue || output.uiContext;
    if (talking && !slate)
        return;
    if (output.uiSurfaceCount < OKVR_MAX_UI_SURFACES) {
        addGear(output, OKVR_WRIST_ID, OKVR_SURFACE_WRIST, "VR wrist");
        addGear(output, OKVR_RIGHT_WRIST_ID, OKVR_SURFACE_WRIST, "VR wrist");
        if (!talking) {
            addGear(output, OKVR_BOOK_ID, OKVR_SURFACE_BOOK, "Field guide");
            addGear(output, OKVR_MAP_ID, OKVR_SURFACE_MAP, "Map");
        }
        describeVitals(character, output);
    }
    if (talking)
        addGear(output, OKVR_SLATE_ID, OKVR_SURFACE_SLATE, "Slate");
}

void copyVector(float (&out)[3], const Ogre::Vector3& v) {
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
}

void describeCharacter(Character* character, OkvrGameState& output) {
    output.inGame = 1;
    output.characterKey = keyOf(character->getHandle());
    output.characterId = objectId(output.characterKey);
    describeGear(character, output);
    output.characterCanAct =
        character->isPlayerCharacter() && !character->isDead() && !character->isUnconcious();
    copyVector(output.characterWorld, character->getPosition());
}

void describeCamera(Ogre::Camera* camera, OkvrGameState& output) {
    memcpy(output.centerView, camera->getViewMatrix()[0], sizeof(output.centerView));
    // Shader auto-parameters use right-handed coordinates with D3D depth.
    // getProjectionMatrixRS() can be left-handed (the fixed-function variant)
    // and inverting it against shader clip positions reverses the visible half-space.
    memcpy(output.centerProjection, camera->getProjectionMatrixWithRSDepth()[0],
        sizeof(output.centerProjection));
    copyVector(output.headWorld, camera->getDerivedPosition());
}

// The packet the simulation acts on: controllers, and where the solved rig
// placed them in the world. Publishes that origin too.
void submitControls(const OkvrFrameInput& input, OkvrGameState& output) {
    OkvrFrameInput controls = input;
    controls.worldTrackingValid = output.trackingOriginValid;
    controls.worldTrackingOrigin = output.trackingOrigin;
    if (output.trackingOriginValid) {
        const Ogre::Vector3 shift = au->render->getSceneRelativeOrigin();
        controls.worldTrackingOrigin.position[0] += shift.x;
        controls.worldTrackingOrigin.position[1] += shift.y;
        controls.worldTrackingOrigin.position[2] += shift.z;
    }
    output.absoluteTrackingOrigin = controls.worldTrackingOrigin;
    controls.meleeShapeValid = output.meleeShapeValid;
    memcpy(controls.meleeStart, output.meleeStart, sizeof(controls.meleeStart));
    memcpy(controls.meleeEnd, output.meleeEnd, sizeof(controls.meleeEnd));
    controls.rigCharacterKey = output.characterKey;
    controls.heldWeaponKey = output.weaponKey;
    controls.heldWeaponValid = output.heldWeaponReady;
    controls.heldWeaponWorld = output.heldWeaponWorld;
    okvr_game::submitUi(controls);
}

void noteFrame(const OkvrGameState& output, Ogre::Camera* camera, Character* character) {
    static unsigned long frames = 0;
    if (++frames != 1 && frames % 600 != 0)
        return;
    noteFormat("Game frame %lu: camera=%p xyz=%.2f,%.2f,%.2f character=%p loading=%u UI=%u", frames,
        camera, output.headWorld[0], output.headWorld[1], output.headWorld[2], character,
        output.loading, output.uiVisible);
}

int beginFrame(const OkvrFrameInput* input, OkvrGameState* output) {
    if (!started || !input || !output || input->abi != OKVR_GAME_ABI
        || input->size != sizeof(*input) || output->size != sizeof(*output))
        return 0;
    resetOutput(*output, input->frameId);
    okvr_game::readUiStatus(*output);
    okvr_game::readUiSurfaces(*output);
    Ogre::Camera* camera = au && au->render && au->camera ? au->render->getCamera() : 0;
    if (!camera) {
        submitIdle(*input);
        return 0;
    }
    output->ready = 1;
    output->renderCamera = reinterpret_cast<uint64_t>(camera);
    output->cameraFar = camera->getFarClipDistance();
    output->worldScale = 1;
    output->gamePaused = ou && ou->isPaused();
    output->gameSpeed = ou ? ou->getFrameSpeedMultiplier() : 0;
    Character* character = okvr_game::selectedCharacter();
    if (character)
        describeCharacter(character, *output);
    describeWeapon(character, *output);
    okvr_game::beginRig(*input, *output, character, camera);
    submitControls(*input, *output);
    describeCamera(camera, *output);
    okvr_game::beginRenderAudit(input->frameId, output->inGame && !output->loading, camera);
    noteFrame(*output, camera, character);
    return 1;
}
} // namespace

extern "C" __declspec(dllexport) int OKVR_Game_BeginFrame(
    const OkvrFrameInput* input, OkvrGameState* output) {
    // Exceptions must not cross CRT/compiler boundaries. Always restore the
    // frame transaction and publish a cancellation packet on preparation error.
    try {
        return beginFrame(input, output);
    } catch (...) {
        okvr_game::endRenderAudit();
        okvr_game::endRig();
        if (input && output && input->size == sizeof(*input) && output->size == sizeof(*output)) {
            submitIdle(*input);
            output->ready = 0;
        }
        note("Native frame preparation failed; rig restored and actions cancelled");
        return 0;
    }
}

extern "C" __declspec(dllexport) void OKVR_Game_EndFrame() {
    okvr_game::endRenderAudit();
    okvr_game::endRig();
}

extern "C" __declspec(dllexport) void OKVR_Game_Stop() {
    okvr_game::cancelControl();
    okvr_game::endRenderAudit();
    okvr_game::stopRig();
    okvr_game::stopUi();
    started = false;
}
