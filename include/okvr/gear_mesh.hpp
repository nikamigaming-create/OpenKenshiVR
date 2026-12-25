// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "math.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace okvr {
enum class Shape { Plane, Bracer, Pack, Book, Item, Slate, Case, Map };

// Stored in the alpha byte of a vertex colour. The panel shader reads the
// same numbers.
enum GearMaterial : unsigned {
    LiveSurface = 0,
    FirstIndexTab = 241,
    BakedFinish = 247,
    RetainingLoop = 248,
    QuantityStamp = 249,
    PackedObject = 250,
    PlainSolid = 255
};

constexpr unsigned gearMaterial(uint32_t color) {
    return color >> 24;
}

constexpr uint32_t withMaterial(uint32_t color, unsigned material) {
    return (color & 0xffffffu) | (material << 24);
}

struct GearVertex {
    Vec3 point;
    float u, v;
    uint32_t color;
    // Local texture coordinates are independent of lining/hit coordinates.
    // Baked finishes address their own atlas with these.
    float materialU{}, materialV{};
};

using Mesh = std::vector<GearVertex>;

// A span of a mesh which wears one of the game's own textures.
struct ItemFinish {
    unsigned first, count;
    std::string diffuse;
};

constexpr unsigned gearTabs = 6;

constexpr unsigned gearTab(unsigned material) {
    return material >= FirstIndexTab && material < FirstIndexTab + gearTabs
        ? material - FirstIndexTab + 1
        : 0;
}

const Mesh& gearMesh(Shape shape);
struct GearBounds;
const GearBounds* gearBounds(Shape shape);

// Modelled gear, built by tools/build_gear.py. Two BC3 mip chains follow:
// colour with roughness, then object-space normal with metalness.
struct GearFinish {
    unsigned size{};
    std::vector<std::vector<uint8_t>> colour, surface;
};

// Null while a shape uses the built-in fallback.
const GearFinish* gearFinish(Shape shape);
// Load once, before the first gearMesh call. Every asset is validated in
// full, and a damaged or missing one leaves only that shape on its fallback.
unsigned loadGear(const std::wstring& directory, std::string& report);
bool readGear(const std::vector<uint8_t>& bytes, Mesh& mesh, GearFinish& finish);

inline Vec3 gearCross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline float gearDot(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// The pack mesh is immutable for the life of a loadout. Reject spatially
// local batches before doing exact per-triangle tests on either hand.
struct GearBounds {
    static constexpr size_t batch = 96; // whole triangles, in original order

    struct Bound {
        Vec3 lo, hi;

        bool intersects(Vec3 o, Vec3 d, float farthest) const {
            float nearT = 0;
            auto slab = [&](float a, float b, float p, float v) {
                if (std::abs(v) < 1.e-9f)
                    return p >= a && p <= b;
                const float u = (a - p) / v, w = (b - p) / v;
                nearT = std::max(nearT, std::min(u, w));
                farthest = std::min(farthest, std::max(u, w));
                return nearT <= farthest;
            };
            return slab(lo.x, hi.x, o.x, d.x) && slab(lo.y, hi.y, o.y, d.y)
                && slab(lo.z, hi.z, o.z, d.z);
        }
    };

    const Mesh* source;
    std::vector<Bound> blocks;

    explicit GearBounds(const Mesh& mesh) : source(&mesh) {
        blocks.reserve((mesh.size() + batch - 1) / batch);
        constexpr Vec3 margin{.00005f, .00005f, .00005f};
        for (size_t start = 0; start < mesh.size(); start += batch) {
            Vec3 low = mesh[start].point, high = low;
            for (size_t j = start + 1; j < std::min(start + batch, mesh.size()); ++j) {
                const auto p = mesh[j].point;
                low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
                high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
            }
            blocks.push_back({low - margin, high + margin});
        }
    }
};

struct TriangleHit {
    float distance, b, c; // Barycentric weights of the second and third corner
    bool front;
};

inline bool rayTriangle(Vec3 origin, Vec3 direction, Vec3 a, Vec3 b, Vec3 c, TriangleHit& hit) {
    const Vec3 e = b - a, f = c - a, h = gearCross(direction, f);
    const float det = gearDot(e, h);
    if (std::abs(det) < 1.e-8f)
        return false;
    const Vec3 s = origin - a;
    hit.b = gearDot(s, h) / det;
    if (hit.b < -.00001f || hit.b > 1.00001f)
        return false;
    const Vec3 q = gearCross(s, e);
    hit.c = gearDot(direction, q) / det;
    if (hit.c < -.00001f || hit.b + hit.c > 1.00001f)
        return false;
    hit.distance = gearDot(f, q) / det;
    hit.front = det > 0;
    return true;
}

// All meshes fit this sphere.
inline bool gearSphereMissed(Vec3 origin, Vec3 ray) {
    const Vec3 closest = origin + ray * std::max(0.f, -gearDot(origin, ray) / gearDot(ray, ray));
    return gearDot(closest, closest) > 1.f;
}

// Live art seen from the front, index tabs, and anything packed.
inline bool gearResponds(uint32_t color, bool front) {
    const unsigned material = gearMaterial(color);
    return gearTab(material) || (material >= RetainingLoop && material <= PackedObject)
        || (!color && front);
}

// The exact triangles sent to both eyes are also the controller collision
// geometry. Painted leather and page backs occlude controls behind them.
inline float gearRay(Shape shape, Vec3 origin, Vec3 direction, float width, float height, float& u,
    float& v, bool includeShell = false, unsigned* tab = nullptr, const Mesh* custom = nullptr,
    const GearBounds* bounds = nullptr) {
    constexpr float reach = 10;
    auto local = [&](Vec3 a) {
        return Vec3{a.x / width, a.y / height, a.z / width};
    };
    origin = local(origin);
    direction = local(direction);
    if (gearSphereMissed(origin, direction))
        return -1;
    const auto& mesh = custom ? *custom : gearMesh(shape);
    if (!bounds && !custom)
        bounds = gearBounds(shape);
    const bool indexed = bounds && bounds->source == &mesh;
    float best = reach + 1;
    bool active = false;
    for (size_t i = 0; i + 2 < mesh.size(); i += 3) {
        if (indexed && i % GearBounds::batch == 0) {
            if (!bounds->blocks[i / GearBounds::batch].intersects(origin, direction, best)) {
                i += GearBounds::batch - 3;
                continue;
            }
        }
        const auto &a = mesh[i], &b = mesh[i + 1], &c = mesh[i + 2];
        TriangleHit hit;
        if (!rayTriangle(origin, direction, a.point, b.point, c.point, hit)
            || !(hit.distance > 0 && hit.distance < best))
            continue;
        best = hit.distance;
        active = gearResponds(a.color, hit.front);
        if (tab)
            *tab = gearTab(gearMaterial(a.color));
        u = std::clamp(a.u + hit.b * (b.u - a.u) + hit.c * (c.u - a.u), 0.f, 1.f);
        v = std::clamp(a.v + hit.b * (b.v - a.v) + hit.c * (c.v - a.v), 0.f, 1.f);
    }
    return (active || includeShell) && best <= reach ? best : -1;
}
} // namespace okvr
