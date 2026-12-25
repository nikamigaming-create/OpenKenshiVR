// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include "identity.hpp"

namespace okvr_game {
struct ObjectKeyLess {
    bool operator()(const OkvrObjectKey& a, const OkvrObjectKey& b) const {
        if (a.type != b.type)
            return a.type < b.type;
        if (a.container != b.container)
            return a.container < b.container;
        if (a.containerSerial != b.containerSerial)
            return a.containerSerial < b.containerSerial;
        if (a.index != b.index)
            return a.index < b.index;
        return a.serial < b.serial;
    }
};

// One character wearing one body. The body is an address, never dereferenced.
struct BodyIdentity {
    OkvrObjectKey character;
    uintptr_t body;

    bool operator<(const BodyIdentity& other) const {
        const ObjectKeyLess less;
        if (less(character, other.character))
            return true;
        return !less(other.character, character) && body < other.body;
    }
};
} // namespace okvr_game
