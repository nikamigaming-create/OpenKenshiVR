// SPDX-License-Identifier: GPL-3.0-or-later
// Candidate closure of the native hand mesh. Original resources are never
// written: one selected body's draw receives owned vertex-stream substitutes.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <ogre/OgreEntity.h>
#include <ogre/OgreSubEntity.h>
#include <ogre/OgreSubMesh.h>
#include <ogre/OgreMesh.h>
#include <ogre/OgreHardwareBufferManager.h>
#include "rig_grip.hpp"
#include "rig_grip_math.hpp"
#include "rig_hand_geometry.hpp"
namespace okvr_game {
namespace {
void (*note)(const char*)=0;
bool enabled=false;
unsigned short (*elementSource)(const Ogre::VertexElement*)=0;
size_t (*elementOffset)(const Ogre::VertexElement*)=0;
Ogre::VertexElementType (*elementType)(const Ogre::VertexElement*)=0;
size_t (*indexCount)(const Ogre::HardwareIndexBuffer*)=0;
Ogre::HardwareIndexBuffer::IndexType (*indexType)(const Ogre::HardwareIndexBuffer*)=0;
struct Part {Ogre::SubEntity* entity;unsigned short track;};
struct Context {
    uint64_t frame;Ogre::Entity* body;Ogre::MeshPtr mesh;RigGripHand hands[2];std::vector<Part> parts;
    Context():frame(0),body(0){}
} context;
struct Element {unsigned short source;size_t offset;bool position,normal;};
struct Stream {size_t stride;std::vector<unsigned char> original;Ogre::HardwareVertexBufferSharedPtr source,owned;};
struct Copy {
    Ogre::MeshPtr mesh;Ogre::VertexData* source;Ogre::VertexData* owned;
    Ogre::HardwareIndexBufferSharedPtr indices;size_t indexStart,indexSize;
    std::map<unsigned short,Stream> streams;std::vector<Element> elements;
    RigGripAnatomy anatomy[2];std::vector<HandGeometryPoint> positions;
    float applied[2];bool valid;uint64_t frame;
    Copy():source(0),owned(0),indexStart(0),indexSize(0),valid(false),frame(0){applied[0]=applied[1]=-1;}
    ~Copy(){delete owned;}
};
struct Key {
    Ogre::Entity* body;Ogre::Mesh* mesh;Ogre::SubEntity* part;Ogre::VertexData* data;
    bool operator<(const Key& b)const {
        if(body!=b.body)return std::less<Ogre::Entity*>()(body,b.body);
        if(mesh!=b.mesh)return std::less<Ogre::Mesh*>()(mesh,b.mesh);
        if(part!=b.part)return std::less<Ogre::SubEntity*>()(part,b.part);
        return std::less<Ogre::VertexData*>()(data,b.data);
    }
};
std::map<Key,Copy*> copies;
Ogre::Entity* cachedBody=0;Ogre::Mesh* cachedMesh=0;
void clearCopies(){for(std::map<Key,Copy*>::iterator i=copies.begin();i!=copies.end();++i)delete i->second;copies.clear();cachedBody=0;cachedMesh=0;}
size_t retainedBytes(){size_t bytes=0;for(std::map<Key,Copy*>::const_iterator i=copies.begin();i!=copies.end();++i)for(std::map<unsigned short,Stream>::const_iterator s=i->second->streams.begin();s!=i->second->streams.end();++s)bytes+=s->second.original.size();return bytes;}
void discard(Copy& copy){copy.valid=false;delete copy.owned;copy.owned=0;copy.streams.clear();copy.positions.clear();copy.elements.clear();copy.anatomy[0]=RigGripAnatomy();copy.anatomy[1]=RigGripAnatomy();}
void log(const char* message){if(note)note(message);}
template<class T> T* pointer(const Ogre::SharedPtr<T>& value){T* p=0;memcpy(&p,&value,sizeof(p));return p;}
bool resolve() {
    HMODULE module=GetModuleHandleW(L"OgreMain_x64.dll");if(!module)return false;
#define GRIP_EXPORT(name,type,symbol) name=reinterpret_cast<type>(GetProcAddress(module,symbol));if(!name)return false
    GRIP_EXPORT(elementSource,unsigned short (*)(const Ogre::VertexElement*),"?getSource@VertexElement@Ogre@@QEBAGXZ");
    GRIP_EXPORT(elementOffset,size_t (*)(const Ogre::VertexElement*),"?getOffset@VertexElement@Ogre@@QEBA_KXZ");
    GRIP_EXPORT(elementType,Ogre::VertexElementType (*)(const Ogre::VertexElement*),"?getType@VertexElement@Ogre@@QEBA?AW4VertexElementType@2@XZ");
    GRIP_EXPORT(indexCount,size_t (*)(const Ogre::HardwareIndexBuffer*),"?getNumIndexes@HardwareIndexBuffer@Ogre@@QEBA_KXZ");
    GRIP_EXPORT(indexType,Ogre::HardwareIndexBuffer::IndexType (*)(const Ogre::HardwareIndexBuffer*),"?getType@HardwareIndexBuffer@Ogre@@QEBA?AW4IndexType@12@XZ");
#undef GRIP_EXPORT
    return true;
}
void build(const Part& part,const Ogre::RenderOperation& operation,Copy& copy) {
    Ogre::SubMesh* submesh=part.entity->getSubMesh();Ogre::Mesh* mesh=pointer(context.mesh);
    Ogre::VertexData* data=operation.vertexData;
    if(!operation.useIndexes || operation.operationType!=Ogre::RenderOperation::OT_TRIANGLE_LIST || !data || !operation.indexData
       || operation.indexData->indexBuffer.isNull() || !operation.indexData->indexCount || data->vertexStart || !data->vertexCount || data->vertexCount>100000
       || mesh->getVertexDataByTrackHandle(part.track)!=data)throw std::runtime_error("not exact final bind triangle data");
    size_t first=0;if(!copyRigBindPositions(context.body,part.track,copy.positions,first) || first || copy.positions.size()!=data->vertexCount)throw std::runtime_error("final bind positions unavailable");
    Ogre::HardwareIndexBuffer* ib=pointer(operation.indexData->indexBuffer);
    const size_t start=operation.indexData->indexStart,count=operation.indexData->indexCount,available=indexCount(ib);
    if(count>600000 || count%3 || start>available || count>available-start)throw std::runtime_error("index range unsupported");
    std::vector<unsigned> indices(count);
    if(indexType(ib)==Ogre::HardwareIndexBuffer::IT_16BIT) {
        if(start>size_t(-1)/2)throw std::runtime_error("index offset overflow");std::vector<unsigned short> packed(count);ib->readData(start*2,count*2,&packed[0]);std::copy(packed.begin(),packed.end(),indices.begin());
    } else if(indexType(ib)==Ogre::HardwareIndexBuffer::IT_32BIT) {
        if(start>size_t(-1)/4)throw std::runtime_error("index offset overflow");ib->readData(start*4,count*4,&indices[0]);
    } else throw std::runtime_error("index encoding unsupported");
    std::vector<HandGeometryWeight> weights(data->vertexCount);
    Ogre::SubMesh::BoneAssignmentIterator assignments=submesh->useSharedVertices?mesh->getBoneAssignmentIterator():submesh->getBoneAssignmentIterator();
    size_t assigned=0;
    while(assignments.hasMoreElements()) {
        const Ogre::VertexBoneAssignment a=assignments.getNext();if(++assigned>data->vertexCount*16 || a.vertexIndex>=weights.size())throw std::runtime_error("skin assignment range unsupported");
        int side=-1;for(unsigned hand=0;hand<2;++hand)if(a.boneIndex==context.hands[hand].bone)side=int(hand);
        if(!addHandGeometryWeight(weights[a.vertexIndex],a.weight,side,false))throw std::runtime_error("skin assignment invalid");
    }
    for(unsigned side=0;side<2;++side) {
        const RigGripHand& hand=context.hands[side];
        if(!hand.valid || !buildRigGripAnatomy(copy.positions,weights,indices,side,hand.wrist,hand.distal,hand.palm,copy.anatomy[side]))throw std::runtime_error("native five-digit anatomy unsupported");
    }
    const Ogre::VertexElementSemantic semantics[]={Ogre::VES_POSITION,Ogre::VES_NORMAL,Ogre::VES_TANGENT,Ogre::VES_BINORMAL};
    for(unsigned i=0;i<4;++i) {
        const Ogre::VertexElement* item=data->vertexDeclaration->findElementBySemantic(semantics[i],0);
        if(!item){if(i<2)throw std::runtime_error("position or normal missing");continue;}
        const Ogre::VertexElementType type=elementType(item);
        // Native human tangents are FLOAT4: XYZ is a direction and W stores
        // handedness. A positive-Jacobian deformation preserves that W byte
        // sequence along with every UV/colour/skin element in this stream.
        if(type!=Ogre::VET_FLOAT3 && !(i==2 && type==Ogre::VET_FLOAT4))throw std::runtime_error("direction or position encoding unsupported");
        const size_t elementBytes=type==Ogre::VET_FLOAT4?16:12;
        Element element={elementSource(item),elementOffset(item),i==0,i==1};
        if(!copy.streams.count(element.source)) {
            Stream stream;stream.stride=0;
            if(!copyRigBindStream(data,element.source,stream.original,stream.stride))throw std::runtime_error("readable complete bind stream required");
            if(retainedBytes()+stream.original.size()>32*1024*1024)throw std::runtime_error("owned grip stream budget exceeded");
            stream.source=data->vertexBufferBinding->getBuffer(element.source);copy.streams[element.source]=stream;
        }
        if(copy.streams[element.source].stride<elementBytes || element.offset>copy.streams[element.source].stride-elementBytes)throw std::runtime_error("element exceeds stream");copy.elements.push_back(element);
    }
    copy.owned=data->clone(false);if(!copy.owned)throw std::runtime_error("native vertex clone unavailable");
    for(std::map<unsigned short,Stream>::iterator s=copy.streams.begin();s!=copy.streams.end();++s) {
        Stream& stream=s->second;
        stream.owned=Ogre::HardwareBufferManager::getSingleton().createVertexBuffer(stream.stride,data->vertexCount,Ogre::HardwareBuffer::HBU_DYNAMIC_WRITE_ONLY_DISCARDABLE,false);
        stream.owned->writeData(0,stream.original.size(),&stream.original[0],true);
        copy.owned->vertexBufferBinding->setBinding(s->first,stream.owned);
    }
    copy.source=data;copy.indices=operation.indexData->indexBuffer;copy.indexStart=start;copy.indexSize=count;copy.valid=true;
    char message[320];sprintf_s(message,"Native grip candidate: body=%p track=%u vertices=%Iu welded=%Iu,%Iu joints=%Iu,%Iu source=final-bind owned-streams=%Iu original-resources-unchanged=1",
        context.body,unsigned(part.track),data->vertexCount,copy.anatomy[0].welded,copy.anatomy[1].welded,copy.anatomy[0].joints.size(),copy.anatomy[1].joints.size(),copy.streams.size());log(message);
}
void update(Copy& copy) {
    if(copy.frame==context.frame)return;
    const float amount[]={context.hands[0].amount,context.hands[1].amount};
    if(copy.applied[0]==amount[0] && copy.applied[1]==amount[1]){copy.frame=context.frame;return;}
    std::map<unsigned short,std::vector<unsigned char> > changed;
    for(std::map<unsigned short,Stream>::const_iterator s=copy.streams.begin();s!=copy.streams.end();++s)changed[s->first]=s->second.original;
    for(size_t vertex=0;vertex<copy.positions.size();++vertex)for(unsigned side=0;side<2;++side) {
        if(copy.anatomy[side].vertices[vertex].joint<0 || amount[side]==0)continue;
        const Ogre::Vector3 original=gripPoint(copy.positions[vertex]);
        for(size_t i=0;i<copy.elements.size();++i) {
            const Element& element=copy.elements[i];const Stream& stream=copy.streams.find(element.source)->second;
            const size_t at=vertex*stream.stride+element.offset;Ogre::Vector3 from,to,position;
            memcpy(&from.x,&stream.original[at],12);
            if(!deformRigGrip(copy.anatomy[side],vertex,amount[side],original,position,element.position?0:&from,element.position?0:&to,element.normal))throw std::runtime_error("nonfinite or folded deformation rejected");
            if(element.position)to=position;memcpy(&changed[element.source][at],&to.x,12);
        }
    }
    // Publish only after every CPU result is valid. These writes touch owned
    // buffers only; a failure leaves the original operation available.
    for(std::map<unsigned short,Stream>::iterator s=copy.streams.begin();s!=copy.streams.end();++s) {
        std::vector<unsigned char>& bytes=changed[s->first];s->second.owned->writeData(0,bytes.size(),&bytes[0],true);
    }
    copy.applied[0]=amount[0];copy.applied[1]=amount[1];copy.frame=context.frame;
}
}
void initializeRigGrip(void (*logger)(const char*)) {
    stopRigGrip();note=logger;char flag[8]={};
    // Fingers follow the controller. Set to 0 to keep the authored open hand.
    if(GetEnvironmentVariableA("OKVR_RIG_HAND_CURL",flag,sizeof(flag))==1 && flag[0]=='0')return;
    if(!resolve()){log("Native grip disabled: required public accessors unavailable");return;}
    enabled=true;log("Native grip enabled: source-derived digit branches; owned render streams");
}
void registerRigGrip(uint64_t frame,Ogre::Entity* body,const RigGripHand hands[2]) {
    resetRigGripFrame();if(!enabled || !body)return;
    try {
        context.frame=frame;context.body=body;context.mesh=body->getMesh();
        // Registration occurs once before rendering. Retire the previous
        // selected identity at this boundary rather than accumulating bodies.
        if(cachedBody!=body || cachedMesh!=pointer(context.mesh)){clearCopies();cachedBody=body;cachedMesh=pointer(context.mesh);}
        for(unsigned side=0;side<2;++side){context.hands[side]=hands[side];if(!handGeometryFinite(hands[side].amount)||hands[side].amount<0||hands[side].amount>1){resetRigGripFrame();return;}}
        const size_t count=body->getNumSubEntities();if(count>64){resetRigGripFrame();return;}
        for(size_t i=0;i<count;++i){Ogre::SubEntity* entity=body->getSubEntity(unsigned(i));Part part={entity,static_cast<unsigned short>(entity->getSubMesh()->useSharedVertices?0:i+1)};context.parts.push_back(part);}
    }catch(...){resetRigGripFrame();log("Native grip candidate registration rejected");}
}
void applyRigGripOperation(uint64_t frame,Ogre::SubEntity* entity,Ogre::RenderOperation& operation) {
    if(!enabled || !context.body || frame!=context.frame)return;
    const Part* part=0;for(size_t i=0;i<context.parts.size();++i)if(context.parts[i].entity==entity){part=&context.parts[i];break;}if(!part)return;
    Key key={context.body,pointer(context.mesh),entity,operation.vertexData};Copy* copy=0;
    try {
        std::map<Key,Copy*>::iterator found=copies.find(key);
        if(found==copies.end()) {
            if(copies.size()>=16)return;copy=new Copy();copy->mesh=context.mesh;copies[key]=copy;build(*part,operation,*copy);
        }else copy=found->second;
        if(!copy->valid || !operation.indexData || pointer(operation.indexData->indexBuffer)!=pointer(copy->indices) || operation.indexData->indexStart!=copy->indexStart || operation.indexData->indexCount!=copy->indexSize)return;
        for(std::map<unsigned short,Stream>::const_iterator s=copy->streams.begin();s!=copy->streams.end();++s)
            if(pointer(copy->source->vertexBufferBinding->getBuffer(s->first))!=pointer(s->second.source))return;
        update(*copy);operation.vertexData=copy->owned;
    }catch(const std::exception& error){if(copy)discard(*copy);char message[320];sprintf_s(message,"Native grip candidate unavailable: %.220s; original draw preserved",error.what());log(message);}
    catch(...){if(copy)discard(*copy);log("Native grip candidate unavailable: native operation rejected; original draw preserved");}
}
bool rigGripEnabled(){return enabled;}
void resetRigGripFrame(){context=Context();}
void stopRigGrip(){enabled=false;resetRigGripFrame();clearCopies();}
}
