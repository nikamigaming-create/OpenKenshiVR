// SPDX-License-Identifier: GPL-3.0-or-later
#include "ink.hpp"
#include <algorithm>
#include <cmath>
#include <execution>
#include <numeric>

namespace okvr::art {
namespace {
constexpr float pi = 3.14159265f;

float lattice(int x, int y) {
    unsigned n = unsigned(x) * 0x1f1f1f1fu + unsigned(y) * 0x6c8e9cf5u;
    n = (n ^ (n >> 16)) * 0x45d9f3bu;
    return ((n ^ (n >> 13)) & 1023) / 1023.f;
}

float mix(float a, float b, float t) {
    return a + (b - a) * t;
}

float between(Point a, Point b) {
    return std::hypot(b.x - a.x, b.y - a.y);
}

// The pixels a mark may touch, kept on the plate.
struct Area {
    int left, top, right, bottom;

    Area(const Plate& plate, float x0, float y0, float x1, float y1)
        : left(std::max(0, int(std::floor(x0)))), top(std::max(0, int(std::floor(y0)))),
          right(std::min(plate.width(), int(std::ceil(x1)) + 1)),
          bottom(std::min(plate.height(), int(std::ceil(y1)) + 1)) {}
};

template <class Visit>
void eachPixel(Plate& plate, const Area& area, const Visit& visit) {
    uint32_t* const pixels = plate.pixels();
    for (int y = area.top; y < area.bottom; ++y)
        for (int x = area.left; x < area.right; ++x)
            visit(pixels[y * plate.width() + x], float(x) + .5f, float(y) + .5f);
}

// A pen presses hardest in the middle of a stroke.
float pressure(float along) {
    return .5f + .5f * std::sqrt(std::sin(pi * std::clamp(along, .03f, .97f)));
}
} // namespace

float roughness(float x, float y) {
    const int u = int(std::floor(x)), v = int(std::floor(y));
    const float s = x - u, t = y - v;
    const float a = s * s * (3 - 2 * s), b = t * t * (3 - 2 * t);
    return mix(mix(lattice(u, v), lattice(u + 1, v), a),
        mix(lattice(u, v + 1), lattice(u + 1, v + 1), a), b);
}

// The plate holds BGR and COLORREF is RGB.
void blend(uint32_t& pixel, COLORREF color, float coverage) {
    if (coverage <= 0)
        return;
    const float a = std::min(coverage, 1.f);
    auto channel = [&](unsigned at, BYTE wanted) {
        return uint32_t(mix(float((pixel >> at) & 255), wanted, a) + .5f) << at;
    };
    pixel =
        channel(16, GetRValue(color)) | channel(8, GetGValue(color)) | channel(0, GetBValue(color));
}

void agedSheet(Plate& plate, const SlateBox& at, COLORREF color, int fold) {
    const COLORREF dirt =
        RGB(GetRValue(color) * 48 / 100, GetGValue(color) * 37 / 100, GetBValue(color) * 28 / 100);
    const bool whole = at.w == plate.width() && at.h == plate.height();
    uint32_t* const pixels = plate.pixels();
    std::vector<int> rows(size_t(at.h));
    std::iota(rows.begin(), rows.end(), 0);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int v) {
        for (int u = 0; u < at.w; ++u) {
            const float x = float(at.x + u), y = float(at.y + v);
            const float worn = 5 * roughness(x / 17, y / 17) + 2 * roughness(x / 4, y / 4);
            const float edge = std::min({u, v, at.w - 1 - u, at.h - 1 - v}) - worn;
            const float cloud = roughness(x / 210, y / 170) * .6f + roughness(x / 58, y / 64) * .4f;
            const float spill = std::clamp(1 - std::abs(cloud - .67f) * 34, 0.f, 1.f) * .5f;
            const float fibre = roughness(x / 26, y / 2) - .5f;
            float grime = std::max(0.f, cloud - .5f) * .8f + spill * .28f + fibre * .07f;
            grime += .8f * std::exp(-std::max(edge, 0.f) / 15);
            if (fold >= 0)
                grime += .85f * std::exp(-std::abs(x - fold) / 17);
            uint32_t aged = 0;
            blend(aged, color, 1);
            blend(aged, dirt, std::clamp(grime, 0.f, .85f));
            uint32_t& pixel = pixels[(at.y + v) * plate.width() + at.x + u];
            if (whole || edge >= 0)
                pixel = aged;
        }
    });
}

void penCurve(Plate& plate, const std::vector<Point>& path, float width, COLORREF color) {
    float total = 0;
    for (size_t i = 1; i < path.size(); ++i)
        total += between(path[i - 1], path[i]);
    if (total <= 0)
        return;
    const float seed = path[0].x * .37f + path[0].y * .71f;
    float before = 0;
    for (size_t i = 1; i < path.size(); ++i) {
        const Point a = path[i - 1], b = path[i];
        const float length = std::max(between(a, b), .001f), reach = width * .6f + 1;
        const Area area(plate, std::min(a.x, b.x) - reach, std::min(a.y, b.y) - reach,
            std::max(a.x, b.x) + reach, std::max(a.y, b.y) + reach);
        eachPixel(plate, area, [&](uint32_t& pixel, float x, float y) {
            const float t = std::clamp(
                ((x - a.x) * (b.x - a.x) + (y - a.y) * (b.y - a.y)) / (length * length), 0.f, 1.f);
            const float away = std::hypot(x - mix(a.x, b.x, t), y - mix(a.y, b.y, t));
            const float along = before + t * length;
            const float radius =
                width * .5f * pressure(along / total) * (.8f + .4f * roughness(along / 14, seed));
            blend(pixel, color, radius - away + .5f);
        });
        before += length;
    }
}

void penLine(Plate& plate, Point from, Point to, float width, COLORREF color) {
    const float length = between(from, to);
    const int parts = std::max(1, int(length / 36));
    const float sway = std::min(3.f, length * .02f), seed = from.x * .13f + from.y * .31f;
    std::vector<Point> path;
    for (int i = 0; i <= parts; ++i) {
        const float t = float(i) / parts;
        const float off = (roughness(i * .6f + seed, seed) - .5f) * sway;
        path.push_back({mix(from.x, to.x, t) - off * (to.y - from.y) / std::max(length, 1.f),
            mix(from.y, to.y, t) + off * (to.x - from.x) / std::max(length, 1.f)});
    }
    penCurve(plate, path, width, color);
}

void pencilRing(Plate& plate, const SlateBox& around, COLORREF color) {
    constexpr int parts = 72;
    constexpr float start = -2.5f, turn = 2 * pi * 1.06f, squareness = .55f;
    auto shaped = [](float v) {
        return std::copysign(std::pow(std::abs(v), squareness), v);
    };
    std::vector<Point> path;
    for (int i = 0; i <= parts; ++i) {
        const float t = float(i) / parts, angle = start + turn * t, drift = .97f + .05f * t;
        const float shake = 2.5f * roughness(i * .35f, float(around.y));
        path.push_back({around.x + around.w * .5f * (1 + drift * shaped(std::cos(angle))) + shake,
            around.y + around.h * .5f * (1 + drift * shaped(std::sin(angle))) + shake});
    }
    penCurve(plate, path, 6, color);
}

void brushSweep(Plate& plate, const SlateBox& over, COLORREF color) {
    const Area area(
        plate, float(over.x), float(over.y), float(over.x + over.w), float(over.y + over.h));
    const float seed = over.y * .17f;
    eachPixel(plate, area, [&](uint32_t& pixel, float x, float y) {
        const float u = x - over.x, v = y - over.y;
        const float brim = 9 * roughness(x / 47, seed) + 2,
                    foot = 9 * roughness(x / 39, seed + 5) + 2;
        const float begin = 20 * roughness(y / 6, seed), end = 60 * roughness(y / 4, seed + 9);
        const float inside =
            std::min({v - brim, over.h - v - foot, (u - begin) * .4f, (over.w - end - u) * .4f});
        const float worn = std::pow(u / over.w, 4.f) * .8f;
        const float bristles = roughness(x / 110, y / 2.3f);
        blend(pixel, color, std::clamp(inside + .5f, 0.f, 1.f) * (bristles < worn ? .3f : .94f));
    });
}

void hourglass(Plate& plate, Point middle, COLORREF color, COLORREF grains) {
    const float x = middle.x, y = middle.y;
    for (int grain = 0; grain < 5; ++grain)
        penLine(plate, {x - 17 + grain * 2, y + 34 - grain * 5},
            {x + 17 - grain * 2, y + 33 - grain * 5}, 4, grains);
    for (float side : {-1.f, 1.f}) {
        penLine(plate, {x - 32, y + side * 40}, {x + 32, y + side * 40}, 9, color);
        penCurve(plate,
            {{x + side * 25, y - 38}, {x + side * 22, y - 18}, {x + side * 4, y},
                {x + side * 22, y + 18}, {x + side * 25, y + 38}},
            6, color);
    }
}

void metalRing(Plate& plate, Point middle, float inner, float outer, COLORREF color) {
    const Area area(plate, middle.x - outer, middle.y - outer, middle.x + outer, middle.y + outer);
    const float bevel = inner > 0 ? (outer - inner) * .5f : 12;
    eachPixel(plate, area, [&](uint32_t& pixel, float x, float y) {
        const float dx = x - middle.x, dy = y - middle.y;
        const float away = std::hypot(dx, dy), from = away - inner, to = outer - away;
        const float inside = std::min(to, inner > 0 ? from : to);
        if (inside <= -.5f)
            return;
        // Rolled edges: the outer one leans outwards and the inner one in.
        const float slope = std::max(0.f, 1 - std::max(inside, 0.f) / bevel);
        const float lean = slope * (to < from || inner <= 0 ? 1.f : -1.f);
        const float light = -(dx * .6f + dy * .75f) / std::max(away, 1.f) * lean;
        const float brushed = roughness(away / 1.7f, std::atan2(dy, dx) * 9) - .5f;
        const float shade = .86f + .5f * light + .16f * brushed
            - .3f * std::max(0.f, roughness(x / 21, y / 21) - .62f);
        auto lit = [&](BYTE value) {
            return BYTE(std::clamp(value * shade, 0.f, 255.f));
        };
        blend(pixel, RGB(lit(GetRValue(color)), lit(GetGValue(color)), lit(GetBValue(color))),
            inside + .5f);
    });
}

void tally(Plate& plate, int x, int y, int height, int count, COLORREF color) {
    constexpr int step = 17, bundle = 5 * step + 16;
    for (int i = 0; i < count; ++i) {
        const float left = float(x + i / 5 * bundle);
        const float lean = 6 * (roughness(i * 1.7f, float(y)) - .5f);
        const float across = left + i % 5 * step;
        if (i % 5 == 4)
            penLine(plate, {left - 10, y + height * .8f}, {left + 3.6f * step, y + height * .18f},
                7, color);
        else
            penLine(plate, {across + lean, float(y)}, {across - lean, float(y + height)}, 7, color);
    }
}

void hatchBar(Plate& plate, const SlateBox& at, float fraction, COLORREF color) {
    constexpr int spacing = 10;
    const int strokes = at.w / spacing;
    const int filled = int(strokes * std::clamp(fraction, 0.f, 1.f) + .5f);
    for (int i = 0; i < strokes; ++i) {
        const float x = float(at.x + i * spacing), foot = float(at.y + at.h);
        const float lift = 3 * roughness(i * 2.3f, float(at.y));
        if (i < filled)
            penLine(plate, {x, foot}, {x + 7, at.y + lift}, 5.5f, color);
        else
            penLine(plate, {x, foot - 1}, {x + 3, foot - 4}, 3, rim);
    }
}

void stampText(Plate& plate, const SlateBox& at, const std::wstring& text, int size, COLORREF color,
    bool framed) {
    // Each stamp keeps its own angle, up to a degree and a half either way.
    const float tilt = (roughness(at.x * .7f, at.y * .9f) - .5f) * .052f;
    const Area area(plate, at.x - 8.f, at.y - 8.f, at.x + at.w + 8.f, at.y + at.h + 8.f);
    std::vector<uint32_t> clean;
    eachPixel(plate, area, [&](uint32_t& pixel, float, float) { clean.push_back(pixel); });
    const Point middle{at.x + at.w * .5f, at.y + at.h * .5f};
    plate.tilted(int(middle.x), int(middle.y), at.w - 28, text, size, color, tilt);
    if (framed) {
        const float w = at.w * .5f - 8, h = at.h * .5f - 7;
        auto corner = [&](float x, float y) {
            return Point{middle.x + x * std::cos(tilt) - y * std::sin(tilt),
                middle.y + x * std::sin(tilt) + y * std::cos(tilt)};
        };
        const Point corners[] = {corner(-w, -h), corner(w, -h), corner(w, h), corner(-w, h)};
        for (int i = 0; i < 4; ++i)
            penLine(plate, corners[i], corners[(i + 1) % 4], 7, color);
    }
    // Where the rubber missed, the page shows through.
    auto under = clean.begin();
    eachPixel(plate, area, [&](uint32_t& pixel, float x, float y) {
        const float missed = roughness(x / 19, y / 13) * .6f + roughness(x / 3, y / 3) * .4f;
        const uint32_t page = *under++;
        blend(pixel, RGB((page >> 16) & 255, (page >> 8) & 255, page & 255),
            std::clamp((missed - .6f) * 4, 0.f, .7f));
    });
}

void leatherTag(Plate& plate, const SlateBox& at, const std::wstring& text, int size, bool hot) {
    agedSheet(plate, {at.x + 4, at.y + 6, at.w, at.h}, shadow);
    agedSheet(plate, at, hot ? RGB(176, 118, 58) : RGB(118, 76, 44));
    constexpr int inset = 11, step = 20;
    for (int y : {at.y + inset, at.y + at.h - inset})
        for (int x = at.x + inset + 4; x + 11 < at.x + at.w - inset; x += step)
            penLine(plate, {float(x), float(y)}, {float(x + 11), y + 1.f}, 3.5f, sand);
    plate.tilted(at.x + at.w / 2, at.y + at.h / 2, at.w - 34, text, size, hot ? iron : sand, 0);
}
void compassRose(Plate& p, Point center) {
    for (unsigned i = 0; i < 16; ++i) {
        const float a = i * .39269908f;
        const auto at = [&](float along, float side = 0) {
            return Point{center.x + along * std::sin(a) + side * std::cos(a),
                center.y - along * std::cos(a) + side * std::sin(a)};
        };
        if (i % 2) {
            penLine(p, at(46), at(52), 4, faded);
            continue;
        }
        const float reach = i == 0 ? 74.f : i % 4 ? 36.f : 61.f;
        const auto color = i == 0 ? bloodInk : ink;
        penCurve(p, {center, at(12, -9), at(reach), at(12, 9), center}, 3, color);
        penLine(p, at(10, 4), at(reach - 3), 6, color);
    }
    metalRing(p, center, 0, 10, ochre);
    p.stamp(int(center.x) - 40, int(center.y) - 94, 80, 46, L"N", ink);
}
} // namespace okvr::art
