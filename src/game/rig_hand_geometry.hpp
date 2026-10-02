// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/game_bridge.h"
#include "rig_hand_geometry_math.hpp"
namespace Ogre {class Entity;class SubEntity;class RenderOperation;class VertexData;}
namespace okvr_game {
void initializeRigHandGeometry(void (*log)(const char*));
// Owns a checked copy of a native resource's FLOAT3 bind positions. No borrowed
// resource or buffer survives the call. Unsupported encodings/read policies
// fail without modifying the caller's output or the native vertex buffer.
// Render-thread boundary only: native D3D11 readData may map a staging buffer.
bool copyRigBindPositions(Ogre::Entity* body,unsigned short track,
                          std::vector<HandGeometryPoint>& points,size_t& first);
// Render-thread-only full bind stream copy for an owned render-operation
// substitute. Only an exact, zero-based full stream with a shadow is accepted.
bool copyRigBindStream(const Ogre::VertexData* data,unsigned short source,
                       std::vector<unsigned char>& bytes,size_t& stride);
void registerRigHandGeometry(uint64_t frame,const OkvrObjectKey& character,Ogre::Entity* body);
// Called after native getRenderOperation and before any eye-only index filter.
void observeRigHandGeometry(uint64_t frame,Ogre::SubEntity* entity,const Ogre::RenderOperation& operation);
void stopRigHandGeometry();
}
