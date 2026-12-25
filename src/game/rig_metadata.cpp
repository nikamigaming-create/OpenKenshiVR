// SPDX-License-Identifier: GPL-3.0-or-later
// Read metadata from valid native resources. Never import, serialize, deform or
// retain a borrowed mesh/pose object beyond its owning callback.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <kenshi/AppearanceManager.h>
#include <ogre/OgreEntity.h>
#include <ogre/OgreMesh.h>
#include <ogre/OgrePose.h>
#include "hook.hpp"
#include "rig_metadata.hpp"
#include "rig_eye_geometry.hpp"
#include "rig_hand_geometry.hpp"
#include "environment.hpp"
#include "host.hpp"
#include "rig_identity.hpp"
#include "rig_inventory.hpp"
#include "rig_mesh_reader.hpp"
#include "rig_ogre_exports.hpp"
#include "lock.hpp"

namespace okvr_game {
namespace {
const size_t mostIdentities = 64, mostPosesLogged = 256;
const unsigned mostMorphs = 64;

AtomicFlag enabled;
SRWLOCK inventoryLock = SRWLOCK_INIT;
Ogre::Entity* (*createMorphedOriginal)(const std::string&, Ogre::Entity*, GameData*, bool) = 0;

// Only opaque identity values are retained. They are never dereferenced later.
BoundedInventory<uintptr_t> meshes(mostIdentities);
BoundedInventory<BodyIdentity> bodies(mostIdentities);
unsigned morphCalls = 0;

// True when this identity has not been reported yet.
template <class Key>
bool claim(BoundedInventory<Key>& inventory, const Key& key, const char* limitMessage) {
    InventoryAnswer answer = INVENTORY_KNOWN;
    {
        const ExclusiveLock lock(inventoryLock);
        if (enabled.get())
            answer = inventory.add(key);
    }
    if (answer == INVENTORY_LIMIT_HIT)
        noteFormat("%s", limitMessage);
    return answer == INVENTORY_NEW;
}

void logPoses(Ogre::Mesh* mesh, const char* role, unsigned call) {
    const size_t total = engine.poseCount(mesh), printed = std::min(total, mostPosesLogged);
    noteFormat("Native mesh inventory: role=%s call=%u mesh=%p poses=%Iu logged-poses=%Iu "
               "pose-truncated=%u animation-inventory=disabled name-limit=95",
        role, call, mesh, total, printed, total > printed ? 1 : 0);
    for (size_t i = 0; i < printed; ++i) {
        const Ogre::Pose* pose = engine.indexedPose(mesh, static_cast<unsigned short>(i));
        if (!pose) {
            noteFormat("Native mesh pose: mesh=%p index=%Iu missing=1", mesh, i);
            continue;
        }
        char name[96];
        const bool truncated = copyLogName(name, engine.poseName(pose));
        noteFormat("Native mesh pose: mesh=%p index=%Iu target=%u name=\"%s\" name-truncated=%u",
            mesh, i, unsigned(engine.poseTarget(pose)), name, truncated ? 1 : 0);
    }
}

Ogre::Mesh* logEntity(Ogre::Entity* entity, const char* role, unsigned call) {
    Ogre::Mesh* mesh = meshOf(entity);
    if (!mesh)
        return 0;
    char name[96];
    const bool truncated = copyLogName(name, engine.resourceName(mesh));
    const bool loaded = engine.resourceLoaded(mesh);
    noteFormat(
        "Native mesh identity: role=%s call=%u entity=%p mesh=%p name=\"%s\" name-truncated=%u "
        "loaded=%u",
        role, call, entity, mesh, name, truncated ? 1 : 0, loaded ? 1 : 0);
    if (loaded
        && claim(meshes, reinterpret_cast<uintptr_t>(mesh),
            "Native mesh inventory: 64 mesh identities reached; further inventories skipped"))
        logPoses(mesh, role, call);
    return mesh;
}

void diagnosticFailed() {
    if (enabled.set(false))
        noteFormat(
            "Native mesh inventory failed; diagnostics disabled and native behavior preserved");
}

// Follows one body through the game's morph: the source mesh before the call
// and the final mesh after it.
class MorphLineage {
public:
    explicit MorphLineage(Ogre::Entity* source) : source_(source), sourceMesh_(0), call_(0) {
        if (!enabled.get())
            return;
        call_ = nextCall();
        if (!call_)
            return;
        try {
            sourceMesh_ = logEntity(source_, "source-before-morph", call_);
        } catch (...) {
            diagnosticFailed();
        }
    }

    void finish(Ogre::Entity* result) const {
        if (!call_ || !enabled.get())
            return;
        try {
            const Ogre::Mesh* finalMesh = logEntity(result, "final-after-morph", call_);
            noteFormat("Native mesh lineage: call=%u source-entity=%p source-mesh=0x%I64x "
                       "final-entity=%p final-mesh=0x%I64x source-metadata-before-native-morph=1",
                call_, source_, reinterpret_cast<unsigned __int64>(sourceMesh_), result,
                reinterpret_cast<unsigned __int64>(finalMesh));
        } catch (...) {
            diagnosticFailed();
        }
    }

private:
    // Counts from one. Returns zero once enough calls have been observed.
    static unsigned nextCall() {
        unsigned call = 0;
        {
            const ExclusiveLock lock(inventoryLock);
            call = ++morphCalls;
        }
        if (call == mostMorphs + 1)
            noteFormat("Native mesh lineage: 64 morph calls reached; further observations skipped");
        return call <= mostMorphs ? call : 0;
    }

    Ogre::Entity* source_;
    const Ogre::Mesh* sourceMesh_;
    unsigned call_;
};

// Public SDK static method, exposed without changing the engine class layout.
struct MetadataAppearanceManager : AppearanceManager {
    using AppearanceManager::createMorphedMesh;
};

Ogre::Entity* createMorphedObserved(
    const std::string& name, Ogre::Entity* source, GameData* appearance, bool shaved) {
    observeRigEyeSource(source);
    const MorphLineage lineage(source);
    // Observe an existing native call exactly once; never invoke the factory
    // to manufacture a source resource or suppress native exceptions.
    Ogre::Entity* result = createMorphedOriginal(name, source, appearance, shaved);
    forgetRigEyes(result);
    lineage.finish(result);
    return result;
}

bool exportsAvailable() {
    return engine.entityMesh && engine.poseCount && engine.indexedPose && engine.poseName
        && engine.poseTarget && engine.resourceName && engine.resourceLoaded;
}

bool observeMorphs() {
    try {
        return hookOnce(KenshiLib::GetRealAddress(&MetadataAppearanceManager::createMorphedMesh),
            createMorphedObserved, &createMorphedOriginal);
    } catch (...) {
        return false;
    }
}
} // namespace

void initializeRigMetadata() {
    stopRigMetadata();
    initializeRigHandGeometry();
    const bool eyeReady = initializeRigEyeGeometry();
    const bool diagnostics = environmentIs("OKVR_RIG_BONE_INVENTORY", '1');
    if (!diagnostics && !eyeReady)
        return;
    if (!exportsAvailable())
        noteFormat("Native mesh inventory disabled: required public OGRE exports unavailable");
    else if (!observeMorphs())
        noteFormat("Native mesh inventory disabled: native morph observation hook unavailable");
    else if (diagnostics) {
        enabled.set(true);
        noteFormat("Native mesh metadata enabled: original source before morph and final body; no "
                   "geometry changes");
    }
}

void inventoryRigMetadata(uint64_t frame, const OkvrObjectKey& character, Ogre::Entity* body) {
    registerRigHandGeometry(frame, character, body);
    if (!enabled.get() || !body)
        return;
    try {
        const BodyIdentity identity = {character, reinterpret_cast<uintptr_t>(body)};
        if (!claim(bodies, identity,
                "Native mesh body join: 64 character/body identities reached; further "
                "observations skipped"))
            return;
        const Ogre::Mesh* mesh = logEntity(body, "selected-final-body", 0);
        noteFormat(
            "Native mesh body join: frame=%I64u character=%u,%u,%u,%u,%u body=%p mesh=0x%I64x; "
            "final-pose-count-does-not-describe-source",
            static_cast<unsigned __int64>(frame), character.type, character.container,
            character.containerSerial, character.index, character.serial, body,
            reinterpret_cast<unsigned __int64>(mesh));
    } catch (...) {
        diagnosticFailed();
    }
}

void stopRigMetadata() {
    stopRigEyeGeometry();
    stopRigHandGeometry();
    enabled.set(false);
    const ExclusiveLock lock(inventoryLock);
    meshes.clear();
    bodies.clear();
    morphCalls = 0;
}
} // namespace okvr_game
