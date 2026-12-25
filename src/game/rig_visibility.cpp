// SPDX-License-Identifier: GPL-3.0-or-later
// Keep the owned mesh, native skin weights, materials and animation. Only the
// selected character's eye-view index list is filtered; shadow and other-camera
// draws always receive the engine's complete, unchanged render operation.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <float.h>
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
#include "host.hpp"
#include "rig_mesh_reader.hpp"
#include "rig_ogre_exports.hpp"

namespace okvr_game {
namespace {
const size_t mostFilters = 128;
const size_t mostVertices = 1000000, mostIndices = 6000000;

struct EyePart {
    Ogre::SubEntity* entity;
    Ogre::MeshPtr mesh;
};

struct Filter {
    Ogre::MeshPtr mesh;
    Ogre::HardwareIndexBufferSharedPtr original;
    Ogre::IndexData* indices;
    bool valid;

    Filter(const Ogre::MeshPtr& sourceMesh, const Ogre::HardwareIndexBufferSharedPtr& buffer)
        : mesh(sourceMesh), original(buffer), indices(0), valid(false) {}

    ~Filter() { delete indices; }

private:
    Filter(const Filter&);
    Filter& operator=(const Filter&);
};

struct Key {
    Ogre::SubMesh* mesh;
    Ogre::HardwareIndexBuffer* buffer;
    size_t start, count, vertexStart, vertices;

    bool operator<(const Key& b) const {
        if (mesh != b.mesh)
            return std::less<Ogre::SubMesh*>()(mesh, b.mesh);
        if (buffer != b.buffer)
            return std::less<Ogre::HardwareIndexBuffer*>()(buffer, b.buffer);
        if (start != b.start)
            return start < b.start;
        if (count != b.count)
            return count < b.count;
        if (vertexStart != b.vertexStart)
            return vertexStart < b.vertexStart;
        return vertices < b.vertices;
    }
};

typedef std::map<const Ogre::Renderable*, EyePart> EyeParts;
typedef std::map<Key, Filter*> Filters;

RigEyeBones eyeBones;
EyeParts eyeParts;
Filters filters;
// The part being drawn, or null outside the selected character's eye draws.
const EyePart* current = 0;
std::vector<const EyePart*> outerDraws;

struct VertexSkin {
    float visible, total;

    VertexSkin() : visible(0), total(0) {}
};

std::vector<VertexSkin> readVisibleSkin(Ogre::Mesh& mesh, Ogre::SubMesh& submesh, size_t vertices) {
    std::vector<VertexSkin> skin(vertices);
    // Both container accessors are engine exports. The shared-geometry flag is
    // the public SubMesh field, verified against this build's render operation.
    Ogre::SubMesh::BoneAssignmentIterator assignments = skinAssignments(mesh, submesh);
    size_t count = 0;
    while (assignments.hasMoreElements()) {
        const Ogre::VertexBoneAssignment a = assignments.getNext();
        if (++count > vertices * 16 || a.vertexIndex >= vertices || !_finite(a.weight)
            || a.weight < 0)
            throw std::runtime_error("Unsupported native bone assignments");
        skin[a.vertexIndex].total += a.weight;
        if (a.boneIndex < eyeBones.size() && eyeBones[a.boneIndex])
            skin[a.vertexIndex].visible += a.weight;
    }
    if (!count)
        throw std::runtime_error("Native mesh has no retained bone assignments");
    return skin;
}

// Exclude head-blended corners without cutting the shoulder, torso or pelvis
// bridges out of the owned body/clothing mesh.
std::vector<unsigned> visibleTriangles(
    const std::vector<unsigned>& indices, const std::vector<VertexSkin>& skin, size_t firstVertex) {
    std::vector<unsigned> kept;
    kept.reserve(indices.size());
    for (size_t i = 0; i < indices.size(); i += 3) {
        bool visible = true;
        for (unsigned corner = 0; corner < 3; ++corner) {
            const size_t vertex = firstVertex + indices[i + corner];
            if (vertex >= skin.size() || skin[vertex].total <= 0)
                throw std::runtime_error("Native index has no skin assignment");
            visible = visible && eyeSkinCornerVisible(skin[vertex].visible, skin[vertex].total);
        }
        if (visible)
            kept.insert(kept.end(), indices.begin() + i, indices.begin() + i + 3);
    }
    return kept;
}

Ogre::HardwareIndexBufferSharedPtr createIndexBuffer(const std::vector<unsigned>& indices) {
    const Ogre::HardwareIndexBufferSharedPtr buffer =
        Ogre::HardwareBufferManager::getSingleton().createIndexBuffer(
            Ogre::HardwareIndexBuffer::IT_32BIT, indices.size(),
            Ogre::HardwareBuffer::HBU_STATIC_WRITE_ONLY, false);
    buffer->writeData(0, indices.size() * sizeof(indices[0]), &indices[0], true);
    return buffer;
}

void buildFilter(Ogre::SubMesh& submesh, const Ogre::RenderOperation& operation, Filter& result) {
    const size_t vertices = operation.vertexData->vertexCount,
                 firstVertex = operation.vertexData->vertexStart;
    if (!vertices || vertices > mostVertices || firstVertex > mostVertices
        || !readableTriangles(*operation.indexData, mostIndices))
        throw std::runtime_error("Unsupported native vertex/index range");
    const std::vector<VertexSkin> skin =
        readVisibleSkin(*result.mesh, submesh, firstVertex + vertices);
    const std::vector<unsigned> indices = readIndices(*operation.indexData),
                                kept = visibleTriangles(indices, skin, firstVertex);
    result.indices = new Ogre::IndexData();
    result.indices->indexStart = 0;
    result.indices->indexCount = kept.size();
    // OGRE still dereferences the buffer for a zero-index operation. Retain
    // the original buffer while drawing zero triangles.
    result.indices->indexBuffer = kept.empty() ? result.original : createIndexBuffer(kept);
    result.valid = true;
    noteFormat("Rig eye mesh: %s triangles=%u/%u; full native shadow indices retained",
        result.mesh->getName().c_str(), unsigned(kept.size() / 3), unsigned(indices.size() / 3));
}

// Null once the cache is full. A filter that cannot be built stays cached as
// invalid. Retained mesh/buffer references prevent address reuse.
const Filter* filterFor(
    const EyePart& part, Ogre::SubMesh* submesh, const Ogre::RenderOperation& operation) {
    const Key key = {submesh, operation.indexData->indexBuffer.getPointer(),
        operation.indexData->indexStart, operation.indexData->indexCount,
        operation.vertexData->vertexStart, operation.vertexData->vertexCount};
    const Filters::const_iterator found = filters.find(key);
    if (found != filters.end())
        return found->second;
    if (filters.size() >= mostFilters)
        return 0;
    Filter* filter = new Filter(part.mesh, operation.indexData->indexBuffer);
    filters[key] = filter;
    try {
        buildFilter(*submesh, operation, *filter);
    } catch (const std::exception& e) {
        noteFormat("Rig eye mesh unavailable: %.240s", e.what());
    } catch (...) {
        noteFormat("Rig eye mesh unavailable: native buffer access failed");
    }
    return filter;
}
} // namespace

bool initializeRigVisibility() {
    return engine.indexType && engine.indexCount;
}

void clearRigVisibility() {
    resetRigVisibilityFrame();
    for (Filters::iterator i = filters.begin(); i != filters.end(); ++i)
        delete i->second;
    filters.clear();
}

void resetRigVisibilityFrame() {
    current = 0;
    outerDraws.clear();
    eyeParts.clear();
}

void setRigEyeBones(const RigEyeBones& bones) {
    eyeBones = bones;
}

void addRigVisibility(Ogre::Entity* entity) {
    for (size_t i = 0; i < entity->getNumSubEntities(); ++i) {
        const EyePart part = {entity->getSubEntity(i), entity->getMesh()};
        eyeParts[part.entity] = part;
    }
}

bool beginRigVisibility(Ogre::Renderable* renderable, const Ogre::Pass* pass, bool eyeView) {
    outerDraws.push_back(current);
    current = 0;
    if (!eyeView || !pass)
        return false;
    // Compare actual native SubEntity pointers before any downcast/dereference.
    const EyeParts::const_iterator found = eyeParts.find(renderable);
    if (found == eyeParts.end() || pass->getVertexProgramName().find("Shadow") != std::string::npos)
        return false;
    current = &found->second;
    const Ogre::String& pixel = pass->getFragmentProgramName();
    return pixel == "Hair_FP" || pixel == "Hair_FP_HLSL";
}

void endRigVisibility() {
    current = 0;
    if (outerDraws.empty())
        return;
    current = outerDraws.back();
    outerDraws.pop_back();
}

void filterRigOperation(Ogre::SubEntity* entity, Ogre::RenderOperation& operation) {
    if (!current || current->entity != entity || !operation.useIndexes || !operation.indexData
        || !operation.vertexData
        || operation.operationType != Ogre::RenderOperation::OT_TRIANGLE_LIST
        || operation.indexData->indexBuffer.isNull() || !operation.indexData->indexCount)
        return;
    const Filter* filter = filterFor(*current, entity->getSubMesh(), operation);
    // Preserve native rendering on unsupported data.
    if (filter && filter->valid)
        operation.indexData = filter->indices;
}
} // namespace okvr_game
