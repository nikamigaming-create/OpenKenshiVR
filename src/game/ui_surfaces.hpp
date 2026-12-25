// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"

namespace MyGUI {
class Widget;
}

namespace okvr_game {
// Native windows whose whole content the slate shows instead.
struct ReplacedWindows {
    MyGUI::Widget* roots[2];
    unsigned count;

    ReplacedWindows() : count(0) {}

    void add(MyGUI::Widget* root) {
        if (root && !contains(root) && count < 2)
            roots[count++] = root;
    }

    bool contains(const MyGUI::Widget* root) const {
        for (unsigned i = 0; i < count; ++i)
            if (roots[i] == root)
                return true;
        return false;
    }
};

// Windows that VR gear stands in for. Trade is the window opened against the
// player's own inventory.
struct UiSurfaceRoles {
    MyGUI::Widget *pack, *bag, *trade;
    ReplacedWindows replaced;

    UiSurfaceRoles() : pack(0), bag(0), trade(0) {}
};

bool initializeUiSurfaces(void (*drawScope)(uint64_t));
void updateUiSurfaces(const UiSurfaceRoles& roles, uint64_t pointerTarget);
void suspendUiSurfaces(); // While there is no running game to show windows of.
void restoreUiSurfaces();
void readUiSurfaces(OkvrGameState& output);
bool selectUiSurface(uint64_t id);
void clearUiSurfaceSelection();
bool matchesUiSurface(uint64_t id, MyGUI::Widget* root);
} // namespace okvr_game
