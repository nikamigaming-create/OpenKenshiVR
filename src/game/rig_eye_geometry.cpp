// SPDX-License-Identifier: GPL-3.0-or-later
// Bind the camera landmark to the native source eyelid region after the game's
// own appearance morph. No mesh, skin weight, pose, or animation is changed.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <map>
#include <string>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <ogre/OgreEntity.h>
#include <ogre/OgreMesh.h>
#include <ogre/OgreSubMesh.h>
#include <ogre/OgrePose.h>
#include <ogre/OgreOldSkeletonInstance.h>
#include <ogre/OgreOldBone.h>
#include "rig_eye_geometry.hpp"
#include "rig_hand_geometry.hpp"
#include "rig_hand_geometry_math.hpp"
#include "rig_math.hpp"
namespace okvr_game {
namespace {
void (*note)(const char*)=0;
volatile LONG enabled=0;
SRWLOCK cacheLock=SRWLOCK_INIT;
struct Guard {Guard(){AcquireSRWLockExclusive(&cacheLock);}~Guard(){ReleaseSRWLockExclusive(&cacheLock);}};
const Ogre::MeshPtr& (*entityMesh)(const Ogre::Entity*)=0;
Ogre::OldSkeletonInstance* (*entitySkeleton)(const Ogre::Entity*)=0;
size_t (*poseCount)(const Ogre::Mesh*)=0;
Ogre::Pose* (*indexedPose)(Ogre::Mesh*,unsigned short)=0;
const Ogre::String& (*poseName)(const Ogre::Pose*)=0;
unsigned short (*poseTarget)(const Ogre::Pose*)=0;
const Ogre::Pose::VertexOffsetMap& (*poseOffsets)(const Ogre::Pose*)=0;
Ogre::VertexData* (*trackVertices)(Ogre::Mesh*,unsigned short)=0;
const Ogre::String& (*resourceName)(const Ogre::Resource*)=0;
struct Landmark {
    uintptr_t mesh;std::string name;Ogre::Vector3 point;ULONGLONG seen;
    RigEyeSource source;ULONGLONG generation;bool attempted,measured;
    Landmark():mesh(0),point(Ogre::Vector3::ZERO),seen(0),generation(0),attempted(false),measured(false){}
};
// These keys are opaque identities, never dereferenced later. Every observed
// factory result erases/replaces its record, and each consumer also verifies
// the live mesh pointer and resource name before accepting the copied point.
std::map<Ogre::Entity*,Landmark> landmarks;
Ogre::Entity* selectedBody=0;
ULONGLONG nextGeneration=0;
bool active(){return InterlockedCompareExchange(&enabled,0,0)!=0;}
void log(const char* message){try {if(note)note(message);}catch(...){InterlockedExchange(&enabled,0);}}
Ogre::Mesh* meshOf(Ogre::Entity* body) {
    if(!body)return 0;
    const Ogre::MeshPtr& wrapper=entityMesh(body);Ogre::Mesh* mesh=0;memcpy(&mesh,&wrapper,sizeof(mesh));return mesh;
}
bool resolve() {
    HMODULE module=GetModuleHandleW(L"OgreMain_x64.dll");if(!module)return false;
#define EYE_EXPORT(name,type,symbol) name=reinterpret_cast<type>(GetProcAddress(module,symbol));if(!name)return false
    EYE_EXPORT(entityMesh,const Ogre::MeshPtr& (*)(const Ogre::Entity*),"?getMesh@Entity@Ogre@@QEBAAEBV?$SharedPtr@VMesh@Ogre@@@2@XZ");
    EYE_EXPORT(entitySkeleton,Ogre::OldSkeletonInstance* (*)(const Ogre::Entity*),"?getSkeleton@Entity@Ogre@@QEBAPEAVOldSkeletonInstance@2@XZ");
    EYE_EXPORT(poseCount,size_t (*)(const Ogre::Mesh*),"?getPoseCount@Mesh@Ogre@@QEBA_KXZ");
    EYE_EXPORT(indexedPose,Ogre::Pose* (*)(Ogre::Mesh*,unsigned short),"?getPose@Mesh@Ogre@@QEAAPEAVPose@2@G@Z");
    EYE_EXPORT(poseName,const Ogre::String& (*)(const Ogre::Pose*),"?getName@Pose@Ogre@@QEBAAEBV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@XZ");
    EYE_EXPORT(poseTarget,unsigned short (*)(const Ogre::Pose*),"?getTarget@Pose@Ogre@@QEBAGXZ");
    EYE_EXPORT(poseOffsets,const Ogre::Pose::VertexOffsetMap& (*)(const Ogre::Pose*),"?getVertexOffsets@Pose@Ogre@@QEBAAEBV?$map@_KVVector3@Ogre@@U?$less@_K@std@@V?$STLAllocator@U?$pair@$$CB_KVVector3@Ogre@@@std@@V?$CategorisedAllocPolicy@$0A@@Ogre@@@2@@std@@XZ");
    EYE_EXPORT(trackVertices,Ogre::VertexData* (*)(Ogre::Mesh*,unsigned short),"?getVertexDataByTrackHandle@Mesh@Ogre@@QEAAPEAVVertexData@2@G@Z");
    EYE_EXPORT(resourceName,const Ogre::String& (*)(const Ogre::Resource*),"?getName@Resource@Ogre@@UEBAAEBV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@XZ");
#undef EYE_EXPORT
    return true;
}
}
bool initializeRigEyeGeometry(void (*logger)(const char*)) {
    stopRigEyeGeometry();note=logger;
    if(!resolve()){log("Native eye landmark unavailable: required public exports absent");return false;}
    InterlockedExchange(&enabled,1);return true;
}
void captureRigEyeSource(Ogre::Entity* source,RigEyeSource& result) {
    if(!active())return;
    try {
        Ogre::Mesh* mesh=meshOf(source);if(!mesh)return;
        const size_t count=poseCount(mesh);if(count>256)return;
        for(size_t i=0;i<count;++i) {
            Ogre::Pose* pose=indexedPose(mesh,static_cast<unsigned short>(i));
            // The observed authored narrow-eyes region is eyelid geometry,
            // unlike broad eye-height/size morphs which include brows/nose.
            if(!pose || poseName(pose)!="narrow_eyes")continue;
            RigEyeSource candidate;candidate.track=poseTarget(pose);
            if(candidate.track>source->getNumSubEntities())return;
            Ogre::VertexData* data=trackVertices(mesh,candidate.track);if(!data)return;
            candidate.first=data->vertexStart;candidate.count=data->vertexCount;
            if(!candidate.count || candidate.count>100000 || candidate.first>100000)return;
            const Ogre::Pose::VertexOffsetMap& offsets=poseOffsets(pose);
            if(offsets.size()<12 || offsets.size()>4096)return;
            for(Ogre::Pose::VertexOffsetMap::const_iterator v=offsets.begin();v!=offsets.end();++v) {
                if(v->first<candidate.first || v->first-candidate.first>=candidate.count)return;
                candidate.vertices.push_back(v->first);
            }
            result=candidate;return;
        }
    }catch(...){log("Native eye source unavailable: pose membership observation failed");}
}
static bool measureRigEyeLandmark(const RigEyeSource& source,Ogre::Entity* finalBody,Ogre::Vector3& result) {
    try {
        Ogre::Mesh* mesh=meshOf(finalBody);Ogre::OldSkeletonInstance* skeleton=entitySkeleton(finalBody);
        if(!mesh || !skeleton || !skeleton->hasBone("Bip01 Head"))return false;
        Ogre::OldBone* head=skeleton->getBone("Bip01 Head");
        std::vector<HandGeometryPoint> copied;size_t first=0;
        if(!copyRigBindPositions(finalBody,source.track,copied,first) || first!=source.first || copied.size()!=source.count)
            throw std::runtime_error("final bind positions unavailable or source topology changed");
        std::vector<Ogre::Vector3> points(copied.size());
        for(size_t i=0;i<copied.size();++i)points[i]=Ogre::Vector3(copied[i].xyz[0],copied[i].xyz[1],copied[i].xyz[2]);
        std::vector<size_t> indices;std::map<size_t,float> weights;
        for(size_t i=0;i<source.vertices.size();++i) {
            const size_t index=source.vertices[i];if(index<first || index-first>=points.size())return false;
            indices.push_back(index-first);weights[index]=0;
        }
        if(source.track>mesh->getNumSubMeshes())return false;
        Ogre::SubMesh::BoneAssignmentIterator assignments=source.track?
            mesh->getSubMesh(source.track-1)->getBoneAssignmentIterator():mesh->getBoneAssignmentIterator();
        size_t seen=0;
        while(assignments.hasMoreElements()) {
            const Ogre::VertexBoneAssignment a=assignments.getNext();
            if(++seen>source.count*16)throw std::runtime_error("final skin assignments exceed bounds");
            std::map<size_t,float>::iterator at=weights.find(a.vertexIndex);if(at==weights.end())continue;
            if(!handGeometryFinite(a.weight) || a.weight<0 || (a.weight>0 && a.boneIndex!=head->getHandle()))
                throw std::runtime_error("eye region is not rigidly bound to native Head");
            at->second+=a.weight;
        }
        for(std::map<size_t,float>::const_iterator i=weights.begin();i!=weights.end();++i)
            if(!(i->second>=.999f && i->second<=1.001f))throw std::runtime_error("eye region has incomplete native Head weights");
        Ogre::Vector3 point;
        if(!nativeEyeRegion(points,indices,point))throw std::runtime_error("authored eye region has invalid final bounds");
        char message[320];sprintf_s(message,"Native eye landmark: body=%p mesh=%p source=narrow_eyes vertices=%Iu final-bind=%.6f,%.6f,%.6f rigid-head=1 source-vertex-count-match=1",
            finalBody,mesh,indices.size(),point.x,point.y,point.z);log(message);
        result=point;return true;
    }catch(const std::exception& e) {
        char message[320];sprintf_s(message,"Native eye landmark unavailable: %.230s",e.what());log(message);
    }catch(...){log("Native eye landmark unavailable: final native geometry observation failed");}
    return false;
}
void retainRigEyeLandmark(const RigEyeSource& source,Ogre::Entity* finalBody) {
    if(!active() || !finalBody)return;
    {Guard guard;landmarks.erase(finalBody);}
    if(source.vertices.empty())return;
    try {
        Ogre::Mesh* mesh=meshOf(finalBody);if(!mesh)return;
        Landmark value;value.mesh=reinterpret_cast<uintptr_t>(mesh);value.name=resourceName(mesh);
        value.seen=GetTickCount64();value.source=source;
        // The factory may run on a loader thread. Retain only owning values
        // here: even a D3D11 shadow buffer can require a Map on readData.
        Guard guard;
        value.generation=++nextGeneration;
        if(landmarks.size()>=512) {
            std::map<Ogre::Entity*,Landmark>::iterator oldest=landmarks.end();
            for(std::map<Ogre::Entity*,Landmark>::iterator i=landmarks.begin();i!=landmarks.end();++i)
                if(i->first!=selectedBody && (oldest==landmarks.end() || i->second.seen<oldest->second.seen))oldest=i;
            if(oldest!=landmarks.end())landmarks.erase(oldest);
        }
        landmarks[finalBody]=value;
    }catch(...){log("Native eye landmark unavailable: could not retain source membership");}
}
bool rigEyeBindLandmark(Ogre::Entity* body,Ogre::Vector3& modelPosition) {
    if(!active() || !body)return false;
    try {
        Ogre::Mesh* mesh=meshOf(body);if(!mesh)return false;
        const std::string name=resourceName(mesh);
        RigEyeSource source;ULONGLONG generation=0;
        {
            Guard guard;selectedBody=body;
            std::map<Ogre::Entity*,Landmark>::iterator found=landmarks.find(body);
            if(found==landmarks.end() || found->second.mesh!=reinterpret_cast<uintptr_t>(mesh) || found->second.name!=name)return false;
            Landmark& value=found->second;value.seen=GetTickCount64();
            if(value.measured){modelPosition=value.point;return true;}
            if(value.attempted)return false;
            value.attempted=true;generation=value.generation;source=value.source;value.source=RigEyeSource();
        }
        // beginRig calls this after the selected native body animation update
        // on the render path. Readback is attempted once, never every frame.
        Ogre::Vector3 point;if(!measureRigEyeLandmark(source,body,point))return false;
        Guard guard;
        std::map<Ogre::Entity*,Landmark>::iterator found=landmarks.find(body);
        if(found==landmarks.end() || found->second.generation!=generation || found->second.mesh!=reinterpret_cast<uintptr_t>(mesh) || found->second.name!=name)return false;
        found->second.point=point;found->second.measured=true;modelPosition=point;return true;
    }catch(...){return false;}
}
void stopRigEyeGeometry() {
    InterlockedExchange(&enabled,0);Guard guard;landmarks.clear();selectedBody=0;
}
}
