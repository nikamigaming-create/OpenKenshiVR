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
#include <kenshi/Damages.h>
#include <kenshi/Globals.h>
#include <kenshi/GameWorld.h>
#include <kenshi/PlayerInterface.h>
#include <kenshi/combat/CombatClass.h>
#include <kenshi/combat/RangedCombatClass.h>
#include <kenshi/util/UtilityT.h>
#include <core/Functions.h>
#include "gameplay.hpp"
#include "ui.hpp"
#include "identity.hpp"
namespace okvr_game {
void updateGameplay(const OkvrFrameInput&,const OkvrGameState&,Character*);
void cancelGameplay();
namespace {
void (*pulse)(uint32_t,float,float)=0;void (*note)(const char*)=0;
hand owner,item;
bool moving=false,wasActive=false,triggerHeld=false,interactHeld=false,armed=false,previousValid=false;
Ogre::Vector3 previousStart,previousEnd;
int64_t previousTime=0;uint64_t previousFrame=0;
ULONGLONG nextStrike=0;
ULONGLONG nextShot=0;
bool ownsRangedMode=false;
bool weaponButtonHeld=false;
bool drawOwned=false,reportedIdleSheathe=false;
OkvrObjectKey drawOwner={},drawItem={};
__declspec(thread) bool equipmentTransition=false;
MovementMode savedMovementMode=MOVE_NORMAL;
SRWLOCK controlLock=SRWLOCK_INIT;
OkvrObjectKey controlOwner={};ULONGLONG controlUntil=0;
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
    AcquireSRWLockShared(&controlLock);const bool result=GetTickCount64()<controlUntil && sameKey(controlOwner,c->getHandle());ReleaseSRWLockShared(&controlLock);return result;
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
    if(!vrShot && manualControl(self)) return;
    shootOriginal(gun,self,target,stat,aim);
}
void rangedHook(RangedCombatClass* ranged,float dt,const hand& designated,const hand& suggested) {
    if(!manualControl(ranged->me)){rangedOriginal(ranged,dt,designated,suggested);return;}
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
    AcquireSRWLockExclusive(&actionLock);
    try {
        ActionPacket batch[32];unsigned count=0;bool cancel=false;
        AcquireSRWLockExclusive(&inputLock);
        cancel=actionCancel;
        const bool mine=self && actionCount && sameKey(actionPackets[actionCount-1].input.rigCharacterKey,self->getHandle());
        if(mine){count=actionCount;for(unsigned i=0;i<count;++i)batch[i]=actionPackets[i];actionCount=0;actionCancel=false;}
        ReleaseSRWLockExclusive(&inputLock);
        const bool ownsMovement=self && wasActive && sameHandle(owner,self->getHandle());
        if(ownsMovement && (cancel || !manualControl(self))) cancelGameplay();
        const ULONGLONG now=GetTickCount64();
        for(unsigned i=0;i<count;++i) {
            if(now-batch[i].submitted>200 || !_finite(dt) || dt<=0) {cancelGameplay();continue;}
            updateGameplay(batch[i].input,batch[i].state,self);
        }
    } catch(...) {cancelGameplay();if(note)note("Native actions cancelled after update failure");}
    ReleaseSRWLockExclusive(&actionLock);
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
    if(!finite(vec(p.position))) return false;float n=0;for(unsigned i=0;i<4;++i){if(!_finite(p.orientation[i]))return false;n+=p.orientation[i]*p.orientation[i];}return n>.9f&&n<1.1f;
}
void stopMovement() {
    if(moving) {Character* c=owner.getCharacter();if(c&&!c->isDestroyed()&&c->getMovement()) {
        CharMovement* movement=c->getMovement();
        if(movement->movementMode==MOVE_DIRECTION) {movement->setDirectMovement(Ogre::Vector3::ZERO,0);movement->setMovementMode(savedMovementMode);}
    }}
    moving=false;
}
void stopRanged() {
    if(ownsRangedMode) {Character* self=owner.getCharacter();if(self && !self->isDestroyed() && self->rangedCombat)self->rangedCombat->end();}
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
    return true;
}
void disableGameplay(){AcquireSRWLockExclusive(&controlLock);controlUntil=0;ReleaseSRWLockExclusive(&controlLock);}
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
void cancelGameplay(){disableGameplay();stopMovement();stopRanged();wasActive=false;triggerHeld=false;interactHeld=false;weaponButtonHeld=false;armed=false;previousValid=false;previousTime=0;previousFrame=0;}
void updateGameplay(const OkvrFrameInput& input,const OkvrGameState& state,Character* self) {
    const bool blocked=state.loading||state.uiCaptured||state.uiModal||state.uiDialogue||state.uiCharacterEditor||input.uiInteractionActive;
    const bool active=input.active&&input.focused&&input.worldTrackingValid&&!blocked&&self&&!self->isDestroyed()&&self->isPlayerCharacter()&&!self->isDead()&&!self->isUnconcious()&&poseValid(input.worldTrackingOrigin)&&poseValid(input.head);
    if(!active || !sameKey(input.rigCharacterKey,self->getHandle()) || !_finite(input.unitsPerMeter)||input.unitsPerMeter<.01f || input.unitsPerMeter>1000) {cancelGameplay();return;}
    if(previousFrame && input.frameId<=previousFrame) return;
    const bool same=wasActive && sameHandle(owner,self->getHandle());
    if(!same) {cancelGameplay();owner=self->getHandle();}
    AcquireSRWLockExclusive(&controlLock);controlOwner=input.rigCharacterKey;controlUntil=GetTickCount64()+200;ReleaseSRWLockExclusive(&controlLock);
    const auto& rightInput=input.hands[1];
    const bool trigger=rightInput.select||rightInput.trigger>.65f;
    const bool triggerEdge=same&&trigger&&!triggerHeld;triggerHeld=trigger;wasActive=true;previousFrame=input.frameId;
    const bool weaponButton=rightInput.secondary!=0;
    const bool weaponEdge=same && weaponButton && !weaponButtonHeld;weaponButtonHeld=weaponButton;
    if(weaponEdge && rightInput.tracked) {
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
    const bool interact=rightInput.primary!=0,interactEdge=same && interact && !interactHeld;interactHeld=interact;
    if(interactEdge && rightInput.aimTracked && poseValid(rightInput.aim) && ou && ou->player) {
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
                stopMovement();previousValid=false;if(pulse)pulse(1,.25f,.025f);return;
            }
        }
        if(pulse)pulse(1,.1f,.015f);
    }
    float sx=input.hands[0].stickX,sy=input.hands[0].stickY;
    if(!input.hands[0].tracked || !_finite(sx)||!_finite(sy)) sx=sy=0;
    const float magnitude=std::sqrt(sx*sx+sy*sy);
    if(magnitude>.2f && self->getMovement()) {
        const Ogre::Quaternion head=rotation*quat(input.head.orientation);
        Ogre::Vector3 direction=head*Ogre::Vector3(sx,0,-sy);direction.y=0;
        if(direction.normalise()>.001f) {
            const float maximum=self->getStats()?self->getStats()->getMaxRunSpeed():0;
            const float speed=std::max(0.f,maximum)*std::min(1.f,(magnitude-.2f)/.8f)*(input.hands[0].stickClick?1.f:.55f);
            CharMovement* movement=self->getMovement();if(!moving)savedMovementMode=movement->movementMode;
            // Native d is velocity; limit is squared maximum travel. The game
            // takes sqrt(limit), then bounds velocity*time by that distance.
            const float travel=speed*.2f;movement->setDirectMovement(direction*speed,travel*travel);moving=true;
        } else stopMovement();
    } else stopMovement();
    Weapon* weapon=self->getCurrentWeapon();const bool itemChanged=weapon?!sameHandle(item,weapon->getHandle()):item.isValid();
    if(itemChanged) {stopRanged();item=weapon?weapon->getHandle():hand();previousValid=false;nextStrike=0;}
    if(weapon && (!input.heldWeaponValid || !sameKey(input.heldWeaponKey,weapon->getHandle()) || !poseValid(input.heldWeaponWorld))) {previousValid=false;return;}
    if(weapon && weapon->isCrossbow()) {
        previousValid=false;
        GunClass* gun=weapon->isCrossbow()->gunClass;
        RangedCombatClass* ranged=self->rangedCombat;
        if(!gun||!ranged||!rightInput.aimTracked||!poseValid(rightInput.aim)) return;
        if(!ranged->isInRangedCombatMode()){ranged->setup(0,STAT_CROSSBOWS);ownsRangedMode=true;}
        ranged->updateNeededMsg=true;
        const auto start=origin+rotation*(vec(rightInput.aim.position)*units);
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
    const bool armNow=rightInput.tracked&&poseValid(rightInput.grip)&&rightInput.squeeze>.6f;
    if(armNow&&!armed&&pulse) pulse(1,.18f,.018f);armed=armNow;
    if(!armed) {previousValid=false;previousTime=input.predictedTime;return;}
    Ogre::Vector3 start,end;
    if(weapon) {
        if(!input.meleeShapeValid) {previousValid=false;return;}
        start=vec(input.meleeStart);end=vec(input.meleeEnd);
    } else {start=end=origin+rotation*(vec(rightInput.grip.position)*units);}
    if(!finite(start)||!finite(end)){previousValid=false;return;}
    const float dt=previousTime && input.predictedTime>previousTime?float(input.predictedTime-previousTime)*1e-9f:0;
    if(previousValid&&dt>.001f&&dt<.1f&&GetTickCount64()>=nextStrike) {
        const auto a=start-previousStart,b=end-previousEnd;const float displacement=std::max(a.length(),b.length())/units;
        if(displacement<1.5f && displacement/dt>.8f) {
            const ULONGLONG before=nextStrike;
            melee(self,previousStart,start,a,units);
            if(nextStrike==before) melee(self,previousEnd,end,b,units);
            if(nextStrike==before && weapon) melee(self,(previousStart+previousEnd)*.5f,(start+end)*.5f,(a+b)*.5f,units);
        }
    }
    previousStart=start;previousEnd=end;previousTime=input.predictedTime;previousValid=true;
}
}
