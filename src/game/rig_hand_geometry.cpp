// SPDX-License-Identifier: GPL-3.0-or-later
// Opt-in measurements from the selected native body's original render data.
// No geometry, binding, skin weight, animation or shadow data is changed.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstring>
#include <set>
#include <stdexcept>
#include <vector>
#include <ogre/OgreEntity.h>
#include <ogre/OgreSubEntity.h>
#include <ogre/OgreSubMesh.h>
#include <ogre/OgreMesh.h>
#include "rig_hand_geometry.hpp"
#include "rig_hand_geometry_math.hpp"
#include "environment.hpp"
#include "host.hpp"
#include "rig_identity.hpp"
#include "rig_mesh_reader.hpp"
#include "rig_ogre_exports.hpp"
#include "lock.hpp"

namespace okvr_game {
namespace {
const size_t mostBodies = 4, mostParts = 64, mostIndices = 600000;

AtomicFlag enabled;
SRWLOCK selectionLock = SRWLOCK_INIT;

struct Part {
    uintptr_t entity, mesh;
    unsigned short track;
};

struct Selection {
    uint64_t frame;
    OkvrObjectKey character;
    uintptr_t body, mesh;
    unsigned short hand[2], forearm[2];
    std::vector<Part> parts;

    Selection() : frame(0), body(0), mesh(0) {
        memset(&character, 0, sizeof(character));
        hand[0] = hand[1] = forearm[0] = forearm[1] = 65535;
    }
} selection;

struct PartIdentity {
    OkvrObjectKey character;
    uintptr_t body, mesh, part;

    bool operator<(const PartIdentity& other) const {
        if (!okvr_pack::same(character, other.character))
            return ObjectKeyLess()(character, other.character);
        if (body != other.body)
            return body < other.body;
        if (mesh != other.mesh)
            return mesh < other.mesh;
        return part < other.part;
    }
};

std::set<PartIdentity> attempted;
std::set<uintptr_t> bodies;
bool limitLogged = false;

void requireFinalBindDraw(const Selection& selected, const Part& part, Ogre::SubEntity& entity,
    const Ogre::RenderOperation& operation) {
    if (!operation.useIndexes || operation.operationType != Ogre::RenderOperation::OT_TRIANGLE_LIST
        || !operation.vertexData || !operation.indexData
        || operation.indexData->indexBuffer.isNull())
        throw std::runtime_error("Unsupported native draw kind");
    // Only the exact final resource's bind data is supported initially. A
    // different (possibly software-skinned) stream is never skinned twice.
    if (reinterpret_cast<uintptr_t>(entity.getSubMesh()) != part.mesh
        || engine.trackVertices(reinterpret_cast<Ogre::Mesh*>(selected.mesh), part.track)
            != operation.vertexData)
        throw std::runtime_error(
            "Position domain unverified: drawn data differs from final bind resource");
}

void addArmWeight(HandGeometryWeight& weight, const Selection& selected,
    const Ogre::VertexBoneAssignment& assignment) {
    int side = -1;
    bool forearm = false;
    for (unsigned hand = 0; hand < 2; ++hand) {
        if (assignment.boneIndex == selected.hand[hand])
            side = int(hand);
        else if (assignment.boneIndex == selected.forearm[hand]) {
            side = int(hand);
            forearm = true;
        }
    }
    if (!addHandGeometryWeight(weight, assignment.weight, side, forearm))
        throw std::runtime_error("Invalid native skin weight");
}

std::vector<HandGeometryWeight> readArmWeights(
    const Selection& selected, Ogre::SubMesh& submesh, const HandPositionLayout& layout) {
    std::vector<HandGeometryWeight> weights(layout.count);
    const size_t end = layout.first + layout.count;
    size_t seen = 0;
    Ogre::SubMesh::BoneAssignmentIterator assignments =
        skinAssignments(*reinterpret_cast<Ogre::Mesh*>(selected.mesh), submesh);
    while (assignments.hasMoreElements()) {
        const Ogre::VertexBoneAssignment assignment = assignments.getNext();
        if (++seen > end * 16 || assignment.vertexIndex >= end)
            throw std::runtime_error("Bone assignments exceed checked bounds");
        if (assignment.vertexIndex >= layout.first)
            addArmWeight(weights[assignment.vertexIndex - layout.first], selected, assignment);
    }
    return weights;
}

void logRegion(unsigned side, unsigned short bone, const HandGeometrySummary& summary) {
    noteFormat(
        "Native hand region: side=%u bone=%u referenced=%Iu selected-half-weight=%Iu "
        "weight-bands25,50,75,95=%Iu,%Iu,%Iu,%Iu forearm-blended=%Iu bounds-min=%.6g,%.6g,%.6g "
        "bounds-max=%.6g,%.6g,%.6g native-units=1 triangles=%Iu mixed=%Iu components=%Iu "
        "boundary-edges=%Iu nonmanifold=%Iu degenerate=%Iu exact-seam-duplicates=%Iu "
        "anatomy=unresolved",
        side, unsigned(bone), summary.referenced, summary.selected, summary.weightBands[0],
        summary.weightBands[1], summary.weightBands[2], summary.weightBands[3],
        summary.forearmBlended, summary.minimum[0], summary.minimum[1], summary.minimum[2],
        summary.maximum[0], summary.maximum[1], summary.maximum[2], summary.triangles,
        summary.mixedTriangles, summary.components, summary.boundaryEdges, summary.nonmanifoldEdges,
        summary.degenerateTriangles, summary.seamDuplicates);
    for (unsigned slice = 0; slice < 8; ++slice)
        noteFormat("Native hand slice: side=%u longest-aabb-axis=%u bin=%u/8 vertices=%Iu "
                   "raw-components=%Iu digit-identification=unproven",
            side, summary.sliceAxis, slice, summary.sliceVertices[slice],
            summary.sliceComponents[slice]);
}

void measure(const Selection& selected, const Part& part, Ogre::SubEntity& entity,
    const Ogre::RenderOperation& operation) {
    requireFinalBindDraw(selected, part, entity, operation);
    BindPositions bind;
    readBindPositions(*operation.vertexData, bind);
    if (!readableTriangles(*operation.indexData, mostIndices))
        throw std::runtime_error("Index range exceeds checked bounds");
    const std::vector<unsigned> indices = readIndices(*operation.indexData);
    const std::vector<HandGeometryWeight> weights =
        readArmWeights(selected, *entity.getSubMesh(), bind.layout);
    const OkvrObjectKey& character = selected.character;
    noteFormat(
        "Native hand geometry: frame=%I64u character=%u,%u,%u,%u,%u body=0x%I64x mesh=0x%I64x "
        "submesh=%p track=%u position-buffer=%p first=%Iu vertices=%Iu indices=%Iu stride=%Iu "
        "offset=%Iu usage=%u shadow=1 domain=final-bind-model-native-units anatomy=unresolved",
        static_cast<unsigned __int64>(selected.frame), character.type, character.container,
        character.containerSerial, character.index, character.serial,
        static_cast<unsigned __int64>(selected.body), static_cast<unsigned __int64>(selected.mesh),
        entity.getSubMesh(), unsigned(part.track), bind.buffer, bind.layout.first,
        bind.layout.count, indices.size(), bind.layout.stride, bind.layout.offset, bind.usage);
    for (unsigned side = 0; side < 2; ++side) {
        HandGeometrySummary summary;
        if (summarizeHandGeometry(bind.points, weights, indices, side, summary))
            logRegion(side, selected.hand[side], summary);
        else
            noteFormat(
                "Native hand geometry side=%u "
                "unsupported=no-valid-hand-region-or-invalid-skin-topology anatomy=unresolved",
                side);
    }
}

unsigned short boneHandle(Ogre::OldSkeletonInstance& skeleton, const char* name) {
    return skeleton.hasBone(name) ? skeleton.getBone(name)->getHandle() : 65535;
}

void selectParts(Selection& selected, Ogre::Entity& body) {
    Ogre::Mesh* mesh = meshOf(&body);
    Ogre::OldSkeletonInstance* skeleton = engine.entitySkeleton(&body);
    if (!mesh || !skeleton || !skeleton->hasBone("Bip01 L Hand")
        || !skeleton->hasBone("Bip01 R Hand"))
        return;
    selected.mesh = reinterpret_cast<uintptr_t>(mesh);
    selected.hand[0] = boneHandle(*skeleton, "Bip01 L Hand");
    selected.hand[1] = boneHandle(*skeleton, "Bip01 R Hand");
    selected.forearm[0] = boneHandle(*skeleton, "Bip01 L Forearm");
    selected.forearm[1] = boneHandle(*skeleton, "Bip01 R Forearm");
    const size_t count = std::min(body.getNumSubEntities(), mostParts);
    for (size_t i = 0; i < count; ++i) {
        Ogre::SubEntity* entity = body.getSubEntity(i);
        Ogre::SubMesh* submesh = entity->getSubMesh();
        // Body subentities preserve their native submesh ordinal.
        const Part part = {reinterpret_cast<uintptr_t>(entity),
            reinterpret_cast<uintptr_t>(submesh),
            static_cast<unsigned short>(submesh->useSharedVertices ? 0 : i + 1)};
        selected.parts.push_back(part);
    }
}

const Part* selectedPart(uint64_t frame, const Ogre::SubEntity* entity) {
    if (selection.frame != frame || !selection.mesh)
        return 0;
    for (size_t i = 0; i < selection.parts.size(); ++i)
        if (selection.parts[i].entity == reinterpret_cast<uintptr_t>(entity))
            return &selection.parts[i];
    return 0;
}

bool withinBudget(uintptr_t body) {
    return attempted.size() < mostParts && (bodies.count(body) || bodies.size() < mostBodies);
}

// Copies out the selection when this part should be measured now. Every part
// is tried once, within a fixed budget for the session.
bool claimPart(uint64_t frame, const Ogre::SubEntity* entity, Selection& selected, Part& part) {
    {
        const ExclusiveLock lock(selectionLock);
        const Part* found = selectedPart(frame, entity);
        if (!found)
            return false;
        part = *found;
        selected = selection;
        const PartIdentity identity = {selected.character, selected.body, selected.mesh, part.mesh};
        if (attempted.count(identity))
            return false;
        if (withinBudget(selected.body)) {
            attempted.insert(identity);
            bodies.insert(selected.body);
            return true;
        }
        if (limitLogged)
            return false;
        limitLogged = true;
    }
    noteFormat("Native hand geometry limit reached: further measurements skipped");
    return false;
}
} // namespace

void initializeRigHandGeometry() {
    stopRigHandGeometry();
    if (!environmentIs("OKVR_RIG_HAND_GEOMETRY", '1'))
        return;
    if (!meshReadersAvailable() || !engine.entitySkeleton) {
        noteFormat("Native hand geometry disabled: required public exports unavailable");
        return;
    }
    enabled.set(true);
    noteFormat("Native hand geometry enabled: read-only final-bind measurements, four bodies/64 "
               "submeshes maximum; no curl");
}

void registerRigHandGeometry(uint64_t frame, const OkvrObjectKey& character, Ogre::Entity* body) {
    if (!enabled.get())
        return;
    try {
        Selection selected;
        selected.frame = frame;
        selected.character = character;
        selected.body = reinterpret_cast<uintptr_t>(body);
        if (body)
            selectParts(selected, *body);
        const ExclusiveLock lock(selectionLock);
        selection = selected;
    } catch (...) {
        enabled.set(false);
        noteFormat("Native hand geometry disabled: body registration failed");
    }
}

void observeRigHandGeometry(
    uint64_t frame, Ogre::SubEntity* entity, const Ogre::RenderOperation& operation) {
    if (!enabled.get())
        return;
    Selection selected;
    Part part = {};
    try {
        if (claimPart(frame, entity, selected, part))
            measure(selected, part, *entity, operation);
    } catch (const std::exception& error) {
        noteFormat("Native hand geometry unsupported: frame=%I64u body=0x%I64x mesh=0x%I64x "
                   "submesh=0x%I64x reason=%.240s anatomy=unresolved",
            static_cast<unsigned __int64>(frame), static_cast<unsigned __int64>(selected.body),
            static_cast<unsigned __int64>(selected.mesh), static_cast<unsigned __int64>(part.mesh),
            error.what());
    } catch (...) {
        enabled.set(false);
        noteFormat("Native hand geometry disabled: native access failed; original draw preserved");
    }
}

void stopRigHandGeometry() {
    enabled.set(false);
    const ExclusiveLock lock(selectionLock);
    selection = Selection();
    attempted.clear();
    bodies.clear();
    limitLogged = false;
}
} // namespace okvr_game
