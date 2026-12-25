// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/math.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace okvr {
// Read just positions, first UVs and the colour mip chain. No material
// scripts, skeletons or game GPU resources are needed by the pack.
struct ItemPoint : Vec3 {
    float u{}, v{};
    bool textured{};
};

using ItemShape = std::vector<ItemPoint>;
ItemShape readItemShape(const std::vector<uint8_t>& bytes);
// Empty if the game has no usable mesh of that name. Safe on any thread.
std::shared_ptr<const ItemShape> itemShape(const std::string& model);

struct ItemTexture {
    static constexpr unsigned maxSize = 1024;

    struct Level {
        unsigned width, height, pitch;
        std::vector<uint8_t> blocks;
    };

    unsigned dxt{};
    std::vector<Level> mips;
};

ItemTexture readItemTexture(const std::vector<uint8_t>& bytes);
ItemTexture itemTexture(const std::string& diffuse);
} // namespace okvr
