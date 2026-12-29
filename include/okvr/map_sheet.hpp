// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gear_mesh.hpp"
#include "slate.hpp"
#include "squad_page.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <optional>
#include <vector>

// The campaign map: the land lies on the left of the sheet, and the company
// is listed on the right. North, where z falls, is up.
namespace okvr {
constexpr int mapWidth = 1600, mapHeight = 1120;
constexpr float mapAspect = float(mapWidth) / mapHeight;
constexpr SlateBox landBox{40, 40, 1040, 1040};
constexpr int legendLeft = 1118, legendWidth = 442;

// Pieces are numbered like the squads in the roster. One more is you, and one
// stands in for a single person on their way to be sent somewhere.
constexpr unsigned ownPiece = OKVR_SQUADS, lonePiece = ownPiece + 1, pieceCount = lonePiece + 1;
constexpr unsigned PieceKey = SquadKeysEnd;

constexpr unsigned mapRows = 5;
constexpr SlateBox mapMoreBox{1370, 138, 190, 84}, mapClearBox{1370, 882, 190, 74};

inline SlateBox mapMemberBox(unsigned row) {
    return {legendLeft, 236 + int(row) * 86, legendWidth, 80};
}

constexpr SlateBox mapStowBox{1370, 40, 190, 76}, mapFollowBox{legendLeft, 690, 216, 80},
    mapHoldBox{legendLeft + 226, 690, 216, 80}, mapBecomeBox{legendLeft, 782, 216, 80},
    mapJournalBox{legendLeft + 226, 782, 216, 80}, mapFarBox{legendLeft, 960, 216, 96},
    mapNearBox{legendLeft + 226, 960, 216, 96};

// A place on the sheet in pixels.
struct SheetPoint {
    float x{}, y{};

    bool operator==(SheetPoint b) const { return x == b.x && y == b.y; }
};

inline float apart(SheetPoint a, SheetPoint b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

// An ink mark belongs to the world. Zooming or moving the table never moves it.
struct Waypoint {
    float x{}, z{};
};

enum class MapIntent { None, Mark, Walk, Follow, Select, Cancel };

// The part of the world which the land box shows.
struct MapView {
    static constexpr unsigned steps = 3;
    unsigned step{}; // Zero for the whole world. Each step comes three times nearer.
    float x{}, z{};  // The middle, in the game's units

    bool operator==(const MapView& b) const { return step == b.step && x == b.x && z == b.z; }

    float span() const {
        float side = OKVR_WORLD_SPAN;
        for (unsigned i = 0; i < step; ++i)
            side /= 3;
        return side;
    }

    // Around a place, without looking past the end of the world.
    static MapView around(unsigned step, float x, float z) {
        MapView view{std::min(step, steps - 1)};
        const float limit = (OKVR_WORLD_SPAN - view.span()) / 2;
        view.x = std::clamp(x, -limit, limit);
        view.z = std::clamp(z, -limit, limit);
        return view;
    }

    SheetPoint place(float worldX, float worldZ) const {
        return {landBox.x + ((worldX - x) / span() + .5f) * landBox.w,
            landBox.y + ((worldZ - z) / span() + .5f) * landBox.h};
    }

    float worldX(SheetPoint p) const { return x + ((p.x - landBox.x) / landBox.w - .5f) * span(); }

    float worldZ(SheetPoint p) const { return z + ((p.y - landBox.y) / landBox.h - .5f) * span(); }
};

using Towns = std::vector<OkvrTown>;

// The pieces which were modelled with the map, each standing at the origin.
struct MapPieces {
    Mesh board, leader, squad, flag, town, hamlet;
};

const MapPieces& mapPieces();

// The mesh is measured in widths of the sheet, and its y in heights. The paper
// leaves a border of hide.
constexpr float paperShare = .976f;

inline Vec3 sheetToMesh(SheetPoint p, float rise) {
    return {(p.x / mapWidth - .5f) * paperShare, (.5f - p.y / mapHeight) * paperShare, rise};
}

// One view of the land, raised from the paper, with its towns set on it.
struct MapLand {
    static constexpr int cells = 144;

    MapView view;
    std::shared_ptr<const Towns> towns;
    std::vector<float> rise;    // (cells + 1) squared, above the paper
    std::vector<uint32_t> tint; // Of the land box: how much light the ink leaves
    Mesh mesh, settlements;     // Only the first is in the way of a finger
    std::unique_ptr<GearBounds> bounds;

    float riseAt(SheetPoint p) const;
};

// Reads the player's own copy of the game's terrain and painted map. Without
// them the sheet stays blank, and the towns still stand where they belong.
std::shared_ptr<const MapLand> surveyLand(MapView view, std::shared_ptr<const Towns> towns);

// Where a piece stands and is bound on the sheet, to the nearest few pixels.
struct MapMark {
    SheetPoint at, goal;
    bool shown{}, travelling{};

    bool operator==(const MapMark& b) const {
        return at == b.at && goal == b.goal && shown == b.shown && travelling == b.travelling;
    }
};

// What the art of the map depends on, besides the company.
struct MapSheet {
    std::shared_ptr<const MapLand> land;
    std::array<MapMark, pieceCount> marks;
    std::optional<SheetPoint> pin;
    MapIntent intent{};
    unsigned travellers{};

    bool operator==(const MapSheet& b) const {
        return land == b.land && marks == b.marks && pin == b.pin && intent == b.intent
            && travellers == b.travellers;
    }
};
} // namespace okvr
