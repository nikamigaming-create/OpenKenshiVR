// SPDX-License-Identifier: GPL-3.0-or-later
// Read metadata from valid native resources. Never import, serialize, deform or
// retain a borrowed mesh/pose object beyond its owning callback.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <set>
#include <kenshi/AppearanceManager.h>
#include <ogre/OgreEntity.h>
#include <ogre/OgreMesh.h>
#include <ogre/OgrePose.h>
#include <core/Functions.h>
#include "rig_metadata.hpp"
#include "rig_hand_geometry.hpp"
#include "rig_eye_geometry.hpp"
namespace okvr_game {
namespace {
void (*metadataLog)(const char*)=0;
volatile LONG enabled=0;
SRWLOCK metadataLock=SRWLOCK_INIT;
const Ogre::MeshPtr& (*entityMesh)(const Ogre::Entity*)=0;
size_t (*poseCount)(const Ogre::Mesh*)=0;
Ogre::Pose* (*indexedPose)(Ogre::Mesh*,unsigned short)=0;
const Ogre::String& (*poseName)(const Ogre::Pose*)=0;
unsigned short (*poseTarget)(const Ogre::Pose*)=0;
const Ogre::String& (*resourceName)(const Ogre::Resource*)=0;
bool (*resourceLoaded)(const Ogre::Resource*)=0;
Ogre::Entity* (*createMorphedOriginal)(const std::string&,Ogre::Entity*,GameData*,bool)=0;
// Only opaque identity values are retained. They are never dereferenced later.
std::set<uintptr_t> inventoriedMeshes;
struct BodyIdentity {
    OkvrObjectKey character;uintptr_t body;
    bool operator<(const BodyIdentity& other)const {
        if(character.type!=other.character.type)return character.type<other.character.type;
        if(character.container!=other.character.container)return character.container<other.character.container;
        if(character.containerSerial!=other.character.containerSerial)return character.containerSerial<other.character.containerSerial;
        if(character.index!=other.character.index)return character.index<other.character.index;
        if(character.serial!=other.character.serial)return character.serial<other.character.serial;
        return body<other.body;
    }
};
std::set<BodyIdentity> inventoriedBodies;
unsigned morphCalls=0;
bool meshLimitLogged=false,bodyLimitLogged=false,morphLimitLogged=false;
struct MetadataGuard {
    MetadataGuard(){AcquireSRWLockExclusive(&metadataLock);}
    ~MetadataGuard(){ReleaseSRWLockExclusive(&metadataLock);}
};
bool active(){return InterlockedCompareExchange(&enabled,0,0)!=0;}
void log(const char* value){try {if(metadataLog)metadataLog(value);}catch(...){InterlockedExchange(&enabled,0);}}
bool boundedName(char (&out)[96],const Ogre::String& name) {
    const size_t count=std::min(name.size(),size_t(95));
    for(size_t i=0;i<count;++i) {
        const unsigned char value=static_cast<unsigned char>(name[i]);
        out[i]=value<32 || value=='"' || value=='\\'?'?':char(value);
    }
    out[count]=0;return name.size()>count;
}
Ogre::Mesh* borrowedMesh(Ogre::Entity* entity) {
    if(!entity)return 0;
    const Ogre::MeshPtr& wrapper=entityMesh(entity);Ogre::Mesh* mesh=0;
    // Supported Steam 1.0.65 getBodyMeshForEditor calls the exported getMesh,
    // then unwraps its returned reference with mov rcx,[rax]. This confirms
    // the raw Mesh pointer at wrapper offset zero for this native ABI. Do not
    // read Entity/Mesh fields or use an incompatible inline object accessor.
    memcpy(&mesh,&wrapper,sizeof(mesh));return mesh;
}
uintptr_t inventoryEntity(Ogre::Entity* entity,const char* role,unsigned call) {
    Ogre::Mesh* mesh=borrowedMesh(entity);if(!mesh)return 0;
    const uintptr_t identity=reinterpret_cast<uintptr_t>(mesh);
    char name[96],message[512];const bool truncated=boundedName(name,resourceName(mesh));
    const bool loaded=resourceLoaded(mesh);
    sprintf_s(message,"Native mesh identity: role=%s call=%u entity=%p mesh=%p name=\"%s\" name-truncated=%u loaded=%u",role,call,entity,mesh,name,truncated?1:0,loaded?1:0);log(message);
    if(!loaded)return identity;
    bool inspect=false,limit=false;
    {
        MetadataGuard guard;
        if(!active())return identity;
        if(!inventoriedMeshes.count(identity)) {
            if(inventoriedMeshes.size()<64){inventoriedMeshes.insert(identity);inspect=true;}
            else if(!meshLimitLogged){meshLimitLogged=true;limit=true;}
        }
    }
    if(limit)log("Native mesh inventory: 64 mesh identities reached; further inventories skipped");
    if(!inspect)return identity;
    const size_t total=poseCount(mesh),printed=std::min(total,size_t(256));
    sprintf_s(message,"Native mesh inventory: role=%s call=%u mesh=%p poses=%Iu logged-poses=%Iu pose-truncated=%u animation-inventory=disabled name-limit=95",role,call,mesh,total,printed,total>printed?1:0);log(message);
    for(size_t i=0;i<printed && active();++i) {
        Ogre::Pose* current=indexedPose(mesh,static_cast<unsigned short>(i));
        if(!current){sprintf_s(message,"Native mesh pose: mesh=%p index=%Iu missing=1",mesh,i);log(message);continue;}
        const bool shortName=boundedName(name,poseName(current));
        sprintf_s(message,"Native mesh pose: mesh=%p index=%Iu target=%u name=\"%s\" name-truncated=%u",mesh,i,unsigned(poseTarget(current)),name,shortName?1:0);log(message);
    }
    return identity;
}
void diagnosticFailed() {
    if(InterlockedExchange(&enabled,0))log("Native mesh inventory failed; diagnostics disabled and native behavior preserved");
}
// Public SDK static method, exposed without changing the engine class layout.
struct MetadataAppearanceManager : AppearanceManager {using AppearanceManager::createMorphedMesh;};
Ogre::Entity* createMorphedObserved(const std::string& name,Ogre::Entity* source,GameData* appearance,bool shaved) {
    RigEyeSource eyeSource;captureRigEyeSource(source,eyeSource);
    unsigned call=0;uintptr_t sourceMesh=0;
    if(active()) {
        bool limit=false;
        {MetadataGuard guard;if(active() && morphCalls<64)call=++morphCalls;else if(active() && !morphLimitLogged){morphLimitLogged=true;limit=true;}}
        if(limit)log("Native mesh lineage: 64 morph calls reached; further observations skipped");
        if(call)try {sourceMesh=inventoryEntity(source,"source-before-morph",call);}catch(...){diagnosticFailed();}
    }
    // Observe an existing native call exactly once; never invoke the factory
    // to manufacture a source resource or suppress native exceptions.
    Ogre::Entity* result=createMorphedOriginal(name,source,appearance,shaved);
    retainRigEyeLandmark(eyeSource,result);
    if(call && active())try {
        const uintptr_t finalMesh=inventoryEntity(result,"final-after-morph",call);
        char message[384];sprintf_s(message,"Native mesh lineage: call=%u source-entity=%p source-mesh=0x%I64x final-entity=%p final-mesh=0x%I64x source-metadata-before-native-morph=1",call,source,static_cast<unsigned __int64>(sourceMesh),result,static_cast<unsigned __int64>(finalMesh));log(message);
    }catch(...){diagnosticFailed();}
    return result;
}
bool resolveExports() {
    HMODULE module=GetModuleHandleW(L"OgreMain_x64.dll");if(!module)return false;
    entityMesh=reinterpret_cast<const Ogre::MeshPtr& (*)(const Ogre::Entity*)>(GetProcAddress(module,"?getMesh@Entity@Ogre@@QEBAAEBV?$SharedPtr@VMesh@Ogre@@@2@XZ"));
    poseCount=reinterpret_cast<size_t (*)(const Ogre::Mesh*)>(GetProcAddress(module,"?getPoseCount@Mesh@Ogre@@QEBA_KXZ"));
    indexedPose=reinterpret_cast<Ogre::Pose* (*)(Ogre::Mesh*,unsigned short)>(GetProcAddress(module,"?getPose@Mesh@Ogre@@QEAAPEAVPose@2@G@Z"));
    poseName=reinterpret_cast<const Ogre::String& (*)(const Ogre::Pose*)>(GetProcAddress(module,"?getName@Pose@Ogre@@QEBAAEBV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@XZ"));
    poseTarget=reinterpret_cast<unsigned short (*)(const Ogre::Pose*)>(GetProcAddress(module,"?getTarget@Pose@Ogre@@QEBAGXZ"));
    resourceName=reinterpret_cast<const Ogre::String& (*)(const Ogre::Resource*)>(GetProcAddress(module,"?getName@Resource@Ogre@@UEBAAEBV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@XZ"));
    resourceLoaded=reinterpret_cast<bool (*)(const Ogre::Resource*)>(GetProcAddress(module,"?isLoaded@Resource@Ogre@@UEBA_NXZ"));
    return entityMesh && poseCount && indexedPose && poseName && poseTarget && resourceName && resourceLoaded;
}
}
void initializeRigMetadata(void (*logger)(const char*)) {
    stopRigMetadata();metadataLog=logger;
    initializeRigHandGeometry(logger);
    const bool eyeReady=initializeRigEyeGeometry(logger);
    char flag[8]={};const DWORD length=GetEnvironmentVariableA("OKVR_RIG_BONE_INVENTORY",flag,sizeof(flag));
    const bool diagnostics=length==1 && flag[0]=='1';
    if(!diagnostics && !eyeReady)return;
    try {
        if(!resolveExports()){log("Native mesh inventory disabled: required public OGRE exports unavailable");return;}
        if(!createMorphedOriginal && KenshiLib::AddHook(KenshiLib::GetRealAddress(&MetadataAppearanceManager::createMorphedMesh),createMorphedObserved,&createMorphedOriginal)!=KenshiLib::SUCCESS){log("Native mesh inventory disabled: native morph observation hook unavailable");return;}
        if(diagnostics){InterlockedExchange(&enabled,1);log("Native mesh metadata enabled: original source before morph and final body; no geometry changes");}
    }catch(...){diagnosticFailed();}
}
void inventoryRigMetadata(uint64_t frame,const OkvrObjectKey& character,Ogre::Entity* body) {
    registerRigHandGeometry(frame,character,body);
    if(!active() || !body)return;
    try {
        const BodyIdentity identity={character,reinterpret_cast<uintptr_t>(body)};
        bool inspect=false,limit=false;
        {MetadataGuard guard;if(!active())return;if(!inventoriedBodies.count(identity)){if(inventoriedBodies.size()<64){inventoriedBodies.insert(identity);inspect=true;}else if(!bodyLimitLogged){bodyLimitLogged=true;limit=true;}}}
        if(limit)log("Native mesh body join: 64 character/body identities reached; further observations skipped");
        if(!inspect)return;
        const uintptr_t mesh=inventoryEntity(body,"selected-final-body",0);
        char message[384];sprintf_s(message,"Native mesh body join: frame=%I64u character=%u,%u,%u,%u,%u body=%p mesh=0x%I64x; final-pose-count-does-not-describe-source",static_cast<unsigned __int64>(frame),character.type,character.container,character.containerSerial,character.index,character.serial,body,static_cast<unsigned __int64>(mesh));log(message);
    }catch(...){diagnosticFailed();}
}
void stopRigMetadata() {
    stopRigEyeGeometry();
    stopRigHandGeometry();
    InterlockedExchange(&enabled,0);MetadataGuard guard;
    inventoriedMeshes.clear();inventoriedBodies.clear();morphCalls=0;
    meshLimitLogged=bodyLimitLogged=morphLimitLogged=false;
}
}
