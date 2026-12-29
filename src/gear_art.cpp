// SPDX-License-Identifier: GPL-3.0-or-later
#include "gear_art.hpp"
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <map>
#include <mutex>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace okvr::art {
std::wstring rangeLabel(int meters) {
    if (meters < 0)
        return L"--";
    if (!meters)
        return L"HERE";
    if (meters < 1000)
        return std::to_wstring(meters) + L" M";
    const int tenths = meters / 100 % 10;
    return std::to_wstring(meters / 1000) + (tenths ? L"." + std::to_wstring(tenths) : L"")
        + L" KM";
}

namespace {
// Kenshi starts in its own folder. Without the files Windows substitutes a
// serif, which keeps every page readable.
void installLettering() {
    static const int installed = [] {
        int files = 0;
        for (const wchar_t* name :
            {L"Sentencia_1.ttf", L"MailartRubberstamp-Regular.ttf", L"Exo2-SemiBold.ttf"})
            files += AddFontResourceExW(
                (L"data\\gui\\fonts\\" + std::wstring(name)).c_str(), FR_PRIVATE, nullptr);
        return files;
    }();
    (void)installed;
}

// Fonts are slow to make and few in number, so each is made once. Use
// grayscale smoothing so subpixel fringes cannot survive the rotated,
// binocular projection.
HFONT fontOf(const wchar_t* name, int height, int weight, float tilt) {
    static std::mutex guard;
    static std::map<std::tuple<std::wstring, int, int>, HFONT> made;
    const int angle = int(std::lround(-tilt * 1800 / 3.14159265f));
    const std::lock_guard<std::mutex> lock(guard);
    HFONT& font = made[{name, height, angle}];
    if (!font)
        font = CreateFontW(-height, 0, angle, angle, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            0, 0, ANTIALIASED_QUALITY, FF_ROMAN, name);
    return font;
}

// The files' names mislead: Sentencia is the rubber stamp, and Mailart the
// serif. The stamp's other characters are placeholders with its maker's name.
bool stampHas(wchar_t c) {
    return (c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z')
        || std::wcschr(L" .,:'%-+", c);
}

bool fontHas(HDC dc, HFONT font, const std::wstring& text) {
    std::vector<WORD> glyphs(text.size());
    const auto previous = SelectObject(dc, font);
    GetGlyphIndicesW(
        dc, text.c_str(), int(text.size()), glyphs.data(), GGI_MARK_NONEXISTING_GLYPHS);
    SelectObject(dc, previous);
    return std::find(glyphs.begin(), glyphs.end(), WORD(0xffff)) == glyphs.end();
}

HFONT fontFor(HDC dc, Face face, int height, const std::wstring& text, float tilt) {
    installLettering();
    if (face == Face::Stamped && std::all_of(text.begin(), text.end(), stampHas))
        return fontOf(L"Sentencia", height, FW_NORMAL, tilt);
    // The serif is thin for a headset. Bold thickens its strokes.
    const HFONT written = fontOf(L"Mailart Rubberstamp", height, FW_BOLD, tilt);
    if (text.empty() || fontHas(dc, written, text))
        return written;
    return fontOf(L"Exo 2 Semi Bold", height * 7 / 8, FW_SEMIBOLD, tilt);
}

HBITMAP createBitmap(HDC dc, int width, int height, void** bits) {
    BITMAPINFO info{};
    auto& header = info.bmiHeader;
    header.biSize = sizeof(header);
    header.biWidth = width;
    header.biHeight = -height;
    header.biPlanes = 1;
    header.biBitCount = 32;
    return CreateDIBSection(dc, &info, DIB_RGB_COLORS, bits, nullptr, 0);
}

constexpr int labelSize = 50, labelHeight = 72;
} // namespace

FontScope::FontScope(HDC dc, Face face, int height, const std::wstring& text, float tilt)
    : dc_(dc), previous_(SelectObject(dc, fontFor(dc, face, height, text, tilt))) {}

FontScope::~FontScope() {
    SelectObject(dc_, previous_);
}

Plate::Plate(int width, int height)
    : width_(width), height_(height), bitmap_(createBitmap(dc_, width, height, &bits_)) {
    if (!dc_ || !bitmap_ || !bits_ || !SelectObject(dc_, bitmap_))
        throw std::runtime_error("Cannot create wrist artwork");
    SetBkMode(dc_, TRANSPARENT);
    SelectObject(dc_, GetStockObject(DC_BRUSH));
    SelectObject(dc_, GetStockObject(NULL_PEN));
}

Plate::~Plate() {
    DeleteDC(dc_);
    DeleteObject(bitmap_);
}

uint32_t* Plate::pixels() const {
    GdiFlush();
    return static_cast<uint32_t*>(bits_);
}

void Plate::box(int x, int y, int w, int h, COLORREF color) {
    SetDCBrushColor(dc_, color);
    Rectangle(dc_, x, y, x + w, y + h);
}

void Plate::disk(int x, int y, int r, COLORREF color) {
    SetDCBrushColor(dc_, color);
    Ellipse(dc_, x - r, y - r, x + r, y + r);
}

void Plate::stroke(int x, int y, int x1, int y1, int width, COLORREF color) {
    const auto pen = CreatePen(PS_SOLID, width, color);
    const auto previous = SelectObject(dc_, pen);
    MoveToEx(dc_, x, y, nullptr);
    LineTo(dc_, x1, y1);
    SelectObject(dc_, previous);
    DeleteObject(pen);
}

void Plate::label(int x, int y, int w, const std::wstring& text, COLORREF color) {
    stamp(x, y + labelHeight / 2, w, labelSize, text, color);
}

void Plate::stamp(int x, int y, int w, int size, const std::wstring& text, COLORREF color) {
    const FontScope font(dc_, Face::Stamped, size, text);
    RECT rect = {x, y - labelHeight / 2, x + w, y + labelHeight / 2};
    SetTextColor(dc_, color);
    if (!DrawTextW(
            dc_, text.c_str(), -1, &rect, oneLine | DT_CENTER | DT_NOPREFIX | DT_END_ELLIPSIS))
        throw std::runtime_error("Cannot draw wrist text");
}

void Plate::tilted(
    int x, int y, int w, const std::wstring& text, int size, COLORREF color, float tilt) {
    const auto extent = [&] {
        const FontScope font(dc_, Face::Stamped, size, text);
        SIZE need{};
        GetTextExtentPoint32W(dc_, text.c_str(), int(text.size()), &need);
        return need;
    };
    SIZE need = extent();
    if (need.cx > w) {
        size = size * w / need.cx;
        need = extent();
    }
    const FontScope font(dc_, Face::Stamped, size, text, tilt);
    const float left = -need.cx * .5f, top = -need.cy * .5f;
    SetTextColor(dc_, color);
    TextOutW(dc_, x + int(left * std::cos(tilt) - top * std::sin(tilt)),
        y + int(left * std::sin(tilt) + top * std::cos(tilt)), text.c_str(), int(text.size()));
}

int Plate::textHeight(
    int x, int y, int w, int h, const std::wstring& text, int size, UINT format) const {
    const FontScope font(dc_, Face::Written, size, text);
    RECT need = {x, y, x + w, y + h};
    DrawTextW(
        dc_, text.c_str(), -1, &need, (format & ~UINT(DT_VCENTER)) | DT_NOPREFIX | DT_CALCRECT);
    return need.bottom - need.top;
}

void Plate::text(
    int x, int y, int w, int h, const std::wstring& text, int size, COLORREF color, UINT format) {
    RECT rect = {x, y, x + w, y + h};
    // GDI centres only single lines.
    if ((format & DT_WORDBREAK) && (format & DT_VCENTER))
        rect.top += std::max(0, (h - textHeight(x, y, w, h, text, size, format)) / 2);
    const FontScope font(dc_, Face::Written, size, text);
    SetTextColor(dc_, color);
    DrawTextW(dc_, text.c_str(), -1, &rect, format | DT_NOPREFIX);
}

int Plate::lineWidth(const std::wstring& text, int size) const {
    const FontScope font(dc_, Face::Written, size, text);
    SIZE need{};
    GetTextExtentPoint32W(dc_, text.c_str(), int(text.size()), &need);
    return need.cx;
}

void Plate::fit(int x, int y, int w, int h, const std::wstring& str, int largest, int smallest,
    COLORREF color, UINT format) {
    format |= DT_WORDBREAK;
    int size = largest;
    while (size > smallest && textHeight(x, y, w, h, str, size, format) > h)
        size -= 2;
    text(x, y, w, h, str, size, color, format | DT_END_ELLIPSIS | DT_EDITCONTROL);
}

std::wstring wide(const char* utf8) {
    const int length = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    if (length < 2)
        return {};
    std::wstring out(size_t(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, &out[0], length);
    out.resize(size_t(length) - 1);
    return out;
}
} // namespace okvr::art
