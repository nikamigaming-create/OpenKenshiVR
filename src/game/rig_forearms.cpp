// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <ogre/OgreEntity.h>
#include <ogre/OgreMesh.h>
#include <ogre/OgreOldBone.h>
#include <ogre/OgreSubMesh.h>
#include "rig_forearms.hpp"
#include "host.hpp"
#include "rig_body.hpp"
#include "rig_mesh_reader.hpp"
#include "rig_skeleton.hpp"

namespace okvr_game {
namespace {
// How much of each vertex moves with a bone.
std::vector<float> weightsOf(Ogre::SubMesh::BoneAssignmentIterator assignments, unsigned short bone,
    size_t first, size_t count) {
    std::vector<float> weights(count);
    while (assignments.hasMoreElements()) {
        const Ogre::VertexBoneAssignment a = assignments.getNext();
        if (a.boneIndex == bone && a.vertexIndex >= first && a.vertexIndex - first < count
            && handGeometryFinite(a.weight))
            weights[a.vertexIndex - first] += a.weight;
    }
    return weights;
}

void addForearm(Ogre::Entity* entity, unsigned short bone, ForearmShape& shape) {
    Ogre::Mesh* mesh = meshOf(entity);
    for (unsigned short i = 0; mesh && i < mesh->getNumSubMeshes(); ++i) {
        Ogre::SubMesh& submesh = *mesh->getSubMesh(i);
        BindPositions bind;
        if (!copyRigBindPositions(entity, submesh.useSharedVertices ? 0 : i + 1, bind))
            continue;
        const std::vector<float> weights =
            weightsOf(skinAssignments(*mesh, submesh), bone, bind.layout.first, bind.points.size());
        // A sleeve is blended with the hand and the upper arm.
        for (size_t j = 0; j < weights.size(); ++j)
            if (weights[j] > .2f)
                shape.add(Ogre::Vector3(
                    bind.points[j].xyz[0], bind.points[j].xyz[1], bind.points[j].xyz[2]));
    }
}
} // namespace

const ForearmShapes& WornForearms::on(const RigBody& body, const PosedSkeleton& skeleton) {
    Outfit outfit;
    for (size_t i = 0; i < skeleton.entityCount(); ++i)
        outfit.push_back(std::make_pair(skeleton.entity(i), meshOf(skeleton.entity(i))));
    if (outfit == outfit_)
        return shapes_;
    outfit_.swap(outfit);
    for (unsigned side = 0; side < 2; ++side) {
        const RigArmBones& bones = body.arms[side];
        ForearmShape& shape = shapes_.sides[side];
        shape = ForearmShape();
        if (!bones.connected())
            continue;
        shape = ForearmShape(engine.boneInverseBindPosition(bones.hand) * -1,
            engine.boneInverseBindPosition(bones.forearm) * -1);
        if (!shape.measured)
            continue;
        for (size_t i = 0; i < skeleton.entityCount(); ++i)
            addForearm(skeleton.entity(i), bones.forearm->getHandle(), shape);
        for (unsigned half = 0; half < 2; ++half) {
            const float* reach = shape.clearance[half];
            noteFormat("Forearm: arm=%u half=%u entities=%Iu least=%.4f most=%.4f", side, half,
                skeleton.entityCount(), *std::min_element(reach, reach + OKVR_FOREARM_SECTORS),
                *std::max_element(reach, reach + OKVR_FOREARM_SECTORS));
        }
    }
    return shapes_;
}
} // namespace okvr_game
