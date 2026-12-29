// SPDX-License-Identifier: GPL-3.0-or-later
// What the two hands do: point, touch, pull gear off the body, move panels
// and press keys. Each frame ends in requests which the game may still refuse.
#include "okvr/ui_space.hpp"

namespace okvr {
namespace {
constexpr float farthestAim = 11; // Beyond any ray hit

void clearRequests(OkvrFrameInput& input) {
    input.packMove = input.tradeMove = {};
    input.packHeldMask = input.tradeMode = 0;
    input.slateRevision = 0;
    input.slateLine = input.slateDismiss = input.speedRequest = 0;
    input.squadRequest = {};
    input.uiResting = input.wristAction = input.wristWasOpen = input.gearHand = 0;
    input.uiEventCount = 0;
}

// A grab loop can be caught from either side with a sideways controller.
bool nearLoop(const UiSurface& s, Pose grip, unsigned hand) {
    if (!uiSurfaceValid(s))
        return false;
    const Vec3 palm = relativePose(s.pose, compose(grip, {graspPoint(hand), {}})).position;
    const float tolerance = .023f + 35 * s.widthMeters / packWidth;
    for (unsigned side = 0; side < 2; ++side)
        for (int i = 2; i <= 14; ++i) {
            const auto p = packLoop(side, i / 16.f);
            const auto point = packPoint(p.x, p.y, p.z);
            const Vec3 d = palm
                - Vec3{point.x * s.widthMeters, point.y * s.heightMeters, point.z * s.widthMeters};
            if (gearDot(d, d) < tolerance * tolerance)
                return true;
        }
    return false;
}

// Project normal to each leaf at the pinch point. A short probe crosses the
// finger pad, so the controller can face sideways.
bool touchLeaf(const UiSpace::Panel& p, bool flap, Vec3 tip, bool holding, Pose& probe) {
    const auto& s = p.surface;
    const float spine = (float(packSpine) / packWidth - .5f) * s.widthMeters;
    const Pose face = flap ? compose(s.pose, {{spine, 0, 0}, yaw(flapAngle)}) : s.pose;
    const Vec3 at = rotate(conjugate(face.orientation), tip - face.position);
    const float reach = std::clamp(.1f * s.widthMeters, .045f, .14f);
    if (at.z < -.012f || at.z > reach)
        return false;
    const float front = std::max(.12f * s.widthMeters, at.z + .02f);
    const Pose aim = compose(face, {{at.x, at.y, front}, {}});
    int u = 0, v = 0;
    if (!packProjection(s.pose, s.widthMeters, aim, flap, u, v))
        return false;
    if (!holding && p.layout->itemAt(u, v) < 0)
        return false;
    const float hit = uiHit(s, aim);
    if (hit < 0)
        return false;
    // Only raised goods and real keeper bands start a touch lift. The entire
    // rectangular footprint remains valid for aiming.
    const float height = front - hit;
    if (!holding && (height < .0001f || std::abs(at.z - height) > .017f))
        return false;
    probe = aim;
    return true;
}

bool touchPack(const UiSpace::Panel& p, Vec3 tip, bool holding, Pose& probe) {
    return uiSurfaceValid(p.surface) && p.surface.mesh
        && (touchLeaf(p, false, tip, holding, probe) || touchLeaf(p, true, tip, holding, probe));
}

uint32_t nativeEvent(UiEventKind kind) {
    switch (kind) {
    case UiEventKind::Down:
        return OKVR_UI_DOWN;
    case UiEventKind::Up:
        return OKVR_UI_UP;
    case UiEventKind::Scroll:
        return OKVR_UI_SCROLL;
    default:
        return OKVR_UI_MOVE;
    }
}
} // namespace

void UiSpace::input(OkvrFrameInput& input, float seconds) {
    clearRequests(input);
    felt = Feel::Nothing;
    swingBracers(seconds);
    signals_.sample(input);
    if (!signals_.enabled)
        lift_ = {};

    const int lastPointer = pointerHand;
    releasePulled();
    catchLoop(input);
    Aim aims[2];
    for (unsigned hand = 0; hand < 2; ++hand) {
        aims[hand].ray = uiPose(input.hands[hand].aim);
        touch(input, hand, aims[hand]);
        point(hand, aims[hand]);
    }
    continueInspecting();
    inspectWrist(aims);
    reachForGear(input, aims);
    choosePointer(input, aims);

    const Aim& aim = aims[pointerHand];
    touched_ = aim.touching ? aim.panel : 0;
    movePanels(input, aim, seconds);
    const auto found = panels.find(target);
    Panel* const p = found != panels.end() ? &found->second : nullptr;
    movePointer(p, input, aim, lastPointer != pointerHand, seconds);
    const bool custom = p && p->custom();
    if (!custom || !(pointer.held & UseButton))
        pressedKey_ = 0;
    if (custom)
        pressKeys(*p, input, aim.ray);
    else if (!input.wristAction)
        forwardToGame(input);
    // The left face button brings the journal to hand, open where it was left.
    // It waits for a trade to finish, whose two cases fill the space in front.
    if (signals_.journalPressed && !pointer.captured && !manipulating()
        && panels.count(OKVR_WRIST_ID) && (bookOpen_ || !trading_)) {
        toggleJournal();
        feel(0, Feel::Leather);
    }
    updateLift(input, aim, seconds);
    carryPlate(input);
    carryPiece(input);
    if (board_.advance(seconds) && mapOpen_)
        feel(pointerHand, Feel::Wood);
    if (lift_.id)
        input.packHeldMask = 1u << lift_.hand;
    wasCustom_ = custom;
    input.snapDegrees = options().snapDegrees;
}

unsigned UiSpace::keyAt(const Panel& p, int x, int y) const {
    if (p.physical())
        return packHit(x, y, p.layout.get());
    if (p.is(OKVR_SURFACE_SLATE))
        return p.sheet->hit(x, y);
    if (p.is(OKVR_SURFACE_BOOK))
        return bookHit(x, y, bookPage_, company_);
    if (p.is(OKVR_SURFACE_MAP)) {
        if (board_.changingView() && landBox.contains(x, y))
            return 0;
        const unsigned piece = board_.pieceAt({float(x), float(y)});
        return piece < pieceCount
            ? PieceKey + piece
            : mapHit(x, y, board_.view().step, company_, board_.pin.has_value());
    }
    return wristHit(x, y);
}

void UiSpace::releasePulled() {
    if (!pulledKind_)
        return;
    const auto& hand = signals_.hands[pulledHand_];
    const bool lost = !signals_.enabled || !hand.gripUsable;
    if (lost)
        lift_ = {};
    if (lost || !hand.squeezed)
        supported_ = pulledKind_ = 0;
}

void UiSpace::catchLoop(const OkvrFrameInput& input) {
    if (!handsFree())
        return;
    for (unsigned hand = 0; hand < 2; ++hand) {
        Pose grip;
        if (!signals_.freshGrip(hand) || !contacts_.grip(input, hand, grip))
            continue;
        for (auto& pair : panels)
            if (pair.second.physical() && nearLoop(pair.second.surface, grip, hand)) {
                support(pair.second, hand, grip);
                return;
            }
    }
}

// Only the supporting hand is reserved. The other hand can still turn pages
// and pack items while the bag is being steadied.
void UiSpace::support(Panel& p, unsigned hand, Pose grip) {
    supported_ = p.surface.id;
    pulledKind_ = p.kind;
    pulledHand_ = hand;
    pointerHand = 1 - hand;
    supportOffset_ =
        relativePose(compose(grip, {graspPoint(hand), {}}), p.surface.pose, p.surface.widthMeters);
    p.pulledVisible = true;
    target = 0;
    feel(hand, Feel::Leather);
}

// Fingertips on the goods take the place of the ray.
void UiSpace::touch(const OkvrFrameInput& input, unsigned hand, Aim& aim) const {
    const auto& signals = signals_.hands[hand];
    if (!signals_.enabled || grabbed_ || inspectedWrist_ || !signals.gripUsable
        || !signals.aimUsable || (pulledKind_ && hand == pulledHand_))
        return;
    const bool piece = board_.held && board_.held.direct && hand == board_.held.hand;
    const bool holding = piece || (lift_.id && lift_.direct && hand == lift_.hand);
    if (!holding && (pointer.captured || signals.squeezed))
        return;
    Pose grip;
    if (!contacts_.grip(input, hand, grip))
        return;
    const Vec3 tip = compose(grip, {graspPoint(hand), {}}).position;
    for (const auto& pair : panels) {
        const Panel& p = pair.second;
        if (p.is(OKVR_SURFACE_MAP) && p.surface.visible && touchMap(p, tip, piece, aim.ray)) {
            aim.panel = pair.first;
            aim.hit = aim.touching = true;
            return;
        }
        if (p.physical() && p.layout && p.surface.visible && touchPack(p, tip, holding, aim.ray)) {
            aim.panel = pair.first;
            aim.hit = aim.touching = true;
            return;
        }
    }
}

// Fingertips at a piece take hold of it. What they hold stays above the sheet.
bool UiSpace::touchMap(const Panel& p, Vec3 tip, bool holding, Pose& probe) const {
    if (holding) {
        float height = 0;
        probe = MapBoard::above(p.surface, MapBoard::below(p.surface, tip, height));
        return true;
    }
    const unsigned piece = board_.pieceTouched(p.surface, tip);
    if (piece == pieceCount)
        return false;
    probe = MapBoard::above(p.surface, board_.placeOf(piece));
    return true;
}

// How far along the ray a panel is, or -1, and which piece on the map is met
// before its paper.
float UiSpace::reach(const Panel& p, Pose ray, unsigned& piece) const {
    const float sheet = uiHit(p.surface, ray, true);
    if (!p.is(OKVR_SURFACE_MAP) || !p.surface.visible || board_.held)
        return sheet;
    float before = 0;
    const unsigned standing = board_.pieceAlong(p.surface, ray, before);
    if (standing == pieceCount || (sheet >= 0 && sheet < before))
        return sheet;
    piece = standing;
    return before;
}

// The nearest panel along the ray. Straps, the spine and rims occlude
// windows. A grip can move a loose object by its shell. A trigger only hits
// ink, widgets, or one of the colored index tabs.
void UiSpace::point(unsigned hand, Aim& aim) const {
    if (!signals_.enabled || !signals_.hands[hand].aimUsable || aim.touching
        || (pulledKind_ && hand == pulledHand_))
        return;
    // A direct grip can return only by contact. Never reinterpret a withdrawn
    // hand as a distance drop through a different section.
    if (lift_.id && lift_.direct && hand == lift_.hand)
        return;
    if (board_.held && board_.held.direct && hand == board_.held.hand)
        return;
    unsigned piece = pieceCount;
    const bool answering = panels.count(OKVR_SLATE_ID) != 0;
    float nearest = farthestAim;
    for (const auto& pair : panels) {
        const Panel& p = pair.second;
        if (p.attached() || p.is(OKVR_SURFACE_SPEECH))
            continue;
        // While somebody is waiting for an answer the bracers only show.
        if (p.is(OKVR_SURFACE_WRIST) && (hand == p.arm || answering))
            continue;
        unsigned standing = pieceCount;
        const float distance = reach(p, aim.ray, standing);
        if (distance >= 0 && distance < nearest) {
            nearest = distance;
            piece = standing;
            aim.panel = pair.first;
            aim.hit = true;
        }
    }
    // Pointing at a piece is pointing at the place it stands on.
    if (piece < pieceCount)
        aim.ray = MapBoard::above(panels.at(aim.panel).surface, board_.placeOf(piece));
}

// The board is either out or put away, and snaps quickly from one to the other.
void UiSpace::swingBracers(float seconds) {
    constexpr float swingSeconds = .18f;
    for (auto& pair : panels) {
        Panel& p = pair.second;
        const float before = p.unfolded, step = seconds / swingSeconds;
        p.unfolded = std::clamp(before + (p.presented ? step : -step), 0.f, 1.f);
        if (before < 1 && p.unfolded == 1)
            feel(p.arm, Feel::Buckled);
    }
}

void UiSpace::continueInspecting() {
    if (!inspectedWrist_)
        return;
    const auto found = panels.find(inspectedWrist_);
    if (found != panels.end() && signals_.enabled) {
        const Panel& p = found->second;
        if (p.is(OKVR_SURFACE_WRIST) && p.surface.visible && signals_.hands[p.arm].gripUsable
            && signals_.hands[p.arm].squeezed && signals_.hands[1 - p.arm].aimUsable)
            return;
    }
    inspectedWrist_ = 0;
}

// Closing the hand of an arm which the other one points at reads its bracer.
void UiSpace::inspectWrist(const Aim (&aims)[2]) {
    if (!handsFree())
        return;
    for (unsigned arm = 0; arm < 2; ++arm) {
        const Aim& other = aims[1 - arm];
        if (signals_.freshGrip(arm) && other.hit && panels.at(other.panel).is(OKVR_SURFACE_WRIST)) {
            inspectedWrist_ = other.panel;
            pointerHand = 1 - arm;
            return;
        }
    }
}

// Pull at the same-side shoulder for a pack or the sternum for a guide. An
// already-held grip crossing a pocket is deliberately inert, and so is a hand
// with a drawn weapon: its grip arms a swing, and a backswing passes both.
void UiSpace::reachForGear(OkvrFrameInput& input, const Aim (&aims)[2]) {
    const Pose head = uiPose(input.head);
    if (!handsFree() || !uiPoseValid(head) || !panels.count(OKVR_WRIST_ID)
        || !panels.count(OKVR_RIGHT_WRIST_ID))
        return;
    for (unsigned hand = 0; hand < 2; ++hand) {
        const bool armed = weaponDrawn_ && hand == 1;
        if (!signals_.freshGrip(hand) || signals_.hands[hand].buttons || armed)
            continue;
        const Pocket pocket = pocketAt(head, uiPose(input.hands[hand].grip), hand);
        if (pocket == Pocket::None)
            continue;
        // An open journal can stand in front of the chest.
        if (pocket == Pocket::Chest && aims[hand].hit
            && panels.at(aims[hand].panel).is(OKVR_SURFACE_BOOK))
            continue;
        if (pocket == Pocket::Shoulder)
            pullPack(input, hand);
        else
            pullJournal();
        pulledHand_ = hand;
        pointerHand = 1 - hand;
        target = 0;
        feel(hand, Feel::Leather);
        return;
    }
}

void UiSpace::pullPack(OkvrFrameInput& input, unsigned hand) {
    pulledKind_ = OKVR_SURFACE_PACK;
    packPage_ = 0;
    for (auto& pair : panels)
        if (pair.second.is(OKVR_SURFACE_PACK))
            pair.second.nativeView = pair.second.carried = false;
    if (!wrist.pack) {
        input.wristAction = OKVR_PACK;
        input.gearHand = hand;
        input.wristOwner = wristOwner_;
    }
}

void UiSpace::pullJournal() {
    pulledKind_ = OKVR_SURFACE_BOOK;
    bookOpen_ = true;
    for (auto& pair : panels)
        if (pair.second.is(OKVR_SURFACE_BOOK))
            pair.second.carried = false;
}

void UiSpace::choosePointer(const OkvrFrameInput& input, const Aim (&aims)[2]) {
    if (handsFree()) {
        const auto& left = signals_.hands[0];
        const auto& right = signals_.hands[1];
        // The right hand points, unless only the left one does or acts.
        const bool leftActs = left.buttons || signals_.freshGrip(0);
        if (aims[0].hit
            && (!aims[1].hit || leftActs
                || (panels.at(aims[0].panel).is(OKVR_SURFACE_WRIST) && !right.buttons)))
            pointerHand = 0;
        else if (aims[1].hit)
            pointerHand = 1;
        const Aim& aim = aims[pointerHand];
        Pose grip;
        if (aim.hit && signals_.freshGrip(pointerHand) && panels.at(aim.panel).handheld()
            && contacts_.grip(input, pointerHand, grip))
            support(panels.at(aim.panel), pointerHand, grip);
    }
    const Aim& aim = aims[pointerHand];
    if (!aim.hit) {
        if (!pointer.captured && !grabbed_)
            target = 0;
        return;
    }
    // Preserve cross-window drag within the native domain only.
    const auto held = panels.find(target);
    if (!pointer.captured
        || (held != panels.end() && !held->second.custom() && !panels.at(aim.panel).custom()))
        target = aim.panel;
}

void UiSpace::adjustHeld(Panel& p, const OkvrFrameInput& input, unsigned hand, float seconds) {
    const auto& signals = signals_.hands[hand];
    if (signals.buttons & ~signals.previousButtons & ContextButton) {
        p.carried = !p.carried;
        feel(hand, p.carried ? Feel::Buckled : Feel::Loosened);
    }
    const float stick = input.hands[hand].stickY;
    if (std::isfinite(stick) && std::abs(stick) > .3f && std::isfinite(seconds))
        p.zoom = std::clamp(
            p.zoom + std::clamp(seconds, 0.f, .05f) * std::clamp(stick, -1.f, 1.f), .5f, 2.5f);
}

void UiSpace::movePanels(const OkvrFrameInput& input, const Aim& aim, float seconds) {
    if (pulledKind_)
        for (auto& pair : panels)
            if (pair.second.pulledVisible && pulling(pair.second) && pair.second.custom())
                adjustHeld(pair.second, input, pulledHand_, seconds);
    const auto& signals = signals_.hands[pointerHand];
    const Pose grip = uiPose(input.hands[pointerHand].grip);
    if (grabbed_) {
        const auto found = panels.find(grabbed_);
        if (!signals_.enabled || !signals.gripUsable || !signals.squeezed
            || found == panels.end()) {
            grabbed_ = 0;
            return;
        }
        Panel& p = found->second;
        p.surface.pose = p.carriedPose = compose(grip, grabOffset_);
        p.world = space_.toWorld(p.surface.pose);
        adjustHeld(p, input, pointerHand, seconds);
    } else if (handsFree() && aim.hit && target && signals_.freshGrip(pointerHand)) {
        const Panel& p = panels.at(target);
        if (p.is(OKVR_SURFACE_WRIST))
            return;
        grabbed_ = target;
        grabOffset_ = relativePose(grip, p.surface.pose);
    }
}

void UiSpace::movePointer(
    const Panel* p, OkvrFrameInput& input, const Aim& aim, bool handoff, float seconds) {
    static const UiSurface nothing = [] {
        UiSurface s;
        s.visible = false;
        return s;
    }();
    const auto& hand = input.hands[pointerHand];
    const auto& signals = signals_.hands[pointerHand];
    const bool custom = p && p->custom();
    const bool ownArm = p && p->is(OKVR_SURFACE_WRIST) && unsigned(pointerHand) == p->arm;
    // VR gear has no context click, so its hand keeps A and X free.
    const uint32_t offered = custom ? UseButton : UseButton | ContextButton;
    const uint32_t buttons = signals.buttons & offered;

    UiPointerInput sample;
    sample.aim = aim.ray;
    sample.active = signals_.enabled && !grabbed_ && !ownArm && !input.wristAction;
    sample.focused = input.focused != 0;
    sample.tracked = signals.aimUsable;
    sample.buttons = buttons;
    sample.scroll = hand.stickY;
    sample.seconds = seconds;
    sample.previousButtons = signals.previousButtons;
    sample.handoff = signals_.wasEnabled && handoff;
    pointer = router_.update(p ? p->surface : nothing, sample);
    if (lift_.id && lift_.direct && !touched_)
        pointer.hover = false;

    input.uiTargetId = input.wristAction ? 0 : target;
    // Visibility only requests native pixels. Merely wearing the HUD or
    // leaving inventory open never captures locomotion.
    input.uiSurfaceVisible = 1;
    input.uiInteractionActive = pointer.hover || !handsFree() || (aim.hit && buttons);
    input.uiResting = custom && pointer.hover && handsFree() && !lift_.id && !buttons;
}

void UiSpace::pressKeys(Panel& p, OkvrFrameInput& input, Pose ray) {
    // Keep the panel in the way while its new layout is being painted.
    // Suppress only new presses, so an ongoing drag can still release.
    if (!p.controlsReady || (p.is(OKVR_SURFACE_SLATE) && p.art.slate != p.sheet))
        return;
    if ((p.is(OKVR_SURFACE_MAP) || (p.is(OKVR_SURFACE_BOOK) && bookPage_ == SquadPage))
        && !p.art.company.sameList(company_))
        return;
    if (p.is(OKVR_SURFACE_MAP) && (!p.art.map || p.art.map->land != board_.land()))
        return;
    for (const auto& event : pointer.events) {
        if (event.kind != UiEventKind::Down || event.value)
            continue;
        if (p.is(OKVR_SURFACE_BOOK) && pointer.tab) {
            bookPage_ = pointer.tab - 1;
            feel(pointerHand, Feel::Page);
            continue;
        }
        const unsigned key = keyAt(p, event.x, event.y);
        // A slate numbers its lines. Everywhere else this is the native HUD's key.
        const bool hudKey = key == OKVR_HUD && !p.is(OKVR_SURFACE_SLATE);
        if (!key || (hudKey && !wrist.hasHud))
            continue;
        pressedKey_ = key;
        const bool turns = key == Next || key == Previous || key == MapNear || key == MapFar
            || key == MorePeople || key == MoreSquads || key == Body || key == Squad
            || key == RoadTime || key == AdjustGear;
        const bool slate = p.is(OKVR_SURFACE_SLATE); // whose keys are its lines
        feel(pointerHand, turns && !slate ? Feel::Page : Feel::Tap);
        if (slate)
            pressSlate(p, key, input);
        else if (p.physical())
            pressContainer(p, key, input, ray);
        else if (p.is(OKVR_SURFACE_MAP))
            pressMap(key, input);
        else
            pressGuide(p, key, input);
    }
}

void UiSpace::pressSlate(const Panel& p, unsigned key, OkvrFrameInput& input) const {
    input.slateRevision = p.sheet->state.revision;
    if (key > OKVR_SLATE_LINES)
        input.slateDismiss = 1;
    else
        input.slateLine = key;
}

void UiSpace::pressContainer(Panel& p, unsigned key, OkvrFrameInput& input, Pose ray) {
    switch (key) {
    case Stow:
        input.uiTargetId = p.surface.captureId;
        if (p.is(OKVR_SURFACE_TRADE)) {
            input.tradeMode = OKVR_TRADE_CLOSE;
            break;
        }
        input.wristAction = OKVR_PACK;
        input.wristOwner = wristOwner_;
        input.wristWasOpen = 1;
        input.gearHand = 1 - pointerHand;
        if (pulling(p))
            pulledKind_ = 0;
        break;
    case Next:
        pageOf(p) = (pageOf(p) + 1) % p.layout->pages;
        break;
    case Unpack:
        p.nativeView = true;
        if (pulling(p))
            pulledKind_ = 0;
        break;
    case Take:
        beginLift(p, input.hands[pointerHand], ray);
        break;
    }
}

// The bracers and the journal share one set of keys.
void UiSpace::pressGuide(Panel& p, unsigned key, OkvrFrameInput& input) {
    switch (key) {
    case OKVR_PACK:
    case OKVR_STATS:
    case OKVR_PAUSE:
        input.wristAction = key;
        input.wristOwner = wristOwner_;
        input.gearHand = 1 - pointerHand;
        input.wristWasOpen = key == OKVR_PACK ? wrist.pack
            : key == OKVR_STATS               ? wrist.stats
                                              : wrist.paused;
        break;
    case OKVR_HUD:
        hudOpen_ = !hudOpen_;
        break;
    case Guide:
    case Stow:
        toggleJournal();
        break;
    case Body:
        turnTo(BodyPage);
        break;
    case RoadTime:
        turnTo(TimePage);
        break;
    case AdjustGear:
        turnTo(RigPage);
        break;
    case Squad:
        turnTo(SquadPage);
        break;
    case Previous:
        bookPage_ = (bookPage_ + bookPages - 1) % bookPages;
        break;
    case Next:
        bookPage_ = (bookPage_ + 1) % bookPages;
        break;
    case Speed1:
        input.speedRequest = 1;
        break;
    case Speed2:
        input.speedRequest = 2;
        break;
    case Speed5:
        input.speedRequest = 5;
        break;
    case ArmLeft:
        desk_.options.arms ^= 1u;
        break;
    case ArmRight:
        desk_.options.arms ^= 2u;
        break;
    case Carry:
        toggleCarried(p);
        break;
    case Map:
        openMap();
        break;
    case Reach:
        desk_.options.reach = (options().reach + 1) % 3;
        recall(uiPose(input.head));
        break;
    case Height:
        desk_.options.height = (options().height + 1) % 3;
        recall(uiPose(input.head));
        break;
    case Reading:
        desk_.options.reading = (options().reading + 1) % 3;
        p.zoom = 1;
        break;
    case Snap:
        desk_.options.cycleTurn();
        break;
    case Vibration:
        desk_.options.vibration = (options().vibration + 1) % 3;
        break;
    case Vignette:
        desk_.options.vignette = (options().vignette + 1) % 3;
        break;
    case Recall:
        recall(uiPose(input.head));
        break;
    default:
        pressSquad(key, input);
    }
}

void UiSpace::toggleJournal() {
    closeMap();
    bookOpen_ = !bookOpen_;
    if (pulledKind_ == OKVR_SURFACE_BOOK)
        pulledKind_ = 0;
}

// Asking for the page already shown puts the journal away.
void UiSpace::turnTo(unsigned page) {
    bookOpen_ = !(bookOpen_ && bookPage_ == page);
    bookPage_ = page;
    if (!bookOpen_ && pulledKind_ == OKVR_SURFACE_BOOK)
        pulledKind_ = 0;
}

void UiSpace::toggleCarried(Panel& p) {
    p.carried = !p.carried;
    p.carriedPose = p.surface.pose;
    p.world = space_.toWorld(p.surface.pose);
    feel(pointerHand, p.carried ? Feel::Buckled : Feel::Loosened);
}

void UiSpace::forwardToGame(OkvrFrameInput& input) const {
    constexpr unsigned capacity = sizeof(input.uiEvents) / sizeof(input.uiEvents[0]);
    for (const auto& event : pointer.events) {
        if (input.uiEventCount == capacity)
            return;
        // The release of a press on VR gear means nothing to a native window.
        if (wasCustom_ && event.kind == UiEventKind::Up)
            continue;
        input.uiEvents[input.uiEventCount++] = {
            nativeEvent(event.kind), event.x, event.y, event.value};
    }
}
} // namespace okvr
