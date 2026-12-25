// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cfloat>
#include <vector>

namespace okvr_game {
// A weapon tag may belong to an authored prop bone beneath the wrist. Follow
// only identities from this skeleton; never inspect a TagPoint's parent layout
// or infer ownership from a name. Unknown parents and cycles fail closed.
template <class Node>
bool rigGripAttachmentOnHand(Node* owner, Node* hand, const std::vector<Node*>& bones) {
    if (!owner || !hand || bones.empty() || bones.size() > 256
        || std::find(bones.begin(), bones.end(), hand) == bones.end())
        return false;
    bool foundHand = false;
    Node* current = owner;
    for (size_t steps = 0; current && steps < bones.size(); ++steps) {
        if (std::find(bones.begin(), bones.end(), current) == bones.end())
            return false;
        if (current == hand)
            foundHand = true;
        current = current->getParent();
    }
    return !current && foundHand;
}

// Reach acceptance controls gameplay readiness, not the visible grip of an
// item that is still natively attached to the rendered hand. The caller must
// verify selected body, item identity, scene node and right-hand bone ancestry.
inline float rigGripClosure(
    bool trackedPose, float squeeze, bool nativeHandAttachment, bool supportContact) {
    if (nativeHandAttachment)
        return 1.f;
    if (!trackedPose || !(squeeze >= -FLT_MAX && squeeze <= FLT_MAX))
        return 0.f;
    return supportContact ? 1.f : std::max(0.f, std::min(1.f, squeeze));
}
} // namespace okvr_game
