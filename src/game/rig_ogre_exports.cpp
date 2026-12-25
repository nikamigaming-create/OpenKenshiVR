// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstring>
#include "rig_ogre_exports.hpp"

namespace okvr_game {
OgreExports engine = {};

namespace {
unsigned skipsAnimationOffset = 0;

class ExportReader {
public:
    explicit ExportReader(HMODULE module) : module_(module) {}

    template <class Target>
    void operator()(Target& target, const char* symbol) const {
        target = reinterpret_cast<Target>(GetProcAddress(module_, symbol));
    }

private:
    HMODULE module_;
};

void loadEntityExports(const ExportReader& read) {
    read(engine.entityMesh, "?getMesh@Entity@Ogre@@QEBAAEBV?$SharedPtr@VMesh@Ogre@@@2@XZ");
    read(engine.entitySkeleton, "?getSkeleton@Entity@Ogre@@QEBAPEAVOldSkeletonInstance@2@XZ");
    read(engine.entitiesSharingSkeleton,
        "?getSkeletonInstanceSharingSet@Entity@Ogre@@QEBAPEBV?$set@PEAVEntity@Ogre@@U?$less@"
        "PEAVEntity@Ogre@@@std@@V?$STLAllocator@PEAVEntity@Ogre@@V?$CategorisedAllocPolicy@$0A@"
        "@2@@2@@std@@XZ");
    read(engine.entitySkipsAnimation, "?getSkipAnimationStateUpdate@Entity@Ogre@@QEBA_NXZ");
    read(engine.cacheBoneMatrices, "?cacheBoneMatrices@Entity@Ogre@@IEAA_NXZ");
}

void loadBoneExports(const ExportReader& read) {
    read(engine.boneInverseBind,
        "?_getBindingPoseInverseOrientation@OldBone@Ogre@@QEBAAEBVQuaternion@2@XZ");
    read(engine.boneInverseBindPosition,
        "?_getBindingPoseInversePosition@OldBone@Ogre@@QEBAAEBVVector3@2@XZ");
    read(engine.tagPointVtable, "??_7TagPoint@Ogre@@6B@");
    read(engine.tagChild, "?getChildObject@TagPoint@Ogre@@QEBAPEAVMovableObject@2@XZ");
    read(engine.tagParent, "?getParentEntity@TagPoint@Ogre@@QEBAPEAVEntity@2@XZ");
}

void loadMeshExports(const ExportReader& read) {
    read(engine.resourceName,
        "?getName@Resource@Ogre@@UEBAAEBV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@"
        "std@@XZ");
    read(engine.resourceLoaded, "?isLoaded@Resource@Ogre@@UEBA_NXZ");
    read(engine.trackVertices, "?getVertexDataByTrackHandle@Mesh@Ogre@@QEAAPEAVVertexData@2@G@Z");
    read(engine.poseCount, "?getPoseCount@Mesh@Ogre@@QEBA_KXZ");
    read(engine.indexedPose, "?getPose@Mesh@Ogre@@QEAAPEAVPose@2@G@Z");
    read(engine.poseName,
        "?getName@Pose@Ogre@@QEBAAEBV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@"
        "XZ");
    read(engine.poseTarget, "?getTarget@Pose@Ogre@@QEBAGXZ");
    read(engine.poseOffsets,
        "?getVertexOffsets@Pose@Ogre@@QEBAAEBV?$map@_KVVector3@Ogre@@U?$less@_K@std@@V?$"
        "STLAllocator@U?$pair@$$CB_KVVector3@Ogre@@@std@@V?$CategorisedAllocPolicy@$0A@@Ogre@@@2@@"
        "std@@XZ");
}

void loadBufferExports(const ExportReader& read) {
    read(engine.findElement,
        "?findElementBySemantic@VertexDeclaration@Ogre@@UEBAPEBVVertexElement@2@"
        "W4VertexElementSemantic@2@G@Z");
    read(engine.elementSource, "?getSource@VertexElement@Ogre@@QEBAGXZ");
    read(engine.elementOffset, "?getOffset@VertexElement@Ogre@@QEBA_KXZ");
    read(engine.elementType, "?getType@VertexElement@Ogre@@QEBA?AW4VertexElementType@2@XZ");
    read(engine.elementSize, "?getSize@VertexElement@Ogre@@QEBA_KXZ");
    read(engine.bindingHas, "?isBufferBound@VertexBufferBinding@Ogre@@UEBA_NG@Z");
    read(engine.bindingBuffer,
        "?getBuffer@VertexBufferBinding@Ogre@@UEBAAEBVHardwareVertexBufferSharedPtr@2@G@Z");
    read(engine.vertexStride, "?getVertexSize@HardwareVertexBuffer@Ogre@@QEBA_KXZ");
    read(engine.vertexCount, "?getNumVertices@HardwareVertexBuffer@Ogre@@QEBA_KXZ");
    read(engine.bufferBytes, "?getSizeInBytes@HardwareBuffer@Ogre@@QEBA_KXZ");
    read(engine.bufferUsage, "?getUsage@HardwareBuffer@Ogre@@QEBA?AW4Usage@12@XZ");
    read(engine.bufferLocked, "?isLocked@HardwareBuffer@Ogre@@QEBA_NXZ");
    read(engine.bufferShadow, "?hasShadowBuffer@HardwareBuffer@Ogre@@QEBA_NXZ");
    read(engine.indexCount, "?getNumIndexes@HardwareIndexBuffer@Ogre@@QEBA_KXZ");
    read(engine.indexType, "?getType@HardwareIndexBuffer@Ogre@@QEBA?AW4IndexType@12@XZ");
}

// Accept only the verified x64 accessor, `movzx eax, byte ptr [rcx+offset]; ret`,
// and take the field's displacement from it. Returns zero for anything else.
unsigned byteFieldOffset(const void* accessor) {
    const unsigned char* code = static_cast<const unsigned char*>(accessor);
    for (unsigned jumps = 0; jumps < 8 && code[0] == 0xe9; ++jumps) {
        int relative = 0;
        memcpy(&relative, code + 1, sizeof(relative));
        code += 5 + relative;
    }
    if (code[0] != 0x0f || code[1] != 0xb6 || code[2] != 0x81 || code[7] != 0xc3)
        return 0;
    unsigned offset = 0;
    memcpy(&offset, code + 3, sizeof(offset));
    return offset < 4096 ? offset : 0;
}
} // namespace

void loadOgreExports() {
    const HMODULE module = GetModuleHandleW(L"OgreMain_x64.dll");
    if (!module)
        return;
    const ExportReader read(module);
    loadEntityExports(read);
    loadBoneExports(read);
    loadMeshExports(read);
    loadBufferExports(read);
    if (engine.entitySkipsAnimation)
        skipsAnimationOffset =
            byteFieldOffset(reinterpret_cast<const void*>(engine.entitySkipsAnimation));
}

bool canSetEntitySkipsAnimation() {
    return skipsAnimationOffset != 0;
}

void setEntitySkipsAnimation(Ogre::Entity* entity, bool skip) {
    reinterpret_cast<unsigned char*>(entity)[skipsAnimationOffset] = skip ? 1 : 0;
}
} // namespace okvr_game
