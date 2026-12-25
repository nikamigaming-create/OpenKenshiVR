// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <string>
#include <kenshi/CharacterHuman.h>
#include <kenshi/Gear.h>
#include <kenshi/Inventory.h>
#include "drawn_weapon.hpp"
#include "hook.hpp"
#include "identity.hpp"
#include "lock.hpp"

namespace okvr_game {
namespace {
SRWLOCK holdLock = SRWLOCK_INIT;

// Handles only, so nothing is kept alive or dereferenced.
struct WeaponHold {
    bool held, reported;
    OkvrObjectKey owner, item;

    bool covers(Character* self, Item* weapon) const {
        return held && self && weapon && sameKey(owner, self->getHandle())
            && sameKey(item, weapon->getHandle());
    }
} hold = {};

__declspec(thread) bool equipmentTransition = false;
void (*sheatheOriginal)(CharacterHuman*) = 0;
void (*unequipOriginal)(CharacterHuman*, const std::string&, Item*) = 0;

void holdWeapon(Character* self, Item* weapon) {
    ExclusiveLock lock(holdLock);
    hold.held = true;
    hold.reported = false;
    hold.owner = keyOf(self->getHandle());
    hold.item = keyOf(weapon->getHandle());
}

bool holds(Character* self, Item* weapon) {
    SharedLock lock(holdLock);
    return hold.covers(self, weapon);
}

bool firstSuppression() {
    ExclusiveLock lock(holdLock);
    const bool first = !hold.reported;
    hold.reported = true;
    return first;
}

// The native inventory's loose-item list excludes equipped slots.
// Validate membership in the owning equipment section instead. The handle a
// weapon keeps of its owner is no proof: recruits get a new one on joining.
bool ownsEquipped(Inventory* inventory, Item* weapon) {
    if (!inventory || !weapon || !weapon->isEquipped)
        return false;
    InventorySection* section = inventory->getSection(weapon->inventorySection);
    return section && section->getInventory() == inventory && section->hasItem(weapon);
}

Weapon* equippedWeapon(Inventory* inventory) {
    Weapon* preferred = inventory->getPrimaryWeapon();
    if (!preferred)
        preferred = inventory->getSecondaryWeapon();
    if (ownsEquipped(inventory, preferred))
        return preferred;
    lektor<Item*> equipped;
    inventory->getEquippedWeapons(equipped);
    for (unsigned i = 0; i < equipped.size(); ++i)
        if (ownsEquipped(inventory, equipped[i]))
            if (Weapon* weapon = equipped[i]->isWeapon())
                return weapon;
    return 0;
}

void drawWeapon(Character* self, Weapon* weapon) {
    noteFormat("VR draw candidate: %s section=%s", weapon->getName().c_str(),
        weapon->inventorySection.c_str());
    const bool accepted = self->drawWeapon(weapon, weapon->inventorySection);
    if (accepted && self->getCurrentWeapon() == weapon)
        holdWeapon(self, weapon);
    note(accepted ? "VR weapon command: native draw accepted"
                  : "VR weapon command: native draw declined");
}

// Native idle AI otherwise puts a deliberately drawn VR weapon away in the
// same simulation update. Equipment removal and an explicit sheathe bypass
// this; so does lost tracking or focus. A render hitch stops combat input,
// but must not act as a sheathe button.
void sheatheHook(CharacterHuman* self) {
    Weapon* weapon = self ? self->getCurrentWeapon() : 0;
    if (equipmentTransition || !holds(self, weapon) || self->isDead() || self->isUnconcious()
        || !ownsEquipped(self->getInventory(), weapon)) {
        sheatheOriginal(self);
        return;
    }
    if (firstSuppression())
        note("VR weapon hold: native idle sheathe suppressed");
}

void unequipHook(CharacterHuman* self, const std::string& section, Item* weapon) {
    {
        ExclusiveLock lock(holdLock);
        if (hold.covers(self, weapon))
            hold.held = false;
    }

    struct Transition {
        bool previous;

        Transition() : previous(equipmentTransition) { equipmentTransition = true; }

        ~Transition() { equipmentTransition = previous; }
    } transition;

    unequipOriginal(self, section, weapon);
}
} // namespace

bool initializeDrawnWeapon() {
    return hookOnce(KenshiLib::GetRealAddress(&CharacterHuman::_NV_sheatheWeapon), sheatheHook,
               &sheatheOriginal)
        && hookOnce(KenshiLib::GetRealAddress(&CharacterHuman::_NV_unequipItem), unequipHook,
            &unequipOriginal);
}

void toggleWeapon(Character* self) {
    if (self->getCurrentWeapon()) {
        releaseWeaponHold();
        self->sheatheWeapon();
        note("VR weapon command: native sheathe");
        return;
    }
    Inventory* inventory = self->getInventory();
    if (!inventory)
        return;
    if (Weapon* weapon = equippedWeapon(inventory))
        drawWeapon(self, weapon);
    else
        note("VR weapon command: no equipped weapon available");
}

void releaseWeaponHold() {
    ExclusiveLock lock(holdLock);
    hold.held = false;
    hold.reported = false;
}

void releaseWeaponHoldUnless(const OkvrObjectKey& character) {
    ExclusiveLock lock(holdLock);
    if (hold.held && !okvr_pack::same(hold.owner, character))
        hold.held = false;
}
} // namespace okvr_game
