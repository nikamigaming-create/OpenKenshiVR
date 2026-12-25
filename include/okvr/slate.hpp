// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "game_bridge.h"
#include <algorithm>
#include <memory>

namespace okvr {
constexpr int slateWidth = 1400, slateHeight = 980;

struct SlateBox {
    int x{}, y{}, w{}, h{};

    bool contains(int u, int v) const { return u >= x && v >= y && u < x + w && v < y + h; }
};

// Conversation and orders share one sheet. Drawing and touch use the same
// boxes, so a line is exactly as large as the finger target behind it.
struct SlateLayout {
    OkvrSlateState state{};

    unsigned count() const { return std::min(state.lineCount, OKVR_SLATE_LINES); }

    bool talk() const { return state.mode == OKVR_SLATE_TALK; }

    // Orders can be put down. A conversation needs an answer.
    SlateBox close() const { return talk() ? SlateBox{} : SlateBox{1150, 24, 214, 78}; }

    SlateBox body() const {
        return talk() ? SlateBox{52, 132, 1296, count() > 5 ? 230 : 330} : SlateBox{};
    }

    SlateBox line(unsigned i) const {
        const unsigned n = count();
        if (i >= n)
            return {};
        const int top = talk() ? body().y + body().h + 22 : 136, space = slateHeight - 34 - top;
        const bool split = n > 8;
        const int rows = int(split ? (n + 1) / 2 : n), pitch = std::min(space / rows, 128);
        const int width = split ? 642 : 1296, row = int(i) % rows, column = int(i) / rows;
        return {52 + column * (width + 12), top + row * pitch, width, pitch - 10};
    }

    // One-based line, count()+1 for the close tab, or zero.
    unsigned hit(int x, int y) const {
        for (unsigned i = 0; i < count(); ++i)
            if (line(i).contains(x, y))
                return i + 1;
        return close().contains(x, y) ? OKVR_SLATE_LINES + 1 : 0;
    }
};
} // namespace okvr
