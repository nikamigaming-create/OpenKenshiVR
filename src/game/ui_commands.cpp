// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <kenshi/Character.h>
#include <kenshi/Globals.h>
#include <kenshi/GameWorld.h>
#include <kenshi/Inventory.h>
#include <kenshi/gui/DialogueWindow.h>
#include <kenshi/gui/ForgottenGUI.h>
#include <kenshi/gui/InventoryGUI.h>
#include <mygui/MyGUI_InputManager.h>
#include "ui_commands.hpp"
#include "context_menu.hpp"
#include "host.hpp"
#include "identity.hpp"
#include "pack.hpp"
#include "slate.hpp"
#include "squad.hpp"
#include "ui_input.hpp"
#include "ui_pointer.hpp"
#include "ui_status.hpp"
#include "ui_surfaces.hpp"

namespace okvr_game {
namespace {
UiShortcutRouter shortcutRouter;

UiShortcutContext nativeContext(bool loading, Character* character) {
    MyGUI::InputManager* manager = MyGUI::InputManager::getInstancePtr();
    UiShortcutContext context;
    context.available = manager != 0;
    context.world = gui && character;
    context.dialogue = gui && gui->inDialogue();
    context.loading = loading;
    context.modal = (gui && gui->hasModalMessage()) || (manager && manager->isModalAny());
    context.editor = gui && gui->isCharacterEditorMode();
    return context;
}

int moneyIn(InventoryGUI* window) {
    return window && window->getInventory() ? window->getInventory()->getMoney() : 0;
}

void trade(const OkvrFrameInput& input, InventoryGUI* pack, Character* character) {
    InventoryGUI* partner = tradePartner(pack);
    const bool take = input.tradeMode == OKVR_TRADE_TAKE;
    unsigned result = InventoryGUI::TradeResult::ERROR_INVALID;
    const int before = moneyIn(pack);
    if (partner && matchesUiSurface(input.uiTargetId, (take ? partner : pack)->getWidget()))
        result = tradeItem(pack, partner, character, publishedPack(), publishedTrade(),
            input.tradeMode, input.tradeMove);
    recordTradeResult(input.tradeMode, result);
    noteFormat("VR trade: %s item=%u result=%u money %d -> %d", take ? "take" : "give",
        input.tradeMove.item.index, result, before, moneyIn(pack));
}

void rearrangePack(const OkvrFrameInput& input, InventoryGUI* pack, Character* character) {
    const OkvrPackMove& move = input.packMove;
    const bool placed = pack && matchesUiSurface(input.uiTargetId, pack->getWidget())
        && movePackItem(pack, character, publishedPack(), move);
    noteFormat("VR pack: %s item=%u section=%u cell=%d,%d", placed ? "placed" : "cancelled",
        move.item.index, move.destination, move.x, move.y);
}

void letGoOfItem(
    const OkvrFrameInput& input, const UiShortcutContext& context, Character* character) {
    if (!packReleaseAllowed(input, context) || !ou || pointerHeld() || contextMenuVisible())
        return;
    InventoryGUI* pack = gui->getInventoryWindow(character->getHandle());
    if (input.tradeMode)
        trade(input, pack, character);
    else
        rearrangePack(input, pack, character);
}

bool closeTrade(const OkvrFrameInput& input, const UiShortcutContext& context) {
    if (input.tradeMode != OKVR_TRADE_CLOSE || pointerHeld() || !gui
        || !handheldRequestAllowed(input, context, OKVR_TRADE_ID))
        return false;
    gui->closeTradeWindow();
    note("VR trade: closed");
    return true;
}

bool answerSlate(const OkvrFrameInput& input, const UiShortcutContext& context) {
    if (!(input.slateLine || input.slateDismiss) || pointerHeld()
        || input.slateRevision != publishedSlate().revision
        || !handheldRequestAllowed(input, context, OKVR_SLATE_ID))
        return false;
    bool done = false;
    if (input.slateLine) {
        ContextMenuCommand command;
        done = chooseSlateLine(publishedSlate(), input.slateLine);
    } else if (contextMenuHeldOpen()) {
        closeContextMenu();
        done = true;
    }
    noteFormat("VR slate: %s mode=%u line=%u", done ? "accepted" : "stale", publishedSlate().mode,
        input.slateLine);
    return true;
}

bool journalInUse(const OkvrFrameInput& input, const UiShortcutContext& context) {
    return !pointerHeld() && handheldRequestAllowed(input, context, OKVR_BOOK_ID);
}

// Changing bodies ends the packet: the rest of it was meant for the old one.
bool leadSquad(const OkvrFrameInput& input, const UiShortcutContext& context) {
    const OkvrSquadRequest& request = input.squadRequest;
    if (!request.act || pointerHeld() || !squadRequestAllowed(input, context))
        return false;
    const bool done = commandSquad(request, publishedRoster());
    refreshRoster();
    noteFormat("VR journal: squad act=%u order=%u on=%u squad=%u %s", request.act, request.order,
        request.on, request.squad, done ? "done" : "refused");
    return done && request.act == OKVR_SQUAD_BECOME;
}

void changeGameSpeed(const OkvrFrameInput& input, const UiShortcutContext& context) {
    const uint32_t speed = input.speedRequest;
    if ((speed != 1 && speed != 2 && speed != 5) || !ou || !journalInUse(input, context))
        return;
    if (ou->isPaused())
        ou->userPause(false);
    ou->setGameSpeed(float(speed), true);
    noteFormat("VR journal: time x%u, native now %.2f", speed, ou->getFrameSpeedMultiplier());
}

bool wristPageOpen(uint32_t action, const hand& character) {
    switch (action) {
    case OKVR_PACK:
        return gui->hasInventoryWindowOpen(character);
    case OKVR_STATS:
        return gui->isStatsWindowOpen();
    default:
        return ou->isPaused();
    }
}

// Replaces what the buttons asked for by what was touched on the wrist.
void addWristCommand(const OkvrFrameInput& input, const UiShortcutContext& context,
    Character* character, UiShortcutActions& actions) {
    if (!input.wristAction || !character || !gui || !ou || pointerHeld() || contextMenuVisible())
        return;
    const hand selected = character->getHandle();
    if (!wristCommandAllowed(
            input, context, keyOf(selected), wristPageOpen(input.wristAction, selected)))
        return;
    if (input.wristAction == OKVR_PAUSE)
        actions.replies = UI_PAUSE;
    else
        actions.menus = input.wristAction == OKVR_PACK ? UI_INVENTORY : UI_STATS;
    note(actions.menus == UI_INVENTORY  ? "VR wrist: inventory"
            : actions.menus == UI_STATS ? "VR wrist: stats"
                                        : "VR wrist: time");
}

void reply(unsigned replies) {
    for (unsigned i = 0; i < 4; ++i)
        if (replies & (1u << i)) {
            releasePointer();
            gui->dialogue->activateResponse(i);
            return;
        }
}

void togglePause() {
    ou->userPause(!ou->isPaused());
    note(ou->isPaused() ? "VR pause command: paused" : "VR pause command: running");
}

void toggleMenus(const UiShortcutActions& actions, Character* character) {
    if (actions.menus && !gui->isVisible())
        gui->toggle();
    if (actions.menus & UI_INVENTORY)
        gui->toggleInventory(character->getHandle(), 0, false);
    if (actions.menus & UI_STATS)
        gui->toggleStatsWindow(character->getHandle());
    if ((actions.replies & UI_PAUSE) && ou)
        togglePause();
}

void operateNativeUi(const OkvrFrameInput& input, const UiShortcutActions& actions, bool dialogue,
    Character* character) {
    if (gui && input.uiSurfaceVisible && !gui->isVisible())
        gui->toggle();
    if (dialogue && gui->dialogue)
        reply(actions.replies);
    if (gui && character && !dialogue && !gui->hasModalMessage() && !gui->isCharacterEditorMode())
        toggleMenus(actions, character);
    playPointerEvents(input, character, dialogue);
}
} // namespace

bool applyUiPacket(const OkvrFrameInput& input, OkvrGameState& ui, Character* character) {
    const UiShortcutContext context = nativeContext(ui.loading != 0, character);
    const bool live = input.active && input.focused && context.available && !context.loading;
    // A face button used as the pointer's contextual click must not also
    // activate a response, toggle inventory, or pause the simulation.
    UiShortcutActions actions = shortcutRouter.update(input, context);
    // The skill shortcut opens the journal on the host side.
    actions.menus &= UI_INVENTORY;
    if (updateContextDismissal(live && input.hands[1].tracked, input.hands[1].secondary != 0)) {
        closeContextMenu();
        return true;
    }
    letGoOfItem(input, context, character);
    if (closeTrade(input, context) || answerSlate(input, context) || leadSquad(input, context))
        return true;
    changeGameSpeed(input, context);
    addWristCommand(input, context, character, actions);
    if (live)
        operateNativeUi(input, actions, context.dialogue, character);
    else
        releasePointer();
    // The title screen's state must not reach the gameplay packet.
    if (gui)
        readNativeUi(ui, live);
    return false;
}

void resetUiShortcuts() {
    shortcutRouter.reset();
}
} // namespace okvr_game
