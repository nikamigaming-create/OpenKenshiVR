// SPDX-License-Identifier: GPL-3.0-or-later
// Development recorder. A script creates the pipe below, and every submitted
// left eye is copied into it until the script goes away. Without
// OKVR_CAPTURE_DIR, or without that pipe, this does nothing.
#include "capture_support.hpp"
#include "okvr/eye_capture.hpp"
#include "okvr/log.hpp"
#include <cstring>
#include <vector>

namespace okvr {
namespace {
constexpr wchar_t pipeName[] = L"\\\\.\\pipe\\openkenshivr-eye";
constexpr unsigned largestSide = 8192;

#pragma pack(push, 1)

struct StreamHeader {
    char magic[4];
    uint32_t width, height, rgba;
    uint64_t frame;
    int64_t ticks, frequency;
};

#pragma pack(pop)

class EyeStream {
    // Images are read two frames behind, so the copy does not hold up the
    // renderer.
    static constexpr unsigned slots = 3;

    struct Slot {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> image;
        StreamHeader header{};
    };

    HANDLE pipe_ = INVALID_HANDLE_VALUE;
    ULONGLONG nextPoll_ = 0;
    Slot ring_[slots];
    unsigned next_{}, pending_{};
    D3D11_TEXTURE2D_DESC shape_{};
    std::vector<unsigned char> pixels_;

    bool connected() {
        constexpr ULONGLONG pollMs = 250;
        if (pipe_ != INVALID_HANDLE_VALUE)
            return true;
        const auto now = GetTickCount64();
        if (now < nextPoll_)
            return false;
        nextPoll_ = now + pollMs;
        // Identification only: a pipe owner must not act as this process.
        pipe_ = CreateFileW(pipeName, GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (pipe_ == INVALID_HANDLE_VALUE)
            return false;
        log("Eye stream connected");
        return true;
    }

    void close() {
        CloseHandle(pipe_);
        pipe_ = INVALID_HANDLE_VALUE;
        pending_ = next_ = 0;
        shape_ = {};
        for (auto& slot : ring_)
            slot.image.Reset();
    }

    bool resize(ID3D11DeviceContext* context, const D3D11_TEXTURE2D_DESC& desc) {
        if (pixelOrder(desc.Format) == PixelOrder::Unsupported || desc.SampleDesc.Count != 1
            || desc.Width > largestSide || desc.Height > largestSide)
            return false;
        if (shape_.Width == desc.Width && shape_.Height == desc.Height
            && shape_.Format == desc.Format)
            return true;
        for (auto& slot : ring_) {
            slot.image = createReadback(context, desc);
            if (!slot.image)
                return false;
        }
        shape_ = desc;
        pending_ = next_ = 0;
        pixels_.resize(size_t(desc.Width) * desc.Height * 4);
        return true;
    }

    bool read(ID3D11DeviceContext* context, ID3D11Texture2D* image) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(image, 0, D3D11_MAP_READ, 0, &mapped)))
            return false;
        const size_t row = size_t(shape_.Width) * 4;
        for (UINT y = 0; y < shape_.Height; ++y)
            std::memcpy(pixels_.data() + row * y,
                static_cast<const unsigned char*>(mapped.pData) + size_t(mapped.RowPitch) * y, row);
        context->Unmap(image, 0);
        return true;
    }

    bool write(const void* data, size_t size) {
        auto at = static_cast<const unsigned char*>(data);
        while (size) {
            DWORD done = 0;
            if (!WriteFile(pipe_, at, DWORD(size), &done, nullptr) || !done)
                return false;
            at += done;
            size -= done;
        }
        return true;
    }

    bool sendOldest(ID3D11DeviceContext* context) {
        const auto& oldest = ring_[next_];
        if (!read(context, oldest.image.Get()))
            return false;
        --pending_;
        if (write(&oldest.header, sizeof(oldest.header)) && write(pixels_.data(), pixels_.size()))
            return true;
        log("Eye stream closed");
        return false;
    }

    void queue(ID3D11DeviceContext* context, ID3D11Texture2D* eyes, uint64_t frame) {
        auto& slot = ring_[next_];
        context->CopySubresourceRegion(slot.image.Get(), 0, 0, 0, 0, eyes, 0, nullptr);
        LARGE_INTEGER ticks, frequency;
        QueryPerformanceCounter(&ticks);
        QueryPerformanceFrequency(&frequency);
        const bool rgba = pixelOrder(shape_.Format) == PixelOrder::Rgba;
        slot.header = {{'O', 'K', 'V', 'S'}, shape_.Width, shape_.Height, rgba ? 1u : 0u, frame,
            ticks.QuadPart, frequency.QuadPart};
        next_ = (next_ + 1) % slots;
        ++pending_;
    }

public:
    void submit(ID3D11DeviceContext* context, ID3D11Texture2D* eyes, uint64_t frame) {
        if (!connected())
            return;
        D3D11_TEXTURE2D_DESC desc{};
        eyes->GetDesc(&desc);
        if (!resize(context, desc) || (pending_ == slots && !sendOldest(context)))
            return close();
        queue(context, eyes, frame);
    }
};
} // namespace

void streamEyeImages(ID3D11DeviceContext* context, ID3D11Texture2D* eyes, uint64_t frame) noexcept {
    try {
        static const bool allowed = !captureDirectory().empty();
        static EyeStream stream;
        if (allowed && context && eyes)
            stream.submit(context, eyes, frame);
    } catch (...) {
        OutputDebugStringA("OpenKenshiVR eye stream failed unexpectedly\n");
    }
}
} // namespace okvr
