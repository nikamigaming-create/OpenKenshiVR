// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gear_mesh.hpp"
#include "pack_rules.hpp"
#include <memory>
#include <string>

namespace okvr {
constexpr int packWidth = 1600, packHeight = 1120, packSpine = 700;
constexpr float flapAngle = .34906585f;
// The strip between the leaves stores the ten digits which tally tabs sample.
constexpr int tallyStrip = 690, tallyPitch = 66;

// Centres of the two sewn-in grab loops in lining coordinates.
inline Vec3 packHandle(unsigned hand) {
    return {hand ? 1715.f : -74.f, 625.f, 58.f};
}

// The same bowed leather loop is used for the mesh and a palm grip.
inline Vec3 packLoop(unsigned side, float t) {
    const auto at = packHandle(side);
    const float rise = std::pow(std::min(1.f, std::abs(2 * t - 1)), 4.f);
    return {at.x + (side ? -76.f : 76.f) * rise, at.y - (t - .5f) * 434, at.z - rise * 56};
}

struct PackRect {
    int x{}, y{}, w{}, h{};

    bool contains(int u, int v) const { return u >= x && v >= y && u < x + w && v < y + h; }
};

struct PackBay {
    unsigned section;
    PackRect bounds;
    int pitch;

    PackRect rect(int x, int y, int w, int h) const {
        return {bounds.x + x * pitch, bounds.y + y * pitch, w * pitch, h * pitch};
    }
};

struct PackDrop {
    int section = -1, x{}, y{};
    PackRect rect;
    okvr_pack::Fit fit = okvr_pack::Outside;
};

// Where everything lies on one page. Cheap, so that hands always act on the
// game's latest state.
struct PackLayout {
    OkvrPackState state{};
    std::vector<PackBay> bays;
    int lifted = -1;
    unsigned page{}, pages{};
    bool stock{}; // Somebody else's goods, in the merchant's case

    const PackBay* at(int u, int v) const;
    const PackBay* bayOf(unsigned section) const;
    int itemAt(int u, int v) const;
    PackDrop placement(unsigned index, int u, int v, float grabX, float grabY) const;
};

std::shared_ptr<const PackLayout> arrangePack(
    const OkvrPackState& state, unsigned page, int lifted, bool stock = false);

// What one layout looks like. Takes many frames to build, on any thread.
struct PackModel {
    std::shared_ptr<const PackLayout> layout;
    // A lifted item is loose, and missing from the bag.
    std::shared_ptr<const Mesh> mesh, loose;
    std::vector<ItemFinish> finishes, looseFinishes;
    std::shared_ptr<const GearBounds> bounds;
    unsigned models{}; // Items which show the game's own mesh
    // Contact shadows on the lining, at a quarter of its resolution.
    static constexpr int shadeScale = 4;
    std::vector<uint8_t> shade;

    int shadeAt(int u, int v) const {
        return shade[(v / shadeScale) * (packWidth / shadeScale) + u / shadeScale];
    }
};

std::shared_ptr<const PackModel> modelPack(std::shared_ptr<const PackLayout> layout);

// Art coordinates run along the lining. The hinged leaf bends in front of
// the open bag. Both stored models and suspended placement use this transform.
inline Vec3 packPoint(float x, float y, float z) {
    constexpr float c = .93969262f, s = .34202014f;
    if (x < packSpine) {
        const float dx = x - packSpine;
        x = packSpine + dx * c + s * z;
        z = -dx * s + z * c;
    }
    return {x / packWidth - .5f, .5f - y / packHeight, z / packWidth};
}

// The mesh under an aim ray can be several centimetres above the cells.
// Intersect the same fixed lining for both pickup offset and placement.
// Projection never changes when an intervening object is moved or lifted.
inline bool packProjection(Pose pack, float width, Pose aim, bool flap, int& x, int& y) {
    const Quat turn = flap ? yaw(flapAngle) : Quat{};
    const float spine = flap ? (float(packSpine) / packWidth - .5f) * width : 0;
    const Vec3 origin = pack.position + rotate(pack.orientation, {spine, 0, 0});
    const Quat inv = conjugate(multiply(pack.orientation, turn));
    const Vec3 p = rotate(inv, aim.position - origin);
    const Vec3 d = rotate(inv, rotate(aim.orientation, {0, 0, -1}));
    if (!(width > 0 && p.z > 0 && d.z < -.0001f))
        return false;
    const Vec3 hit = p - d * (p.z / d.z);
    const float u = .5f * packWidth + (hit.x + spine) * packWidth / width;
    const float v = .5f * packHeight - hit.y * packWidth / width;
    if (!(u >= 0 && u < packWidth && v >= 0 && v < packHeight) || (u < packSpine) != flap)
        return false;
    x = int(u);
    y = int(v);
    return true;
}
} // namespace okvr
