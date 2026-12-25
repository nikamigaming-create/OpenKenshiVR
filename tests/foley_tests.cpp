// SPDX-License-Identifier: GPL-3.0-or-later
#include "foley.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace okvr;

namespace {
void require(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}

float energy(const std::vector<float>& sound, size_t from, size_t to) {
    float sum = 0;
    for (size_t i = from; i < std::min(to, sound.size()); ++i)
        sum += sound[i] * sound[i];
    return sum;
}

// How often the wave crosses zero, as a pitch.
float brightness(const std::vector<float>& sound) {
    size_t crossings = 0;
    for (size_t i = 1; i < sound.size(); ++i)
        crossings += (sound[i] < 0) != (sound[i - 1] < 0);
    return crossings * .5f * foleyRate / sound.size();
}
} // namespace

int main() {
    try {
        require(foleySound(Feel::Nothing).empty(), "Nothing makes a sound");
        for (unsigned i = 1; i < unsigned(Feel::count); ++i) {
            const auto sound = foleySound(Feel(i));
            require(sound.size() > foleyRate / 20 && sound.size() < foleyRate / 2,
                "A sound has the wrong length");
            const auto [low, high] = std::minmax_element(sound.begin(), sound.end());
            require(
                std::all_of(sound.begin(), sound.end(), [](float s) { return std::isfinite(s); })
                    && *high <= .9f && *low >= -.9f && std::max(*high, -*low) > .2f,
                "A sound clips or cannot be heard");
            require(std::abs(sound.back()) < .001f, "A sound ends in a click");
            const size_t half = sound.size() / 2;
            require(energy(sound, 0, half) > energy(sound, half, sound.size()),
                "A sound does not die away");
        }
        require(brightness(foleySound(Feel::Drop)) < brightness(foleySound(Feel::Page)),
            "Goods must land with a thud, and paper must rustle");
        Foley silent(0);
        silent.play(Feel::Drop, 1);
        std::cout << "Sounds of handled gear passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
