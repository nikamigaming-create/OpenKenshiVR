// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <d3d11.h>
#include <windows.h>
#include <wrl/client.h>
#include <string>

// What the opt-in diagnostics share for reading images back.
namespace okvr {
// Set by a developer who wants captures. Empty if there is none.
inline std::wstring captureDirectory() {
    constexpr wchar_t name[] = L"OKVR_CAPTURE_DIR";
    std::wstring value(GetEnvironmentVariableW(name, nullptr, 0), L'\0');
    if (!value.empty())
        value.resize(GetEnvironmentVariableW(name, &value[0], DWORD(value.size())));
    return value;
}

enum class PixelOrder { Unsupported, Rgba, Bgra };

inline PixelOrder pixelOrder(DXGI_FORMAT format) {
    switch (format) {
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        return PixelOrder::Rgba;
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        return PixelOrder::Bgra;
    default:
        return PixelOrder::Unsupported;
    }
}

// A texture for the CPU to read one subresource of the described one. Null on
// failure.
inline Microsoft::WRL::ComPtr<ID3D11Texture2D> createReadback(
    ID3D11DeviceContext* context, D3D11_TEXTURE2D_DESC desc) {
    desc.MipLevels = desc.ArraySize = 1;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = desc.MiscFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    context->GetDevice(&device);
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    device->CreateTexture2D(&desc, nullptr, &texture);
    return texture;
}
} // namespace okvr
