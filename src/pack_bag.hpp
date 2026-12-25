// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gear_builder.hpp"
#include "okvr/pack.hpp"
#include <algorithm>

namespace okvr {
// The container itself. Distances here are in units of the lining texture.
// Work in a Y-up frame until final conversion so drops, fabric and models
// share one scale.
struct Bag : gear::MeshBuilder {
    // The live lining, which a modelled bag does not bring.
    void lining();
    // A complete stitched bag around the lining, for when no model is loaded.
    void shell();
    void stitch(const PackBay& bay);
    // Converts everything built so far to panel space.
    void finish();

private:
    void panel(float x, float y, float z, float w, float h, float d, float r, uint32_t color);
    void trim(float left, float right, float y, float z, float r, uint32_t color);
    void sideTrim(float x, float top, float bottom, float z, float r, uint32_t color);
    void buckle(float x, float y, float z, float size);
    void roll(float x, float w, float radius, uint32_t color);

    void body();
    void openingLips();
    void hingeLacing();
    void bedroll();
    void bedrollStrap(float side);
    void bellowsPocket();
    void cornerClasps();
    void handles();
    void back();
    void shoulderStrap(float side);
    void flapBack();

    template <class F>
    void tube(int segments, int sides, float radius, uint32_t color, F curve) {
        patch(segments, sides, color, [&](float u, float v) {
            const Vec3 p = curve(u), along = curve(u + .001f) - curve(u - .001f);
            const float length = std::sqrt(std::max(1.e-8f, along.x * along.x + along.y * along.y));
            const float a = 2 * gear::pi * v, r = radius * std::cos(a) / length;
            return p + Vec3{-along.y * r, along.x * r, radius * std::sin(a)};
        });
    }
};
} // namespace okvr
