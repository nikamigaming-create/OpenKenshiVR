// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#pragma warning(disable : 4099) // KenshiLib declares NxShape as both class and struct.
#include <kenshi/CharMovement.h>
#include <kenshi/util/UtilityT.h>
#include "world_trace.hpp"

namespace okvr_game {
namespace {
const unsigned EVERYTHING = 0xffffffffu;
}

bool traceRay(const Ogre::Vector3& start, const Ogre::Vector3& motion, physHit& hit) {
    UtilityT::trace(hit, start, motion, EVERYTHING);
    return hit.hit && !hit.traceWasAborted();
}

bool traceSphere(
    const Ogre::Vector3& start, const Ogre::Vector3& motion, float radius, physHit& hit) {
    UtilityT::sphereTrace(hit, start, motion, radius, EVERYTHING, false);
    return hit.hit && !hit.traceWasAborted();
}
} // namespace okvr_game
