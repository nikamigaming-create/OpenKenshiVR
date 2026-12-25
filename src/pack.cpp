// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/pack.hpp"
#include "pack_bag.hpp"
#include "pack_goods.hpp"
#include "pack_model.hpp"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <execution>

namespace okvr {
const PackBay* PackLayout::at(int u, int v) const {
    for (const auto& bay : bays)
        if (bay.bounds.contains(u, v))
            return &bay;
    return nullptr;
}

const PackBay* PackLayout::bayOf(unsigned section) const {
    for (const auto& bay : bays)
        if (bay.section == section)
            return &bay;
    return nullptr;
}

int PackLayout::itemAt(int u, int v) const {
    const auto* bay = at(u, v);
    if (!bay)
        return -1;
    for (unsigned i = 0; i < state.itemCount; ++i) {
        const auto& it = state.items[i];
        if (it.section == bay->section && bay->rect(it.x, it.y, it.width, it.height).contains(u, v))
            return int(i);
    }
    return -1;
}

PackDrop PackLayout::placement(unsigned index, int u, int v, float grabX, float grabY) const {
    const auto* bay = at(u, v);
    if (!bay || index >= state.itemCount)
        return {};
    const auto& item = state.items[index];
    // Grip offsets are measured in cells so the same end stays in hand as
    // a long object crosses from a compact scabbard to the main compartment.
    const int x = int(std::round((u - bay->bounds.x) / float(bay->pitch) - grabX));
    const int y = int(std::round((v - bay->bounds.y) / float(bay->pitch) - grabY));
    return {int(bay->section), x, y, bay->rect(x, y, item.width, item.height),
        okvr_pack::check(state, index, bay->section, x, y)};
}

namespace {
constexpr size_t vertexBudget = 240000;
constexpr PackRect mainWell{773, 101, 804, 905}, flapWell{34, 100, 606, 824};
constexpr int smallestPocketPitch = 20;

// Copies only the items in use, and marks a state which cannot be laid out.
void copyState(const OkvrPackState& from, OkvrPackState& to) {
    if (from.itemCount > OKVR_PACK_ITEMS || from.sectionCount > OKVR_PACK_SECTIONS) {
        to.overflow = 1;
        return;
    }
    std::memcpy(&to, &from, offsetof(OkvrPackState, items) + from.itemCount * sizeof(OkvrPackItem));
    const auto sectionsEnd = to.sections + to.sectionCount;
    const auto itemsEnd = to.items + to.itemCount;
    const bool sound = std::all_of(to.sections, sectionsEnd, [](const auto& s) {
        return okvr_pack::insideSize(s.width, s.height);
    }) && std::all_of(to.items, itemsEnd, [&](const auto& it) {
        return it.section < to.sectionCount
            && okvr_pack::inside(to.sections[it.section], it.x, it.y, it.width, it.height);
    });
    if (!sound)
        to.overflow = 1;
}

// The largest whole-pixel grid which fits the well, centred in it.
PackBay fitBay(const OkvrPackState& state, unsigned id, const PackRect& well) {
    const auto& s = state.sections[id];
    const int pitch = std::min(well.w / s.width, well.h / s.height);
    const int w = pitch * s.width, h = pitch * s.height;
    return {id, {well.x + (well.w - w) / 2, well.y + (well.h - h) / 2, w, h}, pitch};
}

// The left leaf has a separate stitched compartment for each equipped section.
const PackRect* pocketFor(const OkvrPackSection& section) {
    static constexpr struct {
        const char* name;
        PackRect well;
    } pockets[] = {{"back", {55, 65, 576, 102}}, {"hip", {55, 226, 368, 52}},
        {"belt", {492, 226, 116, 102}}, {"head", {64, 342, 224, 150}},
        {"shirt", {64, 553, 224, 100}}, {"legs", {64, 712, 224, 216}},
        {"boots", {64, 985, 224, 106}}, {"backpack_attach", {350, 388, 272, 215}},
        {"armour", {350, 671, 272, 268}}};

    if (!section.equipped || section.bag)
        return nullptr;
    for (const auto& pocket : pockets)
        if (!std::strcmp(pocket.name, section.name))
            return &pocket.well;
    return nullptr;
}

struct Compartments {
    int main = -1;
    std::vector<PackBay> equipment;
    std::vector<unsigned> extra; // Unknown or oversized sections need a full leaf.
};

Compartments sortSections(const OkvrPackState& state) {
    Compartments out;
    for (unsigned i = 0; i < state.sectionCount; ++i) {
        const auto& section = state.sections[i];
        if (!section.equipped && !section.bag && out.main < 0) {
            out.main = int(i);
            continue;
        }
        const PackRect* well = pocketFor(section);
        const PackBay bay = well ? fitBay(state, i, *well) : PackBay{};
        if (bay.pitch >= smallestPocketPitch)
            out.equipment.push_back(bay);
        else
            out.extra.push_back(i);
    }
    return out;
}

// One shelf at a time. The lid keeps the bill or their clothing.
void arrangeStock(PackLayout& out, unsigned page) {
    auto sections = sortSections(out.state);
    auto& shelves = sections.extra;
    if (sections.main >= 0)
        shelves.insert(shelves.begin(), unsigned(sections.main));
    out.pages = std::max(1u, unsigned(shelves.size()));
    out.page = page % out.pages;
    if (!shelves.empty())
        out.bays.push_back(fitBay(out.state, shelves[out.page], mainWell));
    out.bays.insert(out.bays.end(), sections.equipment.begin(), sections.equipment.end());
}

// Open straight into an equipped backpack. The inventory lining stays
// accessible on the left for transfers in either direction. The last page
// shows the inventory beside everything worn.
void arrangeOwn(PackLayout& out, unsigned page) {
    const auto sections = sortSections(out.state);
    out.pages = 1 + unsigned(sections.extra.size());
    out.page = page % out.pages;
    const bool bagOpen = out.page < sections.extra.size();
    if (sections.main >= 0)
        out.bays.push_back(
            fitBay(out.state, unsigned(sections.main), bagOpen ? flapWell : mainWell));
    if (bagOpen)
        out.bays.push_back(fitBay(out.state, sections.extra[out.page], mainWell));
    else
        out.bays.insert(out.bays.end(), sections.equipment.begin(), sections.equipment.end());
}

class ContactShadow {
    static constexpr int width = packWidth / PackModel::shadeScale,
                         height = packHeight / PackModel::shadeScale;
    static constexpr uint8_t darkness = 140;
    std::vector<uint8_t> shade_ = std::vector<uint8_t>(width * height);

    // Light falls from the upper left, so the shadow slides with height.
    static Vec3 project(Vec3 p) {
        return {.25f * (p.x + 3 + .27f * p.z), .25f * (-p.y + 4 + .36f * p.z), 0};
    }

public:
    void cover(Vec3 first, Vec3 second, Vec3 third) {
        const Vec3 a = project(first), b = project(second), c = project(third);
        const float area = gearCross(b - a, c - a).z;
        if (std::abs(area) < 1.e-5f)
            return;
        const int x0 = std::max(0, int(std::min({a.x, b.x, c.x})));
        const int y0 = std::max(0, int(std::min({a.y, b.y, c.y})));
        const int x1 = std::min(width - 1, int(std::max({a.x, b.x, c.x})));
        const int y1 = std::min(height - 1, int(std::max({a.y, b.y, c.y})));
        auto inside = [&](Vec3 from, Vec3 to, Vec3 p) {
            return gearCross(to - from, p - from).z * area >= 0;
        };
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const Vec3 p{x + .5f, y + .5f, 0};
                if (inside(a, b, p) && inside(b, c, p) && inside(c, a, p))
                    shade_[y * width + x] = darkness;
            }
    }

    std::vector<uint8_t> blurred() && {
        auto next = shade_;
        for (int stride : {1, width, 1, width}) {
            for (int i = stride; i < width * height - stride; ++i)
                next[i] = uint8_t((shade_[i - stride] + shade_[i] * 2 + shade_[i + stride]) / 4);
            next.swap(shade_);
        }
        return std::move(shade_);
    }
};

// Project the actual packed silhouette onto the canvas in lining space.
// Bake a contact mask once per loadout, shared by both eyes. Its shadow
// leaves with the object as soon as the trigger lifts it.
std::vector<uint8_t> contactShadow(const Mesh& mesh) {
    ContactShadow shadow;
    for (size_t i = 0; i + 2 < mesh.size(); i += 3) {
        const unsigned material = gearMaterial(mesh[i].color);
        if (material == PackedObject || material == RetainingLoop)
            shadow.cover(mesh[i].point, mesh[i + 1].point, mesh[i + 2].point);
    }
    return std::move(shadow).blurred();
}

// The user's hand can turn to a different compartment. The mesh, finish and
// tally of the lifted item remain independent of the visible page's contents.
void addItem(PackModel& out, Bag& bag, unsigned index) {
    const PackLayout& layout = *out.layout;
    const auto& item = layout.state.items[index];
    const bool lifted = int(index) == layout.lifted;
    const PackBay* bay = layout.bayOf(item.section);
    if (!bay && !lifted)
        return;
    Goods goods;
    const auto shape = itemShape(item.model);
    const size_t used = lifted ? 0 : bag.m.size();
    const size_t budget = used < vertexBudget ? vertexBudget - used : 0;
    const bool modelled = shape->size() <= budget && goods.model(item, *shape);
    if (modelled)
        ++out.models;
    else
        goods.proxy(item);
    goods.pile(item, budget);
    if (modelled && item.diffuse[0] && shape->front().textured) {
        auto& finishes = lifted ? out.looseFinishes : out.finishes;
        finishes.push_back({unsigned(used), unsigned(goods.m.size()), item.diffuse});
    }
    if (lifted) {
        goods.tally(item);
        goods.placeInHand(item);
        out.loose = std::make_shared<Mesh>(std::move(goods.m));
    } else {
        goods.retain(item, bay->bounds.x < packSpine);
        goods.tally(item);
        goods.placeIn(*bay, item);
        bag.m.insert(bag.m.end(), goods.m.begin(), goods.m.end());
    }
}
} // namespace

std::shared_ptr<const PackLayout> arrangePack(
    const OkvrPackState& state, unsigned page, int lifted, bool stock) {
    auto layout = std::make_shared<PackLayout>();
    copyState(state, layout->state);
    layout->lifted = lifted;
    layout->stock = stock;
    if (!layout->state.overflow) {
        if (stock)
            arrangeStock(*layout, page);
        else
            arrangeOwn(*layout, page);
    }
    return layout;
}

std::shared_ptr<const PackModel> modelPack(std::shared_ptr<const PackLayout> layout) {
    auto model = std::make_shared<PackModel>();
    model->layout = std::move(layout);
    const PackLayout& from = *model->layout;
    Bag bag;
    const Mesh& container = gearMesh(from.stock ? Shape::Case : Shape::Pack);
    if (container.empty())
        bag.shell();
    else
        bag.lining();
    for (const auto& bay : from.bays)
        bag.stitch(bay);
    if (!from.state.overflow) {
        const auto begin = from.state.items, end = begin + from.state.itemCount;
        // Files are read side by side. The goods then share one vertex budget.
        std::for_each(std::execution::par, begin, end,
            [](const OkvrPackItem& item) { itemShape(item.model); });
        for (unsigned i = 0; i < from.state.itemCount; ++i)
            addItem(*model, bag, i);
    }
    model->shade = contactShadow(bag.m);
    bag.finish();
    // Appended last, so every finish span above keeps its position.
    bag.m.insert(bag.m.end(), container.begin(), container.end());
    model->mesh = std::make_shared<Mesh>(std::move(bag.m));
    model->bounds = std::make_shared<GearBounds>(*model->mesh);
    return model;
}
} // namespace okvr
