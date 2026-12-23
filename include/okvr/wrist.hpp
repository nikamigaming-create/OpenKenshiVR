// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "game_bridge.h"
#include "pack.hpp"
#include "slate.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <cmath>
#include <vector>

namespace okvr {
constexpr int wristWidth=960,wristHeight=864;
constexpr int bookWidth=1440,bookHeight=960;
enum GearAction : unsigned { Recall=5,Guide,Previous,Next,Stow,Unpack,ArmLeft,ArmRight,Reach,Height,Carry,Take,Body,Squad,Speed1,Speed2,Speed5,More,Board,Counter,Member=100 };
enum BookPage : unsigned { BodyPage,SkillPage,SquadPage,TimePage,RigPage,HelpPage,bookPages };
static_assert(bookPages==gearTabs,"Every spread has one index tab");
constexpr unsigned squadRows=12,skillRows=28;
inline SlateBox memberBox(unsigned i){return {i<6?46:771,148+int(i%6)*100,620,92};}
inline SlateBox timeBox(unsigned i){return {50,160+int(i)*148,612,130};}
inline unsigned packHit(int x,int y,const PackLayout* layout) {
    if(y<85 && x>=1360)return Stow;
    if(x>=355 && x<660 && y>=965) {
        if(y<1045 && layout && layout->pages>1)return Next;
        if(y>=1045)return Unpack;
    }
    return layout && layout->itemAt(x,y)>=0?Take:0;
}
constexpr int keyLeft(int i){return 24+232*i;}
constexpr int keyWidth=216;
inline unsigned wristHit(int x,int y) {
    if(y<432)return x<480?unsigned(Body):unsigned(Squad);
    constexpr unsigned actions[]={Recall,OKVR_PACK,Guide,OKVR_PAUSE};
    if(y>=490 && y<810)
        for(int i=0;i<4;++i)if(x>=keyLeft(i) && x<keyLeft(i)+keyWidth)return actions[i];
    return 0;
}
inline unsigned bookHit(int x,int y,unsigned page,unsigned members=0) {
    if(page==SquadPage) {
        for(unsigned i=0;i<squadRows;++i)if(memberBox(i).contains(x,y))return i<members?unsigned(Member)+i:0;
        if(y<135 && x>430 && x<690)return More;
    }
    if(page==TimePage) {
        constexpr unsigned actions[]={OKVR_PAUSE,Speed1,Speed2,Speed5};
        for(unsigned i=0;i<4;++i)if(timeBox(i).contains(x,y))return actions[i];
    }
    if(page==RigPage && y>=166 && y<730 && x>50 && x<1390 && std::abs(x-720)>50) {
        constexpr unsigned actions[2][3]={{ArmLeft,ArmRight,Carry},{Reach,Height,Recall}};
        return actions[x>720][(y-166)/188];
    }
    if(y<135 && x>1160)return Stow;
    if(y<760)return 0;
    if(x<445)return Previous;
    if(x>995)return Next;
    return x<720?unsigned(OKVR_STATS):unsigned(OKVR_HUD);
}
// What both open containers show about a trade.
struct TradeNote {
    std::string title;
    int myMoney{},theirMoney{};
    bool paid{};
    unsigned serial{},result{},mode{};
    uint64_t revision{},offerRevision{};
    std::vector<int> price,offer;
};
// Something in the player's hand, held up against the bill of sale.
struct Lot {
    std::string name;
    int width{},height{},quantity{},price=-1;
    bool operator==(const Lot& b)const{return name==b.name && width==b.width && height==b.height && quantity==b.quantity && price==b.price;}
};
// Quantize before comparing. Pointer motion inside a key and sub-unit
// changes in the simulation should never require a texture upload.
struct WristState {
    int blood=-1,hunger=-1;
    std::array<int,4> limbs{{-1,-1,-1,-1}};
    std::shared_ptr<const PackLayout> lining;
    std::shared_ptr<const SlateLayout> slate;
    std::shared_ptr<const TradeNote> trade;
    bool receiving{};
    Lot lot;
    std::shared_ptr<const OkvrRosterState> roster;
    unsigned spread{},speed{};
    unsigned membersShown()const {
        const unsigned all=roster?std::min(roster->memberCount,OKVR_SQUAD):0,first=spread*squadRows;
        return all>first?std::min(all-first,squadRows):0;
    }
    int item=-1;
    okvr_pack::Fit fit=okvr_pack::Unavailable;
    unsigned arms=3,reach=1,height=1;
    bool carried{};
    unsigned hover{},down{},page{};
    bool pack{},stats{},paused{},hud{},hasHud{},guide{},inspect{},book{};
    bool operator==(const WristState& b) const {
        return arms==b.arms && reach==b.reach && height==b.height && carried==b.carried
            && slate==b.slate && trade==b.trade && receiving==b.receiving && lot==b.lot && roster==b.roster && spread==b.spread && speed==b.speed
            && lining==b.lining && item==b.item && fit==b.fit && limbs==b.limbs
            && blood==b.blood && hunger==b.hunger && hover==b.hover && down==b.down
            && pack==b.pack && stats==b.stats && paused==b.paused && hud==b.hud && hasHud==b.hasHud
            && guide==b.guide && inspect==b.inspect && page==b.page && book==b.book;
    }
};
inline WristState wristState(const OkvrGameState& game,bool hud,bool hasHud) {
    WristState s;
    if(game.vitalsValid) {
        for(int i=0;i<4;++i)if(std::isfinite(game.limbHealth[i]) && game.limbMax[i]>0 && std::isfinite(game.limbMax[i]))
            s.limbs[i]=int(std::clamp(game.limbHealth[i]/game.limbMax[i],0.f,1.f)*100+.5f);
        if(std::isfinite(game.blood) && std::isfinite(game.maxBlood) && game.maxBlood>0)
            s.blood=game.blood<=0?0:game.blood>=game.maxBlood?100:int(game.blood/game.maxBlood*100+.5f);
        if(game.hunger>=0 && game.hunger<9999)s.hunger=int(game.hunger);
    }
    for(unsigned i=0;i<game.uiSurfaceCount && i<OKVR_MAX_UI_SURFACES;++i)
        if(game.uiSurfaces[i].kind==OKVR_SURFACE_PACK)s.pack=true;
    s.stats=game.uiStats!=0;s.paused=game.gamePaused!=0;
    s.hud=hud;s.hasHud=hasHud;
    if(game.gameSpeed>0 && game.gameSpeed<100)s.speed=unsigned(game.gameSpeed+.5f);
    return s;
}
inline int artWidth(const WristState& s){return s.slate?slateWidth:s.lining?packWidth:s.book?bookWidth:wristWidth;}
inline int artHeight(const WristState& s){return s.slate?slateHeight:s.lining?packHeight:s.book?bookHeight:wristHeight;}
std::vector<uint32_t> paintWrist(const WristState&);
}
