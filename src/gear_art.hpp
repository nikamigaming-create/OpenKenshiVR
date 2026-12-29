// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/wrist.hpp"
#include <windows.h>
#include <algorithm>
#include <string>
#include <vector>

// The flat art worn by the modelled gear. Each sheet is drawn with GDI and
// then weathered in paintWrist.
namespace okvr::art {
std::wstring rangeLabel(int meters);
constexpr UINT oneLine = DT_SINGLELINE | DT_VCENTER;

// The game's own lettering, read from the player's installation: the worn
// serif of its painted signs, and the rubber stamp of its banners.
enum class Face { Written, Stamped };

// Selects a face of the given pixel height for as long as it lives. Text the
// face cannot write is set in the plain face of the game's windows.
class FontScope {
    HDC dc_;
    HGDIOBJ previous_;

public:
    FontScope(HDC dc, Face face, int height, const std::wstring& text, float tilt = 0);
    ~FontScope();
    FontScope(const FontScope&) = delete;
    FontScope& operator=(const FontScope&) = delete;
};

// Opaque, top-down DIB.
class Plate {
    HDC dc_ = CreateCompatibleDC(nullptr);
    void* bits_{}; // Filled in while creating the bitmap, so declared before it.
    int width_, height_;
    HBITMAP bitmap_;

public:
    Plate(int width, int height);
    ~Plate();
    Plate(const Plate&) = delete;
    Plate& operator=(const Plate&) = delete;

    int width() const { return width_; }

    int height() const { return height_; }

    // Finishes pending drawing. The pixels live as long as the plate.
    uint32_t* pixels() const;

    // Starts from a background, which is drawn once and then kept.
    template <class Draw>
    void lay(const Draw& draw) {
        static const std::vector<uint32_t> kept = [&] {
            draw(*this);
            return std::vector<uint32_t>(pixels(), pixels() + size_t(width_) * height_);
        }();
        std::copy(kept.begin(), kept.end(), pixels());
    }

    void box(int x, int y, int w, int h, COLORREF color);
    void disk(int x, int y, int r, COLORREF color);
    void stroke(int x, int y, int x1, int y1, int width, COLORREF color);

    // One centred line of stamped capitals.
    void label(int x, int y, int w, const std::wstring& text, COLORREF color);
    // The same line in another size, centred on y.
    void stamp(int x, int y, int w, int size, const std::wstring& text, COLORREF color);
    // Stamped capitals about a point, shrunk to the width and turned by an angle.
    void tilted(
        int x, int y, int w, const std::wstring& text, int size, COLORREF color, float tilt);
    // Everything below is written.
    void text(int x, int y, int w, int h, const std::wstring& text, int size, COLORREF color,
        UINT format = oneLine | DT_END_ELLIPSIS);
    int lineWidth(const std::wstring& text, int size) const;
    // Wrapped text in the largest size between the limits which fits the box.
    void fit(int x, int y, int w, int h, const std::wstring& text, int largest, int smallest,
        COLORREF color, UINT format);

private:
    int textHeight(
        int x, int y, int w, int h, const std::wstring& text, int size, UINT format) const;
};

// Leather, metal and enamel.
constexpr COLORREF iron = RGB(39, 33, 27), sand = RGB(230, 213, 174), amber = RGB(226, 171, 92),
                   rim = RGB(130, 103, 69), shadow = RGB(22, 19, 16),
                   lamplight = RGB(255, 222, 150), leaf = RGB(172, 188, 108),
                   red = RGB(221, 101, 67);
// Paper and ink.
constexpr COLORREF ink = RGB(48, 36, 24), oxide = RGB(126, 52, 30), sheet = RGB(218, 196, 152),
                   faded = RGB(112, 90, 62), moss = RGB(66, 96, 62), ochre = RGB(188, 142, 66),
                   bloodInk = RGB(142, 38, 26);

// Needles sweep clockwise from lower left, in radians from straight up.
constexpr float dialStart = -2.1f, dialSweep = 4.2f;
constexpr float fullBlood = 100.f, fullHunger = 300.f;

std::wstring wide(const char* utf8);

void drawBracer(Plate& plate, const WristState& state);
void drawLining(Plate& plate, const WristState& state);
void drawBook(Plate& plate, const WristState& state);
void drawSlate(Plate& plate, const WristState& state);
void drawMap(Plate& plate, const WristState& state);
} // namespace okvr::art
