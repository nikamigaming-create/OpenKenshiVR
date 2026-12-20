// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstring>
#include <cstddef>
#include <map>
#include <kenshi/Globals.h>
#include <kenshi/Character.h>
#include <kenshi/GameData.h>
#include <kenshi/GameWorld.h>
#include <kenshi/Inventory.h>
#include <kenshi/gui/InventoryGUI.h>
#include "pack.hpp"
#include "okvr/pack_rules.hpp"

namespace okvr_game {
namespace {
OkvrObjectKey keyOf(const hand& h) {
    const OkvrObjectKey key={unsigned(h.type),h.container,h.containerSerial,h.index,h.serial};
    return key;
}
// Inventory records can supply their own finish or inherit the first
// material on the base item. Only publish names of local texture files.
void readDiffuse(OkvrPackItem& out,Item* item) {
    GameData* data=item->getGameData();
    if(!data || !ou)return;
    GameData* material=item->materialData;
    const auto* list=data->getReferenceListIfExists("material");
    for(int pass=0;pass<2;++pass) {
        if(pass && list && !list->empty())material=(*list)[0].getPtr(&ou->gamedata);
        if(!material)continue;
        const auto found=material->filesdata.find("texture map");
        if(found==material->filesdata.end() || found->second.empty() || found->second.size()>=sizeof(out.diffuse))continue;
        strcpy_s(out.diffuse,found->second.c_str());
        break;
    }
}
struct LivePack {
    InventorySection* sections[OKVR_PACK_SECTIONS];
    Item* items[OKVR_PACK_ITEMS];
    void append(OkvrPackState& state,InventorySection* native,bool bag) {
        if(!native)return;
        if(state.sectionCount==OKVR_PACK_SECTIONS || native->name.size()>=sizeof(state.sections[0].name)
            || !okvr_pack::insideSize(native->width,native->height)) {state.overflow=1;return;}
        for(unsigned i=0;i<state.sectionCount;++i)if(sections[i]==native)return;
        sections[state.sectionCount]=native;
        OkvrPackSection& part=state.sections[state.sectionCount++];
        memset(&part,0,sizeof(part));
        part.width=native->width;part.height=native->height;part.slot=native->limitedSlot;
        part.limit=native->itemsLimit;part.enabled=native->enabled;
        part.equipped=native->isAnEquippedItemSection;part.bag=bag;
        strcpy_s(part.name,native->name.c_str());
    }
    void read(InventoryGUI* window,Character* owner,OkvrPackState& state) {
        memset(&state,0,offsetof(OkvrPackState,items));
        if(!window || !owner || !window->isVisible() || !owner->isPlayerCharacter() ||
            !window->getInventory() || window->getInventory()!=owner->getInventory())return;
        state.owner=keyOf(owner->getHandle());
        for(auto it=window->inventorySections.begin();it!=window->inventorySections.end();++it)
            if(it->second)append(state,window->getSection(it->first),false);
        // A wearable bag owns extra storage even when its child GUI is closed.
        ContainerItem* bag=window->getBackpack();
        if(bag && bag->itemFunction==ITEM_CONTAINER)if(Inventory* inventory=bag->getInventory()) {
            state.bag=keyOf(bag->getHandle());
            const lektor<InventorySection*>& parts=inventory->getAllSections();
            for(unsigned i=0;i<parts.size();++i)append(state,parts[i],true);
        }
        RaceLimiter* races=RaceLimiter::getSingleton();
        typedef std::multimap<GameData*,unsigned> Stacks;
        Stacks targets;
        for(unsigned i=0;i<state.sectionCount;++i) {
            const auto& entries=sections[i]->getItems();
            for(unsigned j=0;j<entries.size();++j) {
                const InventorySection::SectionItem& entry=entries[j];
                Item* item=entry.item;
                if(!item || state.itemCount>=OKVR_PACK_ITEMS || entry.w!=item->itemWidth || entry.h!=item->itemHeight
                    || !okvr_pack::inside(state.sections[i],entry.x,entry.y,entry.w,entry.h)) {state.overflow=1;return;}
                items[state.itemCount]=item;
                OkvrPackItem& out=state.items[state.itemCount++];
                memset(&out,0,sizeof(out));
                out.key=keyOf(item->getHandle());out.section=i;
                out.x=entry.x;out.y=entry.y;out.width=entry.w;out.height=entry.h;
                out.quantity=item->quantity;out.slot=item->slotType;out.function=item->itemFunction;
                strncpy_s(out.name,item->getName().c_str(),_TRUNCATE);
                const std::string model=item->getModelName();
                if(model.size()<sizeof(out.model))strcpy_s(out.model,model.c_str());
                readDiffuse(out,item);
                if(!state.sections[i].equipped && item->getGameData() && item->isStackable(sections[i])>item->quantity)
                    targets.insert(std::make_pair(item->getGameData(),state.itemCount-1));
                if(item->deathItem || item->isLockedArmour() || !sections[i]->enabled || item->quantity<1)continue;
                const bool wearable=races && item->getGameData() && races->canEquip(item->getGameData(),owner);
                for(unsigned d=0;d<state.sectionCount;++d) {
                    const OkvrPackSection& dst=state.sections[d];
                    if(!dst.enabled || (dst.slot!=ATTACH_NONE && !wearable) ||
                        (dst.bag && (item==bag || item->itemFunction==ITEM_CONTAINER)))continue;
                    if(sections[d]->isLimitedSlotCompatible(item) &&
                       (out.quantity==1 || d==i || item->isStackable(sections[d])>=out.quantity))out.compatible|=1u<<d;
                }
            }
        }
        // Native addItem may distribute across several partial stacks. Only
        // offer a merge when one target can accept the entire source, so
        // the preview names exactly the cells which will change.
        for(unsigned i=0;i<state.itemCount;++i) {
            OkvrPackItem& source=state.items[i];
            if(!source.compatible)continue;
            unsigned seen=0;
            const auto range=targets.equal_range(items[i]->getGameData());
            for(auto it=range.first;it!=range.second;++it) {
                const unsigned j=it->second;
                const OkvrPackItem& to=state.items[j];
                const unsigned d=to.section,bit=1u<<d;
                if(i==j || !(source.compatible&bit) || to.key.type!=source.key.type)continue;
                const int room=items[j]->isStackable(sections[d])-to.quantity;
                if(room<1 || !items[j]->canStackWith(items[i]))continue;
                source.stackInto[d]=!(seen&bit) && to.compatible && room>=source.quantity?static_cast<unsigned short>(j+1):0;
                seen|=bit;
            }
        }
    }
};
}

size_t packBytes(const OkvrPackState& state) {
    return offsetof(OkvrPackState,items)+state.itemCount*sizeof(OkvrPackItem);
}
void snapshotPack(InventoryGUI* window,Character* owner,OkvrPackState& state) {
    LivePack live;
    live.read(window,owner,state);
}
bool movePackItem(InventoryGUI* window,Character* owner,const OkvrPackState& published,const OkvrPackMove& move) {
    if(!owner || owner->isDead() || owner->isUnconcious() ||
        !okvr_pack::validMove(published,move,keyOf(owner->getHandle())))return false;
    // A slot may have changed since the last frame, even in this input batch.
    // Re-read all occupied cells before touching inventory. No OS cursor,
    // native mouse item, item copies or drop-to-world path are involved.
    static OkvrPackState current={};
    LivePack live;
    live.read(window,owner,current);
    current.revision=published.revision;
    if(packBytes(current)!=packBytes(published) || memcmp(&current,&published,packBytes(current)))return false;
    Item* item=live.items[move.index];
    const OkvrPackItem& old=current.items[move.index];
    InventorySection* src=live.sections[old.section];
    InventorySection* dst=live.sections[move.destination];
    if(!src->hasItem(item) || !dst->canItemGoHere(item,move.x,move.y))return false;
    const bool merge=okvr_pack::check(current,move.index,move.destination,move.x,move.y)==okvr_pack::Stack;
    Item* target=merge?live.items[old.stackInto[move.destination]-1]:0;
    if(merge && (!target || target==item || !target->canStackWith(item) ||
        target->isStackable(dst)-target->quantity<item->quantity))return false;
    for(int y=0;y<old.height;++y)for(int x=0;x<old.width;++x) {
        if(src->getItemAt(old.x+x,old.y+y)!=item)return false;
        Item* blocker=dst->getItemAt(move.x+x,move.y+y);
        if(merge?blocker!=target:(blocker && blocker!=item))return false;
    }
    // Kenshi's exact-coordinate insertion is a void operation with native
    // equipment, inventory-list, weight and GUI callbacks. Undo a failed
    // insertion at the original cell before returning control to the game.
    if(!src->removeItem(item))return false;
    if(merge) {
        const int expected=target->quantity+old.quantity;
        // Native merge owns the consumed instance on success. Never touch
        // that pointer again or manually edit either stack's quantity.
        const bool added=dst->addItem(item,old.quantity);
        if(!added && !dst->hasItem(item) && !src->hasItem(item))src->_addItem(item,old.x,old.y);
        window->refreshAllSections();
        return added && dst->getItemAt(move.x,move.y)==target && target->quantity==expected;
    }
    dst->_addItem(item,move.x,move.y);
    const bool placed=dst->hasItem(item) && dst->getItemAt(move.x,move.y)==item;
    if(!placed) {
        if(dst->hasItem(item))dst->removeItem(item);
        if(!src->hasItem(item))src->_addItem(item,old.x,old.y);
    }
    window->refreshAllSections();
    return placed;
}
}
