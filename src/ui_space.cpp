// SPDX-License-Identifier: GPL-3.0-or-later
// Which panels exist this frame, what they show, and where they stand.
#include "okvr/ui_space.hpp"

namespace okvr {
namespace {
// Containers side by side are drawn a little smaller than one on its own.
constexpr float tradeZoom = .86f;
constexpr float packWidthMeters = .605f, gutter = .06f;
constexpr float tradeSpacing = packWidthMeters * tradeZoom + gutter;
// Gear stands nearer and higher than a native window.
constexpr float gearDepth = -.18f, gearRaise = .19f;
// Native windows opening over the strip of readouts stand clear of it.
constexpr float aboveHud = .34f, belowJournal = -.18f;

struct Canvas {
    int width, height;
};

Canvas canvasOf(const UiSpace::Panel& p) {
    if (p.physical())
        return {packWidth, packHeight};
    if (p.is(OKVR_SURFACE_SLATE))
        return {slateWidth, slateHeight};
    if (p.is(OKVR_SURFACE_BOOK))
        return {bookWidth, bookHeight};
    if (p.is(OKVR_SURFACE_MAP))
        return {mapWidth, mapHeight};
    return {wristWidth, wristHeight};
}

Shape shapeOf(const UiSpace::Panel& p) {
    if (p.physical())
        return p.is(OKVR_SURFACE_TRADE) ? Shape::Case : Shape::Pack;
    if (p.is(OKVR_SURFACE_BOOK))
        return Shape::Book;
    if (p.is(OKVR_SURFACE_MAP))
        return Shape::Map;
    return p.is(OKVR_SURFACE_SLATE) ? Shape::Slate : Shape::Plane;
}

float nativeWidth(const OkvrUiSurfaceInfo& info, unsigned screenWidth) {
    // As wide as its share of the screen, but never taller than arm's reach.
    return std::min(std::clamp(float(info.width) / screenWidth * 1.3f, .28f, 1.3f),
        .82f * info.width / info.height);
}

float widthOf(const UiSpace::Panel& p, const OkvrUiSurfaceInfo& info, unsigned screenWidth) {
    if (p.physical())
        return packWidthMeters;
    if (p.is(OKVR_SURFACE_MAP))
        return .76f;
    if (p.is(OKVR_SURFACE_SLATE))
        return .50f;
    return nativeWidth(info, screenWidth);
}

bool onScreen(const OkvrUiSurfaceInfo& info, const OkvrFrameInput& input) {
    return info.x >= 0 && info.y >= 0 && info.width > 0 && info.height > 0
        && uint64_t(info.x) + uint64_t(info.width) <= input.width
        && uint64_t(info.y) + uint64_t(info.height) <= input.height;
}

unsigned surfaceCount(const OkvrGameState& game) {
    return std::min(game.uiSurfaceCount, OKVR_MAX_UI_SURFACES);
}

std::shared_ptr<const TradeNote> tradeNote(const OkvrTradeState& trade, const OkvrPackState* pack) {
    auto note = std::make_shared<TradeNote>();
    note->title.assign(trade.title, strnlen(trade.title, sizeof(trade.title)));
    note->myMoney = trade.myMoney;
    note->theirMoney = trade.theirMoney;
    note->paid = trade.paid != 0;
    note->serial = trade.resultSerial;
    note->result = trade.result;
    note->mode = trade.resultMode;
    note->revision = trade.stock.revision;
    note->offerRevision = trade.offerRevision;
    note->price.assign(trade.price, trade.price + std::min(trade.stock.itemCount, OKVR_PACK_ITEMS));
    if (pack)
        note->offer.assign(trade.offer, trade.offer + std::min(pack->itemCount, OKVR_PACK_ITEMS));
    return note;
}
} // namespace

Pose Desk::place(Pose head, float x, float depth, float raise) const {
    constexpr float step = .14f; // between two choices of reach or height
    // Use heading once. Looking down at the belt should never spawn a
    // window in the floor, and head roll should not tip the desk.
    Pose result = compose(levelHead(head),
        {{x, -.47f, -.86f - (depth + step * (int(options.reach) - 1))},
            {-.247404f, 0, 0, .968912f}});
    result.position.y += raise + step * (int(options.height) - 1);
    return result;
}

Pose Desk::beside(Pose head, float side, float separation) const {
    // Keep a hand's breadth between the pages, even at near reach. If a
    // full-size native window needs more room, back up instead of wrapping
    // the two objects around the player's shoulders.
    constexpr float depth = -.16f, limit = .72f;
    const float reach = -place({}, 0, depth).position.z;
    const float radius = std::max(reach, .5f * separation / std::sin(limit));
    const float angle = std::asin(.5f * separation / radius);
    head = levelHead(head);
    head.orientation = multiply(head.orientation, yaw(-side * angle));
    return place(head, 0, depth + radius - reach, gearRaise);
}

Pose Desk::table(Pose head) const {
    constexpr float low = .06f, near = -.30f;
    // Incline the far edge toward the reader. This keeps the top line of the
    // legend legible without lifting the board into the line of sight.
    const Quat back{-.2955202f, 0, 0, .9553365f};
    return compose(place(head, 0, near, low), {{}, back});
}

void UiSpace::sync(const OkvrGameState& game, const OkvrFrameInput& input, bool rendering) {
    const bool world = game.inGame && !game.loading && game.trackingOriginValid;
    weaponDrawn_ = game.weaponPresent != 0;
    if (rendering) {
        loose.visible = false;
        pieces.clear();
    }
    contacts_.expire(game, input, world);
    if (rendering && world)
        contacts_.publish(game, input);
    changeWorld(game, world);
    if (!world) {
        showScreen(input, rendering);
        return;
    }
    const Menu menu = survey(game);
    if (!menu.hud)
        hudOpen_ = false;
    if (rendering) {
        wrist = wristState(game, hudOpen_, menu.hud);
        wristOwner_ = game.characterKey;
    }
    syncRoster(game);
    syncTrade(game, menu, uiPose(input.head));
    closeUnavailable(game, menu);
    // The journal is where the map is opened from, so it is ready by then.
    if (game.atlas && (mapOpen_ || bookOpen_))
        board_.sync(*game.atlas, game.gamePaused != 0, work_);
    const auto bearing = rendering && board_.pin && input.focused && game.frameId == input.frameId
        ? bearingTo(*board_.pin, space_.toWorld(uiPose(input.head)), game.worldScale)
        : Bearing{};

    for (auto& pair : panels)
        pair.second.published = false;
    unsigned windows = 0;
    for (unsigned i = 0; i < surfaceCount(game); ++i) {
        const auto& info = game.uiSurfaces[i];
        if (!offered(info, menu, input))
            continue;
        const auto found = panels.find(info.id);
        // A new panel appears in the next frame's interaction, never in the middle of one.
        if (found == panels.end() && rendering)
            continue;
        Panel& p = found != panels.end() ? found->second : open(game, info, input, windows);
        p.published = true;
        describe(p, info, input);
        refreshContents(p, game);
        if (rendering && p.custom())
            dress(p);
        if (rendering && p.art.book && bookPage_ == SquadPage && company_.mapCard())
            p.art.pinMeters = bearing.meters;
        if (p.is(OKVR_SURFACE_WRIST)) {
            placeWrist(p, game, input, rendering);
            if (rendering) {
                p.art.pinMeters = p.art.inspect ? -1 : bearing.meters;
                p.surface.needle = p.art.inspect ? UiSurface::Needle{} : bearing.needle;
            }
        } else if (p.is(OKVR_SURFACE_SPEECH))
            placeSpeech(p, info, input);
        else {
            placeStanding(p, info, input);
            hangFromHand(p, game, input, rendering);
        }
        if (p.physical()) {
            p.surface.visible = p.surface.visible && menu.gear && p.model;
            if (rendering)
                renderContainer(p, game, input);
        }
        if (p.is(OKVR_SURFACE_MAP)) {
            p.surface.visible = p.surface.visible && board_.land();
            if (rendering) {
                p.art.pinMeters = bearing.meters;
                p.surface.course = board_.course();
                pieces = board_.standing(p.surface);
            }
        }
    }
    dropUnpublished();
    for (auto& pair : panels)
        if (pair.second.attached())
            placeAttached(pair.second);
}

void UiSpace::changeWorld(const OkvrGameState& game, bool world) {
    if (!game.inGame || game.loading)
        board_.leaveWorld();
    if (world != inWorld_ || (world && character_ != game.characterId)) {
        // The journal and the map are where you change squad or body, so they
        // stay open while the view moves, which takes a few frames.
        const bool staying = game.inGame && !game.loading;
        const bool reading = bookOpen_ && staying, planning = mapOpen_ && staying;
        startOver();
        bookOpen_ = reading;
        mapOpen_ = planning;
        arriving_ = reading || planning ? arrivalUpdates : 0;
    }
    inWorld_ = world;
    if (world)
        character_ = game.characterId;
    const auto before = space_;
    space_ = {};
    if (world) {
        space_.origin = uiPose(game.absoluteTrackingOrigin);
        if (std::isfinite(game.worldScale) && game.worldScale > 0)
            space_.scale = game.worldScale;
    }
    // The view is still on its way to the new body, and takes its gear along.
    if (!arriving_)
        return;
    --arriving_;
    for (auto& pair : panels)
        pair.second.world = space_.toWorld(before.fromWorld(pair.second.world));
}

void UiSpace::startOver() {
    panels.clear();
    target = grabbed_ = inspectedWrist_ = 0;
    pulledKind_ = pressedKey_ = 0;
    hudOpen_ = bookOpen_ = mapOpen_ = false;
    company_ = {};
    board_.held = {};
    lift_ = {};
    ++group_;
}

// Outside a loaded game, the whole menu is one large screen.
void UiSpace::showScreen(const OkvrFrameInput& input, bool rendering) {
    auto found = panels.find(0);
    if (found == panels.end()) {
        if (rendering)
            return;
        found = panels.emplace(0, Panel{}).first;
        Panel& screen = found->second;
        screen.surface.id = ++serial_;
        screen.surface.interactionGroup = group_;
        screen.world = compose(uiPose(input.head), {{0, -.05f, -1.15f}, {}});
    }
    auto& s = found->second.surface;
    s.pose = found->second.world;
    s.widthPixels = input.width;
    s.heightPixels = input.height;
    s.widthMeters = 1.8f;
    s.heightMeters = input.width ? 1.8f * input.height / input.width : 1;
    s.visible = true;
}

UiSpace::Menu UiSpace::survey(const OkvrGameState& game) const {
    Menu menu;
    for (unsigned i = 0; i < surfaceCount(game); ++i) {
        const auto& info = game.uiSurfaces[i];
        switch (info.kind) {
        case OKVR_SURFACE_HUD:
            menu.hud = true;
            break;
        case OKVR_SURFACE_BOOK:
            menu.gear = true;
            break;
        case OKVR_SURFACE_SLATE:
            menu.slate = game.slate && game.slate->mode;
            break;
        case OKVR_SURFACE_TRADE:
            menu.trade = game.trade && game.trade->stock.sectionCount;
            break;
        case OKVR_SURFACE_PACK: {
            // The modelled pack shows the bag's contents itself.
            const auto pack = panels.find(info.id);
            menu.bag = pack != panels.end() && !pack->second.physical();
            break;
        }
        }
    }
    return menu;
}

void UiSpace::syncRoster(const OkvrGameState& game) {
    if (!game.roster || !game.roster->revision
        || !okvr_pack::same(game.roster->owner, game.characterKey)) {
        company_ = {};
        board_.held = {};
        return;
    }
    const auto before = company_.roster;
    const bool sameGroup = before && before->company == game.roster->company
        && okvr_pack::same(before->owner, game.roster->owner);
    if (sameGroup && before->revision == game.roster->revision)
        return;
    company_.roster = std::make_shared<OkvrRosterState>(*game.roster);
    if (!sameGroup) {
        if (!before || !okvr_pack::same(before->owner, game.roster->owner))
            company_.squad = OKVR_SQUADS;
        company_.regroup();
        board_.held = {};
    }
}

void UiSpace::syncTrade(const OkvrGameState& game, const Menu& menu, Pose head) {
    if (!menu.trade)
        trade_.reset();
    else if (!trade_ || trade_->revision != game.trade->stock.revision)
        trade_ = tradeNote(*game.trade, game.pack);
    const bool begins = menu.trade && !trading_;
    trading_ = menu.trade;
    if (!begins || !menu.gear)
        return;
    // The two containers stand side by side, both turned to face you.
    closeMap();
    bookOpen_ = false;
    if (pulledKind_ == OKVR_SURFACE_BOOK)
        pulledKind_ = 0;
    for (auto& pair : panels) {
        Panel& p = pair.second;
        if (p.is(OKVR_SURFACE_PACK) && !p.carried && !pulling(p)) {
            p.world = space_.toWorld(desk_.beside(head, -1, tradeSpacing));
            p.zoom = tradeZoom;
        }
    }
}

void UiSpace::closeUnavailable(const OkvrGameState& game, const Menu& menu) {
    if (!menu.gear) {
        closeMap();
        bookOpen_ = false;
        lift_ = {};
        if (!menu.slate || pulledKind_ != OKVR_SURFACE_SLATE)
            pulledKind_ = 0;
        if (game.uiModal || game.uiDialogue || game.uiCharacterEditor || game.uiContext)
            hudOpen_ = false;
    }
    if (!pulledKind_)
        supported_ = 0;
}

bool UiSpace::offered(
    const OkvrUiSurfaceInfo& info, const Menu& menu, const OkvrFrameInput& input) const {
    if (!info.id)
        return false;
    switch (info.kind) {
    case OKVR_SURFACE_WRIST:
        return true;
    case OKVR_SURFACE_BOOK:
        return bookOpen_;
    case OKVR_SURFACE_MAP:
        return mapOpen_ && company_.roster;
    case OKVR_SURFACE_SLATE:
        return menu.slate;
    case OKVR_SURFACE_REPLACED:
        return false; // Its words are on the slate.
    case OKVR_SURFACE_TRADE:
        return menu.trade && onScreen(info, input);
    case OKVR_SURFACE_BAG:
        return menu.bag && onScreen(info, input);
    case OKVR_SURFACE_HUD:
        return hudOpen_ && onScreen(info, input);
    default:
        return onScreen(info, input);
    }
}

UiSpace::Panel& UiSpace::open(const OkvrGameState& game, const OkvrUiSurfaceInfo& info,
    const OkvrFrameInput& input, unsigned& windows) {
    const Pose head = uiPose(input.head);
    Panel p;
    p.surface.id = info.id;
    p.kind = info.kind;
    p.world = space_.toWorld(openingPlace(game, info, input, windows));
    if (p.container()) {
        pageOf(p) = 0;
        if (trading_)
            p.zoom = tradeZoom;
    }
    Panel& added = panels.emplace(info.id, std::move(p)).first->second;
    if ((added.is(OKVR_SURFACE_PACK) || added.is(OKVR_SURFACE_BOOK)) && !trading_
        && !pulling(added))
        seat(added, head);
    return added;
}

Pose UiSpace::openingPlace(const OkvrGameState& game, const OkvrUiSurfaceInfo& info,
    const OkvrFrameInput& input, unsigned& windows) {
    const Pose head = uiPose(input.head);
    // Preserve side-by-side native window placement at first open.
    const float x = 1.3f * ((float(info.x) + info.width * .5f) / input.width - .5f);
    switch (info.kind) {
    case OKVR_SURFACE_WRIST:
        return desk_.place(head, 0, 0);
    case OKVR_SURFACE_TRADE:
        return desk_.beside(head, 1, tradeSpacing);
    case OKVR_SURFACE_PACK:
        return trading_ ? desk_.beside(head, -1, tradeSpacing)
                        : desk_.place(head, 0, gearDepth, gearRaise);
    case OKVR_SURFACE_BOOK:
        return desk_.place(head, 0, gearDepth, gearRaise);
    case OKVR_SURFACE_MAP:
        return desk_.table(head);
    case OKVR_SURFACE_SLATE:
        // Below the face of whoever is speaking, tilted to the reader.
        return desk_.place(head, game.slate->mode == OKVR_SLATE_TALK ? 0.f : .12f, -.23f, .17f);
    case OKVR_SURFACE_HUD:
        // The strip of native readouts lies under an open journal.
        return bookOpen_ ? desk_.place(head, 0, -.16f, belowJournal) : desk_.place(head, x, 0);
    case OKVR_SURFACE_WINDOW: {
        const float depth = float(windows++) * .025f;
        // A full window asked for from the journal opens next to it.
        if (bookOpen_ && !wrist.pack && !trading_ && uiPoseValid(head))
            return besideJournal(head, nativeWidth(info, input.width));
        return desk_.place(head, x, depth, hudOpen_ ? aboveHud : 0.f);
    }
    default:
        return desk_.place(head, x, 0);
    }
}

Pose UiSpace::besideJournal(Pose head, float windowWidth) {
    const float gap = (windowWidth + options().bookWidthMeters()) * .5f + gutter;
    for (auto& pair : panels) {
        Panel& p = pair.second;
        if (p.is(OKVR_SURFACE_BOOK) && !p.carried && !pulling(p) && grabbed_ != pair.first)
            p.world = space_.toWorld(desk_.beside(head, -1, gap));
    }
    return desk_.beside(head, 1, gap);
}

// Journal and pack each have a seat, journal on the left. Only something
// left standing where the other one opens has to move over.
void UiSpace::seat(Panel& opening, Pose head) {
    if (!uiPoseValid(head))
        return;
    const bool book = opening.is(OKVR_SURFACE_BOOK);
    for (auto& pair : panels) {
        Panel& other = pair.second;
        if (!other.is(book ? OKVR_SURFACE_PACK : OKVR_SURFACE_BOOK) || other.carried
            || pulling(other) || grabbed_ == pair.first)
            continue;
        const float side = book ? -1.f : 1.f;
        const float gap = (packWidthMeters + options().bookWidthMeters()) * .5f + gutter;
        const Pose next = desk_.beside(head, side, gap);
        const Vec3 apart = space_.fromWorld(other.world).position - next.position;
        opening.world = space_.toWorld(next);
        if (gearDot(apart, apart) < gap * gap)
            other.world = space_.toWorld(desk_.beside(head, -side, gap));
    }
}

void UiSpace::describe(Panel& p, const OkvrUiSurfaceInfo& info, const OkvrFrameInput& input) const {
    p.kind = info.kind;
    p.arm = info.id == OKVR_RIGHT_WRIST_ID ? 1 : 0;
    p.owner = p.is(OKVR_SURFACE_DRAG) ? target : p.is(OKVR_SURFACE_ADORNMENT) ? info.ownerId : 0;
    auto& s = p.surface;
    s.captureId = info.id;
    if (p.physical())
        s.captureId = p.is(OKVR_SURFACE_TRADE) ? OKVR_TRADE_ID : OKVR_PACK_ID;
    if (p.custom()) {
        // Native widget drags may cross windows. Custom actions cannot
        // transfer a held button into an inventory or a different book.
        s.interactionGroup = s.captureId;
        const Canvas canvas = canvasOf(p);
        s.widthPixels = canvas.width;
        s.heightPixels = canvas.height;
        s.cropX = s.cropY = s.cropWidth = s.cropHeight = 0;
    } else {
        s.interactionGroup = group_;
        s.widthPixels = input.width;
        s.heightPixels = input.height;
        s.cropX = info.x;
        s.cropY = info.y;
        s.cropWidth = info.width;
        s.cropHeight = info.height;
    }
}

void UiSpace::refreshContents(Panel& p, const OkvrGameState& game) {
    if (p.is(OKVR_SURFACE_SLATE) && (!p.sheet || p.sheet->state.revision != game.slate->revision)) {
        auto sheet = std::make_shared<SlateLayout>();
        sheet->state = *game.slate;
        p.sheet = std::move(sheet);
    }
    if (p.physical()) {
        static const OkvrPackState empty{};
        const bool mine = game.pack && okvr_pack::same(game.pack->owner, game.characterKey);
        refreshPack(p, p.is(OKVR_SURFACE_TRADE) ? game.trade->stock : mine ? *game.pack : empty);
        return;
    }
    auto& s = p.surface;
    if (p.is(OKVR_SURFACE_MAP) && board_.land()) {
        s.mesh = {board_.land(), &board_.land()->mesh};
        s.bounds = {board_.land(), board_.land()->bounds.get()};
        return;
    }
    s.mesh.reset();
    s.bounds.reset();
    s.finishes.reset();
    s.preview = {};
    s.contactHand = 0;
    s.turningFlap = false;
}

void UiSpace::refreshPack(Panel& p, const OkvrPackState& state) {
    if (lift_.id == p.surface.id && state.revision != lift_.revision)
        lift_ = {};
    const int lifted = lift_.id == p.surface.id ? int(lift_.index) : -1;
    unsigned& page = pageOf(p);
    if (!p.layout || p.layout->state.revision != state.revision || p.layout->lifted != lifted
        || p.layout->page != page) {
        p.layout = arrangePack(state, page, lifted, p.is(OKVR_SURFACE_TRADE));
        page = p.layout->page;
    }
    if (!p.modelling.busy() && (!p.model || p.model->layout != p.layout))
        p.modelling.start(work_, [layout = p.layout] { return modelPack(layout); });
    if (auto built = p.modelling.take())
        p.model = std::move(*built);
    if (!p.model)
        return;
    p.surface.mesh = p.model->mesh;
    p.surface.bounds = p.model->bounds;
    p.surface.finishes = {p.model, &p.model->finishes};
}

// Everything the art of a custom panel depends on.
void UiSpace::dress(Panel& p) const {
    WristState& art = p.art;
    if (p.is(OKVR_SURFACE_MAP)) {
        art = {};
        art.map = board_.sheet();
        art.page = board_.view().step;
        art.company = company_;
        art.company.carried = board_.held.member;
        if (target == p.surface.id && pointer.hover)
            art.hover = keyAt(p, pointer.x, pointer.y);
        return;
    }
    art = wrist;
    art.book = p.is(OKVR_SURFACE_BOOK);
    art.guide = bookOpen_;
    art.inspect = inspectedWrist_ == p.surface.id;
    if (art.book) {
        art.company = company_;
        art.page = bookPage_;
        art.rig = options();
        art.carried = p.carried;
    }
    if (p.is(OKVR_SURFACE_SLATE))
        art.slate = p.sheet;
    if (p.physical())
        art.trade = trade_;
    if (target == p.surface.id) {
        art.down = pressedKey_;
        if (!p.physical() && pointer.hover && !pointer.tab)
            art.hover = keyAt(p, pointer.x, pointer.y);
    }
}

void UiSpace::placeWrist(
    Panel& p, const OkvrGameState& game, const OkvrFrameInput& input, bool rendering) const {
    auto& s = p.surface;
    if (!rendering) {
        const auto& hand = input.hands[p.arm];
        if (!hand.tracked || !uiPoseValid(uiPose(hand.grip))) {
            p.wristPublished = false;
            s.pose = {};
        }
        // Interaction sees only a previously presented control.
        s.visible = p.wristPublished;
        return;
    }
    // Turning the arm back or looking away folds the board under the arm again.
    // A sword arm keeps it there.
    const Pose head = uiPose(input.head);
    const bool worn = (options().arms & (1u << p.arm)) && !(weaponDrawn_ && p.arm == 1);
    const bool solved = worn && uiPoseValid(head) && bracerPose(game, input, p.arm, s);
    p.presented = solved && wristInView(head, s.pose, p.presented);
    if (!solved) {
        p.unfolded = 0;
        s.pose = {};
    }
    s.visible = p.unfolded > 0;
    p.wristPublished = p.presented && p.unfolded == 1;
    if (s.visible) {
        s.pose = foldedBracer(s.pose, s.widthMeters, p.unfolded);
        for (auto& band : s.bands)
            band.size.x *= p.unfolded;
    } else {
        for (auto& band : s.bands)
            band = {};
    }
}

// Over the speaker, facing the listener, and as readable across a square as
// across a table.
void UiSpace::placeSpeech(
    Panel& p, const OkvrUiSurfaceInfo& info, const OkvrFrameInput& input) const {
    const Pose head = uiPose(input.head);
    const Vec3 anchor{info.anchor[0], info.anchor[1], info.anchor[2]};
    Vec3 at = space_.fromWorld({anchor, {}}).position;
    const Vec3 way = at - head.position;
    const float distance = length(way);
    auto& s = p.surface;
    s.shape = Shape::Plane;
    s.visible = distance > .4f && distance < 30.f && uiPoseValid(head);
    if (!s.visible)
        return;
    const float metersPerPixel =
        .00085f * std::clamp(distance, 1.2f, 14.f) * 1600.f / std::max(1u, input.width);
    s.widthMeters = metersPerPixel * info.width;
    s.heightMeters = metersPerPixel * info.height;
    at.y += s.heightMeters * .5f;
    const float level = std::sqrt(way.x * way.x + way.z * way.z),
                pitch = .5f * std::atan2(way.y, std::max(level, .01f));
    s.pose = {
        at, multiply(yaw(std::atan2(-way.x, -way.z)), {std::sin(pitch), 0, 0, std::cos(pitch)})};
}

void UiSpace::placeStanding(
    Panel& p, const OkvrUiSurfaceInfo& info, const OkvrFrameInput& input) const {
    auto& s = p.surface;
    s.shape = shapeOf(p);
    const float width =
        p.is(OKVR_SURFACE_BOOK) ? options().bookWidthMeters() : widthOf(p, info, input.width);
    s.widthMeters = width * p.zoom;
    s.heightMeters = s.widthMeters * uiHeight(s) / uiWidth(s);
    s.pose = p.carried ? p.carriedPose : space_.fromWorld(p.world);
    s.visible = true;
}

void UiSpace::hangFromHand(
    Panel& p, const OkvrGameState& game, const OkvrFrameInput& input, bool rendering) const {
    auto& s = p.surface;
    if (!pulling(p)) {
        p.pulledVisible = false;
        return;
    }
    Pose grip;
    if (!rendering) {
        s.visible = p.pulledVisible;
        // Take the free hand's hit in the moving bag's frame. Rendering will
        // refine the grip with this frame's solved arm.
        if (supported_ == s.id && input.hands[pulledHand_].squeeze > .65f
            && contacts_.grip(input, pulledHand_, grip))
            s.pose = supportedPose(grip, s);
        return;
    }
    const Pose head = uiPose(input.head);
    s.visible = uiPoseValid(head) && uiWristRenderGrip(game, input, pulledHand_, grip);
    if (s.visible && !supported_) {
        const Vec3 hand = relativePose(levelHead(head), grip).position;
        s.visible = hand.z < -.16f && gearDot(hand, hand) > .065f;
    }
    if (s.visible) {
        s.pose = supportedPose(grip, s);
        // A grip at the shoulder can put the eye inside the canvas. Keep the
        // last safe pin until the object clears the head.
        const Vec3 eye = relativePose(s.pose, head).position;
        s.visible = std::abs(eye.x) > s.widthMeters * .72f || std::abs(eye.y) > s.heightMeters * .8f
            || eye.z > .18f || eye.z < -(.18f + .42f * s.widthMeters);
    }
    if (s.visible) {
        p.world = space_.toWorld(s.pose);
        p.carriedPose = s.pose;
    }
    p.pulledVisible = s.visible;
}

Pose UiSpace::supportedPose(Pose grip, const UiSurface& surface) const {
    // Re-grasp at the current angle. A fresh shoulder or chest pull instead
    // seats the sewn loop or book edge in the solved hand.
    if (supported_)
        return compose(
            compose(grip, {graspPoint(pulledHand_), {}}), supportOffset_, surface.widthMeters);
    const float inward = pulledHand_ ? -1.f : 1.f;
    const Quat tilt = {-.14944f, 0, 0, .98877f};
    Vec3 anchor{-.5f * inward, 0, 0};
    if (surface.shape == Shape::Pack || surface.shape == Shape::Case) {
        const Vec3 handle = packHandle(pulledHand_);
        anchor = packPoint(handle.x, handle.y, handle.z);
    }
    const Vec3 pivot = rotate(tilt,
        {anchor.x * surface.widthMeters, anchor.y * surface.heightMeters,
            anchor.z * surface.widthMeters});
    return compose(grip, {{inward * .034f - pivot.x, -pivot.y, -.115f - pivot.z}, tilt});
}

void UiSpace::dropUnpublished() {
    for (auto i = panels.begin(); i != panels.end();) {
        if (i->second.published) {
            ++i;
            continue;
        }
        const uint64_t id = i->first;
        if (target == id)
            target = 0;
        if (grabbed_ == id)
            grabbed_ = 0;
        if (inspectedWrist_ == id)
            inspectedWrist_ = 0;
        if (lift_.id == id)
            lift_ = {};
        if (supported_ == id) {
            supported_ = pulledKind_ = 0;
            lift_ = {};
        }
        i = panels.erase(i);
    }
}

void UiSpace::placeAttached(Panel& p) const {
    auto& s = p.surface;
    const auto owner = panels.find(p.owner);
    s.visible = owner != panels.end() && owner->second.surface.visible && !owner->second.physical();
    if (!s.visible)
        return;
    const auto& parent = owner->second.surface;
    const float metersPerPixel = parent.widthMeters / uiWidth(parent);
    float x = float(s.cropX) + s.cropWidth * .5f, y = float(s.cropY) + s.cropHeight * .5f;
    if (p.is(OKVR_SURFACE_DRAG)) {
        // Kenshi positions its drag icon from a desktop mouse sample. Keep
        // its actual pixels, but place them at the current VR hit.
        x = float(pointer.x);
        y = float(pointer.y);
    }
    s.pose = compose(parent.pose,
        {{(x - parent.cropX - uiWidth(parent) * .5f) * metersPerPixel,
             (uiHeight(parent) * .5f - (y - parent.cropY)) * metersPerPixel, .004f},
            {}});
    s.widthMeters = s.cropWidth * metersPerPixel;
    s.heightMeters = s.cropHeight * metersPerPixel;
}

// Bring everything back to where it opens, in front of the player.
void UiSpace::recall(Pose head) {
    if (!uiPoseValid(head))
        return;
    unsigned windows = 0;
    for (auto& pair : panels) {
        Panel& p = pair.second;
        const bool book = p.is(OKVR_SURFACE_BOOK), pack = p.is(OKVR_SURFACE_PACK);
        if (!pair.first || p.is(OKVR_SURFACE_WRIST) || p.is(OKVR_SURFACE_SLATE)
            || p.is(OKVR_SURFACE_SPEECH) || p.attached())
            continue;
        p.carried = false;
        p.zoom = 1;
        if (p.container() && trading_) {
            p.world = space_.toWorld(desk_.beside(head, pack ? -1.f : 1.f, tradeSpacing));
            p.zoom = tradeZoom;
        } else if ((book || pack) && bookOpen_ && wrist.pack) {
            const float gap = (packWidthMeters + options().bookWidthMeters()) * .5f + gutter;
            p.world = space_.toWorld(desk_.beside(head, book ? -1.f : 1.f, gap));
        } else if (p.is(OKVR_SURFACE_MAP)) {
            p.world = space_.toWorld(desk_.table(head));
        } else if (book || pack) {
            p.world = space_.toWorld(desk_.place(head, 0, gearDepth, gearRaise));
        } else {
            const float x = windows == 0 ? 0.f : windows & 1 ? -.5f : .5f;
            const bool hud = p.is(OKVR_SURFACE_HUD);
            const float raise = hud ? (bookOpen_ ? belowJournal : 0.f) : hudOpen_ ? aboveHud : 0.f;
            p.world = space_.toWorld(desk_.place(head, x, .025f * windows, raise));
            ++windows;
        }
    }
}
} // namespace okvr
