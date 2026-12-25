// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>

namespace okvr {
struct EyeSize {
    unsigned width{}, height{};
};

// Scale the runtime's wish by a linear factor, then keep its shape while
// staying under a pixel budget and the runtime's limits. Sizes are multiples
// of eight because the game's bloom chain halves its targets.
inline EyeSize chooseEyeSize(EyeSize wish, EyeSize limit, float scale, float megapixels) {
    if (!wish.width || !wish.height || !(scale > 0) || !(megapixels > 0))
        return {};
    double factor = std::clamp(double(scale), .25, 2.);
    const double pixels = double(wish.width) * wish.height * factor * factor;
    if (pixels > megapixels * 1e6)
        factor *= std::sqrt(megapixels * 1e6 / pixels);
    if (limit.width)
        factor = std::min(factor, double(limit.width) / wish.width);
    if (limit.height)
        factor = std::min(factor, double(limit.height) / wish.height);
    const auto fit = [&](unsigned value) {
        return std::max(640u, unsigned(value * factor + 1e-6) & ~7u);
    };
    return {fit(wish.width), fit(wish.height)};
}
} // namespace okvr
