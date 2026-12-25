// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ink.hpp"

// How people and their orders are written down, in the journal and on the map.
namespace okvr::art {
constexpr UINT rightAligned = oneLine | DT_RIGHT | DT_END_ELLIPSIS;

// Whatever the finger points at gets ringed in red pencil.
void ringed(Plate& plate, const SlateBox& box, bool hot);
void rule(Plate& plate, int x, int y, int w);

struct RowLook {
    bool self, picked, carried, hot;
};

// A line in the muster roll. Those picked are daubed with ochre.
void musterRow(Plate& plate, const SlateBox& box, const OkvrSquadMember& member, RowLook look);

const wchar_t* orderName(unsigned order);
void pageKey(Plate& plate, const SlateBox& box, const wchar_t* text, bool hot);
// Stamped in a frame once everybody it goes to has the order.
void orderKey(
    Plate& plate, const SlateBox& box, const wchar_t* text, bool on, bool usable, bool hot);
} // namespace okvr::art
