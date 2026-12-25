// SPDX-License-Identifier: GPL-3.0-or-later
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>
#include <kenshi/Globals.h>
#include <kenshi/Character.h>
#include <kenshi/GameWorld.h>
#include <kenshi/PlayerInterface.h>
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
#include "text.hpp"
#include "ui_surfaces.hpp"
#include "host.hpp"
#include "identity.hpp"

namespace okvr_game {
namespace {
MyGUI::TextBox* textBox(MyGUI::Widget* widget) {
    return widget ? widget->castType<MyGUI::TextBox>(false) : 0;
}

std::string caption(MyGUI::TextBox* box) {
    return box ? box->getCaption().asUTF8() : std::string();
}

MyGUI::Widget* rootOf(MyGUI::Widget* widget) {
    while (widget && widget->getParent())
        widget = widget->getParent();
    return widget;
}

void words(MyGUI::Widget* widget, std::string& out, unsigned depth = 0) {
    if (!widget || !widget->getVisible() || depth > 4)
        return;
    const std::string own = caption(textBox(widget));
    if (!own.empty()) {
        if (!out.empty())
            out += "  ";
        out += own;
    }
    MyGUI::EnumeratorWidgetPtr child = widget->getEnumerator();
    while (child.next())
        words(child.current(), out, depth + 1);
}

// The widget in this row that carries the game's own command handler.
MyGUI::Widget* actor(MyGUI::Widget* widget, unsigned depth = 0) {
    if (!widget || !widget->getVisible() || !widget->getEnabled() || depth > 4)
        return 0;
    if (!widget->eventMouseButtonPressed.empty() || !widget->eventMouseButtonReleased.empty()
        || !widget->eventMouseButtonClick.empty())
        return widget;
    MyGUI::EnumeratorWidgetPtr child = widget->getEnumerator();
    while (child.next())
        if (MyGUI::Widget* found = actor(child.current(), depth + 1))
            return found;
    return 0;
}

struct Row {
    MyGUI::Widget* sender;
    std::string text;
};

bool above(const Row& a, const Row& b) {
    const MyGUI::IntCoord p = a.sender->getAbsoluteCoord(), q = b.sender->getAbsoluteCoord();
    return p.top != q.top ? p.top < q.top : p.left < q.left;
}

// The rows of the first order list of a session, for bug reports.
bool ordersDescribed = false;

void describeRow(MyGUI::Widget* widget, const Row& row) {
    noteFormat("VR orders row: type=%s name=%s text=%s handler=%u pressed=%u released=%u click=%u",
        widget->getTypeName().c_str(), widget->getName().c_str(), row.text.c_str(),
        unsigned(row.sender != 0),
        unsigned(row.sender && !row.sender->eventMouseButtonPressed.empty()),
        unsigned(row.sender && !row.sender->eventMouseButtonReleased.empty()),
        unsigned(row.sender && !row.sender->eventMouseButtonClick.empty()));
}

void appendRows(ContextMenuGUI* menu, std::vector<Row>& out) {
    if (!menu || !menu->optionsList || !menu->getVisible())
        return;
    const size_t first = out.size();
    MyGUI::EnumeratorWidgetPtr child = menu->optionsList->getEnumerator();
    while (child.next()) {
        Row row;
        row.sender = actor(child.current());
        words(child.current(), row.text);
        if (!ordersDescribed)
            describeRow(child.current(), row);
        if (row.sender && !row.text.empty())
            out.push_back(row);
    }
    std::sort(out.begin() + first, out.end(), above);
}

std::vector<Row> orderRows() {
    std::vector<Row> rows;
    ContextMenu& menu = ou->player->contextMenu;
    if (menu.delayedDestroyFlag)
        return rows;
    appendRows(menu.menuGUI, rows);
    if (menu.menuGUI2 != menu.menuGUI)
        appendRows(menu.menuGUI2, rows);
    if (!rows.empty())
        ordersDescribed = true;
    return rows;
}

bool snapshotTalk(OkvrSlateState& out, ReplacedWindows& windows) {
    DialogueWindow* window = gui->dialogue;
    if (!window || !window->isVisible() || !window->conversationNPCSpeech
        || !window->conversationNPCPanel || window->replyTexts.size() > OKVR_SLATE_LINES)
        return false;
    copyText(out.title, caption(window->conversationNPCNameText));
    copyText(out.speaker, caption(window->conversationPCNameText));
    copyText(out.body, caption(window->conversationNPCSpeech));
    for (size_t i = 0; i < window->replyTexts.size(); ++i) {
        // A hidden slot ends the list. Order is the native reply index.
        MyGUI::TextBox* reply = window->replyTexts[i];
        const std::string text = reply && reply->getVisible() ? caption(reply) : std::string();
        if (text.empty())
            break;
        copyText(out.lines[out.lineCount++], text);
    }
    if (!out.body[0] && !out.lineCount)
        return false;
    out.mode = OKVR_SLATE_TALK;
    windows.add(rootOf(window->conversationNPCPanel));
    windows.add(rootOf(window->conversationPCPanel));
    return windows.count != 0;
}

bool snapshotOrders(OkvrSlateState& out, ReplacedWindows& windows) {
    const std::vector<Row> rows = orderRows();
    if (rows.empty() || rows.size() > OKVR_SLATE_LINES)
        return false;
    ContextMenu& menu = ou->player->contextMenu;
    copyText(out.title, menu.contextMenuName);
    if (!out.title[0] && menu.menuGUI)
        copyText(out.title, caption(menu.menuGUI->nameText));
    for (size_t i = 0; i < rows.size(); ++i)
        copyText(out.lines[i], rows[i].text);
    out.lineCount = unsigned(rows.size());
    out.mode = OKVR_SLATE_ORDERS;
    ContextMenuGUI* menus[] = {menu.menuGUI, menu.menuGUI2};
    for (unsigned i = 0; i < 2; ++i)
        if (menus[i] && menus[i]->getVisible())
            windows.add(rootOf(menus[i]->getMainWidget()));
    return windows.count != 0;
}

} // namespace

bool snapshotSlate(OkvrSlateState& out, ReplacedWindows& windows) {
    memset(&out, 0, sizeof(out));
    windows = ReplacedWindows();
    if (!gui || !ou || !ou->player || gui->isLoading() || gui->hasModalMessage())
        return false;
    if (gui->inDialogue())
        return snapshotTalk(out, windows);
    return ou->player->contextMenu.isVisible() && snapshotOrders(out, windows);
}

bool chooseSlateLine(const OkvrSlateState& seen, unsigned line) {
    // The window may have moved on since the press was sent. Compare every
    // word again before anything is said or ordered.
    static OkvrSlateState now;
    ReplacedWindows windows;
    if (!line || line > seen.lineCount || !snapshotSlate(now, windows))
        return false;
    now.revision = seen.revision;
    if (memcmp(&now, &seen, sizeof(seen)))
        return false;
    if (seen.mode == OKVR_SLATE_TALK) {
        gui->dialogue->activateResponse(int(line - 1));
        return true;
    }
    const std::vector<Row> rows = orderRows();
    if (line > rows.size())
        return false;
    MyGUI::Widget* sender = rows[line - 1].sender;
    const MyGUI::IntCoord at = sender->getAbsoluteCoord();
    const int x = at.left + at.width / 2, y = at.top + at.height / 2;
    if (!sender->eventMouseButtonPressed.empty())
        sender->eventMouseButtonPressed(sender, x, y, MyGUI::MouseButton::Left);
    else if (!sender->eventMouseButtonReleased.empty())
        sender->eventMouseButtonReleased(sender, x, y, MyGUI::MouseButton::Left);
    else
        sender->eventMouseButtonClick(sender);
    return true;
}

} // namespace okvr_game
