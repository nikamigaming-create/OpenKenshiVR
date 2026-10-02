// SPDX-License-Identifier: GPL-3.0-or-later
// Keep the owned mesh, native skin weights, materials and animation. Only the
// selected character's eye-view index list is filtered; shadow and other-camera
// draws always receive the engine's complete, unchanged render operation.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <float.h>
#include <algorithm>
#include <cstdio>
#include <map>
#include <stdexcept>
#include <ogre/OgreEntity.h>
#include <ogre/OgreSubEntity.h>
#include <ogre/OgreSubMesh.h>
#include <ogre/OgreMesh.h>
#include <ogre/OgrePass.h>
#include <ogre/OgreHardwareBufferManager.h>
#include "rig_visibility.hpp"
#include "rig_visibility_math.hpp"
namespace okvr_game {
namespace {
void (*note)(const char*)=0;
Ogre::HardwareIndexBuffer::IndexType (*indexType)(const Ogre::HardwareIndexBuffer*)=0;
size_t (*indexCount)(const Ogre::HardwareIndexBuffer*)=0;
struct Source {Ogre::MeshPtr mesh;std::vector<unsigned short> visibleBones;};
struct Filter {
    Ogre::MeshPtr mesh;
    Ogre::HardwareIndexBufferSharedPtr original;
    Ogre::IndexData* indices;
    bool valid;
    Filter():indices(0),valid(false){}
    ~Filter(){delete indices;}
};
struct Key {
    Ogre::SubMesh* mesh;Ogre::HardwareIndexBuffer* buffer;
    size_t start,count,vertexStart,vertices;
    bool operator<(const Key& b)const {
        if(mesh!=b.mesh)return std::less<Ogre::SubMesh*>()(mesh,b.mesh);
        if(buffer!=b.buffer)return std::less<Ogre::HardwareIndexBuffer*>()(buffer,b.buffer);
        if(start!=b.start)return start<b.start;if(count!=b.count)return count<b.count;
        if(vertexStart!=b.vertexStart)return vertexStart<b.vertexStart;return vertices<b.vertices;
    }
};
std::map<Ogre::SubEntity*,Source> sources;
std::map<Key,Filter*> filters;
std::vector<Ogre::SubEntity*> drawStack;
Ogre::SubEntity* current=0;
bool enabled=false;

void buildFilter(const Source& source,Ogre::SubMesh* mesh,const Ogre::RenderOperation& operation,Filter& result) {
    const Ogre::IndexData& original=*operation.indexData;
    const size_t vertices=operation.vertexData->vertexCount;
    const size_t firstVertex=operation.vertexData->vertexStart;
    if(!vertices || vertices>1000000 || firstVertex>1000000 || original.indexCount%3 ||
       original.indexCount>6000000 || original.indexStart>indexCount(original.indexBuffer.getPointer()) ||
       original.indexCount>indexCount(original.indexBuffer.getPointer())-original.indexStart)
        throw std::runtime_error("Unsupported native vertex/index range");
    std::vector<float> visible(firstVertex+vertices,0),total(firstVertex+vertices,0);
    // Both container accessors are engine exports. The shared-geometry flag is
    // the public SubMesh field, verified against this build's render operation.
    Ogre::SubMesh::BoneAssignmentIterator assignments=mesh->useSharedVertices?
        source.mesh->getBoneAssignmentIterator():mesh->getBoneAssignmentIterator();
    size_t assignmentCount=0;
    while(assignments.hasMoreElements()) {
        const Ogre::VertexBoneAssignment a=assignments.getNext();
        if(++assignmentCount>visible.size()*16 || a.vertexIndex>=visible.size() || !_finite(a.weight) || a.weight<0)
            throw std::runtime_error("Unsupported native bone assignments");
        total[a.vertexIndex]+=a.weight;
        if(std::find(source.visibleBones.begin(),source.visibleBones.end(),a.boneIndex)!=source.visibleBones.end())visible[a.vertexIndex]+=a.weight;
    }
    if(!assignmentCount)throw std::runtime_error("Native mesh has no retained bone assignments");
    std::vector<unsigned> indices(original.indexCount);
    const Ogre::HardwareIndexBuffer::IndexType type=indexType(original.indexBuffer.getPointer());
    if(type==Ogre::HardwareIndexBuffer::IT_16BIT) {
        std::vector<unsigned short> packed(original.indexCount);
        original.indexBuffer->readData(original.indexStart*2,packed.size()*2,&packed[0]);
        std::copy(packed.begin(),packed.end(),indices.begin());
    } else if(type==Ogre::HardwareIndexBuffer::IT_32BIT) {
        original.indexBuffer->readData(original.indexStart*4,indices.size()*4,&indices[0]);
    } else throw std::runtime_error("Unsupported native index format");
    std::vector<unsigned> kept;kept.reserve(indices.size());
    for(size_t i=0;i<indices.size();i+=3) {
        bool visibleTriangle=true;
        for(unsigned j=0;j<3;++j) {
            const size_t vertex=firstVertex+indices[i+j];
            if(vertex>=visible.size() || total[vertex]<=0)throw std::runtime_error("Native index has no skin assignment");
            // Exclude head-blended corners without cutting the shoulder,
            // torso or pelvis bridges out of the owned body/clothing mesh.
            if(!eyeSkinCornerVisible(visible[vertex],total[vertex]))visibleTriangle=false;
        }
        if(visibleTriangle)kept.insert(kept.end(),indices.begin()+i,indices.begin()+i+3);
    }
    result.mesh=source.mesh;result.original=original.indexBuffer;
    result.indices=new Ogre::IndexData();result.indices->indexStart=0;result.indices->indexCount=kept.size();
    if(!kept.empty()) {
        result.indices->indexBuffer=Ogre::HardwareBufferManager::getSingleton().createIndexBuffer(
            Ogre::HardwareIndexBuffer::IT_32BIT,kept.size(),Ogre::HardwareBuffer::HBU_STATIC_WRITE_ONLY,false);
        result.indices->indexBuffer->writeData(0,kept.size()*4,&kept[0],true);
    }
    result.valid=true;
    if(note) {char message[320];sprintf_s(message,"Rig eye mesh: %s triangles=%u/%u; full native shadow indices retained",source.mesh->getName().c_str(),unsigned(kept.size()/3),unsigned(indices.size()/3));note(message);}
}
}
bool initializeRigVisibility(void (*logger)(const char*)) {
    note=logger;HMODULE module=GetModuleHandleW(L"OgreMain_x64.dll");if(!module)return false;
    // These SDK methods are inline with build-sensitive private offsets.
    indexType=reinterpret_cast<Ogre::HardwareIndexBuffer::IndexType (*)(const Ogre::HardwareIndexBuffer*)>(GetProcAddress(module,"?getType@HardwareIndexBuffer@Ogre@@QEBA?AW4IndexType@12@XZ"));
    indexCount=reinterpret_cast<size_t (*)(const Ogre::HardwareIndexBuffer*)>(GetProcAddress(module,"?getNumIndexes@HardwareIndexBuffer@Ogre@@QEBA_KXZ"));
    return indexType && indexCount;
}
void clearRigVisibility() {
    sources.clear();current=0;drawStack.clear();
    for(std::map<Key,Filter*>::iterator i=filters.begin();i!=filters.end();++i)delete i->second;
    filters.clear();
}
void resetRigVisibilityFrame(bool active) {sources.clear();current=0;drawStack.clear();enabled=active;}
void addRigVisibility(Ogre::Entity* entity,const std::vector<unsigned short>& visibleBones) {
    if(!enabled)return;
    Source source;source.mesh=entity->getMesh();source.visibleBones=visibleBones;
    for(size_t i=0;i<entity->getNumSubEntities();++i)sources[entity->getSubEntity(i)]=source;
}
unsigned beginRigVisibility(Ogre::Renderable* renderable,const Ogre::Pass* pass,bool eyeView) {
    drawStack.push_back(current);current=0;
    if(!enabled || !eyeView || !pass || pass->getVertexProgramName().find("Shadow")!=std::string::npos)return 0;
    // Compare actual native SubEntity pointers before any downcast/dereference.
    for(std::map<Ogre::SubEntity*,Source>::iterator i=sources.begin();i!=sources.end();++i)if(i->first==renderable) {
        current=i->first;
        const std::string pixel=pass->getFragmentProgramName();
        return pixel=="Hair_FP" || pixel=="Hair_FP_HLSL"?1:0;
    }
    return 0;
}
void endRigVisibility(unsigned) {
    current=drawStack.empty()?0:drawStack.back();if(!drawStack.empty())drawStack.pop_back();
}
void filterRigOperation(Ogre::SubEntity* entity,Ogre::RenderOperation& operation) {
    if(entity!=current || !operation.useIndexes || !operation.indexData || !operation.vertexData ||
       operation.operationType!=Ogre::RenderOperation::OT_TRIANGLE_LIST || operation.indexData->indexBuffer.isNull() || !operation.indexData->indexCount)return;
    Ogre::SubMesh* mesh=entity->getSubMesh();
    Key key={mesh,operation.indexData->indexBuffer.getPointer(),operation.indexData->indexStart,operation.indexData->indexCount,
             operation.vertexData->vertexStart,operation.vertexData->vertexCount};
    std::map<Key,Filter*>::iterator found=filters.find(key);
    if(found==filters.end()) {
        // Bounded cache. Retained mesh/buffer references prevent address reuse.
        if(filters.size()>=128)return;
        Filter* filtered=new Filter();
        filtered->mesh=sources.find(entity)->second.mesh;filtered->original=operation.indexData->indexBuffer;
        filters[key]=filtered;found=filters.find(key);
        try {buildFilter(sources.find(entity)->second,mesh,operation,*filtered);}
        catch(const std::exception& e){if(note){char message[320];sprintf_s(message,"Rig eye mesh unavailable: %.240s",e.what());note(message);}}
        catch(...){if(note)note("Rig eye mesh unavailable: native buffer access failed");}
    }
    Filter& filtered=*found->second;
    if(!filtered.valid)return; // Preserve native rendering on unsupported data.
    if(!filtered.indices->indexCount) {
        // OGRE still dereferences the buffer for a zero-index operation.
        // Retain the original buffer while drawing zero triangles.
        operation.indexData=filtered.indices;filtered.indices->indexBuffer=filtered.original;
    } else operation.indexData=filtered.indices;
}
}
