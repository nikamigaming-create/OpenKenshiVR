// SPDX-License-Identifier: GPL-3.0-or-later
// Leading squads from the campaign map: a piece is picked up and put down
// where its people should go.
#include "okvr/ui_space.hpp"

namespace okvr {
void UiSpace::openMap() {
    mapOpen_ = true;
    feel(pointerHand, Feel::Page);
    bookOpen_ = false;
    board_.keepInView(ownPiece);
    if (pulledKind_ == OKVR_SURFACE_BOOK)
        pulledKind_ = 0;
}

void UiSpace::closeMap() {
    mapOpen_ = false;
    board_.held = {};
    if (pulledKind_ == OKVR_SURFACE_MAP)
        pulledKind_ = 0;
}

void UiSpace::pressMap(unsigned key, OkvrFrameInput& input) {
    if (key >= PieceKey) {
        pickUp(key - PieceKey);
        return;
    }
    const unsigned chosen = company_.squad < OKVR_SQUADS ? company_.squad : ownPiece;
    switch (key) {
    case Stow:
        closeMap();
        return;
    case Squad:
        closeMap();
        bookOpen_ = true;
        bookPage_ = SquadPage;
        return;
    case MapNear:
        board_.look(board_.view().step + 1, chosen);
        return;
    case MapFar:
        board_.look(board_.view().step - 1, chosen);
        return;
    case BecomeKey: {
        const int picked = company_.candidate();
        Marks one;
        one.set(picked >= 0 ? picked : firstLiving(company_));
        askSquad(OKVR_SQUAD_BECOME, one, input);
        return;
    }
    }
    if (key >= MemberKey)
        pickUpPerson(key - MemberKey);
    else
        pressSquad(key, input);
}

// Touching a piece opens its squad in the legend. Yours stays on the table.
void UiSpace::pickUp(unsigned piece) {
    unsigned squad = piece;
    for (unsigned i = 0; piece == ownPiece && i < company_.roster->memberCount; ++i)
        if (company_.isOwner(i))
            squad = company_.roster->members[i].squad;
    if (squad >= company_.squads())
        return;
    if (company_.squad != squad)
        company_.open(squad);
    if (piece == ownPiece)
        return;
    MapBoard::Held& held = board_.held;
    held = {};
    held.piece = piece;
    held.hand = pointerHand;
    held.direct = touched_ == OKVR_MAP_ID;
    held.over = board_.placeOf(piece);
    for (const unsigned i : company_.people(squad))
        held.who[i] = !company_.isOwner(i);
    feel(pointerHand, Feel::Lift);
}

void UiSpace::pickUpPerson(unsigned member) {
    if (company_.isOwner(member))
        return;
    MapBoard::Held& held = board_.held;
    held = {};
    held.piece = lonePiece;
    held.member = int(member);
    held.who = company_.picked[member] ? company_.picked : Marks().set(member);
    held.hand = pointerHand;
    held.over = {float(pointer.x), float(pointer.y)};
}

void UiSpace::carryPiece(OkvrFrameInput& input) {
    MapBoard::Held& held = board_.held;
    if (!held)
        return;
    const auto map = panels.find(OKVR_MAP_ID);
    const bool usable = signals_.enabled && map != panels.end() && target == map->first
        && unsigned(pointerHand) == held.hand;
    if (usable && pointer.hover)
        held.over = {float(pointer.x), float(pointer.y)};
    if (usable && (pointer.held & UseButton)) {
        input.uiInteractionActive = 1;
        hangPiece(map->second.surface, input);
        return;
    }
    const MapBoard::Held dropped = held;
    held = {};
    // Losing the controller lets go as well, but gives no order.
    if (usable && pointer.hover && !triggerPulled(input.hands[dropped.hand]))
        putDown(dropped, input);
}

// Pinched pieces hang from the fingers. Others float above the place aimed at.
void UiSpace::hangPiece(const UiSurface& sheet, const OkvrFrameInput& input) {
    constexpr float floating = .05f, belowFingers = .052f;
    MapBoard::Held& held = board_.held;
    held.height = floating;
    Pose grip;
    if (!held.direct || !contacts_.grip(input, held.hand, grip))
        return;
    float height = 0;
    MapBoard::below(sheet, compose(grip, {graspPoint(held.hand), {}}).position, height);
    held.height = std::clamp(height - belowFingers - board_.land()->riseAt(held.over), 0.f, .25f);
}

void UiSpace::putDown(const MapBoard::Held& dropped, OkvrFrameInput& input) {
    const SheetPoint at{float(pointer.x), float(pointer.y)};
    const bool person = dropped.member >= 0;
    if (person && keyAt(panels.at(target), pointer.x, pointer.y) == MemberKey + dropped.member) {
        company_.picked.flip(dropped.member);
        return;
    }
    constexpr float stir = 26; // Less than this was only a look at the piece.
    if (!person && apart(at, board_.placeOf(dropped.piece)) < stir)
        return;
    if (!landBox.contains(pointer.x, pointer.y))
        return;
    if (board_.pieceAt(at) == ownPiece) {
        askSquad(OKVR_SQUAD_ORDER, dropped.who, input);
        input.squadRequest.order = OKVR_ORDER_FOLLOW;
        input.squadRequest.on = 1;
    } else {
        askSquad(OKVR_SQUAD_SEND, dropped.who, input);
        const MapView& view = board_.land()->view;
        input.squadRequest.x = view.worldX(at);
        input.squadRequest.z = view.worldZ(at);
    }
    input.uiInteractionActive = 1;
    input.gearHand = dropped.hand;
    feel(dropped.hand, Feel::Tap);
}
} // namespace okvr
