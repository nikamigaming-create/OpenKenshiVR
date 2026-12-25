// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/background.hpp"
#include "okvr/feel.hpp"
#include <memory>
#include <vector>

namespace okvr {
constexpr unsigned foleyRate = 48000;

// The sound of handling VR gear, struck and rubbed out of noise and a few
// resonances, so nothing recorded is shipped. Between -1 and 1.
std::vector<float> foleySound(Feel feel);

// Plays them beside the game's own sound. Without an audio device, or at no
// volume, it stays silent.
class Foley {
public:
    explicit Foley(float volume);
    ~Foley();
    void play(Feel feel, unsigned hand);

private:
    struct Player;
    Background<std::unique_ptr<Player>> opening_;
    std::unique_ptr<Player> player_;
};
} // namespace okvr
