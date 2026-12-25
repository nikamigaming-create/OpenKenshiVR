// SPDX-License-Identifier: GPL-3.0-or-later
#include "pack_bag.hpp"

namespace okvr {
using namespace gear;

namespace {
constexpr auto khaki = rgb(0x877656), suede = rgb(0x724832), rope = rgb(0xb29b71),
               thread = rgb(0xb49a75);
// Straps cross the main compartment on both sides of its centre line.
constexpr float mainCentre = 1165, strapOffset = 296;
} // namespace

void Bag::panel(float x, float y, float z, float w, float h, float d, float r, uint32_t color) {
    const int segments = std::max(w, h) < 160 ? 12 : std::min(w, h) < 80 ? 16 : 32;
    pad({x, -y, z}, {w * .5f, h * .5f, d * .5f}, r, color, segments);
}

void Bag::trim(float left, float right, float y, float z, float r, uint32_t color) {
    tube(12, 8, r, color, [&](float t) {
        return Vec3{left + (right - left) * t, -y + std::sin(t * 6.28f) * r * .22f, z};
    });
}

void Bag::sideTrim(float x, float top, float bottom, float z, float r, uint32_t color) {
    tube(14, 8, r, color, [&](float t) {
        return Vec3{x + r * .35f * std::sin(t * 9), -top - (bottom - top) * t, z};
    });
}

void Bag::buckle(float x, float y, float z, float size) {
    panel(x, y, z, 1.12f * size, .82f * size, 14, 12, brass);
    panel(x, y, z + 8, .81f * size, .52f * size, 6, 7, edge);
    panel(x, y, z + 12, .15f * size, .67f * size, 5, 4, brass);
}

void Bag::lining() {
    // Separate halves preserve the hinge and flat square cells.
    for (auto span : {std::pair<float, float>{0.f, 688.f}, {728.f, 1600.f}}) {
        const size_t first = m.size();
        patch(1, 1, 0, [&](float u, float v) {
            return Vec3{span.first + u * (span.second - span.first), -packHeight * v, 0};
        });
        for (size_t i = first; i < m.size(); ++i)
            m[i].u = m[i].point.x / packWidth;
    }
}

void Bag::shell() {
    body();
    openingLips();
    hingeLacing();
    bedroll();
    for (float side : {-1.f, 1.f})
        bedrollStrap(side);
    bellowsPocket();
    cornerClasps();
    handles();
    back();
}

// Gusseted main bag and a thin leather equipment flap on the hinge.
void Bag::body() {
    panel(1162, 557, -208, 927, 1198, 342, 114, khaki);
    panel(1162, 557, -51, 933, 1176, 97, 70, edge);
    panel(339, 555, -37, 734, 1164, 66, 51, hide);
    panel(340, 559, -10, 710, 1147, 17, 32, edge);
    lining();
    sideTrim(1, 0, 1120, 4, 13, suede);
    for (float y : {1.f, 1119.f})
        trim(0, 689, y, 5, 12, suede);
}

// Front lips rise from the base. Coloured piping and whipstitching outline
// the opening without placing a divider through any item.
void Bag::openingLips() {
    for (float x : {726.f, 1606.f}) {
        const float sign = x < 1000 ? -1.f : 1.f;
        patch(22, 9, canvas, [&](float u, float v) {
            const float bulge = std::sin(v * pi) * 10 + std::sin(u * 23) * 4;
            return Vec3{x + sign * bulge, -u * 1124, 153 * v - 40};
        });
        sideTrim(x, 0, 1120, 106, 20, suede);
        sideTrim(x + sign * 9, 0, 1120, 118, 11, hide);
    }
    for (float y : {2.f, 1119.f}) {
        panel(mainCentre, y, 27, 886, 31, 143, 11, canvas);
        trim(722, 1608, y, 92, 19, suede);
        trim(722, 1608, y, 105, 8, hide);
    }
}

void Bag::hingeLacing() {
    for (int i = 0; i < 19; ++i) {
        const float y = i * 59.f;
        tube(6, 6, 7, i % 3 ? rope : khaki, [&](float t) {
            return Vec3{673 + 70 * t, -y - 18 - 26 * t, 8 + 120 * std::sin(pi * t * .7f)};
        });
    }
}

// A loose draw loop above a rolled blanket.
void Bag::bedroll() {
    tube(30, 10, 28, hide, [](float t) {
        return Vec3{mainCentre + 207 * std::cos(t * pi), 15 + 267 * std::sin(t * pi),
            -232 + 31 * std::sin(t * 2 * pi)};
    });
    roll(mainCentre, 1053, 119, rgb(0x998767));
}

// A compression strap around the bedroll and the end of the blanket.
void Bag::bedrollStrap(float side) {
    const float x = mainCentre + side * strapOffset;
    roll(x, 98, 127, hide);
    roll(x - 43, 7, 131, suede);
    roll(x + 43, 7, 131, suede);
    buckle(x, -75, 17, 83);
    for (int i = 0; i < 4; ++i) {
        const float a = i * .28f - .72f;
        panel(x, -68 + 128 * std::sin(a), 16 - 30 * std::abs(a), 11, 10, 8, 4, edge);
    }
    patch(5, 26, canvas, [&](float u, float v) {
        return Vec3{mainCentre + side * 527, 68 + u * 119 * std::sin(v * 2 * pi),
            -116 + u * 119 * std::cos(v * 2 * pi)};
    });
    tube(38, 6, 6, edge, [&](float u) {
        return Vec3{mainCentre + side * 530, 68 + 111 * u * std::sin(u * 19),
            -116 + 111 * u * std::cos(u * 19)};
    });
    // Webbing loops run over the back, clear of the lining.
    patch(24, 12, hide, [&](float u, float v) {
        const float bow = std::sin(pi * u), a = v * 2 * pi;
        return Vec3{x + side * 53 * bow + 65 * std::cos(a), -40 - 1010 * u,
            -350 - 277 * bow + 28 * std::sin(a)};
    });
    panel(x, 910, -471, 154, 86, 33, 23, brass);
    panel(x, 910, -490, 112, 54, 10, 18, edge);
}

void Bag::roll(float x, float w, float radius, uint32_t color) {
    patch(10, 26, color, [&](float u, float v) {
        const float a = v * 2 * pi, r = radius + std::sin(5 * a + u * 5) * 3;
        return Vec3{x + w * (u - .5f), 68 + r * std::sin(a), -116 + r * std::cos(a)};
    });
}

// A bellows pocket and its strap give the outer side a handle. Diagonal
// lacing, twin mouldings and small clasps break up its silhouette at
// grazing angles.
void Bag::bellowsPocket() {
    panel(1685, 654, -165, 264, 541, 280, 93, canvas);
    panel(1709, 463, -57, 212, 178, 150, 71, suede);
    panel(1715, 688, -3, 60, 352, 58, 24, hide);
    buckle(1714, 586, 34, 87);
    for (int i = 0; i < 7; ++i)
        for (float side : {-1.f, 1.f})
            tube(4, 6, 6, rope, [&](float t) {
                return Vec3{1716 + 79 * side * (1 - 2 * t), -646 - i * 31.f - 30 * t,
                    -9 + 46 * std::sin(t * pi)};
            });
    for (int i = 0; i < 4; ++i)
        sideTrim(1678 + 31.f * i, 501, 866, -5, 9, i % 2 ? canvas : khaki);
}

void Bag::cornerClasps() {
    for (float x : {-11.f, 1610.f})
        for (float y : {110.f, 1014.f}) {
            panel(x, y, 9, 49, 161, 26, 22, hide);
            panel(x, y, 25, 29, 89, 10, 13, brass);
            panel(x, y, 32, 15, 58, 6, 7, edge);
        }
}

void Bag::handles() {
    for (unsigned hand = 0; hand < 2; ++hand) {
        const auto at = packHandle(hand);
        const float side = hand ? 1.f : -1.f;
        auto loop = [&](float t) {
            const auto v = packLoop(hand, t);
            return Vec3{v.x, -v.y, v.z};
        };
        tube(24, 12, 31, hide, loop);
        for (int j = 0; j < 9; ++j)
            tube(3, 10, 35, j == 0 || j == 8 ? brass : rgb(0x856043),
                [&](float u) { return loop(.247f + (j + .94f * u) * .056f); });
        for (float y : {at.y + 217, at.y - 217}) {
            panel(at.x - side * 74, y, 8, 65, 83, 28, 15, hide);
            panel(at.x - side * 74, y, 24, 26, 26, 11, 11, brass);
        }
    }
}

// Padded waxed-canvas channels, edge binding, and stitched anchor tabs on
// the side that rests against the wearer's back.
void Bag::back() {
    for (int i = 0; i < 6; ++i) {
        patch(22, 10, i % 2 ? rgb(0x6a604c) : rgb(0x70644c), [&](float u, float v) {
            const float x = 778 + 767 * u;
            const float y = 33 + i * 174 + v * 174 + 13 * std::sin(u * 4 + i * .5f);
            const float soft = std::sin(v * pi) * std::sin(u * pi);
            return Vec3{x, -y, -381 - 54 * soft + 2 * std::sin(17 * u + 4 * v)};
        });
        trim(782, 1539, 31 + i * 174.f, -384, 6, hide);
    }
    for (float side : {-1.f, 1.f})
        shoulderStrap(side);
    for (float y : {22.f, 1084.f})
        trim(775, 1555, y, -380, 13, hide);
    flapBack();
}

void Bag::shoulderStrap(float side) {
    const float x = mainCentre + side * strapOffset;
    sideTrim(mainCentre + side * 389, 33, 1079, -381, 15, hide);
    for (float y : {76.f, 1007.f}) {
        panel(x, y, -393, 175, 118, 36, 20, hide);
        for (float s : {-1.f, 1.f})
            panel(x + s * 63, y, -414, 23, 23, 13, 10, brass);
    }
    // Rolled piping follows both edges of the strap.
    for (float s : {-1.f, 1.f})
        tube(22, 7, 7, rgb(0x856044), [&](float u) {
            const float bow = std::sin(pi * u);
            return Vec3{x + side * 53 * bow + 60 * s, -40 - 1010 * u, -364 - 277 * bow};
        });
}

// The exposed back of the fold-out flap, with a repair patch.
void Bag::flapBack() {
    for (float x : {65.f, 612.f})
        sideTrim(x, 42, 1081, -70, 16, edge);
    for (float y : {49.f, 1076.f})
        trim(68, 614, y, -70, 16, edge);
    panel(357, 796, -73, 274, 132, 16, 22, canvas);
    for (float y : {746.f, 843.f})
        for (int j = 0; j < 11; ++j)
            panel(243 + j * 23.f, y, -83, 14, 5, 5, 2, thread);
}

void Bag::stitch(const PackBay& bay) {
    const float x = float(bay.bounds.x), y = float(bay.bounds.y);
    const float w = float(bay.bounds.w), h = float(bay.bounds.h);
    const float thick = x < packSpine ? 6.f : 10.f;
    for (float edgeX : {x - thick, x + w + thick})
        sideTrim(edgeX, y - 4, y + h + 4, 6, thick, hide);
    for (float edgeY : {y - thick, y + h + thick})
        trim(x - 4, x + w + 4, edgeY, 6, thick, hide);
}

void Bag::finish() {
    for (auto& vertex : m) {
        auto& p = vertex.point;
        // Planar fabric grain on the shell, independent of the UVs of
        // the individual bevels, straps, trim and triangle-fan caps.
        if (gearMaterial(vertex.color) == PlainSolid) {
            vertex.u = (p.x + .57f * p.z) / 478;
            vertex.v = (p.y - .78f * p.z) / 342;
        }
        p = packPoint(p.x, -p.y, p.z);
    }
}
} // namespace okvr
