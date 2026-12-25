// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "game_bridge.h"

// This exact predicate runs on both sides of the VC100 boundary. Never
// translate a bad drop into an automatic search for another free rectangle.
namespace okvr_pack {
inline bool same(const OkvrObjectKey& a, const OkvrObjectKey& b) {
    return a.type == b.type && a.container == b.container && a.containerSerial == b.containerSerial
        && a.index == b.index && a.serial == b.serial;
}

inline bool insideSize(int w, int h) {
    return w > 0 && w <= 64 && h > 0 && h <= 64;
}

inline bool inside(const OkvrPackSection& section, int x, int y, int w, int h) {
    return insideSize(section.width, section.height) && x >= 0 && y >= 0 && w > 0 && h > 0
        && w <= section.width && h <= section.height && x <= section.width - w
        && y <= section.height - h;
}

// A shop scrolls through one very tall grid. Cut it into shelves between rows
// which no item crosses, so every item keeps its place on its own shelf.
// Returns the row after the shelf which starts at first.
enum { shelfRows = 20 };

template <class Crosses>
int shelfEnd(int first, int height, const Crosses& crosses) {
    if (height - first <= shelfRows)
        return height;
    for (int row = first + shelfRows; row > first; --row)
        if (!crosses(row))
            return row;
    for (int row = first + shelfRows + 1; row < height; ++row)
        if (!crosses(row))
            return row;
    return height;
}

enum Fit { Fits, Unchanged, Outside, WrongSlot, Occupied, Full, Unavailable, Stack, InHand };

inline bool allowed(Fit fit) {
    return fit == Fits || fit == Stack;
}

inline bool canStart(const OkvrPackState& pack, unsigned index, unsigned destination) {
    if (!pack.revision || pack.overflow || pack.sectionCount > OKVR_PACK_SECTIONS
        || pack.itemCount > OKVR_PACK_ITEMS || index >= pack.itemCount
        || destination >= pack.sectionCount)
        return false;
    const OkvrPackItem& item = pack.items[index];
    if (item.section >= pack.sectionCount)
        return false;
    const OkvrPackSection& source = pack.sections[item.section];
    return source.enabled && pack.sections[destination].enabled
        && inside(source, item.x, item.y, item.width, item.height);
}

inline bool overlaps(const OkvrPackItem& other, int x, int y, int w, int h) {
    return other.x < x + w && x < other.x + other.width && other.y < y + h
        && y < other.y + other.height;
}

inline bool covers(const OkvrPackItem& other, int x, int y, int w, int h) {
    return other.x == x && other.y == y && other.width == w && other.height == h;
}

inline Fit check(const OkvrPackState& pack, unsigned index, unsigned destination, int x, int y) {
    if (!canStart(pack, index, destination))
        return Unavailable;
    const OkvrPackItem& what = pack.items[index];
    const OkvrPackSection& section = pack.sections[destination];
    if (!(what.compatible & (1u << destination)))
        return WrongSlot;
    if (!inside(section, x, y, what.width, what.height))
        return Outside;
    if (what.section == destination && what.x == x && what.y == y)
        return Unchanged;
    int count = 0;
    for (unsigned j = 0; j < pack.itemCount; ++j) {
        const OkvrPackItem& other = pack.items[j];
        if (j == index || other.section != destination)
            continue;
        if (!inside(section, other.x, other.y, other.width, other.height))
            return Unavailable;
        ++count;
        if (overlaps(other, x, y, what.width, what.height))
            return what.stackInto[destination] == j + 1
                    && covers(other, x, y, what.width, what.height)
                ? Stack
                : Occupied;
    }
    return section.limit > 0 && count >= section.limit ? Full : Fits;
}

inline bool validMove(
    const OkvrPackState& pack, const OkvrPackMove& move, const OkvrObjectKey& selected) {
    return move.revision && move.revision == pack.revision && same(selected, pack.owner)
        && allowed(check(pack, move.index, move.destination, move.x, move.y))
        && same(move.item, pack.items[move.index].key);
}
} // namespace okvr_pack
