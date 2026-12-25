// SPDX-License-Identifier: GPL-3.0-or-later
#include "pack_goods.hpp"
#include <algorithm>
#include <string>

namespace okvr {
using namespace gear;

namespace {
// Kenshi's own numbering, as published in OkvrPackItem::function.
enum ItemFunction {
    NoFunction = 0,
    FirstAid = 1,
    MedicalRigging = 2,
    Food = 3,
    Container = 4,
    Weapon = 5,
    Clothing = 6,
    Blueprint = 11,
    RobotRepair = 12,
    Book = 13,
    RestrictedFood = 15,
    Ammunition = 16
};

constexpr auto wornMetal = rgb(0xb3a992), cord = rgb(0xb49a75), linen = rgb(0xc2ac88);

struct Extent {
    Vec3 low, high;
};

// Look down on floor props so a flat bundle shows its whole top, but keep
// weapons, garments and containers as they were modelled.
Vec3 faceUp(const OkvrPackItem& item, Vec3 p) {
    if (item.function == Weapon || item.function == Clothing || item.function == Container)
        return p;
    return {p.x, .43589f * p.y - .9f * p.z, .9f * p.y + .43589f * p.z};
}

Extent measure(const OkvrPackItem& item, const ItemShape& points) {
    Vec3 low = faceUp(item, points.front()), high = low;
    for (const auto& vertex : points) {
        const Vec3 p = faceUp(item, vertex);
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    return {low, high};
}

// Dark binding, old iron, a broken oxide line at the pommel.
uint32_t weaponTint(float u) {
    if (u < .035f)
        return brass;
    if (u < .255f)
        return int(u * 93) % 2 ? hide : rgb(0x896344);
    if (u < .289f)
        return brass;
    return u > .85f ? rgb(0x978274) : rgb(0xada292);
}

uint32_t modelTint(int function, float u, float v) {
    switch (function) {
    case Weapon:
        return weaponTint(u);
    case Clothing:
        return v < .18f ? rgb(0xb09870) : v > .76f ? rgb(0x917b5c) : rgb(0xd8c4a0);
    case Food:
    case RestrictedFood:
        return rgb(0xb87547);
    case FirstAid:
        return paper;
    case Container:
        return canvas;
    default:
        return rgb(0xb39564);
    }
}

// A leather keeper stretched between two slits in the lining, over whatever
// lies under one narrow strip of the item. Runs along t and stands up in z.
class Keeper {
    struct Point {
        float t, z;
    };

    float halfSpan_, width_;
    bool vertical_;
    std::vector<Point> samples_, hull_;

    void add(Vec3 p) {
        const float t = vertical_ ? p.y : p.x;
        if (std::abs(t) < halfSpan_)
            samples_.push_back({t, p.z});
    }

    // Clips the actual triangles to the strip.
    void sample(const Mesh& goods, size_t count, float center) {
        samples_.assign({{-halfSpan_, 0}, {halfSpan_, 0}});
        const float half = .5f * width_;
        auto across = [&](Vec3 p) {
            return (vertical_ ? p.x : p.y) - center;
        };
        for (size_t i = 0; i < count; i += 3)
            for (int j = 0; j < 3; ++j) {
                const Vec3 a = goods[i + j].point, b = goods[i + (j + 1) % 3].point;
                const float at = across(a), bt = across(b);
                if (std::abs(at) <= half)
                    add(a);
                for (float side : {-half, half})
                    if ((at < side && bt > side) || (at > side && bt < side))
                        add(a + (b - a) * ((side - at) / (bt - at)));
            }
    }

    // The upper convex hull touches the object even over a curved blade or
    // a pile.
    void stretch() {
        std::sort(samples_.begin(), samples_.end(),
            [](Point a, Point b) { return a.t == b.t ? a.z > b.z : a.t < b.t; });
        hull_.clear();
        for (auto p : samples_) {
            if (!hull_.empty() && p.t == hull_.back().t)
                continue;
            while (hull_.size() > 1) {
                const Point a = hull_[hull_.size() - 2], b = hull_.back();
                if ((b.z - a.z) * (p.t - b.t) > (p.z - b.z) * (b.t - a.t))
                    break;
                hull_.pop_back();
            }
            hull_.push_back(p);
        }
    }

    void segment(MeshBuilder& out, float center, Point a, Point b, uint32_t leather) const {
        auto ribbon = [&](float lo, float hi, float z0, float z1, uint32_t tint) {
            out.patch(1, 1, tint, [&](float u, float v) {
                const float t = a.t + u * (b.t - a.t);
                const float k = center + (lo + (hi - lo) * v) * width_;
                const float z = a.z + u * (b.z - a.z) + z0 + (z1 - z0) * v;
                return vertical_ ? Vec3{k, t, z} : Vec3{t, k, z};
            });
        };
        // Bound edges catch light along the darkened grain.
        ribbon(-.50f, -.41f, 0, .038f, rgb(0x9e7951));
        ribbon(-.41f, .41f, .038f, .038f, leather);
        ribbon(.41f, .50f, .038f, 0, rgb(0xac8255));
        ribbon(.50f, -.50f, 0, 0, edge);
    }

public:
    Keeper(float halfSpan, float width, bool vertical)
        : halfSpan_(halfSpan), width_(width), vertical_(vertical) {}

    // Only the first count vertices are goods; the rest are earlier keepers.
    void wrap(MeshBuilder& out, size_t count, float center, uint32_t leather) {
        sample(out.m, count, center);
        if (samples_.size() < 3)
            return;
        stretch();
        for (size_t i = 1; i < hull_.size(); ++i)
            segment(out, center, hull_[i - 1], hull_[i], leather);
    }
};
} // namespace

bool Goods::model(const OkvrPackItem& item, const ItemShape& points) {
    if (points.empty())
        return false;
    const bool weapon = item.function == Weapon, cloth = item.function == Clothing;
    const auto extent = measure(item, points);
    Vec3 size = extent.high - extent.low;
    const Vec3 middle = (extent.high + extent.low) * .5f;
    const bool turn = !cloth
        && ((size.y > size.x && item.width > item.height)
            || (size.y < size.x && item.height > item.width));
    if (turn)
        std::swap(size.x, size.y);
    if (!(size.x > .0001f && size.y > .0001f))
        return false;
    const float w = item.width - .14f, h = item.height - .14f;
    const float fit = std::min(w / size.x, h / size.y);
    const float sx = std::min(w / size.x, fit * (cloth ? 1.34f : 1.f));
    const float sy = std::min(h / size.y, fit * (weapon ? 2.18f : 1.f));
    const float sz = std::min(.85f / std::max(.001f, size.z), fit * (weapon ? 1.48f : 1.f));
    m.reserve(points.size());
    for (const auto& vertex : points) {
        Vec3 p = faceUp(item, vertex) - middle;
        if (turn)
            p = {p.y, -p.x, p.z};
        const float x = p.x * sx, y = p.y * sy, z = (p.z + size.z * .5f) * sz + .026f;
        const float u = x / item.width + .5f, v = .5f - y / item.height;
        m.push_back({{x, y, z}, u, v, modelTint(item.function, u, v), vertex.u, vertex.v});
    }
    return true;
}

void Goods::proxy(const OkvrPackItem& item) {
    const float w = item.width - .12f, h = item.height - .12f;
    const float x = w * .5f, y = h * .5f;
    switch (item.function) {
    case Weapon:
        return wrappedWeapon(w, h, 1);
    case Ammunition:
        return wrappedWeapon(w, h, 3);
    case Book:
    case Blueprint:
        return boundBook(x, y);
    case Food:
    case RestrictedFood:
        return lump(x, y, rgb(0xc17f44));
    case NoFunction:
        return lump(x, y, rgb(0x958474));
    case FirstAid:
    case MedicalRigging:
    case RobotRepair:
        return bundle(x, y, true);
    default:
        return bundle(x, y, false);
    }
}

// Wrapped haft and blade or a quiver of bolts.
void Goods::wrappedWeapon(float w, float h, int count) {
    const float x = w * .5f;
    for (int i = 0; i < count; ++i) {
        const float offset = h * ((i + .5f) / count - .5f);
        patch(6, 10, brass, [&](float u, float v) {
            const float a = 2 * pi * v;
            return Vec3{w * (u - .5f), offset + .09f * std::sin(a), .15f + .09f * std::cos(a)};
        });
        pad({-x * .69f, offset, .15f}, {x * .25f, .12f, .12f}, .07f, hide);
        pad({-x * .43f, offset, .17f}, {.05f, .26f / count, .17f}, .04f, brass);
        pad({x * .26f, offset, .15f}, {x * .68f, .17f / count, .07f}, .04f, wornMetal);
    }
}

void Goods::boundBook(float x, float y) {
    pad({0, 0, .155f}, {x - .04f, y - .04f, .12f}, .06f, paper);
    for (float cover : {.032f, .29f})
        pad({0, 0, cover}, {x, y, .03f}, .075f, hide);
    pad({-x + .09f, 0, .17f}, {.09f, y, .16f}, .045f, brass);
    pad({.05f, 0, .328f}, {x * .52f, y * .25f, .01f}, .026f, linen);
}

// Asymmetric piece of food or raw material.
void Goods::lump(float x, float y, uint32_t color) {
    patch(9, 13, color, [&](float u, float v) {
        const float a = pi * u, b = 2 * pi * v,
                    r = std::sin(a) * (.88f + .075f * std::cos(5 * b + a));
        return Vec3{x * r * std::cos(b), y * r * std::sin(b), .35f + .33f * std::cos(a)};
    });
}

void Goods::bundle(float x, float y, bool medical) {
    pad({0, 0, .20f}, {x, y, .2f}, .18f, medical ? linen : canvas);
    for (float s : {-.63f, .63f})
        pad({s * x, 0, .414f}, {.067f, y, .032f}, .04f, hide);
    if (!medical) {
        pad({0, 0, .421f}, {x, .057f, .032f}, .046f, cord);
        return;
    }
    constexpr auto cross = rgb(0xa24326);
    pad({0, 0, .413f}, {.2f, .06f, .01f}, .035f, cross);
    pad({0, 0, .413f}, {.06f, .2f, .01f}, .035f, cross);
}

float Goods::depth(float least) const {
    float deepest = least;
    for (const auto& v : m)
        deepest = std::max(deepest, v.point.z);
    return deepest;
}

// A few offset layers make the pile readable edge-on. The whole native
// stack moves as one object and the stamp always carries its exact count.
void Goods::pile(const OkvrPackItem& item, size_t budget) {
    if (item.quantity < 2 || m.empty())
        return;
    const size_t count = m.size();
    const int copies = std::clamp(int(budget / count), 1, std::min(3, item.quantity));
    if (copies == 1)
        return;
    const float height = depth(.001f);
    Mesh single;
    single.swap(m);
    m.reserve(count * copies);
    for (int i = 0; i < copies; ++i) {
        const float t = float(i) / (copies - 1) - .5f;
        for (auto v : single) {
            auto& p = v.point;
            p.x = .947f * p.x + t * std::min(item.width * .07f, .23f);
            p.y = .88f * p.y + t * std::min(item.height * .125f, .32f);
            p.z = (p.z / height + i) * 1.02f / copies;
            m.push_back(v);
        }
    }
}

void Goods::retain(const OkvrPackItem& item, bool flap) {
    if (m.empty() || (item.width == 1 && item.height == 1))
        return;
    const bool weapon = item.function == Weapon || item.function == Ammunition;
    const bool vertical = weapon ? item.width >= item.height : item.width > 2 * item.height;
    const float across = float(vertical ? item.width : item.height);
    const float halfSpan = float(vertical ? item.height : item.width) * .5f - .025f;
    const uint32_t leather = flap ? rgb(0x74472c) : hide;
    const size_t count = m.size();
    Keeper keeper(halfSpan, std::min(.23f, .098f * across), vertical);
    if (weapon && across >= 4) {
        keeper.wrap(*this, count, -.26f * across, leather);
        keeper.wrap(*this, count, .26f * across, leather);
    } else
        keeper.wrap(*this, count, (vertical ? -.19f : -.205f) * across, leather);
    for (size_t i = count; i < m.size(); ++i)
        m[i].color = withMaterial(m[i].color, RetainingLoop);
}

// A crimp on the binding, with an old dark leather tally face.
void Goods::tally(const OkvrPackItem& item) {
    if (item.quantity < 2)
        return;
    const float top = depth(0);
    const auto digits = std::to_string(item.quantity);
    const float advance = std::min(.38f, (item.width - .29f) / digits.size());
    const float w = advance * digits.size() + .16f, h = std::min(.66f, advance * 2);
    const float x = item.width * .5f - w * .5f - .08f, y = -item.height * .5f + h * .5f + .08f;
    pad({x, y, top * .5f + .017f}, {w * .45f, h * .32f, top * .5f + .017f}, .035f, brass, 8);
    pad({x, y, top + .037f}, {w * .5f, h * .5f, .032f}, .06f, edge, 12);
    for (unsigned i = 0; i < digits.size(); ++i) {
        const float digit = float(digits[i] - '0');
        const auto start = m.size();
        patch(1, 1, withMaterial(0, QuantityStamp), [&](float u, float v) {
            return Vec3{
                x - w * .5f + .08f + (i + u) * advance, y + (.5f - v) * .94f * h, top + .071f};
        });
        for (size_t j = start; j < m.size(); ++j) {
            m[j].materialU = (tallyStrip + 1 + m[j].u * 34) / packWidth;
            m[j].materialV = (6 + digit * tallyPitch + m[j].v * 56) / packHeight;
        }
    }
}

void Goods::markPacked() {
    for (auto& vertex : m) {
        const unsigned material = gearMaterial(vertex.color);
        if (material != QuantityStamp && material != RetainingLoop)
            vertex.color = withMaterial(vertex.color, PackedObject);
    }
}

void Goods::placeIn(const PackBay& bay, const OkvrPackItem& item) {
    markPacked();
    const auto rect = bay.rect(item.x, item.y, item.width, item.height);
    const float x = rect.x + .5f * rect.w, y = rect.y + .5f * rect.h;
    for (auto& vertex : m) {
        auto& p = vertex.point;
        p = {x + p.x * bay.pitch, -y + p.y * bay.pitch, p.z * bay.pitch};
        vertex.u = p.x / packWidth;
        vertex.v = -p.y / packHeight;
    }
}

void Goods::placeInHand(const OkvrPackItem& item) {
    markPacked();
    for (auto& vertex : m) {
        auto& p = vertex.point;
        p = {p.x / item.width, p.y / item.height, p.z / item.width};
        vertex.u = .5f + p.x;
        vertex.v = .5f - p.y;
    }
}
} // namespace okvr
