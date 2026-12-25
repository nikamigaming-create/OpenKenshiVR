// SPDX-License-Identifier: GPL-3.0-or-later
#include "ink.hpp"
#include <algorithm>
#include <cmath>
#include <execution>
#include <iterator>
#include <numeric>

// The surgeon's plate in the journal: a standing figure, engraved with
// hatching that follows its light. Hurt limbs are inked over in red.
namespace okvr::art {
namespace {
enum Part { Trunk = -1, Arm = 0, Leg = 2 };

// A tapering roll of flesh. Drawn for one half, in pixels from the crown
// and out from the spine. The figure stands 600 tall.
struct Roll {
    Point a, b;
    float ra, rb;
    Part part;
};

constexpr Roll rolls[] = {
    // Skull, jaw, neck and the slope to the shoulder.
    {{0, 34}, {0, 42}, 29, 28, Trunk}, {{0, 52}, {0, 68}, 23, 13, Trunk},
    {{4, 74}, {6, 96}, 14, 17, Trunk}, {{8, 98}, {54, 112}, 13, 13, Trunk},
    // Ribs, waist and hip.
    {{30, 132}, {24, 178}, 37, 33, Trunk}, {{17, 180}, {16, 232}, 33, 29, Trunk},
    {{20, 246}, {26, 272}, 32, 31, Trunk},
    // Shoulder, upper arm, forearm.
    {{70, 124}, {76, 142}, 20, 18, Arm}, {{76, 142}, {94, 204}, 17, 12, Arm},
    {{95, 208}, {102, 232}, 13, 13.5f, Arm}, {{102, 232}, {117, 292}, 13, 7.5f, Arm},
    // Palm, fingers and thumb.
    {{118, 298}, {122, 318}, 8.5f, 10, Arm}, {{116, 320}, {114, 346}, 3.8f, 3, Arm},
    {{121, 322}, {121, 352}, 4, 3, Arm}, {{126, 321}, {128, 348}, 3.8f, 3, Arm},
    {{112, 304}, {102, 328}, 4.2f, 3.2f, Arm},
    // Thigh, knee, calf and foot.
    {{33, 280}, {40, 340}, 31, 25, Leg}, {{40, 340}, {44, 402}, 25, 16, Leg},
    {{44, 402}, {45, 420}, 16, 15, Leg}, {{47, 432}, {48, 466}, 17, 17, Leg},
    {{48, 466}, {50, 552}, 16, 8.5f, Leg}, {{51, 562}, {62, 584}, 10, 7, Leg},
    {{60, 586}, {70, 590}, 6, 5, Leg}};

// Where one point lies on the figure: how far inside, which way its skin
// faces there, and the part it belongs to.
struct Skin {
    float depth, nx, ny;
    Part part;
};

Skin skinAt(float x, float y) {
    constexpr float blendWidth = 5;
    float total = 0, nx = 0, ny = 0, nearest = 1e9f;
    Part part = Trunk;
    for (const Roll& roll : rolls) {
        const float dx = roll.b.x - roll.a.x, dy = roll.b.y - roll.a.y;
        const float t =
            std::clamp(((x - roll.a.x) * dx + (y - roll.a.y) * dy) / (dx * dx + dy * dy), 0.f, 1.f);
        const float radius = roll.ra + (roll.rb - roll.ra) * t;
        const float ox = x - roll.a.x - dx * t, oy = y - roll.a.y - dy * t;
        const float away = std::hypot(ox, oy) - radius;
        const float weight = std::exp(-away / blendWidth);
        total += weight;
        nx += weight * ox / radius;
        ny += weight * oy / radius;
        if (away < nearest) {
            nearest = away;
            part = roll.part;
        }
    }
    return {blendWidth * std::log(total), nx / total, ny / total, part};
}

// How much ink a line of hatching leaves here, for a wanted darkness.
float hatching(float along, float darkness, float x, float y) {
    const float wave = .5f + .5f * std::sin(along + 1.6f * roughness(x / 23, y / 23));
    return std::clamp((darkness - wave) * 3.5f + .5f, 0.f, 1.f);
}

void engrave(Plate& p, Point crown, const std::array<int, 4>& limbs) {
    constexpr int halfWidth = 145, tall = 604;
    uint32_t* const pixels = p.pixels();
    std::array<int, tall> rows;
    std::iota(rows.begin(), rows.end(), 0);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int row) {
        for (int column = -halfWidth; column <= halfWidth; ++column) {
            const float x = float(column), y = float(row);
            const float shake = 1.6f * (roughness(x / 9, y / 9) - .5f);
            const Skin skin = skinAt(std::abs(x), y);
            const float depth = skin.depth + shake;
            if (depth < -4)
                continue;
            uint32_t& pixel = pixels[(int(crown.y) + row) * p.width() + int(crown.x) + column];
            const int side = x > 0 ? 0 : 1;
            const int health = skin.part == Trunk ? 100 : limbs[skin.part + side];
            const COLORREF line = health >= 0 && health < 65 ? oxide : ink;
            const float nx = x < 0 ? -skin.nx : skin.nx;
            const float facing = std::sqrt(std::max(0.f, 1 - nx * nx - skin.ny * skin.ny));
            // Light falls from the upper left.
            const float light = -.52f * nx - .38f * skin.ny + .76f * facing;
            const float dark = std::clamp(.93f - light, 0.f, 1.f);
            const float inside = std::clamp(depth + .5f, 0.f, 1.f);
            blend(pixel, RGB(232, 214, 176), inside * .55f);
            blend(pixel, line, inside * .85f * hatching((x + y * .8f) * .95f, dark, x, y));
            blend(pixel, line, inside * .8f * hatching((y - x * .7f) * .95f, dark - .42f, x, y));
            if (health >= 0)
                blend(pixel, oxide, inside * .75f * std::max(0.f, 1 - health / 100.f));
            const float outline = 1.9f + 1.7f * std::clamp(.5f - light, 0.f, 1.f);
            blend(pixel, line, std::clamp(outline - std::abs(depth) + .5f, 0.f, 1.f));
        }
    });
}

// The marks inside the outline, again for one half.
void contours(Plate& p, Point crown) {
    const std::vector<Point> curves[] = {{{6, 111}, {26, 107}, {50, 108}, {64, 113}}, // Collarbone
        {{4, 166}, {18, 173}, {38, 169}, {51, 154}},                                  // Breast
        {{33, 190}, {25, 203}, {21, 220}},                                            // Ribs
        {{42, 246}, {32, 266}, {14, 288}},                                            // Groin
        {{36, 398}, {42, 392}, {50, 397}},                                            // Knee
        {{37, 412}, {44, 418}, {51, 412}}, {{7, 37}, {13, 34}, {20, 37}},             // Brow
        {{117, 324}, {117, 334}, {116, 345}},                                         // Fingers
        {{124, 324}, {125, 334}, {125, 346}}, {{110, 318}, {113, 312}, {116, 309}},   // Thumb
        {{8, 42}, {13, 44}, {18, 42}}};                                               // Eye
    for (int side : {-1, 1})
        for (const auto& curve : curves) {
            std::vector<Point> path;
            for (const Point& at : curve)
                path.push_back({crown.x + side * at.x, crown.y + at.y});
            penCurve(p, path, 3.4f, ink);
        }
    auto middle = [&](float from, float to, float width) {
        penLine(p, {crown.x, crown.y + from}, {crown.x + 1, crown.y + to}, width, ink);
    };
    middle(120, 168, 2.6f); // Breastbone
    middle(184, 232, 2.6f);
    middle(238, 243, 4);
    middle(41, 53, 2.8f); // Nose
    penCurve(p, {{crown.x - 9, crown.y + 61}, {crown.x, crown.y + 63}, {crown.x + 9, crown.y + 61}},
        3, ink);
}
} // namespace

void drawFigure(Plate& p, int x, int y, const std::array<int, 4>& limbs) {
    const Point crown{float(x), float(y)};
    engrave(p, crown, limbs);
    contours(p, crown);
}
} // namespace okvr::art
