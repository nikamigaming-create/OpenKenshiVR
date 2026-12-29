// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gear_art.hpp"
#include <vector>

// Marks made by hand. No two strokes are alike, but each keeps its shape
// from one repaint to the next.
namespace okvr::art {
struct Point {
    float x, y;
};

// Smooth noise between 0 and 1.
float roughness(float x, float y);

// Lays ink over one pixel. Coverage runs from 0 to 1.
void blend(uint32_t& pixel, COLORREF ink, float coverage);

// Paper, cloth or hide which has seen years of use: stained, and darker
// towards its worn edges and its fold, if it has one. A piece smaller than
// the plate is cut by hand and lets what lies beneath show.
void agedSheet(Plate& plate, const SlateBox& at, COLORREF color, int fold = -1);

// A strip of hide sewn on, with stamped words.
void leatherTag(Plate& plate, const SlateBox& at, const std::wstring& text, int size, bool hot);

void penCurve(Plate& plate, const std::vector<Point>& path, float width, COLORREF color);
void penLine(Plate& plate, Point from, Point to, float width, COLORREF color);

// A loop around something, drawn in one go.
void pencilRing(Plate& plate, const SlateBox& around, COLORREF color);

// One sweep of a loaded brush, which runs dry towards the end.
void brushSweep(Plate& plate, const SlateBox& over, COLORREF color);

void hourglass(Plate& plate, Point middle, COLORREF color, COLORREF grains);

// A worn metal disc, or a ring around an inner radius, lit from the upper left.
void metalRing(Plate& plate, Point middle, float inner, float outer, COLORREF color);

void compassRose(Plate& plate, Point center);

// Counting strokes in fives.
void tally(Plate& plate, int x, int y, int height, int count, COLORREF color);

// A short row of slanted strokes which fills up from the left.
void hatchBar(Plate& plate, const SlateBox& at, float fraction, COLORREF color);

// A rubber stamp, set slightly askew and unevenly inked.
void stampText(Plate& plate, const SlateBox& at, const std::wstring& text, int size, COLORREF color,
    bool framed);

// Kenshi's people as a surgeon would sketch them, 600 tall and hanging from
// the crown. Limbs in percent: left and right arm, left and right leg.
void drawFigure(Plate& plate, int x, int y, const std::array<int, 4>& limbs);
} // namespace okvr::art
