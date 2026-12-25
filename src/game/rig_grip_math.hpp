// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <vector>
#include <ogre/OgreVector3.h>
#include "rig_hand_geometry_math.hpp"

namespace okvr_game {
// A virtual joint is inferred from the connected native digit branch. These
// values contain no asset indices or replacement geometry.
struct RigGripJoint {
    Ogre::Vector3 pivot, axis, normal, lateral;
    float length, maximumAngle, opposition, blendWidth;

    RigGripJoint() : length(0), maximumAngle(0), opposition(0), blendWidth(0) {}
};

// How far a vertex follows its joint. The slope is the influence's derivative
// along the joint's axis.
struct RigGripVertex {
    int joint;
    float influence, slope;

    RigGripVertex() : joint(-1), influence(0), slope(0) {}
};

struct RigGripAnatomy {
    std::vector<RigGripJoint> joints;
    std::vector<RigGripVertex> vertices;
    size_t welded;

    RigGripAnatomy() : welded(0) {}
};

inline bool gripFinite(const Ogre::Vector3& p) {
    return handGeometryFinite(p.x) && handGeometryFinite(p.y) && handGeometryFinite(p.z);
}

inline Ogre::Vector3 gripPoint(const HandGeometryPoint& p) {
    return Ogre::Vector3(p.xyz[0], p.xyz[1], p.xyz[2]);
}

// A smooth step from the joint out to one blend width along the digit.
inline float gripBlendFraction(float along, float blendWidth) {
    return std::max(0.f, std::min(1.f, along / blendWidth));
}

inline float gripBlendSlope(float fraction, float blendWidth) {
    return 6 * fraction * (1 - fraction) / blendWidth;
}

class GripRotation {
public:
    GripRotation() : cosine_(1), sine_(0) {}

    GripRotation(const Ogre::Vector3& axis, float angle)
        : axis_(axis), cosine_(std::cos(angle)), sine_(std::sin(angle)) {}

    Ogre::Vector3 operator*(const Ogre::Vector3& v) const {
        return v * cosine_ + axis_.crossProduct(v) * sine_
            + axis_ * (axis_.dotProduct(v) * (1 - cosine_));
    }

private:
    Ogre::Vector3 axis_;
    float cosine_, sine_;
};

// One vertex of the hand at one closure. The thumb first opposes about the
// palm normal; then every digit flexes about its knuckle.
class RigGripPose {
public:
    bool set(
        const RigGripAnatomy& anatomy, size_t vertex, float amount, const Ogre::Vector3& source) {
        if (vertex >= anatomy.vertices.size() || !unitInterval(amount) || !gripFinite(source))
            return false;
        const RigGripVertex& binding = anatomy.vertices[vertex];
        moved_ = binding.joint >= 0 && amount != 0;
        position_ = source;
        if (!moved_)
            return true;
        if (size_t(binding.joint) >= anatomy.joints.size() || !unitInterval(binding.influence)
            || !handGeometryFinite(binding.slope) || binding.slope < 0)
            return false;
        bend(anatomy.joints[binding.joint], binding, amount);
        return gripFinite(position_);
    }

    const Ogre::Vector3& position() const { return position_; }

    // Normals use the inverse transpose of the deformation's Jacobian and
    // tangents the Jacobian itself. Merely rotating both would shade the
    // blended knuckle incorrectly.
    bool normal(const Ogre::Vector3& source, Ogre::Vector3& result) const {
        if (!moved_)
            return keep(source, result);
        if (!bendsDirection(source))
            return false;
        Ogre::Vector3 changed = flexion_ * (opposition_ * source);
        changed -= rotatedAxis_ * (shear_.dotProduct(changed) / determinant_);
        return withLengthOf(source, changed, result);
    }

    bool tangent(const Ogre::Vector3& source, Ogre::Vector3& result) const {
        if (!moved_)
            return keep(source, result);
        if (!bendsDirection(source))
            return false;
        // Some authored degenerate UV corners carry a zero tangent/binormal.
        // Preserve that native value; inventing a basis would change shading.
        if (source.length() == 0)
            return keep(source, result);
        Ogre::Vector3 changed = flexion_ * (opposition_ * source);
        changed += shear_ * axis_.dotProduct(source);
        return withLengthOf(source, changed, result);
    }

private:
    static bool unitInterval(float value) {
        return handGeometryFinite(value) && value >= 0 && value <= 1;
    }

    static bool keep(const Ogre::Vector3& source, Ogre::Vector3& result) {
        result = source;
        return true;
    }

    static bool withLengthOf(
        const Ogre::Vector3& source, Ogre::Vector3 changed, Ogre::Vector3& result) {
        const float length = source.length();
        if (!handGeometryFinite(length) || changed.normalise() < 1e-6f || !gripFinite(changed))
            return false;
        result = changed * length;
        return true;
    }

    // Refuses a fold, where the surface would turn inside out.
    bool bendsDirection(const Ogre::Vector3& source) const {
        return gripFinite(source) && handGeometryFinite(determinant_) && determinant_ > .1f;
    }

    void bend(const RigGripJoint& joint, const RigGripVertex& binding, float amount) {
        axis_ = joint.axis;
        opposition_ = GripRotation(joint.normal, amount * binding.influence * joint.opposition);
        flexion_ = GripRotation(joint.lateral, -(amount * binding.influence * joint.maximumAngle));
        const Ogre::Vector3 opposed = opposition_ * (position_ - joint.pivot);
        const Ogre::Vector3 relative = flexion_ * opposed;
        position_ = joint.pivot + relative;
        // The Jacobian is R + shear * axis^T, where shear is the spatial
        // derivative of the rotation.
        shear_ = (joint.lateral.crossProduct(relative) * -joint.maximumAngle
                     + flexion_ * joint.normal.crossProduct(opposed) * joint.opposition)
            * (amount * binding.slope);
        rotatedAxis_ = flexion_ * (opposition_ * joint.axis);
        determinant_ = 1 + rotatedAxis_.dotProduct(shear_);
    }

    bool moved_;
    GripRotation opposition_, flexion_;
    Ogre::Vector3 position_, axis_, rotatedAxis_, shear_;
    float determinant_;
};

namespace grip_detail {
// Distal runs from the wrist to the fingers, palm out of the palm, lateral
// across the knuckles.
struct HandFrame {
    Ogre::Vector3 wrist, distal, palm, lateral;

    bool set(const Ogre::Vector3& wristPoint, const Ogre::Vector3& distalInput,
        const Ogre::Vector3& palmInput) {
        if (!gripFinite(wristPoint) || !gripFinite(distalInput) || !gripFinite(palmInput))
            return false;
        wrist = wristPoint;
        distal = distalInput;
        palm = palmInput;
        if (distal.normalise() < 1e-6f)
            return false;
        palm -= distal * distal.dotProduct(palm);
        if (palm.normalise() < 1e-6f)
            return false;
        lateral = palm.crossProduct(distal);
        return true;
    }
};

// The hand's surface with coincident seam copies welded, for analysis only.
class HandSurface {
public:
    std::vector<int> welded; // Native vertex to surface point, or -1 off the hand
    std::vector<Ogre::Vector3> points;
    std::vector<float> reach; // Distance from the wrist along the hand
    std::vector<std::set<size_t>> neighbors;
    float span;

    HandSurface() : span(0) {}

    bool build(const std::vector<HandGeometryPoint>& native,
        const std::vector<HandGeometryWeight>& weights, const std::vector<unsigned>& indices,
        unsigned side, const HandFrame& frame) {
        return weld(native, weights, side, frame) && measureSpan() && connect(indices);
    }

private:
    bool weld(const std::vector<HandGeometryPoint>& native,
        const std::vector<HandGeometryWeight>& weights, unsigned side, const HandFrame& frame) {
        std::map<HandGeometryPoint, int, HandGeometryPositionLess> known;
        welded.assign(native.size(), -1);
        for (size_t i = 0; i < native.size(); ++i) {
            const float total = weights[i].total, hand = weights[i].hand[side];
            if (!gripFinite(gripPoint(native[i])) || !handGeometryFinite(total) || total <= 0
                || !handGeometryFinite(hand) || hand < 0 || hand > total)
                return false;
            if (hand < .5f * total)
                continue;
            const int next = int(points.size());
            welded[i] = known.insert(std::make_pair(native[i], next)).first->second;
            if (welded[i] != next)
                continue;
            points.push_back(gripPoint(native[i]));
            reach.push_back((points.back() - frame.wrist).dotProduct(frame.distal));
        }
        return points.size() >= 60 && points.size() <= 4000;
    }

    bool measureSpan() {
        span = *std::max_element(reach.begin(), reach.end())
            - *std::min_element(reach.begin(), reach.end());
        return handGeometryFinite(span) && span >= 1e-5f;
    }

    bool connect(const std::vector<unsigned>& indices) {
        neighbors.resize(points.size());
        for (size_t i = 0; i < indices.size(); i += 3) {
            int corners[3];
            for (unsigned k = 0; k < 3; ++k) {
                if (indices[i + k] >= welded.size())
                    return false;
                corners[k] = welded[indices[i + k]];
            }
            if (corners[0] < 0 || corners[1] < 0 || corners[2] < 0)
                continue;
            for (unsigned k = 0; k < 3; ++k)
                joinPoints(corners[k], corners[(k + 1) % 3]);
        }
        return true;
    }

    void joinPoints(size_t a, size_t b) {
        if (a == b)
            return;
        neighbors[a].insert(b);
        neighbors[b].insert(a);
    }
};

struct FarthestFirst {
    const std::vector<float>* reach;

    explicit FarthestFirst(const std::vector<float>& r) : reach(&r) {}

    bool operator()(size_t a, size_t b) const {
        return (*reach)[a] > (*reach)[b] || ((*reach)[a] == (*reach)[b] && a < b);
    }
};

struct Digit {
    float root; // The reach at which it leaves the hand
    std::vector<size_t> points;
};

// Finds the five digits by lowering a plane from the fingertips to the wrist.
// Every digit first appears as an island of its own. Where two islands meet,
// the one with the nearer tip ends as a digit; the last one left is the longest.
class DigitSearch {
public:
    explicit DigitSearch(const HandSurface& surface)
        : surface_(surface), islands_(surface.points.size()), tip_(surface.reach),
          members_(surface.points.size()), owner_(surface.points.size(), -1) {}

    bool run() {
        const size_t count = surface_.points.size();
        std::vector<size_t> order(count);
        for (size_t i = 0; i < count; ++i)
            order[i] = i;
        std::sort(order.begin(), order.end(), FarthestFirst(surface_.reach));
        std::vector<bool> reached(count, false);
        for (size_t o = 0; o < count; ++o) {
            const size_t point = order[o];
            reached[point] = true;
            members_[point].push_back(point);
            const std::set<size_t>& touching = surface_.neighbors[point];
            for (std::set<size_t>::const_iterator n = touching.begin(); n != touching.end(); ++n)
                if (reached[*n] && !meet(point, *n))
                    return false;
        }
        return digits_.size() == 4 && wholeHand() && addLongest();
    }

    std::vector<Digit>& digits() { return digits_; }

    // Surface point to digit, or -1 on the palm.
    const std::vector<int>& owners() const { return owner_; }

private:
    bool meet(size_t point, size_t neighbor) {
        size_t taller = islands_.root(point), shorter = islands_.root(neighbor);
        if (taller == shorter)
            return true;
        if (tip_[taller] < tip_[shorter] || (tip_[taller] == tip_[shorter] && taller > shorter))
            std::swap(taller, shorter);
        const float root = surface_.reach[point];
        if (tip_[shorter] - root > .1f * surface_.span
            && (digits_.size() == 4 || !addDigit(members_[shorter], root)))
            return false;
        islands_.join(taller, shorter);
        members_[taller].insert(
            members_[taller].end(), members_[shorter].begin(), members_[shorter].end());
        members_[shorter].clear();
        return true;
    }

    // Several digit roots can meet at the same web height. Keep their terminal
    // regions disjoint regardless of edge order.
    bool addDigit(const std::vector<size_t>& candidates, float root) {
        Digit digit;
        digit.root = root;
        for (size_t i = 0; i < candidates.size(); ++i) {
            const size_t point = candidates[i];
            if (owner_[point] >= 0 || !(surface_.reach[point] > root))
                continue;
            owner_[point] = int(digits_.size());
            digit.points.push_back(point);
        }
        digits_.push_back(digit);
        return !digit.points.empty();
    }

    bool wholeHand() {
        for (size_t i = 1; i < surface_.points.size(); ++i)
            if (islands_.root(i) != islands_.root(0))
                return false;
        return true;
    }

    bool addLongest() {
        float root = -FLT_MAX;
        std::vector<size_t> all(surface_.points.size());
        for (size_t i = 0; i < all.size(); ++i)
            all[i] = i;
        for (size_t d = 0; d < digits_.size(); ++d)
            root = std::max(root, digits_[d].root);
        return addDigit(all, root);
    }

    DigitSearch(const DigitSearch&);
    DigitSearch& operator=(const DigitSearch&);

    const HandSurface& surface_;
    HandGeometrySets islands_;
    std::vector<float> tip_; // By island root, the reach of its farthest point
    std::vector<std::vector<size_t>> members_;
    std::vector<int> owner_;
    std::vector<Digit> digits_;
};

// The digit that branches closest to the wrist, provided it does so clearly.
inline bool findThumb(const std::vector<Digit>& digits, float span, size_t& thumb) {
    thumb = 0;
    for (size_t d = 1; d < digits.size(); ++d)
        if (digits[d].root < digits[thumb].root)
            thumb = d;
    for (size_t d = 0; d < digits.size(); ++d)
        if (d != thumb && digits[d].root - digits[thumb].root < .1f * span)
            return false;
    return true;
}

// Measures the joint at the base of one digit.
class JointFit {
public:
    JointFit(const HandSurface& surface, const HandFrame& frame)
        : surface_(surface), frame_(frame) {}

    bool run(Digit& digit, const std::vector<int>& owners, bool thumb, RigGripJoint& joint) const {
        if (digit.points.size() < 12 || digit.points.size() > 400)
            return false;
        const std::vector<size_t> base = basePoints(digit, owners);
        if (base.size() < 3 || base.size() > 32)
            return false;
        std::sort(digit.points.begin(), digit.points.end(), FarthestFirst(surface_.reach));
        if (!aim(base, digit.points, joint) || !measureLength(base, digit.points, joint))
            return false;
        limit(thumb, joint);
        return widenBlend(digit.points, joint);
    }

private:
    // The digit's points that touch the rest of the hand.
    std::vector<size_t> basePoints(const Digit& digit, const std::vector<int>& owners) const {
        std::vector<size_t> base;
        for (size_t i = 0; i < digit.points.size(); ++i) {
            const size_t point = digit.points[i];
            const std::set<size_t>& touching = surface_.neighbors[point];
            for (std::set<size_t>::const_iterator n = touching.begin(); n != touching.end(); ++n)
                if (owners[*n] != owners[point]) {
                    base.push_back(point);
                    break;
                }
        }
        return base;
    }

    Ogre::Vector3 mean(const std::vector<size_t>& points, size_t count) const {
        Ogre::Vector3 sum = Ogre::Vector3::ZERO;
        for (size_t i = 0; i < count; ++i)
            sum += surface_.points[points[i]];
        sum /= float(count);
        return sum;
    }

    bool aim(const std::vector<size_t>& base, const std::vector<size_t>& farthestFirst,
        RigGripJoint& joint) const {
        joint.pivot = mean(base, base.size());
        joint.normal = frame_.palm;
        joint.axis = mean(farthestFirst, 4) - joint.pivot;
        joint.axis -= frame_.palm * joint.axis.dotProduct(frame_.palm);
        if (joint.axis.normalise() < 1e-6f || joint.axis.dotProduct(frame_.distal) < .65f)
            return false;
        joint.lateral = frame_.palm.crossProduct(joint.axis);
        return true;
    }

    float along(const RigGripJoint& joint, size_t point) const {
        return (surface_.points[point] - joint.pivot).dotProduct(joint.axis);
    }

    // Moves the pivot back to the nearest base point, then measures from it.
    bool measureLength(const std::vector<size_t>& base, const std::vector<size_t>& points,
        RigGripJoint& joint) const {
        float nearest = FLT_MAX;
        for (size_t i = 0; i < base.size(); ++i)
            nearest = std::min(nearest, along(joint, base[i]));
        joint.pivot += joint.axis * nearest;
        for (size_t i = 0; i < points.size(); ++i)
            joint.length = std::max(joint.length, along(joint, points[i]));
        return !(joint.length < .1f * surface_.span || joint.length > .6f * surface_.span);
    }

    // Limited MCP flexion adds closure to the authored, already curved digits.
    // Thumb opposition is toward the other measured branches.
    void limit(bool thumb, RigGripJoint& joint) const {
        joint.maximumAngle = thumb ? .65f : 1.05f;
        if (!thumb)
            return;
        const bool lateralSide = (joint.pivot - frame_.wrist).dotProduct(frame_.lateral) > 0;
        joint.opposition = lateralSide ? -.8f : .8f;
    }

    // Widen the source-derived proximal transition until its Jacobian remains
    // positive for every source vertex across the full curl range.
    bool widenBlend(const std::vector<size_t>& points, RigGripJoint& joint) const {
        joint.blendWidth = joint.length * .22f;
        for (unsigned attempt = 0; attempt < 40 && joint.blendWidth <= joint.length * 4;
            ++attempt) {
            if (!folds(points, joint))
                return true;
            joint.blendWidth *= 1.15f;
        }
        return false;
    }

    // In this orthonormal basis det(J)=1-a*slope*(bend*cos(opposition*a*w)*n
    // +opposition*l). Bound cos over a,w in [0,1], not a few sampled poses.
    bool folds(const std::vector<size_t>& points, const RigGripJoint& joint) const {
        for (size_t i = 0; i < points.size(); ++i) {
            const Ogre::Vector3 delta = surface_.points[points[i]] - joint.pivot;
            const float fraction =
                gripBlendFraction(delta.dotProduct(joint.axis), joint.blendWidth);
            const float slope = gripBlendSlope(fraction, joint.blendWidth),
                        n = delta.dotProduct(frame_.palm), l = delta.dotProduct(joint.lateral);
            const float bound = std::max(0.f,
                joint.maximumAngle * n * (n >= 0 ? 1.f : std::cos(std::fabs(joint.opposition)))
                    + joint.opposition * l);
            if (slope * bound > .85f)
                return true;
        }
        return false;
    }

    JointFit& operator=(const JointFit&);

    const HandSurface& surface_;
    const HandFrame& frame_;
};

// A digit must be skinned to the hand alone, or it would tear when it bends.
inline bool bindVertex(const HandGeometryPoint& point, const HandGeometryWeight& weight,
    unsigned side, int digit, const RigGripJoint& joint, RigGripVertex& vertex) {
    if (weight.hand[side] < .95f * weight.total)
        return false;
    const float fraction = gripBlendFraction(
        (gripPoint(point) - joint.pivot).dotProduct(joint.axis), joint.blendWidth);
    vertex.joint = digit;
    vertex.influence = fraction * fraction * (3 - 2 * fraction);
    vertex.slope = gripBlendSlope(fraction, joint.blendWidth);
    return true;
}
} // namespace grip_detail

// Infer exactly five connected terminal branches from the native hand skin
// region. Every output remains indexed to the original, unchanged native
// topology. Leaves the result alone and returns false for any other hand.
inline bool buildRigGripAnatomy(const std::vector<HandGeometryPoint>& points,
    const std::vector<HandGeometryWeight>& weights, const std::vector<unsigned>& indices,
    unsigned side, const Ogre::Vector3& wrist, const Ogre::Vector3& distal,
    const Ogre::Vector3& palm, RigGripAnatomy& result) {
    grip_detail::HandFrame frame;
    grip_detail::HandSurface surface;
    if (!validHandSkin(points, weights, indices, side) || !frame.set(wrist, distal, palm)
        || !surface.build(points, weights, indices, side, frame))
        return false;
    grip_detail::DigitSearch search(surface);
    size_t thumb = 0;
    if (!search.run() || !grip_detail::findThumb(search.digits(), surface.span, thumb))
        return false;
    RigGripAnatomy anatomy;
    anatomy.welded = surface.points.size();
    anatomy.joints.resize(search.digits().size());
    const grip_detail::JointFit fit(surface, frame);
    for (size_t d = 0; d < anatomy.joints.size(); ++d)
        if (!fit.run(search.digits()[d], search.owners(), d == thumb, anatomy.joints[d]))
            return false;
    anatomy.vertices.resize(points.size());
    for (size_t i = 0; i < points.size(); ++i) {
        const int digit = surface.welded[i] < 0 ? -1 : search.owners()[surface.welded[i]];
        if (digit >= 0
            && !grip_detail::bindVertex(
                points[i], weights[i], side, digit, anatomy.joints[digit], anatomy.vertices[i]))
            return false;
    }
    result = anatomy;
    return true;
}
} // namespace okvr_game
