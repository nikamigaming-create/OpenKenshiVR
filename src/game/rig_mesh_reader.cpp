// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <stdexcept>
#include "rig_mesh_reader.hpp"

namespace okvr_game {
namespace {
const size_t mostVertices = 100000;
const size_t largestStream = 8 * 1024 * 1024;

template <class Index>
std::vector<unsigned> readIndicesAs(const Ogre::IndexData& data) {
    std::vector<Index> packed(data.indexCount);
    data.indexBuffer->readData(
        data.indexStart * sizeof(Index), packed.size() * sizeof(Index), &packed[0]);
    return std::vector<unsigned>(packed.begin(), packed.end());
}
} // namespace

bool meshReadersAvailable() {
    return engine.entityMesh && engine.trackVertices && engine.findElement && engine.elementSource
        && engine.elementOffset && engine.elementType && engine.elementSize && engine.bindingHas
        && engine.bindingBuffer && engine.vertexStride && engine.vertexCount && engine.bufferBytes
        && engine.bufferUsage && engine.bufferLocked && engine.bufferShadow && engine.indexCount
        && engine.indexType;
}

Ogre::Mesh* meshOf(Ogre::Entity* entity) {
    return entity ? engine.entityMesh(entity).getPointer() : 0;
}

void readBindPositions(const Ogre::VertexData& data, BindPositions& result) {
    if (!data.vertexDeclaration || !data.vertexBufferBinding)
        throw std::runtime_error("Missing native vertex declaration/binding");
    const Ogre::VertexElement* position =
        engine.findElement(data.vertexDeclaration, Ogre::VES_POSITION, 0);
    if (!position || engine.elementType(position) != Ogre::VET_FLOAT3)
        throw std::runtime_error("Position stream is not FLOAT3");
    const unsigned short source = engine.elementSource(position);
    if (!engine.bindingHas(data.vertexBufferBinding, source))
        throw std::runtime_error("Position source is not bound");
    Ogre::HardwareVertexBuffer* buffer =
        engine.bindingBuffer(data.vertexBufferBinding, source).getPointer();
    if (!buffer)
        throw std::runtime_error("Position buffer is null");
    HandPositionLayout layout;
    if (!checkedHandPositionLayout(engine.vertexCount(buffer), engine.bufferBytes(buffer),
            data.vertexStart, data.vertexCount, engine.vertexStride(buffer),
            engine.elementOffset(position), engine.elementSize(position), layout))
        throw std::runtime_error("Position range/stride exceeds checked bounds");
    if (engine.bufferLocked(buffer) || !engine.bufferShadow(buffer))
        throw std::runtime_error("Position buffer locked or without readable shadow");
    // Preserve virtual dispatch: D3D11HardwareVertexBuffer delegates reads to
    // its owned implementation. Calling the exported HardwareBuffer::lock
    // base directly instead reads the wrapper's unused, zero-filled shadow.
    std::vector<unsigned char> copied(layout.readBytes);
    buffer->readData(layout.readOffset, layout.readBytes, &copied[0]);
    if (!decodeHandPositions(copied, layout, result.points))
        throw std::runtime_error("Position copy contains invalid numbers");
    result.layout = layout;
    result.buffer = buffer;
    result.usage = unsigned(engine.bufferUsage(buffer));
}

bool copyRigBindPositions(Ogre::Entity* body, unsigned short track, BindPositions& result) {
    if (!meshReadersAvailable())
        return false;
    try {
        Ogre::Mesh* mesh = meshOf(body);
        // Reject an invalid track before asking the native resource for it.
        if (!mesh || track > body->getNumSubEntities())
            return false;
        const Ogre::VertexData* data = engine.trackVertices(mesh, track);
        if (!data)
            return false;
        readBindPositions(*data, result);
        return true;
    } catch (...) {
        return false;
    }
}

bool copyRigBindStream(const Ogre::VertexData& data, unsigned short source,
    std::vector<unsigned char>& bytes, size_t& stride) {
    if (!meshReadersAvailable())
        return false;
    try {
        if (data.vertexStart || !data.vertexCount || data.vertexCount > mostVertices
            || !data.vertexBufferBinding || !engine.bindingHas(data.vertexBufferBinding, source))
            return false;
        Ogre::HardwareVertexBuffer* buffer =
            engine.bindingBuffer(data.vertexBufferBinding, source).getPointer();
        if (!buffer)
            return false;
        const size_t width = engine.vertexStride(buffer), count = engine.vertexCount(buffer),
                     size = engine.bufferBytes(buffer);
        const bool wholeStream = count == data.vertexCount && width >= 4 && width <= 4096
            && count <= largestStream / width && size == count * width;
        if (!wholeStream || engine.bufferLocked(buffer) || !engine.bufferShadow(buffer))
            return false;
        std::vector<unsigned char> copied(size);
        buffer->readData(0, size, &copied[0]);
        bytes.swap(copied);
        stride = width;
        return true;
    } catch (...) {
        return false;
    }
}

bool readableTriangles(const Ogre::IndexData& data, size_t mostIndices) {
    const size_t available = engine.indexCount(data.indexBuffer.getPointer());
    return data.indexCount && data.indexCount <= mostIndices && data.indexCount % 3 == 0
        && data.indexStart <= available && data.indexCount <= available - data.indexStart;
}

std::vector<unsigned> readIndices(const Ogre::IndexData& data) {
    switch (engine.indexType(data.indexBuffer.getPointer())) {
    case Ogre::HardwareIndexBuffer::IT_16BIT:
        return readIndicesAs<unsigned short>(data);
    case Ogre::HardwareIndexBuffer::IT_32BIT:
        return readIndicesAs<unsigned>(data);
    default:
        throw std::runtime_error("Unsupported native index format");
    }
}

Ogre::SubMesh::BoneAssignmentIterator skinAssignments(Ogre::Mesh& mesh, Ogre::SubMesh& submesh) {
    return submesh.useSharedVertices ? mesh.getBoneAssignmentIterator()
                                     : submesh.getBoneAssignmentIterator();
}
} // namespace okvr_game
