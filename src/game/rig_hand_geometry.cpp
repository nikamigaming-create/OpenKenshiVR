// SPDX-License-Identifier: GPL-3.0-or-later
// Opt-in measurements from the selected native body's original render data.
// No geometry, binding, skin weight, animation or shadow data is changed.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <set>
#include <stdexcept>
#include <ogre/OgreEntity.h>
#include <ogre/OgreSubEntity.h>
#include <ogre/OgreSubMesh.h>
#include <ogre/OgreMesh.h>
#include <ogre/OgreOldSkeletonInstance.h>
#include <ogre/OgreOldBone.h>
#include <ogre/OgreHardwareVertexBuffer.h>
#include "rig_hand_geometry.hpp"
#include "rig_hand_geometry_math.hpp"
namespace okvr_game {
namespace {
void (*note)(const char*)=0;
volatile LONG enabled=0;
volatile LONG readerReady=0;
SRWLOCK contextLock=SRWLOCK_INIT;
struct Guard {Guard(){AcquireSRWLockExclusive(&contextLock);}~Guard(){ReleaseSRWLockExclusive(&contextLock);}};
const Ogre::MeshPtr& (*entityMesh)(const Ogre::Entity*)=0;
Ogre::OldSkeletonInstance* (*entitySkeleton)(const Ogre::Entity*)=0;
unsigned short (*boneHandle)(const Ogre::OldBone*)=0;
Ogre::VertexData* (*trackVertices)(Ogre::Mesh*,unsigned short)=0;
const Ogre::VertexElement* (*findPosition)(const Ogre::VertexDeclaration*,Ogre::VertexElementSemantic,unsigned short)=0;
unsigned short (*elementSource)(const Ogre::VertexElement*)=0;
size_t (*elementOffset)(const Ogre::VertexElement*)=0;
Ogre::VertexElementType (*elementType)(const Ogre::VertexElement*)=0;
size_t (*elementSize)(const Ogre::VertexElement*)=0;
bool (*bindingHas)(const Ogre::VertexBufferBinding*,unsigned short)=0;
const Ogre::HardwareVertexBufferSharedPtr& (*bindingBuffer)(const Ogre::VertexBufferBinding*,unsigned short)=0;
Ogre::HardwareVertexBuffer* (*vertexPointer)(const Ogre::SharedPtr<Ogre::HardwareVertexBuffer>*)=0;
size_t (*vertexStride)(const Ogre::HardwareVertexBuffer*)=0;
size_t (*vertexCount)(const Ogre::HardwareVertexBuffer*)=0;
size_t (*bufferBytes)(const Ogre::HardwareBuffer*)=0;
Ogre::HardwareBuffer::Usage (*bufferUsage)(const Ogre::HardwareBuffer*)=0;
bool (*bufferLocked)(const Ogre::HardwareBuffer*)=0;
bool (*bufferShadow)(const Ogre::HardwareBuffer*)=0;
size_t (*indexCount)(const Ogre::HardwareIndexBuffer*)=0;
Ogre::HardwareIndexBuffer::IndexType (*indexType)(const Ogre::HardwareIndexBuffer*)=0;
struct Part {uintptr_t entity,mesh;unsigned short track;};
struct Context {
    uint64_t frame;OkvrObjectKey character;uintptr_t body,mesh;unsigned short hand[2],forearm[2];
    std::vector<Part> parts;
    Context():frame(0),body(0),mesh(0){memset(&character,0,sizeof(character));hand[0]=hand[1]=forearm[0]=forearm[1]=65535;}
} context;
struct Identity {
    OkvrObjectKey character;uintptr_t body,mesh,part;
    bool operator<(const Identity& other)const {
        if(character.type!=other.character.type)return character.type<other.character.type;
        if(character.container!=other.character.container)return character.container<other.character.container;
        if(character.containerSerial!=other.character.containerSerial)return character.containerSerial<other.character.containerSerial;
        if(character.index!=other.character.index)return character.index<other.character.index;
        if(character.serial!=other.character.serial)return character.serial<other.character.serial;
        if(body!=other.body)return body<other.body;if(mesh!=other.mesh)return mesh<other.mesh;return part<other.part;
    }
};
std::set<Identity> attempted;
std::set<uintptr_t> bodies;
bool limitLogged=false;
bool active(){return InterlockedCompareExchange(&enabled,0,0)!=0;}
void log(const char* message){try {if(note)note(message);}catch(...){InterlockedExchange(&enabled,0);}}
Ogre::Mesh* borrowedMesh(Ogre::Entity* body) {
    // Exact supported Steam getBodyMeshForEditor unwraps getMesh's returned
    // SharedPtr<Mesh> reference at offset zero; the pose observer uses the same
    // verified contract. Vertex-buffer pointers use their own public export.
    const Ogre::MeshPtr& wrapper=entityMesh(body);Ogre::Mesh* mesh=0;memcpy(&mesh,&wrapper,sizeof(mesh));return mesh;
}
bool resolve() {
    HMODULE module=GetModuleHandleW(L"OgreMain_x64.dll");if(!module)return false;
#define HAND_EXPORT(name,type,symbol) name=reinterpret_cast<type>(GetProcAddress(module,symbol));if(!name)return false
    HAND_EXPORT(entityMesh,const Ogre::MeshPtr& (*)(const Ogre::Entity*),"?getMesh@Entity@Ogre@@QEBAAEBV?$SharedPtr@VMesh@Ogre@@@2@XZ");
    HAND_EXPORT(entitySkeleton,Ogre::OldSkeletonInstance* (*)(const Ogre::Entity*),"?getSkeleton@Entity@Ogre@@QEBAPEAVOldSkeletonInstance@2@XZ");
    HAND_EXPORT(boneHandle,unsigned short (*)(const Ogre::OldBone*),"?getHandle@OldBone@Ogre@@QEBAGXZ");
    HAND_EXPORT(trackVertices,Ogre::VertexData* (*)(Ogre::Mesh*,unsigned short),"?getVertexDataByTrackHandle@Mesh@Ogre@@QEAAPEAVVertexData@2@G@Z");
    HAND_EXPORT(findPosition,const Ogre::VertexElement* (*)(const Ogre::VertexDeclaration*,Ogre::VertexElementSemantic,unsigned short),"?findElementBySemantic@VertexDeclaration@Ogre@@UEBAPEBVVertexElement@2@W4VertexElementSemantic@2@G@Z");
    HAND_EXPORT(elementSource,unsigned short (*)(const Ogre::VertexElement*),"?getSource@VertexElement@Ogre@@QEBAGXZ");
    HAND_EXPORT(elementOffset,size_t (*)(const Ogre::VertexElement*),"?getOffset@VertexElement@Ogre@@QEBA_KXZ");
    HAND_EXPORT(elementType,Ogre::VertexElementType (*)(const Ogre::VertexElement*),"?getType@VertexElement@Ogre@@QEBA?AW4VertexElementType@2@XZ");
    HAND_EXPORT(elementSize,size_t (*)(const Ogre::VertexElement*),"?getSize@VertexElement@Ogre@@QEBA_KXZ");
    HAND_EXPORT(bindingHas,bool (*)(const Ogre::VertexBufferBinding*,unsigned short),"?isBufferBound@VertexBufferBinding@Ogre@@UEBA_NG@Z");
    HAND_EXPORT(bindingBuffer,const Ogre::HardwareVertexBufferSharedPtr& (*)(const Ogre::VertexBufferBinding*,unsigned short),"?getBuffer@VertexBufferBinding@Ogre@@UEBAAEBVHardwareVertexBufferSharedPtr@2@G@Z");
    HAND_EXPORT(vertexPointer,Ogre::HardwareVertexBuffer* (*)(const Ogre::SharedPtr<Ogre::HardwareVertexBuffer>*),"?getPointer@?$SharedPtr@VHardwareVertexBuffer@Ogre@@@Ogre@@QEBAPEAVHardwareVertexBuffer@2@XZ");
    HAND_EXPORT(vertexStride,size_t (*)(const Ogre::HardwareVertexBuffer*),"?getVertexSize@HardwareVertexBuffer@Ogre@@QEBA_KXZ");
    HAND_EXPORT(vertexCount,size_t (*)(const Ogre::HardwareVertexBuffer*),"?getNumVertices@HardwareVertexBuffer@Ogre@@QEBA_KXZ");
    HAND_EXPORT(bufferBytes,size_t (*)(const Ogre::HardwareBuffer*),"?getSizeInBytes@HardwareBuffer@Ogre@@QEBA_KXZ");
    HAND_EXPORT(bufferUsage,Ogre::HardwareBuffer::Usage (*)(const Ogre::HardwareBuffer*),"?getUsage@HardwareBuffer@Ogre@@QEBA?AW4Usage@12@XZ");
    HAND_EXPORT(bufferLocked,bool (*)(const Ogre::HardwareBuffer*),"?isLocked@HardwareBuffer@Ogre@@QEBA_NXZ");
    HAND_EXPORT(bufferShadow,bool (*)(const Ogre::HardwareBuffer*),"?hasShadowBuffer@HardwareBuffer@Ogre@@QEBA_NXZ");
    HAND_EXPORT(indexCount,size_t (*)(const Ogre::HardwareIndexBuffer*),"?getNumIndexes@HardwareIndexBuffer@Ogre@@QEBA_KXZ");
    HAND_EXPORT(indexType,Ogre::HardwareIndexBuffer::IndexType (*)(const Ogre::HardwareIndexBuffer*),"?getType@HardwareIndexBuffer@Ogre@@QEBA?AW4IndexType@12@XZ");
#undef HAND_EXPORT
    return true;
}
struct PositionCopy {
    HandPositionLayout layout;uintptr_t buffer;unsigned usage;bool shadow;
    PositionCopy():buffer(0),usage(0),shadow(false){}
};
void copyPositions(const Ogre::VertexData& data,std::vector<HandGeometryPoint>& points,PositionCopy& info) {
    if(!data.vertexDeclaration || !data.vertexBufferBinding)throw std::runtime_error("Missing native vertex declaration/binding");
    const Ogre::VertexElement* position=findPosition(data.vertexDeclaration,Ogre::VES_POSITION,0);
    if(!position || elementType(position)!=Ogre::VET_FLOAT3)throw std::runtime_error("Position stream is not FLOAT3");
    const unsigned short source=elementSource(position);
    if(!bindingHas(data.vertexBufferBinding,source))throw std::runtime_error("Position source is not bound");
    const Ogre::HardwareVertexBufferSharedPtr& wrapper=bindingBuffer(data.vertexBufferBinding,source);
    Ogre::HardwareVertexBuffer* buffer=vertexPointer(&wrapper);
    if(!buffer)throw std::runtime_error("Position buffer is null");
    HandPositionLayout layout;
    if(!checkedHandPositionLayout(vertexCount(buffer),bufferBytes(buffer),data.vertexStart,data.vertexCount,
                                 vertexStride(buffer),elementOffset(position),elementSize(position),layout))
        throw std::runtime_error("Position range/stride exceeds checked bounds");
    const bool shadow=bufferShadow(buffer);const unsigned usage=unsigned(bufferUsage(buffer));
    // Require a readable shadow and call only at the render boundary. The
    // native D3D11 shadow is a system-memory D3D resource: READ_ONLY can still
    // map its device context, so a mesh-loader callback is not a safe reader.
    if(bufferLocked(buffer) || !shadow)
        throw std::runtime_error("Position buffer locked or without readable shadow");
    // Preserve virtual dispatch: D3D11HardwareVertexBuffer delegates reads to
    // its owned implementation. Calling the exported HardwareBuffer::lock
    // base directly instead reads the wrapper's unused, zero-filled shadow.
    // The supported native readData override locks READ_ONLY, copies, unlocks.
    std::vector<unsigned char> copied(layout.readBytes);
    buffer->readData(layout.readOffset,layout.readBytes,&copied[0]);
    if(!decodeHandPositions(copied,layout,points))throw std::runtime_error("Position copy contains invalid numbers");
    info.layout=layout;info.buffer=reinterpret_cast<uintptr_t>(buffer);info.usage=usage;info.shadow=shadow;
}
void measure(const Context& selected,const Part& part,Ogre::SubEntity* entity,const Ogre::RenderOperation& operation) {
    if(!operation.useIndexes || operation.operationType!=Ogre::RenderOperation::OT_TRIANGLE_LIST
       || !operation.vertexData || !operation.indexData || operation.indexData->indexBuffer.isNull())throw std::runtime_error("Unsupported native draw kind");
    Ogre::Mesh* mesh=reinterpret_cast<Ogre::Mesh*>(selected.mesh);
    Ogre::SubMesh* submesh=entity->getSubMesh();
    // Only the exact final resource's bind data is supported initially. A
    // different (possibly software-skinned) stream is never skinned twice.
    if(submesh!=reinterpret_cast<Ogre::SubMesh*>(part.mesh) || trackVertices(mesh,part.track)!=operation.vertexData)
        throw std::runtime_error("Position domain unverified: drawn data differs from final bind resource");
    PositionCopy info;std::vector<HandGeometryPoint> points;
    copyPositions(*operation.vertexData,points,info);
    const HandPositionLayout& layout=info.layout;
    const Ogre::IndexData& sourceIndices=*operation.indexData;
    Ogre::HardwareIndexBuffer* indexBuffer=sourceIndices.indexBuffer.getPointer();
    const size_t available=indexCount(indexBuffer);
    if(!sourceIndices.indexCount || sourceIndices.indexCount>600000 || sourceIndices.indexCount%3
       || sourceIndices.indexStart>available || sourceIndices.indexCount>available-sourceIndices.indexStart)
        throw std::runtime_error("Index range exceeds checked bounds");
    std::vector<unsigned> indices(sourceIndices.indexCount);
    const Ogre::HardwareIndexBuffer::IndexType type=indexType(indexBuffer);
    // This is the existing visibility observer's public virtual read path;
    // neither index nor position reads cast to a software buffer subtype.
    if(type==Ogre::HardwareIndexBuffer::IT_16BIT) {
        if(sourceIndices.indexStart>size_t(-1)/2)throw std::runtime_error("Index offset overflow");
        std::vector<unsigned short> packed(indices.size());indexBuffer->readData(sourceIndices.indexStart*2,packed.size()*2,&packed[0]);
        std::copy(packed.begin(),packed.end(),indices.begin());
    } else if(type==Ogre::HardwareIndexBuffer::IT_32BIT) {
        if(sourceIndices.indexStart>size_t(-1)/4)throw std::runtime_error("Index offset overflow");
        indexBuffer->readData(sourceIndices.indexStart*4,indices.size()*4,&indices[0]);
    } else throw std::runtime_error("Unsupported index format");
    std::vector<HandGeometryWeight> weights(layout.count);
    Ogre::SubMesh::BoneAssignmentIterator assignments=submesh->useSharedVertices?mesh->getBoneAssignmentIterator():submesh->getBoneAssignmentIterator();
    size_t assignmentsSeen=0;
    while(assignments.hasMoreElements()) {
        const Ogre::VertexBoneAssignment assignment=assignments.getNext();
        if(++assignmentsSeen>(layout.first+layout.count)*16 || assignment.vertexIndex>=layout.first+layout.count)
            throw std::runtime_error("Bone assignments exceed checked bounds");
        if(assignment.vertexIndex<layout.first)continue;
        int side=-1;bool forearm=false;
        for(unsigned hand=0;hand<2;++hand) {
            if(assignment.boneIndex==selected.hand[hand])side=int(hand);
            else if(assignment.boneIndex==selected.forearm[hand]){side=int(hand);forearm=true;}
        }
        if(!addHandGeometryWeight(weights[assignment.vertexIndex-layout.first],assignment.weight,side,forearm))
            throw std::runtime_error("Invalid native skin weight");
    }
    char message[768];
    sprintf_s(message,"Native hand geometry: frame=%I64u character=%u,%u,%u,%u,%u body=0x%I64x mesh=0x%I64x submesh=%p track=%u position-buffer=%p first=%Iu vertices=%Iu indices=%Iu stride=%Iu offset=%Iu usage=%u shadow=%u domain=final-bind-model-native-units anatomy=unresolved",
        static_cast<unsigned __int64>(selected.frame),selected.character.type,selected.character.container,selected.character.containerSerial,selected.character.index,selected.character.serial,
        static_cast<unsigned __int64>(selected.body),static_cast<unsigned __int64>(selected.mesh),submesh,unsigned(part.track),reinterpret_cast<void*>(info.buffer),layout.first,layout.count,indices.size(),layout.stride,layout.offset,info.usage,info.shadow?1:0);log(message);
    for(unsigned side=0;side<2 && active();++side) {
        HandGeometrySummary summary;
        if(!summarizeHandGeometry(points,weights,indices,side,summary)) {
            sprintf_s(message,"Native hand geometry side=%u unsupported=no-valid-hand-region-or-invalid-skin-topology anatomy=unresolved",side);log(message);continue;
        }
        sprintf_s(message,"Native hand region: side=%u bone=%u referenced=%Iu selected-half-weight=%Iu weight-bands25,50,75,95=%Iu,%Iu,%Iu,%Iu forearm-blended=%Iu bounds-min=%.6g,%.6g,%.6g bounds-max=%.6g,%.6g,%.6g native-units=1 triangles=%Iu mixed=%Iu components=%Iu boundary-edges=%Iu nonmanifold=%Iu degenerate=%Iu exact-seam-duplicates=%Iu anatomy=unresolved",
            side,unsigned(selected.hand[side]),summary.referenced,summary.selected,summary.weightBands[0],summary.weightBands[1],summary.weightBands[2],summary.weightBands[3],summary.forearmBlended,
            summary.minimum[0],summary.minimum[1],summary.minimum[2],summary.maximum[0],summary.maximum[1],summary.maximum[2],summary.triangles,summary.mixedTriangles,summary.components,summary.boundaryEdges,summary.nonmanifoldEdges,summary.degenerateTriangles,summary.seamDuplicates);log(message);
        for(unsigned slice=0;slice<8 && active();++slice) {
            sprintf_s(message,"Native hand slice: side=%u longest-aabb-axis=%u bin=%u/8 vertices=%Iu raw-components=%Iu digit-identification=unproven",side,summary.sliceAxis,slice,summary.sliceVertices[slice],summary.sliceComponents[slice]);log(message);
        }
    }
}
}
void initializeRigHandGeometry(void (*logger)(const char*)) {
    stopRigHandGeometry();note=logger;char flag[8]={};
    try {if(!resolve()){log("Native hand geometry disabled: required public exports unavailable");return;}
        InterlockedExchange(&readerReady,1);
        if(GetEnvironmentVariableA("OKVR_RIG_HAND_GEOMETRY",flag,sizeof(flag))!=1 || flag[0]!='1')return;
        InterlockedExchange(&enabled,1);log("Native hand geometry enabled: read-only final-bind measurements, four bodies/64 submeshes maximum; no curl");
    }catch(...){InterlockedExchange(&enabled,0);log("Native hand geometry disabled: initialization failed");}
}
bool copyRigBindPositions(Ogre::Entity* body,unsigned short track,
                          std::vector<HandGeometryPoint>& points,size_t& first) {
    if(!body || !InterlockedCompareExchange(&readerReady,0,0))return false;
    try {
        Ogre::Mesh* mesh=borrowedMesh(body);if(!mesh)return false;
        // Track zero names shared geometry; 1+ names an existing subentity.
        // Reject an invalid track before asking the native resource for it.
        if(track && size_t(track)>body->getNumSubEntities())return false;
        Ogre::VertexData* data=trackVertices(mesh,track);if(!data)return false;
        PositionCopy info;std::vector<HandGeometryPoint> copied;
        copyPositions(*data,copied,info);points.swap(copied);first=info.layout.first;return true;
    }catch(...){return false;}
}
bool copyRigBindStream(const Ogre::VertexData* data,unsigned short source,
                       std::vector<unsigned char>& bytes,size_t& stride) {
    if(!data || !InterlockedCompareExchange(&readerReady,0,0))return false;
    try {
        if(data->vertexStart || !data->vertexCount || data->vertexCount>100000 || !data->vertexBufferBinding || !bindingHas(data->vertexBufferBinding,source))return false;
        const Ogre::HardwareVertexBufferSharedPtr& wrapper=bindingBuffer(data->vertexBufferBinding,source);
        Ogre::HardwareVertexBuffer* buffer=vertexPointer(&wrapper);if(!buffer)return false;
        const size_t width=vertexStride(buffer),count=vertexCount(buffer),size=bufferBytes(buffer);
        if(count!=data->vertexCount || width<4 || width>4096 || count>size_t(8*1024*1024)/width || size!=count*width || bufferLocked(buffer) || !bufferShadow(buffer))return false;
        std::vector<unsigned char> copied(size);buffer->readData(0,size,&copied[0]);bytes.swap(copied);stride=width;return true;
    }catch(...){return false;}
}
void registerRigHandGeometry(uint64_t frame,const OkvrObjectKey& character,Ogre::Entity* body) {
    if(!active())return;
    try {
        Context selected;selected.frame=frame;selected.character=character;selected.body=reinterpret_cast<uintptr_t>(body);
        if(body) {
            Ogre::Mesh* mesh=borrowedMesh(body);Ogre::OldSkeletonInstance* skeleton=entitySkeleton(body);
            if(mesh && skeleton && skeleton->hasBone("Bip01 L Hand") && skeleton->hasBone("Bip01 R Hand")) {
                selected.mesh=reinterpret_cast<uintptr_t>(mesh);
                selected.hand[0]=boneHandle(skeleton->getBone("Bip01 L Hand"));selected.hand[1]=boneHandle(skeleton->getBone("Bip01 R Hand"));
                if(skeleton->hasBone("Bip01 L Forearm"))selected.forearm[0]=boneHandle(skeleton->getBone("Bip01 L Forearm"));
                if(skeleton->hasBone("Bip01 R Forearm"))selected.forearm[1]=boneHandle(skeleton->getBone("Bip01 R Forearm"));
                const size_t count=std::min(body->getNumSubEntities(),size_t(64));
                for(size_t i=0;i<count;++i) {
                    Ogre::SubEntity* entity=body->getSubEntity(static_cast<unsigned>(i));Ogre::SubMesh* submesh=entity->getSubMesh();
                    // Body subentities preserve their native submesh ordinal.
                    Part part={reinterpret_cast<uintptr_t>(entity),reinterpret_cast<uintptr_t>(submesh),static_cast<unsigned short>(submesh->useSharedVertices?0:i+1)};
                    selected.parts.push_back(part);
                }
            }
        }
        Guard guard;context=selected;
    }catch(...){InterlockedExchange(&enabled,0);log("Native hand geometry disabled: body registration failed");}
}
void observeRigHandGeometry(uint64_t frame,Ogre::SubEntity* entity,const Ogre::RenderOperation& operation) {
    if(!active())return;
    Context selected;Part part={};bool found=false,limited=false;
    try {
        {Guard guard;if(context.frame!=frame || !context.mesh)return;
            for(size_t i=0;i<context.parts.size();++i)if(context.parts[i].entity==reinterpret_cast<uintptr_t>(entity)){part=context.parts[i];found=true;break;}
            if(!found)return;selected=context;
            Identity identity={selected.character,selected.body,selected.mesh,part.mesh};
            if(attempted.count(identity))return;
            if(attempted.size()>=64 || (!bodies.count(selected.body) && bodies.size()>=4)){if(!limitLogged){limitLogged=true;limited=true;}found=false;}
            else {attempted.insert(identity);bodies.insert(selected.body);}
        }
        if(limited)log("Native hand geometry limit reached: further measurements skipped");
        if(!found)return;
        measure(selected,part,entity,operation);
    }catch(const std::exception& error){char message[512];sprintf_s(message,"Native hand geometry unsupported: frame=%I64u body=0x%I64x mesh=0x%I64x submesh=0x%I64x reason=%.240s anatomy=unresolved",static_cast<unsigned __int64>(frame),static_cast<unsigned __int64>(selected.body),static_cast<unsigned __int64>(selected.mesh),static_cast<unsigned __int64>(part.mesh),error.what());log(message);}
    catch(...){InterlockedExchange(&enabled,0);log("Native hand geometry disabled: native access failed; original draw preserved");}
}
void stopRigHandGeometry(){InterlockedExchange(&enabled,0);InterlockedExchange(&readerReady,0);Guard guard;context=Context();attempted.clear();bodies.clear();limitLogged=false;}
}
