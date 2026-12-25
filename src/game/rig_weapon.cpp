// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <vector>
#include <kenshi/Appearance.h>
#include <kenshi/Gear.h>
#include <kenshi/Globals.h>
#include <kenshi/KingOfRenderThread.h>
#include <kenshi/Renderer.h>
#include <ogre/OgreEntity.h>
#include <ogre/OgreSceneNode.h>
#include <ogre/OgreOldBone.h>
#include <ogre/OgreOldSkeletonInstance.h>
#include "rig_grip_policy.hpp"
#include "rig_identity.hpp"
#include "rig_math.hpp"
#include "rig_ogre_exports.hpp"
#include "rig_pose.hpp"
#include "rig_weapon.hpp"

namespace okvr_game {
namespace {
// The shipped TagPoint is an OldBone with a model-space transform. Its
// layout and container differ from the SDK: use verified virtual child
// accessors and the exported type/getters, never the SDK's tag-point list.
bool carries(const Ogre::OldNode* node, const Ogre::Entity* item, const Ogre::Entity* body) {
    return node && *reinterpret_cast<const void* const*>(node) == engine.tagPointVtable
        && engine.tagChild(node) == item && engine.tagParent(node) == body;
}

void findTagPoint(const RigBody& body, WeaponSocket& socket) {
    for (unsigned short i = 0; i < body.skeleton->getNumBones(); ++i) {
        Ogre::OldBone* bone = body.skeleton->getBone(i);
        for (unsigned short j = 0; j < bone->numChildren(); ++j) {
            Ogre::OldNode* child = bone->getChild(j);
            if (!carries(child, socket.item.entity, body.entity))
                continue;
            // This is the owner observed through the verified skeleton
            // child enumeration. Do not call an additional SDK virtual
            // parent accessor on the differently laid-out TagPoint.
            socket.tag = child;
            socket.owner = bone;
            return;
        }
    }
}
} // namespace

bool WeaponSocket::inRightHand(const RigBody& body) const {
    const unsigned short count = body.skeleton->getNumBones();
    if (!verified() || count > 256)
        return false;
    std::vector<Ogre::OldNode*> bones(count);
    for (unsigned short i = 0; i < count; ++i)
        bones[i] = body.skeleton->getBone(i);
    return rigGripAttachmentOnHand<Ogre::OldNode>(owner, body.arms[1].hand, bones);
}

WeaponSocket findWeaponSocket(const EquippedItems& equipped, Weapon& weapon, const RigBody& body) {
    WeaponSocket socket;
    const EquippedItem* item = equipped.find(keyOf(weapon.getHandle()));
    if (!item)
        return socket;
    socket.registered = true;
    socket.item = *item;
    socket.separateNode = item->node && item->node != body.appearance->getSceneNode();
    if (!item->entity)
        return socket;
    socket.nodeMatches = item->node && item->entity->getParentNode() == item->node;
    findTagPoint(body, socket);
    return socket;
}

Ogre::Matrix4 HeldWeapon::follow(Weapon& weapon, const WeaponSocket& socket, const RigBody& body) {
    // The authored tag point already includes the bone and item grip
    // offsets. Publish it after the tracked skeleton; a freshly created
    // item's scene node can still contain a temporary placement pose.
    const Ogre::Matrix4 desired = body.world * socket.tag->_getFullTransform();
    Ogre::Vector3 position, scale;
    Ogre::Quaternion rotation;
    desired.decomposition(position, scale, rotation);
    Ogre::SceneNode* node = socket.item.node;
    node_ = node;
    item_ = keyOf(weapon.getHandle());
    position_ = node->getPosition();
    scale_ = node->getScale();
    orientation_ = node->getOrientation();
    Ogre::Node* parent = node->getParent();
    node->setPosition(parent ? parent->convertWorldToLocalPosition(position) : position);
    node->setOrientation(parent ? parent->convertWorldToLocalOrientation(rotation) : rotation);
    // The scene's bulk transform/culling update may already have run.
    // Publish this moved rigid object's matrix and bounds explicitly.
    const Ogre::Matrix4 published = node->_getFullTransformUpdated();
    socket.item.entity->getWorldAabbUpdated();
    return published;
}

void HeldWeapon::restore() {
    if (!node_)
        return;
    // The game may have destroyed the item, and its node, since follow().
    const EquippedItems equipped;
    const EquippedItem* item = equipped.find(item_);
    if (item && item->node == node_) {
        node_->setPosition(position_);
        node_->setOrientation(orientation_);
        node_->setScale(scale_);
    }
    node_ = 0;
}

// The rigid item retains its native scale/inheritance. Publish its
// actual matrix to gameplay instead of assuming the socket matrix
// describes the geometry that was just submitted for rendering.
void publishWeapon(
    const Ogre::Entity& weapon, const Ogre::Matrix4& transform, OkvrGameState& output) {
    const Ogre::Vector3 sceneOrigin = au->render->getSceneRelativeOrigin();
    Ogre::Vector3 position, scale;
    Ogre::Quaternion rotation;
    transform.decomposition(position, scale, rotation);
    store(output.heldWeaponWorld, position + sceneOrigin, rotation);
    const Ogre::Aabb bounds = weapon.getLocalAabb();
    Ogre::Vector3 start, end;
    weaponSegment(transform, bounds.mCenter, bounds.mHalfSize, start, end);
    store(output.meleeStart, start + sceneOrigin);
    store(output.meleeEnd, end + sceneOrigin);
    output.meleeShapeValid = 1;
    output.heldWeaponReady = 1;
}
} // namespace okvr_game
