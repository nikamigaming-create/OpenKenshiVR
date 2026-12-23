// SPDX-License-Identifier: GPL-3.0-or-later
// Compiled with VC++ 2010 to match Kenshi, OGRE and MyGUI object layouts.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <kenshi/Kenshi.h>
#include <kenshi/Globals.h>
#include <kenshi/GameWorld.h>
#include <kenshi/PlayerInterface.h>
#include <kenshi/Character.h>
#include <kenshi/KingOfRenderThread.h>
#include <kenshi/Renderer.h>
#include <kenshi/OptionsHolder.h>
#include <kenshi/CameraClass.h>
#include <kenshi/Appearance.h>
#include <kenshi/Gear.h>
#include <kenshi/GunClass.h>
#include <kenshi/combat/RangedCombatClass.h>
#include <kenshi/gui/ForgottenGUI.h>
#include <core/Functions.h>
#include <ogre/OgreRoot.h>
#include "okvr/game_bridge.h"
#include "ui_surfaces.hpp"
#include "ui.hpp"
#include "render_audit.hpp"
#include "rig.hpp"
#include "gameplay.hpp"

namespace {
OkvrHostServices services={};
bool started=false;
bool configHooked=false;
unsigned long frames=0;
OkvrObjectKey cachedWeapon={};
char cachedWeaponName[256]={},cachedModelName[512]={};
OkvrObjectKey objectKey(const hand& handle) {
    OkvrObjectKey key={unsigned(handle.type),handle.container,handle.containerSerial,handle.index,handle.serial};return key;
}
void weaponState(Character* character,OkvrGameState* output) {
    Weapon* weapon=character?character->getCurrentWeapon():0;
    output->weaponCategory=SKILL_UNARMED;
    if(!weapon) {memset(&cachedWeapon,0,sizeof(cachedWeapon));cachedWeaponName[0]=cachedModelName[0]=0;return;}
    output->weaponPresent=1;output->weaponKey=objectKey(weapon->getHandle());
    output->itemId=(uint64_t(output->weaponKey.serial)<<32)|output->weaponKey.index;
    output->weaponCategory=weapon->getCategory();output->weaponTwoHanded=weapon->is2HandedOnly();output->weaponWeight=weapon->getCombatWeight();output->weaponBleed=weapon->bleedDamage;
    if(memcmp(&cachedWeapon,&output->weaponKey,sizeof(cachedWeapon))!=0) {
        cachedWeapon=output->weaponKey;
        strncpy_s(cachedWeaponName,weapon->getName().c_str(),_TRUNCATE);strncpy_s(cachedModelName,weapon->getModelName().c_str(),_TRUNCATE);
    }
    memcpy(output->weaponName,cachedWeaponName,sizeof(cachedWeaponName));memcpy(output->modelName,cachedModelName,sizeof(cachedModelName));
    if(Sword* sword=weapon->isSword()) {output->weaponIsMelee=1;output->weaponCut=sword->cutDamage;output->weaponBlunt=sword->bluntDamage;}
    if(Crossbow* bow=weapon->isCrossbow()) {
        output->weaponIsCrossbow=1;output->weaponRange=bow->getRangeInUnits();
        if(GunClass* gun=bow->gunClass) {
            output->weaponShotsRemaining=gun->numShotsCurrent;
            output->rangedReady=gun->isActive() && !gun->isReloading() && !(character->rangedCombat && character->rangedCombat->_isReloading) && gun->numShotsCurrent>0;
        }
    }
}
void note(const char* text) { if(services.log) services.log(text); }
bool (*originalSetupConfig)(Renderer*)=0;
bool envFlag(const char* name) {
    char text[8]={};return GetEnvironmentVariableA(name,text,sizeof(text)) && text[0]=='1';
}
// Kenshi's warped shadow map puts the player in its corner and covers about 45
// degrees to each side of the view, so a headset sees where it ends. Cascades
// follow the view instead. The renderer reads this once, while it starts.
void chooseShadows() {
    if(!envFlag("OKVR_CASCADE_SHADOWS"))return;
    if(!options) {note("Shadow method unchanged: game options are not loaded yet");return;}
    if(options->shadowMode!=2)return;
    options->shadowMode=1;note("Shadow method: cascades for this session (settings.cfg asks for warped)");
}
bool setupConfig(Renderer* renderer) {
    struct Shadows {~Shadows(){chooseShadows();}} afterwards;
    if(!envFlag("OKVR_SKIP_LAUNCHER"))return originalSetupConfig(renderer);
    // Opt-in test/VR bootstrap using OGRE's saved renderer settings. This does
    // not generate a mouse/key event or count as a launcher interaction test.
    if(!started) return originalSetupConfig(renderer);
    bool restored=renderer && renderer->getRoot() && renderer->getRoot()->restoreConfig();
    note(restored ? "Saved render configuration accepted; launcher bypass enabled" : "Saved render configuration rejected; using normal launcher");
    return restored ? true : originalSetupConfig(renderer);
}
}

extern "C" __declspec(dllexport) int OKVR_Game_Start(const OkvrHostServices* host) {
    if(!host || host->abi!=OKVR_GAME_ABI || host->size!=sizeof(*host)) return -1;
    if(started) return 1;
    // Pointer stubs remain zero until RE_Kenshi has initialized its matching RVA table.
    if(!KenshiLib::GetRealAddress(&KingOfRenderThread::mainloop)) return 0;
    if(KenshiLib::GetKenshiVersion().GetVersion()!="1.0.65") return -2;
    services=*host;
    char message[256];
    sprintf_s(message,"VC100 game adapter ready: string=%u hand=%u CameraClass=%u Renderer=%u",unsigned(sizeof(std::string)),unsigned(sizeof(hand)),unsigned(sizeof(CameraClass)),unsigned(sizeof(Renderer)));
    note(message);
    if(!configHooked && (envFlag("OKVR_SKIP_LAUNCHER") || envFlag("OKVR_CASCADE_SHADOWS"))) {
        if(KenshiLib::AddHook(KenshiLib::GetRealAddress(&Renderer::setupConfig),setupConfig,&originalSetupConfig)!=KenshiLib::SUCCESS) {
            note("Cannot install saved-configuration bootstrap"); return -3;
        }
        configHooked=true;
    }
    if(!okvr_game::initializeUi(note)) {note("Cannot install UI-thread input consumer");return -4;}
    if(!okvr_game::initializeUiSurfaces(services.uiDrawScope,note)) {note("Native window capture hooks unavailable");return -8;}
    if(!okvr_game::initializeRenderAudit(services.renderScope)) {note("Render pass scopes unavailable; one or more OGRE exports did not match");return -5;}
    if(!okvr_game::initializeRig(note)) {note("Equipped-item rig callbacks unavailable");return -6;}
    if(!okvr_game::initializeGameplay(services.haptic,note)) {note("Cannot install manual combat ownership");return -7;}
    started=true;
    return 1;
}

static int beginFrame(const OkvrFrameInput* input,OkvrGameState* output) {
    if(!started || !input || !output || input->abi!=OKVR_GAME_ABI || input->size!=sizeof(*input) || output->size!=sizeof(*output)) return 0;
    OkvrPackState* pack=output->pack;OkvrSlateState* slate=output->slate;OkvrRosterState* roster=output->roster;OkvrTradeState* trade=output->trade;
    memset(output,0,sizeof(*output));
    output->pack=pack;output->slate=slate;output->roster=roster;output->trade=trade;
    output->size=sizeof(*output); output->abi=OKVR_GAME_ABI; output->frameId=input->frameId;
    okvr_game::readUiStatus(*output);
    okvr_game::readUiSurfaces(*output);
    if(!au || !au->render || !au->camera) {OkvrFrameInput idle=*input;idle.active=0;okvr_game::submitUi(idle,*output);return 0;}
    Ogre::Camera* camera=au->render->getCamera();
    if(!camera) {OkvrFrameInput idle=*input;idle.active=0;okvr_game::submitUi(idle,*output);return 0;}
    output->ready=1;
    output->renderCamera=reinterpret_cast<uint64_t>(camera);
    output->cameraFar=camera->getFarClipDistance();
    output->worldScale=1;
    output->gamePaused=ou && ou->isPaused();
    output->gameSpeed=ou?ou->getFrameSpeedMultiplier():0;
    Character* character=ou && ou->initialized && ou->player ? ou->player->selectedCharacter.getCharacter() : 0;
    if(character && character->isDestroyed()) character=0;
    if(character) {
        output->inGame=1;
        output->characterKey=objectKey(character->getHandle());
        output->characterId=(uint64_t(output->characterKey.serial)<<32)|output->characterKey.index;
        if(!output->loading && !output->uiModal && !output->uiCharacterEditor && ((!output->uiDialogue && !output->uiContext) || (slate && slate->mode))
            && output->uiSurfaceCount<OKVR_MAX_UI_SURFACES) {
            OkvrUiSurfaceInfo& wrist=output->uiSurfaces[output->uiSurfaceCount++];
            wrist.id=OKVR_WRIST_ID;wrist.kind=OKVR_SURFACE_WRIST;
            strcpy_s(wrist.name,"VR wrist");
            if(output->uiSurfaceCount<OKVR_MAX_UI_SURFACES) {
                OkvrUiSurfaceInfo& right=output->uiSurfaces[output->uiSurfaceCount++];
                right=wrist;right.id=OKVR_RIGHT_WRIST_ID;
            }
            if(!output->uiDialogue && !output->uiContext && output->uiSurfaceCount<OKVR_MAX_UI_SURFACES) {
                OkvrUiSurfaceInfo& book=output->uiSurfaces[output->uiSurfaceCount++];
                book.id=OKVR_BOOK_ID;book.kind=OKVR_SURFACE_BOOK;
                strcpy_s(book.name,"Field guide");
            }
            if(MedicalSystem* medical=character->getMedical()) {
                MedicalSystem::HealthPartStatus* limbs[]={medical->leftArm,medical->rightArm,medical->leftLeg,medical->rightLeg};
                for(unsigned i=0;i<4;++i)if(limbs[i]) {
                    output->limbHealth[i]=limbs[i]->flesh;
                    output->limbMax[i]=limbs[i]->maxHealth();
                }
                output->blood=medical->blood;output->maxBlood=medical->getMaxBlood();
                output->hunger=100.f*medical->hunger;output->vitalsValid=1;
            }
        }
        if(slate && slate->mode && !output->loading && !output->uiModal && !output->uiCharacterEditor
            && (output->uiDialogue || output->uiContext) && output->uiSurfaceCount<OKVR_MAX_UI_SURFACES) {
            OkvrUiSurfaceInfo& sheet=output->uiSurfaces[output->uiSurfaceCount++];
            memset(&sheet,0,sizeof(sheet));
            sheet.id=OKVR_SLATE_ID;sheet.kind=OKVR_SURFACE_SLATE;strcpy_s(sheet.name,"Slate");
        }
        output->characterCanAct=character->isPlayerCharacter() && !character->isDead() && !character->isUnconcious();
        const Ogre::Vector3& p=character->getPosition();
        output->characterWorld[0]=p.x; output->characterWorld[1]=p.y; output->characterWorld[2]=p.z;
    }
    weaponState(character,output);
    okvr_game::beginRig(*input,*output,character,camera);
    OkvrFrameInput controls=*input;controls.worldTrackingValid=output->trackingOriginValid;controls.worldTrackingOrigin=output->trackingOrigin;
    if(output->trackingOriginValid) {
        const Ogre::Vector3 shift=au->render->getSceneRelativeOrigin();controls.worldTrackingOrigin.position[0]+=shift.x;controls.worldTrackingOrigin.position[1]+=shift.y;controls.worldTrackingOrigin.position[2]+=shift.z;
    }
    output->absoluteTrackingOrigin=controls.worldTrackingOrigin;
    controls.meleeShapeValid=output->meleeShapeValid;memcpy(controls.meleeStart,output->meleeStart,sizeof(controls.meleeStart));memcpy(controls.meleeEnd,output->meleeEnd,sizeof(controls.meleeEnd));
    controls.rigCharacterKey=output->characterKey;controls.heldWeaponKey=output->weaponKey;controls.heldWeaponValid=output->heldWeaponReady;controls.heldWeaponWorld=output->heldWeaponWorld;
    okvr_game::submitUi(controls,*output);
    memcpy(output->centerView,camera->getViewMatrix()[0],sizeof(output->centerView));
    // Shader auto-parameters use right-handed coordinates with D3D depth.
    // getProjectionMatrixRS() can be left-handed (the fixed-function variant)
    // and inverting it against shader clip positions reverses the visible half-space.
    memcpy(output->centerProjection,camera->getProjectionMatrixWithRSDepth()[0],sizeof(output->centerProjection));
    const Ogre::Vector3& position=camera->getDerivedPosition();
    output->headWorld[0]=position.x;output->headWorld[1]=position.y;output->headWorld[2]=position.z;
    okvr_game::beginRenderAudit(input->frameId,output->inGame && !output->loading,camera);
    if(++frames==1 || frames%600==0) {
        char message[320];
        sprintf_s(message,"Game frame %lu: camera=%p xyz=%.2f,%.2f,%.2f character=%p loading=%u UI=%u",frames,camera,position.x,position.y,position.z,character,output->loading,output->uiVisible);
        note(message);
    }
    return 1;
}
extern "C" __declspec(dllexport) int OKVR_Game_BeginFrame(const OkvrFrameInput* input,OkvrGameState* output) {
    // Exceptions must not cross CRT/compiler boundaries. Always restore the
    // frame transaction and publish a cancellation packet on preparation error.
    try {return beginFrame(input,output);} catch(...) {
        okvr_game::endRenderAudit();okvr_game::endRig();
        if(input && output && input->size==sizeof(*input) && output->size==sizeof(*output)) {
            OkvrFrameInput idle=*input;idle.active=0;idle.renderActive=0;idle.worldTrackingValid=0;okvr_game::submitUi(idle,*output);output->ready=0;
        }
        note("Native frame preparation failed; rig restored and actions cancelled");return 0;
    }
}
extern "C" __declspec(dllexport) void OKVR_Game_EndFrame() {okvr_game::endRenderAudit();okvr_game::endRig();}
extern "C" __declspec(dllexport) void OKVR_Game_Stop() {okvr_game::disableGameplay();okvr_game::endRenderAudit();okvr_game::stopRig();okvr_game::stopUi();started=false;}
