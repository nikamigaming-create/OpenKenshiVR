// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <ogre/OgreQuaternion.h>
#include <ogre/OgreVector3.h>
#include "okvr/game_bridge.h"
#include "tracking_space.hpp"

namespace okvr_game {
inline void store(float (&out)[3], const Ogre::Vector3& v) {
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
}

inline void store(OkvrPose& out, const Ogre::Vector3& p, const Ogre::Quaternion& q) {
    store(out.position, p);
    out.orientation[0] = q.x;
    out.orientation[1] = q.y;
    out.orientation[2] = q.z;
    out.orientation[3] = q.w;
}

// Where the rig puts the player's room this frame. It is published as
// OkvrGameState::trackingOrigin; TrackingSpace reads the published pose back.
struct RigSpace {
    Ogre::Vector3 origin;
    Ogre::Quaternion heading;
    float units; // Game units per metre

    Ogre::Vector3 toWorld(const Ogre::Vector3& local) const {
        return origin + heading * (local * units);
    }

    Ogre::Vector3 toLocal(const Ogre::Vector3& world) const {
        return directionToLocal(world - origin);
    }

    Ogre::Vector3 directionToLocal(const Ogre::Vector3& world) const {
        return heading.Inverse() * world / units;
    }

    Ogre::Quaternion toLocal(const Ogre::Quaternion& world) const {
        return heading.Inverse() * world;
    }
};
} // namespace okvr_game
