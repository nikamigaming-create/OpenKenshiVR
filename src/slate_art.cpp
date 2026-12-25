// SPDX-License-Identifier: GPL-3.0-or-later
#include "ink.hpp"

namespace okvr::art {
namespace {
// A line on the sheet, underlined by hand and daubed when pointed at.
void choice(Plate& p, const SlateBox& at, const std::wstring& text, int largest, bool hot) {
    if (hot)
        brushSweep(p, at, ochre);
    const float foot = float(at.y + at.h + 3), middle = at.y + at.h * .5f;
    penLine(p, {at.x + 6.f, foot}, {float(at.x + at.w - 6), foot}, 3, faded);
    penCurve(p, {{at.x + 14.f, middle - 9}, {at.x + 30.f, middle}, {at.x + 14.f, middle + 9}}, 6,
        hot ? ink : oxide);
    p.fit(at.x + 46, at.y + 2, at.w - 66, at.h - 4, text, largest, 28, ink, DT_VCENTER);
}
} // namespace

void drawSlate(Plate& p, const WristState& s) {
    const SlateLayout& layout = *s.slate;
    p.lay([](Plate& blank) {
        agedSheet(blank, {0, 0, slateWidth, slateHeight}, sheet);
        for (float y : {113.f, 120.f})
            penLine(blank, {52, y}, {1348, y}, 3, faded);
    });
    const auto close = layout.close();
    p.text(56, 28, close.w ? 1060 : 1290, 78, wide(layout.state.title), 68, oxide);
    if (close.w) {
        stampText(p, close, L"PUT AWAY", 40, oxide, true);
        if (s.hover > OKVR_SLATE_LINES)
            pencilRing(p, close, oxide);
    }
    const auto body = layout.body();
    if (body.w)
        p.fit(body.x + 6, body.y, body.w - 12, body.h, wide(layout.state.body), 58, 34, ink,
            DT_VCENTER);
    for (unsigned i = 0; i < layout.count(); ++i)
        choice(p, layout.line(i), wide(layout.state.lines[i]), layout.talk() ? 56 : 66,
            s.hover == i + 1);
}
} // namespace okvr::art
