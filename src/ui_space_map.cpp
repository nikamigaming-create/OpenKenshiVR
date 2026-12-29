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
        pickUp(key - PieceKey, input.hands[pointerHand]);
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
    case MapPin:
        board_.held = {};
        board_.held.marking = true;
        board_.held.hand = pointerHand;
        return;
    case MapClear:
        board_.pin.reset();
        feel(pointerHand, Feel::Loosened);
        return;
    case MorePeople:
        if (++company_.mapSpread * mapRows >= company_.people(company_.squad).size())
            company_.mapSpread = 0;
        return;
    case BecomeKey: {
        const int picked = mapCandidate(company_);
        if (picked >= 0)
            askSquad(OKVR_SQUAD_BECOME, Marks().set(picked), input);
        return;
    }
    }
    if (key >= MemberKey)
        pickUpPerson(key - MemberKey);
    else
        pressSquad(key, input);
}

// Touching a piece opens its squad in the legend. Yours stays on the table.
void UiSpace::pickUp(unsigned piece, const OkvrHandInput& hand) {
    unsigned squad = piece;
    const unsigned count = std::min(company_.roster->memberCount, OKVR_MEMBERS);
    for (unsigned i = 0; piece == ownPiece && i < count; ++i)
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
    held.squad = squad;
    held.hand = pointerHand;
    held.direct = touched_ == OKVR_MAP_ID;
    held.over = board_.placeOf(piece);
    // A ray aimed at a raised head can hit the paper well behind the piece.
    // Remember that point too, so an unmoved trigger tap never gives an order.
    const UiSurface& sheet = panels.at(OKVR_MAP_ID).surface;
    const Pose ray = uiPose(hand.aim);
    const float distance = held.direct ? -1.f : uiHit(sheet, ray);
    if (distance > 0) {
        float height;
        held.pressed = MapBoard::below(sheet,
            ray.position + rotate(ray.orientation, {0, 0, -distance}), height);
    }
    for (const unsigned i : company_.people(squad))
        held.who[i] = !company_.isOwner(i);
    feel(pointerHand, Feel::Lift);
}

void UiSpace::pickUpPerson(unsigned member) {
    if (company_.isOwner(member) || company_.roster->members[member].dead)
        return;
    MapBoard::Held& held = board_.held;
    held = {};
    held.piece = lonePiece;
    held.squad = company_.squad;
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
    const auto& hand = input.hands[held.hand];
    const auto& signals = signals_.hands[held.hand];
    const bool usable = signals_.enabled && map != panels.end() && target == map->first
        && unsigned(pointerHand) == held.hand && signals.aimUsable && signals.gripUsable
        && (!held.direct || touched_ == OKVR_MAP_ID) && !board_.changingView()
        && hand.trigger >= 0 && hand.trigger <= 1 && !hand.primary;
    if (usable && pointer.hover)
        held.over = {float(pointer.x), float(pointer.y)};
    held.intent = usable && pointer.hover ? dropIntent(held) : MapIntent::Cancel;
    if (usable && (pointer.held & UseButton)) {
        input.uiInteractionActive = 1;
        if (!held.marking)
            hangPiece(map->second.surface, input);
        return;
    }
    const MapBoard::Held dropped = held;
    held = {};
    // Losing the controller lets go as well, but gives no order.
    if (usable && pointer.hover && (signals.previousButtons & UseButton) && !triggerPulled(hand))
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

MapIntent UiSpace::dropIntent(const MapBoard::Held& held) const {
    if (held.member >= 0 && keyAt(panels.at(target), pointer.x, pointer.y) == MemberKey + held.member)
        return MapIntent::Select;
    if (!landBox.contains(pointer.x, pointer.y))
        return MapIntent::Cancel;
    if (held.marking)
        return MapIntent::Mark;
    constexpr float stir = 26;
    if (held.member < 0 && (apart(held.over, board_.placeOf(held.piece)) < stir
                               || (held.pressed && apart(held.over, *held.pressed) < stir)))
        return MapIntent::Select;
    return board_.pieceAt(held.over) == ownPiece ? MapIntent::Follow : MapIntent::Walk;
}

void UiSpace::putDown(const MapBoard::Held& dropped, OkvrFrameInput& input) {
    if (dropped.intent == MapIntent::Mark) {
        board_.pin = board_.destination(dropped.over);
        feel(dropped.hand, Feel::Wood);
        return;
    }
    if (dropped.intent == MapIntent::Select && dropped.member >= 0) {
        company_.picked.flip(dropped.member);
        return;
    }
    if (dropped.intent != MapIntent::Walk && dropped.intent != MapIntent::Follow)
        return;
    if (dropped.intent == MapIntent::Follow) {
        askSquad(OKVR_SQUAD_ORDER, dropped.who, input);
        input.squadRequest.order = OKVR_ORDER_FOLLOW;
        input.squadRequest.on = 1;
    } else {
        askSquad(OKVR_SQUAD_SEND, dropped.who, input);
        const MapView& view = board_.land()->view;
        input.squadRequest.x = view.worldX(dropped.over);
        input.squadRequest.z = view.worldZ(dropped.over);
    }
    input.uiInteractionActive = 1;
    input.gearHand = dropped.hand;
    feel(dropped.hand, Feel::Tap);
}
} // namespace okvr
