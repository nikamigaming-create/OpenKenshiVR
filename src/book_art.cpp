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
    heading(p, rightPage, 380, L"COMFORT");
    const auto& rig = s.rig;
    const wchar_t* ranges[] = {L"NEAR", L"MID", L"FAR"};
    const wchar_t* levels[] = {L"LOW", L"MID", L"HIGH"};
    const wchar_t* sizes[] = {L"SMALL", L"MEDIUM", L"LARGE"};
    const wchar_t* strength[] = {L"OFF", L"LIGHT", L"FULL"};
    const auto angle = rig.snapDegrees ? std::to_wstring(rig.snapDegrees) + L" DEG" : L"OFF";
    auto worn = [&](unsigned arm) {
        return rig.arms & arm ? L"WORN" : L"OFF";
    };
    const RigLine lines[] = {{L"Left bracer", worn(1), (rig.arms & 1) != 0},
        {L"Right bracer", worn(2), (rig.arms & 2) != 0},
        {L"This journal", s.carried ? L"CARRIED" : L"PINNED", s.carried},
        {L"Book size", sizes[rig.reading % 3], true},
        {L"Vibration", strength[rig.vibration % 3], rig.vibration != 0},
        {L"Reach", ranges[rig.reach % 3], true}, {L"Height", levels[rig.height % 3], true},
        {L"Snap turn", angle.c_str(), rig.snapDegrees != 0},
        {L"Vignette", strength[rig.vignette % 3], rig.vignette != 0},
        {L"Windows", L"GATHER", false}};
    static_assert(std::size(lines) == std::size(rigKeys), "Each setting has a key");
    for (int i = 0; i < rigRows * 2; ++i) {
        const int x = i < rigRows ? leftPage : rightPage, y = rigTop + rigPitch * (i % rigRows);
        p.text(x + 8, y + 8, 342, 98, lines[i].name, 50, ink);
        stampText(
            p, {x + 356, y + 18, 250, 78}, lines[i].value, 46, lines[i].on ? moss : faded, true);
        rule(p, x, y + rigPitch - 4, 614);
        ringed(p, {x, y + 4, 614, rigPitch - 14}, s.hover == rigKeys[i]);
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

// Small parties have room for a second, much larger way into the atlas.
void mapCard(Plate& p, const WristState& s) {
    const auto& card = mapCardBox;
    const bool hot = s.hover == Map;
    agedSheet(p, card, RGB(200, 172, 122));
    compassRose(p, {144, 652});
    stampText(p, {242, 554, 388, 78}, L"OPEN MAP", 54, oxide, true);
    const auto note = s.pinMeters < 0 ? L"Tap land to set a pin"
        : !s.pinMeters                ? std::wstring(L"At your pin")
                                      : L"Pin  " + rangeLabel(s.pinMeters);
    p.text(218, 646, 432, 60, note, 42, ink, oneLine | DT_CENTER);
    ringed(p, card, hot);
}

void peopleLeaf(Plate& p, const WristState& s) {
    const auto& view = s.company;
    const auto hover = s.hover;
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
            ? L"Tap a name to pick it. Drag it to a squad to move it."
            : L"You travel alone. Recruit a companion to give orders here.";
        const int top = memberBox(row).y + 10, bottom = view.mapCard() ? mapCardBox.y - 10 : 750;
        p.fit(leftPage + 16, top, 588, bottom - top, hint, 50, 31, ink, 0);
    }
    if (view.mapCard())
        mapCard(p, s);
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
        fresh ? L"New squad" : wide(view.roster->squads[tab]), 41,
        fresh && view.picked.none() ? faded : ink);
    if (!fresh)
        p.text(box.x + 236, box.y, 52, box.h, std::to_wstring(view.people(tab).size()), 42, ink,
            rightAligned);
}

// A timepiece drawn as a little landscape. The sun crosses the page from
// six to six. A crescent takes the same path through the night.
void horizon(Plate& p, int minute) {
    if (minute >= 0) {
        const bool night = minute < 360 || minute >= 1080;
        const float part = float((minute % 1440 + 360) % 720) / 720;
        const float x = 890 + 356 * part, y = 258 - 60 * std::sin(3.141593f * part);
        p.disk(int(x), int(y), 36, night ? faded : RGB(163, 77, 40));
        if (night)
            p.disk(int(x + 15), int(y - 10), 30, sheet);
        else
            for (int i = 0; i < 14; ++i) {
                const float a = 6.283185f * i / 14;
                auto ray = [&](float d) {
                    return Point{x + d * std::cos(a), y + d * std::sin(a)};
                };
                penLine(p, ray(39), ray(47), 3, oxide);
            }
    }
    // A few planes of crosshatched mesas and a wind pump in the foreground.
    penCurve(p,
        {{784, 287}, {878, 274}, {900, 240}, {928, 235}, {946, 260}, {981, 266}, {1006, 289},
            {1116, 293}, {1162, 275}, {1186, 269}, {1199, 229}, {1268, 231}, {1281, 273},
            {1376, 296}},
        4, rim);
    for (int i = 0; i < 9; ++i) {
        const float x = 1194 + i * 8.f;
        penLine(p, {x + 8, 236}, {x, 270 + 1.8f * i}, 3, rim);
    }
    penCurve(
        p, {{775, 288}, {899, 284}, {1036, 322}, {1180, 302}, {1303, 285}, {1390, 309}}, 6, faded);
    penCurve(
        p, {{780, 334}, {868, 316}, {932, 312}, {1051, 344}, {1214, 321}, {1359, 336}}, 7, ink);
    for (int i = 0; i < 16; ++i) {
        const float x = 829 + 30.f * i, y = 337 + 12 * roughness(x, .7f);
        penLine(p, {x, y}, {x + 14, y - 2}, 3, faded);
    }
    constexpr Point hub{1311, 211};
    for (float side : {-1.f, 1.f})
        penLine(p, hub, {hub.x + side * 19, 318}, 6, ink);
    for (int i = 0; i < 6; ++i) {
        const float a = .3f + i * 1.047198f;
        auto at = [&](float r, float s) {
            return Point{hub.x + r * std::cos(a) - s * std::sin(a),
                hub.y + r * std::sin(a) + s * std::cos(a)};
        };
        penCurve(p, {hub, at(56, 0), at(50, 15), hub}, 4, ink);
        penLine(p, at(23, 3), at(53, 6), 7, ink);
    }
    p.disk(int(hub.x), int(hub.y), 8, oxide);
    penLine(p, {1288, 291}, {1332, 291}, 5, ink);
    penLine(p, {1301, 267}, {1326, 291}, 4, ink);
    penLine(p, {1326, 291}, {1294, 313}, 4, ink);
}

std::wstring clock(int minute);

void travelLeaf(Plate& p, const WristState& s) {
    const auto& roster = *s.company.roster;
    heading(p, rightPage, 388, L"DAY " + known(roster.day));
    horizon(p, roster.minute);
    hourglass(p, {817, 418}, ink, s.paused ? oxide : ochre);
    p.text(878, 366, 192, 104, clock(roster.minute), 70, s.paused ? oxide : ink);
    ringed(p, travelTimeBox, s.hover == RoadTime);
    p.text(1080, 366, 306, 104, known(roster.money) + L" cats", 56, ink, rightAligned);
    rule(p, rightPage, 476, 620);
    const wchar_t* names[] = {L"BODY", s.pack ? L"STOW BAG" : L"PACK", L"RIG"};
    for (unsigned i = 0; i < std::size(travelKeys); ++i) {
        stampText(p, travelBox(i), names[i], 42, oxide, true);
        ringed(p, travelBox(i), s.hover == travelKeys[i]);
    }
    stampText(p, {rightPage, 612, 166, 58}, L"SQUADS", 42, oxide, false);
    rule(p, rightPage + 184, 641, 430);
    for (unsigned i = 0; i < s.company.tabs(); ++i)
        squadLine(p, s.company.tabBox(i), s.company, i, s.hover == SquadTabKey + i);
}

void ordersLeaf(Plate& p, const SquadView& view, unsigned hover) {
    p.text(rightPage, 40, 380, 72, orderedNames(view), 54, ink);
    const bool usable = view.ordered().any();
    for (unsigned order = 0; order < OKVR_ORDERS; ++order)
        orderKey(p, orderBox(order), orderName(order), view.allHave(order), usable,
            hover == OrderKey + order);
    orderKey(
        p, orderBox(OKVR_ORDERS), L"BE THEM", false, view.candidate() >= 0, hover == BecomeKey);
    stampText(p, {rightPage, 422, 166, 54}, L"SQUADS", 42, oxide, false);
    stampText(p, mapKeyBox, L"MAP", 50, oxide, true);
    ringed(p, mapKeyBox, hover == Map);
    if (view.tabs() > squadTabs)
        pageKey(p, moreSquadsBox, L"MORE", hover == MoreSquads);
    for (unsigned cell = 0; cell < squadTabs; ++cell) {
        const unsigned tab = view.squadSpread * squadTabs + cell;
        if (tab < view.tabs())
            squadLine(p, squadBox(cell), view, tab, hover == SquadTabKey + tab);
    }
}

void squadPage(Plate& p, const WristState& s) {
    const auto& view = s.company;
    if (!view.squads()) {
        heading(p, leftPage, 620, L"SQUAD");
        p.text(leftPage, 300, 620, 80, L"Nobody here yet", 50, faded);
        return;
    }
    peopleLeaf(p, s);
    if (view.solo())
        travelLeaf(p, s);
    else
        ordersLeaf(p, view, s.hover);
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
        {L"LOST IT?", L"Turn a palm up. HOME gathers your gear."}};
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
        return squadPage(p, s);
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
