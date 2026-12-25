// SPDX-License-Identifier: GPL-3.0-or-later
// Checked, owned copies of native mesh data. Nothing here changes a native
// resource or keeps a borrowed one. Render thread only: even a shadowed D3D11
// buffer may map its device context to answer a read.
#pragma once
#include <vector>
#include <ogre/OgreSubMesh.h>
#include "rig_hand_geometry_math.hpp"
#include "rig_ogre_exports.hpp"

namespace okvr_game {
struct BindPositions {
    HandPositionLayout layout;
    const void* buffer;
    unsigned usage;
    std::vector<HandGeometryPoint> points;

    BindPositions() : buffer(0), usage(0) {}
};

bool meshReadersAvailable();

Ogre::Mesh* meshOf(Ogre::Entity* entity);

// Throws std::runtime_error with the reason when the encoding is unsupported.
void readBindPositions(const Ogre::VertexData& data, BindPositions& result);

// The bind positions of one track: zero is shared geometry, 1 and up name a
// subentity. Leaves the result alone and returns false on any failure.
bool copyRigBindPositions(Ogre::Entity* body, unsigned short track, BindPositions& result);

// One whole vertex stream, only when it is exactly the drawn range.
bool copyRigBindStream(const Ogre::VertexData& data, unsigned short source,
    std::vector<unsigned char>& bytes, size_t& stride);

bool readableTriangles(const Ogre::IndexData& data, size_t mostIndices);

// Call only for a readable range. Throws std::runtime_error on an unknown format.
std::vector<unsigned> readIndices(const Ogre::IndexData& data);

Ogre::SubMesh::BoneAssignmentIterator skinAssignments(Ogre::Mesh& mesh, Ogre::SubMesh& submesh);
} // namespace okvr_game
