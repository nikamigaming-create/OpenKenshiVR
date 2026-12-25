// SPDX-License-Identifier: GPL-3.0-or-later
#include "finish_textures.hpp"
#include "d3d_check.hpp"
#include <algorithm>

namespace okvr {
namespace {
D3D11_TEXTURE2D_DESC compressedTexture(
    unsigned width, unsigned height, size_t mips, DXGI_FORMAT format) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = UINT(mips);
    desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = format;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    return desc;
}
} // namespace

const FinishTextures::Baked* FinishTextures::gear(Shape shape) {
    const auto* finish = gearFinish(shape);
    if (!finish)
        return nullptr;
    auto& baked = baked_[finish];
    if (!baked.surface) {
        baked.colour = bake(finish->colour, finish->size);
        baked.surface = bake(finish->surface, finish->size);
    }
    return &baked;
}

FinishTextures::ComPtr<ID3D11ShaderResourceView> FinishTextures::bake(
    const std::vector<std::vector<uint8_t>>& chain, unsigned size) const {
    std::vector<D3D11_SUBRESOURCE_DATA> mips;
    for (const auto& level : chain)
        mips.push_back({level.data(), std::max(1u, (size >> mips.size()) / 4) * 16, 0});
    const auto desc = compressedTexture(size, size, mips.size(), DXGI_FORMAT_BC3_UNORM);
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> view;
    check(device_->CreateTexture2D(&desc, mips.data(), &texture), "Gear finish");
    check(device_->CreateShaderResourceView(texture.Get(), nullptr, &view), "Gear finish view");
    return view;
}

ID3D11ShaderResourceView* FinishTextures::item(const std::string& diffuse, uint64_t frame) {
    auto* const item = entry(diffuse, frame);
    if (!item)
        return nullptr;
    if (const auto image = item->reading.take())
        item->view = create(*image);
    return item->view.Get();
}

// Starts to read a texture which is asked for the first time. A failure is
// remembered as an empty view, not retried every frame.
FinishTextures::Item* FinishTextures::entry(const std::string& diffuse, uint64_t frame) {
    // At most 32 compressed mip chains (under 43 MiB at BC3).
    constexpr size_t retained = 32;
    const auto found = items_.find(diffuse);
    if (found != items_.end()) {
        found->second.lastUsed = frame;
        return &found->second;
    }
    if (items_.size() >= retained) {
        const auto oldest = std::min_element(items_.begin(), items_.end(),
            [](const auto& a, const auto& b) { return a.second.lastUsed < b.second.lastUsed; });
        if (oldest->second.lastUsed == frame)
            return nullptr;
        items_.erase(oldest);
    }
    auto& item = items_[diffuse];
    item.lastUsed = frame;
    item.reading.start(work_, [diffuse] { return itemTexture(diffuse); });
    return &item;
}

FinishTextures::ComPtr<ID3D11ShaderResourceView> FinishTextures::create(
    const ItemTexture& image) const {
    if (image.mips.empty())
        return {};
    std::vector<D3D11_SUBRESOURCE_DATA> mips;
    for (const auto& mip : image.mips)
        mips.push_back({mip.blocks.data(), mip.pitch, 0});
    const auto format = image.dxt == 1 ? DXGI_FORMAT_BC1_UNORM
        : image.dxt == 3               ? DXGI_FORMAT_BC2_UNORM
                                       : DXGI_FORMAT_BC3_UNORM;
    const auto& largest = image.mips.front();
    const auto desc = compressedTexture(largest.width, largest.height, mips.size(), format);
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> view;
    if (FAILED(device_->CreateTexture2D(&desc, mips.data(), &texture)))
        return {};
    device_->CreateShaderResourceView(texture.Get(), nullptr, &view);
    return view;
}
} // namespace okvr
