// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <ogre/OgreVector3.h>

namespace Ogre {
class Entity;
}

namespace okvr_game {
bool initializeRigEyeGeometry();
void stopRigEyeGeometry();

// Any thread. Copies which vertices of a race's source mesh are its eyelids.
void observeRigEyeSource(Ogre::Entity* source);
// Any thread. The game has rebuilt this body, so that it has to be measured again.
void forgetRigEyes(Ogre::Entity* body);

// Render thread only. Where the eyes are in the bind pose. Reads a body's
// positions once, and does not retry one that has failed.
bool rigBindEyes(Ogre::Entity* body, Ogre::Vector3& eyes);
} // namespace okvr_game
