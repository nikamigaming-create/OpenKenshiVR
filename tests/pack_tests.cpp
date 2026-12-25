// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/pack.hpp"
#include "../src/pack_model.hpp"
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>
using namespace okvr;

namespace {
void require(bool condition, const char* msg) {
    if (!condition)
        throw std::runtime_error(msg);
}

std::shared_ptr<const PackModel> makePack(const OkvrPackState& state, unsigned page, int lifted) {
    return modelPack(arrangePack(state, page, lifted));
}

struct Bytes {
    std::vector<uint8_t> data;

    template <class T>
    void put(T v) {
        const auto* p = reinterpret_cast<const uint8_t*>(&v);
        data.insert(data.end(), p, p + sizeof(v));
    }

    size_t chunk(uint16_t type) {
        put(type);
        put(6u);
        return data.size() - 6;
    }

    void close(size_t start) {
        const uint32_t n = uint32_t(data.size() - start);
        std::memcpy(&data[start + 2], &n, 4);
    }
};

void triangle() {
    Bytes m;
    m.put<uint16_t>(0x1000);
    for (char c : std::string("[MeshSerializer_v1.8]\n"))
        m.put(c);
    m.chunk(0x3000);
    m.put<uint8_t>(0);
    m.chunk(0x4000);
    m.put('\n');
    m.put<uint8_t>(0);
    m.put(3u);
    m.put<uint8_t>(0);
    const size_t index = m.data.size();
    for (int i = 0; i < 3; ++i)
        m.put<uint16_t>(uint16_t(i));
    auto geometry = m.chunk(0x5000);
    m.put(3u);
    auto declaration = m.chunk(0x5100), element = m.chunk(0x5110);
    for (int i : {0, 2, 1, 4, 0})
        m.put<uint16_t>(uint16_t(i));
    m.close(element);
    m.close(declaration);
    auto binding = m.chunk(0x5200);
    m.put<uint16_t>(0);
    m.put<uint16_t>(16);
    auto buffer = m.chunk(0x5210);
    for (int i = 0; i < 3; ++i) {
        m.put(0u);
        m.put(Vec3{float(i == 0), float(i == 1), float(i == 2)});
    }
    m.close(buffer);
    m.close(binding);
    m.close(geometry);
    const auto points = readItemShape(m.data);
    require(points.size() == 3 && points[0].x == 1 && points[1].y == 1 && points[2].z == 1,
        "Vertex stride, element or index type");
    auto bad = m.data;
    bad[index] = 3;
    require(readItemShape(bad).empty(), "Index beyond vertex buffer");
    bad = m.data;
    bad[buffer + 2] = 0xff;
    require(readItemShape(bad).empty(), "Oversize data block");
    bad = m.data;
    bad[buffer + 12] = 0xff;
    bad[buffer + 13] = 0xff;
    require(readItemShape(bad).empty(), "Nonfinite position");
    while (!m.data.empty()) {
        m.data.pop_back();
        require(readItemShape(m.data).empty(), "Truncated model accepted");
    }
}

void diffuse(bool installed) {
    std::vector<uint8_t> dds(128 + 16 * 3);
    auto set = [&](int offset, unsigned value) {
        std::memcpy(dds.data() + offset, &value, 4);
    };
    set(0, 0x20534444);
    set(4, 124);
    set(12, 4);
    set(16, 4);
    set(28, 3);
    set(76, 32);
    set(80, 4);
    set(84, 0x35545844);
    auto texture = readItemTexture(dds);
    require(texture.dxt == 5 && texture.mips.size() == 3 && texture.mips[2].width == 1
            && texture.mips[2].pitch == 16,
        "Broken DDS block chain");
    set(112, 0x200);
    require(readItemTexture(dds).mips.empty(), "Unsupported cube map accepted");
    set(112, 0);
    set(12, 9000);
    require(readItemTexture(dds).mips.empty(), "Unbounded image accepted");
    set(12, 4);
    dds.pop_back();
    require(readItemTexture(dds).mips.empty(), "Truncated DDS accepted");
    require(
        itemTexture("data/items/../items/colormap_all.dds").mips.empty(), "Escaping texture path");
    if (installed) {
        auto material =
            itemTexture(R"(.\data\buildings\materials\props_atlas_regular_diffuse.dds)");
        require(!material.mips.empty() && material.mips.front().width <= ItemTexture::maxSize,
            "Cannot read owned props material");
        const auto part = itemShape(R"(.\data\items\meshes\Item_Building_Materials.mesh)");
        require(!part->empty() && part->front().textured,
            "Missing first UV set on local building materials");
    }
}

void stacks() {
    auto state = std::make_unique<OkvrPackState>();
    auto& p = *state;
    p.revision = 12;
    p.sectionCount = 2;
    p.itemCount = 2;
    p.sections[0] = {8, 10, 7, 0, 1, 0, 0, "main"};
    p.sections[1] = {8, 8, 7, 1, 1, 0, 1, "backpack_content"};
    p.items[0] = {{1, 0, 0, 33, 2}, 0, 3, 0, 0, 6, 3, 1, 0, 7, "Supply"};
    p.items[1] = {{1, 0, 0, 44, 3}, 1, 3, 0, 0, 6, 3, 2, 0, 7, "Supply"};
    using namespace okvr_pack;
    require(check(p, 0, 1, 0, 0) == Occupied, "A co-located object alone cannot authorize a merge");
    p.items[0].stackInto[1] = 2;
    require(check(p, 0, 1, 0, 0) == Stack && check(p, 0, 1, 1, 0) == Occupied,
        "Merge must cover exactly the target");
    OkvrPackMove request{12, p.items[0].key, 0, 1, 0, 0};
    require(validMove(p, request, p.owner), "Valid merge request lost");
    ++p.revision;
    require(!validMove(p, request, p.owner), "A changed loadout accepted a delayed merge");
    const auto held = makePack(p, 0, 1);
    require(held->loose
            && std::count_if(held->loose->begin(), held->loose->end(),
                   [](const auto& v) { return (v.color >> 24) == 249; })
                == 6,
        "Quantity tab should remain attached to a lifted stack");
    for (const auto& v : *held->loose)
        require(std::abs(v.point.x) <= .5f && std::abs(v.point.y) <= .5f && v.point.z >= 0,
            "A pile exceeded its cells");
}

void packingPuzzle() {
    using namespace okvr_pack;
    auto data = std::make_unique<OkvrPackState>();
    auto& p = *data;
    p.revision = 23;
    p.sectionCount = 2;
    p.itemCount = 7;
    p.sections[0] = {8, 10, 7, 0, 1, 0, 0, "main"};
    p.sections[1] = {8, 8, 7, 0, 1, 0, 1, "backpack_content"};
    p.items[0] = {{1, 0, 0, 1, 1}, 1, 3, 0, 6, 3, 2, 1, 7, 7, "Fabric"};
    p.items[1] = {{1, 0, 0, 2, 1}, 1, 3, 0, 0, 6, 3, 2, 7, 7, "Supplies"};
    p.items[2] = {{1, 0, 0, 3, 1}, 0, 3, 6, 0, 2, 1, 1, 1, 7, "Kit"};
    p.items[3] = {{1, 0, 0, 4, 1}, 0, 3, 6, 1, 2, 1, 1, 1, 7, "Kit"};
    for (int i = 0; i < 3; ++i)
        p.items[4 + i] = {
            {1, 0, 0, unsigned(5 + i), 1}, 0, 3, 0, 6 - i * 3, 6, 3, 1, 7, 7, "Supplies"};
    p.items[6].stackInto[1] = 2;
    // 22 cells remain free, but no intact 3 by 2 rectangle exists.
    auto positions = [&] {
        unsigned count = 0;
        for (int y = 0; y < 10; ++y)
            for (int x = 0; x < 8; ++x)
                if (allowed(check(p, 0, 0, x, y)))
                    ++count;
        return count;
    };
    require(positions() == 0, "Fragmented space counted as a continuous compartment");
    const auto full = makePack(p, 0, 0);
    const auto& bay = full->layout->bays.front();
    auto drop = [&](const PackLayout& displayed) {
        // Pick up the far end and press it into the fourth column.
        return displayed.placement(0, bay.bounds.x + 3 * bay.pitch + bay.pitch / 2,
            bay.bounds.y + bay.pitch / 2, 2.5f, .5f);
    };
    const auto before = drop(*full->layout);
    require(before.fit == Occupied && before.x == 1 && before.y == 0,
        "Obstruction was silently repacked");
    require(check(p, 6, 1, 0, 0) == Stack, "Space-making stack unavailable");
    // A new game snapshot confirms the merge. Only then is the gap usable.
    ++p.revision;
    --p.itemCount;
    ++p.items[1].quantity;
    const auto space = makePack(p, 0, 0);
    const auto after = drop(*space->layout);
    require(positions() == 8 && after.fit == Fits && before.x == after.x && before.y == after.y
            && before.rect.w == after.rect.w && before.rect.h == after.rect.h,
        "The same six cells should now fit");
    require(check(p, 0, 0, 5, 0) == Occupied && check(p, 0, 0, 6, 0) == Outside,
        "A two-column gap cannot accept a rotated three-column roll");
    require(drop(*full->layout).fit == Occupied, "A later inventory mutated an older preview");
}

void proxyFit() {
    auto p = std::make_unique<OkvrPackState>();
    p->revision = 9;
    p->sectionCount = p->itemCount = 1;
    p->sections[0] = {8, 10, 7, 0, 1, 0, 0, "main"};
    for (int function : {0, 1, 2, 3, 4, 5, 6, 11, 12, 13, 15, 16})
        for (int n : {1, 3}) {
            p->items[0] = {{1, 0, 0, 33, 2}, 0, 1, 0, 0, 1, 1, n, function, 7, "Unmodelled"};
            auto pack = makePack(*p, 0, 0);
            require(pack->loose && !pack->loose->empty(), "Missing stand-in model");
            for (const auto& v : *pack->loose)
                require(std::abs(v.point.x) <= .5f && std::abs(v.point.y) <= .5f && v.point.z >= 0
                        && v.point.z < 1.2f,
                    "Stand-in model crossed the lining or adjacent cells");
        }
}

void layout(bool installed) {
    auto data = std::make_unique<OkvrPackState>();
    auto& pack = *data;
    pack.revision = 3;
    pack.sectionCount = 3;
    pack.itemCount = 2;
    pack.sections[0] = {8, 10, 7, 0, 1, 0, 0, "main"};
    pack.sections[1] = {7, 1, 0, 1, 1, 1, 0, "hip"};
    pack.sections[2] = {12, 9, 7, 0, 1, 0, 1, "backpack"};
    pack.items[0] = {{2, 0, 0, 77, 1}, 1, 7, 0, 0, 7, 1, 1, 5, 0, "Club",
        R"(.\data\items\weapons\mesh\club05.mesh)"};
    pack.items[1] = {{3, 0, 0, 78, 2}, 0, 5, 0, 4, 4, 4, 1, 6, 6, "Cloth",
        R"(.\data\items\armour\meshes\new\Slave Dress.mesh)"};
    const auto worn = makePack(pack, 1, -1);
    require(worn->layout->pages == 2 && worn->layout->bays.size() == 2
            && worn->layout->bays[1].section == 1,
        "Equipped fold");
    const auto bag = makePack(pack, 0, -1);
    require(bag->layout->bays[1].section == 2 && bag->layout->bays.front().section == 0,
        "Wearable bag must use its own section");
    require(bag->bounds && bag->bounds->source == bag->mesh.get(), "Missing acceleration data");
    for (int i = 0; i < 124; ++i) {
        const Vec3 from{.55f * std::sin(i * 1.51f), .3f * std::cos(i * 2.41f), .7f};
        const Vec3 dir{i % 3 ? .051f : 0.f, i % 5 ? -.06f : 0.f, -1.f};
        float a = 0, b = 0, x = 0, y = 0;
        const float brute =
            gearRay(Shape::Pack, from, dir, .681f, .4767f, a, b, i % 2, nullptr, bag->mesh.get());
        const float fast = gearRay(Shape::Pack, from, dir, .681f, .4767f, x, y, i % 2, nullptr,
            bag->mesh.get(), bag->bounds.get());
        require(brute == fast && a == x && b == y, "Skipped a nearer bag triangle");
    }
    if (installed)
        require(worn->models == 2, "Unable to load installed club and cloth");
    auto loops = [](const Mesh& mesh) {
        return std::count_if(
            mesh.begin(), mesh.end(), [](const auto& v) { return (v.color >> 24) == 248; });
    };
    require(loops(*worn->mesh) > 0, "Missing physical retention on the gear flap");
    for (const auto& v : *worn->mesh)
        if ((v.color >> 24) == 248) {
            require(worn->layout->itemAt(int(v.u * packWidth), int(v.v * packHeight)) >= 0
                    && std::isfinite(v.point.z),
                "A retaining loop occupied another item's cells");
        }
    for (int i = 0; i < 2; ++i) {
        const auto drag = makePack(pack, 1, i);
        require(drag->loose && !drag->loose->empty() && drag->loose->size() % 3 == 0,
            "Missing item geometry");
        require(loops(*drag->mesh) < loops(*worn->mesh) && !loops(*drag->loose),
            "A lifted item kept its lining straps");
        require(worn->mesh->size() - loops(*worn->mesh)
                == drag->mesh->size() - loops(*drag->mesh) + drag->loose->size(),
            "Duplicated or lost triangles during lift");
        float nearZ = 10, farZ = -10;
        for (auto& v : *drag->loose) {
            require(std::abs(v.point.x) <= .5f && std::abs(v.point.y) <= .5f && v.point.z >= 0,
                "Protruding item");
            nearZ = std::min(nearZ, v.point.z);
            farZ = std::max(farZ, v.point.z);
        }
        require(farZ > nearZ + .01f, "Flat object");
        if (installed)
            std::cout << "Verified local " << pack.items[i].name << " with "
                      << drag->loose->size() / 3 << " triangles\n";
    }
    using namespace okvr_pack;
    require(check(pack, 0, 2, 5, 8) == Fits && check(pack, 0, 2, 6, 8) == Outside
            && check(pack, 0, 2, -1, 0) == Outside,
        "Extra bag bounds");
    pack.sections[2].enabled = 0;
    require(check(pack, 0, 2, 0, 0) == Unavailable, "Disabled compartment");
    pack.sections[0].limit = 1;
    require(check(pack, 0, 0, 0, 0) == Full, "Equipment count cap");
    pack.overflow = 1;
    require(check(pack, 0, 0, 0, 0) == Unavailable, "Partial publication is unsafe");
    require(
        itemShape("../data/items/weapons/mesh/club05.mesh")->empty(), "Out-of-tree model accepted");
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 2)
            std::filesystem::current_path(argv[1]);
        triangle();
        diffuse(argc == 2);
        stacks();
        packingPuzzle();
        proxyFit();
        layout(argc == 2);
        std::cout << "Backpack geometry, native footprints and bounded mesh decoding passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
