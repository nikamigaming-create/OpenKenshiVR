// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <float.h>
#include <ogre/OgreVector3.h>
#include <ogre/OgreQuaternion.h>
#include "okvr/game_bridge.h"

namespace okvr_game {
inline Ogre::Vector3 toVector(const float* p) {
    return Ogre::Vector3(p[0], p[1], p[2]);
}

inline Ogre::Quaternion toRotation(const float* q) {
    Ogre::Quaternion rotation(q[3], q[0], q[1], q[2]);
    rotation.normalise();
    return rotation;
}

inline bool isFinite(const Ogre::Vector3& v) {
    return _finite(v.x) && _finite(v.y) && _finite(v.z);
}

// Where the player's room stands in the game world. Tracked poses are metres
// inside the room; the world counts in game units.
struct TrackingSpace {
    Ogre::Vector3 origin;
    Ogre::Quaternion rotation;
    float unitsPerMeter;

    TrackingSpace(const OkvrPose& roomOrigin, float units)
        : origin(toVector(roomOrigin.position)), rotation(toRotation(roomOrigin.orientation)),
          unitsPerMeter(units) {}

    Ogre::Vector3 worldPoint(const OkvrPose& tracked) const {
        return origin + rotation * (toVector(tracked.position) * unitsPerMeter);
    }

    Ogre::Quaternion worldRotation(const OkvrPose& tracked) const {
        return rotation * toRotation(tracked.orientation);
    }

    Ogre::Vector3 roomPoint(const Ogre::Vector3& world) const {
        return rotation.Inverse() * (world - origin) / unitsPerMeter;
    }
};
} // namespace okvr_game
