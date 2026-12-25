// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <vector>

namespace Ogre {
class Entity;
class Renderable;
class SubEntity;
class Pass;
class RenderOperation;
} // namespace Ogre

namespace okvr_game {
// Which bones the wearer's own eyes may see, by bone handle.
typedef std::vector<bool> RigEyeBones;

bool initializeRigVisibility();
void clearRigVisibility();
// Forgets last frame's entities. Until some are added, every draw is complete.
void resetRigVisibilityFrame();
void setRigEyeBones(const RigEyeBones& bones);
void addRigVisibility(Ogre::Entity* entity);
// True when the draw must be skipped altogether.
bool beginRigVisibility(Ogre::Renderable* renderable, const Ogre::Pass* pass, bool eyeView);
void endRigVisibility();
void filterRigOperation(Ogre::SubEntity* entity, Ogre::RenderOperation& operation);
} // namespace okvr_game
