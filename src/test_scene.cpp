// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/test_scene.hpp"
#include <d3dcompiler.h>
#include <d3d11_3.h>
#include <fstream>
#include <vector>
#include <string>
#include <algorithm>

namespace okvr {
namespace {
void checkedHr(HRESULT result, int line) {
    if (FAILED(result))
        throw std::runtime_error(
            "D3D11 test scene line " + std::to_string(line) + " failed: " + std::to_string(result));
}

#define hr(result) checkedHr((result), __LINE__)

struct Vertex {
    Vec3 position;
    Vec3 color;
    UINT object;
};

void box(std::vector<Vertex>& vertices, Vec3 center, Vec3 size, Vec3 color, UINT object = 0) {
    Vec3 p[8];
    for (int i = 0; i < 8; ++i)
        p[i] = center
            + Vec3{(i & 1 ? 1.f : -1.f) * size.x / 2, (i & 2 ? 1.f : -1.f) * size.y / 2,
                (i & 4 ? 1.f : -1.f) * size.z / 2};
    const int triangles[] = {0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3,
        0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5};
    for (unsigned i = 0; i < 36; ++i)
        vertices.push_back({p[triangles[i]], color * (0.65f + 0.07f * (i / 6)), object});
}

Mat4 model(Pose pose) {
    Mat4 result = view({{}, conjugate(pose.orientation)});
    result.m[0][3] = pose.position.x;
    result.m[1][3] = pose.position.y;
    result.m[2][3] = pose.position.z;
    return result;
}

std::vector<Vertex> sceneVertices() {
    std::vector<Vertex> vertices;
    for (int i = -8; i <= 8; ++i) {
        const float p = static_cast<float>(i);
        box(vertices, {p, 0, -4}, {0.012f, 0.01f, 16}, {0.15f, 0.25f, 0.3f});
        box(vertices, {0, 0, p - 4}, {16, 0.01f, 0.012f}, {0.15f, 0.25f, 0.3f});
    }
    box(vertices, {-0.8f, 0.75f, -3}, {0.7f, 1.5f, 0.7f}, {0.8f, 0.25f, 0.08f});
    box(vertices, {0.9f, 0.5f, -4}, {1, 1, 1}, {0.08f, 0.5f, 0.7f});
    box(vertices, {0, 1.5f, -6}, {0.3f, 3, 0.3f}, {0.6f, 0.65f, 0.3f});
    box(vertices, {}, {0.08f, 0.08f, 0.16f}, {0.1f, 0.4f, 1}, 1);
    box(vertices, {}, {0.08f, 0.08f, 0.16f}, {1, 0.5f, 0.1f}, 2);
    return vertices;
}

struct Constants {
    Mat4 vp[2], hand[2];
    UINT active[4]{};
};
} // namespace

TestScene::TestScene(ID3D11Device* device, UINT width, UINT height)
    : device_(device), width_(width), height_(height) {
    device_->GetImmediateContext(&context_);
    D3D11_FEATURE_DATA_D3D11_OPTIONS3 options{};
    hr(device_->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS3, &options, sizeof(options)));
    if (!options.VPAndRTArrayIndexFromAnyShaderFeedingRasterizer)
        throw std::runtime_error("GPU lacks vertex-stage render-target array indexing required by "
                                 "this single-pass prototype");
    createDepth();
    createShaders();
    createGeometry();
    for (auto& q : queries_) {
        D3D11_QUERY_DESC desc{D3D11_QUERY_TIMESTAMP, 0};
        hr(device_->CreateQuery(&desc, &q.begin));
        hr(device_->CreateQuery(&desc, &q.end));
        desc.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
        hr(device_->CreateQuery(&desc, &q.disjoint));
        desc.Query = D3D11_QUERY_PIPELINE_STATISTICS;
        hr(device_->CreateQuery(&desc, &q.statistics));
    }
}

void TestScene::createDepth() {
    D3D11_TEXTURE2D_DESC t{};
    t.Width = width_;
    t.Height = height_;
    t.MipLevels = 1;
    t.ArraySize = 2;
    t.Format = DXGI_FORMAT_D32_FLOAT;
    t.SampleDesc.Count = 1;
    t.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    hr(device_->CreateTexture2D(&t, nullptr, &depth_));
    hr(device_->CreateDepthStencilView(depth_.Get(), nullptr, &dsv_));
}

void TestScene::createShaders() {
    const char* shader = R"(
cbuffer Camera : register(b0) { row_major float4x4 vp[2]; row_major float4x4 hand[2]; uint4 active; };
struct Input { float3 position : POSITION; float3 color : COLOR; uint object : BLENDINDICES; uint eye : SV_InstanceID; };
struct Output { float4 position : SV_POSITION; float3 color : COLOR; uint slice : SV_RenderTargetArrayIndex; };
Output vs(Input v) {
    Output o; float4 world=float4(v.position,1);
    if(v.object>0) world=mul(hand[v.object-1],world);
    o.position=mul(vp[v.eye],world);
    if(v.object>0 && active[v.object-1]==0) o.position=float4(0,0,2,1);
    o.color=v.color; o.slice=v.eye; return o;
}
float4 ps(Output v) : SV_TARGET { return float4(v.color,1); }
)";
    ComPtr<ID3DBlob> vs, ps, error;
    hr(D3DCompile(shader, strlen(shader), nullptr, nullptr, nullptr, "vs", "vs_5_0",
        D3DCOMPILE_ENABLE_STRICTNESS, 0, &vs, &error));
    hr(D3DCompile(shader, strlen(shader), nullptr, nullptr, nullptr, "ps", "ps_5_0",
        D3DCOMPILE_ENABLE_STRICTNESS, 0, &ps, &error));
    hr(device_->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vs_));
    hr(device_->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &ps_));
    D3D11_INPUT_ELEMENT_DESC input[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"BLENDINDICES", 0, DXGI_FORMAT_R32_UINT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    hr(device_->CreateInputLayout(input, 3, vs->GetBufferPointer(), vs->GetBufferSize(), &layout_));
}

void TestScene::createGeometry() {
    const auto vertices = sceneVertices();
    vertexCount_ = static_cast<UINT>(vertices.size());
    D3D11_BUFFER_DESC buffer{};
    buffer.ByteWidth = vertexCount_ * sizeof(Vertex);
    buffer.Usage = D3D11_USAGE_IMMUTABLE;
    buffer.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA data{};
    data.pSysMem = vertices.data();
    hr(device_->CreateBuffer(&buffer, &data, &vertices_));
    buffer.ByteWidth = sizeof(Constants);
    buffer.Usage = D3D11_USAGE_DEFAULT;
    buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    hr(device_->CreateBuffer(&buffer, nullptr, &constants_));
    D3D11_RASTERIZER_DESC raster{};
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    raster.DepthClipEnable = TRUE;
    hr(device_->CreateRasterizerState(&raster, &raster_));
}

ID3D11RenderTargetView* TestScene::view(ID3D11Texture2D* target) {
    auto& rtv = targets_[target];
    if (rtv)
        return rtv.Get();
    D3D11_TEXTURE2D_DESC desc{};
    target->GetDesc(&desc);
    if (desc.Width != width_ || desc.Height != height_ || desc.ArraySize != 2
        || desc.SampleDesc.Count != 1)
        throw std::runtime_error("Invalid stereo target");
    // Runtime resources may be typeless; views use the negotiated format.
    D3D11_RENDER_TARGET_VIEW_DESC view{};
    view.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    view.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
    view.Texture2DArray.ArraySize = 2;
    hr(device_->CreateRenderTargetView(target, &view, &rtv));
    return rtv.Get();
}

// Keeps the query pending when the GPU has not finished it.
void TestScene::collect(GpuSample& query) {
    UINT64 begin{}, end{};
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint{};
    D3D11_QUERY_DATA_PIPELINE_STATISTICS statistics{};
    auto read = [&](const ComPtr<ID3D11Query>& source, auto& result) {
        return context_->GetData(
                   source.Get(), &result, sizeof(result), D3D11_ASYNC_GETDATA_DONOTFLUSH)
            == S_OK;
    };
    if (!read(query.disjoint, disjoint) || !read(query.begin, begin) || !read(query.end, end)
        || !read(query.statistics, statistics))
        return;
    if (!disjoint.Disjoint && disjoint.Frequency)
        gpuTimes_.push_back(1000.0 * (end - begin) / disjoint.Frequency);
    vsInvocations_ = statistics.VSInvocations;
    query.pending = false;
}

void TestScene::renderStereo(ID3D11Texture2D* target, const Eye& leftEye, const Eye& rightEye,
    const Hand& left, const Hand& right) {
    auto* renderTarget = view(target);
    auto& query = queries_[rendered_ % queries_.size()];
    if (query.pending)
        collect(query);
    const bool measure = !query.pending;
    if (measure) {
        context_->Begin(query.disjoint.Get());
        context_->Begin(query.statistics.Get());
        context_->End(query.begin.Get());
    }
    Constants data{
        {multiply(projection(leftEye.fov, 0.05f, 100, true), okvr::view(leftEye.pose)),
            multiply(projection(rightEye.fov, 0.05f, 100, true), okvr::view(rightEye.pose))},
        {model(left.pose), model(right.pose)},
        {left.tracked ? 1u : 0u, right.tracked ? 1u : 0u, 0, 0}};
    context_->UpdateSubresource(constants_.Get(), 0, nullptr, &data, 0, 0);
    const float background[] = {0.025f, 0.04f, 0.055f, 1};
    context_->ClearRenderTargetView(renderTarget, background);
    context_->ClearDepthStencilView(dsv_.Get(), D3D11_CLEAR_DEPTH, 1, 0);
    context_->OMSetRenderTargets(1, &renderTarget, dsv_.Get());
    D3D11_VIEWPORT viewport{0, 0, static_cast<float>(width_), static_cast<float>(height_), 0, 1};
    context_->RSSetViewports(1, &viewport);
    context_->RSSetState(raster_.Get());
    UINT stride = sizeof(Vertex), offset = 0;
    ID3D11Buffer* buffer = vertices_.Get();
    context_->IASetVertexBuffers(0, 1, &buffer, &stride, &offset);
    context_->IASetInputLayout(layout_.Get());
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->VSSetShader(vs_.Get(), nullptr, 0);
    buffer = constants_.Get();
    context_->VSSetConstantBuffers(0, 1, &buffer);
    context_->PSSetShader(ps_.Get(), nullptr, 0);
    context_->DrawInstanced(vertexCount_, 2, 0, 0);
    context_->OMSetRenderTargets(0, nullptr, nullptr);
    if (measure) {
        context_->End(query.end.Get());
        context_->End(query.statistics.Get());
        context_->End(query.disjoint.Get());
        query.pending = true;
    }
    ++rendered_;
}

void TestScene::writeMetrics(const std::filesystem::path& path) const {
    auto times = gpuTimes_;
    std::sort(times.begin(), times.end());
    std::ofstream file(path);
    file << "{\n  \"scope\": \"synthetic_scene_only\",\n  \"rendered_frames\": " << rendered_
         << ",\n  \"draws_per_frame\": 1,\n  \"gpu_instances_per_draw\": 2,\n  "
            "\"cpu_geometry_uploads_per_frame\": 0,\n  \"eye_texture_copies_per_frame\": 0,\n  "
            "\"constant_bytes_per_frame\": "
         << sizeof(Constants) << ",\n  \"gpu_samples\": " << times.size()
         << ",\n  \"last_vs_invocations\": " << vsInvocations_ << ",\n  \"gpu_ms_p50\": ";
    if (times.empty())
        file << "null";
    else
        file << times[times.size() / 2];
    file << ",\n  \"gpu_ms_p95\": ";
    if (times.empty())
        file << "null";
    else
        file << times[(times.size() - 1) * 95 / 100];
    file << "\n}\n";
    if (!file)
        throw std::runtime_error("Could not write GPU metrics");
}

void TestScene::save(ID3D11Texture2D* target, unsigned eye, const std::filesystem::path& path) {
    D3D11_TEXTURE2D_DESC desc{};
    target->GetDesc(&desc);
    desc.ArraySize = 1;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> read;
    hr(device_->CreateTexture2D(&desc, nullptr, &read));
    context_->CopySubresourceRegion(read.Get(), 0, 0, 0, 0, target, eye, nullptr);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr(context_->Map(read.Get(), 0, D3D11_MAP_READ, 0, &mapped));
    std::vector<unsigned char> pixels(static_cast<size_t>(width_) * height_ * 4);
    for (UINT y = 0; y < height_; ++y)
        for (UINT x = 0; x < width_; ++x) {
            const auto* src =
                static_cast<const unsigned char*>(mapped.pData) + y * mapped.RowPitch + x * 4;
            auto* dst = pixels.data() + (static_cast<size_t>(y) * width_ + x) * 4;
            dst[0] = src[2];
            dst[1] = src[1];
            dst[2] = src[0];
            dst[3] = 255;
        }
    context_->Unmap(read.Get(), 0);
    BITMAPFILEHEADER file{};
    file.bfType = 0x4d42;
    file.bfOffBits = sizeof(file) + sizeof(BITMAPINFOHEADER);
    file.bfSize = file.bfOffBits + static_cast<DWORD>(pixels.size());
    BITMAPINFOHEADER info{};
    info.biSize = sizeof(info);
    info.biWidth = static_cast<LONG>(width_);
    info.biHeight = -static_cast<LONG>(height_);
    info.biPlanes = 1;
    info.biBitCount = 32;
    info.biCompression = BI_RGB;
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<char*>(&file), sizeof(file));
    out.write(reinterpret_cast<char*>(&info), sizeof(info));
    out.write(reinterpret_cast<char*>(pixels.data()), pixels.size());
    if (!out)
        throw std::runtime_error("Could not write eye capture");
}
} // namespace okvr
