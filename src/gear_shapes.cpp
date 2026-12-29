// SPDX-License-Identifier: GPL-3.0-or-later
#include "gear_shapes.hpp"
#include "gear_builder.hpp"
#include "okvr/map_sheet.hpp"
#include "okvr/wrist.hpp"

namespace okvr::gear {
// A finger-wide stitched leather band. X runs along the arm. Its two
// transverse diameters are fitted to the wearer at draw time.
Mesh buildBand() {
    MeshBuilder b;
    const auto point = [](float x, float a, float r) {
        return Vec3{x, r * std::sin(a), r * std::cos(a)};
    };
    const auto strip = [&](float x, float w, float r0, float r1, uint32_t color) {
        b.patch(1, 40, color,
            [&](float u, float v) { return point(x + w * u, 2 * pi * v, r0 + u * (r1 - r0)); });
    };
    strip(-.5f, 1, .46f, .46f, edge);
    strip(-.42f, .84f, .5f, .5f, hide);
    for (float side : {-1.f, 1.f}) {
        strip(side * .5f, 0, .46f, .489f, edge);
        strip(side * .5f, -side * .08f, .489f, .5f, rgb(0x815539));
        for (int i = 0; i < 44; ++i)
            b.patch(1, 1, rgb(0xc49960), [&](float u, float v) {
                return point(side * (.31f + .05f * u), 2 * pi * (i + .56f * v) / 44, .504f);
            });
        // Brass keepers just beyond the sides of the dial plate.
        b.patch(1, 4, brass, [&](float u, float v) {
            return point(u - .5f, side * (.96f + .16f * v), .504f + .021f * std::sin(pi * v));
        });
        b.patch(1, 2, edge, [&](float u, float v) {
            return point(.54f * u - .27f, side * (1.f + .08f * v), .527f);
        });
    }
    return std::move(b.m);
}

// Laid out like the modelled one in tools/gear_blender.py.
Mesh buildBracer() {
    constexpr float tall = 2.25f;
    MeshBuilder b;
    b.pad({0, 0, .012f}, {.5f, .19f * tall, .012f}, .046f, hide);
    b.pad({0, 0, .030f}, {.476f, .166f * tall, .008f}, .034f, edge);
    // A round window on the art around one of its pixels.
    auto window = [&](Vec3 middle, float radius, float artX, float artY, float artRadius) {
        const size_t first = b.m.size();
        b.patch(2, 40, LiveSurface, [&](float u, float v) {
            const float a = -2 * pi * v;
            return middle + Vec3{radius * u * std::cos(a), radius * tall * u * std::sin(a), 0};
        });
        for (size_t i = first; i < b.m.size(); ++i) {
            const Vec3 away = b.m[i].point - middle;
            b.m[i].u = (artX + away.x * artRadius / radius) / wristWidth;
            b.m[i].v = (artY - away.y * artRadius / (radius * tall)) / wristHeight;
        }
        b.patch(2, 40, brass, [&](float u, float v) {
            const float a = -2 * pi * v, r = radius * (1 + .25f * u);
            return middle + Vec3{r * std::cos(a), r * tall * std::sin(a), .008f - .05f * u * u};
        });
    };
    window({-.325f, 0, .0725f}, .128f, 255, 214, 169);
    window({.003f, 0, .0725f}, .128f, 705, 214, 169);
    for (int i = 0; i < 4; ++i)
        window({.252f + .148f * (i % 2), .076f * tall * (i < 2 ? 1 : -1), .060f}, .060f,
            keyLeft(i) + keyWidth * .5f, 606, 85);
    return std::move(b.m);
}

Mesh buildBook() {
    MeshBuilder b;
    for (float sign : {-1.f, 1.f}) {
        b.pad({sign * .265f, 0, -.052f}, {.267f, .545f, .013f}, .035f, hide);
        b.pad({sign * .26f, 0, -.021f}, {.246f, .508f, .017f}, .019f, paper);
        for (int i = 0; i < 4; ++i)
            b.pad(
                {sign * .26f, 0, -.034f + i * .008f}, {.249f, .511f, .002f}, .015f, rgb(0x917859));
    }
    // Spine and ribbon.
    b.pad({0, 0, -.048f}, {.037f, .55f, .028f}, .026f, edge);
    b.pad({.36f, -.53f, -.024f}, {.023f, .09f, .003f}, .012f, rgb(0x982d1b));
    b.patch(48, 4, LiveSurface, [](float u, float v) {
        const float t = 2 * std::abs(u - .5f);
        return Vec3{u - .5f, .5f - v, .003f + .027f * std::sin(pi * std::sqrt(t))};
    });
    for (int i = -2; i <= 2; ++i)
        b.patch(24, 8, brass, [&](float u, float v) {
            const float r = .032f + .004f * std::cos(v * 2 * pi);
            return Vec3{r * std::cos(u * 2 * pi), i * .20f + .006f * std::sin(v * 2 * pi),
                r * std::sin(u * 2 * pi)};
        });
    const uint32_t tabs[gearTabs] = {
        rgb(0x7a3524), rgb(0x5c4a30), rgb(0x94702f), rgb(0x4b4a42), rgb(0x6b4636), rgb(0x565a35)};
    for (unsigned j = 0; j < gearTabs; ++j)
        b.pad({-.405f + j * .162f, .552f, -.026f}, {.066f, .083f, .006f}, .012f,
            withMaterial(tabs[j], FirstIndexTab + j));
    return std::move(b.m);
}

Mesh buildSlate() {
    constexpr float tall = 1400.f / 980;
    constexpr uint32_t frame = rgb(0x6a4a30);
    MeshBuilder b;
    b.pad({0, 0, -.032f}, {.5f, .37f * tall, .010f}, .02f, hide);
    for (float s : {-1.f, 1.f}) {
        b.pad({s * .512f, 0, -.012f}, {.026f, .40f * tall, .025f}, .012f, frame);
        b.pad({0, s * .362f * tall, -.010f}, {.55f, .025f * tall, .023f}, .012f, frame);
    }
    b.patch(8, 4, LiveSurface,
        [=](float u, float v) { return Vec3{.94f * (u - .5f), .652f * tall * (.5f - v), -.016f}; });
    return std::move(b.m);
}

Mesh buildPeg(float height) {
    MeshBuilder peg;
    peg.patch(12, 3, brass, [&](float u, float v) {
        const float radius = height * (v < .5f ? .3f * v : .1f + .1f * v), angle = 2 * pi * u;
        return Vec3{
            radius * std::cos(angle), mapAspect * radius * std::sin(angle), height * (1 - v)};
    });
    return std::move(peg.m);
}
} // namespace okvr::gear
