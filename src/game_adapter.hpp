// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
#include <windows.h>
#include <string>

namespace okvr {
// OpenKenshiVR_Game.dll, built with the game's own compiler and reached
// through the C interface in game_bridge.h alone.
class GameAdapter {
public:
    // Loads the adapter once, then asks it to start until the game's objects
    // exist or it rejects this version of the game.
    void poll(const std::wstring& directory, const OkvrHostServices& services);

    bool ready() const { return ready_; }

    // Fills in the state, which is not ready if the adapter declines.
    void beginFrame(const OkvrFrameInput& input, OkvrGameState& state) const;
    void endFrame() const;
    void stop();

private:
    void load(const std::wstring& directory);

    HMODULE library_{};
    OkvrGameStart start_{};
    OkvrGameBeginFrame begin_{};
    OkvrGameEndFrame end_{};
    OkvrGameStop stop_{};
    bool attempted_ = false, ready_ = false;
};
} // namespace okvr
