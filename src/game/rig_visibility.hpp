// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <vector>
namespace Ogre {class Entity;class Renderable;class SubEntity;class Pass;class RenderOperation;}
namespace okvr_game {
bool initializeRigVisibility(void (*logger)(const char*));
void clearRigVisibility();
void addRigVisibility(Ogre::Entity* entity,const std::vector<unsigned short>& visibleBones);
void resetRigVisibilityFrame(bool enabled);
unsigned beginRigVisibility(Ogre::Renderable* renderable,const Ogre::Pass* pass,bool eyeView);
void endRigVisibility(unsigned token);
void filterRigOperation(Ogre::SubEntity* entity,Ogre::RenderOperation& operation);
}
