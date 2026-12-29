// SPDX-License-Identifier: GPL-3.0-or-later
#include "roster_art.hpp"
#include <execution>
#include <numeric>

namespace okvr::art {
namespace {
void paper(Plate& p) {
    p.lay([](Plate& blank) {
        agedSheet(blank, {0, 0, mapWidth, mapHeight}, sheet);
        for (int line : {0, 7}) {
            const float left = landBox.x - 5.f - line, top = landBox.y - 5.f - line,
                        right = landBox.x + landBox.w + 5.f + line,
                        bottom = landBox.y + landBox.h + 5.f + line;
            const Point corners[] = {{left, top}, {right, top}, {right, bottom}, {left, bottom}};
            for (int i = 0; i < 4; ++i)
                penLine(blank, corners[i], corners[(i + 1) % 4], line ? 2.2f : 4, ink);
        }
        for (int y : {124, 676, 876})
            rule(blank, legendLeft, y, legendWidth);
    });
}

// The land is a wash of ink, so the stains of the paper show through it.
void wash(Plate& p, const std::vector<uint32_t>& tint) {
    uint32_t* const pixels = p.pixels();
    std::vector<int> rows(size_t(landBox.h));
    std::iota(rows.begin(), rows.end(), 0);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int y) {
        uint32_t* const to = pixels + size_t(landBox.y + y) * mapWidth + landBox.x;
        const uint32_t* const light = &tint[size_t(y) * landBox.w];
        for (int x = 0; x < landBox.w; ++x) {
            const auto channel = [&](unsigned shift) {
                return ((to[x] >> shift & 255) * (light[x] >> shift & 255) / 255) << shift;
            };
            to[x] = channel(16) | channel(8) | channel(0);
        }
    });
}

// What a piece keeps off the paper where it stands.
void shade(Plate& p, SheetPoint at) {
    constexpr int reach = 46;
    uint32_t* const pixels = p.pixels();
    const int cx = int(at.x) + 7, cy = int(at.y) + 9;
    for (int y = std::max(0, cy - reach); y < std::min(mapHeight, cy + reach); ++y)
        for (int x = std::max(0, cx - reach); x < std::min(mapWidth, cx + reach); ++x) {
            const float away = std::hypot(float(x - cx), float(y - cy)) / reach;
            blend(pixels[size_t(y) * mapWidth + x], shadow,
                .62f * std::clamp(2.2f * (1 - away), 0.f, 1.f));
        }
}

void dashes(Plate& p, SheetPoint from, SheetPoint to) {
    constexpr float dash = 17, gap = 12, clear = 34;
    const float length = apart(from, to);
    const float x = (to.x - from.x) / std::max(length, 1.f),
                y = (to.y - from.y) / std::max(length, 1.f);
    for (float at = clear; at < length; at += dash + gap) {
        const float end = std::min(at + dash, length);
        penLine(p, {from.x + x * at, from.y + y * at}, {from.x + x * end, from.y + y * end}, 6,
            bloodInk);
    }
}

// Names are written around the pieces and around each other.
class Lettering {
    Plate& plate_;
    std::vector<SlateBox> taken_;

    bool free(const SlateBox& a) const {
        const bool inside = a.x > landBox.x && a.y > landBox.y && a.x + a.w < landBox.x + landBox.w
            && a.y + a.h < landBox.y + landBox.h;
        return inside && std::none_of(taken_.begin(), taken_.end(), [&](const SlateBox& b) {
            return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
        });
    }

    // Scraped back to the paper, so the ink of the land does not swallow it.
    void scrape(const SlateBox& box) const {
        uint32_t* const pixels = plate_.pixels();
        for (int y = box.y; y < box.y + box.h; ++y)
            for (int x = box.x; x < box.x + box.w; ++x) {
                const float edge = float(std::min({x - box.x, box.x + box.w - 1 - x,
                    2 * (y - box.y), 2 * (box.y + box.h - 1 - y)}));
                const float worn = 8 * roughness(x / 9.f, y / 7.f);
                blend(pixels[size_t(y) * mapWidth + x], sheet,
                    .84f * std::clamp((edge - worn) / 9, 0.f, 1.f));
            }
    }

public:
    explicit Lettering(Plate& plate) : plate_(plate) {}

    void keepClear(SheetPoint at, int radius) {
        taken_.push_back({int(at.x) - radius, int(at.y) - radius, 2 * radius, 2 * radius});
    }

    void name(SheetPoint at, int away, const std::wstring& text, int size, COLORREF color) {
        if (text.empty())
            return;
        const int w = plate_.lineWidth(text, size) + 26, h = size + 8, x = int(at.x), y = int(at.y);
        const SlateBox places[] = {{x - w / 2, y + away, w, h}, {x + away, y - h / 2, w, h},
            {x - away - w, y - h / 2, w, h}, {x - w / 2, y - away - h, w, h}};
        for (const SlateBox& place : places) {
            if (!free(place))
                continue;
            scrape(place);
            plate_.text(place.x, place.y, w, h, text, size, color, oneLine | DT_CENTER);
            taken_.push_back(place);
            return;
        }
    }
};

constexpr SheetPoint rose{landBox.x + landBox.w - 85.f, landBox.y + 126.f};

void landscape(Plate& p, const WristState& s) {
    const MapSheet& map = *s.map;
    wash(p, map.land->tint);
    const SquadView& company = s.company;
    Lettering lettering(p);
    lettering.keepClear(rose, 83);
    if (map.pin && landBox.contains(int(map.pin->x), int(map.pin->y))) {
        shade(p, *map.pin);
        lettering.keepClear(*map.pin, 32);
    }
    for (unsigned i = 0; i < pieceCount; ++i) {
        const MapMark& mark = map.marks[i];
        if (mark.shown && mark.travelling)
            dashes(p, mark.at, mark.goal);
        if (!mark.shown)
            continue;
        shade(p, mark.at);
        lettering.keepClear(mark.at, 34);
        const SlateBox around{int(mark.at.x) - 50, int(mark.at.y) - 50, 100, 100};
        if (s.hover == PieceKey + i)
            pencilRing(p, around, oxide);
        else if (i == company.squad)
            pencilRing(p, around, ochre);
    }
    const MapView& view = map.land->view;
    for (const auto& town : *map.land->towns)
        if (town.detail <= view.step)
            lettering.keepClear(view.place(town.x, town.z), town.detail ? 16 : 27);
    for (unsigned i = 0; i < company.squads(); ++i)
        if (map.marks[i].shown)
            lettering.name(map.marks[i].at, 50, wide(company.roster->squads[i]), 39, oxide);
    for (const auto& town : *map.land->towns)
        if (town.detail <= view.step)
            lettering.name(view.place(town.x, town.z), town.detail ? 24 : 36, wide(town.name),
                town.detail ? 34 : 40, ink);
    compassRose(p, {rose.x, rose.y});
}

void guidance(Plate& p, const WristState& s) {
    const auto& map = *s.map;
    const SlateBox line{legendLeft, 882, legendWidth, 74};
    const auto cue = [&](const std::wstring& words, COLORREF color) {
        stampText(p, line, words, 42, color, false);
    };
    switch (map.intent) {
    case MapIntent::Mark:
        return cue(L"RELEASE TO PIN", oxide);
    case MapIntent::Walk:
        return cue(L"SEND " + std::to_wstring(map.travellers) + L" HERE", oxide);
    case MapIntent::Follow:
        return cue(L"FOLLOW ME", moss);
    case MapIntent::Select:
        return cue(L"DRAG TO SEND", ink);
    case MapIntent::Cancel:
        return cue(L"NO ORDER", faded);
    case MapIntent::None:
        break;
    }
    if (map.pin) {
        stampText(p, {legendLeft, 882, 240, 74}, rangeLabel(s.pinMeters), 48, oxide, false);
        orderKey(p, mapClearBox, L"CLEAR", true, true, s.hover == MapClear);
    } else
        cue(L"TAP LAND TO PIN", ink);
}

void names(Plate& p, const WristState& s) {
    const SquadView& company = s.company;
    const auto people = company.people(company.squad);
    const bool more = people.size() > mapRows;
    const unsigned start = company.mapSpread * mapRows;
    const unsigned end = std::min(start + mapRows, unsigned(people.size()));
    const int width = more ? 245 : legendWidth;
    if (company.squad < company.squads()) {
        p.text(legendLeft, 134, width, 58, wide(company.roster->squads[company.squad]), 52, oxide);
        std::wstring line = people.size() == 1 ? L"One of you" : std::to_wstring(people.size()) + L" people";
        if (more) {
            line = std::to_wstring(start + 1) + L"-" + std::to_wstring(end) + L" of "
                + std::to_wstring(people.size());
            pageKey(p, mapMoreBox, L"MORE", s.hover == MorePeople);
        }
        if (company.picked.any())
            line = std::to_wstring(company.picked.count()) + L" picked";
        p.text(legendLeft, 188, width, 40, line, 37, ink);
    }
    for (unsigned i = start; i < end; ++i) {
        const unsigned member = people[i];
        musterRow(p, mapMemberBox(i - start), company.roster->members[member],
            {company.isOwner(member), company.picked[member], company.carried == int(member),
                s.hover == MemberKey + member});
    }
    if (people.size() <= 2 && company.picked.none()) {
        const wchar_t* note = s.map->pin
            ? L"Turn your palm up. The red needle points to your pin."
            : firstLiving(company) < 0
            ? L"Mark a place on the map to find it by your wrist compass."
            : L"Drag a name or a piece to send them. Drop it on your hat to follow you.";
        p.fit(legendLeft + 8, 432, legendWidth - 16, 211, note, 44, 34, ink, 0);
    }
}

void legend(Plate& p, const WristState& s) {
    const SquadView& company = s.company;
    stampText(p, {legendLeft, 40, 236, 76}, L"THE MAP", 52, oxide, false);
    stampText(p, mapStowBox, L"FOLD", 44, oxide, true);
    ringed(p, mapStowBox, s.hover == Stow);
    names(p, s);
    const bool usable = firstLiving(company) >= 0;

    const struct {
        const SlateBox& box;
        unsigned order;
    } orders[] = {{mapFollowBox, OKVR_ORDER_FOLLOW}, {mapHoldBox, OKVR_ORDER_HOLD}};

    for (const auto& key : orders)
        orderKey(p, key.box, orderName(key.order), company.allHave(key.order), usable,
            s.hover == OrderKey + key.order);
    orderKey(p, mapBecomeBox, L"BE THEM", false, mapCandidate(company) >= 0, s.hover == BecomeKey);
    orderKey(p, mapJournalBox, L"JOURNAL", false, true, s.hover == Squad);
    guidance(p, s);
    orderKey(p, mapFarBox, L"FARTHER", false, s.page > 0, s.hover == MapFar);
    orderKey(p, mapNearBox, L"NEARER", false, s.page + 1 < MapView::steps, s.hover == MapNear);
}
} // namespace

void drawMap(Plate& p, const WristState& s) {
    paper(p);
    if (s.map->land)
        landscape(p, s);
    legend(p, s);
}
} // namespace okvr::art
