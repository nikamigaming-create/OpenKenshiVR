// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Disposable runs only. OKVR_TEST_SAVE names a save to load; OKVR_TEST_START
// names a native game start to begin instead, and to keep under that save
// name. Normal gameplay and existing saves never enter here. UI thread.
namespace okvr_game {
bool initializeTestFixture();
void stepTestFixtureLoad();
void stepTestFixtureSave(bool characterReady);
} // namespace okvr_game
