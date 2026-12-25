// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/background.hpp"
#include "okvr/gear_mesh.hpp"
#include "pack_model.hpp"
#include <d3d11.h>
#include <wrl/client.h>
#include <string>
#include <unordered_map>

namespace okvr {
// Textures of modelled gear and of the game's items packed in it.
class FinishTextures {
    template <class T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

public:
    struct Baked {
        ComPtr<ID3D11ShaderResourceView> colour, surface;
    };

    FinishTextures(ID3D11Device* device, std::launch work) : device_(device), work_(work) {}

    // Null for a built-in shape.
    const Baked* gear(Shape shape);
    // Null while the game's file is being read, if it is missing or
    // unsupported, or if this frame already shows as many different items as
    // are retained.
    ID3D11ShaderResourceView* item(const std::string& diffuse, uint64_t frame);

private:
    struct Item {
        ComPtr<ID3D11ShaderResourceView> view;
        Background<ItemTexture> reading;
        uint64_t lastUsed{};
    };

    ComPtr<ID3D11ShaderResourceView> bake(
        const std::vector<std::vector<uint8_t>>& chain, unsigned size) const;
    Item* entry(const std::string& diffuse, uint64_t frame);
    ComPtr<ID3D11ShaderResourceView> create(const ItemTexture& image) const;

    ComPtr<ID3D11Device> device_;
    std::launch work_;
    std::unordered_map<const GearFinish*, Baked> baked_;
    std::unordered_map<std::string, Item> items_;
};
} // namespace okvr
