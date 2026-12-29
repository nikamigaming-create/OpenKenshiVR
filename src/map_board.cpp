// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/map_board.hpp"
#include "okvr/ui_body.hpp"
#include "gear_builder.hpp"

namespace okvr {
namespace {
constexpr float pieceScale = .28f, flagScale = .34f; // Of the modelled size, in widths
constexpr float bodyHeight = .24f * pieceScale;      // to the crown
constexpr float footRadius = 33, bodyRadius = .021f; // in pixels, and in widths
constexpr float carryHeight = .045f;
constexpr float gravity = 6; // Widths per second squared, a little slower than life
constexpr float border = 16;

bool onLand(SheetPoint p) {
    return p.x > landBox.x + border && p.y > landBox.y + border
        && p.x < landBox.x + landBox.w - border && p.y < landBox.y + landBox.h - border;
}

float ease(float seconds, float rate) {
    return 1 - std::exp(-seconds * rate);
}

// The shorter way round.
float turnTowards(float from, float to) {
    constexpr float circle = 6.2831853f;
    return std::remainder(to - from, circle);
}

Vec3 onSheet(const UiSurface& sheet, SheetPoint p, float rise) {
    const Vec3 at = sheetToMesh(p, rise);
    return {at.x * sheet.widthMeters, at.y * sheet.heightMeters, at.z * sheet.widthMeters};
}

float rounded(float x) {
    constexpr float step = 4;
    return std::floor(x / step + .5f) * step;
}

// A short brass pin with a red lacquer head. Its foot, not the head, marks
// the destination. Like the pieces it is measured in widths of the sheet.
const Mesh& pinMesh() {
    static const Mesh mesh = [] {
        gear::MeshBuilder pin;
        const auto lathe = [&](float z, float bottom, float top, float h, uint32_t color) {
            pin.patch(20, 1, color, [=](float u, float v) {
                const float r = bottom + (top - bottom) * v, angle = u * 2 * gear::pi;
                return Vec3{std::cos(angle) * r, std::sin(angle) * r * mapAspect, z + h * v};
            });
        };
        const auto gold = gear::rgb(0xeab764);
        lathe(-.004f, .002f, .003f, .034f, gold);
        lathe(.026f, .004f, .010f, .004f, gold);
        for (int i = 0; i < 10; ++i) {
            const float a = gear::pi * i / 10, b = gear::pi * (i + 1) / 10;
            lathe(.039f - .012f * std::cos(a), .012f * std::sin(a), .012f * std::sin(b),
                .012f * (std::cos(a) - std::cos(b)), gear::rgb(0xcf3d23));
        }
        lathe(.049f, .007f, 0, .004f, gold);
        return std::move(pin.m);
    }();
    return mesh;
}
} // namespace

void MapBoard::leaveWorld() {
    // A different save can use the same revision for different discoveries,
    // people and orders. A temporary tracking loss or body switch keeps them.
    if (revision_ || land_ || surveying_.busy() || held || pin)
        *this = MapBoard{};
}

void MapBoard::sync(const OkvrAtlasState& atlas, bool paused, std::launch work) {
    paused_ = paused;
    const bool news = atlas.revision != revision_;
    if (news) {
        revision_ = atlas.revision;
        const auto* const end = atlas.towns + std::min(atlas.townCount, OKVR_TOWNS);
        const auto same = [](const OkvrTown& a, const OkvrTown& b) {
            return !std::memcmp(&a, &b, sizeof(a));
        };
        if (!std::equal(atlas.towns, end, towns_->begin(), towns_->end(), same))
            towns_ = std::make_shared<Towns>(atlas.towns, end);
        place(atlas);
    }
    auto surveyed = surveying_.take();
    if (surveyed && (*surveyed)->view == wanted_ && (*surveyed)->towns == towns_) {
        const bool moved = !land_ || !(land_->view == (*surveyed)->view);
        land_ = std::move(*surveyed);
        if (moved) {
            held = {};
            place(atlas);
            settle();
        }
    }
    if (!surveying_.busy() && (!land_ || !(land_->view == wanted_) || land_->towns != towns_))
        surveying_.start(
            work, [view = wanted_, towns = towns_] { return surveyLand(view, towns); });
}

// Where everybody stands on the land in view. Pieces make room for you, and
// then for each other.
void MapBoard::place(const OkvrAtlasState& atlas) {
    marches_ = {};
    std::copy_n(atlas.squads, std::min(atlas.squadCount, OKVR_SQUADS), marches_.begin());
    marches_[ownPiece] = atlas.owner;
    if (!land_)
        return;
    const auto stand = [&](unsigned i) {
        const OkvrMarch& march = marches_[i];
        Piece& piece = pieces_[i];
        const SheetPoint wish = land_->view.place(march.x, march.z);
        const bool shown = march.present && onLand(wish);
        const bool arrives = shown && !piece.shown;
        piece.shown = shown;
        piece.travelling = shown && march.travelling;
        piece.facing = march.facing;
        piece.place = !shown || i == ownPiece ? wish : freeSpot(wish, i);
        if (arrives) {
            piece.at = piece.place;
            piece.turn = piece.facing;
        }
        Piece& flag = flags_[i];
        const SheetPoint goal = land_->view.place(march.goalX, march.goalZ);
        const bool planted = march.present && march.travelling && onLand(goal);
        if (planted && (!flag.shown || apart(flag.place, goal) > 1)) {
            flag.lift = 2 * carryHeight;
            flag.speed = 0;
            flag.dropped = true;
        }
        flag.shown = planted;
        flag.place = flag.at = goal;
    };
    stand(ownPiece);
    for (unsigned i = 0; i < OKVR_SQUADS; ++i)
        stand(i);
}

// The nearest place around the wish which is clear of you and of the pieces
// before this one, starting on the reader's side.
SheetPoint MapBoard::freeSpot(SheetPoint wish, unsigned before) const {
    constexpr float room = 2 * footRadius + 2, quarter = 1.5707963f;
    const auto clear = [&](SheetPoint p) {
        if (apart(p, pieces_[ownPiece].place) < room && pieces_[ownPiece].shown)
            return false;
        for (unsigned i = 0; i < before; ++i)
            if (pieces_[i].shown && apart(p, pieces_[i].place) < room)
                return false;
        return onLand(p);
    };
    if (clear(wish))
        return wish;
    for (int ring = 1; ring <= 4; ++ring)
        for (int i = 0; i < 6 * ring; ++i) {
            const float angle = quarter + (i % 2 ? 1 : -1) * (i + 1) / 2 * 4 * quarter / (6 * ring);
            const SheetPoint spot{wish.x + room * 1.01f * ring * std::cos(angle),
                wish.y + room * 1.01f * ring * std::sin(angle)};
            if (clear(spot))
                return spot;
        }
    return wish;
}

// On a new view everything drops into place, one after the other.
void MapBoard::settle() {
    float height = carryHeight;
    const auto drop = [&](Piece& piece) {
        if (!piece.shown)
            return;
        piece.at = piece.place;
        piece.turn = piece.facing;
        piece.lift = height += .012f;
        piece.speed = 0;
        piece.dropped = false;
    };
    for (Piece& piece : pieces_)
        drop(piece);
    for (Piece& flag : flags_)
        drop(flag);
}

// True when it lands after having been let go of.
bool MapBoard::fall(Piece& piece, float seconds) {
    if (piece.lift <= 0 && piece.speed <= 0)
        return false;
    piece.speed -= gravity * seconds;
    piece.lift += piece.speed * seconds;
    if (piece.lift > 0)
        return false;
    piece.lift = 0;
    // It bounces once, and barely.
    piece.speed = piece.speed < -.3f ? -.22f * piece.speed : 0;
    const bool landed = piece.dropped;
    piece.dropped = false;
    return landed;
}

void MapBoard::move(Piece& piece, float seconds) const {
    const float k = ease(seconds, 11);
    piece.at.x += (piece.place.x - piece.at.x) * k;
    piece.at.y += (piece.place.y - piece.at.y) * k;
    piece.turn += turnTowards(piece.turn, piece.facing) * ease(seconds, 8);
    piece.lean = {};
    // Let go of far away, a piece flies home. On the road it walks in hops.
    constexpr float stride = .9f, hop = .26f;
    if (apart(piece.at, piece.place) > footRadius) {
        piece.lift += (carryHeight - piece.lift) * k;
        piece.speed = 0;
    } else if (piece.travelling && !paused_ && piece.lift <= 0) {
        piece.wait += seconds;
        if (piece.wait > stride) {
            piece.wait = 0;
            piece.speed = hop;
        }
    }
}

bool MapBoard::advance(float seconds) {
    if (!land_ || !std::isfinite(seconds))
        return false;
    seconds = std::clamp(seconds, 0.f, .05f);
    bool landed = false;
    pieces_[lonePiece].shown = held && held.piece == lonePiece;
    for (unsigned i = 0; i < pieceCount; ++i) {
        Piece& piece = pieces_[i];
        if (held && held.piece == i) {
            if (i == lonePiece && !piece.dropped)
                piece.at = held.over;
            // It trails the hand a little, and swings with it.
            const float k = ease(seconds, 22);
            piece.lean = {held.over.x - piece.at.x, held.over.y - piece.at.y};
            piece.at.x += piece.lean.x * k;
            piece.at.y += piece.lean.y * k;
            piece.lift += (held.height - piece.lift) * k;
            piece.speed = 0;
            piece.dropped = true;
            continue;
        }
        move(piece, seconds);
        landed |= fall(piece, seconds) && piece.shown;
        landed |= fall(flags_[i], seconds) && flags_[i].shown;
    }
    if (!pieces_[lonePiece].shown)
        pieces_[lonePiece].dropped = false;
    return landed;
}

void MapBoard::look(unsigned step, unsigned piece) {
    const OkvrMarch& march = marches_[marches_[piece].present ? piece : ownPiece];
    wanted_ = MapView::around(step, march.x, march.z);
}

void MapBoard::keepInView(unsigned piece) {
    const OkvrMarch& march = marches_[piece];
    const float inner = .35f * wanted_.span();
    if (std::abs(march.x - wanted_.x) > inner || std::abs(march.z - wanted_.z) > inner)
        look(wanted_.step, piece);
}

unsigned MapBoard::pieceAt(SheetPoint p) const {
    unsigned found = pieceCount;
    float nearest = footRadius;
    for (unsigned i = 0; i < lonePiece; ++i)
        if (pieces_[i].shown && apart(p, pieces_[i].place) < nearest) {
            nearest = apart(p, pieces_[i].place);
            found = i;
        }
    return found;
}

unsigned MapBoard::pieceAlong(const UiSurface& sheet, Pose ray, float& distance) const {
    const Pose aim = relativePose(sheet.pose, ray);
    const Vec3 direction = rotate(aim.orientation, {0, 0, -1});
    const float radius = bodyRadius * sheet.widthMeters;
    unsigned found = pieceCount;
    distance = 1.e6f;
    for (unsigned i = 0; land_ && i < lonePiece; ++i) {
        if (!pieces_[i].shown)
            continue;
        const float foot = land_->riseAt(pieces_[i].place);
        for (float share : {.15f, .4f, .65f, .9f}) {
            const Vec3 to =
                onSheet(sheet, pieces_[i].place, foot + share * bodyHeight) - aim.position;
            const float along = gearDot(to, direction);
            const Vec3 miss = to - direction * along;
            if (along > 0 && along < distance && gearDot(miss, miss) < radius * radius) {
                distance = along;
                found = i;
            }
        }
    }
    return found;
}

unsigned MapBoard::pieceTouched(const UiSurface& sheet, Vec3 tip) const {
    if (!land_)
        return pieceCount;
    constexpr float overCrown = .02f, reach = 1.35f * footRadius;
    float height = 0;
    const SheetPoint at = below(sheet, tip, height);
    unsigned found = pieceCount;
    float nearest = reach;
    for (unsigned i = 0; i < lonePiece; ++i) {
        const float away = apart(at, pieces_[i].place), foot = land_->riseAt(pieces_[i].place);
        if (pieces_[i].shown && away < nearest && height > foot - .01f
            && height < foot + bodyHeight + overCrown) {
            nearest = away;
            found = i;
        }
    }
    return found;
}

Pose MapBoard::above(const UiSurface& sheet, SheetPoint p) {
    constexpr float clearance = .3f;
    return compose(sheet.pose, {onSheet(sheet, p, clearance), {}});
}

SheetPoint MapBoard::below(const UiSurface& sheet, Vec3 tip, float& height) {
    const Vec3 local = relativePose(sheet.pose, {tip, {}}).position;
    height = local.z / sheet.widthMeters;
    return {(local.x / (sheet.widthMeters * paperShare) + .5f) * mapWidth,
        (.5f - local.y / (sheet.heightMeters * paperShare)) * mapHeight};
}

std::shared_ptr<const MapSheet> MapBoard::sheet() const {
    auto sheet = std::make_shared<MapSheet>();
    sheet->land = land_;
    sheet->intent = held.intent;
    sheet->travellers = unsigned(held.who.count());
    if (pin && land_)
        sheet->pin = land_->view.place(pin->x, pin->z);
    for (unsigned i = 0; i < lonePiece; ++i) {
        const Piece &piece = pieces_[i], &flag = flags_[i];
        if (!piece.shown && !flag.shown)
            continue;
        const auto near = [](SheetPoint p) {
            return SheetPoint{rounded(p.x), rounded(p.y)};
        };
        sheet->marks[i] = {near(piece.place), near(flag.place), piece.shown, flag.shown};
    }
    return sheet;
}

UiSurface MapBoard::raise(
    const UiSurface& sheet, const Piece& piece, const Mesh& mesh, float scale) const {
    constexpr float mostLean = .5f, leanPerPixel = .006f;
    const float across = std::clamp(piece.lean.x * leanPerPixel, -mostLean, mostLean),
                down = std::clamp(piece.lean.y * leanPerPixel, -mostLean, mostLean);
    const Quat lean = multiply(Quat{0, std::sin(-across / 2), 0, std::cos(across / 2)},
        Quat{std::sin(-down / 2), 0, 0, std::cos(down / 2)});
    const Quat turn{0, 0, std::sin(piece.turn / 2), std::cos(piece.turn / 2)};
    UiSurface s;
    s.id = OKVR_MAP_ID;
    s.captureId = sheet.captureId;
    s.shape = Shape::Map;
    s.pose = compose(sheet.pose,
        {onSheet(sheet, piece.at, land_->riseAt(piece.at) + piece.lift), multiply(lean, turn)});
    s.widthMeters = sheet.widthMeters * scale;
    s.heightMeters = sheet.heightMeters * scale;
    s.widthPixels = mapWidth;
    s.heightPixels = mapHeight;
    // The pieces are cut once and live as long as the program.
    s.mesh = {std::shared_ptr<void>(), &mesh};
    return s;
}

std::vector<UiSurface> MapBoard::standing(const UiSurface& sheet) const {
    std::vector<UiSurface> all;
    if (!land_ || !sheet.visible)
        return all;
    const MapPieces& carved = mapPieces();
    for (unsigned i = 0; i < pieceCount; ++i) {
        if (pieces_[i].shown)
            all.push_back(
                raise(sheet, pieces_[i], i == ownPiece ? carved.leader : carved.squad, pieceScale));
        if (flags_[i].shown)
            all.push_back(raise(sheet, flags_[i], carved.flag, flagScale));
    }
    if (!land_->settlements.empty()) {
        UiSurface towns = sheet;
        towns.mesh = {land_, &land_->settlements};
        towns.bounds.reset();
        towns.course = {};
        all.push_back(std::move(towns));
    }
    if (pin) {
        Piece mark;
        mark.at = land_->view.place(pin->x, pin->z);
        if (landBox.contains(int(mark.at.x), int(mark.at.y)))
            all.push_back(raise(sheet, mark, pinMesh(), 1.f));
    }
    return all;
}
} // namespace okvr
