// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstddef>
#include <cstring>
#include <kenshi/Character.h>
#include <kenshi/Globals.h>
#include <kenshi/gui/ForgottenGUI.h>
#include <kenshi/gui/InventoryGUI.h>
#include <mygui/MyGUI_InputManager.h>
#include "ui_status.hpp"
#include "atlas.hpp"
#include "context_menu.hpp"
#include "host.hpp"
#include "pack.hpp"
#include "roster.hpp"
#include "slate.hpp"
#include "lock.hpp"
#include "ui.hpp"
#include "ui_pointer.hpp"
#include "ui_surfaces.hpp"

namespace okvr_game {
namespace {
enum { TRADE_INTERVAL_MS = 120, ROSTER_INTERVAL_MS = 250, ATLAS_INTERVAL_MS = 50 };

struct Snapshots {
    OkvrPackState pack;
    OkvrTradeState trade;
    OkvrSlateState slate;
    OkvrRosterState roster;
    OkvrAtlasState atlas;
};

// Only the UI thread writes. It may therefore read published without the lock.
SRWLOCK publishedLock = SRWLOCK_INIT;
OkvrGameState publishedUi = {};
Snapshots published = {};
Snapshots next = {}; // UI thread only.
ULONGLONG nextTradeLook = 0, nextRosterLook = 0, nextAtlasLook = 0;

struct TradeOutcome {
    unsigned serial, result, mode;
} tradeOutcome = {};

InventoryGUI* openPack(const OkvrGameState& ui, Character* character) {
    return gui && character && !ui.loading && ui.uiInventory
        ? gui->getInventoryWindow(character->getHandle())
        : 0;
}

// Prices take a walk through both containers, so look less often than the
// display refreshes unless the pack itself changed.
void lookAtTrade(InventoryGUI* pack, InventoryGUI* partner) {
    if (!partner) {
        memset(&next.trade, 0, offsetof(OkvrTradeState, stock) + offsetof(OkvrPackState, items));
        return;
    }
    const ULONGLONG now = GetTickCount64();
    if (now < nextTradeLook && next.trade.offerRevision == published.pack.revision)
        return;
    nextTradeLook = now + TRADE_INTERVAL_MS;
    snapshotTrade(pack, partner, published.pack, next.trade);
    next.trade.resultSerial = tradeOutcome.serial;
    next.trade.result = tradeOutcome.result;
    next.trade.resultMode = tradeOutcome.mode;
}

UiSurfaceRoles lookAtWindows(const OkvrGameState& ui, Character* character) {
    UiSurfaceRoles roles;
    InventoryGUI* pack = openPack(ui, character);
    const bool busy = ui.uiCaptured || ui.uiContext;
    snapshotPack(busy ? 0 : pack, character, next.pack);
    InventoryGUI* partner = busy ? 0 : tradePartner(pack);
    lookAtTrade(pack, partner);
    if (!character || ui.loading || !snapshotSlate(next.slate, roles.replaced)) {
        memset(&next.slate, 0, sizeof(next.slate));
        roles.replaced = ReplacedWindows();
    }
    if (pack) {
        InventoryGUI* bag = pack->isVisible() ? pack->childInventory : 0;
        roles.pack = pack->getWidget();
        roles.bag = bag ? bag->getWidget() : 0;
    }
    if (partner && next.trade.stock.sectionCount && !next.trade.stock.overflow)
        roles.trade = partner->getWidget();
    return roles;
}

template <class State>
uint64_t& revisionOf(State& state) {
    return state.revision;
}

uint64_t& revisionOf(OkvrTradeState& state) {
    return state.stock.revision;
}

// Copies the used bytes of a changed snapshot under a new revision.
template <class State>
bool publish(State& current, State& shown, size_t bytes) {
    revisionOf(current) = revisionOf(shown);
    if (!memcmp(&shown, &current, bytes))
        return false;
    ++revisionOf(current);
    memcpy(&shown, &current, bytes);
    return true;
}

bool windowsChanged(const OkvrGameState& before, const OkvrGameState& now) {
    return now.uiInventory != before.uiInventory || now.uiStats != before.uiStats
        || now.uiContext != before.uiContext || now.uiDialogue != before.uiDialogue;
}
} // namespace

void readNativeUi(OkvrGameState& output, bool pointerLive) {
    MyGUI::InputManager* manager = MyGUI::InputManager::getInstancePtr();
    const bool captured = pointerLive && manager && manager->isCaptureMouse();
    if (gui) {
        output.loading = gui->isLoading();
        output.uiVisible = gui->isVisible();
        output.uiDialogue = gui->inDialogue();
        output.uiModal = gui->hasModalMessage() || (manager && manager->isModalAny());
        output.uiInventory = gui->isAnyInventoryWindowOpen();
        output.uiStats = gui->isStatsWindowOpen();
        output.uiCharacterEditor = gui->isCharacterEditorMode();
        output.uiContext = contextMenuVisible();
        output.uiCaptured = pointerHeld() || output.uiDialogue || output.uiModal
            || output.uiCharacterEditor || captured;
    } else if (manager) {
        // The title screen exists before the in-game GUI.
        output.uiVisible = 1;
        output.uiModal = manager->isModalAny();
        output.uiCaptured = pointerHeld() || output.uiModal || captured;
    }
}

void publishUiStatus(const OkvrGameState& ui, Character* character, uint64_t pointerTarget) {
    const UiSurfaceRoles roles = lookAtWindows(ui, character);
    if (!character || ui.loading)
        suspendUiSurfaces();
    else
        updateUiSurfaces(roles, pointerTarget);
    const bool rosterDue = GetTickCount64() >= nextRosterLook;
    if (rosterDue) {
        nextRosterLook = GetTickCount64() + ROSTER_INTERVAL_MS;
        snapshotRoster(ui.loading ? 0 : character, next.roster);
        next.roster.company =
            published.roster.company + !sameCompany(next.roster, published.roster);
    }
    const bool atlasDue = GetTickCount64() >= nextAtlasLook;
    if (atlasDue) {
        nextAtlasLook = GetTickCount64() + ATLAS_INTERVAL_MS;
        snapshotAtlas(ui.loading ? 0 : character, next.atlas);
    }
    bool changed = false;
    {
        ExclusiveLock lock(publishedLock);
        changed = windowsChanged(publishedUi, ui);
        if (publish(next.pack, published.pack, packBytes(next.pack)))
            nextTradeLook = 0;
        publish(next.trade, published.trade, tradeBytes(next.trade));
        publish(next.slate, published.slate, sizeof(next.slate));
        if (rosterDue)
            publish(next.roster, published.roster, sizeof(next.roster));
        if (atlasDue)
            publish(next.atlas, published.atlas, sizeof(next.atlas));
        publishedUi = ui;
    }
    if (changed)
        noteFormat("Native UI: inventory=%u stats=%u context=%u dialogue=%u", ui.uiInventory,
            ui.uiStats, ui.uiContext, ui.uiDialogue);
}

void recordTradeResult(unsigned mode, unsigned result) {
    ++tradeOutcome.serial;
    tradeOutcome.result = result;
    tradeOutcome.mode = mode;
    nextTradeLook = 0;
}

void refreshRoster() {
    nextRosterLook = 0;
}

const OkvrPackState& publishedPack() {
    return published.pack;
}

const OkvrTradeState& publishedTrade() {
    return published.trade;
}

const OkvrSlateState& publishedSlate() {
    return published.slate;
}

const OkvrRosterState& publishedRoster() {
    return published.roster;
}

void readUiStatus(OkvrGameState& output) {
    SharedLock lock(publishedLock);
    output.loading = publishedUi.loading;
    output.uiVisible = publishedUi.uiVisible;
    output.uiCaptured = publishedUi.uiCaptured;
    output.uiDialogue = publishedUi.uiDialogue;
    output.uiModal = publishedUi.uiModal;
    output.uiInventory = publishedUi.uiInventory;
    output.uiStats = publishedUi.uiStats;
    output.uiCharacterEditor = publishedUi.uiCharacterEditor;
    output.uiContext = publishedUi.uiContext;
    if (output.pack && output.pack->revision != published.pack.revision)
        memcpy(output.pack, &published.pack, packBytes(published.pack));
    if (output.trade && output.trade->stock.revision != published.trade.stock.revision)
        memcpy(output.trade, &published.trade, tradeBytes(published.trade));
    if (output.slate && output.slate->revision != published.slate.revision)
        *output.slate = published.slate;
    if (output.roster && output.roster->revision != published.roster.revision)
        *output.roster = published.roster;
    if (output.atlas && output.atlas->revision != published.atlas.revision)
        *output.atlas = published.atlas;
}
} // namespace okvr_game
