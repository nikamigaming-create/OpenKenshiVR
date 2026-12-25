// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <ogre/OgreMatrix4.h>
#include <ogre/OgreQuaternion.h>
#include <ogre/OgreVector3.h>
#include "rig_body.hpp"
#include "rig_equipment.hpp"

class Weapon;

namespace Ogre {
class OldNode;
}

namespace okvr_game {
// How the game itself has attached the current weapon to the body.
struct WeaponSocket {
    EquippedItem item;
    bool registered;    // The game reported this weapon as equipped
    bool nodeMatches;   // Its entity still hangs on the reported scene node
    bool separateNode;  // That node is not the body's own
    Ogre::OldNode* tag; // The tag point that carries it, and that point's bone
    Ogre::OldBone* owner;

    WeaponSocket() : registered(false), nodeMatches(false), separateNode(false), tag(0), owner(0) {}

    bool verified() const { return tag && nodeMatches && separateNode; }

    // On the right hand, or on a prop bone below it.
    bool inRightHand(const RigBody& body) const;
};

WeaponSocket findWeaponSocket(const EquippedItems& equipped, Weapon& weapon, const RigBody& body);

// Moves the weapon's scene node to its socket on the posed skeleton.
class HeldWeapon {
public:
    HeldWeapon() : node_(0) {}

    // Returns the world transform that the weapon is now drawn with.
    Ogre::Matrix4 follow(Weapon& weapon, const WeaponSocket& socket, const RigBody& body);
    void restore();

private:
    Ogre::SceneNode* node_;
    OkvrObjectKey item_;
    Ogre::Vector3 position_, scale_;
    Ogre::Quaternion orientation_;
};

void publishWeapon(
    const Ogre::Entity& weapon, const Ogre::Matrix4& transform, OkvrGameState& output);
} // namespace okvr_game
