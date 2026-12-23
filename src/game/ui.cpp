// SPDX-License-Identifier: GPL-3.0-or-later
// These are in-process game UI events driven by XR, never OS input injection.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <kenshi/Globals.h>
#include <kenshi/Character.h>
#include <kenshi/Appearance.h>
#include <kenshi/GameWorld.h>
#include <kenshi/GameData.h>
#include <kenshi/gui/CharacterEditWindow.h>
#include <kenshi/PlayerInterface.h>
#include <kenshi/gui/ForgottenGUI.h>
#include <kenshi/gui/TitleScreen.h>
#include <kenshi/Inventory.h>
#include <kenshi/gui/InventoryGUI.h>
#include "pack.hpp"
#include <kenshi/gui/DialogueWindow.h>
#include <kenshi/SaveManager.h>
#include <mygui/MyGUI_Gui.h>
#include <mygui/MyGUI_InputManager.h>
#include <mygui/MyGUI_Widget.h>
#include <core/Functions.h>
#include "ui.hpp"
#include "ui_input.hpp"
#include "gameplay.hpp"
#include "ui_surfaces.hpp"
#include "slate.hpp"
#include <cstddef>
namespace okvr_game {
namespace {
unsigned held=0;
int x=0,y=0,wheel=0;
UiShortcutRouter shortcutRouter;
uint64_t lastPointerTarget=0;
ULONGLONG lastFreshInput=0;
MyGUI::MouseButton button(unsigned index) {return index?MyGUI::MouseButton::Right:MyGUI::MouseButton::Left;}
SRWLOCK queueLock=SRWLOCK_INIT;
struct Pending {OkvrFrameInput input;ULONGLONG submitted;};
Pending pending[32];
unsigned readIndex=0,count=0;
bool hooked=false,enabled=false,cancelPending=false;
OkvrObjectKey contextTarget={};uint32_t contextWidth=0,contextHeight=0;bool contextPending=false;
OkvrGameState status={};
OkvrPackState packStatus={},nextPack={};
OkvrTradeState tradeStatus={},nextTrade={};
ULONGLONG tradeAfter=0;unsigned tradeSerial=0,tradeResult=0,tradeMode=0;
OkvrSlateState slateStatus={},nextSlate={};
OkvrRosterState rosterStatus={},nextRoster={};
ULONGLONG rosterAfter=0;
void (*note)(const char*)=0;
char testSave[128]={};bool testLoadAttempted=false;ULONGLONG testLoadAfter=0;unsigned uiTicks=0;
char testStart[128]={};bool testEditorConfirmed=false,testFixtureSaved=false;ULONGLONG testEditorAfter=0,testSaveAfter=0;
void (*originalUpdate)(MyGUI::Gui*,float)=0;
void (*originalTitleShow)(TitleScreen*,bool)=0;
void (*originalEditorUpdate)(CharacterEditWindow*)=0;
void (*originalContextMenuUpdate)(ContextMenu*)=0;
void (*originalShowContextMenu)(ContextMenu*,bool,RootObject*)=0;
bool uiInitialized=false;
volatile LONG vrContextOpen=0;
__declspec(thread) bool vrContextInternal=false;
UiShortcutButtons contextDismiss;
struct ContextCallGuard {
    bool previous;
    ContextCallGuard():previous(vrContextInternal){vrContextInternal=true;}
    ~ContextCallGuard(){vrContextInternal=previous;}
};
bool isPlayerContext(ContextMenu* self) {return self && ou && ou->player && self==&ou->player->contextMenu;}
void closeVrContext() {
    InterlockedExchange(&vrContextOpen,0);
    contextDismiss.reset();
    if(ou && ou->player && ou->player->contextMenu.isVisible()) {
        ContextCallGuard guard;
        ou->player->contextMenu.showContextMenu(false,0);
    }
}
}
static void contextMenuShow(ContextMenu* self,bool on,RootObject* what) {
    if(!on && InterlockedCompareExchange(&vrContextOpen,0,0) && !vrContextInternal && isPlayerContext(self) && self->isVisible() && !self->delayedDestroyFlag) return;
    originalShowContextMenu(self,on,what);
    if(isPlayerContext(self) && (!on || !self->isVisible())) InterlockedExchange(&vrContextOpen,0);
}
static void contextMenuUpdate(ContextMenu* self) {
    if(InterlockedCompareExchange(&vrContextOpen,0,0) && isPlayerContext(self)) {
        if(!self->isVisible() || self->delayedDestroyFlag) InterlockedExchange(&vrContextOpen,0);
        else return;
    }
    originalContextMenuUpdate(self);
}
static void releaseButtons() {
    MyGUI::InputManager* manager=MyGUI::InputManager::getInstancePtr();
    if(manager) for(unsigned i=0;i<2;++i) if(held&(1u<<i)) manager->injectMouseRelease(x,y,button(i));
    held=0;
}
// The desktop inventory's left drag reads the OS cursor on release. A
// controller press here could start a drop-to-world at an unrelated pixel.
// In the optional flat view leave tooltips, right clicks and controls live.
static bool nativeItemUnderRay(Character* character,uint64_t id,int x,int y) {
    if(!gui || !character || !id)return false;
    InventoryGUI* pack=gui->getInventoryWindow(character->getHandle());
    if(!pack || !pack->isVisible())return false;
    if(!matchesUiSurface(id,pack->getWidget())) {
        pack=pack->childInventory;
        if(!pack || !pack->isVisible() || !matchesUiSurface(id,pack->getWidget()))return false;
    }
    for(auto it=pack->inventorySections.begin();it!=pack->inventorySections.end();++it) {
        if(!it->second)continue;
        const auto& icons=it->second->itemsIcons;
        for(size_t i=0;i<icons.size();++i)if(icons[i]) {
            MyGUI::Widget* widget=icons[i]->getWidget();
            if(!widget || !widget->getVisible())continue;
            const MyGUI::IntCoord r=widget->getAbsoluteCoord();
            if(x>=r.left && x<r.left+r.width && y>=r.top && y<r.top+r.height)return true;
        }
    }
    return false;
}
static bool updateUi(const OkvrFrameInput& input,OkvrGameState& output,Character* character) {
    lastPointerTarget=input.uiInteractionActive?input.uiTargetId:0;
    MyGUI::InputManager* manager=MyGUI::InputManager::getInstancePtr();
    const bool enabled=input.active && input.focused && manager && !output.loading;
    const bool dialogueAtStart=gui && gui->inDialogue();
    // A face button used as the pointer's contextual click must not also
    // activate a response, toggle inventory, or pause the simulation.
    UiShortcutContext context;
    context.available=manager!=0;context.world=gui && character;context.dialogue=dialogueAtStart;
    context.loading=output.loading!=0;context.modal=(gui && gui->hasModalMessage()) || (manager && manager->isModalAny());
    context.editor=gui && gui->isCharacterEditorMode();
    const UiShortcutActions actions=shortcutRouter.update(input,context);
    // The skill shortcut now opens the journal on the host side.
    unsigned pressed=actions.menus&1,replyPressed=actions.replies;
    const bool contextOpen=InterlockedCompareExchange(&vrContextOpen,0,0)!=0 && ou && ou->player && ou->player->contextMenu.isVisible();
    const unsigned dismissEdge=contextDismiss.update(enabled && contextOpen && input.hands[1].tracked,input.hands[1].secondary?1u:0u);
    if(dismissEdge) {
        closeVrContext();
        requestGameplayCancel(true);
        return true;
    }
    if(packReleaseAllowed(input,context) && ou && !held &&
        !(ou->player && ou->player->contextMenu.isVisible())) {
        InventoryGUI* pack=gui->getInventoryWindow(character->getHandle());
        if(input.tradeMode) {
            InventoryGUI* partner=tradePartner(pack);
            const bool take=input.tradeMode==OKVR_TRADE_TAKE;
            InventoryGUI* source=take?partner:pack;
            unsigned result=InventoryGUI::TradeResult::ERROR_INVALID;
            const int before=pack && pack->getInventory()?pack->getInventory()->getMoney():0;
            if(partner && matchesUiSurface(input.uiTargetId,source->getWidget()))
                result=tradeItem(pack,partner,character,packStatus,tradeStatus,input.tradeMode,input.tradeMove);
            ++tradeSerial;tradeResult=result;tradeMode=input.tradeMode;tradeAfter=0;
            if(note) {
                char msg[200];sprintf_s(msg,"VR trade: %s item=%u result=%u money %d -> %d",take?"take":"give",
                    input.tradeMove.item.index,result,before,pack && pack->getInventory()?pack->getInventory()->getMoney():0);note(msg);
            }
        } else {
        const OkvrPackMove& move=input.packMove;
        const bool placed=pack && matchesUiSurface(input.uiTargetId,pack->getWidget()) &&
            movePackItem(pack,character,packStatus,move);
        if(note) {
            char msg[150];sprintf_s(msg,"VR pack: %s item=%u section=%u cell=%d,%d",
                placed?"placed":"cancelled",move.item.index,move.destination,move.x,move.y);note(msg);
        }
        }
    }
    if(input.tradeMode==OKVR_TRADE_CLOSE && !held && gui && handheldRequestAllowed(input,context,OKVR_TRADE_ID)) {
        gui->closeTradeWindow();
        if(note)note("VR trade: closed");
        requestGameplayCancel(true);
        return true;
    }
    if((input.slateLine || input.slateDismiss) && !held && input.slateRevision==slateStatus.revision &&
        handheldRequestAllowed(input,context,OKVR_SLATE_ID)) {
        releaseButtons();
        bool done=false;
        if(input.slateLine) {
            ContextCallGuard guard;
            done=chooseSlateLine(slateStatus,input.slateLine);
        } else if(contextOpen){closeVrContext();done=true;}
        if(note) {
            char msg[150];sprintf_s(msg,"VR slate: %s mode=%u line=%u",done?"accepted":"stale",slateStatus.mode,input.slateLine);note(msg);
        }
        requestGameplayCancel(true);
        return true;
    }
    if((input.selectValid || input.speedRequest) && !held && handheldRequestAllowed(input,context,OKVR_BOOK_ID)) {
        if(input.selectValid) {
            const bool done=selectSquadMember(input.selectMember);
            if(note)note(done?"VR journal: squad member selected":"VR journal: squad member unavailable");
            requestGameplayCancel(true);
            return true;
        }
        if(ou && (input.speedRequest==1 || input.speedRequest==2 || input.speedRequest==5)) {
            if(ou->isPaused())ou->userPause(false);
            ou->setGameSpeed(float(input.speedRequest),true);
            if(note){char msg[100];sprintf_s(msg,"VR journal: time x%u, native now %.2f",input.speedRequest,ou->getFrameSpeedMultiplier());note(msg);}
        }
    }
    if(input.wristAction && character && gui && ou && !held && !(ou->player && ou->player->contextMenu.isVisible())) {
        const hand key=character->getHandle();
        const OkvrObjectKey selected={unsigned(key.type),key.container,key.containerSerial,key.index,key.serial};
        const bool open=input.wristAction==OKVR_PACK?gui->hasInventoryWindowOpen(key):
            input.wristAction==OKVR_STATS?gui->isStatsWindowOpen():ou->isPaused();
        if(wristCommandAllowed(input,context,selected,open)) {
            if(input.wristAction==OKVR_PAUSE)replyPressed=8;
            else pressed=input.wristAction;
            if(note)note(pressed==1?"VR wrist: inventory":pressed==2?"VR wrist: stats":"VR wrist: time");
        }
    }
    if(!enabled) releaseButtons();
    else {
        if(gui && input.uiSurfaceVisible && !gui->isVisible())gui->toggle();
        if(dialogueAtStart && gui->dialogue) {
            for(unsigned i=0;i<4;++i)if(replyPressed&(1u<<i)) {
                releaseButtons();gui->dialogue->activateResponse(i);break;
            }
        }
        if(gui && character && !gui->hasModalMessage() && !gui->isCharacterEditorMode() && !dialogueAtStart) {
            if(pressed && !gui->isVisible()) gui->toggle();
            if(pressed&1) gui->toggleInventory(character->getHandle(),0,false);
            if(pressed&2) gui->toggleStatsWindow(character->getHandle());
            if((replyPressed&8) && ou){ou->userPause(!ou->isPaused());if(note)note(ou->isPaused()?"VR pause command: paused":"VR pause command: running");}
        }
        // Scope native hit testing to the selected 3D window. A window that
        // closed after this packet was sent cannot receive stale presses.
        struct Selection {~Selection(){clearUiSurfaceSelection();}} selection;
        if(!input.uiSurfaceVisible || input.uiEventCount>8 || input.width==0 || input.height==0 || input.width>32768 || input.height>32768 || !selectUiSurface(input.uiTargetId)) releaseButtons();
        else for(unsigned i=0;i<input.uiEventCount;++i) {
            const OkvrUiEvent& event=input.uiEvents[i];
            if(dialogueAtStart && event.value==1 && (event.kind==OKVR_UI_DOWN || event.kind==OKVR_UI_UP))continue;
            x=std::max(0,std::min(int(input.width)-1,event.x));y=std::max(0,std::min(int(input.height)-1,event.y));
            if(event.kind==OKVR_UI_MOVE) manager->injectMouseMove(x,y,wheel);
            else if(event.kind==OKVR_UI_DOWN && event.value>=0 && event.value<2) {
                if(!event.value && nativeItemUnderRay(character,input.uiTargetId,x,y))continue;
                const unsigned bit=1u<<event.value;
                if(!(held&bit)) {manager->injectMouseMove(x,y,wheel);manager->injectMousePress(x,y,button(event.value));held|=bit;}
            } else if(event.kind==OKVR_UI_UP && event.value>=0 && event.value<2) {
                const unsigned bit=1u<<event.value;
                if(held&bit) {manager->injectMouseRelease(x,y,button(event.value));held&=~bit;}
            } else if(event.kind==OKVR_UI_SCROLL) {
                // Absolute wheel coordinate expected by MyGUI, with bounded
                // per-frame motion and enough range for a long play session.
                const int delta=std::max(-480,std::min(480,event.value));
                if(wheel>1000000000 || wheel< -1000000000) wheel=0;
                wheel+=delta;manager->injectMouseMove(x,y,wheel);
            }
        }
    }
    if(gui) {
        output.loading=gui->isLoading();
        output.uiVisible=gui->isVisible();output.uiDialogue=gui->inDialogue();output.uiModal=gui->hasModalMessage() || (manager && manager->isModalAny());
        output.uiInventory=gui->isAnyInventoryWindowOpen();output.uiStats=gui->isStatsWindowOpen();output.uiCharacterEditor=gui->isCharacterEditorMode();
        output.uiContext=ou && ou->player && ou->player->contextMenu.isVisible();
        output.uiCaptured=held || output.uiDialogue || output.uiModal || output.uiCharacterEditor || (enabled && manager && manager->isCaptureMouse());
    }
    return false;
}
static void uiUpdate(MyGUI::Gui* self,float seconds) {
    originalUpdate(self,seconds);
    // frameEvent also runs inside font/layout construction. Do not inspect or
    // inject into partially constructed GUI objects during those callbacks.
    if(!uiInitialized)return;
    // The native UI owner exists at the title screen, before ForgottenGUI.
    // Consume queued events after its normal update, outside GPU traversal.
    Pending batch[32];unsigned available=0;bool cancel=false,active=false,openContext=false;
    OkvrObjectKey target={};uint32_t width=0,height=0;
    AcquireSRWLockExclusive(&queueLock);
    active=enabled;cancel=cancelPending;cancelPending=false;
    openContext=contextPending;target=contextTarget;width=contextWidth;height=contextHeight;contextPending=false;
    available=count;
    for(unsigned i=0;i<available;++i) batch[i]=pending[(readIndex+i)%32];
    readIndex=(readIndex+available)%32;count=0;
    ReleaseSRWLockExclusive(&queueLock);
    if(cancel) {
        releaseButtons();requestGameplayCancel(true);shortcutRouter.reset();
        closeVrContext();
    }
    if(!active) {closeVrContext();restoreUiSurfaces();return;}
    if(gui && gui->isLoading()) closeVrContext();
    if(uiTicks<120)++uiTicks;
    // Explicit isolated-run fixture. Invoke the game's normal load request on
    // its UI thread; this neither generates OS input nor modifies a source save.
    if((testSave[0] || testStart[0]) && !testLoadAttempted && uiTicks>=120 && MyGUI::InputManager::getInstancePtr() && (!gui || !gui->isLoading())) {
        if(!testLoadAfter)testLoadAfter=GetTickCount64()+3000;
        if(GetTickCount64()>=testLoadAfter) if(SaveManager* manager=SaveManager::getSingleton()) {
            testLoadAttempted=true;
            if(testStart[0] && ou) {
                lektor<GameData*> starts;ou->gamedata.getDataOfType(starts,NEW_GAME_STARTOFF);
                GameData* selected=0;
                for(unsigned i=0;i<starts.size();++i)if(starts[i]) {
                    if(note){char message[512];_snprintf_s(message,sizeof(message),_TRUNCATE,"Disposable fixture start: name=%s id=%s",starts[i]->name.c_str(),starts[i]->stringID.c_str());note(message);}
                    if(starts[i]->name==testStart)selected=starts[i];
                }
                if(selected){if(note)note("Starting explicitly requested disposable vanilla fixture");manager->newGame(selected->stringID);}
                else if(note)note("Requested native game start was not found; no fixture created");
            }
            else if(manager->saveExists(manager->getSavePath(),testSave)){if(note)note("Loading explicitly requested disposable test save");manager->load(std::string(testSave));}
            else if(note)note("Disposable test save was not found; load request skipped");
        }
    }
    if(openContext && !cancel && gui && !gui->isLoading() && ou && ou->player && width && height && width<=32768 && height<=32768) {
        hand key(target.index,target.serial,itemType(target.type),target.container,target.containerSerial);
        RootObject* object=key.getRootObject();
        MyGUI::InputManager* manager=MyGUI::InputManager::getInstancePtr();
        if(object && object->isValid() && manager) {
            releaseButtons();manager->injectMouseMove(int(width/2),int(height/2),wheel);
            {ContextCallGuard guard;ou->player->contextMenu.showContextMenu(true,object);}
            if(ou->player->contextMenu.isVisible()) {
                ou->player->contextMenu.rightMouseActivated=false;
                InterlockedExchange(&vrContextOpen,1);
                contextDismiss.reset();
            }
        }
    }
    OkvrGameState next={};
    if(gui) next.loading=gui->isLoading();
    Character* character=ou && ou->initialized && ou->player?ou->player->selectedCharacter.getCharacter():0;
    if(character && character->isDestroyed()) character=0;
    const ULONGLONG now=GetTickCount64();
    // Only the explicit test-start path accepts default character creation.
    // Normal gameplay and existing saves never enter this bootstrap.
    if(testStart[0] && testLoadAttempted && gui && !gui->isLoading()) {
        if(character && !gui->isCharacterEditorMode() && testSave[0] && !testFixtureSaved) {
            if(!testSaveAfter)testSaveAfter=now+10000;
            if(now>=testSaveAfter)if(SaveManager* manager=SaveManager::getSingleton()) {
                testFixtureSaved=true;
                if(!manager->saveExists(manager->getSavePath(),testSave)) {manager->save(testSave,false);if(note)note("Saving new disposable fixture; existing saves cannot be overwritten");}
            }
        }
    }
    if(active) for(unsigned i=0;i<available;++i) {
        OkvrFrameInput& input=batch[i].input;
        if(now-batch[i].submitted>200) {releaseButtons();requestGameplayCancel(true);shortcutRouter.reset();continue;}
        lastFreshInput=batch[i].submitted;
        if(!updateUi(input,next,character)) submitGameplay(input,next);
    }
    if(held && now-lastFreshInput>200) releaseButtons();
    if(now-lastFreshInput>200) {requestGameplayCancel(true);shortcutRouter.reset();}
    // A loading hitch must not snatch an order list from the player's hands.
    if(now-lastFreshInput>3000)closeVrContext();
    // Refresh read-only visibility even when there are no input packets.
    if(gui) {
        MyGUI::InputManager* manager=MyGUI::InputManager::getInstancePtr();
        next.loading=gui->isLoading();next.uiVisible=gui->isVisible();next.uiDialogue=gui->inDialogue();
        next.uiModal=gui->hasModalMessage() || (manager && manager->isModalAny());
        next.uiInventory=gui->isAnyInventoryWindowOpen();next.uiStats=gui->isStatsWindowOpen();next.uiCharacterEditor=gui->isCharacterEditorMode();
        next.uiContext=ou && ou->player && ou->player->contextMenu.isVisible();
        next.uiCaptured=held || next.uiDialogue || next.uiModal || next.uiCharacterEditor || (active && manager && manager->isCaptureMouse());
    } else if(MyGUI::InputManager* manager=MyGUI::InputManager::getInstancePtr()) {
        next.uiVisible=1;next.uiModal=manager->isModalAny();
        next.uiCaptured=held || next.uiModal || (active && manager->isCaptureMouse());
    }
    InventoryGUI* pack=gui && character && !next.loading && next.uiInventory?gui->getInventoryWindow(character->getHandle()):0;
    snapshotPack(next.uiCaptured || next.uiContext?0:pack,character,nextPack);
    InventoryGUI* partner=next.uiCaptured || next.uiContext?0:tradePartner(pack);
    if(!partner)memset(&nextTrade,0,offsetof(OkvrTradeState,stock)+offsetof(OkvrPackState,items));
    else if(now>=tradeAfter || nextTrade.offerRevision!=packStatus.revision) {
        tradeAfter=now+120;
        snapshotTrade(pack,partner,packStatus,nextTrade);
        nextTrade.resultSerial=tradeSerial;nextTrade.result=tradeResult;nextTrade.resultMode=tradeMode;
    }
    InventoryGUI* child=pack && pack->isVisible()?pack->childInventory:0;
    void* replaced[2]={0,0};unsigned replacedCount=0;
    if(!character || next.loading || !snapshotSlate(nextSlate,replaced,replacedCount)) {
        memset(&nextSlate,0,sizeof(nextSlate));replacedCount=0;
    }
    updateUiSurfaces(character!=0,next.loading!=0,lastPointerTarget,pack?pack->getWidget():0,child?child->getWidget():0,
        partner && nextTrade.stock.sectionCount && !nextTrade.stock.overflow?partner->getWidget():0,replaced,replacedCount);
    const bool refreshRoster=now>=rosterAfter;
    if(refreshRoster){rosterAfter=now+250;snapshotRoster(next.loading?0:character,nextRoster);}
    AcquireSRWLockExclusive(&queueLock);
    const bool changed=next.uiInventory!=status.uiInventory || next.uiStats!=status.uiStats || next.uiContext!=status.uiContext || next.uiDialogue!=status.uiDialogue;
    nextPack.revision=packStatus.revision;
    const size_t bytes=packBytes(nextPack);
    if(bytes!=packBytes(packStatus) || memcmp(&packStatus,&nextPack,bytes)) {
        ++nextPack.revision;
        memcpy(&packStatus,&nextPack,bytes);
        tradeAfter=0;
    }
    nextTrade.stock.revision=tradeStatus.stock.revision;
    const size_t tradeSize=tradeBytes(nextTrade);
    if(tradeSize!=tradeBytes(tradeStatus) || memcmp(&tradeStatus,&nextTrade,tradeSize)) {
        ++nextTrade.stock.revision;
        memcpy(&tradeStatus,&nextTrade,tradeSize);
    }
    nextSlate.revision=slateStatus.revision;
    if(memcmp(&slateStatus,&nextSlate,slateBytes(nextSlate))) {
        ++nextSlate.revision;slateStatus=nextSlate;
    }
    if(refreshRoster) {
        nextRoster.revision=rosterStatus.revision;
        if(memcmp(&rosterStatus,&nextRoster,sizeof(nextRoster))){++nextRoster.revision;rosterStatus=nextRoster;}
    }
    status=next;ReleaseSRWLockExclusive(&queueLock);
    if(changed && note) {char text[160];sprintf_s(text,"Native UI: inventory=%u stats=%u context=%u dialogue=%u",next.uiInventory,next.uiStats,next.uiContext,next.uiDialogue);note(text);}
}
static void titleShow(TitleScreen* self,bool on) {
    originalTitleShow(self,on);
    if(on) {uiInitialized=true;if(note)note("Title screen initialization completed; native UI consumer enabled");}
}
static void editorUpdate(CharacterEditWindow* self) {
    originalEditorUpdate(self);
    // Character creation precedes ForgottenGUI. Use the editor's own update
    // callback and a loaded native appearance, not the in-game GUI singleton.
    if(!testStart[0] || !testLoadAttempted || testEditorConfirmed || !self->character)return;
    AppearanceBase* appearance=self->character->getAppearance();
    if(!appearance || appearance->failedToLoad() || !appearance->getBody())return;
    if(!testEditorAfter)testEditorAfter=GetTickCount64()+5000;
    if(GetTickCount64()<testEditorAfter)return;
    testEditorConfirmed=true;if(note)note("Accepting default character for disposable fixture");
    self->confirmButton(0);
}
bool initializeUi(void (*logger)(const char*)) {
    note=logger;initializeSlate(logger);
    const DWORD testStartSize=GetEnvironmentVariableA("OKVR_TEST_START",testStart,sizeof(testStart));
    if(testStartSize>=sizeof(testStart))testStart[0]=0;
    const DWORD testSaveSize=GetEnvironmentVariableA("OKVR_TEST_SAVE",testSave,sizeof(testSave));
    if(testSaveSize>=sizeof(testSave)) testSave[0]=0;
    else if(testSaveSize) {
        bool valid=strncmp(testSave,"okvr-test-",10)==0;
        for(unsigned i=0;testSave[i];++i)if(!((testSave[i]>='a'&&testSave[i]<='z')||(testSave[i]>='A'&&testSave[i]<='Z')||(testSave[i]>='0'&&testSave[i]<='9')||testSave[i]=='-'||testSave[i]=='_'))valid=false;
        if(!valid)testSave[0]=0;
    }
    if(!hooked) {
        if(!originalTitleShow && KenshiLib::AddHook(KenshiLib::GetRealAddress(&TitleScreen::_NV_show),titleShow,&originalTitleShow)!=KenshiLib::SUCCESS) return false;
        if(!originalEditorUpdate && KenshiLib::AddHook(KenshiLib::GetRealAddress(&CharacterEditWindow::update),editorUpdate,&originalEditorUpdate)!=KenshiLib::SUCCESS)return false;
        if(!originalContextMenuUpdate && KenshiLib::AddHook(KenshiLib::GetRealAddress(&ContextMenu::update),contextMenuUpdate,&originalContextMenuUpdate)!=KenshiLib::SUCCESS)return false;
        if(!originalShowContextMenu && KenshiLib::AddHook(KenshiLib::GetRealAddress(&ContextMenu::showContextMenu),contextMenuShow,&originalShowContextMenu)!=KenshiLib::SUCCESS)return false;
        HMODULE module=GetModuleHandleW(L"MyGUIEngine_x64.dll");
        FARPROC address=module?GetProcAddress(module,"?frameEvent@Gui@MyGUI@@QEAAXM@Z"):0;
        if(!originalUpdate && (!address || KenshiLib::AddHook(reinterpret_cast<void*>(address),uiUpdate,reinterpret_cast<void**>(&originalUpdate))!=KenshiLib::SUCCESS)) return false;
        hooked=true;
    }
    AcquireSRWLockExclusive(&queueLock);enabled=true;cancelPending=true;count=0;readIndex=0;ReleaseSRWLockExclusive(&queueLock);
    return true;
}
void submitUi(const OkvrFrameInput& input,OkvrGameState& output) {
    AcquireSRWLockExclusive(&queueLock);
    if(enabled) {
        if(count==32) {count=0;readIndex=0;cancelPending=true;}
        Pending& packet=pending[(readIndex+count)%32];packet.input=input;packet.submitted=GetTickCount64();++count;
    }
    ReleaseSRWLockExclusive(&queueLock);
}
void readUiStatus(OkvrGameState& output) {
    AcquireSRWLockShared(&queueLock);output.loading=status.loading;output.uiVisible=status.uiVisible;output.uiCaptured=status.uiCaptured;
    output.uiDialogue=status.uiDialogue;output.uiModal=status.uiModal;output.uiInventory=status.uiInventory;output.uiStats=status.uiStats;output.uiCharacterEditor=status.uiCharacterEditor;output.uiContext=status.uiContext;
    if(output.pack && output.pack->revision!=packStatus.revision)
        memcpy(output.pack,&packStatus,packBytes(packStatus));
    if(output.trade && output.trade->stock.revision!=tradeStatus.stock.revision)
        memcpy(output.trade,&tradeStatus,tradeBytes(tradeStatus));
    if(output.slate && output.slate->revision!=slateStatus.revision)*output.slate=slateStatus;
    if(output.roster && output.roster->revision!=rosterStatus.revision)*output.roster=rosterStatus;
    ReleaseSRWLockShared(&queueLock);
}
void requestWorldContext(const OkvrObjectKey& target,uint32_t width,uint32_t height) {
    AcquireSRWLockExclusive(&queueLock);if(enabled){contextTarget=target;contextWidth=width;contextHeight=height;contextPending=true;}ReleaseSRWLockExclusive(&queueLock);
}
void stopUi() {
    requestGameplayCancel();
    AcquireSRWLockExclusive(&queueLock);enabled=false;count=0;readIndex=0;cancelPending=true;contextPending=false;ReleaseSRWLockExclusive(&queueLock);
}
}
