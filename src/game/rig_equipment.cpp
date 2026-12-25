// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <map>
#include <kenshi/Gear.h>
#include "hook.hpp"
#include "rig_equipment.hpp"
#include "host.hpp"
#include "rig_identity.hpp"

namespace okvr_game {
namespace {
typedef std::map<OkvrObjectKey, EquippedItem, ObjectKeyLess> Registry;

AtomicFlag watching;
SRWLOCK registryLock = SRWLOCK_INIT;
Registry registry;

void (*itemCreatedOriginal)(Item*, Ogre::Entity*, Ogre::SceneNode*) = 0;
void (*bowCreatedOriginal)(Crossbow*, Ogre::Entity*, Ogre::SceneNode*) = 0;
void (*itemDestroyedOriginal)(Item*) = 0;
void (*bowDestroyedOriginal)(Crossbow*) = 0;

void remember(Item* item, Ogre::Entity* entity, Ogre::SceneNode* node) {
    if (!watching.get())
        return;
    try {
        const ExclusiveLock lock(registryLock);
        registry[keyOf(item->getHandle())] = EquippedItem(entity, node);
    } catch (...) {
        noteFormat("Cannot retain equipped attachment");
    }
}

void forget(Item* item) {
    const ExclusiveLock lock(registryLock);
    registry.erase(keyOf(item->getHandle()));
}

void itemCreated(Item* item, Ogre::Entity* entity, Ogre::SceneNode* node) {
    itemCreatedOriginal(item, entity, node);
    remember(item, entity, node);
}

void bowCreated(Crossbow* item, Ogre::Entity* entity, Ogre::SceneNode* node) {
    bowCreatedOriginal(item, entity, node);
    remember(item, entity, node);
}

void itemDestroyed(Item* item) {
    forget(item);
    itemDestroyedOriginal(item);
}

void bowDestroyed(Crossbow* item) {
    forget(item);
    bowDestroyedOriginal(item);
}
} // namespace

bool watchEquippedItems() {
    if (!hookOnce(KenshiLib::GetRealAddress(&Item::_NV_createItemEntityCallback_Equipping),
            itemCreated, &itemCreatedOriginal)
        || !hookOnce(KenshiLib::GetRealAddress(&Item::_NV_destroyItemEntityCallback_Equipping),
            itemDestroyed, &itemDestroyedOriginal)
        || !hookOnce(KenshiLib::GetRealAddress(&Crossbow::_NV_createItemEntityCallback_Equipping),
            bowCreated, &bowCreatedOriginal)
        || !hookOnce(KenshiLib::GetRealAddress(&Crossbow::_NV_destroyItemEntityCallback_Equipping),
            bowDestroyed, &bowDestroyedOriginal))
        return false;
    watching.set(true);
    return true;
}

void stopWatchingEquippedItems() {
    watching.set(false);
    const ExclusiveLock lock(registryLock);
    registry.clear();
}

EquippedItems::EquippedItems() : lock_(registryLock) {}

const EquippedItem* EquippedItems::find(const OkvrObjectKey& item) const {
    const Registry::const_iterator found = registry.find(item);
    return found == registry.end() ? 0 : &found->second;
}
} // namespace okvr_game
