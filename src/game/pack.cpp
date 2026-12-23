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
    int firstRow[OKVR_PACK_SECTIONS],rows[OKVR_PACK_SECTIONS];
    void append(OkvrPackState& state,InventorySection* native,bool bag) {
        if(!native)return;
        if(state.sectionCount==OKVR_PACK_SECTIONS || native->name.size()>=sizeof(state.sections[0].name)
            || !okvr_pack::insideSize(native->width,native->height)) {state.overflow=1;return;}
        for(unsigned i=0;i<state.sectionCount;++i)if(sections[i]==native)return;
        sections[state.sectionCount]=native;firstRow[state.sectionCount]=0;rows[state.sectionCount]=native->height;
        OkvrPackSection& part=state.sections[state.sectionCount++];
        memset(&part,0,sizeof(part));
        part.width=native->width;part.height=native->height;part.slot=native->limitedSlot;
        part.limit=native->itemsLimit;part.enabled=native->enabled;
        part.equipped=native->isAnEquippedItemSection;part.bag=bag;
        strcpy_s(part.name,native->name.c_str());
    }
    struct Crossing {
        const Ogre::vector<InventorySection::SectionItem>::type* entries;
        bool operator()(int row)const {
            for(unsigned i=0;i<entries->size();++i)if((*entries)[i].y<row && (*entries)[i].y+(*entries)[i].h>row)return true;
            return false;
        }
    };
    void appendShelves(OkvrPackState& state,InventorySection* native) {
        if(!native || native->isAnEquippedItemSection || native->height<=okvr_pack::shelfRows) {append(state,native,false);return;}
        Crossing crosses;crosses.entries=&native->getItems();
        for(int first=0;first<native->height;) {
            const int end=okvr_pack::shelfEnd(first,native->height,crosses);
            bool used=false;
            for(unsigned i=0;i<crosses.entries->size();++i)
                if((*crosses.entries)[i].y>=first && (*crosses.entries)[i].y<end)used=true;
            if(used) {
                if(state.sectionCount==OKVR_PACK_SECTIONS || !okvr_pack::insideSize(native->width,end-first)) {state.overflow=1;return;}
                sections[state.sectionCount]=native;firstRow[state.sectionCount]=first;rows[state.sectionCount]=end-first;
                OkvrPackSection& part=state.sections[state.sectionCount++];
                memset(&part,0,sizeof(part));
                part.width=native->width;part.height=end-first>okvr_pack::shelfRows?end-first:okvr_pack::shelfRows;
                if(first+part.height>native->height)part.height=native->height-first;
                part.slot=native->limitedSlot;part.enabled=native->enabled;
                strcpy_s(part.name,"shelf");
            }
            first=end;
        }
        if(!state.sectionCount && !state.overflow) {
            sections[0]=native;firstRow[0]=0;rows[0]=native->height;state.sectionCount=1;
            memset(&state.sections[0],0,sizeof(state.sections[0]));
            state.sections[0].width=native->width;state.sections[0].height=okvr_pack::shelfRows;state.sections[0].enabled=native->enabled;
            strcpy_s(state.sections[0].name,"shelf");
        }
    }
    bool put(OkvrPackState& state,unsigned section,const InventorySection::SectionItem& entry) {
        Item* item=entry.item;
        if(!item || state.itemCount>=OKVR_PACK_ITEMS || entry.w!=item->itemWidth || entry.h!=item->itemHeight
            || !okvr_pack::inside(state.sections[section],entry.x,entry.y,entry.w,entry.h)) {state.overflow=1;return false;}
        items[state.itemCount]=item;
        OkvrPackItem& out=state.items[state.itemCount++];
        memset(&out,0,sizeof(out));
        out.key=keyOf(item->getHandle());out.section=section;
        out.x=entry.x;out.y=entry.y;out.width=entry.w;out.height=entry.h;
        out.quantity=item->quantity;out.slot=item->slotType;out.function=item->itemFunction;
        strncpy_s(out.name,item->getName().c_str(),_TRUNCATE);
        const std::string model=item->getModelName();
        if(model.size()<sizeof(out.model))strcpy_s(out.model,model.c_str());
        readDiffuse(out,item);
        return true;
    }
    // Somebody else's goods can be lifted out, never rearranged in place.
    void readStock(InventoryGUI* window,OkvrPackState& state) {
        memset(&state,0,offsetof(OkvrPackState,items));
        RootObject* holder=window?window->getCallbackObject():0;
        if(!window || !holder || !window->isVisible() || !window->getInventory())return;
        state.owner=keyOf(holder->getHandle());
        for(auto it=window->inventorySections.begin();it!=window->inventorySections.end();++it)
            if(it->second)appendShelves(state,window->getSection(it->first));
        for(unsigned i=0;i<state.sectionCount;++i) {
            const auto& entries=sections[i]->getItems();
            for(unsigned j=0;j<entries.size();++j) {
                InventorySection::SectionItem entry=entries[j];
                entry.y-=firstRow[i];
                // A shelf shows only what stands on it.
                if(entry.y<0 || entry.y>=rows[i])continue;
                if(!put(state,i,entry))return;
                Item* item=entries[j].item;
                if(!item->deathItem && !item->isLockedArmour() && sections[i]->enabled && item->quantity>0)
                    state.items[state.itemCount-1].compatible=1u<<i;
            }
        }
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
                if(!put(state,i,entry))return;
                Item* item=entry.item;
                OkvrPackItem& out=state.items[state.itemCount-1];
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
size_t tradeBytes(const OkvrTradeState& state) {
    return offsetof(OkvrTradeState,stock)+packBytes(state.stock);
}
InventoryGUI* tradePartner(InventoryGUI* mine) {
    if(!mine || !mine->isVisible())return 0;
    InventoryGUI* first=0;InventoryGUI* second=0;
    mine->getTrader1Trader2(first,second);
    InventoryGUI* other=second?second:first;
    return other && other!=mine && other->isVisible() && other->getCallbackObject() &&
        other->getCallbackObject()!=mine->getCallbackObject()?other:0;
}
namespace {
// The same choice of price Kenshi makes when the money changes hands. Goods
// which were just traded can be returned for what they cost.
int priceOf(Item* item,bool player) {
    Ogre::vector<StringPair>::type lines;
    item->getBuyBackGUIInfo(lines);
    return item->getValueSingle(player!=!lines.empty());
}
}
void snapshotTrade(InventoryGUI* mine,InventoryGUI* theirs,const OkvrPackState& pack,OkvrTradeState& state) {
    memset(&state,0,offsetof(OkvrTradeState,stock)+offsetof(OkvrPackState,items));
    if(!mine || !theirs || !mine->getInventory() || !theirs->getInventory())return;
    LivePack live;
    live.readStock(theirs,state.stock);
    if(!state.stock.sectionCount)return;
    state.paid=theirs->isTradingForMoney(mine);
    state.myMoney=mine->getInventory()->getMoney();state.theirMoney=theirs->getInventory()->getMoney();
    strncpy_s(state.title,theirs->getCallbackObject()->getName().c_str(),_TRUNCATE);
    state.offerRevision=pack.revision;
    if(!state.paid)return;
    for(unsigned i=0;i<state.stock.itemCount;++i)state.price[i]=priceOf(live.items[i],false);
    for(unsigned i=0;i<pack.itemCount;++i) {
        const OkvrObjectKey& k=pack.items[i].key;
        const hand key(k.index,k.serial,itemType(k.type),k.container,k.containerSerial);
        if(Item* item=key.getItem())state.offer[i]=priceOf(item,true);
    }
}
unsigned tradeItem(InventoryGUI* mine,InventoryGUI* theirs,Character* owner,const OkvrPackState& pack,
                   const OkvrTradeState& published,unsigned mode,const OkvrPackMove& move) {
    typedef InventoryGUI::TradeResult Result;
    const bool take=mode==OKVR_TRADE_TAKE;
    if(!mine || !theirs || (!take && mode!=OKVR_TRADE_GIVE) || !owner || owner->isDead() || owner->isUnconcious())
        return Result::ERROR_INVALID;
    // Only what was seen in the hand may change owner. Look again first.
    const OkvrPackState& seen=take?published.stock:pack;
    static OkvrPackState current={};
    LivePack live;
    if(take)live.readStock(theirs,current);else live.read(mine,owner,current);
    current.revision=seen.revision;
    if(!move.revision || move.revision!=seen.revision || seen.overflow || move.index>=seen.itemCount ||
        !okvr_pack::same(seen.items[move.index].key,move.item) || !seen.items[move.index].compatible ||
        packBytes(current)!=packBytes(seen) || memcmp(&current,&seen,packBytes(seen)))return Result::ERROR_INVALID;
    const OkvrPackItem& what=current.items[move.index];
    Item* item=live.items[move.index];
    InventorySection* section=live.sections[what.section];
    InventoryGUI* from=take?theirs:mine;
    if(!take && current.sections[what.section].bag) {
        if(!mine->childInventory || !mine->childInventory->isVisible())mine->showBackpack(true);
        from=mine->childInventory;
        if(!from || !from->isVisible())return OKVR_TRADE_OPEN_BAG;
    }
    InventoryGUI* first=0;InventoryGUI* second=0;
    from->getTrader1Trader2(first,second);
    InventoryGUI* to=second?second:first;
    if(!to || to==from)return Result::ERROR_INVALID;
    const bool paid=from->isTradingForMoney(to);
    // A fence asks for confirmation at the desktop mouse position, which has
    // no meaning here. Such goods are sold from the full menu.
    if(!take && paid && item->isStolen(true))return OKVR_TRADE_STOLEN;
    const std::string name=section->name;
    const int column=what.x,row=what.y+(take?live.firstRow[what.section]:0);
    // One unit for money, exactly like a click. Free goods move as they are held.
    const int units=paid?1:what.quantity;
    int moved=0;
    unsigned result=Result::OK;
    while(moved<units) {
        result=from->RClickAutoTrade(name,column,row,to,true,moved==0).value;
        if(result==Result::NO_ROOM && first && first!=to) {to=first;result=from->RClickAutoTrade(name,column,row,to,true,true).value;}
        if(result!=Result::OK)break;
        ++moved;
        if(moved<units && section->getItemAt(column,row)!=item)break;
    }
    return moved?unsigned(Result::OK):result;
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
