// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <kenshi/Globals.h>
#include <kenshi/GameWorld.h>
#include <kenshi/PlayerInterface.h>
#include "context_menu.hpp"
#include "hook.hpp"
#include "ui_input.hpp"

namespace okvr_game {
namespace {
volatile LONG heldOpen = 0;
__declspec(thread) bool playerCommand = false;
UiShortcutButtons dismissButton;
void (*updateOriginal)(ContextMenu*) = 0;
void (*showOriginal)(ContextMenu*, bool, RootObject*) = 0;

bool holding() {
    return InterlockedCompareExchange(&heldOpen, 0, 0) != 0;
}

void letGo() {
    InterlockedExchange(&heldOpen, 0);
}

bool isPlayerMenu(ContextMenu* menu) {
    return menu && ou && ou->player && menu == &ou->player->contextMenu;
}

void showHook(ContextMenu* self, bool on, RootObject* what) {
    if (!on && holding() && !playerCommand && isPlayerMenu(self) && self->isVisible()
        && !self->delayedDestroyFlag)
        return;
    showOriginal(self, on, what);
    if (isPlayerMenu(self) && (!on || !self->isVisible()))
        letGo();
}

void updateHook(ContextMenu* self) {
    if (holding() && isPlayerMenu(self)) {
        if (self->isVisible() && !self->delayedDestroyFlag)
            return;
        letGo();
    }
    updateOriginal(self);
}
} // namespace

ContextMenuCommand::ContextMenuCommand() : previous_(playerCommand) {
    playerCommand = true;
}

ContextMenuCommand::~ContextMenuCommand() {
    playerCommand = previous_;
}

bool initializeContextMenu() {
    return hookOnce(KenshiLib::GetRealAddress(&ContextMenu::update), updateHook, &updateOriginal)
        && hookOnce(
            KenshiLib::GetRealAddress(&ContextMenu::showContextMenu), showHook, &showOriginal);
}

bool contextMenuVisible() {
    return ou && ou->player && ou->player->contextMenu.isVisible();
}

bool contextMenuHeldOpen() {
    return holding() && contextMenuVisible();
}

void openContextMenu(RootObject* target) {
    ContextMenu& menu = ou->player->contextMenu;
    {
        ContextMenuCommand command;
        menu.showContextMenu(true, target);
    }
    if (menu.isVisible()) {
        menu.rightMouseActivated = false;
        InterlockedExchange(&heldOpen, 1);
        dismissButton.reset();
    }
}

void closeContextMenu() {
    letGo();
    dismissButton.reset();
    if (contextMenuVisible()) {
        ContextMenuCommand command;
        ou->player->contextMenu.showContextMenu(false, 0);
    }
}

bool updateContextDismissal(bool tracked, bool down) {
    return dismissButton.update(tracked && contextMenuHeldOpen(), down ? 1u : 0u) != 0;
}
} // namespace okvr_game
