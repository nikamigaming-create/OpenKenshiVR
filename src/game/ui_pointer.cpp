// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <kenshi/Character.h>
#include <kenshi/Globals.h>
#include <kenshi/gui/ForgottenGUI.h>
#include <kenshi/gui/InventoryGUI.h>
#include <mygui/MyGUI_InputManager.h>
#include <mygui/MyGUI_Widget.h>
#include "ui_pointer.hpp"
#include "ui_input.hpp"
#include "ui_surfaces.hpp"

namespace okvr_game {
namespace {
const int MAX_SCROLL = 480;
const int WHEEL_LIMIT = 1000000000;

struct Pointer {
    int x, y;
    int wheel;     // MyGUI expects an absolute wheel coordinate.
    unsigned held; // One bit for each button.
} pointer = {};

enum { BUTTONS = 2 };

MyGUI::MouseButton nativeButton(int button) {
    return button ? MyGUI::MouseButton::Right : MyGUI::MouseButton::Left;
}

void move() {
    MyGUI::InputManager::getInstance().injectMouseMove(pointer.x, pointer.y, pointer.wheel);
}

void press(int button) {
    const unsigned bit = 1u << button;
    if (pointer.held & bit)
        return;
    move();
    MyGUI::InputManager::getInstance().injectMousePress(pointer.x, pointer.y, nativeButton(button));
    pointer.held |= bit;
}

void release(int button) {
    const unsigned bit = 1u << button;
    if (!(pointer.held & bit))
        return;
    MyGUI::InputManager::getInstance().injectMouseRelease(
        pointer.x, pointer.y, nativeButton(button));
    pointer.held &= ~bit;
}

// Bounded per-frame motion and enough range for a long play session.
void scroll(int amount) {
    if (pointer.wheel > WHEEL_LIMIT || pointer.wheel < -WHEEL_LIMIT)
        pointer.wheel = 0;
    pointer.wheel += std::max(-MAX_SCROLL, std::min(MAX_SCROLL, amount));
    move();
}

InventoryGUI* inventoryShownAs(uint64_t surface, Character* character) {
    InventoryGUI* pack = gui->getInventoryWindow(character->getHandle());
    if (!pack || !pack->isVisible())
        return 0;
    if (matchesUiSurface(surface, pack->getWidget()))
        return pack;
    InventoryGUI* bag = pack->childInventory;
    return bag && bag->isVisible() && matchesUiSurface(surface, bag->getWidget()) ? bag : 0;
}

bool pointerOver(MyGUI::Widget* widget) {
    if (!widget || !widget->getVisible())
        return false;
    const MyGUI::IntCoord at = widget->getAbsoluteCoord();
    return pointer.x >= at.left && pointer.x < at.left + at.width && pointer.y >= at.top
        && pointer.y < at.top + at.height;
}

// The desktop inventory's left drag reads the OS cursor on release. A
// controller press here could start a drop-to-world at an unrelated pixel.
// In the optional flat view leave tooltips, right clicks and controls live.
bool pointerOverItem(Character* character, uint64_t surface) {
    InventoryGUI* inventory =
        gui && character && surface ? inventoryShownAs(surface, character) : 0;
    if (!inventory)
        return false;
    for (auto it = inventory->inventorySections.begin(); it != inventory->inventorySections.end();
        ++it) {
        if (!it->second)
            continue;
        const auto& icons = it->second->itemsIcons;
        for (size_t i = 0; i < icons.size(); ++i)
            if (icons[i] && pointerOver(icons[i]->getWidget()))
                return true;
    }
    return false;
}

void play(const OkvrUiEvent& event, const OkvrFrameInput& input, Character* character) {
    const bool knownButton = event.value >= 0 && event.value < BUTTONS;
    pointer.x = std::max(0, std::min(int(input.width) - 1, event.x));
    pointer.y = std::max(0, std::min(int(input.height) - 1, event.y));
    switch (event.kind) {
    case OKVR_UI_MOVE:
        move();
        break;
    case OKVR_UI_DOWN:
        if (knownButton && (event.value || !pointerOverItem(character, input.uiTargetId)))
            press(event.value);
        break;
    case OKVR_UI_UP:
        if (knownButton)
            release(event.value);
        break;
    case OKVR_UI_SCROLL:
        scroll(event.value);
        break;
    }
}

bool usable(const OkvrFrameInput& input) {
    return input.uiSurfaceVisible && input.uiEventCount <= 8
        && uiViewValid(input.width, input.height);
}
} // namespace

bool pointerHeld() {
    return pointer.held != 0;
}

void releasePointer() {
    if (MyGUI::InputManager::getInstancePtr())
        for (int i = 0; i < BUTTONS; ++i)
            release(i);
    pointer.held = 0;
}

void hoverPointer(int x, int y) {
    pointer.x = x;
    pointer.y = y;
    move();
}

void playPointerEvents(const OkvrFrameInput& input, Character* character, bool dialogue) {
    // Scope native hit testing to the selected 3D window. A window that
    // closed after this packet was sent cannot receive stale presses.
    struct Selection {
        ~Selection() { clearUiSurfaceSelection(); }
    } selection;

    if (!usable(input) || !selectUiSurface(input.uiTargetId)) {
        releasePointer();
        return;
    }
    for (unsigned i = 0; i < input.uiEventCount; ++i) {
        const OkvrUiEvent& event = input.uiEvents[i];
        const bool contextClick =
            event.value == 1 && (event.kind == OKVR_UI_DOWN || event.kind == OKVR_UI_UP);
        // In a conversation that button already picked an answer.
        if (!(dialogue && contextClick))
            play(event, input, character);
    }
}
} // namespace okvr_game
