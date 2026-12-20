// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <vector>
#include <cstddef>
namespace Ogre {class Entity;class Vector3;}
namespace okvr_game {
// Owned values only. The source pose and native resource are never retained.
struct RigEyeSource {
    unsigned short track;size_t first,count;
    std::vector<size_t> vertices;
    RigEyeSource():track(0),first(0),count(0){}
};
bool initializeRigEyeGeometry(void (*log)(const char*));
void captureRigEyeSource(Ogre::Entity* source,RigEyeSource& result);
// Factory/loader-safe: copies source membership and final opaque identity only.
void retainRigEyeLandmark(const RigEyeSource& source,Ogre::Entity* finalBody);
// Render-thread only. Reads final positions once; failures do not retry until
// another observed factory result replaces this body's source record.
struct CuffSection {
    float offset[3],compression[3],radius;
    CuffSection():radius(0){for(int i=0;i<3;++i)offset[i]=compression[i]=0;}
};
struct CuffMeasurements {CuffSection ends[2][2];};
bool rigEyeBindLandmark(Ogre::Entity* body,Ogre::Vector3& modelPosition,
    const Ogre::Vector3* wrists,const Ogre::Vector3* elbows,CuffMeasurements& cuffs);
void stopRigEyeGeometry();
}
