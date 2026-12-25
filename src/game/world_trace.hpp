// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
class physHit;

namespace Ogre {
class Vector3;
}

// Queries of the game's physics world. They respect its queue guard: a query
// made while its mutation queues are busy finds nothing.
namespace okvr_game {
bool traceRay(const Ogre::Vector3& start, const Ogre::Vector3& motion, physHit& hit);
bool traceSphere(
    const Ogre::Vector3& start, const Ogre::Vector3& motion, float radius, physHit& hit);
} // namespace okvr_game
