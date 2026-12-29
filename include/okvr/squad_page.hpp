// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "game_bridge.h"
#include "pack_rules.hpp"
#include "slate.hpp"
#include <algorithm>
#include <bitset>
#include <memory>
#include <vector>

// The journal's squad spread. The left leaf lists the people of one squad.
// The right leaf holds the orders they can be given, and every squad as a
// tab to open or to drop a name plate on.
namespace okvr {
static_assert(OKVR_MEMBERS % 32 == 0, "Marks fill whole words of a request");
using Marks = std::bitset<OKVR_MEMBERS>;

// Keys carry the index they stand for in the roster.
enum SquadKey : unsigned {
    OrderKey = 50,
    BecomeKey = 60,
    DisbandKey,
    MorePeople,
    MoreSquads,
    MemberKey = 100,
    SquadTabKey = MemberKey + OKVR_MEMBERS,
    SquadKeysEnd = SquadTabKey + OKVR_SQUADS + 1
};

constexpr unsigned peopleRows = 6, squadTabs = 8;

inline SlateBox memberBox(unsigned row) {
    return {46, 148 + int(row) * 100, 620, 92};
}

// One box for each order, and one more to become somebody.
inline SlateBox orderBox(unsigned i) {
    return {771 + int(i % 2) * 314, 148 + int(i / 2) * 92, 306, 84};
}

inline SlateBox squadBox(unsigned i) {
    return {771 + int(i % 2) * 314, 486 + int(i / 2) * 66, 306, 58};
}

constexpr SlateBox mapKeyBox{948, 420, 208, 62}, mapCardBox{46, 530, 620, 204},
    morePeopleBox{436, 42, 230, 66}, moreSquadsBox{1171, 424, 220, 56},
    disbandBox{46, 300, 620, 92};

// The roster as it lies open: which squad, who is picked, and whose name
// plate is in the hand.
struct SquadView {
    std::shared_ptr<const OkvrRosterState> roster;
    unsigned squad{}, peopleSpread{}, squadSpread{}, mapSpread{};
    Marks picked;
    int carried = -1;

    bool operator==(const SquadView& b) const {
        return roster == b.roster && squad == b.squad && peopleSpread == b.peopleSpread
            && squadSpread == b.squadSpread && mapSpread == b.mapSpread && picked == b.picked
            && carried == b.carried;
    }

    // Vitals can change while the same names are still under the pointer.
    bool sameList(const SquadView& b) const {
        const bool same = roster == b.roster
            || (roster && b.roster && roster->company == b.roster->company
                && okvr_pack::same(roster->owner, b.roster->owner));
        return same && squad == b.squad && peopleSpread == b.peopleSpread
            && squadSpread == b.squadSpread && mapSpread == b.mapSpread && picked == b.picked;
    }

    bool isOwner(unsigned member) const {
        return okvr_pack::same(roster->members[member].key, roster->owner);
    }

    std::vector<unsigned> people(unsigned of) const {
        std::vector<unsigned> found;
        for (unsigned i = 0; roster && i < std::min(roster->memberCount, OKVR_MEMBERS); ++i)
            if (roster->members[i].squad == of)
                found.push_back(i);
        return found;
    }

    unsigned squads() const { return roster ? std::min(roster->squadCount, OKVR_SQUADS) : 0; }

    bool mapCard() const { return squad < squads() && people(squad).size() <= 3; }

    bool solo() const {
        return squad == 0 && squads() == 1 && roster->memberCount == 1
            && roster->members[0].squad == squad && isOwner(0);
    }

    SlateBox tabBox(unsigned i) const {
        auto box = squadBox(i);
        if (solo())
            box.y += 198;
        return box;
    }

    // Every squad, and an empty tab while another one may be formed.
    unsigned tabs() const { return squads() + (roster && squads() < roster->squadLimit); }

    // Who an order goes to: those picked, or else the whole open squad.
    Marks ordered() const {
        if (picked.any())
            return picked;
        Marks everyone;
        for (const unsigned i : people(squad))
            everyone[i] = !isOwner(i);
        return everyone;
    }

    bool allHave(unsigned order) const {
        const Marks marks = ordered();
        for (unsigned i = 0; i < marks.size(); ++i)
            if (marks[i] && !(roster->members[i].orders >> order & 1))
                return false;
        return marks.any();
    }

    // The one person whose body can be taken, or none.
    int candidate() const {
        for (unsigned i = 0; picked.count() == 1 && i < picked.size(); ++i)
            if (picked[i] && !roster->members[i].dead)
                return int(i);
        return -1;
    }

    // Takes the plates of those picked in the hand, by the first of them.
    void carryPicked() {
        for (carried = 0; !picked[carried];)
            ++carried;
    }

    // Who moves with the plate in the hand.
    Marks moving() const {
        Marks marks;
        if (carried < 0 || picked[carried])
            return carried < 0 ? marks : picked;
        return marks.set(carried);
    }

    bool accepts(unsigned tab) const {
        if (carried < 0 || tab >= tabs())
            return false;
        return tab == squads()
            || (tab != roster->members[carried].squad
                && people(tab).size() + moving().count() <= roster->squadRoom);
    }

    void open(unsigned which) {
        squad = which;
        peopleSpread = mapSpread = 0;
        picked.reset();
    }

    // Marks count in one company. Another one opens at a squad that exists.
    void regroup() {
        carried = -1;
        unsigned which = squad;
        for (unsigned i = 0; which >= squads() && i < std::min(roster->memberCount, OKVR_MEMBERS);
            ++i)
            if (isOwner(i))
                which = roster->members[i].squad;
        if (squadSpread * squadTabs >= tabs())
            squadSpread = 0;
        open(which < squads() ? which : 0);
    }

    unsigned hit(int x, int y) const {
        const auto here = people(squad);
        for (unsigned row = 0; row < peopleRows; ++row) {
            const size_t i = peopleSpread * peopleRows + row;
            if (memberBox(row).contains(x, y) && i < here.size())
                return MemberKey + here[i];
        }
        if (here.size() > peopleRows && morePeopleBox.contains(x, y))
            return MorePeople;
        if (here.empty() && squads() > 1 && disbandBox.contains(x, y))
            return DisbandKey;
        if (tabs() > squadTabs && moreSquadsBox.contains(x, y))
            return MoreSquads;
        for (unsigned order = 0; order < OKVR_ORDERS; ++order)
            if (orderBox(order).contains(x, y))
                return ordered().any() ? OrderKey + order : 0;
        if (orderBox(OKVR_ORDERS).contains(x, y))
            return candidate() >= 0 ? BecomeKey : 0;
        return tabHit(x, y);
    }

private:
    // While a plate is carried, only a squad which takes it answers. The empty
    // tab is for whoever is picked.
    unsigned tabHit(int x, int y) const {
        for (unsigned cell = 0; cell < squadTabs; ++cell) {
            const unsigned tab = squadSpread * squadTabs + cell;
            if (tabBox(cell).contains(x, y))
                return (carried < 0 ? tab < squads() + picked.any() : accepts(tab))
                    ? SquadTabKey + tab
                    : 0;
        }
        return 0;
    }
};
} // namespace okvr
