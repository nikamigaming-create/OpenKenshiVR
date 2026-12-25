// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
class RootObject;

// The native order list, opened from VR. The desktop closes it as soon as the
// mouse strays; one opened here stays until the player puts it away. UI thread.
namespace okvr_game {
bool initializeContextMenu();
bool contextMenuVisible();
bool contextMenuHeldOpen(); // Visible, and opened from VR.
void openContextMenu(RootObject* target);
void closeContextMenu();
// Follows the dismiss button, so call it once for each packet. True on a fresh
// press by a tracked hand while the list is held open.
bool updateContextDismissal(bool tracked, bool down);

// Changes made in this scope are the player's own and may close the list.
class ContextMenuCommand {
    bool previous_;

public:
    ContextMenuCommand();
    ~ContextMenuCommand();
};
} // namespace okvr_game
