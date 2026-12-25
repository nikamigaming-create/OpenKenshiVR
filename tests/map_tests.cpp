// SPDX-License-Identifier: GPL-3.0-or-later
// Reads terrain and a painted map made up here in the formats Kenshi uses.
#include "map_files.hpp"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace okvr;
namespace fs = std::filesystem;

namespace {
void require(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}

// Runs in an empty folder of its own, as the plugin runs in the game's.
struct Folder {
    fs::path before = fs::current_path(), here = fs::temp_directory_path() / "okvr-map-test";

    Folder() {
        fs::remove_all(here);
        fs::create_directories(here / "data/newland/land");
        fs::create_directories(here / "data/gui/gfx");
        fs::current_path(here);
    }

    ~Folder() {
        fs::current_path(before);
        std::error_code ignored;
        fs::remove_all(here, ignored);
    }
};

template <class T>
void put(std::ofstream& out, T value) {
    out.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

constexpr int terrainSide = 1025;

// Rises to the east, with the sea along the western edge.
void writeTerrain() {
    std::ofstream out("data/newland/land/fullmap.tif", std::ios::binary);
    constexpr uint32_t first = 256;
    out.write("II*\0", 4);
    put(out, uint32_t(8));
    const uint32_t tags[][2] = {
        {256, terrainSide}, {257, terrainSide}, {258, 16}, {259, 1}, {273, first}};
    put(out, uint16_t(std::size(tags)));
    for (const auto& tag : tags) {
        put(out, uint16_t(tag[0]));
        put(out, uint16_t(4));
        put(out, uint32_t(1));
        put(out, tag[1]);
    }
    out.seekp(first);
    for (int y = 0; y < terrainSide; ++y)
        for (int x = 0; x < terrainSide; ++x)
            put(out, uint16_t(x < 200 ? 0 : 40 * x));
}

// Red in the northern half and blue in the southern one, at every size.
void writePainting() {
    std::ofstream out("data/gui/gfx/GUI_Map.dds", std::ios::binary);
    constexpr uint32_t side = 2048;
    uint32_t header[32]{};
    std::memcpy(header, "DDS ", 4);
    header[3] = header[4] = side;
    std::memcpy(&header[21], "DXT1", 4);
    out.write(reinterpret_cast<const char*>(header), sizeof(header));
    for (uint32_t size = side; size >= 4; size /= 2)
        for (uint32_t block = 0; block < (size / 4) * (size / 4); ++block) {
            const uint16_t color = block / (size / 4) < size / 8 ? 0xf800 : 0x001f;
            put(out, color);
            put(out, uint16_t(0));
            put(out, uint32_t(0));
        }
}

void placesAgree() {
    const MapView view = MapView::around(1, 20000, -30000);
    const SheetPoint at = view.place(21000, -35000);
    require(std::abs(view.worldX(at) - 21000) < 2 && std::abs(view.worldZ(at) + 35000) < 2,
        "A place on the sheet is another place in the world");
    require(view.place(0, -1000).y < view.place(0, 1000).y, "North is not up");
    const MapView corner = MapView::around(2, 1.e6f, -1.e6f);
    require(std::abs(corner.x + corner.span() / 2 - OKVR_WORLD_SPAN / 2) < 1,
        "The map looks past the end of the world");
}

void readsTheGame() {
    const MapView world = MapView::around(0, 0, 0);
    const auto heights = readHeights(world, 101);
    require(heights.size() == 101 * 101, "The terrain was not read");
    require(heights[50 * 101 + 5] == 0 && heights[50 * 101 + 90] > heights[50 * 101 + 40],
        "The terrain is not where it belongs");
    // A nearer view must show the same ground at the same place.
    const MapView near = MapView::around(2, 60000, 0);
    const auto closer = readHeights(near, 101);
    const int column = int((near.x / OKVR_WORLD_SPAN + .5f) * 100 + .5f);
    require(std::abs(closer[50 * 101 + 50] - heights[50 * 101 + column]) < .01f,
        "Two views disagree about the ground");
    for (const MapView& view : {world, near}) {
        const auto painted = readPainting(view, 128);
        require(painted.size() == 128 * 128 && painted[10 * 128 + 64] == 0xff0000
                && painted[120 * 128 + 64] == 0x0000ff,
            "The painted map is upside down or miscoloured");
    }
}

void raisesTheLand() {
    auto towns = std::make_shared<Towns>(2);
    (*towns)[0] = {"Seen", 50000, 0, 0};
    (*towns)[1] = {"Too small for the world", 60000, 0, 1};
    const auto world = surveyLand(MapView{}, towns);
    const SheetPoint sea{landBox.x + 60.f, 560}, hill{landBox.x + 900.f, 560};
    require(world->riseAt(sea) == 0 && world->riseAt(hill) > .005f, "The land lies flat");
    const size_t one = world->settlements.size();
    require(one && surveyLand(MapView::around(1, 50000, 0), towns)->settlements.size() == 2 * one,
        "Small towns do not appear on a nearer map");
    float highest = 0;
    for (const auto& v : world->mesh)
        highest = std::max(highest, v.point.z);
    require(highest < .08f, "The land is taller than the pieces on it");
}
} // namespace

int main() {
    try {
        placesAgree();
        Folder folder;
        require(
            readHeights({}, 64).empty() && readPainting({}, 64).empty(), "Missing files were read");
        require(surveyLand({}, std::make_shared<Towns>())->riseAt({500, 500}) == 0,
            "Without the game's files the map must stay flat");
        writeTerrain();
        writePainting();
        readsTheGame();
        raisesTheLand();
        std::cout << "Campaign map places, terrain, painting, relief and towns passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
