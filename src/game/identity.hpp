// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <kenshi/util/hand.h>
#include "okvr/pack_rules.hpp"

namespace okvr_game {
// Ownership uses the complete observed identity, without overloaded virtual
// equality dispatch across the recovered class interface.
inline bool sameHandle(const hand& a, const hand& b) {
    return a.type == b.type && a.container == b.container && a.containerSerial == b.containerSerial
        && a.index == b.index && a.serial == b.serial;
}

inline OkvrObjectKey keyOf(const hand& h) {
    const OkvrObjectKey key = {unsigned(h.type), h.container, h.containerSerial, h.index, h.serial};
    return key;
}

inline hand handleOf(const OkvrObjectKey& key) {
    return hand(key.index, key.serial, itemType(key.type), key.container, key.containerSerial);
}

inline bool sameKey(const OkvrObjectKey& key, const hand& h) {
    return okvr_pack::same(key, keyOf(h));
}

// The one character the player has selected in a running game, or none.
Character* selectedCharacter();
} // namespace okvr_game
