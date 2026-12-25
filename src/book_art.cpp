// SPDX-License-Identifier: GPL-3.0-or-later
#include "roster_art.hpp"
#include <iterator>

namespace okvr::art {
namespace {
constexpr int leftPage = 46, rightPage = 771;

std::wstring known(int value) {
    return value < 0 ? L"--" : std::to_wstring(value);
}

void heading(Plate& p, int x, int w, const std::wstring& text) {
    stampText(p, {x, 40, w, 72}, text, 58, oxide, false);
}

void paper(Plate& p) {
    p.lay([](Plate& blank) {
        agedSheet(blank, {0, 0, bookWidth, bookHeight}, sheet, bookWidth / 2);
        for (int x : {leftPage, rightPage})
            for (int y : {126, 768})
                for (int line : {0, 7})
                    rule(blank, x, y + line, 622);
    });
}

std::wstring percent(int value) {
    return value < 0 ? L"--" : std::to_wstring(value) + L"%";
}

COLORREF limbColor(int health) {
    return health >= 0 && health < 65 ? bloodInk : ink;
}

struct Limb {
    const wchar_t* name;
    int noteX, noteY;
    Point from, to; // The line from the note to the limb
};

// The figure faces the reader, so its left side is on the right.
constexpr Limb limbNames[] = {{L"Left arm", 506, 268, {506, 342}, {462, 366}},
    {L"Right arm", 46, 268, {206, 342}, {250, 366}},
    {L"Left leg", 506, 548, {506, 622}, {414, 640}},
    {L"Right leg", 46, 548, {206, 622}, {298, 640}}};

void limbNote(Plate& p, const Limb& limb, int health) {
    const UINT side = limb.noteX < bookWidth / 4 ? oneLine : rightAligned;
    p.text(limb.noteX, limb.noteY, 160, 34, limb.name, 32, faded, side);
    p.text(limb.noteX, limb.noteY + 30, 160, 46, percent(health), 50, limbColor(health), side);
    penLine(p, limb.from, limb.to, 2.6f, faded);
}

void vital(Plate& p, int y, const wchar_t* name, const std::wstring& value, float fraction,
    COLORREF color) {
    p.text(rightPage, y, 300, 70, name, 56, ink);
    p.text(rightPage + 300, y - 8, 314, 84, value, 76, color, rightAligned);
    hatchBar(p, {rightPage, y + 84, 610, 38}, fraction, color);
    rule(p, rightPage, y + 134, 614);
}

const wchar_t* bloodWord(int blood) {
    return blood < 0  ? L"No record"
        : blood >= 90 ? L"Whole"
        : blood >= 60 ? L"Bled some"
        : blood >= 30 ? L"Bled badly"
                      : L"Near death";
}

const wchar_t* foodWord(int hunger) {
    return hunger < 0   ? L"No record"
        : hunger >= 250 ? L"Well fed"
        : hunger >= 200 ? L"Peckish"
        : hunger >= 100 ? L"Hungry"
                        : L"Starving";
}

void bodyPage(Plate& p, const WristState& s) {
    heading(p, leftPage, 620, L"CONDITION");
    heading(p, rightPage, 380, L"VITALS");
    drawFigure(p, 356, 146, s.limbs);
    for (unsigned i = 0; i < std::size(limbNames); ++i)
        limbNote(p, limbNames[i], s.limbs[i]);
    vital(p, 176, L"Blood", percent(s.blood), s.blood / fullBlood, bloodInk);
    p.text(rightPage, 320, 614, 60, bloodWord(s.blood), 44, faded);
    vital(p, 436, L"Food", known(s.hunger), s.hunger / fullHunger, RGB(126, 84, 24));
    p.text(rightPage, 580, 614, 60, foodWord(s.hunger), 44, faded);
    stampText(p, {1010, 664, 370, 80}, s.paused ? L"TIME HELD" : L"TIME RUNS", 46,
        s.paused ? bloodInk : moss, true);
}

struct RigLine {
    const wchar_t *name, *value;
    bool on;
};

void rigPage(Plate& p, const WristState& s) {
    heading(p, leftPage, 620, L"YOUR GEAR");
    heading(p, rightPage, 380, L"THE DESK");
    const wchar_t* ranges[] = {L"NEAR", L"MID", L"FAR"};
    const wchar_t* levels[] = {L"LOW", L"MID", L"HIGH"};
    auto worn = [&](unsigned arm) {
        return s.arms & arm ? L"WORN" : L"OFF";
    };
    const RigLine lines[] = {{L"Left bracer", worn(1), (s.arms & 1) != 0},
        {L"Right bracer", worn(2), (s.arms & 2) != 0},
        {L"This journal", s.carried ? L"CARRIED" : L"PINNED", s.carried},
        {L"Reach", ranges[s.reach < 3 ? s.reach : 1u], true},
        {L"Height", levels[s.height < 3 ? s.height : 1u], true}, {L"Windows", L"GATHER", false}};
    for (int i = 0; i < 6; ++i) {
        const int x = i < rigRows ? leftPage : rightPage, y = rigTop + rigPitch * (i % rigRows);
        p.text(x + 14, y + 36, 330, 100, lines[i].name, 56, ink);
        stampText(
            p, {x + 350, y + 40, 256, 96}, lines[i].value, 48, lines[i].on ? moss : faded, true);
        rule(p, x, y + 172, 614);
        ringed(p, {x, y + 18, 614, 142}, s.hover == rigKeys[i]);
    }
}

COLORREF levelColor(int level) {
    return level >= 60 ? moss : level >= 25 ? RGB(140, 98, 30) : faded;
}

void skillRow(Plate& p, int x, int y, const OkvrSkill& skill) {
    p.text(x, y, 330, 42, wide(skill.name), 37, ink);
    hatchBar(p, {x + 338, y + 10, 190, 21}, skill.current / 100.f, levelColor(skill.current));
    const COLORREF change = skill.current < skill.base ? bloodInk
        : skill.current > skill.base                   ? moss
                                                       : ink;
    p.text(x + 538, y, 78, 42, std::to_wstring(skill.current), 40, change, rightAligned);
}

void skillPage(Plate& p, const WristState& s) {
    const auto* roster = s.company.roster.get();
    heading(p, leftPage, 620, L"SKILLS");
    p.text(rightPage, 40, 380, 72, roster ? wide(roster->ownerName) : std::wstring(), 46, ink);
    const unsigned count = roster ? std::min(roster->skillCount, skillRows) : 0;
    if (!count)
        p.text(leftPage, 300, 620, 80, L"Nothing written yet", 50, faded);
    constexpr unsigned perPage = skillRows / 2;
    for (unsigned i = 0; i < count; ++i)
        skillRow(
            p, i < perPage ? leftPage : rightPage, 150 + int(i % perPage) * 43, roster->skills[i]);
}

std::wstring orderedNames(const SquadView& view) {
    const Marks marks = view.ordered();
    if (!view.picked.any())
        return marks.any() ? L"Everyone" : L"Nobody";
    if (marks.count() > 1)
        return std::to_wstring(marks.count()) + L" people";
    for (unsigned i = 0; i < marks.size(); ++i)
        if (marks[i])
            return wide(view.roster->members[i].name);
    return {};
}

void peopleLeaf(Plate& p, const SquadView& view, unsigned hover) {
    const auto people = view.people(view.squad);
    const bool more = people.size() > peopleRows;
    p.text(leftPage, 40, more ? 380 : 620, 72, wide(view.roster->squads[view.squad]), 62, oxide);
    if (more)
        pageKey(p, morePeopleBox, L"MORE", hover == MorePeople);
    unsigned row = 0;
    for (size_t i = view.peopleSpread * peopleRows; i < people.size() && row < peopleRows; ++i) {
        const unsigned member = people[i];
        musterRow(p, memberBox(row++), view.roster->members[member],
            {view.isOwner(member), view.picked[member], view.carried == int(member),
                hover == MemberKey + member});
    }
    if (people.empty()) {
        p.text(leftPage, 170, 620, 80, L"Nobody in this squad", 50, faded);
        if (view.squads() > 1)
            pageKey(p, disbandBox, L"DISBAND IT", hover == DisbandKey);
    } else if (row < peopleRows) {
        const wchar_t* hint = view.roster->memberCount > 1
            ? L"Touch a name to pick it. Drag it onto a squad to move it."
            : L"You travel alone. Whoever joins you follows you and is listed here.";
        p.fit(leftPage + 24, memberBox(row).y + 8, 572, 80, hint, 38, 28, faded, 0);
    }
}

void squadLine(Plate& p, const SlateBox& box, const SquadView& view, unsigned tab, bool hot) {
    const bool fresh = tab == view.squads(), open = tab == view.squad && view.carried < 0;
    if (open)
        brushSweep(p, box, ochre);
    else
        rule(p, box.x + 8, box.y + box.h - 3, box.w - 16);
    if (view.carried >= 0 && view.accepts(tab))
        pencilRing(p, box, hot ? oxide : moss);
    else
        ringed(p, box, hot);
    p.text(box.x + 20, box.y, fresh ? 270 : 214, box.h,
        fresh ? L"New squad" : wide(view.roster->squads[tab]), 35,
        fresh && view.picked.none() ? faded : ink);
    if (!fresh)
        p.text(box.x + 236, box.y, 52, box.h, std::to_wstring(view.people(tab).size()), 42, ink,
            rightAligned);
}

void ordersLeaf(Plate& p, const SquadView& view, unsigned hover) {
    p.text(rightPage, 40, 380, 72, orderedNames(view), 54, ink);
    const bool usable = view.ordered().any();
    for (unsigned order = 0; order < OKVR_ORDERS; ++order)
        orderKey(p, orderBox(order), orderName(order), view.allHave(order), usable,
            hover == OrderKey + order);
    orderKey(
        p, orderBox(OKVR_ORDERS), L"BE THEM", false, view.candidate() >= 0, hover == BecomeKey);
    stampText(p, {rightPage, 426, 190, 54}, L"SQUADS", 42, oxide, false);
    stampText(p, mapKeyBox, L"MAP", 42, oxide, true);
    ringed(p, mapKeyBox, hover == Map);
    if (view.tabs() > squadTabs)
        pageKey(p, moreSquadsBox, L"MORE", hover == MoreSquads);
    for (unsigned cell = 0; cell < squadTabs; ++cell) {
        const unsigned tab = view.squadSpread * squadTabs + cell;
        if (tab < view.tabs())
            squadLine(p, squadBox(cell), view, tab, hover == SquadTabKey + tab);
    }
}

void squadPage(Plate& p, const SquadView& view, unsigned hover) {
    if (!view.squads()) {
        heading(p, leftPage, 620, L"SQUAD");
        p.text(leftPage, 300, 620, 80, L"Nobody here yet", 50, faded);
        return;
    }
    peopleLeaf(p, view, hover);
    ordersLeaf(p, view, hover);
}

struct TimeLine {
    const wchar_t* name;
    int strokes; // The speed, or none for the hourglass
    bool on;
};

void timeLine(Plate& p, const SlateBox& box, const TimeLine& line, bool hot) {
    const int middle = box.y + box.h / 2;
    if (line.on)
        brushSweep(p, {box.x, box.y + 14, box.w, box.h - 28}, ochre);
    if (line.strokes)
        tally(p, box.x + 40, middle - 34, 68, line.strokes, ink);
    else
        hourglass(p, {box.x + 72.f, float(middle)}, ink, ochre);
    p.text(box.x + 170, box.y, 430, box.h, line.name, 60, ink);
    rule(p, box.x, box.y + box.h + 8, box.w);
    ringed(p, box, hot);
}

std::wstring clock(int minute) {
    if (minute < 0)
        return L"--";
    const int past = minute % 60;
    return std::to_wstring(minute / 60) + (past < 10 ? L":0" : L":") + std::to_wstring(past);
}

std::wstring pace(const WristState& s) {
    if (s.paused)
        return L"Held";
    return s.speed ? L"x" + std::to_wstring(s.speed) : L"--";
}

void timePage(Plate& p, const WristState& s) {
    heading(p, leftPage, 620, L"TIME");
    heading(p, rightPage, 380, L"THE ROAD");
    auto running = [&](unsigned speed) {
        return !s.paused && s.speed == speed;
    };
    const TimeLine lines[] = {{s.paused ? L"Let time run" : L"Hold time", 0, s.paused},
        {L"Walk with time", 1, running(1)}, {L"Hurry", 2, running(2)},
        {L"Let days pass", 5, running(5)}};
    for (unsigned i = 0; i < 4; ++i)
        timeLine(p, timeBox(i), lines[i], s.hover == timeKeys[i]);
    const auto* roster = s.company.roster.get();
    const std::wstring facts[][2] = {{L"Day", known(roster ? roster->day : -1)},
        {L"Hour", clock(roster ? roster->minute : -1)},
        {L"Cats", known(roster ? roster->money : -1)}, {L"Pace", pace(s)}};
    for (int i = 0; i < 4; ++i) {
        const int y = 170 + 148 * i;
        p.text(780, y, 260, 100, facts[i][0], 54, faded);
        p.text(1000, y, 386, 100, facts[i][1], 74, ink, rightAligned);
        rule(p, 780, y + 112, 606);
    }
}

struct Hint {
    const wchar_t *title, *text;
};

void helpPage(Plate& p) {
    heading(p, leftPage, 620, L"WHAT YOU CARRY");
    heading(p, rightPage, 380, L"YOUR HANDS");
    const Hint left[] = {{L"PACK", L"Reach over a shoulder, grip, and pull."},
        {L"ITEMS", L"Hold the trigger to lift. Let go where it fits."},
        {L"JOURNAL", L"Grip at your chest and pull, or press Y."},
        {L"SLATE", L"Talk and orders. Grip it to bring it closer."}};
    const Hint right[] = {{L"USE", L"Point at someone or something, right A."},
        {L"MOVE A PAGE", L"Grip to hold, let go to pin. Stick resizes."},
        {L"CARRY", L"While gripping, tap A or X to bring it along."},
        {L"LOST IT?", L"Turn a forearm over: HOME gathers everything."}};
    auto column = [&](int x, const Hint(&hints)[4]) {
        for (int i = 0; i < 4; ++i) {
            const int y = 150 + i * 150;
            p.text(x, y, 620, 46, hints[i].title, 42, oxide);
            p.fit(x, y + 46, 612, 96, hints[i].text, 40, 32, ink, 0);
        }
    };
    column(leftPage, left);
    column(rightPage, right);
}

void drawPage(Plate& p, const WristState& s) {
    switch (s.page) {
    case BodyPage:
        return bodyPage(p, s);
    case SkillPage:
        return skillPage(p, s);
    case SquadPage:
        return squadPage(p, s.company, s.hover);
    case TimePage:
        return timePage(p, s);
    case RigPage:
        return rigPage(p, s);
    default:
        return helpPage(p);
    }
}

void footer(Plate& p, unsigned hover) {
    const struct {
        unsigned key;
        const wchar_t* name;
        int x, w;
    } keys[] = {{Previous, L"BACK", 50, 375}, {OKVR_STATS, L"STATS", 449, 249},
        {OKVR_HUD, L"HUD", 742, 249}, {Next, L"NEXT", 1010, 375}};

    for (const auto& key : keys) {
        const SlateBox box{key.x, 806, key.w, 88};
        stampText(p, box, key.name, 52, oxide, false);
        ringed(p, box, hover == key.key);
    }
    for (float side : {-1.f, 1.f}) {
        const float tip = side < 0 ? 92.f : 1348.f;
        penLine(p, {tip - side * 52, 850}, {tip, 850}, 7, oxide);
        penCurve(p, {{tip - side * 20, 832}, {tip, 850}, {tip - side * 20, 868}}, 7, oxide);
    }
}
} // namespace

void drawBook(Plate& p, const WristState& s) {
    paper(p);
    drawPage(p, s);
    footer(p, s.hover);
    constexpr SlateBox stow{1190, 36, 200, 80};
    stampText(p, stow, L"STOW", 48, oxide, true);
    ringed(p, stow, s.hover == Stow);
}
} // namespace okvr::art
