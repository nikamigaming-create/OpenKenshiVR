// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/render_diagnostic.hpp"
#include "capture_support.hpp"
#include "shader_cache.hpp"
#include <d3dcompiler.h>
#include <cstdio>
#include <set>

namespace okvr {
using Microsoft::WRL::ComPtr;

namespace {
constexpr size_t byteBudget = 256u * 1024 * 1024;
constexpr unsigned largestSide = 4096, tracedDraws = 8192, capturedPrograms = 24;
constexpr unsigned worldPass = 1, screenPass = 2; // StereoPass

D3D11_RASTERIZER_DESC rasterizer(ID3D11DeviceContext* context) {
    ComPtr<ID3D11RasterizerState> state;
    context->RSGetState(&state);
    D3D11_RASTERIZER_DESC desc{};
    desc.DepthClipEnable = TRUE; // D3D11's default
    if (state)
        state->GetDesc(&desc);
    return desc;
}

D3D11_DEPTH_STENCIL_DESC depthStencil(ID3D11DeviceContext* context) {
    ComPtr<ID3D11DepthStencilState> state;
    context->OMGetDepthStencilState(&state, nullptr);
    D3D11_DEPTH_STENCIL_DESC desc{};
    desc.DepthEnable = TRUE; // D3D11's defaults
    desc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    desc.DepthFunc = D3D11_COMPARISON_LESS;
    if (state)
        state->GetDesc(&desc);
    return desc;
}
} // namespace

struct RenderDiagnostic::Impl {
    std::wstring directory;
    std::string vertex, pixel;
    FILE* trace = nullptr;
    unsigned draw = 0, group = 0;
    bool capture = false;
    size_t bytes = 0;
    ULONGLONG nextPoll = 0;
    std::set<std::string> captured;

    ~Impl() { closeTrace(); }

    void closeTrace() {
        if (trace)
            fclose(trace);
        trace = nullptr;
    }

    std::wstring path(const std::wstring& suffix) const {
        return directory + L"\\" + std::to_wstring(group) + L"-" + suffix;
    }

    void write(const std::wstring& name, const void* data, size_t size) {
        if (bytes + size > byteBudget) {
            if (trace)
                fputs("# byte budget exceeded\n", trace);
            return;
        }
        FILE* file = nullptr;
        _wfopen_s(&file, name.c_str(), L"wb");
        if (!file)
            return;
        fwrite(data, 1, size, file);
        fclose(file);
        bytes += size;
    }

    void texture(ID3D11DeviceContext* context, ID3D11View* view, const std::wstring& label) {
        if (bytes >= byteBudget)
            return;
        ComPtr<ID3D11Resource> resource;
        view->GetResource(&resource);
        ComPtr<ID3D11Texture2D> original;
        if (FAILED(resource.As(&original)))
            return;
        D3D11_TEXTURE2D_DESC desc{};
        original->GetDesc(&desc);
        if (desc.SampleDesc.Count != 1 || desc.Width > largestSide || desc.Height > largestSide
            || desc.ArraySize > 2)
            return;
        const auto readback = createReadback(context, desc);
        if (!readback)
            return;
        for (unsigned eye = 0; eye < desc.ArraySize; ++eye) {
            context->CopySubresourceRegion(readback.Get(), 0, 0, 0, 0, original.Get(),
                D3D11CalcSubresource(0, eye, desc.MipLevels), nullptr);
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (FAILED(context->Map(readback.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
                continue;
            const auto stem = path(label + L"-" + std::to_wstring(eye));
            char metadata[512];
            const int count = snprintf(metadata, sizeof(metadata),
                "{\"width\":%u,\"height\":%u,\"format\":%u,\"row_pitch\":%u,\"array_size\":%u,"
                "\"draw\":%u}\n",
                desc.Width, desc.Height, unsigned(desc.Format), mapped.RowPitch, desc.ArraySize,
                draw);
            write(stem + L".json", metadata, count);
            write(stem + L".raw", mapped.pData, size_t(mapped.RowPitch) * desc.Height);
            context->Unmap(readback.Get(), 0);
        }
    }

    // Takes over the reference which a D3D11 getter returned.
    void buffer(ID3D11DeviceContext* context, ID3D11Buffer* bound, const std::wstring& label) {
        ComPtr<ID3D11Buffer> original;
        original.Attach(bound);
        D3D11_BUFFER_DESC desc{};
        original->GetDesc(&desc);
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = desc.MiscFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Device> device;
        context->GetDevice(&device);
        ComPtr<ID3D11Buffer> readback;
        if (FAILED(device->CreateBuffer(&desc, nullptr, &readback)))
            return;
        context->CopyResource(readback.Get(), original.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(readback.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
            return;
        write(path(label + L".bin"), mapped.pData, desc.ByteWidth);
        context->Unmap(readback.Get(), 0);
    }

    void shader(ID3D11DeviceChild* shader, const std::wstring& label) {
        const auto code = rememberedCode(shader);
        if (code.empty())
            return;
        write(path(label + L".dxbc"), code.data(), code.size());
        ComPtr<ID3DBlob> assembly;
        if (SUCCEEDED(D3DDisassemble(code.data(), code.size(), 0, nullptr, &assembly)))
            write(path(label + L".txt"), assembly->GetBufferPointer(), assembly->GetBufferSize());
    }

    void constants(ID3D11DeviceContext* context) {
        constexpr unsigned slots = D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT;
        ID3D11Buffer *vertexBuffers[slots]{}, *pixelBuffers[slots]{};
        context->VSGetConstantBuffers(0, slots, vertexBuffers);
        context->PSGetConstantBuffers(0, slots, pixelBuffers);
        for (unsigned i = 0; i < slots; ++i)
            if (vertexBuffers[i])
                buffer(context, vertexBuffers[i], L"vs-cb" + std::to_wstring(i));
        for (unsigned i = 0; i < slots; ++i)
            if (pixelBuffers[i])
                buffer(context, pixelBuffers[i], L"ps-cb" + std::to_wstring(i));
    }

    void inputs(ID3D11DeviceContext* context) {
        constexpr unsigned slots = 8;
        ID3D11ShaderResourceView* views[slots]{};
        context->PSGetShaderResources(0, slots, views);
        for (unsigned i = 0; i < slots; ++i)
            if (views[i]) {
                texture(context, views[i], L"input" + std::to_wstring(i));
                views[i]->Release();
            }
    }

    void outputs(ID3D11DeviceContext* context) {
        constexpr unsigned slots = D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;
        ID3D11RenderTargetView* views[slots]{};
        context->OMGetRenderTargets(slots, views, nullptr);
        for (unsigned i = 0; i < slots; ++i)
            if (views[i]) {
                texture(context, views[i], L"output" + std::to_wstring(i));
                views[i]->Release();
            }
    }

    // Includes the actual sky matrices and coverage, then the screen passes
    // exposing geometry buffers, lighting and postprocessing. Individual
    // scene objects are deliberately excluded from the bounded readback.
    bool shouldCapture(unsigned pass) {
        const bool sky = pass == worldPass && vertex.rfind("SkyX", 0) == 0;
        return (pass == screenPass || sky) && captured.size() < capturedPrograms
            && captured.insert(vertex + "|" + pixel).second;
    }
};

RenderDiagnostic::RenderDiagnostic() : impl_(std::make_unique<Impl>()) {}

RenderDiagnostic::~RenderDiagnostic() = default;

void RenderDiagnostic::begin(uint64_t frame, const void* transforms, size_t size) {
    constexpr ULONGLONG pollMs = 200;
    auto& p = *impl_;
    p.closeTrace();
    p.capture = false;
    const auto now = GetTickCount64();
    if (now < p.nextPoll)
        return;
    p.nextPoll = now + pollMs;
    const auto root = captureDirectory();
    if (root.empty() || !DeleteFileW((root + L"\\render-request.txt").c_str()))
        return;
    p.directory = root + L"\\render-" + std::to_wstring(GetCurrentProcessId()) + L"-"
        + std::to_wstring(frame);
    if (!CreateDirectoryW(p.directory.c_str(), nullptr))
        return;
    _wfopen_s(&p.trace, (p.directory + L"\\draws.csv").c_str(), L"wb");
    if (!p.trace)
        return;
    p.draw = 0;
    p.group = 0;
    p.bytes = 0;
    p.captured.clear();
    fputs("draw,pass,group,vertex,pixel,depth_clip,depth_test,depth_write,depth_func\n", p.trace);
    p.write(p.directory + L"\\clip-delta.bin", transforms, size);
}

void RenderDiagnostic::labels(const char* vertex, const char* pixel) {
    auto& p = *impl_;
    if (vertex && *vertex)
        p.vertex = vertex;
    if (pixel && *pixel)
        p.pixel = pixel;
}

void RenderDiagnostic::before(ID3D11DeviceContext* context, unsigned pass,
    ID3D11VertexShader* vertex, ID3D11PixelShader* pixel) {
    auto& p = *impl_;
    p.capture = false;
    if (!p.trace || ++p.draw > tracedDraws)
        return;
    p.capture = p.shouldCapture(pass);
    if (p.capture)
        ++p.group;
    const auto raster = rasterizer(context);
    const auto depth = depthStencil(context);
    fprintf(p.trace, "%u,%u,%u,\"%s\",\"%s\",%u,%u,%u,%u\n", p.draw, pass, p.capture ? p.group : 0,
        p.vertex.c_str(), p.pixel.c_str(), unsigned(raster.DepthClipEnable),
        unsigned(depth.DepthEnable), unsigned(depth.DepthWriteMask), unsigned(depth.DepthFunc));
    if (!p.capture)
        return;
    p.shader(vertex, L"vs");
    p.shader(pixel, L"ps");
    p.constants(context);
    p.inputs(context);
}

void RenderDiagnostic::after(ID3D11DeviceContext* context) {
    auto& p = *impl_;
    if (p.capture)
        p.outputs(context);
    p.capture = false;
}
} // namespace okvr
