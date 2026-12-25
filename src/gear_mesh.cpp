// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/gear_mesh.hpp"
#include "gear_shapes.hpp"
#include <cstring>
#include <fstream>

namespace okvr {
namespace {
struct Asset {
    Mesh mesh;
    std::unique_ptr<GearBounds> bounds;
    std::shared_ptr<GearFinish> finish;
};

Asset& asset(Shape shape) {
    static Asset all[9];
    return all[unsigned(shape) < std::size(all) ? unsigned(shape) : 0];
}

struct GearHeader {
    char magic[4];
    uint32_t vertices, size, levels, reserved;
};

constexpr uint32_t maxVertices = 300000, maxFinish = 4096;

size_t blockBytes(unsigned size) {
    return size_t(size / 4) * (size / 4) * 16;
}

bool validHeader(const GearHeader& h, size_t fileSize) {
    if (std::memcmp(h.magic, "OKG1", 4) || h.reserved || !h.vertices || h.vertices % 3
        || h.vertices > maxVertices || h.size < 4 || h.size > maxFinish || (h.size & (h.size - 1)))
        return false;
    unsigned levels = 0;
    size_t chain = 0;
    for (unsigned n = h.size; n >= 4; n /= 2, ++levels)
        chain += blockBytes(n);
    return h.levels == levels
        && fileSize == sizeof(h) + h.vertices * sizeof(GearVertex) + 2 * chain;
}

bool validVertex(const GearVertex& p) {
    for (float x : {p.point.x, p.point.y, p.point.z, p.u, p.v, p.materialU, p.materialV})
        if (!(std::abs(x) < 4))
            return false;
    const unsigned material = gearMaterial(p.color);
    return material == LiveSurface || material == BakedFinish || gearTab(material);
}

void install(Shape shape, Mesh mesh, std::shared_ptr<GearFinish> finish) {
    auto& slot = asset(shape);
    slot.mesh = std::move(mesh);
    slot.finish = std::move(finish);
    slot.bounds = std::make_unique<GearBounds>(slot.mesh);
}

std::vector<uint8_t> readFile(const std::wstring& path) {
    constexpr std::streamoff limit = 64 << 20;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const auto length = in ? std::streamoff(in.tellg()) : 0;
    if (length <= 0 || length >= limit)
        return {};
    std::vector<uint8_t> bytes(static_cast<size_t>(length));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), length))
        return {};
    return bytes;
}
} // namespace

const Mesh& gearMesh(Shape shape) {
    const auto& loaded = asset(shape).mesh;
    if (!loaded.empty())
        return loaded;
    static const Mesh none, bracer = gear::buildBracer(), book = gear::buildBook(),
                            slate = gear::buildSlate();
    switch (shape) {
    case Shape::Bracer:
        return bracer;
    case Shape::Book:
        return book;
    case Shape::Slate:
        return slate;
    default:
        return none;
    }
}

const GearBounds* gearBounds(Shape shape) {
    return asset(shape).bounds.get();
}

const GearFinish* gearFinish(Shape shape) {
    return asset(shape).finish.get();
}

bool readGear(const std::vector<uint8_t>& bytes, Mesh& mesh, GearFinish& finish) {
    static_assert(sizeof(GearVertex) == 32, "Gear files store engine vertices");
    GearHeader header{};
    if (bytes.size() < sizeof(header))
        return false;
    std::memcpy(&header, bytes.data(), sizeof(header));
    if (!validHeader(header, bytes.size()))
        return false;
    Mesh points(header.vertices);
    const uint8_t* at = bytes.data() + sizeof(header);
    std::memcpy(points.data(), at, points.size() * sizeof(GearVertex));
    if (!std::all_of(points.begin(), points.end(), validVertex))
        return false;
    at += points.size() * sizeof(GearVertex);
    finish = {};
    finish.size = header.size;
    for (auto* chain : {&finish.colour, &finish.surface})
        for (unsigned n = header.size; n >= 4; n /= 2) {
            chain->emplace_back(at, at + blockBytes(n));
            at += blockBytes(n);
        }
    mesh = std::move(points);
    return true;
}

unsigned loadGear(const std::wstring& directory, std::string& report) {
    const struct {
        const wchar_t* file;
        const char* name;
        Shape shape;
    } files[] = {{L"book.okg", "book", Shape::Book}, {L"slate.okg", "slate", Shape::Slate},
        {L"bracer.okg", "bracer", Shape::Bracer}, {L"pack.okg", "pack", Shape::Pack},
        {L"case.okg", "case", Shape::Case}, {L"map.okg", "map", Shape::Map}};

    unsigned count = 0;
    for (const auto& f : files) {
        Mesh mesh;
        auto finish = std::make_shared<GearFinish>();
        const bool valid = readGear(readFile(directory + L"\\" + f.file), mesh, *finish);
        report += std::string(report.empty() ? "" : ", ") + f.name
            + (valid ? "=" + std::to_string(mesh.size() / 3) + " triangles" : "=built-in shape");
        if (!valid)
            continue;
        ++count;
        install(f.shape, std::move(mesh), finish);
    }
    return count;
}
} // namespace okvr
