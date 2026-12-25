// SPDX-License-Identifier: GPL-3.0-or-later
// These are in-process game UI events driven by XR, never OS input injection.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <kenshi/Globals.h>
#include <kenshi/Character.h>
#include <kenshi/GameWorld.h>
#include <kenshi/PlayerInterface.h>
#include <kenshi/gui/ForgottenGUI.h>
#include <kenshi/gui/TitleScreen.h>
#include <mygui/MyGUI_Gui.h>
#include <mygui/MyGUI_InputManager.h>
#include "ui.hpp"
#include "context_menu.hpp"
#include "gameplay.hpp"
#include "hook.hpp"
#include "identity.hpp"
#include "lock.hpp"
#include "squad.hpp"
#include "test_fixture.hpp"
#include "ui_commands.hpp"
#include "ui_input.hpp"
#include "ui_pointer.hpp"
#include "ui_status.hpp"
#include "ui_surfaces.hpp"

namespace okvr_game {
namespace {
enum {
    INPUT_LIFETIME_MS = 200,
    // A loading hitch must not snatch an order list from the player's hands.
    ORDER_LIST_LIFETIME_MS = 3000
};

struct ContextRequest {
    OkvrObjectKey target;
    uint32_t width, height;
};

// Hands packets from the render thread to the UI thread.
class UiQueue {
public:
    enum { CAPACITY = 32 };

    struct Packet {
        OkvrFrameInput input;
        ULONGLONG submitted;
    };

    struct Work {
        Packet packets[CAPACITY];
        unsigned count;
        bool enabled, cancelled, contextRequested;
        ContextRequest context;
    };

private:
    SRWLOCK lock_;
    Work waiting_;

public:
    UiQueue() {
        InitializeSRWLock(&lock_);
        waiting_.count = 0;
        waiting_.enabled = waiting_.cancelled = waiting_.contextRequested = false;
    }

    void start() {
        ExclusiveLock lock(lock_);
        waiting_.enabled = true;
        waiting_.cancelled = true;
        waiting_.count = 0;
    }

    void stop() {
        ExclusiveLock lock(lock_);
        waiting_.enabled = false;
        waiting_.cancelled = true;
        waiting_.count = 0;
        waiting_.contextRequested = false;
    }

    void add(const OkvrFrameInput& input) {
        ExclusiveLock lock(lock_);
        if (!waiting_.enabled)
            return;
        if (waiting_.count == CAPACITY) {
            waiting_.count = 0;
            waiting_.cancelled = true;
        }
        Packet& packet = waiting_.packets[waiting_.count++];
        packet.input = input;
        packet.submitted = GetTickCount64();
    }

    void requestContext(const ContextRequest& request) {
        ExclusiveLock lock(lock_);
        if (!waiting_.enabled)
            return;
        waiting_.context = request;
        waiting_.contextRequested = true;
    }

    void take(Work& work) {
        ExclusiveLock lock(lock_);
        for (unsigned i = 0; i < waiting_.count; ++i)
            work.packets[i] = waiting_.packets[i];
        work.count = waiting_.count;
        work.enabled = waiting_.enabled;
        work.cancelled = waiting_.cancelled;
        work.contextRequested = waiting_.contextRequested;
        work.context = waiting_.context;
        waiting_.count = 0;
        waiting_.cancelled = waiting_.contextRequested = false;
    }
};

UiQueue uiQueue;
bool titleScreenShown = false;
uint64_t pointerTarget = 0;
ULONGLONG lastFreshInput = 0;
void (*updateOriginal)(MyGUI::Gui*, float) = 0;
void (*titleShowOriginal)(TitleScreen*, bool) = 0;

void cancelInput() {
    releasePointer();
    requestGameplayCancel(true);
    resetUiShortcuts();
}

void openRequestedContext(const ContextRequest& request) {
    if (!gui || gui->isLoading() || !ou || !ou->player
        || !uiViewValid(request.width, request.height))
        return;
    RootObject* target = handleOf(request.target).getRootObject();
    if (!target || !target->isValid() || !MyGUI::InputManager::getInstancePtr())
        return;
    releasePointer();
    hoverPointer(int(request.width / 2), int(request.height / 2));
    openContextMenu(target);
}

void applyPackets(const UiQueue::Work& work, OkvrGameState& ui, Character* character) {
    const ULONGLONG now = GetTickCount64();
    for (unsigned i = 0; i < work.count; ++i) {
        const UiQueue::Packet& packet = work.packets[i];
        if (now - packet.submitted > INPUT_LIFETIME_MS) {
            cancelInput();
            continue;
        }
        lastFreshInput = packet.submitted;
        pointerTarget = packet.input.uiInteractionActive ? packet.input.uiTargetId : 0;
        if (applyUiPacket(packet.input, ui, character))
            requestGameplayCancel(true);
        else
            submitGameplay(packet.input, ui);
    }
    if (now - lastFreshInput > INPUT_LIFETIME_MS)
        cancelInput();
    if (now - lastFreshInput > ORDER_LIST_LIFETIME_MS)
        closeContextMenu();
}

// The native UI owner exists at the title screen, before ForgottenGUI.
// Consume queued events after its normal update, outside GPU traversal.
void updateHook(MyGUI::Gui* self, float seconds) {
    updateOriginal(self, seconds);
    // frameEvent also runs inside font/layout construction. Do not inspect or
    // inject into partially constructed GUI objects during those callbacks.
    if (!titleScreenShown)
        return;
    UiQueue::Work work;
    uiQueue.take(work);
    if (work.cancelled) {
        cancelInput();
        closeContextMenu();
    }
    if (!work.enabled) {
        closeContextMenu();
        restoreUiSurfaces();
        return;
    }
    if (gui && gui->isLoading())
        closeContextMenu();
    stepTestFixtureLoad();
    if (work.contextRequested && !work.cancelled)
        openRequestedContext(work.context);

    OkvrGameState ui = {};
    ui.loading = gui && gui->isLoading();
    succeedTheDead(ui.loading != 0);
    Character* character = selectedCharacter();
    stepTestFixtureSave(character != 0);
    applyPackets(work, ui, character);
    // Refresh read-only visibility even when there are no input packets.
    readNativeUi(ui, true);
    publishUiStatus(ui, character, pointerTarget);
}

void titleShowHook(TitleScreen* self, bool on) {
    titleShowOriginal(self, on);
    if (on) {
        titleScreenShown = true;
        note("Title screen initialization completed; native UI consumer enabled");
    }
}
} // namespace

bool initializeUi() {
    if (!hookOnce(
            KenshiLib::GetRealAddress(&TitleScreen::_NV_show), titleShowHook, &titleShowOriginal)
        || !initializeTestFixture() || !initializeContextMenu()
        || !hookExport(GetModuleHandleW(L"MyGUIEngine_x64.dll"), "?frameEvent@Gui@MyGUI@@QEAAXM@Z",
            updateHook, &updateOriginal))
        return false;
    uiQueue.start();
    return true;
}

void submitUi(const OkvrFrameInput& input) {
    uiQueue.add(input);
}

void requestWorldContext(const OkvrObjectKey& target, uint32_t width, uint32_t height) {
    const ContextRequest request = {target, width, height};
    uiQueue.requestContext(request);
}

void stopUi() {
    requestGameplayCancel();
    uiQueue.stop();
}
} // namespace okvr_game
