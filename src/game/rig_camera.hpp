// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <ogre/OgreMatrix4.h>
#include <ogre/OgreQuaternion.h>
#include <ogre/OgreVector3.h>

namespace Ogre {
class Camera;
}

namespace okvr_game {
// Lends the game's camera to the headset for one frame.
class RigCamera {
public:
    RigCamera() : camera_(0), fov_(0), aspect_(1) {}

    void place(Ogre::Camera* camera, const Ogre::Vector3& position,
        const Ogre::Quaternion& orientation, const float (&projection)[16]);
    void restore();

private:
    void save(Ogre::Camera* camera);

    Ogre::Camera* camera_;
    Ogre::Vector3 position_;
    Ogre::Quaternion orientation_;
    Ogre::Matrix4 view_, projection_;
    bool customView_, customProjection_;
    Ogre::Radian fov_;
    float aspect_;
};
} // namespace okvr_game
