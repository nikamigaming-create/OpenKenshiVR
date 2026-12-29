// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/eye_capture.hpp"
#include "capture_record.hpp"
#include "capture_support.hpp"
#include "okvr/log.hpp"
#include <exception>
#include <memory>
#include <vector>

namespace okvr {
namespace {
constexpr unsigned largestSide = 8192;

struct CloseFile {
    void operator()(FILE* file) const { fclose(file); }
};

using File = std::unique_ptr<FILE, CloseFile>;

File createFile(const std::wstring& path) {
    FILE* file = nullptr;
    _wfopen_s(&file, path.c_str(), L"wb");
    return File(file);
}

bool finish(File file) {
    return fclose(file.release()) == 0;
}

bool write(const File& file, const void* data, size_t size) {
    return fwrite(data, 1, size, file.get()) == size;
}

bool writeText(const std::wstring& path, const std::string& value) {
    auto file = createFile(path);
    return file && write(file, value.data(), value.size()) && finish(std::move(file));
}

bool publishLatest(const std::wstring& temporary, const std::wstring& latest) {
    // A diagnostic reader can briefly hold latest.json without delete
    // sharing. Keep the per-frame record independent and bound the retry.
    for (unsigned attempt = 0;; ++attempt) {
        if (MoveFileExW(temporary.c_str(), latest.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return true;
        const DWORD error = GetLastError();
        if (attempt >= 2 || (error != ERROR_SHARING_VIOLATION && error != ERROR_ACCESS_DENIED)) {
            DeleteFileW(temporary.c_str());
            SetLastError(error);
            return false;
        }
        Sleep(1);
    }
}

bool writeBitmapHeader(const File& file, unsigned width, unsigned height) {
    BITMAPFILEHEADER header{};
    header.bfType = 0x4d42; // "BM"
    header.bfOffBits = sizeof(header) + sizeof(BITMAPINFOHEADER);
    header.bfSize = header.bfOffBits + width * height * 4;
    BITMAPINFOHEADER info{};
    info.biSize = sizeof(info);
    info.biWidth = width;
    info.biHeight = -LONG(height); // top row first
    info.biPlanes = 1;
    info.biBitCount = 32;
    info.biCompression = BI_RGB;
    return write(file, &header, sizeof(header)) && write(file, &info, sizeof(info));
}

// Bitmaps store opaque BGRA.
bool writePixels(const File& file, const D3D11_MAPPED_SUBRESOURCE& image, unsigned width,
    unsigned height, PixelOrder order) {
    const unsigned red = order == PixelOrder::Rgba ? 0 : 2, blue = 2 - red;
    std::vector<unsigned char> row(size_t(width) * 4);
    for (unsigned y = 0; y < height; ++y) {
        const auto source =
            static_cast<const unsigned char*>(image.pData) + size_t(y) * image.RowPitch;
        for (size_t at = 0; at < row.size(); at += 4) {
            row[at] = source[at + blue];
            row[at + 1] = source[at + 1];
            row[at + 2] = source[at + red];
            row[at + 3] = 255;
        }
        if (!write(file, row.data(), row.size()))
            return false;
    }
    return true;
}

bool writeEye(ID3D11DeviceContext* context, ID3D11Texture2D* eyes, unsigned eye,
    const D3D11_TEXTURE2D_DESC& desc, ID3D11Texture2D* readback, const std::wstring& path) {
    context->CopySubresourceRegion(
        readback, 0, 0, 0, 0, eyes, D3D11CalcSubresource(0, eye, desc.MipLevels), nullptr);
    D3D11_MAPPED_SUBRESOURCE image{};
    if (FAILED(context->Map(readback, 0, D3D11_MAP_READ, 0, &image)))
        return false;
    auto file = createFile(path);
    const bool written = file && writeBitmapHeader(file, desc.Width, desc.Height)
        && writePixels(file, image, desc.Width, desc.Height, pixelOrder(desc.Format))
        && finish(std::move(file));
    context->Unmap(readback, 0);
    return written;
}

bool supported(
    const D3D11_TEXTURE2D_DESC& desc, const OkvrFrameInput& input, const OkvrGameState& game) {
    return pixelOrder(desc.Format) != PixelOrder::Unsupported && desc.ArraySize == 2
        && desc.SampleDesc.Count == 1 && desc.Width && desc.Height && desc.Width <= largestSide
        && desc.Height <= largestSide
        && (game.uiWidth || (input.width == desc.Width && input.height == desc.Height));
}

bool due() {
    constexpr ULONGLONG pollMs = 200;
    static ULONGLONG nextPoll = 0;
    const auto now = GetTickCount64();
    if (now < nextPoll)
        return false;
    nextPoll = now + pollMs;
    return true;
}

void capture(ID3D11DeviceContext* context, ID3D11Texture2D* eyes, CapturedFrame captured) {
    const auto root = captureDirectory(), request = root + L"\\capture-request.txt";
    if (root.empty() || GetFileAttributesW(request.c_str()) == INVALID_FILE_ATTRIBUTES)
        return;
    if (const char* problem = captureProblem(captured))
        return log("%s", problem);
    D3D11_TEXTURE2D_DESC desc{};
    eyes->GetDesc(&desc);
    if (!supported(desc, captured.input, captured.game))
        return log("Eye capture rejected unsupported texture format/extent");
    captured.width = desc.Width;
    captured.height = desc.Height;
    const auto readback = createReadback(context, desc);
    if (!readback)
        return log("Eye capture staging allocation failed");
    if (!DeleteFileW(request.c_str()))
        return;
    const auto name = L"pid-" + std::to_wstring(GetCurrentProcessId()) + L"-frame-"
        + std::to_wstring(captured.frame);
    const auto stem = root + L"\\" + name;
    if (!writeEye(context, eyes, 0, desc, readback.Get(), stem + L"-left.bmp")
        || !writeEye(context, eyes, 1, desc, readback.Get(), stem + L"-right.bmp"))
        return log("Eye capture failed while reading or writing pixels");
    const auto temporary = root + L"\\latest-" + name + L".tmp";
    const auto json = captureJson(captured);
    if (!writeText(stem + L".json", json) || !writeText(temporary, json)
        || !publishLatest(temporary, root + L"\\latest.json"))
        return log(
            "Eye images written but capture metadata publication failed: %lu", GetLastError());
    const auto& game = captured.game;
    log("Captured both final eyes: frame=%llu submitted=%llu in-game=%u hands=%u weapon=%u",
        captured.frame, captured.submitted, game.inGame, game.handsReady, game.heldWeaponReady);
}
} // namespace

void captureEyeImages(ID3D11DeviceContext* context, ID3D11Texture2D* eyes, uint64_t frame,
    uint64_t submitted, const OkvrFrameInput& input, const OkvrGameState& game,
    const UiSurface* renderedSurfaces, unsigned renderedSurfaceCount, bool gearDepth,
    float vignette) noexcept {
    constexpr uint64_t warmupFrames = 3;
    if (submitted < warmupFrames || !context || !eyes || !due())
        return;
    try {
        capture(context, eyes,
            {frame, submitted, 0, 0, input, game, renderedSurfaces, renderedSurfaceCount,
                gearDepth, vignette});
    } catch (const std::exception& error) {
        try {
            log("Eye capture failed: %s", error.what());
        } catch (...) {}
    } catch (...) {
        OutputDebugStringA("OpenKenshiVR eye capture failed unexpectedly\n");
    }
}
} // namespace okvr
