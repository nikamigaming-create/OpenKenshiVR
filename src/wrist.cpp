// SPDX-License-Identifier: GPL-3.0-or-later
#include "gear_art.hpp"
#include <algorithm>
#include <execution>
#include <numeric>

namespace okvr {
namespace {
// Keep scratches and stains stationary during page changes, hover and
// updates to the needles. The mottling tile is built only once.
class Wear {
    static constexpr int side = 256;
    std::array<int8_t, side * side> tile_{};

    static int hash(unsigned x, unsigned y) {
        unsigned n = x * 0x1f1f1f1fu + y * 0x6c8e9cf5u;
        n = (n ^ (n >> 16)) * 0x45d9f3bu;
        return int((n ^ (n >> 16)) & 255) - 128;
    }

    // Bilinear value noise which repeats with the tile.
    static int mottle(int x, int y, int span) {
        const int column = x / span, row = y / span, cells = side / span;
        const int u = x % span, v = y % span;
        auto along = [&](int k) {
            return (hash(column, k) * (span - u) + hash((column + 1) % cells, k) * u) / span;
        };
        return (along(row) * (span - v) + along((row + 1) % cells) * v) / (span * 6);
    }

public:
    Wear() {
        for (int y = 0; y < side; ++y)
            for (int x = 0; x < side; ++x) {
                int grit = hash(x, y) / 9;
                for (int span : {4, 16, 64})
                    grit += mottle(x, y, span);
                tile_[y * side + x] = int8_t(grit);
            }
    }

    int operator()(int x, int y) const { return tile_[(y & (side - 1)) * side + (x & (side - 1))]; }
};

int grain(const Wear& wear, const WristState& state, int x, int y) {
    const int material = wear(x, y) + wear(x / 3 + 71, y / 3 + 22) / 2;
    if (state.lining)
        return material / 3 + ((x + 2 * y) % 6 < 3 ? 4 : -4); // woven
    return state.book || state.slate || state.map ? material / 2 : material;
}

// GDI stores BGR. Returns opaque RGBA with the wear and shadow applied.
uint32_t weathered(uint32_t pixel, int grain, int light) {
    auto channel = [&](unsigned shift) {
        const int value = int((pixel >> shift) & 255);
        return uint32_t(std::clamp((value + grain) * light / 256, 0, 255));
    };
    return 0xff000000u | (channel(0) << 16) | (channel(8) << 8) | channel(16);
}

void draw(art::Plate& plate, const WristState& state) {
    if (state.map)
        art::drawMap(plate, state);
    else if (state.slate)
        art::drawSlate(plate, state);
    else if (state.lining)
        art::drawLining(plate, state);
    else if (state.book)
        art::drawBook(plate, state);
    else
        art::drawBracer(plate, state);
}
} // namespace

std::vector<uint32_t> paintWrist(const WristState& state) {
    const int width = artWidth(state), height = artHeight(state);
    art::Plate plate(width, height);
    draw(plate, state);
    const uint32_t* drawn = plate.pixels();
    static const Wear wear;
    std::vector<uint32_t> rgba(width * height);
    std::vector<int> rows(height);
    std::iota(rows.begin(), rows.end(), 0);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int y) {
        for (int x = 0; x < width; ++x) {
            const int i = y * width + x;
            const int light = state.lining ? 256 - state.lining->shadeAt(x, y) : 256;
            rgba[i] = weathered(drawn[i], grain(wear, state, x, y), light);
        }
    });
    return rgba;
}
} // namespace okvr
