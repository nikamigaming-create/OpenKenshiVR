// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstring>
#include <ogre/OgreCamera.h>
#include <ogre/OgreNode.h>
#include "rig_camera.hpp"
#include "rig_math.hpp"

namespace okvr_game {
void RigCamera::save(Ogre::Camera* camera) {
    camera_ = camera;
    position_ = camera->getPosition();
    orientation_ = camera->getOrientation();
    customView_ = camera->isCustomViewMatrixEnabled();
    customProjection_ = camera->isCustomProjectionMatrixEnabled();
    view_ = camera->getViewMatrix();
    projection_ = camera->getProjectionMatrix();
    fov_ = camera->getFOVy();
    aspect_ = camera->getAspectRatio();
}

void RigCamera::place(Ogre::Camera* camera, const Ogre::Vector3& position,
    const Ogre::Quaternion& orientation, const float (&projection)[16]) {
    save(camera);
    camera->setCustomViewMatrix(false);
    Ogre::Node* parent = camera->getParentNode();
    camera->setPosition(parent ? parent->convertWorldToLocalPosition(position) : position);
    camera->setOrientation(
        parent ? parent->convertWorldToLocalOrientation(orientation) : orientation);
    Ogre::Matrix4 custom;
    memcpy(custom[0], projection, sizeof(projection));
    camera->setCustomProjectionMatrix(true, custom);
    // The game fits its shadow cascades to the camera's plain field of view,
    // not to that matrix. Left narrow, long shadows stopped along straight
    // lines inside the picture. Give it a view that contains both eyes.
    float fovy = 0, aspect = 0;
    if (shadowView(projection, fovy, aspect)) {
        camera->setFOVy(Ogre::Radian(fovy));
        camera->setAspectRatio(aspect);
    }
}

void RigCamera::restore() {
    if (!camera_)
        return;
    camera_->setPosition(position_);
    camera_->setOrientation(orientation_);
    camera_->setCustomViewMatrix(customView_, view_);
    camera_->setCustomProjectionMatrix(customProjection_, projection_);
    if (aspect_ > 0) {
        camera_->setFOVy(fov_);
        camera_->setAspectRatio(aspect_);
    }
    camera_ = 0;
}
} // namespace okvr_game
