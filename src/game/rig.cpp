// SPDX-License-Identifier: GPL-3.0-or-later
// Native VC100 ABI. Stock skeletons, skin weights, materials and equipped-item
// attachments are consumed in memory; no game assets are exported or embedded.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <float.h>
#include <cmath>
#include <map>
#include <set>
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
#include <ogre/OgrePass.h>
#include <ogre/OgreSceneManager.h>
#include <ogre/OgreSceneNode.h>
#include <ogre/OgreOldSkeletonInstance.h>
#include <ogre/OgreOldBone.h>
#include <ogre/OgreMesh.h>
#include <core/Functions.h>
#include "rig.hpp"
#include "rig_visibility.hpp"
#include "rig_math.hpp"
#include "rig_visibility_math.hpp"
#include "rig_metadata.hpp"
#include "rig_eye_geometry.hpp"
#include "rig_grip.hpp"
#include "rig_grip_policy.hpp"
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
const void* tagPointVtable=0;
Ogre::MovableObject* (*tagChild)(const Ogre::OldNode*)=0;
Ogre::Entity* (*tagParent)(const Ogre::OldNode*)=0;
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
    tagPointVtable=GetProcAddress(module,"??_7TagPoint@Ogre@@6B@");
    tagChild=reinterpret_cast<Ogre::MovableObject* (*)(const Ogre::OldNode*)>(GetProcAddress(module,"?getChildObject@TagPoint@Ogre@@QEBAPEAVMovableObject@2@XZ"));
    tagParent=reinterpret_cast<Ogre::Entity* (*)(const Ogre::OldNode*)>(GetProcAddress(module,"?getParentEntity@TagPoint@Ogre@@QEBAPEAVEntity@2@XZ"));
    if(!entitySkeleton || !entitySharing || !entitySkip || !entityCacheBones || !boneInverseBind || !boneInverseBindPosition || !tagPointVtable || !tagChild || !tagParent)return false;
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
struct InventoryKey {
    ItemKey character;Ogre::Entity* body;
    InventoryKey(const hand& key,Ogre::Entity* entity):character(key),body(entity) {}
    bool operator<(const InventoryKey& other) const {
        if(character<other.character)return true;
        if(other.character<character)return false;
        return std::less<Ogre::Entity*>()(body,other.body);
    }
};
bool boneInventory=false,inventoryLimitLogged=false;
std::set<InventoryKey> inventoriedBodies;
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
    Ogre::Radian fov;float aspect;
    CameraState():camera(0),fov(0),aspect(1){}
} savedCamera;
std::vector<BoneState> savedBones;
std::vector<EntityState> savedEntities;
uint64_t rigFrame=0;
Ogre::OldSkeletonInstance* skeleton=0;
Ogre::SceneNode* heldNode=0;
hand heldItem;
Ogre::Vector3 savedHeldPosition,savedHeldScale;
Ogre::Quaternion savedHeldOrientation;
bool anchored=false;
bool anchorUsesEyeLandmark=false;
hand anchorCharacter;
RigBodyIdentity anchorBodyIdentity,settlingBodyIdentity;
RigPostureAnchor postureAnchor;
Ogre::Vector3 referenceHead;
Ogre::Vector3 nativeHeadLocal;
Ogre::Quaternion heading;
float eyeHeight=0;
SnapTurnLatch snapTurn;
ArmRoll armRoll[2];
hand settlingCharacter;float settlingHeight=0;ULONGLONG settledSince=0;
bool stockRig=false;
bool cameraOnly=false,paletteOnly=false,hideHead=true;
const char* diagnosticMode="tracked";
wchar_t diagnosticPath[MAX_PATH]={};ULONGLONG nextDiagnosticRead=0;
void readDiagnosticMode() {
    if(!diagnosticPath[0] || GetTickCount64()<nextDiagnosticRead)return;
    nextDiagnosticRead=GetTickCount64()+250;
    HANDLE file=CreateFileW(diagnosticPath,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,0,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,0);
    if(file==INVALID_HANDLE_VALUE)return;
    char mode[16]={};DWORD count=0;const bool read=ReadFile(file,mode,sizeof(mode)-1,&count,0)!=0;CloseHandle(file);
    if(!read)return;
    const char* next=0;
    if(strncmp(mode,"stock",5)==0)next="stock";
    else if(strncmp(mode,"camera",6)==0)next="camera";
    else if(strncmp(mode,"palette",7)==0)next="palette";
    else if(strncmp(mode,"arms",4)==0)next="arms";
    else if(strncmp(mode,"tracked",7)==0)next="tracked";
    if(!next || strcmp(next,diagnosticMode)==0)return;
    diagnosticMode=next;stockRig=strcmp(next,"stock")==0;cameraOnly=strcmp(next,"camera")==0;paletteOnly=strcmp(next,"palette")==0;hideHead=strcmp(next,"arms")!=0;
    anchored=false;if(note){char message[80];sprintf_s(message,"Rig diagnostic: %s",next);note(message);}
}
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
void inventoryName(char (&out)[96],const Ogre::String& name) {
    const size_t count=std::min(name.size(),sizeof(out)-1);
    for(size_t i=0;i<count;++i) {
        const unsigned char value=static_cast<unsigned char>(name[i]);
        out[i]=(value<32 || value==127 || value=='"' || value=='\\')?'?':static_cast<char>(value);
    }
    out[count]=0;
}
void inventoryBones(Character* character,Ogre::Entity* body) {
    if(!boneInventory || !note || !skeleton)return;
    const InventoryKey identity(character->getHandle(),body);
    if(inventoriedBodies.find(identity)!=inventoriedBodies.end())return;
    // Diagnostic sessions remain bounded even if selection cycles through a
    // large population. Keys contain identity only; no entity is retained.
    if(inventoriedBodies.size()>=64) {
        if(!inventoryLimitLogged){note("Native bone inventory: 64 body identities reached; further inventories skipped");inventoryLimitLogged=true;}
        return;
    }
    inventoriedBodies.insert(identity);
    const unsigned total=skeleton->getNumBones(),count=std::min(total,256u);
    char message[512];
    sprintf_s(message,"Native bone inventory: character=%u,%u,%u,%u,%u body=%p bones=%u logged=%u name-limit=95 truncated=%u",
        identity.character.type,identity.character.container,identity.character.containerSerial,identity.character.index,identity.character.serial,
        body,total,count,total>count?1:0);note(message);
    for(unsigned i=0;i<count;++i) {
        Ogre::OldBone* current=skeleton->getBone(static_cast<unsigned short>(i));
        if(!current){sprintf_s(message,"Native bone: index=%u missing=1",i);note(message);continue;}
        Ogre::OldNode* parent=current->getParent();
        char name[96],parentName[96];inventoryName(name,current->getName());
        if(parent)inventoryName(parentName,parent->getName());else strcpy_s(parentName,"<root>");
        sprintf_s(message,"Native bone: index=%u handle=%u name=\"%s\" parent=\"%s\" name-truncated=%u parent-truncated=%u",
            i,current->getHandle(),name,parentName,current->getName().size()>95?1:0,parent && parent->getName().size()>95?1:0);note(message);
    }
}
Ogre::OldNode* nativeAttachment(Ogre::Entity* body,Ogre::Entity* item,Ogre::OldBone*& owningBone) {
    owningBone=0;
    // The shipped TagPoint is an OldBone with a model-space transform. Its
    // layout and container differ from the SDK: use verified virtual child
    // accessors and the exported type/getters, never the SDK's tag-point list.
    for(unsigned i=0;i<skeleton->getNumBones();++i) {
        Ogre::OldBone* parent=skeleton->getBone(static_cast<unsigned short>(i));
        for(unsigned short j=0;j<parent->numChildren();++j) {
            Ogre::OldNode* child=parent->getChild(j);
            if(child && *reinterpret_cast<const void* const*>(child)==tagPointVtable && tagChild(child)==item && tagParent(child)==body) {
                // This is the owner observed through the verified skeleton
                // child enumeration. Do not call an additional SDK virtual
                // parent accessor on the differently laid-out TagPoint.
                owningBone=parent;return child;
            }
        }
    }
    return 0;
}
void save(Ogre::OldBone* b) {
    if(!b) return;BoneState state={b,b->getPosition(),b->getScale(),b->getOrientation(),b->isManuallyControlled()};savedBones.push_back(state);b->setManuallyControlled(true);
}
void setDerivedOrientation(Ogre::OldBone* b,const Ogre::Quaternion& q) {
    Ogre::OldNode* parent=b->getParent();b->setOrientation(parent?parent->_getDerivedOrientation().Inverse()*q:q);skeleton->_updateTransforms();
}
std::vector<unsigned short> eyeBones() {
    std::vector<unsigned short> result;
    Ogre::OldNode* head=bone("Bip01 Head");
    const unsigned count=skeleton->getNumBones();
    for(unsigned i=0;i<count;++i) {
        Ogre::OldBone* candidate=skeleton->getBone(static_cast<unsigned short>(i));
        if(eyeBoneVisible<Ogre::OldNode>(candidate,head,count))result.push_back(candidate->getHandle());
    }
    return result;
}
bool arm(unsigned side,const Ogre::Vector3& target,const Ogre::Quaternion& wristOrientation,Ogre::Vector3& reachableWrist) {
    Ogre::OldBone* upper=bone(side?"Bip01 R UpperArm":"Bip01 L UpperArm");
    Ogre::OldBone* elbow=bone(side?"Bip01 R Forearm":"Bip01 L Forearm");
    Ogre::OldBone* wrist=bone(side?"Bip01 R Hand":"Bip01 L Hand");
    if(!upper || !elbow || !wrist || elbow->getParent()!=upper || wrist->getParent()!=elbow) return false;
    Ogre::Vector3 shoulder=upper->_getDerivedPosition(),oldElbow=elbow->_getDerivedPosition(),oldWrist=wrist->_getDerivedPosition();
    const Ogre::Vector3 lean=reachingShoulder(shoulder,oldElbow,oldWrist,target)-shoulder;
    Ogre::Vector3 desiredElbow;
    if(!solveArm(shoulder+lean,oldElbow+lean,oldWrist+lean,target,side,desiredElbow,reachableWrist)) return false;
    save(upper);save(elbow);save(wrist);
    if(lean.squaredLength()>0) {
        Ogre::OldNode* parent=upper->getParent();
        shoulder+=lean;
        upper->setPosition(parent?parent->_getDerivedOrientation().Inverse()*(shoulder-parent->_getDerivedPosition())/parent->_getDerivedScale():shoulder);
        upper->_update(true,false);
        shoulder=upper->_getDerivedPosition();oldElbow=elbow->_getDerivedPosition();oldWrist=wrist->_getDerivedPosition();
        if(!solveArm(shoulder,oldElbow,oldWrist,target,side,desiredElbow,reachableWrist)) return false;
    }
    setDerivedOrientation(upper,(oldElbow-shoulder).getRotationTo(desiredElbow-shoulder)*upper->_getDerivedOrientation());
    setDerivedOrientation(elbow,(wrist->_getDerivedPosition()-elbow->_getDerivedPosition()).getRotationTo(reachableWrist-elbow->_getDerivedPosition())*elbow->_getDerivedOrientation());
    const Ogre::Vector3 a=(elbow->_getDerivedPosition()-shoulder).normalisedCopy();
    const Ogre::Vector3 b=(wrist->_getDerivedPosition()-elbow->_getDerivedPosition()).normalisedCopy();
    const Ogre::Quaternion upperSkin=upper->_getDerivedOrientation()*boneInverseBind(upper);
    const Ogre::Quaternion lowerSkin=elbow->_getDerivedOrientation()*boneInverseBind(elbow);
    // Start with a pure bend relative to the upper arm. Share the axial
    // rotation across all three joints so neither skin blend folds in half.
    const Ogre::Quaternion bend=forearmRoll(b,lowerSkin,upperSkin)*elbow->_getDerivedOrientation();
    const Ogre::Quaternion twist=forearmRoll(b,bend*boneInverseBind(elbow),wristOrientation*boneInverseBind(wrist));
    const float roll=armRoll[side].angle(b,twist);
    setDerivedOrientation(upper,Ogre::Quaternion(Ogre::Radian(roll/3),a)*upper->_getDerivedOrientation());
    setDerivedOrientation(elbow,Ogre::Quaternion(Ogre::Radian(roll*2/3),b)*bend);
    setDerivedOrientation(wrist,wristOrientation);
    return true;
}
void preserveAnimation(Ogre::Entity* body) {
    const Ogre::Entity::EntitySet* sharing=entitySharing(body);
    if(sharing) for(Ogre::Entity::EntitySet::const_iterator i=sharing->begin();i!=sharing->end();++i) {
        EntityState s={*i,entitySkip(*i)};savedEntities.push_back(s);setEntitySkip(*i,true);
    } else {EntityState s={body,entitySkip(body)};savedEntities.push_back(s);setEntitySkip(body,true);}
    const std::vector<unsigned short> visibleBones=eyeBones();
    for(size_t i=0;i<savedEntities.size();++i)addRigVisibility(savedEntities[i].entity,visibleBones);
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
    initializeRigMetadata(logger);
    initializeRigGrip(logger);
    char inventory[8]={};const DWORD inventorySize=GetEnvironmentVariableA("OKVR_RIG_BONE_INVENTORY",inventory,sizeof(inventory));
    boneInventory=inventorySize==1 && inventory[0]=='1';inventoryLimitLogged=false;inventoriedBodies.clear();
    char stock[8]={};GetEnvironmentVariableA("OKVR_RIG_STOCK",stock,sizeof(stock));stockRig=stock[0]=='1';diagnosticMode=stockRig?"stock":"tracked";
    if(GetEnvironmentVariableW(L"OKVR_RIG_DIAGNOSTIC_FILE",diagnosticPath,MAX_PATH)>=MAX_PATH)diagnosticPath[0]=0;
    if(!initializeEntityInterface() || !initializeRigVisibility(logger)){if(note)note("Unsupported OGRE Entity interface; native rig disabled");return false;}
    if(!itemCreatedOriginal && KenshiLib::AddHook(KenshiLib::GetRealAddress(&Item::_NV_createItemEntityCallback_Equipping),itemCreated,&itemCreatedOriginal)!=KenshiLib::SUCCESS) return false;
    if(!itemDestroyedOriginal && KenshiLib::AddHook(KenshiLib::GetRealAddress(&Item::_NV_destroyItemEntityCallback_Equipping),itemDestroyed,&itemDestroyedOriginal)!=KenshiLib::SUCCESS) return false;
    if(!bowCreatedOriginal && KenshiLib::AddHook(KenshiLib::GetRealAddress(&Crossbow::_NV_createItemEntityCallback_Equipping),bowCreated,&bowCreatedOriginal)!=KenshiLib::SUCCESS) return false;
    if(!bowDestroyedOriginal && KenshiLib::AddHook(KenshiLib::GetRealAddress(&Crossbow::_NV_destroyItemEntityCallback_Equipping),bowDestroyed,&bowDestroyedOriginal)!=KenshiLib::SUCCESS) return false;
    InterlockedExchange(&attachmentsEnabled,1);
    if(note) note("Stock arm rig and equipped-item attachment callbacks installed");return true;
}
void beginRig(const OkvrFrameInput& input,OkvrGameState& output,Character* character,Ogre::Camera* camera) {
    resetRigGripFrame();
    endRig();
    rigFrame=input.frameId;
    readDiagnosticMode();
    resetRigVisibilityFrame(!stockRig && !cameraOnly && !paletteOnly && hideHead);
    output.rigMode=stockRig?1:cameraOnly?2:paletteOnly?3:!hideHead?4:0;
    if(!input.renderActive || !input.focused || !character || !camera || output.loading || !finitePose(input.head)) {anchored=false;snapTurn.reset();return;}
    const float units=input.unitsPerMeter;
    if(!_finite(units) || units<.01f || units>1000.f) {snapTurn.reset();return;}
    AppearanceBase* appearance=character->getAppearance();
    if(!appearance || appearance->failedToLoad() || !appearance->getSceneNode()) {snapTurn.reset();return;}
    Ogre::Entity* body=appearance->getBody();if(!body || !entitySkeleton(body)) {snapTurn.reset();return;}
    body->_updateAnimation();skeleton=entitySkeleton(body);skeleton->_updateTransforms();
    inventoryBones(character,body);
    inventoryRigMetadata(input.frameId,output.characterKey,body);
    Ogre::OldBone* head=bone("Bip01 Head");if(!head) {skeleton=0;snapTurn.reset();return;}
    Ogre::SceneNode* bodyNode=appearance->getSceneNode();
    const Ogre::Matrix4 bodyWorld=body->_getParentNodeFullTransform();
    const Ogre::Matrix4 worldBody=bodyWorld.inverseAffine();
    const Ogre::Quaternion bodyRotation=bodyNode->_getDerivedOrientationUpdated();
    const Ogre::Vector3 feet=character->getPosition()-au->render->getSceneRelativeOrigin();
    Ogre::Vector3 nativeLandmark=head->_getDerivedPosition(),eyeBind;
    CuffMeasurements cuffs;
    Ogre::Vector3 bindWrists[2],bindElbows[2];
    for(unsigned i=0;i<2;++i) {
        Ogre::OldBone* wrist=bone(i?"Bip01 R Hand":"Bip01 L Hand");
        Ogre::OldBone* elbow=bone(i?"Bip01 R Forearm":"Bip01 L Forearm");
        bindWrists[i]=wrist?-boneInverseBindPosition(wrist):Ogre::Vector3::ZERO;
        bindElbows[i]=elbow?-boneInverseBindPosition(elbow):Ogre::Vector3::ZERO;
    }
    const bool usesEyeLandmark=rigEyeBindLandmark(body,eyeBind,bindWrists,bindElbows,cuffs);
    if(usesEyeLandmark) {
        // The same native skin transform used by rigid Head-weighted vertices
        // carries the post-morph eye region into the current animated model.
        Ogre::Matrix4 headSkin;head->_getOffsetTransform(headSkin);nativeLandmark=headSkin*eyeBind;
    }
    const bool stealth=character->isStealthMode();
    const int nativePosture=character->getProneState()==PS_NORMAL && !character->isRagdoll()
        && stealth==character->isStealthModeOrCrawling() && !output.gamePaused && !output.uiCharacterEditor?(stealth?1:0):-1;
    if(note && input.frameId%600==0) {
        const Ogre::Vector3 liveHead=bodyWorld*head->_getDerivedPosition();
        Ogre::Vector3 position,scale;Ogre::Quaternion orientation;bodyWorld.decomposition(position,scale,orientation);
        char message[400];sprintf_s(message,"Native rig baseline: mode=%s current-head-height=%.4fm cached-eye-height=%.4fm body-scale=%.4f,%.4f,%.4f body-q=%.4f,%.4f,%.4f,%.4f root-q=%.4f,%.4f,%.4f,%.4f",stockRig?"stock":"tracked",(liveHead.y-feet.y)/units,eyeHeight/units,scale.x,scale.y,scale.z,orientation.w,orientation.x,orientation.y,orientation.z,bodyRotation.w,bodyRotation.x,bodyRotation.y,bodyRotation.z);note(message);
        if(boneInventory) {
            char posture[640];sprintf_s(posture,"Native rig posture: prone-state=%d stealth=%u stealth-or-crawling=%u ragdoll=%u current-head-height=%.4fm cached-eye-height=%.4fm head-XR=%.4f,%.4f,%.4f appearance-height-raw=%.4f normalised-height=%.4f appearance=%p body=%p skeleton=%p",
                int(character->getProneState()),character->isStealthMode()?1u:0u,character->isStealthModeOrCrawling()?1u:0u,character->isRagdoll()?1u:0u,
                (liveHead.y-feet.y)/units,eyeHeight/units,input.head.position[0],input.head.position[1],input.head.position[2],appearance->getCharacterHeight(),appearance->getNormalisedCharacterHeight(),appearance,body,skeleton);note(posture);
            const Ogre::Vector3 localHead=character->getOrientation().Inverse()*(liveHead-feet)/units;
            char anatomy[400];sprintf_s(anatomy,"Native rig anatomy: head-from-feet-local=%.5f,%.5f,%.5f head-world=%.5f,%.5f,%.5f feet=%.5f,%.5f,%.5f",
                localHead.x,localHead.y,localHead.z,liveHead.x,liveHead.y,liveHead.z,feet.x,feet.y,feet.z);note(anatomy);
            sprintf_s(anatomy,"Native rig anatomy: anchored=%u cached-head-from-feet-local=%.5f,%.5f,%.5f full-native-vector=1",
                anchored?1u:0u,nativeHeadLocal.x/units,nativeHeadLocal.y/units,nativeHeadLocal.z/units);note(anatomy);
            const Ogre::Vector3 landmarkLocal=character->getOrientation().Inverse()*(bodyWorld*nativeLandmark-feet)/units;
            sprintf_s(anatomy,"Native rig camera landmark: source=%s local=%.5f,%.5f,%.5f",
                usesEyeLandmark?"authored-narrow-eyes-final-bind":"head-bone-fallback",landmarkLocal.x,landmarkLocal.y,landmarkLocal.z);note(anatomy);
            for(unsigned side=0;side<2;++side) {
                Ogre::OldBone* upper=bone(side?"Bip01 R UpperArm":"Bip01 L UpperArm");
                Ogre::OldBone* forearm=bone(side?"Bip01 R Forearm":"Bip01 L Forearm");
                Ogre::OldBone* handBone=bone(side?"Bip01 R Hand":"Bip01 L Hand");
                if(!upper || !forearm || !handBone)continue;
                const Ogre::Vector3 shoulderLocal=character->getOrientation().Inverse()*(bodyWorld*upper->_getDerivedPosition()-feet)/units;
                const Ogre::Vector3 elbowLocal=character->getOrientation().Inverse()*(bodyWorld*forearm->_getDerivedPosition()-feet)/units;
                const Ogre::Vector3 wristLocal=character->getOrientation().Inverse()*(bodyWorld*handBone->_getDerivedPosition()-feet)/units;
                sprintf_s(anatomy,"Native rig anatomy: side=%u shoulder-local=%.5f,%.5f,%.5f elbow-local=%.5f,%.5f,%.5f wrist-local=%.5f,%.5f,%.5f",
                    side,shoulderLocal.x,shoulderLocal.y,shoulderLocal.z,elbowLocal.x,elbowLocal.y,elbowLocal.z,wristLocal.x,wristLocal.y,wristLocal.z);note(anatomy);
            }
        }
    }
    if(!anchored || !sameHandle(anchorCharacter,character->getHandle()) || !anchorBodyIdentity.matches(appearance,body,skeleton)
       || anchorUsesEyeLandmark!=usesEyeLandmark) {
        anchored=false;snapTurn.reset();
        clearRigVisibility();
        const Ogre::Vector3 candidateHead=bodyWorld*nativeLandmark-feet;
        const float candidate=candidateHead.y;
        if(!_finite(candidateHead.x) || !_finite(candidateHead.z)){skeleton=0;snapTurn.reset();return;}
        if(!_finite(candidate) || candidate<units*.3f || candidate>units*4.f){skeleton=0;snapTurn.reset();return;}
        const ULONGLONG now=GetTickCount64();
        if(!settlingBodyIdentity.matches(appearance,body,skeleton) || !sameHandle(settlingCharacter,character->getHandle()) || std::abs(candidate-settlingHeight)>units*.01f) {
            settlingBodyIdentity.assign(appearance,body,skeleton);settlingCharacter=character->getHandle();settlingHeight=candidate;settledSince=now;
        }
        // Appearance proportions and placement settle after the entity first
        // exists. Anchoring that first pose put the camera a metre too low.
        if(now-settledSince<500){skeleton=0;snapTurn.reset();return;}
        anchorCharacter=character->getHandle();referenceHead=vector(input.head.position);
        // Kenshi's neutral human faces local +Z; an OpenXR view faces -Z.
        const Ogre::Vector3 forward=character->getOrientation()*Ogre::Vector3::UNIT_Z;
        heading=Ogre::Quaternion(Ogre::Radian(std::atan2(-forward.x,-forward.z)),Ogre::Vector3::UNIT_Y);
        eyeHeight=candidate;
        nativeHeadLocal=character->getOrientation().Inverse()*candidateHead;
        postureAnchor.capture(nativePosture,nativeHeadLocal,now);
        anchorBodyIdentity.assign(appearance,body,skeleton);
        anchorUsesEyeLandmark=usesEyeLandmark;
        anchored=true;snapTurn.reset();armRoll[0].reset();armRoll[1].reset();
    }
    const ULONGLONG postureNow=GetTickCount64();
    const Ogre::Vector3 measuredHeadLocal=character->getOrientation().Inverse()*(bodyWorld*nativeLandmark-feet);
    if(postureAnchor.sample(nativePosture,measuredHeadLocal,units,postureNow) && note) {
        const Ogre::Vector3 target=postureAnchor.target()/units;
        char message[240];sprintf_s(message,"Native rig posture anchor: stealth=%d head-from-feet-local=%.5f,%.5f,%.5f measured-window=500ms blend=300ms XR-reference-preserved=1",nativePosture,target.x,target.y,target.z);note(message);
    }
    nativeHeadLocal=postureAnchor.value(postureNow);
    eyeHeight=(character->getOrientation()*nativeHeadLocal).y;
    const bool turnEnabled=input.active && input.hands[1].tracked && finitePose(input.hands[1].grip) && output.characterCanAct
        && !output.uiCaptured && !output.uiModal && !output.uiDialogue && !output.uiCharacterEditor && !input.uiInteractionActive;
    const int turn=snapTurn.update(input.hands[1].stickX,turnEnabled);
    if(turn)turnTrackingOrigin(heading,referenceHead,vector(input.head.position),turn>0?-.5235987756f:.5235987756f);
    const Ogre::Vector3 observer=(stockRig || paletteOnly)?heading*Ogre::Vector3(0,.15f,2.f)*units:Ogre::Vector3::ZERO;
    const Ogre::Vector3 origin=headTrackingOrigin(feet,character->getOrientation(),nativeHeadLocal,heading,referenceHead,units)+observer;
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
    // The game fits its shadow cascades to the camera's plain field of view,
    // not to that matrix. Left narrow, long shadows stopped along straight
    // lines inside the picture. Give it a view that contains both eyes.
    savedCamera.fov=camera->getFOVy();savedCamera.aspect=camera->getAspectRatio();
    float fovy=0,aspect=0;
    if(shadowView(input.centerProjection,fovy,aspect)){camera->setFOVy(Ogre::Radian(fovy));camera->setAspectRatio(aspect);}
    pose(output.trackingOrigin,origin,heading);output.trackingOriginValid=1;output.worldScale=units;
    // The stock diagnostic is an external camera over the untouched native
    // model. It must not hide bones, lock animation or publish our palettes.
    if(stockRig || cameraOnly)return;
    preserveAnimation(body);
    if(paletteOnly){publishBones();return;}
    // Native bones and all shadow geometry remain intact. Eye-only selection
    // omits the head while retaining connected torso, clothing and limbs.
    Ogre::OldBone* right=bone("Bip01 R Hand");
    Ogre::OldBone* left=bone("Bip01 L Hand");
    Ogre::Matrix4 originalWrist;
    if(right) originalWrist=bodyWorld*right->_getFullTransform();
    Weapon* weapon=character->getCurrentWeapon();
    Ogre::Vector3 wrists[2];Ogre::Quaternion rotations[2];RigControllerWrist controllerWrists[2];bool valid[2]={false,false};
    for(unsigned side=0;side<2;++side) if(input.hands[side].tracked && finitePose(input.hands[side].grip)) {
        // Orient the actual bind hand's long axis into the controller's grip
        // frame, instead of holding each wrist in its sideways T-pose basis.
        Ogre::OldBone* stockWrist=bone(side?"Bip01 R Hand":"Bip01 L Hand");
        Ogre::OldBone* stockElbow=bone(side?"Bip01 R Forearm":"Bip01 L Forearm");
        if(!stockWrist || !stockElbow) continue;
        const Ogre::Quaternion inverseBind=boneInverseBind(stockWrist);
        const Ogre::Vector3 forward=inverseBind*(boneInverseBindPosition(stockElbow)-boneInverseBindPosition(stockWrist));
        Ogre::Quaternion calibration;
        if(!wristCalibration(forward,inverseBind*Ogre::Vector3::UNIT_Y,calibration))continue;
        controllerWrists[side].capture(vector(input.hands[side].grip.position),quaternion(input.hands[side].grip.orientation),calibration);
        wrists[side]=controllerWrists[side].worldPosition(origin,heading,units);
        rotations[side]=controllerWrists[side].worldOrientation(heading);valid[side]=true;
    }
    // Preview the clamped right wrist on untouched stock bones before arm()
    // mutates them, so 2-handed support grip anchors to the reachable right
    // wrist and updates rotations[1] before arm(1) applies it.
    if(!input.uiInteractionActive && weapon && weapon->is2HandedOnly() && right && left && valid[0] && valid[1] && input.hands[0].squeeze>.6f) {
        Ogre::Vector3 anchorRight=wrists[1];
        Ogre::OldBone* rUpper=bone("Bip01 R UpperArm");
        Ogre::OldBone* rElbow=bone("Bip01 R Forearm");
        if(rUpper && rElbow && rElbow->getParent()==rUpper && right->getParent()==rElbow) {
            Ogre::Vector3 previewElbow,previewWrist;
            const Ogre::Vector3 at=rUpper->_getDerivedPosition(),to=worldBody*wrists[1];
            const Ogre::Vector3 lean=reachingShoulder(at,rElbow->_getDerivedPosition(),right->_getDerivedPosition(),to)-at;
            if(solveArm(at+lean,rElbow->_getDerivedPosition()+lean,right->_getDerivedPosition()+lean,to,1,previewElbow,previewWrist))
                anchorRight=bodyWorld*previewWrist;
        }
        const Ogre::Matrix4 relative=originalWrist.inverseAffine()*bodyWorld*left->_getFullTransform();
        Ogre::Vector3 support;
        if(supportGrip(anchorRight,wrists[0],relative.getTrans(),.18f*units,rotations[1],support)) {
            wrists[0]=support;rotations[0]=rotations[1]*right->_getDerivedOrientation().Inverse()*left->_getDerivedOrientation();output.supportGripReady=1;
        }
    }
    bool solved[2]={false,false};
    for(unsigned side=0;side<2;++side) {
        if(!valid[side]){armRoll[side].reset();continue;}
        Ogre::Vector3 reachable;
        if(!arm(side,worldBody*wrists[side],bodyRotation.Inverse()*rotations[side],reachable)){armRoll[side].reset();continue;}
        solved[side]=true;
        Ogre::OldBone* wrist=bone(side?"Bip01 R Hand":"Bip01 L Hand");
        const Ogre::Vector3 actual=bodyWorld*wrist->_getDerivedPosition(),goal=bodyWorld*reachable;
        pose(output.handTarget[side],heading.Inverse()*(wrists[side]-origin)/units,heading.Inverse()*rotations[side]);
        Ogre::OldBone* elbow=bone(side?"Bip01 R Forearm":"Bip01 L Forearm");
        pose(output.elbowActual[side],heading.Inverse()*(bodyWorld*elbow->_getDerivedPosition()-origin)/units,
             heading.Inverse()*bodyRotation*elbow->_getDerivedOrientation());
        if(cuffs.ends[side][0].radius>0 && cuffs.ends[side][1].radius>0) {
            Ogre::Matrix4 skin;elbow->_getOffsetTransform(skin);
            const Ogre::Matrix4 model=bodyWorld*skin;
            Ogre::Vector3 translation,scale;Ogre::Quaternion rotation;
            model.decomposition(translation,scale,rotation);
            for(unsigned end=0;end<2;++end){
                const CuffSection& c=cuffs.ends[side][end];
                const Ogre::Vector3 shift=heading.Inverse()*(model*vector(c.offset)-translation)/units;
                const Ogre::Vector3 compression=heading.Inverse()*(model*vector(c.compression)-translation)/units;
                OkvrCuffFit& fit=output.cuffFit[side];
                fit.offset[end][0]=shift.x;fit.offset[end][1]=shift.y;fit.offset[end][2]=shift.z;
                fit.compression[end][0]=compression.x;fit.compression[end][1]=compression.y;fit.compression[end][2]=compression.z;
                fit.radius[end]=c.radius*std::max(scale.x,std::max(scale.y,scale.z))/units;
            }
        }
        pose(output.handActual[side],heading.Inverse()*(actual-origin)/units,heading.Inverse()*bodyRotation*wrist->_getDerivedOrientation());
        pose(output.handControllerWrist[side],controllerWrists[side].position,controllerWrists[side].orientation);
        output.handReachClamp[side]=(goal-wrists[side]).length()/units;
        output.handSolveError[side]=(actual-goal).length()/units;
        const Ogre::Vector3 controller=origin+heading*(vector(input.hands[side].grip.position)*units);
        if(output.handSolveError[side]<=.01f && (actual-controller).length()<=units*.45f)output.handsReady|=1u<<side;
    }
    publishBones();
    bool verifiedRightHandAttachment=false;
    bool attachmentCacheMatch=false,attachmentNodeMatch=false,attachmentSeparateNode=false;
    Ogre::OldBone* attachmentOwner=0;Ogre::OldNode* socket=0;
    Held held;
    if(weapon && right && (solved[1] || (output.handsReady&2) || rigGripEnabled())) {
        AttachmentGuard guard(false);
        std::map<ItemKey,Held>::const_iterator i=attachments.find(ItemKey(weapon->getHandle()));
        if(i!=attachments.end()){held=i->second;attachmentCacheMatch=true;}
        socket=held.entity?nativeAttachment(body,held.entity,attachmentOwner):0;
        attachmentNodeMatch=held.entity && held.node && held.entity->getParentNode()==held.node;
        attachmentSeparateNode=held.node && held.node!=bodyNode;
        if(socket && attachmentNodeMatch && attachmentSeparateNode) {
          if(rigGripEnabled()) {
            std::vector<Ogre::OldNode*> nativeBones;
            const unsigned count=skeleton->getNumBones();
            if(count<=256)for(unsigned b=0;b<count;++b)nativeBones.push_back(skeleton->getBone(static_cast<unsigned short>(b)));
            verifiedRightHandAttachment=rigGripAttachmentOnHand<Ogre::OldNode>(attachmentOwner,right,nativeBones);
          }
          if(solved[1]) {
            // The authored tag point already includes the bone and item grip
            // offsets. Publish it after the tracked skeleton; a freshly created
            // item's scene node can still contain a temporary placement pose.
            const Ogre::Matrix4 desired=bodyWorld*socket->_getFullTransform();
            Ogre::Vector3 position,scale;Ogre::Quaternion rotation;desired.decomposition(position,scale,rotation);
            heldNode=held.node;heldItem=weapon->getHandle();savedHeldPosition=heldNode->getPosition();savedHeldScale=heldNode->getScale();savedHeldOrientation=heldNode->getOrientation();
            Ogre::Node* p=heldNode->getParent();heldNode->setPosition(p?p->convertWorldToLocalPosition(position):position);heldNode->setOrientation(p?p->convertWorldToLocalOrientation(rotation):rotation);
            // The scene's bulk transform/culling update may already have run.
            // Publish this moved rigid object's matrix and bounds explicitly.
            const Ogre::Matrix4 published=heldNode->_getFullTransformUpdated();
            held.entity->getWorldAabbUpdated();
            if(output.handsReady&2) {
              output.heldWeaponReady=1;
              if(note && input.frameId%600==0){const Ogre::Vector3 wrist=bodyWorld*right->_getDerivedPosition();const Ogre::Aabb box=held.entity->getWorldAabbUpdated();char message[320];sprintf_s(message,"Weapon socket: wrist-distance=%.4fm position=%.3f,%.3f,%.3f bounds-center=%.3f,%.3f,%.3f half=%.3f,%.3f,%.3f",(position-wrist).length()/units,position.x,position.y,position.z,box.mCenter.x,box.mCenter.y,box.mCenter.z,box.mHalfSize.x,box.mHalfSize.y,box.mHalfSize.z);note(message);}
              // The rigid item retains its native scale/inheritance. Publish its
              // actual matrix to gameplay instead of assuming the socket matrix
              // describes the geometry that was just submitted for rendering.
              published.decomposition(position,scale,rotation);
              pose(output.heldWeaponWorld,position+au->render->getSceneRelativeOrigin(),rotation);
              const Ogre::Aabb bounds=held.entity->getLocalAabb();
              Ogre::Vector3 a,b;weaponSegment(published,bounds.mCenter,bounds.mHalfSize,a,b);
              const Ogre::Vector3 shift=au->render->getSceneRelativeOrigin();a+=shift;b+=shift;
              output.meleeStart[0]=a.x;output.meleeStart[1]=a.y;output.meleeStart[2]=a.z;output.meleeEnd[0]=b.x;output.meleeEnd[1]=b.y;output.meleeEnd[2]=b.z;output.meleeShapeValid=1;
            }
          }
        }
    }
    if(rigGripEnabled()) {
      RigGripHand gripHands[2];
      for(unsigned side=0;side<2;++side) {
        Ogre::OldBone* wrist=bone(side?"Bip01 R Hand":"Bip01 L Hand");
        Ogre::OldBone* elbow=bone(side?"Bip01 R Forearm":"Bip01 L Forearm");
        if(!wrist || !elbow)continue;
        gripHands[side].valid=true;gripHands[side].bone=wrist->getHandle();
        gripHands[side].wrist=-boneInverseBindPosition(wrist);
        gripHands[side].distal=boneInverseBindPosition(elbow)-boneInverseBindPosition(wrist);
        gripHands[side].palm=boneInverseBind(wrist).Inverse()*-Ogre::Vector3::UNIT_Z;
        const float squeeze=(input.uiInteractionActive && (input.packHeldMask&(1u<<side)))?
            .69f:input.hands[side].squeeze;
        gripHands[side].amount=rigGripClosure(valid[side],squeeze,
            side==1 && verifiedRightHandAttachment,side==0 && output.supportGripReady);
      }
      registerRigGrip(input.frameId,body,gripHands);
      if(note && input.frameId%600==0) {
          char ownerName[96];
          if(attachmentOwner)inventoryName(ownerName,attachmentOwner->getName());else strcpy_s(ownerName,"<none>");
          char attachmentMessage[640];sprintf_s(attachmentMessage,"Native grip attachment: frame=%I64u weapon=%p right=%p cache-match=%u entity=%p node=%p node-match=%u separate-node=%u socket=%p owner=%p owner-handle=%u owner-name=\"%s\" owner-is-right=%u owner-under-right=%u",
              static_cast<unsigned __int64>(input.frameId),weapon,right,attachmentCacheMatch?1:0,held.entity,held.node,
              attachmentNodeMatch?1:0,attachmentSeparateNode?1:0,socket,attachmentOwner,
              attachmentOwner?attachmentOwner->getHandle():65535,ownerName,attachmentOwner && attachmentOwner==right?1:0,verifiedRightHandAttachment?1:0);note(attachmentMessage);
          char message[320];sprintf_s(message,"Native grip state: frame=%I64u verified-right-hand-attachment=%u controller-pose=%u,%u closure=%.3f,%.3f gameplay-hands=%u gameplay-weapon=%u",
              static_cast<unsigned __int64>(input.frameId),verifiedRightHandAttachment?1:0,valid[0]?1:0,valid[1]?1:0,
              gripHands[0].amount,gripHands[1].amount,output.handsReady,output.heldWeaponReady);note(message);
      }
    }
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
    resetRigGripFrame();
    rigFrame=0;resetRigVisibilityFrame(false);
    if(heldNode) {
        AttachmentGuard guard(false);std::map<ItemKey,Held>::const_iterator i=attachments.find(ItemKey(heldItem));
        if(i!=attachments.end() && i->second.node==heldNode) {heldNode->setPosition(savedHeldPosition);heldNode->setOrientation(savedHeldOrientation);heldNode->setScale(savedHeldScale);}heldNode=0;
    }
    for(size_t i=savedBones.size();i>0;--i) {BoneState& s=savedBones[i-1];s.bone->setPosition(s.position);s.bone->setOrientation(s.orientation);s.bone->setScale(s.scale);s.bone->setManuallyControlled(s.manual);}
    if(skeleton && !savedBones.empty())publishBones();
    savedBones.clear();for(size_t i=0;i<savedEntities.size();++i) setEntitySkip(savedEntities[i].entity,savedEntities[i].skip);savedEntities.clear();skeleton=0;
    if(savedCamera.camera) {
        Ogre::Camera* c=savedCamera.camera;c->setPosition(savedCamera.position);c->setOrientation(savedCamera.orientation);
        c->setCustomViewMatrix(savedCamera.customView,savedCamera.view);c->setCustomProjectionMatrix(savedCamera.customProjection,savedCamera.projection);
        if(savedCamera.aspect>0){c->setFOVy(savedCamera.fov);c->setAspectRatio(savedCamera.aspect);}
        savedCamera.camera=0;
    }
}
void stopRig() {InterlockedExchange(&attachmentsEnabled,0);endRig();stopRigGrip();stopRigMetadata();clearRigVisibility();anchored=false;anchorBodyIdentity.reset();settlingBodyIdentity.reset();postureAnchor.reset();snapTurn.reset();inventoriedBodies.clear();boneInventory=false;AttachmentGuard guard(true);attachments.clear();}
}
