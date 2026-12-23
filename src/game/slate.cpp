// SPDX-License-Identifier: GPL-3.0-or-later
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <kenshi/Globals.h>
#include <kenshi/Character.h>
#include <kenshi/CharStats.h>
#include <kenshi/GameWorld.h>
#include <kenshi/PlayerInterface.h>
#include <kenshi/MedicalSystem.h>
#include <kenshi/gui/ForgottenGUI.h>
#include <kenshi/gui/DialogueWindow.h>
// PlayerInterface.h already declares ContextMenu. Take only the menu GUI.
#define ContextMenu ContextMenuRepeated
#include <kenshi/gui/ContextMenu.h>
#undef ContextMenu
#include <mygui/MyGUI_Button.h>
#include <mygui/MyGUI_EditBox.h>
#include <mygui/MyGUI_TextBox.h>
#include <mygui/MyGUI_Widget.h>
#include "slate.hpp"
namespace okvr_game {
namespace {
void (*note)(const char*)=0;
bool described=false;
// MyGUI marks colours as #RRGGBB and a literal hash as ##. Cut on a UTF-8
// boundary when a line is longer than its slot.
template<size_t N> void copyText(char (&out)[N],const std::string& raw) {
    size_t n=0;
    for(size_t i=0;i<raw.size() && n+1<N;++i) {
        char c=raw[i];
        if(c=='#') {
            if(i+1<raw.size() && raw[i+1]=='#')++i;
            else if(i+6<raw.size() && raw.find_first_not_of("0123456789abcdefABCDEF",i+1)>=i+7){i+=6;continue;}
        }
        if(c=='\r')continue;
        if(c=='\t')c=' ';
        out[n++]=c;
    }
    if(n+1==N)while(n && (static_cast<unsigned char>(out[n-1])&0xc0)==0x80)--n;
    if(n && n+2>=N && (static_cast<unsigned char>(out[n-1])&0xc0)==0xc0)--n;
    out[n]=0;
}
MyGUI::TextBox* textBox(MyGUI::Widget* widget) {
    return widget?widget->castType<MyGUI::TextBox>(false):0;
}
std::string caption(MyGUI::TextBox* box){return box?box->getCaption().asUTF8():std::string();}
void* rootOf(MyGUI::Widget* widget) {
    while(widget && widget->getParent())widget=widget->getParent();
    return widget;
}
void words(MyGUI::Widget* widget,std::string& out,unsigned depth=0) {
    if(!widget || !widget->getVisible() || depth>4)return;
    const std::string own=caption(textBox(widget));
    if(!own.empty()){if(!out.empty())out+="  ";out+=own;}
    MyGUI::EnumeratorWidgetPtr child=widget->getEnumerator();
    while(child.next())words(child.current(),out,depth+1);
}
// The widget in this row that carries the game's own command handler.
MyGUI::Widget* actor(MyGUI::Widget* widget,unsigned depth=0) {
    if(!widget || !widget->getVisible() || !widget->getEnabled() || depth>4)return 0;
    if(!widget->eventMouseButtonPressed.empty() || !widget->eventMouseButtonReleased.empty() || !widget->eventMouseButtonClick.empty())return widget;
    MyGUI::EnumeratorWidgetPtr child=widget->getEnumerator();
    while(child.next())if(MyGUI::Widget* found=actor(child.current(),depth+1))return found;
    return 0;
}
struct Row {MyGUI::Widget* sender;std::string text;};
bool above(const Row& a,const Row& b) {
    const MyGUI::IntCoord p=a.sender->getAbsoluteCoord(),q=b.sender->getAbsoluteCoord();
    return p.top!=q.top?p.top<q.top:p.left<q.left;
}
void rows(ContextMenuGUI* menu,std::vector<Row>& out) {
    if(!menu || !menu->optionsList || !menu->getVisible())return;
    std::vector<Row> found;
    MyGUI::EnumeratorWidgetPtr child=menu->optionsList->getEnumerator();
    while(child.next()) {
        MyGUI::Widget* widget=child.current();
        Row row;row.sender=actor(widget);
        words(widget,row.text);
        if(note && !described) {
            char text[420];
            _snprintf_s(text,sizeof(text),_TRUNCATE,"VR orders row: type=%s name=%s text=%s handler=%u pressed=%u released=%u click=%u",
                widget->getTypeName().c_str(),widget->getName().c_str(),row.text.c_str(),unsigned(row.sender!=0),
                unsigned(row.sender && !row.sender->eventMouseButtonPressed.empty()),
                unsigned(row.sender && !row.sender->eventMouseButtonReleased.empty()),
                unsigned(row.sender && !row.sender->eventMouseButtonClick.empty()));
            note(text);
        }
        if(row.sender && !row.text.empty())found.push_back(row);
    }
    std::sort(found.begin(),found.end(),above);
    out.insert(out.end(),found.begin(),found.end());
}
void orderRows(std::vector<Row>& out) {
    ContextMenu& menu=ou->player->contextMenu;
    if(menu.delayedDestroyFlag)return;
    rows(menu.menuGUI,out);
    if(menu.menuGUI2!=menu.menuGUI)rows(menu.menuGUI2,out);
    if(!out.empty())described=true;
}
int whole(float value){return value==value && value>-100000.f && value<100000.f?int(value+(value<0?-.5f:.5f)):-1;}
OkvrObjectKey keyOf(const hand& h) {
    const OkvrObjectKey key={unsigned(h.type),h.container,h.containerSerial,h.index,h.serial};
    return key;
}
}
void initializeSlate(void (*log)(const char*)){note=log;}
size_t slateBytes(const OkvrSlateState& state) {
    return offsetof(OkvrSlateState,lines)+std::min(state.lineCount,OKVR_SLATE_LINES)*sizeof(state.lines[0]);
}
bool snapshotSlate(OkvrSlateState& out,void* (&roots)[2],unsigned& rootCount) {
    memset(&out,0,sizeof(out));rootCount=0;
    if(!gui || !ou || !ou->player || gui->isLoading() || gui->hasModalMessage())return false;
    if(gui->inDialogue()) {
        DialogueWindow* window=gui->dialogue;
        if(!window || !window->isVisible() || !window->conversationNPCSpeech || !window->conversationNPCPanel)return false;
        const size_t count=window->replyTexts.size();
        if(count>OKVR_SLATE_LINES)return false;
        copyText(out.title,caption(window->conversationNPCNameText));
        copyText(out.speaker,caption(window->conversationPCNameText));
        copyText(out.body,caption(window->conversationNPCSpeech));
        for(size_t i=0;i<count;++i) {
            // A hidden slot ends the list. Order is the native reply index.
            if(!window->replyTexts[i] || !window->replyTexts[i]->getVisible())break;
            const std::string text=caption(window->replyTexts[i]);
            if(text.empty())break;
            copyText(out.lines[out.lineCount++],text);
        }
        if(!out.body[0] && !out.lineCount){memset(&out,0,sizeof(out));return false;}
        out.mode=OKVR_SLATE_TALK;
        MyGUI::Widget* parts[]={window->conversationNPCPanel,window->conversationPCPanel};
        for(unsigned i=0;i<2;++i) {
            void* root=rootOf(parts[i]);
            if(root && (!rootCount || roots[0]!=root))roots[rootCount++]=root;
        }
        return rootCount!=0;
    }
    if(ou->player->contextMenu.isVisible()) {
        std::vector<Row> found;orderRows(found);
        if(found.empty() || found.size()>OKVR_SLATE_LINES)return false;
        ContextMenu& menu=ou->player->contextMenu;
        copyText(out.title,menu.contextMenuName);
        if(!out.title[0] && menu.menuGUI)copyText(out.title,caption(menu.menuGUI->nameText));
        for(size_t i=0;i<found.size();++i)copyText(out.lines[i],found[i].text);
        out.lineCount=unsigned(found.size());out.mode=OKVR_SLATE_ORDERS;
        ContextMenuGUI* menus[]={menu.menuGUI,menu.menuGUI2};
        for(unsigned i=0;i<2;++i)if(menus[i] && menus[i]->getVisible()) {
            void* root=rootOf(menus[i]->getMainWidget());
            if(root && (!rootCount || roots[0]!=root))roots[rootCount++]=root;
        }
        return rootCount!=0;
    }
    return false;
}
bool chooseSlateLine(const OkvrSlateState& seen,unsigned line) {
    // The window may have moved on since the press was sent. Compare every
    // word again before anything is said or ordered.
    static OkvrSlateState now;
    void* roots[2]={0,0};unsigned count=0;
    if(!line || line>seen.lineCount || !snapshotSlate(now,roots,count))return false;
    now.revision=seen.revision;
    if(slateBytes(now)!=slateBytes(seen) || memcmp(&now,&seen,slateBytes(seen)))return false;
    if(seen.mode==OKVR_SLATE_TALK) {gui->dialogue->activateResponse(int(line-1));return true;}
    std::vector<Row> found;orderRows(found);
    if(line>found.size())return false;
    MyGUI::Widget* sender=found[line-1].sender;
    const MyGUI::IntCoord at=sender->getAbsoluteCoord();
    const int x=at.left+at.width/2,y=at.top+at.height/2;
    if(!sender->eventMouseButtonPressed.empty())sender->eventMouseButtonPressed(sender,x,y,MyGUI::MouseButton::Left);
    else if(!sender->eventMouseButtonReleased.empty())sender->eventMouseButtonReleased(sender,x,y,MyGUI::MouseButton::Left);
    else sender->eventMouseButtonClick(sender);
    return true;
}
void snapshotRoster(Character* character,OkvrRosterState& out) {
    memset(&out,0,sizeof(out));
    if(!character || !ou || !ou->player)return;
    out.owner=keyOf(character->getHandle());
    copyText(out.ownerName,character->getName());
    out.money=character->getMoney();
    out.day=out.minute=-1;
    const double hours=ou->getTimeStamp_inGameHours().getTotalHours();
    if(hours>=0 && hours<1e7) {
        out.day=int(hours/24);
        out.minute=int((hours-24.0*out.day)*60);
    }
    // Order follows how often each number matters on the road. Unused
    // engine entries such as VET or SURVIVAL stay out of the journal.
    static const StatsEnumerated order[]={
        STAT_STRENGTH,STAT_TOUGHNESS,STAT_DEXTERITY,STAT_PERCEPTION,STAT_ATHLETICS,STAT_SWIMMING,STAT_STEALTH,
        STAT_MELEE_ATTACK,STAT_MELEE_DEFENCE,STAT_DODGE,STAT_MARTIALARTS,STAT_KATANAS,STAT_SABRES,STAT_HACKERS,
        STAT_HEAVYWEAPONS,STAT_BLUNT,STAT_POLEARMS,STAT_CROSSBOWS,STAT_TURRETS,STAT_FRIENDLY_FIRE,STAT_MEDIC,
        STAT_LOCKPICKING,STAT_THIEVING,STAT_ASSASSINATION,STAT_SCIENCE,STAT_ENGINEERING,STAT_LABOURING,STAT_FARMING,
        STAT_COOKING,STAT_ROBOTICS,STAT_SMITHING_WEAPON,STAT_SMITHING_ARMOUR,STAT_SMITHING_BOW};
    // Localised names never change while the game runs.
    static char names[sizeof(order)/sizeof(order[0])][40]={};
    if(CharStats* stats=character->getStats())for(unsigned i=0;i<sizeof(order)/sizeof(order[0]) && out.skillCount<OKVR_SKILLS;++i) {
        if(!names[i][0])copyText(names[i],CharStats::getStatName(order[i]));
        // 1.0.65 has no text for this one; its own stats window says Polearms.
        if(!names[i][0] && order[i]==STAT_POLEARMS)strcpy_s(names[i],"Polearms");
        if(!names[i][0])continue;
        OkvrSkill& skill=out.skills[out.skillCount++];
        memcpy(skill.name,names[i],sizeof(skill.name));
        skill.base=whole(stats->getStat(order[i],true));
        skill.current=whole(stats->getStat(order[i],false));
    }
    const lektor<Character*>& squad=ou->player->getAllPlayerCharacters();
    for(unsigned i=0;i<squad.size() && out.memberCount<OKVR_SQUAD;++i) {
        Character* one=squad[i];
        if(!one || one->isDestroyed())continue;
        OkvrSquadMember& member=out.members[out.memberCount++];
        member.key=keyOf(one->getHandle());
        copyText(member.name,one->getName());
        member.blood=member.hunger=-1;
        member.dead=one->isDead();member.down=one->isUnconcious();
        if(MedicalSystem* medical=one->getMedical()) {
            const float limit=medical->getMaxBlood();
            if(limit>0)member.blood=std::max(0,std::min(100,whole(100*medical->blood/limit)));
            member.hunger=std::max(0,whole(100*medical->hunger));
        }
    }
}
bool selectSquadMember(const OkvrObjectKey& key) {
    if(!ou || !ou->player)return false;
    const lektor<Character*>& squad=ou->player->getAllPlayerCharacters();
    for(unsigned i=0;i<squad.size();++i) {
        Character* one=squad[i];
        if(!one || one->isDestroyed() || one->isDead())continue;
        const OkvrObjectKey found=keyOf(one->getHandle());
        if(memcmp(&found,&key,sizeof(key)))continue;
        ou->player->selectObject(one,false);
        return ou->player->selectedCharacter.getCharacter()==one;
    }
    return false;
}
}
