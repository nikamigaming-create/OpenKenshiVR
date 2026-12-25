// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace okvr {
// What a hand feels and hears when it handles something.
enum class Feel : unsigned {
    Nothing,
    Tap,      // A key pressed on paper, or glass tapped
    Page,     // Paper turned
    Leather,  // Something heavy pulled out or taken hold of
    Lift,     // Goods or a piece coming off their place
    Drop,     // Goods let go into a bay
    Wood,     // A piece landing on the map
    Buckled,  // Fastened to the body
    Loosened, // and undone again
    count
};
} // namespace okvr
