// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <set>
#include <string>

namespace okvr_game {
enum InventoryAnswer {
    INVENTORY_KNOWN,     // Reported before, or beyond the limit
    INVENTORY_NEW,       // Report it now
    INVENTORY_LIMIT_HIT, // The first refusal; worth one line in the log
};

// Remembers what a diagnostic has already reported, and keeps the session
// bounded however many bodies the player visits. Keys are identities only.
template <class Key>
class BoundedInventory {
public:
    explicit BoundedInventory(size_t limit) : limit_(limit), refused_(false) {}

    InventoryAnswer add(const Key& key) {
        if (known_.count(key))
            return INVENTORY_KNOWN;
        if (known_.size() < limit_) {
            known_.insert(key);
            return INVENTORY_NEW;
        }
        if (refused_)
            return INVENTORY_KNOWN;
        refused_ = true;
        return INVENTORY_LIMIT_HIT;
    }

    void clear() {
        known_.clear();
        refused_ = false;
    }

private:
    size_t limit_;
    bool refused_;
    std::set<Key> known_;
};

// Copies a native name for the log without quotes or control characters.
// Returns true when it had to be cut short.
inline bool copyLogName(char (&out)[96], const std::string& name) {
    const size_t count = std::min(name.size(), sizeof(out) - 1);
    for (size_t i = 0; i < count; ++i) {
        const unsigned char value = static_cast<unsigned char>(name[i]);
        const bool unprintable = value < 32 || value == 127 || value == '"' || value == '\\';
        out[i] = unprintable ? '?' : static_cast<char>(value);
    }
    out[count] = 0;
    return name.size() > count;
}
} // namespace okvr_game
