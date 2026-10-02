// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#include <ogre/OgreVector3.h>
#include <ogre/OgreQuaternion.h>
#include <ogre/OgreMatrix4.h>
namespace okvr_game {
// Midpoint of the authored eyelid-region bounds, in the final morphed mesh's
// bind coordinates. Source pose membership identifies the region; no face
// morph is applied and no fixed metric eye offset is introduced.
inline bool nativeEyeRegion(const std::vector<Ogre::Vector3>& points,
                            const std::vector<size_t>& indices,Ogre::Vector3& centre) {
    if(indices.size()<12 || indices.size()>4096 || points.empty() || points.size()>100000)return false;
    Ogre::Vector3 low,high;
    for(size_t i=0;i<indices.size();++i) {
        if(indices[i]>=points.size())return false;
        const Ogre::Vector3& point=points[indices[i]];
        for(unsigned axis=0;axis<3;++axis) {
            if(!(point[axis]>=-1000000.f && point[axis]<=1000000.f))return false;
            if(!i)low[axis]=high[axis]=point[axis];
            else {low[axis]=std::min(low[axis],point[axis]);high[axis]=std::max(high[axis],point[axis]);}
        }
    }
    const Ogre::Vector3 span=high-low;
    if(!(span.x>0 && span.y>0 && span.z>0 && span.x>span.y && span.x>span.z))return false;
    centre=(low+high)*.5f;return true;
}
// Character handles alone do not identify a replacement native appearance.
// Keep only opaque identity here; the rig never retains or dereferences old
// body/appearance/skeleton objects through this baseline record.
class RigBodyIdentity {
public:
    RigBodyIdentity():appearance_(0),body_(0),skeleton_(0) {}
    void assign(const void* appearance,const void* body,const void* skeleton) {
        appearance_=appearance;body_=body;skeleton_=skeleton;
    }
    void reset(){appearance_=body_=skeleton_=0;}
    bool matches(const void* appearance,const void* body,const void* skeleton) const {
        return appearance && body && skeleton && appearance==appearance_ && body==body_ && skeleton==skeleton_;
    }
private:
    const void* appearance_;const void* body_;const void* skeleton_;
};
// Public stance flags only request another native measurement. They are never
// converted to an authored eye height. The measured standing/sneaking contract
// is distinct from XR movement; physical crouch cannot recenter this anchor.
class RigPostureAnchor {
public:
    RigPostureAnchor(){reset();}
    void reset() {
        committed_=requested_=-1;count_=0;requestedSince_=sampleSince_=lastSample_=blendSince_=0;
        from_=target_=sum_=minimum_=maximum_=Ogre::Vector3::ZERO;
    }
    void capture(int posture,const Ogre::Vector3& nativeHead,unsigned long long now) {
        reset();committed_=requested_=posture;from_=target_=nativeHead;blendSince_=now;
    }
    Ogre::Vector3 value(unsigned long long now) const {
        const float t=now>=blendSince_?std::min(1.f,float(now-blendSince_)/300.f):0.f;
        return from_+(target_-from_)*(t*t*(3.f-2.f*t));
    }
    const Ogre::Vector3& target() const {return target_;}
    bool sample(int posture,const Ogre::Vector3& nativeHead,float units,unsigned long long now) {
        // Only the observed normal standing/stealth pair is supported. Prone,
        // crawling, ragdoll and paused transitions need separate native proof.
        if(posture<0 || posture>1) {requested_=-1;count_=0;return false;}
        if(posture==committed_) {requested_=posture;count_=0;return false;}
        if(posture!=requested_ || now<requestedSince_) {
            requested_=posture;requestedSince_=now;count_=0;return false;
        }
        if(!(units>=.01f && units<=1000.f) ||
           !(nativeHead.x>=-4.f*units && nativeHead.x<=4.f*units &&
             nativeHead.y>=.3f*units && nativeHead.y<=4.f*units &&
             nativeHead.z>=-4.f*units && nativeHead.z<=4.f*units)) {count_=0;return false;}
        // A flag can lead its animation. Wait for a real height departure,
        // larger than the observed ~10cm stealth bob, before collecting.
        // Compare with the committed target, not a partially blended anchor,
        // so a quick reverse transition cannot strand an intermediate height.
        if(now-requestedSince_<500 || std::abs(nativeHead.y-target_.y)<.15f*units) {count_=0;return false;}
        if(count_ && (now<lastSample_ || now-lastSample_>250))count_=0;
        Ogre::Vector3 low=nativeHead,high=nativeHead;
        if(count_)for(unsigned axis=0;axis<3;++axis) {
            low[axis]=std::min(minimum_[axis],nativeHead[axis]);
            high[axis]=std::max(maximum_[axis],nativeHead[axis]);
        }
        if(count_ && (high.x-low.x>.12f*units || high.y-low.y>.12f*units || high.z-low.z>.12f*units))count_=0;
        if(!count_) {
            sampleSince_=now;sum_=minimum_=maximum_=nativeHead;count_=1;
        } else {sum_+=nativeHead;minimum_=low;maximum_=high;++count_;}
        lastSample_=now;
        if(now-sampleSince_<500 || count_<6)return false;
        // Average one bounded native window, then freeze out same-stance bob.
        from_=value(now);target_=sum_/float(count_);blendSince_=now;
        committed_=posture;count_=0;return true;
    }
private:
    int committed_,requested_;unsigned count_;
    unsigned long long requestedSince_,sampleSince_,lastSample_,blendSince_;
    Ogre::Vector3 from_,target_,sum_,minimum_,maximum_;
};
class SnapTurnLatch {
public:
    SnapTurnLatch():armed_(false){}
    void reset(){armed_=false;}
    int update(float stick,bool enabled) {
        // Recovery requires an observed neutral sample in the active context.
        // Holding or reversing a deflection cannot produce repeated turns.
        if(!enabled || !(stick>=-1.f && stick<=1.f)){reset();return 0;}
        if(std::abs(stick)<.35f){armed_=true;return 0;}
        if(armed_ && std::abs(stick)>.75f){armed_=false;return stick>0?1:-1;}
        return 0;
    }
private:
    bool armed_;
};
// Grip forward is -Z and the back of the hand is +Y. The bind forearm direction
// supplies the hand's long axis independently of any finger articulation.
inline bool wristCalibration(Ogre::Vector3 forward,Ogre::Vector3 up,Ogre::Quaternion& calibration) {
    if(forward.normalise()<.0001f)return false;
    up-=forward*forward.dotProduct(up);if(up.normalise()<.0001f)return false;
    Ogre::Vector3 right=forward.crossProduct(up);right.normalise();
    up=right.crossProduct(forward);up.normalise();
    calibration=Ogre::Quaternion(right,up,-forward).Inverse();calibration.normalise();return true;
}
// Preserve the calibrated controller wrist before support targets or reach
// limits move it. This reference remains in XR LOCAL metres/native wrist axes;
// the submitted native wrist may have a different position and orientation.
struct RigControllerWrist {
    Ogre::Vector3 position;
    Ogre::Quaternion orientation;
    void capture(const Ogre::Vector3& gripPosition,const Ogre::Quaternion& gripOrientation,
                 const Ogre::Quaternion& calibration) {
        position=gripPosition;orientation=gripOrientation*calibration;
    }
    Ogre::Vector3 worldPosition(const Ogre::Vector3& origin,const Ogre::Quaternion& heading,float units) const {
        return origin+heading*(position*units);
    }
    Ogre::Quaternion worldOrientation(const Ogre::Quaternion& heading) const {return heading*orientation;}
};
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
// Retain the measured native head's complete character-relative placement.
// Reducing this to its height puts the view back on the feet/torso axis.
// Native facing and scene rebasing affect the anchor, while XR motion and snap
// turns use the existing tracking reference independently of animation bob.
inline Ogre::Vector3 headTrackingOrigin(const Ogre::Vector3& feet,
                                       const Ogre::Quaternion& characterOrientation,
                                       const Ogre::Vector3& nativeHeadLocal,
                                       const Ogre::Quaternion& heading,
                                       const Ogre::Vector3& referenceHead,float units) {
    return feet+characterOrientation*nativeHeadLocal-heading*(referenceHead*units);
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
// Collision follows the rigid item's published transform, including its native
// node scale. The hand socket alone need not include that item-specific scale.
inline void weaponSegment(const Ogre::Matrix4& published,const Ogre::Vector3& center,
                          const Ogre::Vector3& halfSize,Ogre::Vector3& start,Ogre::Vector3& end) {
    unsigned axis=0;
    if(halfSize.y>halfSize.x)axis=1;
    if(halfSize.z>halfSize[axis])axis=2;
    start=end=center;start[axis]-=halfSize[axis];end[axis]+=halfSize[axis];
    start=published*start;end=published*end;
}
}
