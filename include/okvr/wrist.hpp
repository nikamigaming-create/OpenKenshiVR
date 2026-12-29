// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "game_bridge.h"
#include "map_sheet.hpp"
#include "pack.hpp"
#include "rig_options.hpp"
#include "slate.hpp"
#include "squad_page.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <cmath>
#include <vector>

namespace okvr {
constexpr int wristWidth = 960, wristHeight = 864;
constexpr int bookWidth = 1440, bookHeight = 960;

enum GearAction : unsigned {
    Recall = 5,
    Guide,
    Previous,
    Next,
    Stow,
    Unpack,
    ArmLeft,
    ArmRight,
    Reach,
    Height,
    Carry,
    Take,
    Body,
    Squad,
    Speed1,
    Speed2,
    Speed5,
    Map,
    MapNear,
    MapFar,
    MapPin,
    MapClear,
    Reading,
    Snap,
    Vibration,
    Vignette,
    RoadTime,
    AdjustGear
};

static_assert(AdjustGear < unsigned(OrderKey), "The squad's keys follow the others");

enum BookPage : unsigned { BodyPage, SkillPage, SquadPage, TimePage, RigPage, HelpPage, bookPages };

static_assert(bookPages == gearTabs, "Every spread has one index tab");
constexpr unsigned skillRows = 28;

inline SlateBox timeBox(unsigned i) {
    return {50, 160 + int(i) * 148, 612, 130};
}

inline unsigned packHit(int x, int y, const PackLayout* layout) {
    if (y < 85 && x >= 1360)
        return Stow;
    if (x >= 355 && x < 660 && y >= 965) {
        if (y < 1045 && layout && layout->pages > 1)
            return Next;
        if (y >= 1045)
            return Unpack;
    }
    return layout && layout->itemAt(x, y) >= 0 ? Take : 0;
}

// Drawing and touch share these key orders and boxes.
constexpr unsigned wristKeys[] = {Recall, OKVR_PACK, Guide, OKVR_PAUSE};
constexpr unsigned timeKeys[] = {OKVR_PAUSE, Speed1, Speed2, Speed5};
constexpr SlateBox travelTimeBox{771, 366, 302, 104};
constexpr unsigned travelKeys[] = {Body, OKVR_PACK, AdjustGear};

constexpr SlateBox travelBox(unsigned i) {
    return {771 + 210 * int(i), 497, 198, 90};
}

constexpr unsigned rigKeys[] = {
    ArmLeft, ArmRight, Carry, Reading, Vibration, Reach, Height, Snap, Vignette, Recall};

constexpr int keyLeft(int i) {
    return 24 + 232 * i;
}

constexpr int keyWidth = 216;
constexpr int rigTop = 144, rigPitch = 122, rigRows = 5;
static_assert(sizeof(rigKeys) / sizeof(*rigKeys) == 2 * rigRows, "Two leaves of settings");

inline unsigned wristHit(int x, int y) {
    if (y < 432)
        return x < 480 ? unsigned(Body) : unsigned(Squad);
    if (y >= 490 && y < 810)
        for (int i = 0; i < 4; ++i)
            if (x >= keyLeft(i) && x < keyLeft(i) + keyWidth)
                return wristKeys[i];
    return 0;
}

// The controls every spread shares: stow, page turns, stats and HUD.
inline unsigned bookFrameHit(int x, int y) {
    if (y < 135 && x > 1160)
        return Stow;
    if (y < 760)
        return 0;
    if (x < 445)
        return Previous;
    if (x > 995)
        return Next;
    return x < 720 ? unsigned(OKVR_STATS) : unsigned(OKVR_HUD);
}

inline unsigned timePageHit(int x, int y) {
    for (unsigned i = 0; i < 4; ++i)
        if (timeBox(i).contains(x, y))
            return timeKeys[i];
    return bookFrameHit(x, y);
}

inline unsigned rigPageHit(int x, int y) {
    constexpr int middle = bookWidth / 2;
    const bool inside = y >= rigTop && y < rigTop + rigRows * rigPitch && x > 50 && x < 1390;
    if (!inside || std::abs(x - middle) <= 50)
        return bookFrameHit(x, y);
    return rigKeys[(x > middle ? rigRows : 0) + (y - rigTop) / rigPitch];
}

inline unsigned bookHit(int x, int y, unsigned page, const SquadView& company = {}) {
    switch (page) {
    case SquadPage: {
        if (company.solo()) {
            if (travelTimeBox.contains(x, y))
                return RoadTime;
            for (unsigned i = 0; i < std::size(travelKeys); ++i)
                if (travelBox(i).contains(x, y))
                    return travelKeys[i];
        } else if (mapKeyBox.contains(x, y))
            return Map;
        if (mapCardBox.contains(x, y) && company.mapCard())
            return Map;
        const unsigned key = company.hit(x, y);
        return key ? key : bookFrameHit(x, y);
    }
    case TimePage:
        return timePageHit(x, y);
    case RigPage:
        return rigPageHit(x, y);
    default:
        return bookFrameHit(x, y);
    }
}

// The first person of the open squad who could be you.
inline int firstLiving(const SquadView& company) {
    for (const unsigned i : company.people(company.squad))
        if (!company.isOwner(i) && !company.roster->members[i].dead)
            return int(i);
    return -1;
}

// An explicit selection must never fall back to an unrelated body.
inline int mapCandidate(const SquadView& company) {
    return company.picked.any() ? company.candidate() : firstLiving(company);
}

inline unsigned mapHit(int x, int y, unsigned step, const SquadView& company, bool pinned) {
    if (mapStowBox.contains(x, y))
        return Stow;
    if (mapNearBox.contains(x, y))
        return step + 1 < MapView::steps ? unsigned(MapNear) : 0;
    if (mapFarBox.contains(x, y))
        return step ? unsigned(MapFar) : 0;
    if (mapJournalBox.contains(x, y))
        return Squad;
    if (landBox.contains(x, y))
        return MapPin;
    if (pinned && mapClearBox.contains(x, y))
        return MapClear;
    const auto people = company.people(company.squad);
    if (people.size() > mapRows && mapMoreBox.contains(x, y))
        return MorePeople;
    for (unsigned row = 0; row < mapRows; ++row) {
        const unsigned i = company.mapSpread * mapRows + row;
        if (i < people.size() && mapMemberBox(row).contains(x, y))
            return MemberKey + people[i];
    }
    if (firstLiving(company) < 0)
        return 0;
    if (mapFollowBox.contains(x, y))
        return OrderKey + OKVR_ORDER_FOLLOW;
    if (mapHoldBox.contains(x, y))
        return OrderKey + OKVR_ORDER_HOLD;
    return mapBecomeBox.contains(x, y) && mapCandidate(company) >= 0 ? unsigned(BecomeKey) : 0;
}

// What both open containers show about a trade.
struct TradeNote {
    std::string title;
    int myMoney{}, theirMoney{};
    bool paid{};
    unsigned serial{}, result{}, mode{};
    uint64_t revision{}, offerRevision{};
    std::vector<int> price, offer;
};

// Something in the player's hand, held up against the bill of sale.
struct Lot {
    std::string name;
    int width{}, height{}, quantity{}, price = -1;

    bool operator==(const Lot& b) const {
        return name == b.name && width == b.width && height == b.height && quantity == b.quantity
            && price == b.price;
    }
};

// Quantize before comparing. Pointer motion inside a key and sub-unit
// changes in the simulation should never require a texture upload.
struct WristState {
    int blood = -1, hunger = -1;
    int pinMeters = -1; // Rounded for lettering. The needle itself moves every frame.
    std::array<int, 4> limbs{{-1, -1, -1, -1}};
    std::shared_ptr<const PackModel> lining;
    std::shared_ptr<const SlateLayout> slate;
    std::shared_ptr<const TradeNote> trade;
    std::shared_ptr<const MapSheet> map;
    bool receiving{};
    Lot lot;
    SquadView company;
    unsigned speed{};

    int item = -1;
    okvr_pack::Fit fit = okvr_pack::Unavailable;
    RigOptions rig;
    bool carried{};
    unsigned hover{}, down{}, page{};
    bool pack{}, stats{}, paused{}, hud{}, hasHud{}, guide{}, inspect{}, book{};

    bool operator==(const WristState& b) const {
        return pinMeters == b.pinMeters && rig == b.rig && carried == b.carried && slate == b.slate
            && sameMap(b) && trade == b.trade && receiving == b.receiving && lot == b.lot
            && company == b.company && speed == b.speed && lining == b.lining && item == b.item
            && fit == b.fit && limbs == b.limbs && blood == b.blood && hunger == b.hunger
            && hover == b.hover && down == b.down && pack == b.pack && stats == b.stats
            && paused == b.paused && hud == b.hud && hasHud == b.hasHud && guide == b.guide
            && inspect == b.inspect && page == b.page && book == b.book;
    }

    bool operator!=(const WristState& b) const { return !(*this == b); }

    // A repaint for a highlight or a number leaves the controls usable.
    // Changing a page, a reply or the people an order affects does not.
    bool sameControls(const WristState& b) const {
        if (book != b.book || page != b.page || slate != b.slate || bool(map) != bool(b.map))
            return false;
        if (map && (map->land != b.map->land || bool(map->pin) != bool(b.map->pin)))
            return false;
        return (!map && !(book && page == SquadPage)) || company.sameList(b.company);
    }

private:
    bool sameMap(const WristState& b) const {
        return map == b.map || (map && b.map && *map == *b.map);
    }
};

inline int bloodPercent(float blood, float maxBlood) {
    if (!std::isfinite(blood) || !std::isfinite(maxBlood) || maxBlood <= 0)
        return -1;
    return blood <= 0 ? 0 : blood >= maxBlood ? 100 : int(blood / maxBlood * 100 + .5f);
}

inline int limbPercent(float health, float maximum) {
    if (!std::isfinite(health) || !std::isfinite(maximum) || maximum <= 0)
        return -1;
    return int(std::clamp(health / maximum, 0.f, 1.f) * 100 + .5f);
}

inline bool hasSurface(const OkvrGameState& game, uint32_t kind) {
    const auto end = game.uiSurfaces + std::min(game.uiSurfaceCount, OKVR_MAX_UI_SURFACES);
    return std::any_of(
        game.uiSurfaces, end, [&](const OkvrUiSurfaceInfo& s) { return s.kind == kind; });
}

inline WristState wristState(const OkvrGameState& game, bool hud, bool hasHud) {
    WristState s;
    if (game.vitalsValid) {
        for (int i = 0; i < 4; ++i)
            s.limbs[i] = limbPercent(game.limbHealth[i], game.limbMax[i]);
        s.blood = bloodPercent(game.blood, game.maxBlood);
        if (game.hunger >= 0 && game.hunger < 9999)
            s.hunger = int(game.hunger);
    }
    s.pack = hasSurface(game, OKVR_SURFACE_PACK);
    s.stats = game.uiStats != 0;
    s.paused = game.gamePaused != 0;
    s.hud = hud;
    s.hasHud = hasHud;
    if (game.gameSpeed > 0 && game.gameSpeed < 100)
        s.speed = unsigned(game.gameSpeed + .5f);
    return s;
}

inline int artWidth(const WristState& s) {
    return s.map   ? mapWidth
        : s.slate  ? slateWidth
        : s.lining ? packWidth
        : s.book   ? bookWidth
                   : wristWidth;
}

inline int artHeight(const WristState& s) {
    return s.map   ? mapHeight
        : s.slate  ? slateHeight
        : s.lining ? packHeight
        : s.book   ? bookHeight
                   : wristHeight;
}

std::vector<uint32_t> paintWrist(const WristState&);
} // namespace okvr
