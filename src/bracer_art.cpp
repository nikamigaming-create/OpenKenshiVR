// SPDX-License-Identifier: GPL-3.0-or-later
#include "ink.hpp"

namespace okvr::art {
namespace {
struct Dial {
    int x, value;
    float full;
    unsigned key;
    COLORREF color;
    const wchar_t *caption, *hoverCaption;
};

constexpr int dialY = 214;

void dialScale(Plate& p, const Dial& dial, float fraction) {
    constexpr int ticks = 24;
    for (int j = 0; j <= ticks; ++j) {
        const float angle = dialStart + dialSweep * j / ticks;
        auto at = [&](float r) {
            return Point{dial.x + std::sin(angle) * r, dialY - std::cos(angle) * r};
        };
        penLine(p, at(161), at(j % 4 ? 142.f : 128.f), j % 4 ? 5.f : 9.f, sand);
        if (dial.value >= 0 && j <= ticks * fraction)
            penLine(p, at(120), at(94), 15, dial.color);
    }
}

void dialNeedle(Plate& p, int x, float fraction) {
    const float angle = dialStart + dialSweep * fraction;
    const Point along{std::sin(angle), -std::cos(angle)}, middle{float(x), float(dialY)};
    // Overlapping strokes narrow the needle towards its tip.
    for (float reach : {60.f, 100.f, 146.f})
        penCurve(p,
            {{x - along.x * 34, dialY - along.y * 34},
                {x + along.x * reach, dialY + along.y * reach}},
            18 - reach / 12, sand);
    metalRing(p, middle, 0, 22, RGB(190, 146, 84));
}

void drawDial(Plate& p, const WristState& state, const Dial& dial) {
    const bool known = dial.value >= 0, hot = state.hover == dial.key;
    const float fraction = known ? std::min(1.f, dial.value / dial.full) : 0.f;
    dialScale(p, dial, fraction);
    if (known && !state.inspect)
        dialNeedle(p, dial.x, fraction);
    else
        p.stamp(
            dial.x - 130, dialY - 4, 260, 84, known ? std::to_wstring(dial.value) : L"--", sand);
    p.label(dial.x - 139, dialY + 54, 278, hot ? dial.hoverCaption : dial.caption,
        hot ? lamplight : dial.color);
}

// The direction mark runs around this scale in the panel shader, so it
// responds to a head turn even while the worker is setting the distance.
void compass(Plate& p, const WristState& state) {
    constexpr int x = 705;
    for (int i = 0; i < 32; ++i) {
        const float angle = i * 6.2831853f / 32;
        const auto at = [&](float radius) {
            return Point{x + radius * std::sin(angle), dialY - radius * std::cos(angle)};
        };
        const bool cardinal = i % 8 == 0;
        penLine(p, at(163), at(cardinal ? 130.f : 149.f), cardinal ? 9.f : 4.f, sand);
    }
    p.stamp(x - 113, dialY - 21, 226, 65, rangeLabel(state.pinMeters), lamplight);
    p.stamp(x - 90, dialY + 42, 180, 42, state.hover == Squad ? L"SQUAD" : L"PIN", red);
}

// Pictures etched into the brass, by a hand that had other things to do.
void etch(Plate& p, float x, float y, const std::vector<std::vector<Point>>& lines) {
    for (const auto& line : lines) {
        std::vector<Point> path;
        for (const Point& at : line)
            path.push_back({x + at.x, y + at.y});
        penCurve(p, path, 10, iron);
    }
}

void tentIcon(Plate& p, float x, float y) {
    etch(p, x, y,
        {{{-56, 38}, {-30, 6}, {6, -46}}, {{-6, -46}, {28, 4}, {56, 38}}, {{-62, 40}, {62, 40}},
            {{0, -34}, {-8, 4}, {-18, 38}}, {{0, -34}, {10, 4}, {18, 38}}});
}

void packIcon(Plate& p, float x, float y) {
    etch(p, x, y,
        {{{-34, -28}, {-42, 6}, {-40, 42}, {-18, 50}, {18, 50}, {40, 42}, {42, 6}, {34, -28}},
            {{-34, -28}, {-20, -40}, {20, -40}, {34, -28}}, // Shoulders
            {{-46, -46}, {-40, -56}, {40, -56}, {46, -46}, {40, -38}, {-40, -38}, {-46, -46}},
            {{-40, 2}, {-20, 14}, {20, 14}, {40, 2}},     // Flap
            {{-14, 12}, {-14, 30}}, {{14, 12}, {14, 30}}, // Straps
            {{-46, -4}, {-56, 14}, {-50, 34}}, {{46, -4}, {56, 14}, {50, 34}}});
}

void bookIcon(Plate& p, float x, float y) {
    etch(p, x, y,
        {{{0, -28}, {0, 42}}, {{0, -28}, {-26, -42}, {-54, -36}}, {{0, -28}, {26, -42}, {54, -36}},
            {{0, 42}, {-26, 28}, {-54, 34}}, {{0, 42}, {26, 28}, {54, 34}}, {{-54, -36}, {-54, 34}},
            {{54, -36}, {54, 34}}});
    for (float side : {-1.f, 1.f})
        for (float line : {-20.f, -4.f, 12.f})
            penCurve(p, {{x + side * 12, y + line + 4}, {x + side * 42, y + line - 4}}, 5, iron);
}

void timeIcon(Plate& p, float x, float y) {
    hourglass(p, {x, y}, iron, RGB(110, 76, 38));
}

struct Key {
    const wchar_t* caption;
    bool on;
    void (*icon)(Plate&, float x, float y);
};

void drawKey(Plate& p, const WristState& state, int index, const Key& key) {
    const bool hot = state.hover == wristKeys[index], down = state.down == wristKeys[index];
    const float x = keyLeft(index) + keyWidth * .5f, y = down ? 614.f : 606.f;
    metalRing(p, {x, y}, 0, 91, down || hot ? lamplight : key.on ? amber : RGB(186, 146, 88));
    if (hot)
        p.label(int(x) - 88, int(y) - 28, 176, key.caption, iron);
    else
        key.icon(p, x, y);
}
} // namespace

// The model cuts its two dials and four seals out of this sheet.
void drawBracer(Plate& p, const WristState& s) {
    p.lay([](Plate& blank) { blank.box(0, 0, wristWidth, wristHeight, iron); });
    drawDial(p, s, {255, s.blood, fullBlood, Body, red, L"BLOOD", L"BODY"});
    if (s.pinMeters >= 0)
        compass(p, s);
    else
        drawDial(p, s, {705, s.hunger, fullHunger, Squad, amber, L"FOOD", L"SQUAD"});
    const Key keys[] = {{L"HOME", false, tentIcon}, {L"PACK", s.pack, packIcon},
        {L"BOOK", s.guide, bookIcon}, {s.paused ? L"PLAY" : L"PAUSE", s.paused, timeIcon}};
    for (int i = 0; i < 4; ++i)
        drawKey(p, s, i, keys[i]);
}
} // namespace okvr::art
