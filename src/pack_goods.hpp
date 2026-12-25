// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gear_builder.hpp"
#include "okvr/pack.hpp"
#include "pack_model.hpp"

namespace okvr {
// One item as it lies in the pack. Built in cells, centred on its own
// footprint, then placed in a bay or held in the hand.
struct Goods : gear::MeshBuilder {
    // The game's own mesh, scaled into the footprint. False if it is unusable.
    bool model(const OkvrPackItem& item, const ItemShape& points);
    // A recognisable stand-in for its kind.
    void proxy(const OkvrPackItem& item);
    // Stacks a few copies, while they stay within the vertex budget.
    void pile(const OkvrPackItem& item, size_t budget);
    void retain(const OkvrPackItem& item, bool flap);
    void tally(const OkvrPackItem& item);

    void placeIn(const PackBay& bay, const OkvrPackItem& item);
    void placeInHand(const OkvrPackItem& item);

private:
    void wrappedWeapon(float w, float h, int count);
    void boundBook(float x, float y);
    void lump(float x, float y, uint32_t color);
    void bundle(float x, float y, bool medical);
    float depth(float least) const;
    void markPacked();
};
} // namespace okvr
