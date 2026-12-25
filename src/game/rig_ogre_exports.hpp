// SPDX-License-Identifier: GPL-3.0-or-later
// The shipped OGRE lays out its classes differently from the SDK headers, so
// accessors the SDK defines inline read the wrong fields. The rig calls the
// engine's own exported accessors instead.
#pragma once
#include <ogre/OgreEntity.h>
#include <ogre/OgreMesh.h>
#include <ogre/OgreOldBone.h>
#include <ogre/OgreOldSkeletonInstance.h>
#include <ogre/OgrePose.h>
#include <ogre/OgreHardwareIndexBuffer.h>
#include <ogre/OgreHardwareVertexBuffer.h>

namespace okvr_game {
// An accessor stays null when this OGRE lacks it. Every feature checks the ones
// it needs once, while it starts.
struct OgreExports {
    const Ogre::MeshPtr& (*entityMesh)(const Ogre::Entity*);
    Ogre::OldSkeletonInstance* (*entitySkeleton)(const Ogre::Entity*);
    const Ogre::Entity::EntitySet* (*entitiesSharingSkeleton)(const Ogre::Entity*);
    bool (*entitySkipsAnimation)(const Ogre::Entity*);
    bool (*cacheBoneMatrices)(Ogre::Entity*);

    const Ogre::Quaternion& (*boneInverseBind)(const Ogre::OldBone*);
    const Ogre::Vector3& (*boneInverseBindPosition)(const Ogre::OldBone*);
    const void* tagPointVtable;
    Ogre::MovableObject* (*tagChild)(const Ogre::OldNode*);
    Ogre::Entity* (*tagParent)(const Ogre::OldNode*);

    const Ogre::String& (*resourceName)(const Ogre::Resource*);
    bool (*resourceLoaded)(const Ogre::Resource*);
    Ogre::VertexData* (*trackVertices)(Ogre::Mesh*, unsigned short);
    size_t (*poseCount)(const Ogre::Mesh*);
    Ogre::Pose* (*indexedPose)(Ogre::Mesh*, unsigned short);
    const Ogre::String& (*poseName)(const Ogre::Pose*);
    unsigned short (*poseTarget)(const Ogre::Pose*);
    const Ogre::Pose::VertexOffsetMap& (*poseOffsets)(const Ogre::Pose*);

    const Ogre::VertexElement* (*findElement)(
        const Ogre::VertexDeclaration*, Ogre::VertexElementSemantic, unsigned short);
    unsigned short (*elementSource)(const Ogre::VertexElement*);
    size_t (*elementOffset)(const Ogre::VertexElement*);
    Ogre::VertexElementType (*elementType)(const Ogre::VertexElement*);
    size_t (*elementSize)(const Ogre::VertexElement*);
    bool (*bindingHas)(const Ogre::VertexBufferBinding*, unsigned short);
    const Ogre::HardwareVertexBufferSharedPtr& (*bindingBuffer)(
        const Ogre::VertexBufferBinding*, unsigned short);

    size_t (*vertexStride)(const Ogre::HardwareVertexBuffer*);
    size_t (*vertexCount)(const Ogre::HardwareVertexBuffer*);
    size_t (*bufferBytes)(const Ogre::HardwareBuffer*);
    Ogre::HardwareBuffer::Usage (*bufferUsage)(const Ogre::HardwareBuffer*);
    bool (*bufferLocked)(const Ogre::HardwareBuffer*);
    bool (*bufferShadow)(const Ogre::HardwareBuffer*);
    size_t (*indexCount)(const Ogre::HardwareIndexBuffer*);
    Ogre::HardwareIndexBuffer::IndexType (*indexType)(const Ogre::HardwareIndexBuffer*);
};

extern OgreExports engine;
void loadOgreExports();

// OGRE exports no setter for this flag; its address comes from the getter.
bool canSetEntitySkipsAnimation();
void setEntitySkipsAnimation(Ogre::Entity* entity, bool skip);
} // namespace okvr_game
