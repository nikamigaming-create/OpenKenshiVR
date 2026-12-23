// SPDX-License-Identifier: GPL-3.0-or-later
// Semantic actions consumed on the game's update thread, without OS input.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <float.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <kenshi/Character.h>
#include <kenshi/CharacterHuman.h>
#include <kenshi/Inventory.h>
#include <kenshi/CharMovement.h>
#include <kenshi/CharStats.h>
#include <kenshi/Gear.h>
#include <kenshi/GunClass.h>
#include <kenshi/Building/TurretBuilding.h>
#include <kenshi/Damages.h>
#include <kenshi/Globals.h>
#include <kenshi/GameWorld.h>
#include <kenshi/PlayerInterface.h>
#include <kenshi/combat/CombatClass.h>
#include <kenshi/combat/RangedCombatClass.h>
#include <kenshi/util/UtilityT.h>
#include <core/Functions.h>
#include "gameplay.hpp"
#include "gameplay_input.hpp"
#include "ui.hpp"
#include "identity.hpp"
namespace okvr_game {
void updateGameplay(const OkvrFrameInput&,const OkvrGameState&,Character*);
void cancelGameplay();
namespace {
void (*pulse)(uint32_t,float,float)=0;void (*note)(const char*)=0;
hand owner,item;
bool moving=false,wasActive=false,previousValid=false;
bool lastTurnHeadingValid=false,bodyTurning=false;
Ogre::Quaternion lastTurnHeading=Ogre::Quaternion::IDENTITY;
GameplayButtonGate triggerButton,interactButton,weaponButton;
Ogre::Vector3 previousStart,previousEnd;
OkvrPose previousTrackingOrigin={};
int64_t previousTime=0;uint64_t previousFrame=0;
ULONGLONG nextStrike=0;
ULONGLONG nextShot=0;
bool ownsRangedMode=false;
bool drawOwned=false,reportedIdleSheathe=false;
OkvrObjectKey drawOwner={},drawItem={};
__declspec(thread) bool equipmentTransition=false;
MovementMode savedMovementMode=MOVE_NORMAL;
SRWLOCK controlLock=SRWLOCK_INIT;
OkvrObjectKey controlOwner={};GameplayControlState controlState;
void (*impactOriginal)(CombatClass*)=0;
void (*shootOriginal)(GunClass*,Character*,RootObject*,StatsEnumerated,const Ogre::Vector3&)=0;
void (*rangedOriginal)(RangedCombatClass*,float,const hand&,const hand&)=0;
__declspec(thread) bool vrShot=false;
SRWLOCK inputLock=SRWLOCK_INIT,actionLock=SRWLOCK_INIT;
struct ActionPacket {OkvrFrameInput input;OkvrGameState state;ULONGLONG submitted;};
ActionPacket actionPackets[32];unsigned actionCount=0;
bool actionCancel=true;
void (*movementOriginal)(CharMovement*,float)=0;
void (*sheatheOriginal)(CharacterHuman*)=0;
void (*unequipOriginal)(CharacterHuman*,const std::string&,Item*)=0;
bool sameKey(const OkvrObjectKey& key,const hand& h) {return key.type==unsigned(h.type)&&key.container==h.container&&key.containerSerial==h.containerSerial&&key.index==h.index&&key.serial==h.serial;}
bool sameKey(const OkvrObjectKey& a,const OkvrObjectKey& b) {return a.type==b.type && a.container==b.container && a.containerSerial==b.containerSerial && a.index==b.index && a.serial==b.serial;}
OkvrObjectKey keyOf(const hand& h) {OkvrObjectKey key={unsigned(h.type),h.container,h.containerSerial,h.index,h.serial};return key;}

// Passive, opt-in native contract evidence. Only stable handles are used to
// reacquire objects after native calls; the audit requests no gameplay changes.
bool turretAuditEnabled=false;
SRWLOCK turretAuditLock=SRWLOCK_INIT;
struct TurretAuditState {
    bool candidate,started,closed;
    OkvrObjectKey candidateOperator,candidateTurret,operatorKey,turretKey;
    ULONGLONG startedAt,nextSnapshot,nextMtSnapshot;
    unsigned records,snapshots,mtSnapshots,shots,aims;
} turretAudit={};
void (*turretAimOriginal)(TurretBuilding*,const Ogre::Vector3&)=0;
void (*turretGunAimOriginal)(GunClassTurret*,const Ogre::Vector3&)=0;
void (*turretRangedMtOriginal)(RangedCombatClass*,float)=0;
__declspec(thread) unsigned turretRangedDepth=0;
__declspec(thread) unsigned turretRangedMtDepth=0;
struct TurretAuditContext {Character* self;GunClassTurret* gun;TurretBuilding* building;};
enum TurretAuditEvent {TURRET_AUDIT_SNAPSHOT,TURRET_AUDIT_MT_SNAPSHOT,TURRET_AUDIT_SHOT,TURRET_AUDIT_AIM,TURRET_AUDIT_RESULT};
void turretAuditWriteLocked(const char* event,const char* detail,ULONGLONG now) {
    char message[1792];
    _snprintf_s(message,sizeof(message),_TRUNCATE,"Turret audit: seq=%u elapsed_ms=%llu thread=%lu event=%s %s",++turretAudit.records,now-turretAudit.startedAt,GetCurrentThreadId(),event,detail);
    // Called while holding the audit lock. A logging failure must neither
    // leak that lock nor escape into the native update/shoot operation.
    try {if(note)note(message);}catch(...) {}
}
void turretAuditCloseLocked(const char* reason,ULONGLONG now) {
    if(!turretAudit.started || turretAudit.closed)return;
    turretAudit.closed=true;
    char detail[256];
    _snprintf_s(detail,sizeof(detail),_TRUNCATE,"reason=%s ranged_pairs_started=%u mt_pairs_started=%u shoot_requests=%u aim_requests=%u observations_only=1",reason,turretAudit.snapshots,turretAudit.mtSnapshots,turretAudit.shots,turretAudit.aims);
    if(turretAudit.records<160)turretAuditWriteLocked("closed",detail,now);
}
bool turretAuditContext(Character* self,GunClass* gun,TurretAuditContext& context) {
    if(!self || self->isDestroyed() || !gun || !self->rangedCombat || !self->rangedCombat->isInRangedCombatMode() || self->rangedCombat->getGun()!=gun)return false;
    GunClassTurret* turret=gun->isTurret();
    TurretBuilding* building=turret?turret->turretBuilding:0;
    if(!building || !building->isValid() || building->gunClass!=turret || !sameHandle(building->getOccupant(),self->getHandle()))return false;
    context.self=self;context.gun=turret;context.building=building;return true;
}
// The selected mounted operator must appear in two matching native updateT
// entries before the one capture window starts. Other characters are ignored.
bool turretAuditObserve(Character* self,GunClass* gun,TurretAuditEvent event,bool mayStart,TurretAuditContext& context,unsigned* pair=0) {
    if(!turretAuditEnabled)return false;
    AcquireSRWLockShared(&turretAuditLock);const bool closed=turretAudit.closed;ReleaseSRWLockShared(&turretAuditLock);
    if(closed)return false;
    const hand selected=ou && ou->player?ou->player->selectedCharacter:hand();
    const bool valid=self && sameHandle(selected,self->getHandle()) && turretAuditContext(self,gun,context);
    const bool selectedOperator=valid && sameHandle(selected,self->getHandle());
    const ULONGLONG now=GetTickCount64();
    AcquireSRWLockExclusive(&turretAuditLock);
    bool observe=false;
    if(turretAudit.started && !turretAudit.closed) {
        if(!sameKey(turretAudit.operatorKey,selected))turretAuditCloseLocked("selection_changed",now);
        else if(self && sameKey(turretAudit.operatorKey,self->getHandle()) && (!valid || !sameKey(turretAudit.turretKey,context.building->getHandle())))turretAuditCloseLocked("mounted_ownership_changed",now);
        else if(now-turretAudit.startedAt>=30000)turretAuditCloseLocked("window_elapsed",now);
    }
    if(!turretAudit.started && !turretAudit.closed) {
        if(turretAudit.candidate && !sameKey(turretAudit.candidateOperator,selected))turretAudit.candidate=false;
        if(mayStart && selectedOperator) {
            const OkvrObjectKey operatorKey=keyOf(self->getHandle()),turretKey=keyOf(context.building->getHandle());
            if(!turretAudit.candidate || !sameKey(turretAudit.candidateOperator,operatorKey) || !sameKey(turretAudit.candidateTurret,turretKey)) {
                turretAudit.candidate=true;turretAudit.candidateOperator=operatorKey;turretAudit.candidateTurret=turretKey;
            } else {
                turretAudit.started=true;turretAudit.startedAt=now;turretAudit.operatorKey=operatorKey;turretAudit.turretKey=turretKey;
                turretAuditWriteLocked("started","window_ms=30000 record_cap=160 observations_only=1",now);
            }
        } else if(!selectedOperator && self && turretAudit.candidate && sameKey(turretAudit.candidateOperator,self->getHandle()))turretAudit.candidate=false;
    }
    if(turretAudit.started && !turretAudit.closed && selectedOperator && sameKey(turretAudit.operatorKey,self->getHandle()) && sameKey(turretAudit.turretKey,context.building->getHandle())) {
        if(event==TURRET_AUDIT_SNAPSHOT && now>=turretAudit.nextSnapshot && turretAudit.snapshots<30) {
            turretAudit.nextSnapshot=now+1000;++turretAudit.snapshots;if(pair)*pair=turretAudit.snapshots;observe=true;
        } else if(event==TURRET_AUDIT_MT_SNAPSHOT && now>=turretAudit.nextMtSnapshot && turretAudit.mtSnapshots<30) {
            turretAudit.nextMtSnapshot=now+1000;++turretAudit.mtSnapshots;if(pair)*pair=turretAudit.mtSnapshots;observe=true;
        } else if(event==TURRET_AUDIT_SHOT && turretAudit.shots<16){++turretAudit.shots;if(pair)*pair=turretAudit.shots;observe=true;}
        else if(event==TURRET_AUDIT_AIM && turretAudit.aims<64){++turretAudit.aims;observe=true;}
        else if(event==TURRET_AUDIT_RESULT)observe=true;
    }
    ReleaseSRWLockExclusive(&turretAuditLock);return observe;
}
void turretAuditRecord(const TurretAuditContext& context,const char* event,const char* detail) {
    const ULONGLONG now=GetTickCount64();
    const hand selected=ou && ou->player?ou->player->selectedCharacter:hand();
    const bool occupied=sameHandle(context.building->getOccupant(),context.self->getHandle());
    AcquireSRWLockExclusive(&turretAuditLock);
    if(!turretAudit.closed) {
        if(now-turretAudit.startedAt>=30000)turretAuditCloseLocked("window_elapsed",now);
        else if(turretAudit.records>=159)turretAuditCloseLocked("record_cap",now);
        else if(!sameKey(turretAudit.operatorKey,selected))turretAuditCloseLocked("selection_changed",now);
        else if(!occupied || !sameKey(turretAudit.operatorKey,context.self->getHandle()) || !sameKey(turretAudit.turretKey,context.building->getHandle()))turretAuditCloseLocked("mounted_ownership_changed",now);
        else turretAuditWriteLocked(event,detail,now);
    }
    ReleaseSRWLockExclusive(&turretAuditLock);
}
void turretAuditSnapshot(const TurretAuditContext& context,const char* event,const char* extra="") {
    const OkvrObjectKey operatorKey=keyOf(context.self->getHandle()),turretKey=keyOf(context.building->getHandle());
    const Ogre::Vector3 barrel=context.gun->getBarrelPos(),last=context.gun->lastTarget,target=context.building->currentAimTarget,direction=context.building->currentAimDir;
    char detail[1536];
    _snprintf_s(detail,sizeof(detail),_TRUNCATE,
        "operator=%u:%u:%u:%u:%u turret=%u:%u:%u:%u:%u occupant_match=%u gun_user_match=%u active=%u reloading=%u animation_ready=%u out_of_power=%u aim_closeness=%.6g ammo=%d stat=%u barrel=%.6g,%.6g,%.6g last_target=%.6g,%.6g,%.6g building_target=%.6g,%.6g,%.6g building_direction=%.6g,%.6g,%.6g ranged_depth=%u mt_depth=%u %s",
        operatorKey.type,operatorKey.container,operatorKey.containerSerial,operatorKey.index,operatorKey.serial,turretKey.type,turretKey.container,turretKey.containerSerial,turretKey.index,turretKey.serial,
        unsigned(sameHandle(context.building->getOccupant(),context.self->getHandle())),unsigned(sameHandle(context.gun->user,context.self->getHandle())),unsigned(context.gun->isActive()),unsigned(context.gun->isReloading()),unsigned(context.gun->isAnimationReadyToShoot()),unsigned(context.gun->isOutOfPower()),context.gun->getAimCloseness(),context.gun->numShotsCurrent,unsigned(context.building->getStatUsed()),
        barrel.x,barrel.y,barrel.z,last.x,last.y,last.z,target.x,target.y,target.z,direction.x,direction.y,direction.z,turretRangedDepth,turretRangedMtDepth,extra);
    turretAuditRecord(context,event,detail);
}
bool turretAuditResolve(const hand& operatorHandle,TurretAuditContext& context) {
    Character* self=operatorHandle.getCharacter();
    if(!self || self->isDestroyed()) {
        AcquireSRWLockExclusive(&turretAuditLock);
        if(turretAudit.started && sameKey(turretAudit.operatorKey,operatorHandle))turretAuditCloseLocked("operator_unavailable",GetTickCount64());
        ReleaseSRWLockExclusive(&turretAuditLock);return false;
    }
    return turretAuditObserve(self,self && !self->isDestroyed() && self->rangedCombat?self->rangedCombat->getGun():0,TURRET_AUDIT_RESULT,false,context);
}
void turretAuditAimRequest(TurretBuilding* building,GunClassTurret* gun,const Ogre::Vector3& aim,const char* origin) {
    if(building && building->isValid()) {
        if(!gun)gun=building->gunClass;
        AcquireSRWLockExclusive(&turretAuditLock);
        if(turretAudit.started && sameKey(turretAudit.turretKey,building->getHandle()) && !sameKey(turretAudit.operatorKey,building->getOccupant()))turretAuditCloseLocked("mounted_ownership_changed",GetTickCount64());
        const bool closed=turretAudit.closed;
        ReleaseSRWLockExclusive(&turretAuditLock);
        Character* self=closed?0:building->getOccupant().getCharacter();TurretAuditContext context;
        if(!closed && turretAuditObserve(self,gun,TURRET_AUDIT_AIM,false,context)) {
            char detail[192];
            _snprintf_s(detail,sizeof(detail),_TRUNCATE,"origin=%s world_point=%.6g,%.6g,%.6g ranged_depth=%u mt_depth=%u",origin,aim.x,aim.y,aim.z,turretRangedDepth,turretRangedMtDepth);
            turretAuditRecord(context,"aim_request",detail);
        }
    }
}
void turretAimHook(TurretBuilding* building,const Ogre::Vector3& aim) {
    if(!turretAuditEnabled){turretAimOriginal(building,aim);return;}
    // Audit state and borrowed pointers expire before the native operation.
    // A diagnostic failure must not skip the original native request.
    try {turretAuditAimRequest(building,0,aim,"building");} catch(...) {}
    turretAimOriginal(building,aim);
}
void turretGunAimHook(GunClassTurret* gun,const Ogre::Vector3& aim) {
    if(!turretAuditEnabled){turretGunAimOriginal(gun,aim);return;}
    // Native turret gun aim publishes directly without the building wrapper.
    // Both passive origins share the existing window and aim-record cap.
    try {turretAuditAimRequest(gun?gun->turretBuilding:0,gun,aim,"gun");} catch(...) {}
    turretGunAimOriginal(gun,aim);
}
void turretRangedMtHook(RangedCombatClass* ranged,float dt) {
    if(!turretAuditEnabled){turretRangedMtOriginal(ranged,dt);return;}
    // Observe the actual native consumer of aim/reload/fire requests. Never
    // simulate this phase by calling it from the movement or render thread.
    TurretAuditContext context;hand auditedOperator;unsigned pair=0;char detail[64]={};bool sampled=false;
    try {
        sampled=turretAuditObserve(ranged->me,ranged->getGun(),TURRET_AUDIT_MT_SNAPSHOT,false,context,&pair);
        if(sampled){auditedOperator=ranged->me->getHandle();_snprintf_s(detail,sizeof(detail),_TRUNCATE,"mt_pair=%u",pair);turretAuditSnapshot(context,"mt_before",detail);}
    }catch(...){sampled=false;}
    context.self=0;context.gun=0;context.building=0;
    {
        struct Scope {Scope(){++turretRangedMtDepth;}~Scope(){--turretRangedMtDepth;}} nativeScope;
        turretRangedMtOriginal(ranged,dt);
    }
    if(sampled)try {if(turretAuditResolve(auditedOperator,context))turretAuditSnapshot(context,"mt_result",detail);}catch(...) {}
}

void drawIntent(Character* self,Item* weapon) {
    AcquireSRWLockExclusive(&controlLock);drawOwned=self && weapon;reportedIdleSheathe=false;
    if(drawOwned){drawOwner=keyOf(self->getHandle());drawItem=keyOf(weapon->getHandle());}ReleaseSRWLockExclusive(&controlLock);
}
bool ownedEquipment(Character* self,Inventory* inventory,Item* weapon) {
    if(!self || !inventory || !weapon || !weapon->isEquipped || !sameHandle(weapon->getInventoryWeAreIn(),self->getHandle()))return false;
    InventorySection* section=inventory->getSection(weapon->inventorySection);
    return section && section->getInventory()==inventory && section->hasItem(weapon);
}
void sheatheHook(CharacterHuman* self) {
    // Native idle AI otherwise puts a deliberately drawn VR weapon away in
    // the same simulation update. Equipment removal and explicit B bypass
    // this intent; tracking/focus loss clears it without retaining pointers.
    // A render hitch stops combat input, but must not act as a sheathe button.
    Weapon* weapon=self?self->getCurrentWeapon():0;
    AcquireSRWLockShared(&controlLock);
    const bool hold=!equipmentTransition && drawOwned && self && weapon && sameKey(drawOwner,self->getHandle()) && sameKey(drawItem,weapon->getHandle());
    ReleaseSRWLockShared(&controlLock);
    if(hold && !self->isDead() && !self->isUnconcious() && ownedEquipment(self,self->getInventory(),weapon)) {
        AcquireSRWLockExclusive(&controlLock);const bool report=!reportedIdleSheathe;reportedIdleSheathe=true;ReleaseSRWLockExclusive(&controlLock);
        if(report && note)note("VR weapon hold: native idle sheathe suppressed");return;
    }
    sheatheOriginal(self);
}
void unequipHook(CharacterHuman* self,const std::string& section,Item* weapon) {
    AcquireSRWLockExclusive(&controlLock);
    if(drawOwned && self && weapon && sameKey(drawOwner,self->getHandle()) && sameKey(drawItem,weapon->getHandle()))drawOwned=false;
    ReleaseSRWLockExclusive(&controlLock);
    struct Transition {bool previous;Transition():previous(equipmentTransition){equipmentTransition=true;}~Transition(){equipmentTransition=previous;}} transition;
    unequipOriginal(self,section,weapon);
}
bool manualControl(Character* c) {
    if(!c)return false;
    AcquireSRWLockShared(&controlLock);const bool result=controlState.manualCombat(GetTickCount64()) && sameKey(controlOwner,c->getHandle());ReleaseSRWLockShared(&controlLock);return result;
}
bool freshControl(Character* c) {
    if(!c)return false;
    AcquireSRWLockShared(&controlLock);const bool result=controlState.fresh(GetTickCount64()) && sameKey(controlOwner,c->getHandle());ReleaseSRWLockShared(&controlLock);return result;
}
void clearCombatControl() {
    AcquireSRWLockExclusive(&controlLock);controlState.clearCombat();ReleaseSRWLockExclusive(&controlLock);
}
void impactHook(CombatClass* combat) {
    if(!manualControl(combat->me)){impactOriginal(combat);return;}
    // Preserve native technique advancement while suppressing automatic AI
    // contacts for this character. Physical swings own its outgoing damage.
    lektor<hand>& targets=combat->targetsInAttackZone;
    for(unsigned i=0;i<targets.size();++i) if(targets[i].type==CHARACTER) combat->attackSlots.freeSlotH(targets[i]);
    struct CountGuard {lektor<hand>& list;uint32_t count;CountGuard(lektor<hand>& l):list(l),count(l.count){l.count=0;}~CountGuard(){list.count=count;}} guard(targets);
    impactOriginal(combat);
}
void shootHook(GunClass* gun,Character* self,RootObject* target,StatsEnumerated stat,const Ogre::Vector3& aim) {
    // Context-selected mounted turrets keep their native operator, targeting,
    // power and reload path until a controller-specific turret contract exists.
    if(!vrShot && manualControl(self) && !gun->isTurret()) return;
    if(!turretAuditEnabled){shootOriginal(gun,self,target,stat,aim);return;}
    TurretAuditContext context;hand auditedOperator;bool observed=false;unsigned shot=0;
    try {if(turretAuditObserve(self,gun,TURRET_AUDIT_SHOT,false,context,&shot)) {
        auditedOperator=self->getHandle();observed=true;
        const OkvrObjectKey targetKey=target?keyOf(target->getHandle()):OkvrObjectKey();
        char detail[384];
        _snprintf_s(detail,sizeof(detail),_TRUNCATE,"shoot_call=%u target_null=%u target=%u:%u:%u:%u:%u requested_stat=%u world_point=%.6g,%.6g,%.6g",shot,unsigned(target==0),targetKey.type,targetKey.container,targetKey.containerSerial,targetKey.index,targetKey.serial,unsigned(stat),aim.x,aim.y,aim.z);
        turretAuditSnapshot(context,"shoot_request",detail);
    }}catch(...){observed=false;}
    context.self=0;context.gun=0;context.building=0;
    shootOriginal(gun,self,target,stat,aim);
    if(observed)try {if(turretAuditResolve(auditedOperator,context)) {
        char detail[64];_snprintf_s(detail,sizeof(detail),_TRUNCATE,"shoot_call=%u",shot);
        turretAuditSnapshot(context,"shoot_result",detail);
    }}catch(...) {}
}
void rangedHook(RangedCombatClass* ranged,float dt,const hand& designated,const hand& suggested) {
    GunClass* gun=ranged->getGun();
    if(!manualControl(ranged->me) || (gun && gun->isTurret())) {
        if(!turretAuditEnabled){rangedOriginal(ranged,dt,designated,suggested);return;}
        TurretAuditContext context;hand auditedOperator;unsigned pair=0;char detail[64]={};
        bool sampled=false;
        try {
            sampled=turretAuditObserve(ranged->me,gun,TURRET_AUDIT_SNAPSHOT,true,context,&pair);
            if(sampled){auditedOperator=ranged->me->getHandle();_snprintf_s(detail,sizeof(detail),_TRUNCATE,"ranged_pair=%u",pair);turretAuditSnapshot(context,"ranged_before",detail);}
        }catch(...){sampled=false;}
        context.self=0;context.gun=0;context.building=0;
        {
            struct NativeRangedScope {NativeRangedScope(){++turretRangedDepth;}~NativeRangedScope(){--turretRangedDepth;}} nativeScope;
            rangedOriginal(ranged,dt,designated,suggested);
        }
        if(sampled)try {if(turretAuditResolve(auditedOperator,context))turretAuditSnapshot(context,"ranged_result",detail);}catch(...) {}
        return;
    }
    if(turretAuditEnabled) {
        TurretAuditContext context;
        try {turretAuditObserve(ranged->me,gun,TURRET_AUDIT_RESULT,false,context);}catch(...) {}
    }
    // Native MT still owns reload timing, inventory charges, string/ammo
    // visuals and skill accounting. VR owns aim and deliberate shot requests;
    // the normal targeting branch must not move this character toward an AI target.
    ranged->updateNeededMsg=true;ranged->takeAShotMsg=false;
}
void movementHook(CharMovement* movement,float dt) {
    // The GUI never mutates the simulation. Actions are consumed by the
    // selected character's native movement update, before its collision step.
    Character* self=movement->getCharacter();
    if(!self){movementOriginal(movement,dt);return;}
    AcquireSRWLockShared(&controlLock);bool relevant=sameKey(controlOwner,self->getHandle());ReleaseSRWLockShared(&controlLock);
    AcquireSRWLockShared(&inputLock);relevant=relevant || (actionCount && sameKey(actionPackets[actionCount-1].input.rigCharacterKey,self->getHandle()));ReleaseSRWLockShared(&inputLock);
    if(!relevant){movementOriginal(movement,dt);return;}
    {
        struct ActionLockGuard {
            SRWLOCK* lock;
            explicit ActionLockGuard(SRWLOCK* l):lock(l){AcquireSRWLockExclusive(lock);}
            ~ActionLockGuard(){ReleaseSRWLockExclusive(lock);}
        } lockGuard(&actionLock);
        try {
            ActionPacket batch[32];unsigned count=0;bool cancel=false;
            AcquireSRWLockExclusive(&inputLock);
            cancel=actionCancel;
            const bool mine=self && actionCount && sameKey(actionPackets[actionCount-1].input.rigCharacterKey,self->getHandle());
            if(mine){count=actionCount;for(unsigned i=0;i<count;++i)batch[i]=actionPackets[i];actionCount=0;actionCancel=false;}
            ReleaseSRWLockExclusive(&inputLock);
            const bool ownsMovement=self && wasActive && sameHandle(owner,self->getHandle());
            if(ownsMovement && (cancel || !freshControl(self))) cancelGameplay();
            const ULONGLONG now=GetTickCount64();
            for(unsigned i=0;i<count;++i) {
                if(now-batch[i].submitted>GAMEPLAY_INPUT_TIMEOUT_MS || !_finite(dt) || dt<=0) {cancelGameplay();continue;}
                updateGameplay(batch[i].input,batch[i].state,self);
            }
        } catch(...) {cancelGameplay();if(note)note("Native actions cancelled after update failure");}
    }
    movementOriginal(movement,dt);
}
struct GunPoseScope {
    GunClass* gun;Ogre::Vector3 position;Ogre::Quaternion orientation;bool previous;
    GunPoseScope(GunClass* g,const OkvrPose& pose):gun(g),position(g->position),orientation(g->orientation),previous(vrShot) {
        g->position=Ogre::Vector3(pose.position[0],pose.position[1],pose.position[2]);g->orientation=Ogre::Quaternion(pose.orientation[3],pose.orientation[0],pose.orientation[1],pose.orientation[2]);
        vrShot=true;
    }
    ~GunPoseScope(){gun->position=position;gun->orientation=orientation;vrShot=previous;}
};
Ogre::Vector3 vec(const float* p){return Ogre::Vector3(p[0],p[1],p[2]);}
Ogre::Quaternion quat(const float* q){Ogre::Quaternion r(q[3],q[0],q[1],q[2]);r.normalise();return r;}
bool finite(const Ogre::Vector3& v){return _finite(v.x)&&_finite(v.y)&&_finite(v.z);}
bool poseValid(const OkvrPose& p) {
    return gameplayPoseValid(p);
}
void stopMovement() {
    if(moving) {Character* c=owner.getCharacter();if(c&&!c->isDestroyed()&&c->getMovement()) {
        CharMovement* movement=c->getMovement();
        if(movement->movementMode==MOVE_DIRECTION) {movement->setDirectMovement(Ogre::Vector3::ZERO,0);movement->setMovementMode(savedMovementMode);}
    }}
    if(moving && note)note("VR locomotion stopped; native movement mode restored");moving=false;
}
void stopRanged() {
    if(ownsRangedMode) {Character* self=owner.getCharacter();if(self && !self->isDestroyed() && self->rangedCombat) {
        GunClass* gun=self->rangedCombat->getGun();if(!gun || !gun->isTurret())self->rangedCombat->end();
    }}
    ownsRangedMode=false;nextShot=0;
}
Character* traceContact(Character* self,const Ogre::Vector3& start,const Ogre::Vector3& finish,float radius) {
    const Ogre::Vector3 motion=finish-start;if(!finite(start)||!finite(finish)||motion.squaredLength()<.000001f) return 0;
    // Respect the game's physics queue guard; never force a query while its
    // mutation queues are busy. A deferred contact causes no damage.
    physHit hit(false,true,start.y);UtilityT::sphereTrace(hit,start,motion,radius,0xffffffffu,false);
    if(!hit.hit || hit.traceWasAborted()) return 0;
    Character* target=hit.hitObject.getCharacter();
    if(!target||target==self||target->isDestroyed()||target->isDead()) return 0;
    return target;
}
void melee(Character* self,const Ogre::Vector3& from,const Ogre::Vector3& to,const Ogre::Vector3& motion,float units) {
    Character* target=traceContact(self,from,to,.045f*units);if(!target) return;
    CharStats* stats=self->getStats();if(!stats) return;
    CombatClass* combat=self->getCombatClass();
    CombatTechniqueData* technique=combat?combat->getCurrentTechnique():0;
    if(!technique) technique=stats->chooseAttack((target->getPosition()-self->getPosition()).length(),stats->getCurrentWeaponLength(),0,target->getMovementSpeed()<.1f);
    if(!technique) return;
    // Stats, the equipped item, victim anatomy, armor and native hit reactions
    // remain authoritative. Controller speed is an arming gate, not a damage multiplier.
    Damages damage=stats->getTotalAttackDamageFor(target);
    const auto local=self->getOrientation().Inverse()*motion;
    CutDirection direction=std::abs(local.y)>std::abs(local.x)?(local.y>0?CUT_UPWARDS:CUT_DOWNWARD):(local.x>0?CUT_RIGHT:CUT_LEFT);
    HitMaterialType hit=target->hitByMeleeAttack(direction,damage,self,technique,0);
    if(hit==HIT_MISSED) return;
    stats->xpMelee(hit==HIT_SWORD?CharStats::ATTACK_WAS_BLOCKED:CharStats::ATTACK_HIT,target,damage);
    const float deadTime=stats->calculateDeadTime(hit==HIT_SWORD?CharStats::ATTACK_WAS_BLOCKED:CharStats::ATTACK_HIT);
    nextStrike=GetTickCount64()+ULONGLONG(std::max(.15f,std::min(2.f,_finite(deadTime)?deadTime:.4f))*1000);
    previousValid=false;if(pulse) pulse(1,.65f,.035f);
    if(note)note("VR melee contact accepted by native damage path");
}
}
bool initializeGameplay(void (*haptic)(uint32_t,float,float),void (*logger)(const char*)) {
    pulse=haptic;note=logger;
    if(!impactOriginal && KenshiLib::AddHook(KenshiLib::GetRealAddress(&CombatClass::attackImpactCheck),impactHook,&impactOriginal)!=KenshiLib::SUCCESS) return false;
    if(!shootOriginal && KenshiLib::AddHook(KenshiLib::GetRealAddress(&GunClass::shoot),shootHook,&shootOriginal)!=KenshiLib::SUCCESS) return false;
    if(!movementOriginal && KenshiLib::AddHook(KenshiLib::GetRealAddress(&CharMovement::_NV_update),movementHook,&movementOriginal)!=KenshiLib::SUCCESS) return false;
    if(!rangedOriginal && KenshiLib::AddHook(KenshiLib::GetRealAddress(&RangedCombatClass::updateT),rangedHook,&rangedOriginal)!=KenshiLib::SUCCESS) return false;
    if(!sheatheOriginal && KenshiLib::AddHook(KenshiLib::GetRealAddress(&CharacterHuman::_NV_sheatheWeapon),sheatheHook,&sheatheOriginal)!=KenshiLib::SUCCESS)return false;
    if(!unequipOriginal && KenshiLib::AddHook(KenshiLib::GetRealAddress(&CharacterHuman::_NV_unequipItem),unequipHook,&unequipOriginal)!=KenshiLib::SUCCESS)return false;
    char audit[8]={};
    if(GetEnvironmentVariableA("OKVR_TURRET_AUDIT",audit,sizeof(audit))==1 && audit[0]=='1') {
        // These nonvirtual public methods have exported KenshiLib trampolines.
        // GetRealAddress explicitly does not support virtual member pointers.
        const intptr_t address=KenshiLib::GetRealAddress(&TurretBuilding::aimAt);
        const intptr_t gunAddress=KenshiLib::GetRealAddress(&GunClassTurret::_NV_aimAt);
        const intptr_t mtAddress=KenshiLib::GetRealAddress(&RangedCombatClass::updateMT);
        if(!logger || !address || !gunAddress || !mtAddress || (!turretAimOriginal && KenshiLib::AddHook(address,turretAimHook,&turretAimOriginal)!=KenshiLib::SUCCESS) || (!turretGunAimOriginal && KenshiLib::AddHook(gunAddress,turretGunAimHook,&turretGunAimOriginal)!=KenshiLib::SUCCESS) || (!turretRangedMtOriginal && KenshiLib::AddHook(mtAddress,turretRangedMtHook,&turretRangedMtOriginal)!=KenshiLib::SUCCESS)) {
            if(note)note("Turret audit failed: native building/gun aim/MT hooks or logger unavailable; requested audit initialization failed");return false;
        }
        turretAuditEnabled=true;
        turretAudit.records=1; // Include the armed diagnostic in the total cap.
        if(note)note("Turret audit armed: waiting for two matching selected mounted-operator updates; one 30-second window, at most 160 observation records; native behavior unchanged");
    }
    return true;
}
void disableGameplay(){AcquireSRWLockExclusive(&controlLock);controlState.cancel();ReleaseSRWLockExclusive(&controlLock);}
void requestGameplayCancel(bool preserveDrawIntent){disableGameplay();if(!preserveDrawIntent)drawIntent(0,0);AcquireSRWLockExclusive(&inputLock);actionCancel=true;actionCount=0;ReleaseSRWLockExclusive(&inputLock);}
void submitGameplay(const OkvrFrameInput& input,const OkvrGameState& state) {
    if(!input.active || !input.focused){requestGameplayCancel();return;}
    const bool rightTracked=input.hands[1].tracked && poseValid(input.hands[1].grip);
    if(!input.worldTrackingValid){if(!rightTracked)drawIntent(0,0);requestGameplayCancel(true);return;}
    AcquireSRWLockExclusive(&controlLock);
    if(drawOwned && (!sameKey(drawOwner,input.rigCharacterKey) || !rightTracked))drawOwned=false;
    ReleaseSRWLockExclusive(&controlLock);
    AcquireSRWLockExclusive(&inputLock);
    if(actionCount==32){actionCount=0;actionCancel=true;}
    ActionPacket& packet=actionPackets[actionCount++];packet.input=input;packet.state=state;packet.submitted=GetTickCount64();
    ReleaseSRWLockExclusive(&inputLock);
}
void cancelGameplay(){disableGameplay();stopMovement();stopRanged();wasActive=false;lastTurnHeadingValid=false;triggerButton.reset();interactButton.reset();weaponButton.reset();previousValid=false;previousTime=0;previousFrame=0;}
void updateGameplay(const OkvrFrameInput& input,const OkvrGameState& state,Character* self) {
    const bool blocked=gameplayActionsBlocked(state,input,ou && ou->isPaused());
    const bool selected=self && ou && ou->player && sameHandle(ou->player->selectedCharacter,self->getHandle());
    const bool active=input.active&&input.focused&&input.worldTrackingValid&&!blocked&&selected&&!self->isDestroyed()&&self->isPlayerCharacter()&&!self->isDead()&&!self->isUnconcious()&&poseValid(input.worldTrackingOrigin)&&poseValid(input.head);
    if(!active || !sameKey(input.rigCharacterKey,self->getHandle()) || !_finite(input.unitsPerMeter)||input.unitsPerMeter<.01f || input.unitsPerMeter>1000) {cancelGameplay();return;}
    if(previousFrame && input.frameId<=previousFrame) return;
    const bool same=wasActive && sameHandle(owner,self->getHandle());
    if(!same) {cancelGameplay();owner=self->getHandle();}
    AcquireSRWLockExclusive(&controlLock);controlOwner=input.rigCharacterKey;controlState.beginInput(GetTickCount64());ReleaseSRWLockExclusive(&controlLock);
    const auto& rightInput=input.hands[1];
    const bool rightTracked=rightInput.tracked && poseValid(rightInput.grip);
    const bool rightAimTracked=rightTracked && rightInput.aimTracked && poseValid(rightInput.aim);
    const bool triggerValid=_finite(rightInput.trigger) && rightInput.trigger>=0 && rightInput.trigger<=1;
    const bool trigger=rightInput.select||rightInput.trigger>.65f;
    bool triggerEdge=triggerButton.update(rightAimTracked && triggerValid,trigger);
    const bool interactEdge=interactButton.update(rightAimTracked,rightInput.primary!=0);
    const bool weaponEdge=weaponButton.update(rightTracked,rightInput.secondary!=0);
    wasActive=true;previousFrame=input.frameId;
    GunClass* nativeGun=self->rangedCombat?self->rangedCombat->getGun():0;
    // An unused turret handle still reports valid. Only a building that
    // exists may take the character's feet and hands away.
    const bool mountedTurret=(nativeGun && nativeGun->isTurret()) || self->isUsingTurret.getBuilding()!=0;
    if(weaponEdge && !mountedTurret) {
        previousValid=false;stopRanged();
        if(self->getCurrentWeapon()) {
            drawIntent(0,0);self->sheatheWeapon();if(note)note("VR weapon command: native sheathe");
        } else if(Inventory* inventory=self->getInventory()) {
            Weapon* candidate=inventory->getPrimaryWeapon();if(!candidate)candidate=inventory->getSecondaryWeapon();
            // The native inventory's loose-item list excludes equipped slots.
            // Validate membership in the owning equipment section instead.
            if(!ownedEquipment(self,inventory,candidate)) {
                lektor<Item*> equipped;inventory->getEquippedWeapons(equipped);candidate=0;
                for(unsigned i=0;i<equipped.size();++i)if(equipped[i] && ownedEquipment(self,inventory,equipped[i]))if(Weapon* found=equipped[i]->isWeapon()){candidate=found;break;}
            }
            const bool owned=ownedEquipment(self,inventory,candidate);
            if(candidate && note){char message[512];_snprintf_s(message,sizeof(message),_TRUNCATE,"VR draw candidate: %s section=%s owned=%u",candidate->getName().c_str(),candidate->inventorySection.c_str(),unsigned(owned));note(message);}
            if(owned) {
                const std::string sectionName=candidate->inventorySection;
                const bool accepted=self->drawWeapon(candidate,sectionName);
                if(accepted && self->getCurrentWeapon()==candidate)drawIntent(self,candidate);
                if(note)note(accepted?"VR weapon command: native draw accepted":"VR weapon command: native draw declined");
            } else if(note)note("VR weapon command: no equipped weapon available");
        }
    }
    const float units=input.unitsPerMeter;const auto origin=vec(input.worldTrackingOrigin.position);const auto rotation=quat(input.worldTrackingOrigin.orientation);
    static const bool testRun=GetEnvironmentVariableA("OKVR_TEST_SAVE",0,0)!=0;
    static ULONGLONG peopleAfter=0;
    if(testRun && ou) {
        // Disposable runs only: a recording script may change the speed of time.
        static ULONGLONG speedAfter=0;static float wanted=0;
        if(GetTickCount64()>=speedAfter) {
            speedAfter=GetTickCount64()+200;
            char path[1024];const DWORD n=GetEnvironmentVariableA("OKVR_CAPTURE_DIR",path,900);
            float value=0;FILE* file=0;
            if(n && n<900 && strcat_s(path,"\\game-speed.txt")==0 && fopen_s(&file,path,"r")==0 && file){if(fscanf_s(file,"%f",&value)!=1)value=0;fclose(file);}
            if(!(value>=.05f && value<=20.f))value=0;
            if(!value && wanted)ou->setFrameSpeedMultiplier(1.f);
            wanted=value;
        }
        if(wanted && !ou->isPaused() && ou->getFrameSpeedMultiplier()!=wanted)ou->setFrameSpeedMultiplier(wanted);
    }
    if(testRun && note && ou && GetTickCount64()>=peopleAfter) {
        // Disposable runs only: tell the simulator script where to point.
        peopleAfter=GetTickCount64()+2000;
        lektor<RootObject*> people;
        ou->getCharactersWithinSphere(people,self->getPosition(),60.f*units,0,0,24,24,self);
        if(CharMovement* m=self->getMovement()) {
            char state[200];_snprintf_s(state,sizeof(state),_TRUNCATE,"VR test walk: stick=%.2f,%.2f desired=%.3g max=%.3g mode=%d turret=%u idle=%u occupied=%d carried=%u hour=%.2f",
                input.hands[0].stickX,input.hands[0].stickY,m->desiredSpeed,m->maxSpeed,int(m->movementMode),unsigned(mountedTurret)+(nativeGun && nativeGun->isTurret()?2u:0u)+(self->isUsingTurret.isValid()?4u:0u),unsigned(m->isIdle()),int(self->inSomething),unsigned(self->isBeingCarried()),ou->getTimeStamp_inGameHours().getTotalHours());
            note(state);
        }
        std::string line="VR test people:";
        for(unsigned i=0;i<people.size() && i<24;++i)if(people[i]) {
            const Ogre::Vector3 at=rotation.Inverse()*(people[i]->getPosition()-origin)/units;
            char one[120];_snprintf_s(one,sizeof(one),_TRUNCATE," [%.2f %.2f %.2f %s%s]",at.x,at.y,at.z,people[i]->getName().c_str(),people[i]->getHandle().getCharacter() && people[i]->getHandle().getCharacter()->hasDialogue()?"*":"");line+=one;
        }
        note(line.c_str());
        // A request file places the character two metres before somebody.
        char wanted[64]={};
        if(FILE* file=fopen("okvr-test-meet.txt","rb")) {
            fread(wanted,1,sizeof(wanted)-1,file);fclose(file);remove("okvr-test-meet.txt");
            for(unsigned i=0;i<people.size();++i)if(people[i] && people[i]->getName().find(wanted)!=std::string::npos) {
                Ogre::Vector3 away=self->getPosition()-people[i]->getPosition();away.y=0;if(away.normalise()<.01f)away=Ogre::Vector3::UNIT_X;
                Character* other=people[i]->getHandle().getCharacter();
                if(other && other->isIndoors().getBuilding()) {
                    // Rooms are entered on the same storey, not from above.
                    self->notifyIndoors(other->isIndoors());
                    self->movement->_setPositionAndTeleport(other->getPosition()+away*(1.6f*units),other->movement->getCurrentFloor());
                } else self->teleport(people[i]->getPosition()+away*(2.f*units));
                note("VR test meeting arranged");break;
            }
        }
    }
    if(interactEdge && ou && ou->player) {
        const Ogre::Vector3 start=origin+rotation*(vec(rightInput.aim.position)*units);
        const Ogre::Vector3 motion=rotation*quat(rightInput.aim.orientation)*Ogre::Vector3(0,0,-30.f*units);
        physHit hit(false,true,start.y);UtilityT::trace(hit,start,motion,0xffffffffu);
        if(hit.hit && !hit.traceWasAborted()) {
            RootObject* target=hit.hitObject.getRootObject();
            if(target && target!=self && target->isValid()) {
                Item* pickup=hit.hitObject.getItem();
                if(pickup && (hit.position-start).length()<2.f*units) ou->player->pickupItem(pickup);
                else {
                    // Native context actions expose talk, loot, use and other
                    // installed-game options without guessing a task type.
                    const hand& h=target->getHandle();const OkvrObjectKey key={unsigned(h.type),h.container,h.containerSerial,h.index,h.serial};
                    requestWorldContext(key,input.width,input.height);
                }
                clearCombatControl();stopMovement();previousValid=false;if(pulse)pulse(1,.25f,.025f);return;
            }
        }
        if(pulse)pulse(1,.1f,.015f);
    }
    if(mountedTurret) {
        // Native context orders own mounting/dismounting. Direct movement or
        // personal-weapon commands must not displace an operating character.
        clearCombatControl();stopMovement();previousValid=false;return;
    }
    GameplayMoveIntent move;
    if(input.hands[0].tracked && poseValid(input.hands[0].grip) && gameplayMoveIntent(input.head,input.hands[0].stickX,input.hands[0].stickY,move) && self->getMovement()) {
        Ogre::Vector3 direction=rotation*Ogre::Vector3(move.x,0,move.z);direction.y=0;
        if(direction.normalise()>.001f) {
            CharMovement* movement=self->getMovement();GameplayMoveScale scale;
            if(gameplayMoveScale(movement->desiredSpeed,movement->maxSpeed,move.amount,input.hands[0].stickClick!=0,scale)) {
                if(!moving)savedMovementMode=movement->movementMode;
                // Native updateVelocity applies desired speed itself. Supplying
                // velocity here multiplies speed twice and hits the travel cap.
                movement->setDirectMovement(direction*scale.gain,scale.travelSquared);
                if(!moving && note) {
                    char detail[384];
                    _snprintf_s(detail,sizeof(detail),_TRUNCATE,"VR locomotion started through native collision movement: maximum_speed=%.6g native_desired_speed=%.6g desired_speed=%.6g direction_gain=%.6g frame_speed_multiplier=%.6g units_per_meter=%.6g stick_amount=%.6g sprint=%u",movement->maxSpeed,movement->desiredSpeed,scale.expectedSpeed,scale.gain,ou?ou->getFrameSpeedMultiplier():0.f,units,move.amount,unsigned(input.hands[0].stickClick!=0));
                    note(detail);
                }
                moving=true;
            } else stopMovement();
        } else stopMovement();
    } else {
        stopMovement();
        // Snap turns move the whole space. Turning on real feet only moves the
        // head, so compare the body with where the player looks and let it
        // follow once the neck would be strained, as a person standing would.
        const bool headingChanged=lastTurnHeadingValid && std::abs(rotation.Dot(lastTurnHeading))<.999f;
        Ogre::Vector3 gaze=rotation*quat(input.head.orientation)*Ogre::Vector3::NEGATIVE_UNIT_Z;gaze.y=0;
        Ogre::Vector3 chest=self->getOrientation()*Ogre::Vector3::UNIT_Z;chest.y=0;
        const bool level=gaze.normalise()>.35f && chest.normalise()>.5f;
        bodyTurning=level && gameplayBodyTurn(gaze.dotProduct(chest),bodyTurning);
        if(headingChanged || bodyTurning) {
            if(CharMovement* movement=self->getMovement()) {
                const bool allowed=gameplayIdleFaceAllowed(
                    movement->isIdle(),
                    self->isInCombatMode(true,true),
                    movement->movementMode==MOVE_NORMAL,
                    movement->animationOverride || movement->isTrackingAnimationMode(),
                    self->inSomething!=IN_NOTHING,
                    self->isBeingCarried());
                if(allowed) {
                    Ogre::Vector3 forward=level?gaze:rotation*Ogre::Vector3::NEGATIVE_UNIT_Z;forward.y=0;
                    if(forward.normalise()>.001f) movement->faceDirection(forward);
                }
            }
        }
    }
    lastTurnHeading=rotation;lastTurnHeadingValid=true;
    Weapon* weapon=self->getCurrentWeapon();const bool itemChanged=weapon?!sameHandle(item,weapon->getHandle()):item.isValid();
    if(itemChanged) {stopRanged();item=weapon?weapon->getHandle():hand();previousValid=false;nextStrike=0;triggerButton.reset();triggerEdge=false;}
    const bool weaponValid=!weapon || (input.heldWeaponValid && sameKey(input.heldWeaponKey,weapon->getHandle()) && poseValid(input.heldWeaponWorld));
    const bool crossbow=weapon && weapon->isCrossbow();
    GunClass* gun=crossbow?weapon->isCrossbow()->gunClass:0;
    RangedCombatClass* ranged=self->rangedCombat;
    Ogre::Vector3 start=Ogre::Vector3::ZERO,end=Ogre::Vector3::ZERO;
    bool meleeValid=weapon ? (input.meleeShapeValid!=0) : ((state.handsReady&2)!=0 && poseValid(state.handActual[1]));
    if(!crossbow && weaponValid && meleeValid && rightTracked) {
        if(weapon){start=vec(input.meleeStart);end=vec(input.meleeEnd);}
        else start=end=origin+rotation*(vec(state.handActual[1].position)*units);
        meleeValid=finite(start) && finite(end);
    }
    GameplayCombatInput combatInput;
    combatInput.handTracked=rightTracked;combatInput.weaponValid=weaponValid;combatInput.crossbow=crossbow;
    combatInput.crossbowAvailable=gun && !gun->isTurret() && ranged && rightAimTracked && triggerValid;
    combatInput.meleeValid=meleeValid;combatInput.squeeze=rightInput.squeeze;
    bool armEdge=false;
    AcquireSRWLockExclusive(&controlLock);const GameplayCombatMode combatMode=controlState.updateCombat(combatInput,itemChanged,armEdge);ReleaseSRWLockExclusive(&controlLock);
    if(armEdge && pulse)pulse(1,.18f,.018f);
    // Updating the gate before early returns makes invalid published weapon
    // poses release armed melee and require neutral after tracking recovers.
    if(!weaponValid) {previousValid=false;triggerButton.reset();stopRanged();return;}
    if(weapon && weapon->isCrossbow()) {
        previousValid=false;
        if(combatMode!=GAMEPLAY_COMBAT_CROSSBOW) {triggerButton.reset();stopRanged();return;}
        if(!ranged->isInRangedCombatMode()){ranged->setup(0,STAT_CROSSBOWS);ownsRangedMode=true;}
        ranged->updateNeededMsg=true;
        const auto start=vec(input.heldWeaponWorld.position);
        const auto direction=rotation*quat(rightInput.aim.orientation)*Ogre::Vector3::NEGATIVE_UNIT_Z;
        const auto aim=start+direction*weapon->isCrossbow()->getRangeInUnits();
        if(triggerEdge && GetTickCount64()>=nextShot && gun->isActive()&&!gun->isReloading()&&!ranged->_isReloading&&gun->numShotsCurrent>0) {
            GunPoseScope tracked(gun,input.heldWeaponWorld);
            const int before=gun->numShotsCurrent;
            // The verified 1.0.65 shoot path explicitly permits a null target
            // for free aim. It retains native projectile, ammo and stat logic.
            gun->shoot(self,0,STAT_CROSSBOWS,aim);
            if(gun->numShotsCurrent<before) {
                ranged->resetShotTimer();const float delay=ranged->aimTimer;
                nextShot=GetTickCount64()+ULONGLONG((_finite(delay)&&delay>0?std::min(5.f,delay):.4f)*1000);
                if(pulse)pulse(1,.8f,.045f);if(note)note("VR crossbow shot accepted by native ammo path");
            }
        }
        return;
    }
    if(combatMode!=GAMEPLAY_COMBAT_MELEE) {previousValid=false;previousTime=input.predictedTime;return;}
    const float dt=previousTime && input.predictedTime>previousTime?float(input.predictedTime-previousTime)*1e-9f:0;
    if(previousValid && GetTickCount64()>=nextStrike) {
        // Rebase the old hand geometry into the current tracking origin.
        // Walking or snap turning with a motionless controller is not a swing.
        float rebasedStart[3],rebasedEnd[3];
        if(!gameplayRebasePoint(previousStart.ptr(),previousTrackingOrigin,input.worldTrackingOrigin,rebasedStart) || !gameplayRebasePoint(previousEnd.ptr(),previousTrackingOrigin,input.worldTrackingOrigin,rebasedEnd)) {previousValid=false;return;}
        const Ogre::Vector3 oldStart=vec(rebasedStart),oldEnd=vec(rebasedEnd);
        const Ogre::Vector3 a=start-oldStart,b=end-oldEnd;
        const float displacement=std::max(a.length(),b.length())/units;
        if(gameplaySwingEligible(displacement,dt)) {
            const ULONGLONG before=nextStrike;
            const unsigned samples=weapon?gameplaySweepSamples(std::max((oldEnd-oldStart).length(),(end-start).length())/units):1;
            for(unsigned i=0;i<samples && nextStrike==before;++i) {
                const float t=samples>1?float(i)/float(samples-1):0;
                const Ogre::Vector3 from=oldStart+(oldEnd-oldStart)*t,to=start+(end-start)*t;
                melee(self,from,to,to-from,units);
            }
        }
    }
    previousStart=start;previousEnd=end;previousTrackingOrigin=input.worldTrackingOrigin;previousTime=input.predictedTime;previousValid=true;
}
}
