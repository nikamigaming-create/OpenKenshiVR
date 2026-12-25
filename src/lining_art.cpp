// SPDX-License-Identifier: GPL-3.0-or-later
#include "ink.hpp"
#include <optional>

namespace okvr::art {
namespace {
// Cats are counted the way the game writes them.
std::wstring cats(int value) {
    auto digits = std::to_wstring(std::abs(value));
    for (int i = int(digits.size()) - 3; i > 0; i -= 3)
        digits.insert(size_t(i), 1, L',');
    return (value < 0 ? L"-c." : L"c.") + digits;
}

std::wstring dimensions(int w, int h) {
    return std::to_wstring(w) + L" \u00d7 " + std::to_wstring(h);
}

std::wstring upperCase(std::wstring text) {
    for (auto& c : text)
        if (c >= L'a' && c <= L'z')
            c -= L'a' - L'A';
    return text;
}

std::wstring slotName(const char* native) {
    const struct {
        const char* native;
        const wchar_t* shown;
    } renamed[] = {{"hip", L"WEAPON II"}, {"back", L"WEAPON I"}, {"backpack_attach", L"PACK"},
        {"legs", L"PANTS"}};

    for (const auto& slot : renamed)
        if (!std::strcmp(native, slot.native))
            return slot.shown;
    return upperCase(wide(native));
}

const wchar_t* tradeWord(const TradeNote& t) {
    const bool take = t.mode == OKVR_TRADE_TAKE;
    switch (t.result) {
    case OKVR_TRADE_DONE:
        return t.paid ? (take ? L"Bought" : L"Sold") : (take ? L"Taken" : L"Handed over");
    case 1:
        return L"Too far away";
    case 2:
        return L"No room for it";
    case 3:
        return L"You can't afford that";
    case 4:
        return L"They can't afford that";
    case 5:
        return L"You can't wear that";
    case 6:
        return L"It doesn't belong there";
    case 7:
        return L"It is locked";
    case 8:
        return L"You were seen stealing";
    case 9:
        return L"They know it is stolen";
    case 12:
        return L"That is already yours";
    case 13:
        return L"They are awake";
    case 14:
        return L"Only smugglers buy that";
    case 15:
        return L"Illegal goods";
    case 16:
        return L"They won't buy uniforms";
    case 17:
        return L"Empty it first";
    case OKVR_TRADE_STOLEN:
        return L"Stolen: use the full menu";
    case OKVR_TRADE_OPEN_BAG:
        return L"Open the backpack first";
    }
    return L"It moved. Try again";
}

const wchar_t* fitWord(okvr_pack::Fit fit) {
    const wchar_t* words[] = {L"FITS", L"RETURN", L"NO ROOM", L"WRONG SLOT", L"BLOCKED", L"FULL",
        L"LOCKED", L"STACK", L"IN HAND"};
    return words[unsigned(fit) < std::size(words) ? unsigned(fit) : unsigned(okvr_pack::Occupied)];
}

// The inside of an open pack or merchant's case: cloth, the wells for each
// section, and everything written around them.
class Lining {
    Plate& p;
    const WristState& s;
    const PackLayout& pack;
    const OkvrPackState& state;
    const TradeNote* trade;
    const OkvrPackItem* item; // under the pointer or in hand
    std::optional<int> price; // of that item, while an offer for it stands

public:
    Lining(Plate& plate, const WristState& wrist)
        : p(plate), s(wrist), pack(*wrist.lining->layout), state(pack.state),
          trade(wrist.trade.get()),
          item(s.item >= 0 && unsigned(s.item) < state.itemCount ? &state.items[s.item] : nullptr),
          price(offeredPrice()) {}

    void draw() {
        cloth();
        for (const auto& bay : pack.bays) {
            const auto& section = state.sections[bay.section];
            title(bay, section);
            well(bay, section);
        }
        // A lid without pockets carries the bill of sale.
        if (pack.stock && trade && !hasPockets())
            billOfSale();
        turnButton();
        menuButton();
        closeButton();
        status();
        tallyDigits();
    }

private:
    std::optional<int> offeredPrice() const {
        if (!trade || !trade->paid || !item)
            return {};
        const auto& prices = pack.stock ? trade->price : trade->offer;
        const auto revision = pack.stock ? trade->revision : trade->offerRevision;
        if (revision != state.revision || unsigned(s.item) >= prices.size())
            return {};
        return prices[s.item];
    }

    bool hasPockets() const {
        return std::any_of(pack.bays.begin(), pack.bays.end(),
            [](const PackBay& bay) { return bay.bounds.x < packSpine; });
    }

    std::wstring sectionName(const OkvrPackSection& section) const {
        if (section.bag)
            return L"BACKPACK";
        if (section.equipped)
            return slotName(section.name);
        if (pack.stock && pack.pages > 1)
            return L"SHELF " + std::to_wstring(pack.page + 1) + L" OF "
                + std::to_wstring(pack.pages);
        return pack.stock && trade ? wide(trade->title.c_str()) : L"INVENTORY";
    }

    void cloth() {
        if (pack.stock)
            p.lay([](Plate& blank) { hangCloth(blank, RGB(98, 46, 37)); });
        else
            p.lay([](Plate& blank) { hangCloth(blank, RGB(114, 80, 53)); });
    }

    static void hangCloth(Plate& p, COLORREF color) {
        agedSheet(p, {0, 0, packWidth, packHeight}, color, packSpine);
        for (int j = 0; j < 60; ++j) {
            const float x = float(127 * j % 1551), y = float(379 * j % 1111);
            penLine(p, {x, y}, {x + 17 + j % 43, y + 2 + j % 13}, 1.f + j % 4, RGB(62, 44, 32));
        }
        for (int x : {26, 663, 755, 1572})
            for (int y = 15; y < 1100; y += 24)
                penLine(p, {float(x), float(y)}, {x + 1.f, y + 14.f}, 4.5f, RGB(164, 132, 90));
    }

    void title(const PackBay& bay, const OkvrPackSection& section) {
        const auto& r = bay.bounds;
        const auto name = sectionName(section);
        const auto sized = name + L"   " + dimensions(section.width, section.height);
        if (r.x > packSpine)
            p.stamp(747, 49, 589, 48, pack.stock ? name : sized, sand);
        else if (!section.equipped)
            p.stamp(38, 49, 607, 46, sized, sand);
        else
            p.stamp(r.x - 8, r.y - 30, r.w + 16, 35, name, section.enabled ? sand : rim);
    }

    void well(const PackBay& bay, const OkvrPackSection& section) {
        const auto& r = bay.bounds;
        p.box(r.x - 9, r.y - 9, r.w + 18, r.h + 18, shadow);
        p.box(r.x, r.y, r.w, r.h,
            !section.enabled ? RGB(48, 37, 30)
                : pack.stock ? RGB(92, 50, 40)
                             : RGB(83, 71, 52));
        for (int i = 0; i < 7; ++i) {
            const int level = 26 + i * 6;
            const auto shade = RGB(level, level - 4, level - 10);
            p.box(r.x + i * 2, r.y + i * 2, r.w - i * 4, 3, shade);
            p.box(r.x + i * 2, r.y + i * 2, 3, r.h - i * 4, shade);
        }
        cells(r, bay.pitch);
        if (!section.enabled)
            p.stamp(r.x, r.y + r.h / 2, r.w, 32, L"LOCKED", rim);
    }

    // Faded seam intersections mark exact cells on the lining. Worn cloth
    // still shows between the contents and the wall of each well.
    void cells(const PackRect& r, int pitch) {
        constexpr COLORREF seam = RGB(45, 37, 26);
        const int right = r.x + r.w, bottom = r.y + r.h;
        for (int y = r.y; y <= bottom; y += pitch) {
            if (y > r.y && y < bottom) {
                p.stroke(r.x, y, right, y, 5, seam);
                p.stroke(r.x, y + 3, right, y + 3, 2, rim);
            }
            for (int x = r.x; x <= right; x += pitch) {
                if (y == r.y && x > r.x && x < right) {
                    p.stroke(x, r.y, x, bottom, 5, seam);
                    p.stroke(x + 3, r.y, x + 3, bottom, 2, rim);
                }
                if (pitch >= 38)
                    crossStitch(x, y);
            }
        }
    }

    void crossStitch(int x, int y) {
        p.stroke(x - 6, y - 5, x + 6, y + 5, 3, RGB(152, 126, 86));
        p.stroke(x - 6, y + 5, x + 6, y - 5, 3, RGB(126, 107, 81));
    }

    void billOfSale() {
        agedSheet(p, {62, 98, 570, 816}, RGB(38, 24, 18));
        agedSheet(p, {54, 86, 570, 816}, sheet);
        for (float y : {198.f, 642.f})
            penLine(p, {82, y}, {598, y}, 5, faded);
        p.fit(82, 104, 514, 84, wide(trade->title.c_str()), 62, 34, oxide, DT_VCENTER);
        const bool mine = !s.lot.name.empty();
        const Lot lot = mine ? s.lot : lotOnShelf();
        if (lot.name.empty())
            p.fit(82, 232, 514, 360,
                trade->paid ? L"Carry goods from one side to the other to buy or sell."
                            : L"Carry goods from one side to the other.",
                50, 34, faded, DT_VCENTER);
        else
            billEntry(lot, mine);
        if (trade->serial)
            p.fit(82, 662, 514, 70, tradeWord(*trade), 46, 28, trade->result ? oxide : moss,
                DT_VCENTER);
        if (trade->paid) {
            p.text(82, 752, 514, 56, L"You    " + cats(trade->myMoney), 44, ink);
            p.text(82, 816, 514, 56, L"They   " + cats(trade->theirMoney), 44, faded);
        }
    }

    Lot lotOnShelf() const {
        if (!item)
            return {};
        return {item->name, item->width, item->height, item->quantity, price.value_or(-1)};
    }

    void billEntry(const Lot& lot, bool mine) {
        p.fit(82, 222, 514, 170, wide(lot.name.c_str()), 58, 34, ink, DT_VCENTER);
        std::wstring size = dimensions(lot.width, lot.height);
        if (lot.quantity > 1)
            size = std::to_wstring(lot.quantity) + (mine ? L" yours   " : L" here   ") + size;
        p.text(82, 398, 514, 60, size, 42, faded);
        if (lot.price >= 0)
            p.text(82, 474, 514, 120, cats(lot.price), 96,
                !mine && lot.price > trade->myMoney ? oxide : ink);
        else if (!trade->paid)
            p.text(82, 490, 514, 80, mine ? L"Yours to give" : L"Free to take", 52, ink);
    }

    void turnButton() {
        if (pack.pages <= 1)
            return;
        const bool hot = s.hover == Next && pack.lifted < 0;
        const wchar_t* caption = pack.stock ? L"NEXT"
            : pack.page + 1 == pack.pages   ? L"BAG"
            : pack.page + 2 == pack.pages   ? L"GEAR"
                                            : L"NEXT";
        leatherTag(p, {355, 962, 292, 74}, caption, 42, hot);
    }

    void menuButton() {
        if (pack.lifted < 0)
            p.stamp(355, 1070, 292, 34, L"FULL MENU", s.hover == Unpack ? amber : sand);
        else if (pack.pages > 1)
            p.stamp(355, 1070, 292, 34, L"AIM TO TURN", amber);
    }

    void closeButton() {
        const bool hot = s.hover == Stow;
        leatherTag(p, {1351, 10, 211, 76}, pack.stock ? L"CLOSE" : L"STOW", 44, hot);
    }

    void status() {
        if (state.overflow || !state.sectionCount)
            p.stamp(
                776, 530, 774, 46, state.overflow ? L"Use full menu" : L"Pack unavailable", sand);
        else if (s.receiving)
            p.stamp(766, 1056, 804, 48, handOverWord(), leaf);
        else if (item)
            itemStatus();
        else
            p.stamp(776, 1056, 774, 40,
                trade ? L"Carry goods across to trade" : L"Hold trigger to lift an item", sand);
    }

    const wchar_t* handOverWord() const {
        if (!trade || !trade->paid)
            return L"LET GO TO HAND OVER";
        return pack.stock ? L"LET GO TO SELL" : L"LET GO TO BUY";
    }

    void itemStatus() {
        auto name = wide(item->name);
        if (item->quantity > 1)
            name += L"  (" + std::to_wstring(item->quantity) + L")";
        p.stamp(766, 1055, 528, 50, name, sand);
        p.stamp(1296, 1055, 270, 44, itemFeedback(), feedbackColor());
    }

    bool held() const { return pack.lifted >= 0; }

    std::wstring itemFeedback() const {
        const bool settled = s.fit == okvr_pack::Fits || s.fit == okvr_pack::InHand;
        if (held() && !(price && settled))
            return s.hover == Next ? L"TURNING" : fitWord(s.fit);
        return price ? cats(*price) : dimensions(item->width, item->height);
    }

    COLORREF feedbackColor() const {
        if (!held() || s.hover == Next || s.fit == okvr_pack::Unchanged
            || s.fit == okvr_pack::InHand)
            return amber;
        return okvr_pack::allowed(s.fit) ? leaf : red;
    }

    // The unmeshed strip between the two leaves stores the ten stamps
    // sampled by the physical tally tabs, even while the pile is in hand.
    void tallyDigits() {
        p.box(tallyStrip - 1, 0, 38, 680, RGB(46, 34, 23));
        for (int digit = 0; digit < 10; ++digit)
            p.stamp(tallyStrip, 34 + digit * tallyPitch, 36, 51, std::to_wstring(digit),
                RGB(255, 226, 167));
    }
};
} // namespace

void drawLining(Plate& plate, const WristState& state) {
    Lining(plate, state).draw();
}
} // namespace okvr::art
