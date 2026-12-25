// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
#include "lock.hpp"

namespace Ogre {
class Entity;
class SceneNode;
} // namespace Ogre

namespace okvr_game {
struct EquippedItem {
    Ogre::Entity* entity;
    Ogre::SceneNode* node;

    EquippedItem() : entity(0), node(0) {}

    EquippedItem(Ogre::Entity* e, Ogre::SceneNode* n) : entity(e), node(n) {}
};

// Watches the game attach and detach equipped items, on any of its threads.
bool watchEquippedItems();
void stopWatchingEquippedItems();

// While one of these exists no equipped item can be destroyed, so what it
// finds may be used safely.
class EquippedItems {
public:
    EquippedItems();
    // Null when the item is not equipped.
    const EquippedItem* find(const OkvrObjectKey& item) const;

private:
    SharedLock lock_;
};
} // namespace okvr_game
