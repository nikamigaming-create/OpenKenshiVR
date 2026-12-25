// SPDX-License-Identifier: GPL-3.0-or-later
// Raises the land out of the sheet, inks it, and sets the towns on it.
#include "gear_shapes.hpp"
#include "map_files.hpp"
#include <execution>
#include <numeric>

namespace okvr {
namespace {
constexpr int side = landBox.w, corners = MapLand::cells + 1;
static_assert(landBox.w == landBox.h, "The world is a square");
constexpr float seaLevel = .0008f;
constexpr float townScale = .19f;

template <class F>
void eachRow(F work) {
    std::vector<int> rows(static_cast<size_t>(side));
    std::iota(rows.begin(), rows.end(), 0);
    std::for_each(std::execution::par, rows.begin(), rows.end(), work);
}

float smooth(float from, float to, float x) {
    const float t = std::clamp((x - from) / (to - from), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}

// Heights of the land box, softened so that single stones do not show.
class Ground {
    std::vector<float> heights_;

public:
    explicit Ground(const MapView& view) {
        const auto raw = readHeights(view, side);
        if (raw.empty())
            return;
        heights_.resize(raw.size());
        eachRow([&](int y) {
            for (int x = 0; x < side; ++x) {
                float sum = 0;
                for (int j = -1; j <= 1; ++j)
                    for (int i = -1; i <= 1; ++i)
                        sum += raw[index(x + i, y + j)] * float((2 - i * i) * (2 - j * j));
                heights_[index(x, y)] = sum / 16;
            }
        });
    }

    bool known() const { return !heights_.empty(); }

    float at(int x, int y) const { return heights_[index(x, y)]; }

    float lowest() const { return *std::min_element(heights_.begin(), heights_.end()); }

    static size_t index(int x, int y) {
        return size_t(std::clamp(y, 0, side - 1)) * side + std::clamp(x, 0, side - 1);
    }
};

std::vector<float> raise(const Ground& ground, unsigned step) {
    std::vector<float> rise(size_t(corners) * corners);
    if (!ground.known())
        return rise;
    // Nearer views would flatten out at the same scale.
    constexpr float scales[MapView::steps] = {.085f, .14f, .22f}, tallest = .075f;
    const float floor = ground.lowest();
    for (int j = 0; j < corners; ++j)
        for (int i = 0; i < corners; ++i) {
            const int edge = std::min({i, j, corners - 1 - i, corners - 1 - j});
            const float height = ground.at(i * side / MapLand::cells, j * side / MapLand::cells);
            const float raised = (height - floor) * scales[step];
            rise[size_t(j) * corners + i] =
                tallest * (1 - std::exp(-raised / tallest)) * smooth(0, 9, float(edge));
        }
    return rise;
}

// Steps from every pixel of water to the nearest shore.
std::vector<float> shoreDistance(const Ground& ground) {
    std::vector<float> away(size_t(side) * side);
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x)
            away[Ground::index(x, y)] = ground.at(x, y) > seaLevel ? 0.f : 1.e6f;
    const auto relax = [&](int x, int y, int from) {
        float& here = away[Ground::index(x, y)];
        here = std::min({here, away[Ground::index(x + from, y)] + 1,
            away[Ground::index(x, y + from)] + 1, away[Ground::index(x + from, y + from)] + 1.414f,
            away[Ground::index(x - from, y + from)] + 1.414f});
    };
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x)
            relax(x, y, -1);
    for (int y = side; y-- > 0;)
        for (int x = side; x-- > 0;)
            relax(x, y, 1);
    return away;
}

// Pen lines which follow the shore out to sea, each fainter than the last.
float waveInk(float away) {
    float ink = away < 1.6f ? .75f : 0;
    float line = 7, strength = .42f;
    for (int i = 0; i < 4; ++i, line += 7 + 3.f * i, strength *= .72f)
        ink = std::max(ink, strength * std::max(0.f, 1 - std::abs(away - line)));
    return ink;
}

struct Light {
    float r, g, b;
};

uint32_t packed(Light c) {
    const auto byte = [](float x) {
        return uint32_t(std::clamp(x, 0.f, 1.f) * 255 + .5f);
    };
    return byte(c.r) << 16 | byte(c.g) << 8 | byte(c.b);
}

// The painted map as a wash of brown ink with a little of its own colour.
Light wash(uint32_t painted, float shade) {
    const Light c{
        (painted >> 16 & 255) / 255.f, (painted >> 8 & 255) / 255.f, (painted & 255) / 255.f};
    const float grey = .30f * c.r + .59f * c.g + .11f * c.b;
    const float strength = std::clamp((.40f + .95f * grey) * shade, .12f, 1.f);
    const float depth = 1 - strength;
    const auto channel = [&](float own, float sepia) {
        const float cast = grey > .02f ? 1 + .45f * (own / grey - 1) : 1;
        return (1 - depth * sepia) * std::clamp(cast, .7f, 1.25f);
    };
    return {channel(c.r, .82f), channel(c.g, 1.f), channel(c.b, 1.16f)};
}

std::vector<uint32_t> inkLand(const Ground& ground, const MapView& view) {
    std::vector<uint32_t> tint(size_t(side) * side, 0xffffff);
    const auto painting = readPainting(view, side);
    if (!ground.known() || painting.empty())
        return tint;
    const auto away = shoreDistance(ground);
    // Lit from the upper left, like everything else in the hands.
    constexpr float steepness[MapView::steps] = {34, 70, 150};
    eachRow([&](int y) {
        for (int x = 0; x < side; ++x) {
            const size_t i = Ground::index(x, y);
            if (away[i] > 0) {
                const float ink = waveInk(away[i]);
                tint[i] = packed({.90f - .62f * ink, .95f - .70f * ink, .97f - .78f * ink});
                continue;
            }
            const float east = ground.at(x + 1, y) - ground.at(x - 1, y),
                        south = ground.at(x, y + 1) - ground.at(x, y - 1);
            const float slope = (east * .55f + south * .8f) * steepness[view.step];
            tint[i] = packed(wash(painting[i], std::clamp(1 - slope, .45f, 1.35f)));
        }
    });
    return tint;
}

void add(Mesh& to, const Mesh& piece, Vec3 at, float scale) {
    for (GearVertex v : piece) {
        v.point = at + v.point * scale;
        to.push_back(v);
    }
}

// The paper: a fine grid under the land, and plain strips around it.
void layPaper(MapLand& land) {
    const auto corner = [&](float x, float y, float rise) {
        return GearVertex{
            sheetToMesh({x, y}, rise), x / mapWidth, y / mapHeight, withMaterial(0, LiveSurface)};
    };
    const auto quad = [&](float left, float top, float right, float bottom, const float(&rise)[4]) {
        const auto a = corner(left, top, rise[0]), b = corner(right, top, rise[1]),
                   c = corner(left, bottom, rise[2]), d = corner(right, bottom, rise[3]);
        land.mesh.insert(land.mesh.end(), {a, c, b, b, c, d});
    };
    constexpr float flat[4]{};
    constexpr float left = landBox.x, top = landBox.y, right = landBox.x + landBox.w,
                    bottom = landBox.y + landBox.h;
    quad(0, 0, left, mapHeight, flat);
    quad(left, 0, right, top, flat);
    quad(left, bottom, right, mapHeight, flat);
    quad(right, 0, mapWidth, mapHeight, flat);
    constexpr float cell = float(side) / MapLand::cells;
    for (int j = 0; j < MapLand::cells; ++j)
        for (int i = 0; i < MapLand::cells; ++i) {
            const float* const above = &land.rise[size_t(j) * corners + i];
            const float* const below = above + corners;
            quad(left + i * cell, top + j * cell, left + (i + 1) * cell, top + (j + 1) * cell,
                {above[0], above[1], below[0], below[1]});
        }
}

void setTowns(MapLand& land) {
    constexpr float margin = 24;
    for (const auto& town : *land.towns) {
        const SheetPoint at = land.view.place(town.x, town.z);
        if (town.detail > land.view.step || at.x < landBox.x + margin || at.y < landBox.y + margin
            || at.x > landBox.x + landBox.w - margin || at.y > landBox.y + landBox.h - margin)
            continue;
        add(land.settlements, town.detail ? mapPieces().hamlet : mapPieces().town,
            sheetToMesh(at, land.riseAt(at)), townScale);
    }
}

// The pieces stand in a row to the right of the board in the model.
MapPieces cutPieces(const Mesh& model) {
    MapPieces pieces;
    Mesh* const row[] = {&pieces.leader, &pieces.squad, &pieces.flag, &pieces.town, &pieces.hamlet};
    constexpr float firstPlace = 1, pitch = .5f;
    for (size_t i = 0; i + 2 < model.size(); i += 3) {
        const int place = int(std::floor((model[i].point.x - firstPlace) / pitch + .5f));
        Mesh* const to = place < 0        ? &pieces.board
            : place < int(std::size(row)) ? row[place]
                                          : nullptr;
        for (size_t k = i; to && k < i + 3; ++k) {
            GearVertex v = model[k];
            if (place >= 0)
                v.point.x -= firstPlace + pitch * place;
            to->push_back(v);
        }
    }
    return pieces;
}
} // namespace

const MapPieces& mapPieces() {
    static const MapPieces pieces = [] {
        const Mesh& model = gearMesh(Shape::Map);
        if (!model.empty())
            return cutPieces(model);
        MapPieces plain;
        plain.leader = plain.squad = gear::buildPeg(.24f);
        plain.flag = gear::buildPeg(.18f);
        plain.town = plain.hamlet = gear::buildPeg(.08f);
        return plain;
    }();
    return pieces;
}

float MapLand::riseAt(SheetPoint p) const {
    const float x = std::clamp((p.x - landBox.x) / landBox.w * cells, 0.f, float(cells)),
                y = std::clamp((p.y - landBox.y) / landBox.h * cells, 0.f, float(cells));
    const int i = std::min(int(x), cells - 1), j = std::min(int(y), cells - 1);
    const float* const above = &rise[size_t(j) * corners + i];
    const float* const below = above + corners;
    const float u = x - i, v = y - j;
    return (above[0] * (1 - u) + above[1] * u) * (1 - v) + (below[0] * (1 - u) + below[1] * u) * v;
}

std::shared_ptr<const MapLand> surveyLand(MapView view, std::shared_ptr<const Towns> towns) {
    auto land = std::make_shared<MapLand>();
    land->view = view;
    land->towns = std::move(towns);
    const Ground ground(view);
    land->rise = raise(ground, view.step);
    land->tint = inkLand(ground, view);
    land->mesh = mapPieces().board;
    layPaper(*land);
    setTowns(*land);
    land->bounds = std::make_unique<GearBounds>(land->mesh);
    return land;
}
} // namespace okvr
