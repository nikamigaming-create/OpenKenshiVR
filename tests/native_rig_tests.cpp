// SPDX-License-Identifier: GPL-3.0-or-later
#define NOMINMAX
#include "../src/game/rig_math.hpp"
#include <ogre/OgreMatrix4.h>
#include <iostream>
#include <cstdlib>
using namespace Ogre;
void expect(bool good,const char* message) {if(!good){std::cerr<<message<<'\n';std::exit(1);}}
void close(const Vector3& a,const Vector3& b,const char* message){expect((a-b).length()<.0001f,message);}
int main() {
    for(unsigned side=0;side<2;++side)for(int i=0;i<64;++i) {
        const Quaternion basis(Radian(i*.071f),Vector3(1,2,3).normalisedCopy());
        const Vector3 forward=basis*Vector3(side?1.f:-1.f,0,0),up=basis*Vector3::UNIT_Y;
        Quaternion calibration;
        expect(okvr_game::wristCalibration(forward,up,calibration),"Valid anatomical hand basis rejected");
        close(calibration*forward,Vector3::NEGATIVE_UNIT_Z,"Hand long axis does not follow grip forward");
        close(calibration*up,Vector3::UNIT_Y,"Hand back does not follow grip up");
    }
    Quaternion invalid;
    expect(!okvr_game::wristCalibration(Vector3::ZERO,Vector3::UNIT_Y,invalid),"Missing hand axis accepted");
    expect(!okvr_game::wristCalibration(Vector3::UNIT_Y,Vector3::UNIT_Y,invalid),"Collinear hand basis accepted");
    // Sweep reachable, nearly straight, beyond-reach and cross-body targets.
    for(unsigned side=0;side<2;++side) for(int i=0;i<128;++i) {
        const Vector3 shoulder(side?.2f:-.2f,1.4f,0),oldElbow=shoulder+Vector3(side?.18f:-.18f,-.24f,0),oldWrist=oldElbow+Vector3(0,-.22f,-.18f);
        const float angle=i*.049f;Vector3 elbow,wrist;
        const Vector3 target=shoulder+Vector3(std::cos(angle)*.85f,std::sin(angle)*.4f,-.15f);
        expect(okvr_game::solveArm(shoulder,oldElbow,oldWrist,target,side,elbow,wrist),"Valid arm rejected");
        expect(std::abs((elbow-shoulder).length()-(oldElbow-shoulder).length())<.0001f,"Upper arm stretched");
        expect(std::abs((wrist-elbow).length()-(oldWrist-oldElbow).length())<.0001f,"Forearm stretched");
        const float reach=(oldElbow-shoulder).length()+(oldWrist-oldElbow).length();
        if((target-shoulder).length()<reach-.001f) close(target,wrist,"Reachable wrist missed target");
    }
    Quaternion heading(Radian(.9f),Vector3::UNIT_Y);Vector3 reference(.2f,1.7f,-.1f),head(.45f,1.4f,-.5f);
    const Vector3 before=heading*(head-reference);
    for(int i=0;i<12;++i) {
        okvr_game::turnTrackingOrigin(heading,reference,head,.5235987756f);
        close(heading*(head-reference),before,"Snap turn moved the current head");
    }
    Quaternion rotation=Quaternion::IDENTITY;Vector3 support;
    expect(okvr_game::supportGrip(Vector3::ZERO,Vector3(.025f,0,-.3f),Vector3(0,0,-.3f),.15f,rotation,support),"Nearby support grip rejected");
    close(support,rotation*Vector3(0,0,-.3f),"Support hand detached from weapon");
    expect(!okvr_game::supportGrip(Vector3::ZERO,Vector3(2,0,0),Vector3(0,0,-.3f),.15f,rotation,support),"Distant support grip accepted");
    Matrix4 stockWrist,stockWeapon,newWrist;
    stockWrist.makeTransform(Vector3(2,3,-4),Vector3::UNIT_SCALE,Quaternion(Radian(.8f),Vector3::UNIT_Y));
    stockWeapon.makeTransform(Vector3(3,2,-3),Vector3::UNIT_SCALE,Quaternion(Radian(.3f),Vector3::UNIT_X));
    newWrist.makeTransform(Vector3(-2,2,1),Vector3::UNIT_SCALE,Quaternion(Radian(-1),Vector3::UNIT_Z));
    const Matrix4 grip=stockWrist.inverseAffine()*stockWeapon,moved=newWrist*grip;
    close(moved*Vector3(.1f,0,.3f),newWrist*(grip*Vector3(.1f,0,.3f)),"Weapon and wrist use different pose chains");
    std::cout<<"128 wrist bases, 256 arm targets, current-head turns, support grip and equipped-root transforms passed\n";
}
