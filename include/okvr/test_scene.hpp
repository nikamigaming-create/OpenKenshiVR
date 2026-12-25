// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "xr_host.hpp"
#include <filesystem>
#include <unordered_map>

namespace okvr {
class TestScene {
public:
    TestScene(ID3D11Device* device, UINT width, UINT height);
    void renderStereo(ID3D11Texture2D* target, const Eye& leftEye, const Eye& rightEye,
        const Hand& left, const Hand& right);
    void save(ID3D11Texture2D* target, unsigned eye, const std::filesystem::path& path);
    void writeMetrics(const std::filesystem::path& path) const;

private:
    struct GpuSample {
        ComPtr<ID3D11Query> begin, end, disjoint, statistics;
        bool pending{};
    };

    void createDepth();
    void createShaders();
    void createGeometry();
    ID3D11RenderTargetView* view(ID3D11Texture2D* target);
    void collect(GpuSample& query);

    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<ID3D11Texture2D> depth_;
    std::unordered_map<ID3D11Texture2D*, ComPtr<ID3D11RenderTargetView>> targets_;
    ComPtr<ID3D11DepthStencilView> dsv_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<ID3D11InputLayout> layout_;
    ComPtr<ID3D11Buffer> vertices_, constants_;
    ComPtr<ID3D11RasterizerState> raster_;
    std::array<GpuSample, 8> queries_;
    std::vector<double> gpuTimes_;
    uint64_t rendered_{}, vsInvocations_{};
    UINT vertexCount_{};
    UINT width_, height_;
};
} // namespace okvr
