// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <d3d11.h>
#include <cstdint>
#include <memory>

namespace okvr {
// Explicit, bounded private readback for diagnosing native render passes.
// Files are intermediate buffers, never final-eye acceptance evidence.
class RenderDiagnostic {
public:
    RenderDiagnostic();
    ~RenderDiagnostic();
    void begin(uint64_t frame, const void* transforms, size_t size);
    void labels(const char* vertex, const char* pixel);
    void before(ID3D11DeviceContext* context, unsigned pass, ID3D11VertexShader* vertex = nullptr,
        ID3D11PixelShader* pixel = nullptr);
    void after(ID3D11DeviceContext* context);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace okvr
