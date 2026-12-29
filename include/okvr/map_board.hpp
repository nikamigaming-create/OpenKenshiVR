// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "background.hpp"
#include "map_sheet.hpp"
#include "ui_interaction.hpp"

namespace okvr {
// The campaign map as a thing on a table: a view of the land, and the carved
// pieces which walk on it, are picked up, and fall back into place.
class MapBoard {
public:
    // What the hand carries: a squad by its piece, or one person by name.
    struct Held {
        unsigned piece = pieceCount;
        unsigned squad = ownPiece; // A name plate travels from its own squad
        int member = -1;
        Marks who;
        unsigned hand{};
        bool direct{};   // Between the fingers, not at the end of a ray
        SheetPoint over; // The place on the sheet below it
        float height{};  // Above that place, in widths of the sheet
        bool marking{};
        MapIntent intent{};
        std::optional<SheetPoint> pressed; // Where the unassisted ray landed at pickup

        explicit operator bool() const { return marking || piece < pieceCount; }
    } held;

    // The player's own navigation pin never enters a native squad request.
    std::optional<Waypoint> pin;
    Waypoint destination(SheetPoint at) const;
    UiSurface::Course course() const;
    bool changingView() const { return !land_ || !(wanted_ == land_->view); }

    // Follow the world. Views are surveyed by a worker, unless deferred.
    void sync(const OkvrAtlasState& atlas, bool paused, std::launch work);
    void leaveWorld();
    // Let the pieces move. True when one has just been set down hard.
    bool advance(float seconds);

    // Bring a piece into view, as near as asked for.
    void look(unsigned step, unsigned piece);
    // Leave the view alone while the piece stands well inside it.
    void keepInView(unsigned piece);

    const MapView& view() const { return wanted_; }

    const std::shared_ptr<const MapLand>& land() const { return land_; }

    SheetPoint placeOf(unsigned piece) const { return pieces_[piece].place; }

    // The piece standing at a point of the sheet, or pieceCount.
    unsigned pieceAt(SheetPoint p) const;
    // The nearest piece along a ray, and how far away it is.
    unsigned pieceAlong(const UiSurface& sheet, Pose ray, float& distance) const;
    // The piece whose body is at the fingertips, or pieceCount.
    unsigned pieceTouched(const UiSurface& sheet, Vec3 tip) const;
    // A ray straight down on a place, from above anything which stands there.
    static Pose above(const UiSurface& sheet, SheetPoint p);
    static SheetPoint below(const UiSurface& sheet, Vec3 tip, float& height);

    std::shared_ptr<const MapSheet> sheet() const;
    // Everything which stands on the sheet, each as a surface of its own.
    std::vector<UiSurface> standing(const UiSurface& sheet) const;

private:
    // Lengths across the sheet are pixels, and heights are widths of it.
    struct Piece {
        SheetPoint place, at, lean;
        float facing{}, turn{}, lift{}, speed{}, wait{};
        bool shown{}, travelling{}, dropped{};
    };

    void settle();
    void place(const OkvrAtlasState& atlas);
    SheetPoint freeSpot(SheetPoint wish, unsigned before) const;
    void move(Piece& piece, float seconds) const;
    static bool fall(Piece& piece, float seconds);
    UiSurface raise(
        const UiSurface& sheet, const Piece& piece, const Mesh& mesh, float scale) const;

    MapView wanted_{1};
    std::shared_ptr<const MapLand> land_;
    std::shared_ptr<const Towns> towns_ = std::make_shared<Towns>();
    Background<std::shared_ptr<const MapLand>> surveying_;
    std::array<Piece, pieceCount> pieces_, flags_;
    std::array<OkvrMarch, pieceCount> marches_{};
    uint64_t revision_{};
    bool paused_{};
};

// The compass shows a horizontal bearing relative to the viewer's heading.
// The face is painted only for changes to the rounded distance.
struct Bearing {
    int meters = -1;
    UiSurface::Needle needle;
};

Bearing bearingTo(Waypoint pin, Pose worldHead, float unitsPerMeter);
} // namespace okvr
