// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/gear_mesh.hpp"

namespace okvr::gear {
constexpr float pi = 3.14159265f;

constexpr uint32_t rgb(unsigned c) {
    return 0xff000000 | (c >> 16) | (c & 0xff00) | ((c & 255) << 16);
}

constexpr auto hide = rgb(0x583d2e), edge = rgb(0x2c211a), brass = rgb(0x998059),
               canvas = rgb(0x756b51), paper = rgb(0xb7a283);

struct MeshBuilder {
    Mesh m;

    // Axis units are face width, face height and face width respectively.
    // Textured patches use increasing u to the right and v down.
    template <class F>
    void patch(int nx, int ny, uint32_t color, F point) {
        auto vertex = [&](int i, int j) {
            float u = float(i) / nx, v = float(j) / ny;
            return GearVertex{point(u, v), u, v, color};
        };
        for (int i = 0; i < nx; ++i)
            for (int j = 0; j < ny; ++j) {
                auto a = vertex(i, j), b = vertex(i + 1, j), c = vertex(i, j + 1),
                     d = vertex(i + 1, j + 1);
                m.insert(m.end(), {a, c, b, b, c, d});
            }
    }

    // Rounded, bevelled leather panels, page blocks and hardware.
    void pad(Vec3 center, Vec3 half, float r, uint32_t color, int segments = 32) {
        const float bevel = std::min(r * .55f, half.z * .6f);
        auto ring = [&](float t, float inset, float z) {
            const float angle = t * 2 * pi;
            return center
                + Vec3{std::copysign(half.x - r, std::cos(angle)) + (r - inset) * std::cos(angle),
                    std::copysign(half.y - r, std::sin(angle)) + (r - inset) * std::sin(angle), z};
        };
        auto around = [&](float a, float b, float za, float zb) {
            patch(segments, 1, color,
                [&](float u, float v) { return ring(u, a + (b - a) * v, za + (zb - za) * v); });
        };
        const float h = half.z;
        around(bevel, 0, -h, bevel - h);
        around(0, 0, bevel - h, h - bevel);
        around(0, bevel, h - bevel, h);
        for (float z : {-h, h})
            patch(segments, 1, color, [&](float u, float v) {
                const Vec3 p = center + Vec3{0, 0, z};
                return p + (ring(u, bevel, z) - p) * v;
            });
    }
};
} // namespace okvr::gear
