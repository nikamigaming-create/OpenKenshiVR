// SPDX-License-Identifier: GPL-3.0-or-later
#include "game_adapter.hpp"
#include "okvr/log.hpp"

namespace okvr {
void GameAdapter::load(const std::wstring& directory) {
    attempted_ = true;
    library_ = LoadLibraryW((directory + L"\\OpenKenshiVR_Game.dll").c_str());
    if (!library_)
        return log("Game adapter unavailable: loader error %lu", GetLastError());
    const auto start = GetProcAddress(library_, "OKVR_Game_Start"),
               begin = GetProcAddress(library_, "OKVR_Game_BeginFrame"),
               end = GetProcAddress(library_, "OKVR_Game_EndFrame"),
               stop = GetProcAddress(library_, "OKVR_Game_Stop");
    if (!start || !begin || !end || !stop)
        return log("Game adapter is missing the versioned C interface");
    start_ = reinterpret_cast<OkvrGameStart>(start);
    begin_ = reinterpret_cast<OkvrGameBeginFrame>(begin);
    end_ = reinterpret_cast<OkvrGameEndFrame>(end);
    stop_ = reinterpret_cast<OkvrGameStop>(stop);
}

void GameAdapter::poll(const std::wstring& directory, const OkvrHostServices& services) {
    if (!attempted_)
        load(directory);
    if (!start_ || ready_)
        return;
    const int result = start_(&services);
    ready_ = result == 1;
    if (result < 0) {
        log("Game adapter rejected compatibility: %d", result);
        start_ = nullptr;
    }
}

void GameAdapter::beginFrame(const OkvrFrameInput& input, OkvrGameState& state) const {
    if (begin_(&input, &state) != 1)
        state.ready = 0;
}

void GameAdapter::endFrame() const {
    if (ready_)
        end_();
}

void GameAdapter::stop() {
    if (ready_)
        stop_();
    ready_ = false;
}
} // namespace okvr
