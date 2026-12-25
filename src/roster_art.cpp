// SPDX-License-Identifier: GPL-3.0-or-later
#include "roster_art.hpp"
#include <iterator>

namespace okvr::art {
namespace {
std::wstring condition(const OkvrSquadMember& member, bool self) {
    if (member.dead)
        return L"Dead";
    if (member.down)
        return L"Down";
    if (self)
        return L"You";
    return member.hunger >= 0 && member.hunger < 200 ? L"Hungry" : L"";
}

struct OrderName {
    const wchar_t *key, *mark;
};

// In OkvrOrder's order: as stamped, and as noted beside a name.
constexpr OrderName orderNames[] = {{L"FOLLOW ME", L"follows"}, {L"HOLD GROUND", L"holds"},
    {L"PASSIVE", L"passive"}, {L"CHASE", L"chases"}, {L"RANGED", L"ranged"}};
static_assert(std::size(orderNames) == OKVR_ORDERS, "Every order has a name");

std::wstring orderMarks(const OkvrSquadMember& member, unsigned orders) {
    std::wstring marks;
    for (unsigned order = 0; order < orders; ++order)
        if (member.orders >> order & 1)
            marks += (marks.empty() ? L"" : L", ") + std::wstring(orderNames[order].mark);
    return marks;
}
} // namespace

void ringed(Plate& p, const SlateBox& box, bool hot) {
    if (hot)
        pencilRing(p, box, oxide);
}

void rule(Plate& p, int x, int y, int w) {
    penLine(p, {float(x), float(y)}, {float(x + w), float(y)}, 3, faded);
}

const wchar_t* orderName(unsigned order) {
    return orderNames[order].key;
}

void musterRow(Plate& p, const SlateBox& box, const OkvrSquadMember& member, RowLook look) {
    rule(p, box.x, box.y + box.h + 2, box.w);
    ringed(p, box, look.hot);
    if (look.carried)
        return;
    if (look.picked)
        brushSweep(p, box, ochre);
    const std::wstring state = condition(member, look.self);
    p.text(box.x + 20, box.y + 2, box.w - (state.empty() ? 30 : 200), 54, wide(member.name), 48,
        member.dead ? faded : ink);
    p.text(box.x + box.w - 174, box.y + 2, 156, 54, state, 38,
        member.dead || member.down ? bloodInk : moss, rightAligned);
    if (member.blood >= 0)
        hatchBar(p, {box.x + 22, box.y + 60, 110, 20}, member.blood / fullBlood, bloodInk);
    if (member.hunger >= 0)
        hatchBar(
            p, {box.x + 146, box.y + 60, 80, 20}, member.hunger / fullHunger, RGB(126, 84, 24));
    // A narrow line only has room for whether they follow or hold.
    constexpr unsigned followOrHold = 2;
    const unsigned orders = box.w < 500 ? followOrHold : unsigned(OKVR_ORDERS);
    p.text(box.x + 236, box.y + 54, box.w - 254, 34, orderMarks(member, orders), 30,
        look.picked ? ink : faded, rightAligned);
}

void pageKey(Plate& p, const SlateBox& box, const wchar_t* text, bool hot) {
    stampText(p, box, text, 38, oxide, false);
    ringed(p, box, hot);
}

void orderKey(Plate& p, const SlateBox& box, const wchar_t* text, bool on, bool usable, bool hot) {
    stampText(p, box, text, 40, on ? moss : usable ? ink : rim, on);
    ringed(p, box, hot);
}
} // namespace okvr::art
