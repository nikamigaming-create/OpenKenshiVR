// SPDX-License-Identifier: GPL-3.0-or-later
// Leading the squad from the journal: picking people, giving them orders,
// and carrying a name plate over to another squad.
#include "okvr/ui_space.hpp"

namespace okvr {
void UiSpace::askSquad(OkvrSquadAct act, const Marks& who, OkvrFrameInput& input) const {
    OkvrSquadRequest& request = input.squadRequest;
    request.company = company_.roster->company;
    request.act = act;
    request.squad = company_.squad;
    for (unsigned i = 0; i < who.size(); ++i)
        if (who[i])
            request.members[i / 32] |= 1u << i % 32;
}

void UiSpace::pressSquad(unsigned key, OkvrFrameInput& input) {
    const auto turn = [](unsigned& spread, size_t entries, unsigned perSpread) {
        spread = (spread + 1) * perSpread < entries ? spread + 1 : 0;
    };
    if (key == SquadTabKey + company_.squads())
        company_.carryPicked(); // Letting go here forms their squad.
    else if (key >= SquadTabKey)
        company_.open(key - SquadTabKey);
    else if (key >= MemberKey)
        company_.carried = int(key - MemberKey);
    else if (key == MorePeople)
        turn(company_.peopleSpread, company_.people(company_.squad).size(), peopleRows);
    else if (key == MoreSquads)
        turn(company_.squadSpread, company_.tabs(), squadTabs);
    else if (key == BecomeKey)
        askSquad(OKVR_SQUAD_BECOME, company_.picked, input);
    else if (key == DisbandKey)
        askSquad(OKVR_SQUAD_DISBAND, {}, input);
    else {
        const unsigned order = key - OrderKey;
        askSquad(OKVR_SQUAD_ORDER, company_.ordered(), input);
        input.squadRequest.order = order;
        input.squadRequest.on = !company_.allHave(order);
    }
}

// A plate stays in the hand while the trigger is held. Losing the page, the
// controller or the headset's attention lets it go over nothing.
void UiSpace::carryPlate(OkvrFrameInput& input) {
    if (company_.carried < 0)
        return;
    const auto book = panels.find(target);
    const auto& hand = input.hands[pointerHand];
    const auto& signals = signals_.hands[pointerHand];
    const bool overBook = signals_.enabled && pointer.hover && book != panels.end()
        && book->second.is(OKVR_SURFACE_BOOK) && bookPage_ == SquadPage && signals.aimUsable
        && signals.gripUsable && hand.trigger >= 0 && hand.trigger <= 1 && !hand.primary;
    if (overBook && (pointer.held & UseButton)) {
        input.uiInteractionActive = 1;
        return;
    }
    const bool released = overBook && (signals.previousButtons & UseButton) && !triggerPulled(hand);
    letGoOfPlate(released ? keyAt(book->second, pointer.x, pointer.y) : 0, input);
    company_.carried = -1;
}

// Back on its own place the plate marks the person. Anywhere else but on a
// squad it changes nothing.
void UiSpace::letGoOfPlate(unsigned over, OkvrFrameInput& input) {
    const unsigned member = unsigned(company_.carried);
    if (over == MemberKey + member && !company_.isOwner(member))
        company_.picked.flip(member);
    if (over < SquadTabKey || over >= SquadKeysEnd)
        return;
    askSquad(OKVR_SQUAD_MOVE, company_.moving(), input);
    input.squadRequest.squad = over - SquadTabKey;
    input.uiInteractionActive = 1;
    input.gearHand = pointerHand;
    feel(pointerHand, Feel::Drop);
}
} // namespace okvr
