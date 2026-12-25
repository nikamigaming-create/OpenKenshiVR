// SPDX-License-Identifier: GPL-3.0-or-later
// Candidate closure of the native hand mesh. Original resources are never
// written: one selected body's draw receives owned vertex-stream substitutes.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstring>
#include <stdexcept>
#include <ogre/OgreEntity.h>
#include <ogre/OgreSubEntity.h>
#include <ogre/OgreSubMesh.h>
#include <ogre/OgreMesh.h>
#include <ogre/OgreHardwareBufferManager.h>
#include "rig_grip.hpp"
#include "rig_grip_math.hpp"
#include "environment.hpp"
#include "host.hpp"
#include "rig_mesh_reader.hpp"
#include "rig_ogre_exports.hpp"

namespace okvr_game {
namespace {
const size_t mostParts = 64, mostDraws = 16;
const size_t mostVertices = 100000, mostIndices = 600000;
const size_t streamBudget = 32 * 1024 * 1024;

bool enabled = false;

struct Part {
    Ogre::SubEntity* entity;
    unsigned short track;
};

// The body whose hands close this frame.
struct Selection {
    uint64_t frame;
    Ogre::Entity* body;
    Ogre::MeshPtr mesh;
    RigGripHand hands[2];
    std::vector<Part> parts;

    Selection() : frame(0), body(0) {}
} selection;

enum ElementRole { ROLE_POSITION, ROLE_NORMAL, ROLE_TANGENT };

struct Element {
    ElementRole role;
    size_t stream, offset;
};

struct Stream {
    unsigned short source;
    size_t stride;
    std::vector<unsigned char> original, posed;
    Ogre::HardwareVertexBufferSharedPtr native, owned;
};

// One native draw with its own copy of the vertex streams that a closing hand
// changes. It stays invalid when the native data is unsupported.
class ClosingDraw {
public:
    explicit ClosingDraw(const Ogre::MeshPtr& mesh)
        : mesh_(mesh), source_(0), owned_(0), indexStart_(0), indexCount_(0), valid_(false),
          frame_(0) {
        applied_[0] = applied_[1] = -1;
    }

    ~ClosingDraw() { delete owned_; }

    // Throws std::runtime_error with the reason when this draw is unsupported.
    void build(const Part& part, const Ogre::RenderOperation& operation);
    // False once the native draw no longer uses the resources this one copied.
    bool matches(const Ogre::RenderOperation& operation) const;
    // Throws when a vertex cannot be posed; the owned buffers stay untouched.
    void pose(uint64_t frame, const RigGripHand (&hands)[2]);
    void discard();
    size_t retainedBytes() const;

    Ogre::VertexData* vertices() const { return owned_; }

private:
    ClosingDraw(const ClosingDraw&);
    ClosingDraw& operator=(const ClosingDraw&);

    void readAnatomy(const Part& part, const Ogre::IndexData& indexData);
    void copyStreams();
    size_t streamFor(unsigned short source);
    void createOwnedStreams();
    void poseVertex(size_t vertex, const RigGripAnatomy& anatomy, float amount);

    Ogre::MeshPtr mesh_; // Retained so that its address cannot be reused
    Ogre::VertexData* source_;
    Ogre::VertexData* owned_;
    Ogre::HardwareIndexBufferSharedPtr indices_;
    size_t indexStart_, indexCount_;
    std::vector<Stream> streams_;
    std::vector<Element> elements_;
    RigGripAnatomy anatomy_[2];
    std::vector<HandGeometryPoint> positions_;
    float applied_[2];
    bool valid_;
    uint64_t frame_;
};

struct DrawKey {
    Ogre::SubEntity* part;
    Ogre::VertexData* data;

    bool operator<(const DrawKey& b) const {
        if (part != b.part)
            return std::less<Ogre::SubEntity*>()(part, b.part);
        return std::less<Ogre::VertexData*>()(data, b.data);
    }
};

// The draws of one body. Selecting another body retires them all.
struct DrawCache {
    typedef std::map<DrawKey, ClosingDraw*> Draws;
    Ogre::Entity* body;
    Ogre::Mesh* mesh;
    Draws draws;

    DrawCache() : body(0), mesh(0) {}

    void clear() {
        for (Draws::iterator i = draws.begin(); i != draws.end(); ++i)
            delete i->second;
        draws.clear();
        body = 0;
        mesh = 0;
    }

    void select(Ogre::Entity* newBody, Ogre::Mesh* newMesh) {
        if (body == newBody && mesh == newMesh)
            return;
        clear();
        body = newBody;
        mesh = newMesh;
    }

    size_t retainedBytes() const {
        size_t bytes = 0;
        for (Draws::const_iterator i = draws.begin(); i != draws.end(); ++i)
            bytes += i->second->retainedBytes();
        return bytes;
    }
} cache;

std::vector<HandGeometryWeight> readHandWeights(Ogre::SubMesh& submesh, size_t vertices) {
    std::vector<HandGeometryWeight> weights(vertices);
    Ogre::SubMesh::BoneAssignmentIterator assignments = skinAssignments(*selection.mesh, submesh);
    size_t assigned = 0;
    while (assignments.hasMoreElements()) {
        const Ogre::VertexBoneAssignment a = assignments.getNext();
        if (++assigned > vertices * 16 || a.vertexIndex >= vertices)
            throw std::runtime_error("skin assignment range unsupported");
        int side = -1;
        for (unsigned hand = 0; hand < 2; ++hand)
            if (a.boneIndex == selection.hands[hand].bone)
                side = int(hand);
        if (!addHandGeometryWeight(weights[a.vertexIndex], a.weight, side, false))
            throw std::runtime_error("skin assignment invalid");
    }
    return weights;
}

void requireBindTriangles(const Part& part, const Ogre::RenderOperation& operation) {
    const Ogre::VertexData* data = operation.vertexData;
    if (!operation.useIndexes || operation.operationType != Ogre::RenderOperation::OT_TRIANGLE_LIST
        || !data || !operation.indexData || operation.indexData->indexBuffer.isNull()
        || data->vertexStart || !data->vertexCount || data->vertexCount > mostVertices
        || selection.mesh->getVertexDataByTrackHandle(part.track) != data)
        throw std::runtime_error("not exact final bind triangle data");
}

void ClosingDraw::build(const Part& part, const Ogre::RenderOperation& operation) {
    requireBindTriangles(part, operation);
    source_ = operation.vertexData;
    readAnatomy(part, *operation.indexData);
    copyStreams();
    createOwnedStreams();
    indices_ = operation.indexData->indexBuffer;
    indexStart_ = operation.indexData->indexStart;
    indexCount_ = operation.indexData->indexCount;
    valid_ = true;
    noteFormat("Native grip candidate: body=%p track=%u vertices=%Iu welded=%Iu,%Iu joints=%Iu,%Iu "
               "source=final-bind owned-streams=%Iu original-resources-unchanged=1",
        selection.body, unsigned(part.track), source_->vertexCount, anatomy_[0].welded,
        anatomy_[1].welded, anatomy_[0].joints.size(), anatomy_[1].joints.size(), streams_.size());
}

void ClosingDraw::readAnatomy(const Part& part, const Ogre::IndexData& indexData) {
    BindPositions bind;
    if (!copyRigBindPositions(selection.body, part.track, bind) || bind.layout.first
        || bind.points.size() != source_->vertexCount)
        throw std::runtime_error("final bind positions unavailable");
    positions_.swap(bind.points);
    if (!readableTriangles(indexData, mostIndices))
        throw std::runtime_error("index range unsupported");
    const std::vector<unsigned> indices = readIndices(indexData);
    const std::vector<HandGeometryWeight> weights =
        readHandWeights(*part.entity->getSubMesh(), source_->vertexCount);
    for (unsigned side = 0; side < 2; ++side) {
        const RigGripHand& hand = selection.hands[side];
        if (!hand.valid
            || !buildRigGripAnatomy(positions_, weights, indices, side, hand.wrist, hand.distal,
                hand.palm, anatomy_[side]))
            throw std::runtime_error("native five-digit anatomy unsupported");
    }
}

void ClosingDraw::copyStreams() {
    static const struct {
        Ogre::VertexElementSemantic semantic;
        ElementRole role;
        bool required;
    } wanted[] = {{Ogre::VES_POSITION, ROLE_POSITION, true}, {Ogre::VES_NORMAL, ROLE_NORMAL, true},
        {Ogre::VES_TANGENT, ROLE_TANGENT, false}, {Ogre::VES_BINORMAL, ROLE_TANGENT, false}};

    for (unsigned i = 0; i < 4; ++i) {
        const Ogre::VertexElement* item =
            source_->vertexDeclaration->findElementBySemantic(wanted[i].semantic, 0);
        if (!item && wanted[i].required)
            throw std::runtime_error("position or normal missing");
        if (!item)
            continue;
        const Ogre::VertexElementType type = engine.elementType(item);
        // Native human tangents are FLOAT4: XYZ is a direction and W stores
        // handedness. A positive-Jacobian deformation preserves that W byte
        // sequence along with every UV/colour/skin element in this stream.
        const bool withHandedness =
            type == Ogre::VET_FLOAT4 && wanted[i].semantic == Ogre::VES_TANGENT;
        if (type != Ogre::VET_FLOAT3 && !withHandedness)
            throw std::runtime_error("direction or position encoding unsupported");
        const Element element = {
            wanted[i].role, streamFor(engine.elementSource(item)), engine.elementOffset(item)};
        const size_t stride = streams_[element.stream].stride, bytes = withHandedness ? 16 : 12;
        if (stride < bytes || element.offset > stride - bytes)
            throw std::runtime_error("element exceeds stream");
        elements_.push_back(element);
    }
}

size_t ClosingDraw::streamFor(unsigned short source) {
    for (size_t i = 0; i < streams_.size(); ++i)
        if (streams_[i].source == source)
            return i;
    Stream stream;
    stream.source = source;
    stream.stride = 0;
    if (!copyRigBindStream(*source_, source, stream.original, stream.stride))
        throw std::runtime_error("readable complete bind stream required");
    if (cache.retainedBytes() + stream.original.size() > streamBudget)
        throw std::runtime_error("owned grip stream budget exceeded");
    stream.native = source_->vertexBufferBinding->getBuffer(source);
    streams_.push_back(stream);
    return streams_.size() - 1;
}

void ClosingDraw::createOwnedStreams() {
    owned_ = source_->clone(false);
    if (!owned_)
        throw std::runtime_error("native vertex clone unavailable");
    for (size_t i = 0; i < streams_.size(); ++i) {
        Stream& stream = streams_[i];
        stream.owned = Ogre::HardwareBufferManager::getSingleton().createVertexBuffer(stream.stride,
            source_->vertexCount, Ogre::HardwareBuffer::HBU_DYNAMIC_WRITE_ONLY_DISCARDABLE, false);
        stream.owned->writeData(0, stream.original.size(), &stream.original[0], true);
        owned_->vertexBufferBinding->setBinding(stream.source, stream.owned);
    }
}

bool ClosingDraw::matches(const Ogre::RenderOperation& operation) const {
    if (!valid_ || !operation.indexData
        || operation.indexData->indexBuffer.getPointer() != indices_.getPointer()
        || operation.indexData->indexStart != indexStart_
        || operation.indexData->indexCount != indexCount_)
        return false;
    for (size_t i = 0; i < streams_.size(); ++i)
        if (source_->vertexBufferBinding->getBuffer(streams_[i].source).getPointer()
            != streams_[i].native.getPointer())
            return false;
    return true;
}

void ClosingDraw::pose(uint64_t frame, const RigGripHand (&hands)[2]) {
    if (frame_ == frame)
        return;
    if (applied_[0] != hands[0].amount || applied_[1] != hands[1].amount) {
        for (size_t i = 0; i < streams_.size(); ++i)
            streams_[i].posed = streams_[i].original;
        for (unsigned side = 0; side < 2; ++side) {
            if (hands[side].amount == 0)
                continue;
            for (size_t vertex = 0; vertex < positions_.size(); ++vertex)
                if (anatomy_[side].vertices[vertex].joint >= 0)
                    poseVertex(vertex, anatomy_[side], hands[side].amount);
        }
        // Publish only after every CPU result is valid. These writes touch owned
        // buffers only; a failure leaves the original operation available.
        for (size_t i = 0; i < streams_.size(); ++i)
            streams_[i].owned->writeData(0, streams_[i].posed.size(), &streams_[i].posed[0], true);
        applied_[0] = hands[0].amount;
        applied_[1] = hands[1].amount;
    }
    frame_ = frame;
}

void ClosingDraw::poseVertex(size_t vertex, const RigGripAnatomy& anatomy, float amount) {
    RigGripPose closed;
    bool valid = closed.set(anatomy, vertex, amount, gripPoint(positions_[vertex]));
    for (size_t i = 0; valid && i < elements_.size(); ++i) {
        const Element& element = elements_[i];
        Stream& stream = streams_[element.stream];
        const size_t at = vertex * stream.stride + element.offset;
        Ogre::Vector3 from, to = closed.position();
        memcpy(&from.x, &stream.original[at], 12);
        if (element.role == ROLE_NORMAL)
            valid = closed.normal(from, to);
        else if (element.role == ROLE_TANGENT)
            valid = closed.tangent(from, to);
        memcpy(&stream.posed[at], &to.x, 12);
    }
    if (!valid)
        throw std::runtime_error("nonfinite or folded deformation rejected");
}

void ClosingDraw::discard() {
    valid_ = false;
    delete owned_;
    owned_ = 0;
    streams_.clear();
    positions_.clear();
    elements_.clear();
    anatomy_[0] = anatomy_[1] = RigGripAnatomy();
}

size_t ClosingDraw::retainedBytes() const {
    size_t bytes = 0;
    for (size_t i = 0; i < streams_.size(); ++i)
        bytes += streams_[i].original.size();
    return bytes;
}

const Part* selectedPart(const Ogre::SubEntity* entity) {
    for (size_t i = 0; i < selection.parts.size(); ++i)
        if (selection.parts[i].entity == entity)
            return &selection.parts[i];
    return 0;
}

void selectBody(uint64_t frame, Ogre::Entity* body, const RigGripHand (&hands)[2]) {
    selection.frame = frame;
    selection.mesh = body->getMesh();
    // Registration occurs once before rendering. Retire the previous
    // selected identity at this boundary rather than accumulating bodies.
    cache.select(body, selection.mesh.getPointer());
    for (unsigned side = 0; side < 2; ++side) {
        if (!(hands[side].amount >= 0 && hands[side].amount <= 1))
            return;
        selection.hands[side] = hands[side];
    }
    const size_t count = body->getNumSubEntities();
    if (count > mostParts)
        return;
    for (size_t i = 0; i < count; ++i) {
        Ogre::SubEntity* entity = body->getSubEntity(i);
        const Part part = {entity,
            static_cast<unsigned short>(entity->getSubMesh()->useSharedVertices ? 0 : i + 1)};
        selection.parts.push_back(part);
    }
    selection.body = body;
}
} // namespace

void initializeRigGrip() {
    stopRigGrip();
    // Fingers follow the controller. Set to 0 to keep the authored open hand.
    if (environmentIs("OKVR_RIG_HAND_CURL", '0'))
        return;
    if (!engine.elementSource || !engine.elementOffset || !engine.elementType || !engine.indexCount
        || !engine.indexType) {
        noteFormat("Native grip disabled: required public accessors unavailable");
        return;
    }
    enabled = true;
    noteFormat("Native grip enabled: source-derived digit branches; owned render streams");
}

void registerRigGrip(uint64_t frame, Ogre::Entity* body, const RigGripHand (&hands)[2]) {
    resetRigGripFrame();
    if (!enabled || !body)
        return;
    try {
        selectBody(frame, body, hands);
    } catch (...) {
        resetRigGripFrame();
        noteFormat("Native grip candidate registration rejected");
    }
}

void applyRigGripOperation(
    uint64_t frame, Ogre::SubEntity* entity, Ogre::RenderOperation& operation) {
    if (!enabled || !selection.body || frame != selection.frame)
        return;
    const Part* part = selectedPart(entity);
    if (!part)
        return;
    const DrawKey key = {entity, operation.vertexData};
    ClosingDraw* draw = 0;
    try {
        const DrawCache::Draws::iterator found = cache.draws.find(key);
        if (found != cache.draws.end())
            draw = found->second;
        else {
            if (cache.draws.size() >= mostDraws)
                return;
            draw = new ClosingDraw(selection.mesh);
            cache.draws[key] = draw;
            draw->build(*part, operation);
        }
        if (!draw->matches(operation))
            return;
        draw->pose(frame, selection.hands);
        operation.vertexData = draw->vertices();
    } catch (const std::exception& error) {
        if (draw)
            draw->discard();
        noteFormat(
            "Native grip candidate unavailable: %.220s; original draw preserved", error.what());
    } catch (...) {
        if (draw)
            draw->discard();
        noteFormat("Native grip candidate unavailable: native operation rejected; original draw "
                   "preserved");
    }
}

bool rigGripEnabled() {
    return enabled;
}

void resetRigGripFrame() {
    selection = Selection();
}

void stopRigGrip() {
    enabled = false;
    resetRigGripFrame();
    cache.clear();
}
} // namespace okvr_game
