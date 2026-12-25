// SPDX-License-Identifier: GPL-3.0-or-later
// Bind the camera landmark to the native source eyelid region after the game's
// own appearance morph. No mesh, skin weight, pose, or animation is changed.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <map>
#include <string>
#include <stdexcept>
#include <ogre/OgreEntity.h>
#include <ogre/OgreMesh.h>
#include <ogre/OgreSubMesh.h>
#include <ogre/OgrePose.h>
#include <ogre/OgreOldSkeletonInstance.h>
#include <ogre/OgreOldBone.h>
#include "rig_eye_geometry.hpp"
#include "host.hpp"
#include "rig_math.hpp"
#include "rig_mesh_reader.hpp"
#include "rig_ogre_exports.hpp"
#include "lock.hpp"

namespace okvr_game {
namespace {
const size_t mostVertices = 100000;

// The vertices and indices of each submesh. A body keeps those of the race's
// mesh it was shaped from, whatever the game calls it.
typedef std::vector<std::pair<size_t, size_t>> MeshShape;

// Owned values only. The source pose and native resource are never retained.
struct EyeSource {
    unsigned short track;
    size_t first, count;
    MeshShape shape;
    std::vector<size_t> vertices;

    EyeSource() : track(0), first(0), count(0) {}
};

// The body looked out of. Its identity is only compared, never followed.
struct BodyEyes {
    const Ogre::Entity* body;
    const Ogre::Mesh* mesh;
    std::string name;
    bool measured;
    Ogre::Vector3 eyes;

    BodyEyes() : body(0), mesh(0), measured(false), eyes(Ogre::Vector3::ZERO) {}
};

AtomicFlag enabled;
SRWLOCK eyesLock = SRWLOCK_INIT;
std::map<std::string, EyeSource> sources; // By the name of the race's mesh
BodyEyes current;

bool exportsAvailable() {
    return engine.entityMesh && engine.entitySkeleton && engine.poseCount && engine.indexedPose
        && engine.poseName && engine.poseTarget && engine.poseOffsets && engine.trackVertices
        && engine.resourceName;
}

// The observed authored narrow-eyes region is eyelid geometry, unlike broad
// eye-height/size morphs which include brows/nose.
Ogre::Pose* narrowEyesPose(Ogre::Mesh* mesh) {
    const size_t count = engine.poseCount(mesh);
    if (count > 256)
        return 0;
    for (size_t i = 0; i < count; ++i) {
        Ogre::Pose* pose = engine.indexedPose(mesh, static_cast<unsigned short>(i));
        if (pose && engine.poseName(pose) == "narrow_eyes")
            return pose;
    }
    return 0;
}

MeshShape shapeOf(Ogre::Mesh* mesh) {
    MeshShape shape;
    for (unsigned short i = 0; i < mesh->getNumSubMeshes(); ++i) {
        const Ogre::SubMesh& submesh = *mesh->getSubMesh(i);
        const Ogre::VertexData* vertices =
            engine.trackVertices(mesh, submesh.useSharedVertices ? 0 : i + 1);
        shape.push_back(std::make_pair(vertices ? vertices->vertexCount : 0,
            submesh.indexData ? submesh.indexData->indexCount : 0));
    }
    return shape;
}

// Call with the lock held. Empty when no such race has been seen.
EyeSource sourceOf(const MeshShape& shape) {
    for (std::map<std::string, EyeSource>::const_iterator i = sources.begin(); i != sources.end();
        ++i)
        if (i->second.shape == shape)
            return i->second;
    return EyeSource();
}

void readEyeSource(Ogre::Entity* entity, EyeSource& result) {
    Ogre::Mesh* mesh = meshOf(entity);
    const Ogre::Pose* pose = mesh ? narrowEyesPose(mesh) : 0;
    if (!pose)
        return;
    EyeSource source;
    source.track = engine.poseTarget(pose);
    const Ogre::VertexData* data =
        source.track <= entity->getNumSubEntities() ? engine.trackVertices(mesh, source.track) : 0;
    if (!data)
        return;
    source.first = data->vertexStart;
    source.count = data->vertexCount;
    if (!source.count || source.count > mostVertices || source.first > mostVertices)
        return;
    const Ogre::Pose::VertexOffsetMap& offsets = engine.poseOffsets(pose);
    if (offsets.size() < 12 || offsets.size() > 4096)
        return;
    for (Ogre::Pose::VertexOffsetMap::const_iterator v = offsets.begin(); v != offsets.end(); ++v) {
        if (v->first < source.first || v->first - source.first >= source.count)
            return;
        source.vertices.push_back(v->first);
    }
    source.shape = shapeOf(mesh);
    result = source;
}

// Throws unless every eyelid vertex moves rigidly with the head.
void requireHeadWeights(const EyeSource& source, const std::vector<size_t>& eyelids,
    Ogre::Mesh& mesh, unsigned short head) {
    std::map<size_t, float> weights;
    for (size_t i = 0; i < eyelids.size(); ++i)
        weights[eyelids[i]] = 0;
    Ogre::SubMesh::BoneAssignmentIterator assignments = source.track
        ? mesh.getSubMesh(source.track - 1)->getBoneAssignmentIterator()
        : mesh.getBoneAssignmentIterator();
    size_t seen = 0;
    while (assignments.hasMoreElements()) {
        const Ogre::VertexBoneAssignment a = assignments.getNext();
        if (++seen > source.count * 16)
            throw std::runtime_error("final skin assignments exceed bounds");
        if (a.vertexIndex < source.first)
            continue;
        const std::map<size_t, float>::iterator eye = weights.find(a.vertexIndex - source.first);
        if (eye == weights.end())
            continue;
        if (!handGeometryFinite(a.weight) || a.weight < 0 || (a.weight > 0 && a.boneIndex != head))
            throw std::runtime_error("eye region is not rigidly bound to native Head");
        eye->second += a.weight;
    }
    for (std::map<size_t, float>::const_iterator i = weights.begin(); i != weights.end(); ++i)
        if (!(i->second >= .999f && i->second <= 1.001f))
            throw std::runtime_error("eye region has incomplete native Head weights");
}

std::vector<Ogre::Vector3> readFinalPoints(const EyeSource& source, Ogre::Entity* body) {
    BindPositions bind;
    if (!copyRigBindPositions(body, source.track, bind) || bind.layout.first != source.first
        || bind.points.size() != source.count)
        throw std::runtime_error("final bind positions unavailable or source topology changed");
    std::vector<Ogre::Vector3> points(bind.points.size());
    for (size_t i = 0; i < points.size(); ++i)
        points[i] =
            Ogre::Vector3(bind.points[i].xyz[0], bind.points[i].xyz[1], bind.points[i].xyz[2]);
    return points;
}

// Throws std::runtime_error with the reason when the body has no usable eyes.
Ogre::Vector3 measure(const EyeSource& source, Ogre::Entity* body) {
    Ogre::Mesh* mesh = meshOf(body);
    Ogre::OldSkeletonInstance* skeleton = engine.entitySkeleton(body);
    if (!mesh || !skeleton || !skeleton->hasBone("Bip01 Head")
        || source.track > mesh->getNumSubMeshes())
        throw std::runtime_error("final body has no Head bone or source submesh");
    const std::vector<Ogre::Vector3> points = readFinalPoints(source, body);
    std::vector<size_t> eyelids(source.vertices.size());
    for (size_t i = 0; i < eyelids.size(); ++i)
        eyelids[i] = source.vertices[i] - source.first;
    requireHeadWeights(source, eyelids, *mesh, skeleton->getBone("Bip01 Head")->getHandle());
    Ogre::Vector3 eyes;
    if (!nativeEyeRegion(points, eyelids, eyes))
        throw std::runtime_error("authored eye region has invalid final bounds");
    noteFormat("Native eye landmark: body=%p mesh=%p source=narrow_eyes vertices=%Iu "
               "final-bind=%.6f,%.6f,%.6f rigid-head=1 source-vertex-count-match=1",
        body, mesh, eyelids.size(), eyes.x, eyes.y, eyes.z);
    return eyes;
}

bool tryMeasure(const EyeSource& source, Ogre::Entity* body, Ogre::Vector3& eyes) {
    try {
        if (source.vertices.empty())
            throw std::runtime_error("no authored eyelids for this mesh");
        eyes = measure(source, body);
        return true;
    } catch (const std::exception& e) {
        noteFormat("Native eye landmark unavailable: %.120s: %.120s",
            engine.resourceName(meshOf(body)).c_str(), e.what());
    } catch (...) {
        noteFormat("Native eye landmark unavailable: final native geometry observation failed");
    }
    return false;
}
} // namespace

bool initializeRigEyeGeometry() {
    stopRigEyeGeometry();
    if (!exportsAvailable()) {
        noteFormat("Native eye landmark unavailable: required public exports absent");
        return false;
    }
    enabled.set(true);
    return true;
}

void observeRigEyeSource(Ogre::Entity* entity) {
    if (!enabled.get())
        return;
    try {
        const Ogre::Mesh* mesh = meshOf(entity);
        if (!mesh)
            return;
        const std::string name = engine.resourceName(mesh);
        {
            const ExclusiveLock lock(eyesLock);
            if (sources.count(name))
                return;
        }
        EyeSource source;
        readEyeSource(entity, source);
        const ExclusiveLock lock(eyesLock);
        sources[name] = source;
    } catch (...) {
        noteFormat("Native eye source unavailable: pose membership observation failed");
    }
}

void forgetRigEyes(Ogre::Entity* body) {
    const ExclusiveLock lock(eyesLock);
    if (current.body == body)
        current = BodyEyes();
}

bool rigBindEyes(Ogre::Entity* body, Ogre::Vector3& eyes) {
    if (!enabled.get() || !body)
        return false;
    try {
        BodyEyes found;
        found.body = body;
        found.mesh = meshOf(body);
        if (!found.mesh)
            return false;
        found.name = engine.resourceName(found.mesh);
        EyeSource source;
        const MeshShape shape = shapeOf(meshOf(body));
        {
            const ExclusiveLock lock(eyesLock);
            if (current.body == body && current.mesh == found.mesh && current.name == found.name) {
                eyes = current.eyes;
                return current.measured;
            }
            current = found;
            source = sourceOf(shape);
        }
        // Even a shadowed D3D11 buffer may map its context to answer a read,
        // so other threads do not wait for this.
        found.measured = tryMeasure(source, body, found.eyes);
        const ExclusiveLock lock(eyesLock);
        if (current.body == body)
            current = found;
        eyes = found.eyes;
        return found.measured;
    } catch (...) {
        return false;
    }
}

void stopRigEyeGeometry() {
    enabled.set(false);
    const ExclusiveLock lock(eyesLock);
    sources.clear();
    current = BodyEyes();
}
} // namespace okvr_game
