// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace okvr_game {
// Hide the actual head and its descendants. Torso, pelvis and blended shoulder
// skin stay connected; first-person visibility never changes the shadow mesh.
template <class Node>
bool eyeBoneVisible(Node* candidate, Node* head, unsigned boneCount) {
    if (!candidate || !head)
        return false;
    for (unsigned depth = 0; candidate && depth < boneCount;
        ++depth, candidate = candidate->getParent())
        if (candidate == head)
            return false;
    return candidate == 0; // Reject a cyclic or unsupported hierarchy.
}

inline bool eyeSkinCornerVisible(float visible, float total) {
    return total > 0 && visible >= total * .9999f;
}
} // namespace okvr_game
