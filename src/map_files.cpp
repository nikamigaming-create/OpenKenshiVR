// SPDX-License-Identifier: GPL-3.0-or-later
#include "map_files.hpp"
#include <execution>
#include <fstream>
#include <numeric>

namespace okvr {
namespace {
constexpr char terrainFile[] = "data/newland/land/fullmap.tif";
constexpr char paintingFile[] = "data/gui/gfx/GUI_Map.dds";

template <class T>
bool readAt(std::ifstream& in, std::streamoff at, T* to, size_t count) {
    in.seekg(at);
    in.read(reinterpret_cast<char*>(to), std::streamsize(count * sizeof(T)));
    return bool(in);
}

// A TIFF of plain 16-bit rows in a single strip.
struct Terrain {
    std::ifstream in{terrainFile, std::ios::binary};
    unsigned side{};
    std::streamoff first{};

    Terrain() {
        enum Tag : uint16_t { Width = 256, Height, Bits, Compression, Strips = 273 };

        struct Header {
            char order[2];
            uint16_t magic;
            uint32_t directory;
        } header{};

        uint16_t entries = 0;
        if (!in || !readAt(in, 0, &header, 1) || header.order[0] != 'I' || header.magic != 42
            || !readAt(in, header.directory, &entries, 1))
            return;
        unsigned width = 0, height = 0, bits = 0, packing = 0;
        for (unsigned i = 0; i < entries; ++i) {
#pragma pack(push, 1)

            struct Entry {
                uint16_t tag, type;
                uint32_t count, value;
            } entry{};

#pragma pack(pop)
            if (!readAt(in, header.directory + 2 + 12 * std::streamoff(i), &entry, 1))
                return;
            if (entry.count != 1)
                continue;
            switch (entry.tag) {
            case Width:
                width = entry.value;
                break;
            case Height:
                height = entry.value;
                break;
            case Bits:
                bits = entry.value;
                break;
            case Compression:
                packing = entry.value;
                break;
            case Strips:
                first = entry.value;
                break;
            }
        }
        if (width == height && width > 1 && width <= 65536 && bits == 16 && packing == 1)
            side = width;
    }
};

// Kenshi's painted map is a DXT1 texture with mips.
struct Painting {
    std::ifstream in{paintingFile, std::ios::binary};
    unsigned side{};
    std::streamoff first = 128;

    Painting() {
        uint32_t header[32]{};
        if (!in || !readAt(in, 0, header, 32) || std::memcmp(header, "DDS ", 4)
            || std::memcmp(&header[21], "DXT1", 4) || header[3] != header[4] || header[3] % 4
            || header[3] > 16384)
            return;
        side = header[3];
    }

    size_t rowBytes() const { return size_t(side / 4) * 8; }

    // To the smallest level which still has a pixel for every pixel asked for.
    void coarsen(double pixels, unsigned side_) {
        while (pixels >= 2. * side_ && side > 8) {
            first += std::streamoff(rowBytes()) * (side / 4);
            side /= 2;
            pixels /= 2;
        }
    }
};

struct Rgb {
    int r, g, b;
};

Rgb unpack(uint16_t c) {
    return {(c >> 11) * 255 / 31, (c >> 5 & 63) * 255 / 63, (c & 31) * 255 / 31};
}

uint32_t texel(const uint8_t* block, unsigned x, unsigned y) {
    uint16_t ends[2];
    std::memcpy(ends, block, 4);
    const Rgb a = unpack(ends[0]), b = unpack(ends[1]);
    const unsigned code = block[4 + y] >> (2 * x) & 3;
    const bool four = ends[0] > ends[1];
    const auto mix = [&](int p, int q) -> uint32_t {
        switch (code) {
        case 0:
            return p;
        case 1:
            return q;
        case 2:
            return four ? (2 * p + q) / 3 : (p + q) / 2;
        default:
            return four ? (p + 2 * q) / 3 : 0;
        }
    };
    return mix(a.r, b.r) << 16 | mix(a.g, b.g) << 8 | mix(a.b, b.b);
}

struct Rows {
    std::vector<int> numbers;

    explicit Rows(int count) : numbers(size_t(count)) {
        std::iota(numbers.begin(), numbers.end(), 0);
    }

    template <class F>
    void each(F work) const {
        std::for_each(std::execution::par, numbers.begin(), numbers.end(), work);
    }
};

// The corner of a view as a share of the world.
double cornerOf(float middle, const MapView& view) {
    return (double(middle) - view.span() / 2) / OKVR_WORLD_SPAN + .5;
}
} // namespace

std::vector<float> readHeights(const MapView& view, int side) {
    Terrain terrain;
    if (!terrain.side)
        return {};
    const double share = view.span() / OKVR_WORLD_SPAN, last = terrain.side - 1.;
    const double left = cornerOf(view.x, view) * last, top = cornerOf(view.z, view) * last;
    const double step = share * last / (side - 1);
    const int from = std::clamp(int(left), 0, int(last)),
              count = std::min(int(share * last) + 2, int(last) + 1 - from);
    // Rows come off the disk in order, and are then resampled together.
    std::vector<uint16_t> raw(size_t(count) * side);
    for (int j = 0; j < side; ++j) {
        const auto row = std::streamoff(std::clamp(top + j * step, 0., last));
        if (!readAt(terrain.in, terrain.first + (row * terrain.side + from) * 2,
                &raw[size_t(j) * count], size_t(count)))
            return {};
    }
    std::vector<float> heights(size_t(side) * side);
    const int reach = std::max(1, int(step));
    Rows(side).each([&](int j) {
        const uint16_t* const row = &raw[size_t(j) * count];
        for (int i = 0; i < side; ++i) {
            const int start = std::min(int(left + i * step) - from, count - 1),
                      end = std::min(start + reach, count);
            unsigned sum = 0;
            for (int k = start; k < end; ++k)
                sum += row[k];
            heights[size_t(j) * side + i] = sum / (65535.f * (end - start));
        }
    });
    return heights;
}

std::vector<uint32_t> readPainting(const MapView& view, int side) {
    Painting painting;
    if (!painting.side)
        return {};
    const double share = view.span() / OKVR_WORLD_SPAN;
    painting.coarsen(share * painting.side, unsigned(side));
    const double full = painting.side, step = share * full / side;
    const double left = cornerOf(view.x, view) * full, top = cornerOf(view.z, view) * full;
    const int blocks = int(painting.side / 4);
    const int firstRow = std::clamp(int(top) / 4, 0, blocks - 1),
              lastRow = std::clamp(int(top + side * step) / 4, 0, blocks - 1);
    std::vector<uint8_t> raw(painting.rowBytes() * (lastRow - firstRow + 1));
    if (!readAt(painting.in, painting.first + std::streamoff(painting.rowBytes()) * firstRow,
            raw.data(), raw.size()))
        return {};
    std::vector<uint32_t> pixels(size_t(side) * side);
    Rows(side).each([&](int j) {
        const int y = std::clamp(int(top + (j + .5) * step), firstRow * 4, lastRow * 4 + 3);
        const uint8_t* const row = &raw[painting.rowBytes() * (y / 4 - firstRow)];
        for (int i = 0; i < side; ++i) {
            const int x = std::clamp(int(left + (i + .5) * step), 0, int(painting.side) - 1);
            pixels[size_t(j) * side + i] = texel(row + size_t(x / 4) * 8, x % 4, y % 4);
        }
    });
    return pixels;
}
} // namespace okvr
