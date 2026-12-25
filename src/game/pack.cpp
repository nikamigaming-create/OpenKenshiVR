// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <cstring>
#include <map>
#include <string>
#include <kenshi/Globals.h>
#include <kenshi/Character.h>
#include <kenshi/GameData.h>
#include <kenshi/GameWorld.h>
#include <kenshi/Inventory.h>
#include <kenshi/gui/InventoryGUI.h>
#include "pack.hpp"
#include "identity.hpp"
#include "okvr/pack_rules.hpp"

namespace okvr_game {
namespace {
// Inventory records can supply their own finish or inherit the first
// material on the base item. Only publish names of local texture files.
void readDiffuse(OkvrPackItem& out, Item* item) {
    GameData* data = item->getGameData();
    if (!data || !ou)
        return;
    GameData* material = item->materialData;
    const auto* list = data->getReferenceListIfExists("material");
    for (int pass = 0; pass < 2; ++pass) {
        if (pass && list && !list->empty())
            material = (*list)[0].getPtr(&ou->gamedata);
        if (!material)
            continue;
        const auto found = material->filesdata.find("texture map");
        if (found == material->filesdata.end() || found->second.empty()
            || found->second.size() >= sizeof(out.diffuse))
            continue;
        strcpy_s(out.diffuse, found->second.c_str());
        break;
    }
}

// Neither locked, nor needed by the game where it is.
bool mayLeave(Item* item, const InventorySection* section) {
    return !item->deathItem && !item->isLockedArmour() && section->enabled && item->quantity > 0;
}

// True when an item stands across the boundary above this row.
struct Crossing {
    const Ogre::vector<InventorySection::SectionItem>::type& entries;

    explicit Crossing(const InventorySection* section) : entries(section->getItems()) {}

    bool operator()(int row) const {
        for (unsigned i = 0; i < entries.size(); ++i)
            if (entries[i].y < row && entries[i].y + entries[i].h > row)
                return true;
        return false;
    }

    bool anyBetween(int first, int end) const {
        for (unsigned i = 0; i < entries.size(); ++i)
            if (entries[i].y >= first && entries[i].y < end)
                return true;
        return false;
    }

private:
    Crossing& operator=(const Crossing&);
};

// One look at an inventory. The published state names every section and item
// by index; this keeps the native object behind each index for as long as the
// look lasts.
struct LivePack {
    InventorySection* sections[OKVR_PACK_SECTIONS];
    Item* items[OKVR_PACK_ITEMS];
    int firstRow[OKVR_PACK_SECTIONS], rows[OKVR_PACK_SECTIONS];

    static bool hasRoom(const OkvrPackState& state, const InventorySection* native, int rowCount) {
        return state.sectionCount < OKVR_PACK_SECTIONS
            && okvr_pack::insideSize(native->width, rowCount);
    }

    OkvrPackSection& addSection(
        OkvrPackState& state, InventorySection* native, int first, int rowCount) {
        sections[state.sectionCount] = native;
        firstRow[state.sectionCount] = first;
        rows[state.sectionCount] = rowCount;
        OkvrPackSection& part = state.sections[state.sectionCount++];
        memset(&part, 0, sizeof(part));
        part.width = native->width;
        part.height = rowCount;
        part.enabled = native->enabled;
        return part;
    }

    void append(OkvrPackState& state, InventorySection* native, bool bag) {
        if (!native)
            return;
        if (!hasRoom(state, native, native->height)
            || native->name.size() >= sizeof(state.sections[0].name)) {
            state.overflow = 1;
            return;
        }
        InventorySection** end = sections + state.sectionCount;
        if (std::find(sections, end, native) != end)
            return;
        OkvrPackSection& part = addSection(state, native, 0, native->height);
        part.slot = native->limitedSlot;
        part.limit = native->itemsLimit;
        part.equipped = native->isAnEquippedItemSection;
        part.bag = bag;
        strcpy_s(part.name, native->name.c_str());
    }

    void appendShelves(OkvrPackState& state, InventorySection* native) {
        const int height = native ? native->height : 0, shelfRows = okvr_pack::shelfRows;
        if (height <= shelfRows || native->isAnEquippedItemSection) {
            append(state, native, false);
            return;
        }
        const Crossing goods(native);
        for (int first = 0; first < height;) {
            const int end = okvr_pack::shelfEnd(first, height, goods);
            if (goods.anyBetween(first, end)) {
                if (!hasRoom(state, native, end - first)) {
                    state.overflow = 1;
                    return;
                }
                OkvrPackSection& shelf = addSection(state, native, first, end - first);
                shelf.height = std::min(std::max(end - first, shelfRows), height - first);
                shelf.slot = native->limitedSlot;
                strcpy_s(shelf.name, "shelf");
            }
            first = end;
        }
        // Even an empty shop has a shelf to show.
        if (!state.sectionCount && !state.overflow) {
            OkvrPackSection& shelf = addSection(state, native, 0, height);
            shelf.height = shelfRows;
            strcpy_s(shelf.name, "shelf");
        }
    }

    // Null, and marked as overflow, when the item cannot be described.
    OkvrPackItem* put(
        OkvrPackState& state, unsigned section, const InventorySection::SectionItem& entry) {
        Item* item = entry.item;
        if (!item || state.itemCount >= OKVR_PACK_ITEMS || entry.w != item->itemWidth
            || entry.h != item->itemHeight
            || !okvr_pack::inside(state.sections[section], entry.x, entry.y, entry.w, entry.h)) {
            state.overflow = 1;
            return 0;
        }
        items[state.itemCount] = item;
        OkvrPackItem& out = state.items[state.itemCount++];
        memset(&out, 0, sizeof(out));
        out.key = keyOf(item->getHandle());
        out.section = section;
        out.x = entry.x;
        out.y = entry.y;
        out.width = entry.w;
        out.height = entry.h;
        out.quantity = item->quantity;
        out.slot = item->slotType;
        out.function = item->itemFunction;
        strncpy_s(out.name, item->getName().c_str(), _TRUNCATE);
        const std::string model = item->getModelName();
        if (model.size() < sizeof(out.model))
            strcpy_s(out.model, model.c_str());
        readDiffuse(out, item);
        return &out;
    }

    // Somebody else's goods can be lifted out, never rearranged in place.
    void readStock(InventoryGUI* window, OkvrPackState& state) {
        memset(&state, 0, offsetof(OkvrPackState, items));
        RootObject* holder = window ? window->getCallbackObject() : 0;
        if (!holder || !window->isVisible() || !window->getInventory())
            return;
        state.owner = keyOf(holder->getHandle());
        for (auto it = window->inventorySections.begin(); it != window->inventorySections.end();
            ++it)
            if (it->second)
                appendShelves(state, window->getSection(it->first));
        for (unsigned i = 0; i < state.sectionCount; ++i)
            if (!readShelf(state, i))
                return;
    }

    bool readShelf(OkvrPackState& state, unsigned section) {
        const auto& entries = sections[section]->getItems();
        for (unsigned i = 0; i < entries.size(); ++i) {
            InventorySection::SectionItem entry = entries[i];
            entry.y -= firstRow[section];
            // A shelf shows only what stands on it.
            if (entry.y < 0 || entry.y >= rows[section])
                continue;
            OkvrPackItem* out = put(state, section, entry);
            if (!out)
                return false;
            if (mayLeave(entry.item, sections[section]))
                out->compatible = 1u << section;
        }
        return true;
    }

    void read(InventoryGUI* window, Character* owner, OkvrPackState& state) {
        memset(&state, 0, offsetof(OkvrPackState, items));
        if (!window || !owner || !window->isVisible() || !owner->isPlayerCharacter()
            || !window->getInventory() || window->getInventory() != owner->getInventory())
            return;
        state.owner = keyOf(owner->getHandle());
        for (auto it = window->inventorySections.begin(); it != window->inventorySections.end();
            ++it)
            if (it->second)
                append(state, window->getSection(it->first), false);
        ContainerItem* bag = window->getBackpack();
        appendBag(state, bag);
        for (unsigned i = 0; i < state.sectionCount; ++i) {
            const auto& entries = sections[i]->getItems();
            for (unsigned j = 0; j < entries.size(); ++j) {
                OkvrPackItem* out = put(state, i, entries[j]);
                if (!out)
                    return;
                if (mayLeave(entries[j].item, sections[i]))
                    out->compatible = compatibleSections(state, *out, entries[j].item, owner, bag);
            }
        }
        findMerges(state);
    }

    // A wearable bag owns extra storage even when its child GUI is closed.
    void appendBag(OkvrPackState& state, ContainerItem* bag) {
        Inventory* inventory = bag && bag->itemFunction == ITEM_CONTAINER ? bag->getInventory() : 0;
        if (!inventory)
            return;
        state.bag = keyOf(bag->getHandle());
        const lektor<InventorySection*>& parts = inventory->getAllSections();
        for (unsigned i = 0; i < parts.size(); ++i)
            append(state, parts[i], true);
    }

    unsigned compatibleSections(const OkvrPackState& state, const OkvrPackItem& what, Item* item,
        Character* owner, ContainerItem* bag) const {
        RaceLimiter* races = RaceLimiter::getSingleton();
        const bool wearable =
            races && item->getGameData() && races->canEquip(item->getGameData(), owner);
        const bool container = item == bag || item->itemFunction == ITEM_CONTAINER;
        unsigned compatible = 0;
        for (unsigned i = 0; i < state.sectionCount; ++i) {
            const OkvrPackSection& section = state.sections[i];
            if (!section.enabled || (section.slot != ATTACH_NONE && !wearable)
                || (section.bag && container) || !sections[i]->isLimitedSlotCompatible(item))
                continue;
            if (what.quantity == 1 || i == what.section
                || item->isStackable(sections[i]) >= what.quantity)
                compatible |= 1u << i;
        }
        return compatible;
    }

    typedef std::multimap<GameData*, unsigned> Stacks;

    // Item stacks outside the equipment slots which still have room.
    Stacks openStacks(const OkvrPackState& state) const {
        Stacks open;
        for (unsigned i = 0; i < state.itemCount; ++i) {
            const unsigned section = state.items[i].section;
            GameData* kind = items[i]->getGameData();
            if (!state.sections[section].equipped && kind
                && items[i]->isStackable(sections[section]) > items[i]->quantity)
                open.insert(std::make_pair(kind, i));
        }
        return open;
    }

    // Native addItem may distribute across several partial stacks. Only
    // offer a merge when one target can accept the entire source, so
    // the preview names exactly the cells which will change.
    void findMerges(OkvrPackState& state) const {
        const Stacks open = openStacks(state);
        for (unsigned i = 0; i < state.itemCount; ++i) {
            OkvrPackItem& source = state.items[i];
            if (!source.compatible)
                continue;
            unsigned seen = 0;
            const auto range = open.equal_range(items[i]->getGameData());
            for (auto it = range.first; it != range.second; ++it) {
                const unsigned j = it->second;
                const OkvrPackItem& target = state.items[j];
                const unsigned bit = 1u << target.section;
                if (i == j || !(source.compatible & bit) || target.key.type != source.key.type)
                    continue;
                const int room = items[j]->isStackable(sections[target.section]) - target.quantity;
                if (room < 1 || !items[j]->canStackWith(items[i]))
                    continue;
                const bool sole = !(seen & bit) && target.compatible && room >= source.quantity;
                source.stackInto[target.section] = sole ? static_cast<uint16_t>(j + 1) : 0;
                seen |= bit;
            }
        }
    }
};

// A new look has no revision of its own, so it takes the one it is held against.
bool adoptIfUnchanged(OkvrPackState& current, const OkvrPackState& seen) {
    current.revision = seen.revision;
    return !memcmp(&current, &seen, packBytes(seen));
}

// Who takes what leaves a container: the second trader, if there is one, but
// never the container itself.
struct Receivers {
    InventoryGUI *first, *preferred;

    explicit Receivers(InventoryGUI* from) : first(0), preferred(0) {
        from->getTrader1Trader2(first, preferred);
        if (!preferred)
            preferred = first;
        if (preferred == from)
            preferred = 0;
    }
};

// The same choice of price Kenshi makes when the money changes hands. Goods
// which were just traded can be returned for what they cost.
int priceOf(Item* item, bool player) {
    Ogre::vector<StringPair>::type lines;
    item->getBuyBackGUIInfo(lines);
    return item->getValueSingle(player != !lines.empty());
}

bool canAct(Character* character) {
    return character && !character->isDead() && !character->isUnconcious();
}

bool moveMatches(const OkvrPackMove& move, const OkvrPackState& seen) {
    return move.revision && move.revision == seen.revision && !seen.overflow
        && move.index < seen.itemCount && okvr_pack::same(seen.items[move.index].key, move.item)
        && seen.items[move.index].compatible;
}

// The game's own quick-trade button, pressed on one cell of a container.
struct QuickTrade {
    InventoryGUI* from;
    InventoryGUI* to;
    InventoryGUI* fallback; // Takes over when the first receiver is full.
    InventorySection* section;
    std::string sectionName;
    Item* item;
    int column, row;

    unsigned press(bool first) const {
        return from->RClickAutoTrade(sectionName, column, row, to, true, first).value;
    }

    // Once for each unit. Something is better than nothing.
    unsigned move(int units) {
        typedef InventoryGUI::TradeResult Result;
        for (int moved = 0; moved < units; ++moved) {
            if (moved && section->getItemAt(column, row) != item)
                break;
            unsigned result = press(moved == 0);
            if (result == Result::NO_ROOM && fallback && fallback != to) {
                to = fallback;
                result = press(true);
            }
            if (result != Result::OK)
                return moved ? unsigned(Result::OK) : result;
        }
        return Result::OK;
    }
};

// The container on screen that holds this section, opened if it is a closed
// bag. Null when the bag does not open at once.
InventoryGUI* windowOf(const OkvrPackSection& section, InventoryGUI* pack) {
    if (!section.bag)
        return pack;
    if (!pack->childInventory || !pack->childInventory->isVisible())
        pack->showBackpack(true);
    InventoryGUI* bag = pack->childInventory;
    return bag && bag->isVisible() ? bag : 0;
}

// One item on its way from its cell to another, inside one inventory.
struct Relocation {
    InventoryGUI* window;
    InventorySection *source, *destination;
    Item* item;
    Item* stack; // Joins this stack instead of taking free cells, if any.
    int oldX, oldY, x, y, width, height, quantity;

    bool targetAccepts() const {
        return !stack
            || (stack != item && stack->canStackWith(item)
                && stack->isStackable(destination) - stack->quantity >= item->quantity);
    }

    bool cellsClear() const {
        for (int row = 0; row < height; ++row)
            for (int column = 0; column < width; ++column) {
                if (source->getItemAt(oldX + column, oldY + row) != item)
                    return false;
                Item* there = destination->getItemAt(x + column, y + row);
                if (stack ? there != stack : (there && there != item))
                    return false;
            }
        return true;
    }

    bool merge() const {
        const int expected = stack->quantity + quantity;
        // Native merge owns the consumed instance on success. Never touch
        // that pointer again or manually edit either stack's quantity.
        const bool added = destination->addItem(item, quantity);
        if (!added && !destination->hasItem(item) && !source->hasItem(item))
            source->_addItem(item, oldX, oldY);
        window->refreshAllSections();
        return added && destination->getItemAt(x, y) == stack && stack->quantity == expected;
    }

    bool place() const {
        destination->_addItem(item, x, y);
        const bool placed = destination->hasItem(item) && destination->getItemAt(x, y) == item;
        if (!placed) {
            if (destination->hasItem(item))
                destination->removeItem(item);
            if (!source->hasItem(item))
                source->_addItem(item, oldX, oldY);
        }
        window->refreshAllSections();
        return placed;
    }
};
} // namespace

size_t packBytes(const OkvrPackState& state) {
    return offsetof(OkvrPackState, items) + state.itemCount * sizeof(OkvrPackItem);
}

void snapshotPack(InventoryGUI* window, Character* owner, OkvrPackState& state) {
    LivePack live;
    live.read(window, owner, state);
}

size_t tradeBytes(const OkvrTradeState& state) {
    return offsetof(OkvrTradeState, stock) + packBytes(state.stock);
}

InventoryGUI* tradePartner(InventoryGUI* mine) {
    if (!mine || !mine->isVisible())
        return 0;
    InventoryGUI* other = Receivers(mine).preferred;
    return other && other->isVisible() && other->getCallbackObject()
            && other->getCallbackObject() != mine->getCallbackObject()
        ? other
        : 0;
}

void snapshotTrade(
    InventoryGUI* mine, InventoryGUI* theirs, const OkvrPackState& pack, OkvrTradeState& state) {
    memset(&state, 0, offsetof(OkvrTradeState, stock) + offsetof(OkvrPackState, items));
    if (!mine || !theirs || !mine->getInventory() || !theirs->getInventory())
        return;
    LivePack live;
    live.readStock(theirs, state.stock);
    if (!state.stock.sectionCount)
        return;
    state.paid = theirs->isTradingForMoney(mine);
    state.myMoney = mine->getInventory()->getMoney();
    state.theirMoney = theirs->getInventory()->getMoney();
    strncpy_s(state.title, theirs->getCallbackObject()->getName().c_str(), _TRUNCATE);
    state.offerRevision = pack.revision;
    if (!state.paid)
        return;
    for (unsigned i = 0; i < state.stock.itemCount; ++i)
        state.price[i] = priceOf(live.items[i], false);
    for (unsigned i = 0; i < pack.itemCount; ++i) {
        if (Item* item = handleOf(pack.items[i].key).getItem())
            state.offer[i] = priceOf(item, true);
    }
}

unsigned tradeItem(InventoryGUI* mine, InventoryGUI* theirs, Character* owner,
    const OkvrPackState& pack, const OkvrTradeState& published, unsigned mode,
    const OkvrPackMove& move) {
    typedef InventoryGUI::TradeResult Result;
    const bool take = mode == OKVR_TRADE_TAKE;
    const bool knownMode = take || mode == OKVR_TRADE_GIVE;
    if (!knownMode || !canAct(owner))
        return Result::ERROR_INVALID;
    // Only what was seen in the hand may change owner. Look again first.
    const OkvrPackState& seen = take ? published.stock : pack;
    static OkvrPackState current = {};
    LivePack live;
    if (take)
        live.readStock(theirs, current);
    else
        live.read(mine, owner, current);
    if (!moveMatches(move, seen) || !adoptIfUnchanged(current, seen))
        return Result::ERROR_INVALID;
    const OkvrPackItem& what = current.items[move.index];
    InventoryGUI* from = take ? theirs : windowOf(current.sections[what.section], mine);
    if (!from)
        return OKVR_TRADE_OPEN_BAG;
    const Receivers receivers(from);
    InventoryGUI* to = receivers.preferred;
    if (!to)
        return Result::ERROR_INVALID;
    const bool paid = from->isTradingForMoney(to);
    Item* item = live.items[move.index];
    // A fence asks for confirmation at the desktop mouse position, which has
    // no meaning here. Such goods are sold from the full menu.
    if (!take && paid && item->isStolen(true))
        return OKVR_TRADE_STOLEN;
    InventorySection* section = live.sections[what.section];
    QuickTrade trade;
    trade.from = from;
    trade.to = to;
    trade.fallback = receivers.first;
    trade.section = section;
    trade.sectionName = section->name;
    trade.item = item;
    trade.column = what.x;
    trade.row = what.y + live.firstRow[what.section];
    // One unit for money, exactly like a click. Free goods move as they are held.
    return trade.move(paid ? 1 : what.quantity);
}

bool movePackItem(InventoryGUI* window, Character* owner, const OkvrPackState& published,
    const OkvrPackMove& move) {
    if (!canAct(owner) || !okvr_pack::validMove(published, move, keyOf(owner->getHandle())))
        return false;
    // A slot may have changed since the last frame, even in this input batch.
    // Re-read all occupied cells before touching inventory. No OS cursor,
    // native mouse item, item copies or drop-to-world path are involved.
    static OkvrPackState current = {};
    LivePack live;
    live.read(window, owner, current);
    if (!adoptIfUnchanged(current, published))
        return false;
    const OkvrPackItem& what = current.items[move.index];
    const bool merge =
        okvr_pack::check(current, move.index, move.destination, move.x, move.y) == okvr_pack::Stack;
    Relocation relocation;
    relocation.window = window;
    relocation.source = live.sections[what.section];
    relocation.destination = live.sections[move.destination];
    relocation.item = live.items[move.index];
    relocation.stack = merge ? live.items[what.stackInto[move.destination] - 1] : 0;
    relocation.oldX = what.x;
    relocation.oldY = what.y;
    relocation.x = move.x;
    relocation.y = move.y;
    relocation.width = what.width;
    relocation.height = what.height;
    relocation.quantity = what.quantity;
    if (!relocation.source->hasItem(relocation.item)
        || !relocation.destination->canItemGoHere(relocation.item, move.x, move.y)
        || !relocation.targetAccepts() || !relocation.cellsClear())
        return false;
    // Kenshi's exact-coordinate insertion is a void operation with native
    // equipment, inventory-list, weight and GUI callbacks. Undo a failed
    // insertion at the original cell before returning control to the game.
    if (!relocation.source->removeItem(relocation.item))
        return false;
    return merge ? relocation.merge() : relocation.place();
}
} // namespace okvr_game
