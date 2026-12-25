// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cmath>
#include <stdexcept>
#include <algorithm>
#include <limits>

namespace okvr {
struct Vec3 {
    float x{}, y{}, z{};
};

struct Quat {
    float x{}, y{}, z{}, w{1};
};

struct Pose {
    Vec3 position;
    Quat orientation;
};

// Row-major storage, column vectors. OGRE's public Matrix4 uses this convention.
struct Mat4 {
    float m[4][4]{};
};

struct Fov {
    float left, right, up, down;
};

inline float nativeFarMeters(float nativeFar, float unitsPerMeter, float fallback) {
    const float meters = nativeFar / unitsPerMeter;
    return std::isfinite(meters) && unitsPerMeter > 0 && meters > .04f ? meters : fallback;
}

inline Vec3 operator+(Vec3 a, Vec3 b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

inline Vec3 operator-(Vec3 a, Vec3 b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

inline Vec3 operator*(Vec3 a, float s) {
    return {a.x * s, a.y * s, a.z * s};
}

inline Quat conjugate(Quat q) {
    return {-q.x, -q.y, -q.z, q.w};
}

inline Quat multiply(Quat a, Quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

inline Vec3 rotate(Quat q, Vec3 p) {
    auto v = multiply(multiply(q, {p.x, p.y, p.z, 0}), conjugate(q));
    return {v.x, v.y, v.z};
}

inline Pose compose(Pose origin, Pose local, float unitsPerMeter = 1) {
    return {origin.position + rotate(origin.orientation, local.position * unitsPerMeter),
        multiply(origin.orientation, local.orientation)};
}

// OpenXR's grip pose is not a wrist. It lies in the middle of the closed
// palm, with -Z along the handle from the little finger to the thumb and +X
// straight through the palm (out of the left one, into the right one).
// Everything after this uses the hand itself: the wrist joint, with the
// fingers along -Z and the thumb along +Y. The palms face each other in X.
constexpr float wristBehindPalm = .080f, wristAbovePalm = .030f;

inline Pose handFromGrip(Pose grip, unsigned side, float pitch = 0) {
    const float back = side ? 1.f : -1.f;
    grip.orientation =
        multiply(grip.orientation, {std::sin(pitch * .5f), 0, 0, std::cos(pitch * .5f)});
    return compose(
        grip, {{back * wristAbovePalm, wristBehindPalm, 0}, {-.70710678f, 0, 0, .70710678f}});
}

// The same palm, seen from the hand. Reaching for a place on the body is
// judged here, where the controller really is, not at the wrist.
inline Vec3 palmPoint(unsigned side) {
    return {side ? -wristAbovePalm : wristAbovePalm, 0, -wristBehindPalm};
}

inline Mat4 view(Pose p) {
    auto q = conjugate(p.orientation);
    const float x = q.x, y = q.y, z = q.z, w = q.w;
    Mat4 r{};
    r.m[0][0] = 1 - 2 * (y * y + z * z);
    r.m[0][1] = 2 * (x * y - z * w);
    r.m[0][2] = 2 * (x * z + y * w);
    r.m[1][0] = 2 * (x * y + z * w);
    r.m[1][1] = 1 - 2 * (x * x + z * z);
    r.m[1][2] = 2 * (y * z - x * w);
    r.m[2][0] = 2 * (x * z - y * w);
    r.m[2][1] = 2 * (y * z + x * w);
    r.m[2][2] = 1 - 2 * (x * x + y * y);
    for (int i = 0; i < 3; ++i)
        r.m[i][3] =
            -(r.m[i][0] * p.position.x + r.m[i][1] * p.position.y + r.m[i][2] * p.position.z);
    r.m[3][3] = 1;
    return r;
}

inline Mat4 projection(Fov f, float nearZ, float farZ, bool zeroToOne = false) {
    const float l = std::tan(f.left), r = std::tan(f.right), u = std::tan(f.up),
                d = std::tan(f.down);
    if (!(r > l && u > d && nearZ > 0 && (farZ == 0 || farZ > nearZ)))
        throw std::invalid_argument("Invalid projection parameters");
    Mat4 m{};
    m.m[0][0] = 2 / (r - l);
    m.m[0][2] = (r + l) / (r - l);
    m.m[1][1] = 2 / (u - d);
    m.m[1][2] = (u + d) / (u - d);
    m.m[3][2] = -1;
    if (farZ == 0) {
        m.m[2][2] = -1;
        m.m[2][3] = -(zeroToOne ? nearZ : 2 * nearZ);
    } else {
        m.m[2][2] = -(zeroToOne ? farZ : farZ + nearZ) / (farZ - nearZ);
        m.m[2][3] = -(zeroToOne ? 1.f : 2.f) * farZ * nearZ / (farZ - nearZ);
    }
    return m;
}

inline Mat4 multiply(Mat4 a, Mat4 b) {
    Mat4 r{};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            for (int k = 0; k < 4; ++k)
                r.m[i][j] += a.m[i][k] * b.m[k][j];
    return r;
}

inline Mat4 inverse(const Mat4& matrix) {
    double a[4][8]{};
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col) {
            if (!std::isfinite(matrix.m[row][col]))
                throw std::invalid_argument("Non-finite matrix");
            a[row][col] = matrix.m[row][col];
            a[row][col + 4] = row == col ? 1 : 0;
        }
    for (int col = 0; col < 4; ++col) {
        int pivot = col;
        for (int row = col + 1; row < 4; ++row)
            if (std::abs(a[row][col]) > std::abs(a[pivot][col]))
                pivot = row;
        if (std::abs(a[pivot][col]) < 1e-12)
            throw std::invalid_argument("Singular view-projection matrix");
        for (int i = 0; i < 8; ++i) {
            const auto value = a[pivot][i];
            a[pivot][i] = a[col][i];
            a[col][i] = value;
        }
        const auto divisor = a[col][col];
        for (int i = 0; i < 8; ++i)
            a[col][i] /= divisor;
        for (int row = 0; row < 4; ++row)
            if (row != col) {
                const auto factor = a[row][col];
                for (int i = 0; i < 8; ++i)
                    a[row][i] -= factor * a[col][i];
            }
    }
    Mat4 result{};
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col) {
            result.m[row][col] = static_cast<float>(a[row][col + 4]);
            if (!std::isfinite(result.m[row][col]))
                throw std::invalid_argument("Matrix inverse is not representable");
        }
    return result;
}

// Cancel the affine world transforms before introducing projection. Inverting
// a projected world matrix loses near/far precision when the camera is far
// from the scene origin, leaving sky pixels clipped behind stale HDR colour.
inline Mat4 stereoClipDelta(const Mat4& centerView, const Mat4& centerProjection,
    const Mat4& worldToTracking, Pose eye, const Mat4& eyeProjection) {
    const auto centerToTracking = multiply(worldToTracking, inverse(centerView));
    const auto centerToEye = multiply(view(eye), centerToTracking);
    return multiply(multiply(eyeProjection, centerToEye), inverse(centerProjection));
}

inline Quat yaw(float angle) {
    return {0, std::sin(angle / 2), 0, std::cos(angle / 2)};
}

struct CullingFrustum {
    Fov fov;
    float nearZ, farZ;
};

// Tight perspective enclosure of both finite eye frusta in the head frame.
// Positive-depth perspective extrema occur at corners of this convex volume.
inline CullingFrustum stereoCullingFrustum(
    Pose head, const Pose (&eyes)[2], const Fov (&fovs)[2], float nearZ, float farZ) {
    if (!(nearZ > 0 && farZ > nearZ))
        throw std::invalid_argument("Invalid stereo culling depth");
    float left = std::numeric_limits<float>::infinity(), right = -left, up = right, down = left,
          minDepth = left, maxDepth = 0;
    const auto inverseHead = conjugate(head.orientation);
    for (unsigned eye = 0; eye < 2; ++eye) {
        const auto position = rotate(inverseHead, eyes[eye].position - head.position);
        const auto orientation = multiply(inverseHead, eyes[eye].orientation);
        // Also validate ordering and finite tangents through the projection API.
        projection(fovs[eye], nearZ, farZ, true);
        for (float depth : {nearZ, farZ})
            for (float x : {fovs[eye].left, fovs[eye].right})
                for (float y : {fovs[eye].down, fovs[eye].up}) {
                    const auto p = position
                        + rotate(orientation, {std::tan(x) * depth, std::tan(y) * depth, -depth});
                    const float z = -p.z;
                    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(z)
                        || z <= .00001f)
                        throw std::invalid_argument(
                            "Eye frustum cannot be enclosed by a forward center camera");
                    left = std::min(left, p.x / z);
                    right = std::max(right, p.x / z);
                    down = std::min(down, p.y / z);
                    up = std::max(up, p.y / z);
                    minDepth = std::min(minDepth, z);
                    maxDepth = std::max(maxDepth, z);
                }
    }
    // Small numerical margin; no arbitrary extra-wide field of view.
    return {{std::atan(left) - .0001f, std::atan(right) + .0001f, std::atan(up) + .0001f,
                std::atan(down) - .0001f},
        minDepth * .9999f, maxDepth * 1.0001f};
}

// Turn the origin about the actual head, preserving its world position.
inline Pose turnAboutHead(Pose origin, Vec3 localHead, float angle, float scale) {
    const Vec3 fixed = compose(origin, {localHead, {}}, scale).position;
    origin.orientation = multiply(yaw(angle), origin.orientation);
    origin.position = fixed - rotate(origin.orientation, localHead * scale);
    return origin;
}
} // namespace okvr
