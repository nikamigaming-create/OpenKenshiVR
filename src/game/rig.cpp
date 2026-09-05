// SPDX-License-Identifier: GPL-3.0-or-later
// Native VC100 ABI. Stock skeletons, skin weights, materials and equipped-item
// attachments are consumed in memory; no game assets are exported or embedded.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <float.h>
#include <cmath>
#include <map>
#include <vector>
#include <string>
#include <cstdio>
#include <algorithm>
#include <kenshi/Character.h>
#include <kenshi/Appearance.h>
#include <kenshi/Gear.h>
#include <kenshi/Globals.h>
#include <kenshi/KingOfRenderThread.h>
#include <kenshi/Renderer.h>
#include <ogre/OgreCamera.h>
#include <ogre/OgreEntity.h>
#include <ogre/OgreSubEntity.h>
#include <ogre/OgreSceneManager.h>
#include <ogre/OgreSceneNode.h>
#include <ogre/OgreOldSkeletonInstance.h>
#include <ogre/OgreOldBone.h>
#include <ogre/OgreMesh.h>
#include <core/Functions.h>
#include "rig.hpp"
#include "rig_math.hpp"
#include "identity.hpp"
namespace okvr_game {
namespace {
void (*note)(const char*)=0;
// The shipped Entity layout differs from the SDK's inline accessors. Resolve
// the engine's exported accessors instead of baking their header offsets in.
Ogre::OldSkeletonInstance* (*entitySkeleton)(const Ogre::Entity*)=0;
const Ogre::Entity::EntitySet* (*entitySharing)(const Ogre::Entity*)=0;
bool (*entitySkip)(const Ogre::Entity*)=0;
bool (*entityCacheBones)(Ogre::Entity*)=0;
const Ogre::Quaternion& (*boneInverseBind)(const Ogre::OldBone*)=0;
const Ogre::Vector3& (*boneInverseBindPosition)(const Ogre::OldBone*)=0;
unsigned entitySkipOffset=0;
void setEntitySkip(Ogre::Entity* entity,bool skip) {reinterpret_cast<unsigned char*>(entity)[entitySkipOffset]=skip?1:0;}
bool initializeEntityInterface() {
    HMODULE module=GetModuleHandleW(L"OgreMain_x64.dll");if(!module)return false;
    entitySkeleton=reinterpret_cast<Ogre::OldSkeletonInstance* (*)(const Ogre::Entity*)>(GetProcAddress(module,"?getSkeleton@Entity@Ogre@@QEBAPEAVOldSkeletonInstance@2@XZ"));
    entitySharing=reinterpret_cast<const Ogre::Entity::EntitySet* (*)(const Ogre::Entity*)>(GetProcAddress(module,"?getSkeletonInstanceSharingSet@Entity@Ogre@@QEBAPEBV?$set@PEAVEntity@Ogre@@U?$less@PEAVEntity@Ogre@@@std@@V?$STLAllocator@PEAVEntity@Ogre@@V?$CategorisedAllocPolicy@$0A@@2@@2@@std@@XZ"));
    entitySkip=reinterpret_cast<bool (*)(const Ogre::Entity*)>(GetProcAddress(module,"?getSkipAnimationStateUpdate@Entity@Ogre@@QEBA_NXZ"));
    entityCacheBones=reinterpret_cast<bool (*)(Ogre::Entity*)>(GetProcAddress(module,"?cacheBoneMatrices@Entity@Ogre@@IEAA_NXZ"));
    boneInverseBind=reinterpret_cast<const Ogre::Quaternion& (*)(const Ogre::OldBone*)>(GetProcAddress(module,"?_getBindingPoseInverseOrientation@OldBone@Ogre@@QEBAAEBVQuaternion@2@XZ"));
    boneInverseBindPosition=reinterpret_cast<const Ogre::Vector3& (*)(const Ogre::OldBone*)>(GetProcAddress(module,"?_getBindingPoseInversePosition@OldBone@Ogre@@QEBAAEBVVector3@2@XZ"));
    if(!entitySkeleton || !entitySharing || !entitySkip || !entityCacheBones || !boneInverseBind || !boneInverseBindPosition)return false;
    // There is no exported setter. Accept only the verified x64 bool accessor
    // form and derive its field displacement, without trusting the SDK layout.
    const unsigned char* code=reinterpret_cast<const unsigned char*>(entitySkip);
    for(unsigned i=0;i<8 && code[0]==0xe9;++i){int relative=0;memcpy(&relative,code+1,4);code+=5+relative;}
    if(code[0]!=0x0f || code[1]!=0xb6 || code[2]!=0x81 || code[7]!=0xc3)return false;
    memcpy(&entitySkipOffset,code+3,4);
    return entitySkipOffset>0 && entitySkipOffset<4096;
}
struct ItemKey {
    unsigned type,container,containerSerial,index,serial;
    explicit ItemKey(const hand& h):type(h.type),container(h.container),containerSerial(h.containerSerial),index(h.index),serial(h.serial) {}
    bool operator<(const ItemKey& b) const {
        if(type!=b.type) return type<b.type;if(container!=b.container) return container<b.container;
        if(containerSerial!=b.containerSerial) return containerSerial<b.containerSerial;if(index!=b.index) return index<b.index;return serial<b.serial;
    }
};
struct Held {Ogre::Entity* entity;Ogre::SceneNode* node;Held():entity(0),node(0){}Held(Ogre::Entity* e,Ogre::SceneNode* n):entity(e),node(n){}};
std::map<ItemKey,Held> attachments;
SRWLOCK attachmentLock=SRWLOCK_INIT;
struct AttachmentGuard {
    bool exclusive;
    explicit AttachmentGuard(bool write):exclusive(write){if(write) AcquireSRWLockExclusive(&attachmentLock);else AcquireSRWLockShared(&attachmentLock);}
    ~AttachmentGuard(){if(exclusive) ReleaseSRWLockExclusive(&attachmentLock);else ReleaseSRWLockShared(&attachmentLock);}
};
volatile LONG attachmentsEnabled=0;
void (*itemCreatedOriginal)(Item*,Ogre::Entity*,Ogre::SceneNode*)=0;
void (*bowCreatedOriginal)(Crossbow*,Ogre::Entity*,Ogre::SceneNode*)=0;
void (*itemDestroyedOriginal)(Item*)=0;
void (*bowDestroyedOriginal)(Crossbow*)=0;
void remember(Item* item,Ogre::Entity* entity,Ogre::SceneNode* node) {
    if(!InterlockedCompareExchange(&attachmentsEnabled,0,0)) return;
    try {AttachmentGuard guard(true);attachments[ItemKey(item->getHandle())]=Held(entity,node);} catch(...) {if(note)note("Cannot retain equipped attachment");}
}
void forget(Item* item) {AttachmentGuard guard(true);attachments.erase(ItemKey(item->getHandle()));}
void itemCreated(Item* item,Ogre::Entity* e,Ogre::SceneNode* n) {itemCreatedOriginal(item,e,n);remember(item,e,n);}
void bowCreated(Crossbow* item,Ogre::Entity* e,Ogre::SceneNode* n) {bowCreatedOriginal(item,e,n);remember(item,e,n);}
void itemDestroyed(Item* item) {forget(item);itemDestroyedOriginal(item);}
void bowDestroyed(Crossbow* item) {forget(item);bowDestroyedOriginal(item);}
struct BoneState {Ogre::OldBone* bone;Ogre::Vector3 position,scale;Ogre::Quaternion orientation;bool manual;};
struct EntityState {Ogre::Entity* entity;bool skip;};
struct CameraState {
    Ogre::Camera* camera;Ogre::Vector3 position;Ogre::Quaternion orientation;Ogre::Matrix4 view,projection;bool customView,customProjection;
    CameraState():camera(0){}
} savedCamera;
std::vector<BoneState> savedBones;
std::vector<EntityState> savedEntities;
Ogre::OldSkeletonInstance* skeleton=0;
Ogre::SceneNode* heldNode=0;
hand heldItem;
Ogre::Vector3 savedHeldPosition,savedHeldScale;
Ogre::Quaternion savedHeldOrientation;
bool anchored=false;
hand anchorCharacter;
Ogre::Vector3 referenceHead;
Ogre::Quaternion heading;
float eyeHeight=0;
bool turnHeld=false;
bool stockRig=false;
Ogre::Vector3 vector(const float* p) {return Ogre::Vector3(p[0],p[1],p[2]);}
Ogre::Quaternion quaternion(const float* q) {Ogre::Quaternion r(q[3],q[0],q[1],q[2]);r.normalise();return r;}
bool finitePose(const OkvrPose& p) {
    for(unsigned i=0;i<3;++i) if(!_finite(p.position[i])) return false;
    float n=0;for(unsigned i=0;i<4;++i) {if(!_finite(p.orientation[i])) return false;n+=p.orientation[i]*p.orientation[i];}
    return n>.9f && n<1.1f;
}
void pose(OkvrPose& out,const Ogre::Vector3& p,const Ogre::Quaternion& q) {
    out.position[0]=p.x;out.position[1]=p.y;out.position[2]=p.z;out.orientation[0]=q.x;out.orientation[1]=q.y;out.orientation[2]=q.z;out.orientation[3]=q.w;
}
Ogre::OldBone* bone(const char* name) {return skeleton && skeleton->hasBone(name)?skeleton->getBone(name):0;}
void save(Ogre::OldBone* b) {
    if(!b) return;BoneState state={b,b->getPosition(),b->getScale(),b->getOrientation(),b->isManuallyControlled()};savedBones.push_back(state);b->setManuallyControlled(true);
}
void setDerivedOrientation(Ogre::OldBone* b,const Ogre::Quaternion& q) {
    Ogre::OldNode* parent=b->getParent();b->setOrientation(parent?parent->_getDerivedOrientation().Inverse()*q:q);skeleton->_updateTransforms();
}
bool arm(unsigned side,const Ogre::Vector3& target,const Ogre::Quaternion& wristOrientation) {
    Ogre::OldBone* upper=bone(side?"Bip01 R UpperArm":"Bip01 L UpperArm");
    Ogre::OldBone* elbow=bone(side?"Bip01 R Forearm":"Bip01 L Forearm");
    Ogre::OldBone* wrist=bone(side?"Bip01 R Hand":"Bip01 L Hand");
    if(!upper || !elbow || !wrist || elbow->getParent()!=upper || wrist->getParent()!=elbow) return false;
    const Ogre::Vector3 shoulder=upper->_getDerivedPosition(),oldElbow=elbow->_getDerivedPosition(),oldWrist=wrist->_getDerivedPosition();
    Ogre::Vector3 desiredElbow,reachableWrist;
    if(!solveArm(shoulder,oldElbow,oldWrist,target,side,desiredElbow,reachableWrist)) return false;
    save(upper);save(elbow);save(wrist);
    setDerivedOrientation(upper,(oldElbow-shoulder).getRotationTo(desiredElbow-shoulder)*upper->_getDerivedOrientation());
    setDerivedOrientation(elbow,(wrist->_getDerivedPosition()-elbow->_getDerivedPosition()).getRotationTo(reachableWrist-elbow->_getDerivedPosition())*elbow->_getDerivedOrientation());
    setDerivedOrientation(wrist,wristOrientation);
    return true;
}
void preserveAnimation(Ogre::Entity* body) {
    const Ogre::Entity::EntitySet* sharing=entitySharing(body);
    if(sharing) for(Ogre::Entity::EntitySet::const_iterator i=sharing->begin();i!=sharing->end();++i) {
        EntityState s={*i,entitySkip(*i)};savedEntities.push_back(s);setEntitySkip(*i,true);
    } else {EntityState s={body,entitySkip(body)};savedEntities.push_back(s);setEntitySkip(body,true);}
}
void publishBones() {
    if(!skeleton || savedEntities.empty())return;
    // In this build, _updateAnimation skips cacheBoneMatrices while animation
    // state updates are locked. Refresh the shared model-space palette explicitly,
    // without applying the game's AnimationState over our manual bones.
    skeleton->_updateTransforms();skeleton->_notifyManualBonesDirty();
    entityCacheBones(savedEntities[0].entity);
    // Every sharing entity owns a world-space palette. Mark dirty for each so
    // the same-frame cache check cannot leave clothing or the body on old bones.
    for(size_t i=0;i<savedEntities.size();++i) {
        skeleton->_notifyManualBonesDirty();savedEntities[i].entity->_updateAnimation();
    }
    // Clear the manual-dirty marker through the engine after all consumers
    // have published, avoiding repeat work in each later draw.
    entityCacheBones(savedEntities[0].entity);
}
}
bool initializeRig(void (*logger)(const char*)) {
    note=logger;
    char stock[8]={};GetEnvironmentVariableA("OKVR_RIG_STOCK",stock,sizeof(stock));stockRig=stock[0]=='1';
    if(!initializeEntityInterface()){if(note)note("Unsupported OGRE Entity interface; native rig disabled");return false;}
    if(!itemCreatedOriginal && KenshiLib::AddHook(KenshiLib::GetRealAddress(&Item::_NV_createItemEntityCallback_Equipping),itemCreated,&itemCreatedOriginal)!=KenshiLib::SUCCESS) return false;
    if(!itemDestroyedOriginal && KenshiLib::AddHook(KenshiLib::GetRealAddress(&Item::_NV_destroyItemEntityCallback_Equipping),itemDestroyed,&itemDestroyedOriginal)!=KenshiLib::SUCCESS) return false;
    if(!bowCreatedOriginal && KenshiLib::AddHook(KenshiLib::GetRealAddress(&Crossbow::_NV_createItemEntityCallback_Equipping),bowCreated,&bowCreatedOriginal)!=KenshiLib::SUCCESS) return false;
    if(!bowDestroyedOriginal && KenshiLib::AddHook(KenshiLib::GetRealAddress(&Crossbow::_NV_destroyItemEntityCallback_Equipping),bowDestroyed,&bowDestroyedOriginal)!=KenshiLib::SUCCESS) return false;
    InterlockedExchange(&attachmentsEnabled,1);
    if(note) note("Stock arm rig and equipped-item attachment callbacks installed");return true;
}
void beginRig(const OkvrFrameInput& input,OkvrGameState& output,Character* character,Ogre::Camera* camera) {
    endRig();
    if(!input.renderActive || !input.focused || !character || !camera || output.loading || !finitePose(input.head)) {anchored=false;return;}
    const float units=input.unitsPerMeter;
    if(!_finite(units) || units<.01f || units>1000.f) return;
    AppearanceBase* appearance=character->getAppearance();
    if(!appearance || appearance->failedToLoad() || !appearance->getSceneNode()) return;
    Ogre::Entity* body=appearance->getBody();if(!body || !entitySkeleton(body)) return;
    body->_updateAnimation();skeleton=entitySkeleton(body);skeleton->_updateTransforms();
    Ogre::OldBone* head=bone("Bip01 Head");if(!head) {skeleton=0;return;}
    Ogre::SceneNode* bodyNode=appearance->getSceneNode();
    const Ogre::Matrix4 bodyWorld=body->_getParentNodeFullTransform();
    const Ogre::Matrix4 worldBody=bodyWorld.inverseAffine();
    const Ogre::Quaternion bodyRotation=bodyNode->_getDerivedOrientationUpdated();
    const Ogre::Vector3 feet=character->getPosition()-au->render->getSceneRelativeOrigin();
    if(!anchored || !sameHandle(anchorCharacter,character->getHandle())) {
        anchorCharacter=character->getHandle();referenceHead=vector(input.head.position);
        const Ogre::Vector3 forward=character->getOrientation()*Ogre::Vector3::NEGATIVE_UNIT_Z;
        heading=Ogre::Quaternion(Ogre::Radian(std::atan2(-forward.x,-forward.z)),Ogre::Vector3::UNIT_Y);
        eyeHeight=(bodyWorld*head->_getDerivedPosition()).y-feet.y;
        if(!_finite(eyeHeight) || eyeHeight<units*.3f || eyeHeight>units*4.f) {skeleton=0;return;}
        anchored=true;turnHeld=false;
    }
    const float turn=input.hands[1].stickX;
    if(std::abs(turn)<.35f) turnHeld=false;
    if(input.active && input.hands[1].tracked && !turnHeld && _finite(turn) && std::abs(turn)>.75f && !input.uiInteractionActive) {
        turnTrackingOrigin(heading,referenceHead,vector(input.head.position),turn>0?-.5235987756f:.5235987756f);turnHeld=true;
    }
    const Ogre::Vector3 origin=feet+Ogre::Vector3(0,eyeHeight,0)-heading*(referenceHead*units);
    const Ogre::Vector3 headPosition=origin+heading*(vector(input.head.position)*units);
    const Ogre::Quaternion headRotation=heading*quaternion(input.head.orientation);
    savedCamera.camera=camera;savedCamera.position=camera->getPosition();savedCamera.orientation=camera->getOrientation();
    savedCamera.customView=camera->isCustomViewMatrixEnabled();savedCamera.customProjection=camera->isCustomProjectionMatrixEnabled();
    savedCamera.view=camera->getViewMatrix();savedCamera.projection=camera->getProjectionMatrix();
    camera->setCustomViewMatrix(false);
    Ogre::Node* parent=camera->getParentNode();
    camera->setPosition(parent?parent->convertWorldToLocalPosition(headPosition):headPosition);
    camera->setOrientation(parent?parent->convertWorldToLocalOrientation(headRotation):headRotation);
    Ogre::Matrix4 projection;memcpy(projection[0],input.centerProjection,sizeof(input.centerProjection));camera->setCustomProjectionMatrix(true,projection);
    pose(output.trackingOrigin,origin,heading);output.trackingOriginValid=1;output.worldScale=units;
    preserveAnimation(body);
    // Hiding only the source head avoids rendering the inside of the face.
    // The stock torso, shoulders, skin weights, clothing and limb state remain.
    save(head);head->setScale(.001f,.001f,.001f);skeleton->_updateTransforms();
    if(stockRig) {publishBones();return;}
    Ogre::OldBone* right=bone("Bip01 R Hand");
    Ogre::OldBone* left=bone("Bip01 L Hand");
    Ogre::Matrix4 originalWrist;
    if(right) originalWrist=bodyWorld*right->_getFullTransform();
    Weapon* weapon=character->getCurrentWeapon();
    Ogre::Matrix4 wristToWeapon;bool attachmentValid=false;
    // Snapshot the attachment before changing either arm. Scene-node updates
    // may follow bone changes, so measuring this relation afterwards is wrong.
    if(weapon && right) {
        AttachmentGuard guard(false);std::map<ItemKey,Held>::const_iterator i=attachments.find(ItemKey(weapon->getHandle()));
        if(i!=attachments.end() && i->second.entity && i->second.node && i->second.entity->getParentNode()==i->second.node && i->second.node!=bodyNode) {
            wristToWeapon=originalWrist.inverseAffine()*i->second.entity->_getParentNodeFullTransform();attachmentValid=true;
        }
    }
    Ogre::Vector3 wrists[2];Ogre::Quaternion rotations[2];bool valid[2]={false,false};
    for(unsigned side=0;side<2;++side) if(input.hands[side].tracked && finitePose(input.hands[side].grip)) {
        wrists[side]=origin+heading*(vector(input.hands[side].grip.position)*units);
        // Orient the actual bind hand's long axis into the controller's grip
        // frame, instead of holding each wrist in its sideways T-pose basis.
        Ogre::OldBone* stockWrist=bone(side?"Bip01 R Hand":"Bip01 L Hand");
        Ogre::OldBone* stockElbow=bone(side?"Bip01 R Forearm":"Bip01 L Forearm");
        if(!stockWrist || !stockElbow) continue;
        const Ogre::Quaternion inverseBind=boneInverseBind(stockWrist);
        const Ogre::Vector3 forward=inverseBind*(boneInverseBindPosition(stockElbow)-boneInverseBindPosition(stockWrist));
        Ogre::Quaternion calibration;
        if(!wristCalibration(forward,inverseBind*Ogre::Vector3::UNIT_Y,calibration))continue;
        rotations[side]=heading*quaternion(input.hands[side].grip.orientation)*calibration;valid[side]=true;
    }
    if(weapon && weapon->is2HandedOnly() && right && left && valid[0] && valid[1] && input.hands[0].squeeze>.6f) {
        const Ogre::Matrix4 relative=originalWrist.inverseAffine()*bodyWorld*left->_getFullTransform();
        Ogre::Vector3 support;
        if(supportGrip(wrists[1],wrists[0],relative.getTrans(),.18f*units,rotations[1],support)) {
            wrists[0]=support;rotations[0]=rotations[1]*right->_getDerivedOrientation().Inverse()*left->_getDerivedOrientation();output.supportGripReady=1;
        }
    }
    for(unsigned side=0;side<2;++side) if(valid[side]) {
        if(arm(side,worldBody*wrists[side],bodyRotation.Inverse()*rotations[side])) output.handsReady|=1u<<side;
    }
    if(weapon && right && attachmentValid && (output.handsReady&2)) {
        AttachmentGuard guard(false);
        Held held;std::map<ItemKey,Held>::const_iterator i=attachments.find(ItemKey(weapon->getHandle()));if(i!=attachments.end()) held=i->second;
        if(held.entity && held.node && held.entity->getParentNode()==held.node && held.node!=bodyNode) {
            // Measure the actual stock wrist-to-equipped-root relationship;
            // the equipped weapon and its materials stay game-owned.
            const Ogre::Matrix4 desired=bodyWorld*right->_getFullTransform()*wristToWeapon;
            Ogre::Vector3 position,scale;Ogre::Quaternion rotation;desired.decomposition(position,scale,rotation);
            heldNode=held.node;heldItem=weapon->getHandle();savedHeldPosition=heldNode->getPosition();savedHeldScale=heldNode->getScale();savedHeldOrientation=heldNode->getOrientation();
            Ogre::Node* p=heldNode->getParent();heldNode->setPosition(p?p->convertWorldToLocalPosition(position):position);heldNode->setOrientation(p?p->convertWorldToLocalOrientation(rotation):rotation);
            output.heldWeaponReady=1;
            pose(output.heldWeaponWorld,position+au->render->getSceneRelativeOrigin(),rotation);
            const Ogre::Aabb bounds=held.entity->getLocalAabb();
            Ogre::Vector3 a=bounds.mCenter,b=bounds.mCenter;unsigned axis=0;
            if(bounds.mHalfSize.y>bounds.mHalfSize.x) axis=1;if(bounds.mHalfSize.z>bounds.mHalfSize[axis]) axis=2;
            a[axis]-=bounds.mHalfSize[axis];b[axis]+=bounds.mHalfSize[axis];
            const Ogre::Vector3 shift=au->render->getSceneRelativeOrigin();a=desired*a+shift;b=desired*b+shift;
            output.meleeStart[0]=a.x;output.meleeStart[1]=a.y;output.meleeStart[2]=a.z;output.meleeEnd[0]=b.x;output.meleeEnd[1]=b.y;output.meleeEnd[2]=b.z;output.meleeShapeValid=1;
        }
    }
    publishBones();
    if(note && input.frameId%600==0) {
        char message[640];
        for(unsigned side=0;side<2;++side)if(valid[side]) {
            Ogre::OldBone* wrist=bone(side?"Bip01 R Hand":"Bip01 L Hand");
            const Ogre::Vector3 actual=bodyWorld*wrist->_getDerivedPosition();
            const Ogre::Vector3 desired=wrists[side];
            const Ogre::Vector3 delta=actual-desired;
            const Ogre::Vector3 local=headRotation.Inverse()*(actual-headPosition)/units;
            sprintf_s(message,"Rig hand %u: target=%.3f,%.3f,%.3f actual=%.3f,%.3f,%.3f error=%.4fm head-relative=%.3f,%.3f,%.3f entities=%u eyeHeight=%.3fm",side,desired.x,desired.y,desired.z,actual.x,actual.y,actual.z,delta.length()/units,local.x,local.y,local.z,unsigned(savedEntities.size()),eyeHeight/units);
            note(message);
        }
    }
}
void endRig() {
    if(heldNode) {
        AttachmentGuard guard(false);std::map<ItemKey,Held>::const_iterator i=attachments.find(ItemKey(heldItem));
        if(i!=attachments.end() && i->second.node==heldNode) {heldNode->setPosition(savedHeldPosition);heldNode->setOrientation(savedHeldOrientation);heldNode->setScale(savedHeldScale);}heldNode=0;
    }
    for(size_t i=savedBones.size();i>0;--i) {BoneState& s=savedBones[i-1];s.bone->setPosition(s.position);s.bone->setOrientation(s.orientation);s.bone->setScale(s.scale);s.bone->setManuallyControlled(s.manual);}
    if(skeleton && !savedBones.empty())publishBones();
    savedBones.clear();for(size_t i=0;i<savedEntities.size();++i) setEntitySkip(savedEntities[i].entity,savedEntities[i].skip);savedEntities.clear();skeleton=0;
    if(savedCamera.camera) {
        Ogre::Camera* c=savedCamera.camera;c->setPosition(savedCamera.position);c->setOrientation(savedCamera.orientation);
        c->setCustomViewMatrix(savedCamera.customView,savedCamera.view);c->setCustomProjectionMatrix(savedCamera.customProjection,savedCamera.projection);savedCamera.camera=0;
    }
}
void stopRig() {InterlockedExchange(&attachmentsEnabled,0);endRig();anchored=false;turnHeld=false;AttachmentGuard guard(true);attachments.clear();}
}
