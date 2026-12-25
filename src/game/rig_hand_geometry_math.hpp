// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cfloat>
#include <cstddef>
#include <cstring>
#include <map>
#include <set>
#include <vector>

namespace okvr_game {
inline bool handGeometryFinite(float value) {
    return value == value && value <= FLT_MAX && value >= -FLT_MAX;
}

struct HandPositionLayout {
    size_t first, count, stride, offset, readOffset, readBytes;

    HandPositionLayout() : first(0), count(0), stride(0), offset(0), readOffset(0), readBytes(0) {}
};

// Validate native ranges before multiplying or locking. Initial support is
// exactly FLOAT3; rejecting other encodings is preferable to guessing them.
inline bool checkedHandPositionLayout(size_t vertices, size_t bytes, size_t first, size_t count,
    size_t stride, size_t offset, size_t elementBytes, HandPositionLayout& result) {
    if (!count || count > 100000 || first > 100000 || stride < 12 || stride > 4096
        || elementBytes != 12 || offset > stride - 12 || first > vertices
        || count > vertices - first || first > bytes / stride)
        return false;
    const size_t start = first * stride;
    if (count > (bytes - start) / stride || count > size_t(8 * 1024 * 1024) / stride)
        return false;
    HandPositionLayout good;
    good.first = first;
    good.count = count;
    good.stride = stride;
    good.offset = offset;
    good.readOffset = start;
    good.readBytes = count * stride;
    result = good;
    return true;
}

struct HandGeometryPoint {
    float xyz[3];
};

inline bool decodeHandPositions(const std::vector<unsigned char>& bytes,
    const HandPositionLayout& layout, std::vector<HandGeometryPoint>& points) {
    // Revalidate the owned copy too; callers cannot bypass checks by supplying
    // a manually assembled layout. No unaligned float pointer is dereferenced.
    HandPositionLayout checked;
    if (!checkedHandPositionLayout(
            layout.count, bytes.size(), 0, layout.count, layout.stride, layout.offset, 12, checked)
        || bytes.size() != layout.readBytes)
        return false;
    std::vector<HandGeometryPoint> decoded(layout.count);
    for (size_t i = 0; i < layout.count; ++i) {
        memcpy(decoded[i].xyz, &bytes[i * layout.stride + layout.offset], 12);
        for (unsigned axis = 0; axis < 3; ++axis)
            if (!handGeometryFinite(decoded[i].xyz[axis]))
                return false;
    }
    points.swap(decoded);
    return true;
}

struct HandGeometryWeight {
    float total, hand[2], forearm[2];

    HandGeometryWeight() : total(0) { hand[0] = hand[1] = forearm[0] = forearm[1] = 0; }
};

inline bool addHandGeometryWeight(HandGeometryWeight& value, float weight, int side, bool forearm) {
    if (!handGeometryFinite(weight) || weight < 0 || side < -1 || side > 1)
        return false;
    const float total = value.total + weight;
    if (!handGeometryFinite(total))
        return false;
    value.total = total;
    if (side >= 0) {
        if (forearm)
            value.forearm[side] += weight;
        else
            value.hand[side] += weight;
    }
    return true;
}

struct HandGeometrySummary {
    size_t referenced, selected, weightBands[4], forearmBlended, triangles, mixedTriangles;
    size_t components, boundaryEdges, nonmanifoldEdges, degenerateTriangles, seamDuplicates;
    size_t sliceVertices[8], sliceComponents[8];
    unsigned sliceAxis;
    float minimum[3], maximum[3];

    HandGeometrySummary()
        : referenced(0), selected(0), forearmBlended(0), triangles(0), mixedTriangles(0),
          components(0), boundaryEdges(0), nonmanifoldEdges(0), degenerateTriangles(0),
          seamDuplicates(0), sliceAxis(0) {
        for (unsigned i = 0; i < 4; ++i)
            weightBands[i] = 0;
        for (unsigned i = 0; i < 8; ++i)
            sliceVertices[i] = sliceComponents[i] = 0;
        for (unsigned i = 0; i < 3; ++i) {
            minimum[i] = FLT_MAX;
            maximum[i] = -FLT_MAX;
        }
    }
};

struct HandGeometrySets {
    std::vector<size_t> parents;

    explicit HandGeometrySets(size_t count) : parents(count) {
        for (size_t i = 0; i < count; ++i)
            parents[i] = i;
    }

    size_t root(size_t value) {
        while (parents[value] != value) {
            parents[value] = parents[parents[value]];
            value = parents[value];
        }
        return value;
    }

    void join(size_t a, size_t b) {
        a = root(a);
        b = root(b);
        if (a != b)
            parents[b] = a;
    }
};

struct HandGeometryPositionLess {
    bool operator()(const HandGeometryPoint& a, const HandGeometryPoint& b) const {
        for (unsigned i = 0; i < 3; ++i) {
            if (a.xyz[i] < b.xyz[i])
                return true;
            if (a.xyz[i] > b.xyz[i])
                return false;
        }
        return false;
    }
};

inline bool validHandSkin(const std::vector<HandGeometryPoint>& points,
    const std::vector<HandGeometryWeight>& weights, const std::vector<unsigned>& indices,
    unsigned side) {
    return side < 2 && !points.empty() && points.size() <= 100000 && points.size() == weights.size()
        && !indices.empty() && indices.size() <= 600000 && indices.size() % 3 == 0;
}

// This is descriptive topology, not digit or joint identification. Native UV
// seams retain their original indices; exact coincident vertices are counted
// separately rather than silently welded into an invented anatomy.
class HandGeometrySurvey {
public:
    HandGeometrySurvey(const std::vector<HandGeometryPoint>& points,
        const std::vector<HandGeometryWeight>& weights, const std::vector<unsigned>& indices,
        unsigned side)
        : points_(points), weights_(weights), indices_(indices), side_(side), span_(0),
          selected_(points.size(), 0), slices_(points.size(), 0) {}

    bool run(HandGeometrySummary& result) {
        if (!validHandSkin(points_, weights_, indices_, side_) || !selectVertices()
            || !measureSpan())
            return false;
        sliceVertices();
        joinTriangles();
        result = summary_;
        return true;
    }

private:
    typedef std::map<std::pair<unsigned, unsigned>, size_t> EdgeUses;

    static bool validShare(float share, float total) {
        return handGeometryFinite(share) && share >= 0 && share <= total;
    }

    static bool validVertex(const HandGeometryPoint& point, const HandGeometryWeight& weight) {
        for (unsigned axis = 0; axis < 3; ++axis)
            if (!handGeometryFinite(point.xyz[axis]))
                return false;
        if (!handGeometryFinite(weight.total) || weight.total <= 0)
            return false;
        for (unsigned hand = 0; hand < 2; ++hand)
            if (!validShare(weight.hand[hand], weight.total)
                || !validShare(weight.forearm[hand], weight.total))
                return false;
        return true;
    }

    // Every vertex must be valid; only the drawn ones are measured.
    bool selectVertices() {
        std::vector<unsigned char> drawn(points_.size(), 0);
        for (size_t i = 0; i < indices_.size(); ++i) {
            if (indices_[i] >= points_.size())
                return false;
            drawn[indices_[i]] = 1;
        }
        std::set<HandGeometryPoint, HandGeometryPositionLess> positions;
        for (size_t i = 0; i < points_.size(); ++i) {
            if (!validVertex(points_[i], weights_[i]))
                return false;
            if (!drawn[i])
                continue;
            const float share = weights_[i].hand[side_] / weights_[i].total;
            countWeightBands(share);
            if (share < .5f)
                continue;
            selected_[i] = 1;
            measureVertex(points_[i], weights_[i]);
            if (!positions.insert(points_[i]).second)
                ++summary_.seamDuplicates;
        }
        return summary_.selected > 0;
    }

    void countWeightBands(float share) {
        static const float bands[] = {.25f, .5f, .75f, .95f};
        ++summary_.referenced;
        for (unsigned band = 0; band < 4; ++band)
            if (share >= bands[band])
                ++summary_.weightBands[band];
    }

    void measureVertex(const HandGeometryPoint& point, const HandGeometryWeight& weight) {
        ++summary_.selected;
        if (weight.forearm[side_] > 0)
            ++summary_.forearmBlended;
        for (unsigned axis = 0; axis < 3; ++axis) {
            summary_.minimum[axis] = std::min(summary_.minimum[axis], point.xyz[axis]);
            summary_.maximum[axis] = std::max(summary_.maximum[axis], point.xyz[axis]);
        }
    }

    bool measureSpan() {
        for (unsigned axis = 0; axis < 3; ++axis) {
            const double extent = double(summary_.maximum[axis]) - summary_.minimum[axis];
            if (extent > FLT_MAX)
                return false;
            if (extent > span_) {
                span_ = float(extent);
                summary_.sliceAxis = axis;
            }
        }
        return true;
    }

    // Eight equal slices along the longest axis.
    void sliceVertices() {
        const unsigned axis = summary_.sliceAxis;
        for (size_t i = 0; i < points_.size(); ++i) {
            if (!selected_[i])
                continue;
            const double distance = double(points_[i].xyz[axis]) - summary_.minimum[axis];
            if (span_ > 0)
                slices_[i] = static_cast<unsigned char>(
                    std::min(size_t(7), size_t(distance / double(span_) * 8)));
            ++summary_.sliceVertices[slices_[i]];
        }
    }

    void joinTriangles() {
        HandGeometrySets connected(points_.size()), connectedInSlice(points_.size());
        EdgeUses edges;
        for (size_t i = 0; i < indices_.size(); i += 3) {
            if (!countTriangle(&indices_[i]))
                continue;
            for (unsigned corner = 0; corner < 3; ++corner) {
                const unsigned from = indices_[i + corner], to = indices_[i + (corner + 1) % 3];
                connected.join(from, to);
                if (slices_[from] == slices_[to])
                    connectedInSlice.join(from, to);
                ++edges[std::make_pair(std::min(from, to), std::max(from, to))];
            }
        }
        countEdges(edges);
        for (size_t i = 0; i < points_.size(); ++i) {
            if (!selected_[i])
                continue;
            if (connected.root(i) == i)
                ++summary_.components;
            if (connectedInSlice.root(i) == i)
                ++summary_.sliceComponents[slices_[i]];
        }
    }

    // True for a real triangle that lies wholly on the hand.
    bool countTriangle(const unsigned* corners) {
        const unsigned a = corners[0], b = corners[1], c = corners[2];
        const unsigned chosen = selected_[a] + selected_[b] + selected_[c];
        if (chosen && chosen < 3)
            ++summary_.mixedTriangles;
        if (chosen != 3)
            return false;
        if (a == b || b == c || c == a) {
            ++summary_.degenerateTriangles;
            return false;
        }
        ++summary_.triangles;
        return true;
    }

    void countEdges(const EdgeUses& edges) {
        for (EdgeUses::const_iterator i = edges.begin(); i != edges.end(); ++i) {
            if (i->second == 1)
                ++summary_.boundaryEdges;
            else if (i->second > 2)
                ++summary_.nonmanifoldEdges;
        }
    }

    HandGeometrySurvey(const HandGeometrySurvey&);
    HandGeometrySurvey& operator=(const HandGeometrySurvey&);

    const std::vector<HandGeometryPoint>& points_;
    const std::vector<HandGeometryWeight>& weights_;
    const std::vector<unsigned>& indices_;
    const unsigned side_;
    float span_;
    std::vector<unsigned char> selected_, slices_;
    HandGeometrySummary summary_;
};

// Leaves the result alone and returns false when the skin is unusable.
inline bool summarizeHandGeometry(const std::vector<HandGeometryPoint>& points,
    const std::vector<HandGeometryWeight>& weights, const std::vector<unsigned>& indices,
    unsigned side, HandGeometrySummary& result) {
    return HandGeometrySurvey(points, weights, indices, side).run(result);
}
} // namespace okvr_game
