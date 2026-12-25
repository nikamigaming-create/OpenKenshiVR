// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cctype>
#include <cstring>
#include <string>
#include <kenshi/Appearance.h>
#include <kenshi/Character.h>
#include <kenshi/GameData.h>
#include <kenshi/GameWorld.h>
#include <kenshi/Globals.h>
#include <kenshi/SaveManager.h>
#include <kenshi/gui/CharacterEditWindow.h>
#include <kenshi/gui/ForgottenGUI.h>
#include <mygui/MyGUI_InputManager.h>
#include "test_fixture.hpp"
#include "hook.hpp"

namespace okvr_game {
namespace {
const unsigned SETTLED_TICKS = 120;
const char SAVE_PREFIX[] = "okvr-test-";

// Runs out once, a fixed time after it was first asked.
class Delay {
    ULONGLONG end_;

public:
    Delay() : end_(0) {}

    bool over(unsigned milliseconds) {
        if (!end_)
            end_ = GetTickCount64() + milliseconds;
        return GetTickCount64() >= end_;
    }
};

char saveName[128] = {};
char startName[128] = {};
unsigned ticks = 0;
bool loadAttempted = false, editorConfirmed = false, saved = false;
Delay loadDelay, editorDelay, saveDelay;
void (*editorUpdateOriginal)(CharacterEditWindow*) = 0;

template <size_t N>
void readName(const char* variable, char (&name)[N]) {
    if (GetEnvironmentVariableA(variable, name, N) >= N)
        name[0] = 0;
}

bool isTestSaveName(const char* name) {
    if (strncmp(name, SAVE_PREFIX, sizeof(SAVE_PREFIX) - 1) != 0)
        return false;
    for (; *name; ++name)
        if (!__isascii(*name) || !(isalnum(*name) || *name == '-' || *name == '_'))
            return false;
    return true;
}

GameData* findStart() {
    lektor<GameData*> starts;
    ou->gamedata.getDataOfType(starts, NEW_GAME_STARTOFF);
    GameData* selected = 0;
    for (unsigned i = 0; i < starts.size(); ++i) {
        if (!starts[i])
            continue;
        noteFormat("Disposable fixture start: name=%s id=%s", starts[i]->name.c_str(),
            starts[i]->stringID.c_str());
        if (starts[i]->name == startName)
            selected = starts[i];
    }
    return selected;
}

void startNewGame(SaveManager* manager) {
    if (GameData* start = findStart()) {
        note("Starting explicitly requested disposable vanilla fixture");
        manager->newGame(start->stringID);
    } else
        note("Requested native game start was not found; no fixture created");
}

void loadSave(SaveManager* manager) {
    if (manager->saveExists(manager->getSavePath(), saveName)) {
        note("Loading explicitly requested disposable test save");
        manager->load(std::string(saveName));
    } else
        note("Disposable test save was not found; load request skipped");
}

// Character creation precedes ForgottenGUI. Use the editor's own update
// callback and a loaded native appearance, not the in-game GUI singleton.
void editorUpdateHook(CharacterEditWindow* self) {
    editorUpdateOriginal(self);
    if (!startName[0] || !loadAttempted || editorConfirmed || !self->character)
        return;
    AppearanceBase* appearance = self->character->getAppearance();
    if (!appearance || appearance->failedToLoad() || !appearance->getBody()
        || !editorDelay.over(5000))
        return;
    editorConfirmed = true;
    note("Accepting default character for disposable fixture");
    self->confirmButton(0);
}
} // namespace

bool initializeTestFixture() {
    readName("OKVR_TEST_START", startName);
    readName("OKVR_TEST_SAVE", saveName);
    if (!isTestSaveName(saveName))
        saveName[0] = 0;
    return hookOnce(KenshiLib::GetRealAddress(&CharacterEditWindow::update), editorUpdateHook,
        &editorUpdateOriginal);
}

// Invoke the game's normal load request on its UI thread; this neither
// generates OS input nor modifies a source save.
void stepTestFixtureLoad() {
    if (ticks < SETTLED_TICKS)
        ++ticks;
    if (!(saveName[0] || startName[0]) || loadAttempted || ticks < SETTLED_TICKS
        || !MyGUI::InputManager::getInstancePtr() || (gui && gui->isLoading())
        || !loadDelay.over(3000))
        return;
    SaveManager* manager = SaveManager::getSingleton();
    if (!manager)
        return;
    loadAttempted = true;
    if (startName[0] && ou)
        startNewGame(manager);
    else
        loadSave(manager);
}

void stepTestFixtureSave(bool characterReady) {
    if (!startName[0] || !saveName[0] || !loadAttempted || saved || !characterReady || !gui
        || gui->isLoading() || gui->isCharacterEditorMode() || !saveDelay.over(10000))
        return;
    SaveManager* manager = SaveManager::getSingleton();
    if (!manager)
        return;
    saved = true;
    if (!manager->saveExists(manager->getSavePath(), saveName)) {
        manager->save(saveName, false);
        note("Saving new disposable fixture; existing saves cannot be overwritten");
    }
}
} // namespace okvr_game
