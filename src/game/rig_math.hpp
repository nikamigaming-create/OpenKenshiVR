// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <ogre/OgreVector3.h>
#include <ogre/OgreQuaternion.h>
namespace okvr_game {
// Grip forward is -Z and the back of the hand is +Y. The stock skeleton has
// no finger joints, so its bind forearm direction supplies the hand's long axis.
inline bool wristCalibration(Ogre::Vector3 forward,Ogre::Vector3 up,Ogre::Quaternion& calibration) {
    if(forward.normalise()<.0001f)return false;
    up-=forward*forward.dotProduct(up);if(up.normalise()<.0001f)return false;
    Ogre::Vector3 right=forward.crossProduct(up);right.normalise();
    up=right.crossProduct(forward);up.normalise();
    calibration=Ogre::Quaternion(right,up,-forward).Inverse();calibration.normalise();return true;
}
// Geometry only: shared by the native rig and the windowless VC100 tests.
inline bool solveArm(const Ogre::Vector3& shoulder,const Ogre::Vector3& oldElbow,
                     const Ogre::Vector3& oldWrist,const Ogre::Vector3& target,
                     unsigned side,Ogre::Vector3& elbow,Ogre::Vector3& wrist) {
    const float a=(oldElbow-shoulder).length(),b=(oldWrist-oldElbow).length();
    if(a<.001f || b<.001f) return false;
    Ogre::Vector3 direction=target-shoulder;
    float distance=direction.normalise();if(distance<.001f) return false;
    const float epsilon=std::min(a,b)*.001f;
    distance=std::max(std::abs(a-b)+epsilon,std::min(a+b-epsilon,distance));
    Ogre::Vector3 bend=oldElbow-shoulder;bend-=direction*bend.dotProduct(direction);
    if(bend.squaredLength()<.0001f) {bend=Ogre::Vector3(side?1.f:-1.f,-1,0);bend-=direction*bend.dotProduct(direction);}
    if(bend.squaredLength()<.0001f) bend=direction.perpendicular();bend.normalise();
    const float along=(a*a-b*b+distance*distance)/(2*distance);
    elbow=shoulder+direction*along+bend*std::sqrt(std::max(0.f,a*a-along*along));
    wrist=shoulder+direction*distance;return true;
}
inline void turnTrackingOrigin(Ogre::Quaternion& heading,Ogre::Vector3& referenceHead,
                               const Ogre::Vector3& currentHead,float radians) {
    // The character anchor stays fixed; adjust the local reference so the
    // current head, including its room-scale displacement, is the turn pivot.
    const Ogre::Quaternion next=Ogre::Quaternion(Ogre::Radian(radians),Ogre::Vector3::UNIT_Y)*heading;
    referenceHead=currentHead-next.Inverse()*(heading*(currentHead-referenceHead));heading=next;
}
inline bool supportGrip(const Ogre::Vector3& right,const Ogre::Vector3& left,
                        const Ogre::Vector3& stockSpan,float tolerance,
                        Ogre::Quaternion& rightRotation,Ogre::Vector3& support) {
    const float span=stockSpan.length(),distance=(left-right).length();
    if(span<.01f || distance<.01f || std::abs(span-distance)>tolerance) return false;
    const Ogre::Vector3 predicted=rightRotation*stockSpan;
    // Engagement requires proximity to the actual stock support grip. This
    // prevents grabbing the support socket from the other side of the body.
    if((right+predicted-left).length()>tolerance) return false;
    rightRotation=predicted.getRotationTo(left-right)*rightRotation;
    support=right+rightRotation*stockSpan;return true;
}
}
