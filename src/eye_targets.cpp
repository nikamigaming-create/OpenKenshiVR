// SPDX-License-Identifier: GPL-3.0-or-later
#include "eye_targets.hpp"
#include "d3d_check.hpp"

namespace okvr {
using Microsoft::WRL::ComPtr;

namespace {
ComPtr<ID3D11Texture2D> textureOf(ID3D11View* view) {
    ComPtr<ID3D11Resource> resource;
    view->GetResource(&resource);
    ComPtr<ID3D11Texture2D> texture;
    check(resource.As(&texture), "A stereo view must reference a 2D texture");
    return texture;
}

// Depth formats cannot also be sampled, so the twin is typeless.
DXGI_FORMAT resourceFormat(DXGI_FORMAT format) {
    switch (format) {
    case DXGI_FORMAT_D32_FLOAT:
        return DXGI_FORMAT_R32_TYPELESS;
    case DXGI_FORMAT_D24_UNORM_S8_UINT:
        return DXGI_FORMAT_R24G8_TYPELESS;
    case DXGI_FORMAT_D16_UNORM:
        return DXGI_FORMAT_R16_TYPELESS;
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
        return DXGI_FORMAT_R32G8X24_TYPELESS;
    default:
        return format;
    }
}

DXGI_FORMAT sampledDepthFormat(DXGI_FORMAT format) {
    switch (resourceFormat(format)) {
    case DXGI_FORMAT_R32_TYPELESS:
        return DXGI_FORMAT_R32_FLOAT;
    case DXGI_FORMAT_R16_TYPELESS:
        return DXGI_FORMAT_R16_UNORM;
    case DXGI_FORMAT_R24G8_TYPELESS:
        return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    case DXGI_FORMAT_R32G8X24_TYPELESS:
        return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    default:
        return DXGI_FORMAT_UNKNOWN;
    }
}
} // namespace

void EyeTargets::beginFrame() {
    ++frame_;
    releaseIdleInputs();
}

// Cached array views retain the game's source texture. Let streamed assets
// unload after they stop being sampled; recreate views on reuse. Targets own
// stereo history separately and never borrow these entries.
void EyeTargets::releaseIdleInputs() {
    constexpr uint64_t framesBetweenSweeps = 60, idleFrames = 120;
    if (frame_ % framesBetweenSweeps)
        return;
    for (auto i = inputs_.begin(); i != inputs_.end();)
        if (frame_ - i->second.touched > idleFrames)
            i = inputs_.erase(i);
        else
            ++i;
}

void EyeTargets::clear() {
    inputs_.clear();
    colors_.clear();
    depths_.clear();
    targets_.clear();
}

EyeTargets::Target* EyeTargets::find(ID3D11Texture2D* original) const {
    const auto found = targets_.find(original);
    return found == targets_.end() ? nullptr : found->second.get();
}

EyeTargets::Target* EyeTargets::find(ID3D11View* original) const {
    return find(textureOf(original).Get());
}

void EyeTargets::refresh(Target& target) {
    const auto mips = target.desc.MipLevels;
    for (unsigned eye = 0; eye < 2; ++eye)
        for (unsigned mip = 0; mip < mips; ++mip) {
            context_->CopySubresourceRegion(target.eyes.Get(), D3D11CalcSubresource(mip, eye, mips),
                0, 0, 0, target.original.Get(), mip, nullptr);
            ++stats_.initializationCopies;
        }
    target.needsRefresh = false;
}

EyeTargets::Target& EyeTargets::promote(ID3D11Texture2D* original) {
    if (auto existing = find(original)) {
        if (existing->needsRefresh)
            refresh(*existing);
        return *existing;
    }
    auto target = std::make_unique<Target>();
    target->original = original;
    original->GetDesc(&target->desc);
    auto desc = target->desc;
    if (desc.ArraySize != 1 || desc.SampleDesc.Count != 1 || desc.Usage != D3D11_USAGE_DEFAULT
        || desc.CPUAccessFlags || (desc.MiscFlags & ~D3D11_RESOURCE_MISC_GENERATE_MIPS))
        throw std::runtime_error(
            "Stereo target requires a default, single-sample, non-shared 2D resource");
    desc.ArraySize = 2;
    desc.Format = resourceFormat(desc.Format);
    desc.BindFlags |= D3D11_BIND_SHADER_RESOURCE;
    check(device_->CreateTexture2D(&desc, nullptr, &target->eyes),
        "Promote game target to two eye layers");
    refresh(*target);
    ++stats_.resourceAllocations;
    return *targets_.emplace(original, std::move(target)).first->second;
}

const EyeTargets::Output<ID3D11RenderTargetView>& EyeTargets::output(
    ID3D11RenderTargetView* original) {
    const auto found = colors_.find(original);
    if (found != colors_.end()) {
        if (found->second.target->needsRefresh)
            refresh(*found->second.target);
        return found->second;
    }
    D3D11_RENDER_TARGET_VIEW_DESC desc{};
    original->GetDesc(&desc);
    if (desc.ViewDimension != D3D11_RTV_DIMENSION_TEXTURE2D)
        throw std::runtime_error("Unsupported stereo RTV dimension");
    const auto mip = desc.Texture2D.MipSlice;
    desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
    desc.Texture2DArray = {mip, 0, 2};
    auto& target = promote(textureOf(original).Get());
    Output<ID3D11RenderTargetView> created{original, nullptr, &target};
    check(device_->CreateRenderTargetView(target.eyes.Get(), &desc, &created.eyes), "Stereo RTV");
    return colors_.emplace(original, std::move(created)).first->second;
}

const EyeTargets::Output<ID3D11DepthStencilView>& EyeTargets::output(
    ID3D11DepthStencilView* original) {
    const auto found = depths_.find(original);
    if (found != depths_.end()) {
        if (found->second.target->needsRefresh)
            refresh(*found->second.target);
        return found->second;
    }
    D3D11_DEPTH_STENCIL_VIEW_DESC desc{};
    original->GetDesc(&desc);
    if (desc.ViewDimension != D3D11_DSV_DIMENSION_TEXTURE2D)
        throw std::runtime_error("Unsupported stereo DSV dimension");
    const auto mip = desc.Texture2D.MipSlice;
    desc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
    desc.Texture2DArray = {mip, 0, 2};
    auto& target = promote(textureOf(original).Get());
    Output<ID3D11DepthStencilView> created{original, nullptr, &target};
    check(device_->CreateDepthStencilView(target.eyes.Get(), &desc, &created.eyes), "Stereo DSV");
    return depths_.emplace(original, std::move(created)).first->second;
}

// A retained view keeps its immutable descriptor and source alive. Commits
// only after validation, so a failed first use can retry.
void EyeTargets::open(CachedInput& cached, ID3D11ShaderResourceView* original) {
    D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
    original->GetDesc(&desc);
    if (desc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
        throw std::runtime_error("Transformed texture slot has a non-2D resource view");
    cached.source = textureOf(original);
    cached.desc = desc;
    cached.original = original;
}

EyeTargets::Input EyeTargets::input(ID3D11ShaderResourceView* original) {
    if (!original)
        return {};
    auto& cached = inputs_[original];
    cached.touched = frame_;
    if (!cached.original)
        open(cached, original);
    // Promotion and authoritative writes can change after this view was
    // cached. Never cache the stereo decision. Targets are only ever added
    // while inputs live, so most static textures need no second search.
    if (!cached.target && cached.targetsSearched != targets_.size()) {
        cached.target = find(cached.source.Get());
        cached.targetsSearched = targets_.size();
    }
    const bool stereo = cached.target && cached.target->written;
    auto& view = stereo ? cached.stereo : cached.shared;
    if (!view) {
        auto desc = cached.desc;
        const auto mip = desc.Texture2D.MostDetailedMip, levels = desc.Texture2D.MipLevels;
        desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        desc.Texture2DArray = {mip, levels, 0, stereo ? 2u : 1u};
        check(device_->CreateShaderResourceView(
                  stereo ? cached.target->eyes.Get() : cached.source.Get(), &desc, &view),
            "Array shader resource view");
    }
    return {view.Get(), stereo};
}

ID3D11ShaderResourceView* EyeTargets::sceneDepth(unsigned width, unsigned height) {
    Target* best = nullptr;
    // Only this frame's world passes at full eye resolution are eligible.
    // Ignore shadow, downsample, cleared and stale targets.
    for (auto& entry : targets_) {
        auto& t = *entry.second;
        const bool eligible = t.written && t.worldFrame == frame_ && t.worldDepthDraws
            && t.desc.Width == width && t.desc.Height == height && t.desc.MipLevels == 1;
        if (eligible && (!best || t.worldDepthDraws > best->worldDepthDraws))
            best = &t;
    }
    if (!best)
        return nullptr;
    if (!best->sceneDepth) {
        D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
        desc.Format = sampledDepthFormat(best->desc.Format);
        desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        desc.Texture2DArray = {0, 1, 0, 2};
        if (desc.Format == DXGI_FORMAT_UNKNOWN
            || FAILED(
                device_->CreateShaderResourceView(best->eyes.Get(), &desc, &best->sceneDepth)))
            return nullptr;
    }
    return best->sceneDepth.Get();
}
} // namespace okvr
