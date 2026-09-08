// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "game_bridge.h"
#include "ui_interaction.hpp"
#include <map>
#include <set>
namespace okvr {
inline Pose uiPose(const OkvrPose& p){return {{p.position[0],p.position[1],p.position[2]},{p.orientation[0],p.orientation[1],p.orientation[2],p.orientation[3]}};}
inline Pose relativePose(Pose origin,Pose world,float scale=1) {
    const auto q=conjugate(origin.orientation);
    return {rotate(q,world.position-origin.position)*(1/scale),multiply(q,world.orientation)};
}
// Pose storage uses absolute game world coordinates. Engine origin rebasing,
// locomotion, snap turns and head motion do not move an unattended window.
class UiSpace {
public:
    static constexpr unsigned wristHand=0;
    static constexpr unsigned wristPointerHand=1-wristHand;
    struct Panel {UiSurface surface;Pose world;bool wrist{},adornment{},dragImage{};uint64_t owner{};};
    std::map<uint64_t,Panel> panels;
    UiPointerResult pointer;
    uint64_t target{};
    int pointerHand=1;
    bool manipulating()const{return grabbed_!=0;}
    void sync(const OkvrGameState& game,const OkvrFrameInput& input,bool create=true) {
        const bool world=game.inGame && !game.loading && game.trackingOriginValid;
        if(world!=world_){panels.clear();grabbed_=0;target=0;++group_;world_=world;}
        origin_=world?uiPose(game.absoluteTrackingOrigin):Pose{};
        scale_=world?game.worldScale:1.f;
        if(!std::isfinite(scale_) || scale_<=0)scale_=1;
        if(!world) {
            if(!panels.count(0) && create) {Panel p;p.surface.id=++serial_;p.surface.interactionGroup=group_;p.world=compose(uiPose(input.head),{{0,-.05f,-1.15f},{}});panels[0]=p;}
            if(panels.count(0)){auto& p=panels[0];p.surface.pose=p.world;p.surface.widthPixels=input.width;p.surface.heightPixels=input.height;p.surface.widthMeters=1.8f;p.surface.heightMeters=input.width?1.8f*input.height/input.width:1;p.surface.visible=true;}
            return;
        }
        std::set<uint64_t> live;
        unsigned opened=0;
        for(unsigned i=0;i<std::min(game.uiSurfaceCount,OKVR_MAX_UI_SURFACES);++i) {
            const auto& info=game.uiSurfaces[i];
            if(!info.id || info.x<0 || info.y<0 || info.width<=0 || info.height<=0 || unsigned(info.x+info.width)>input.width || unsigned(info.y+info.height)>input.height)continue;
            live.insert(info.id);
            auto found=panels.find(info.id);
            if(found==panels.end()) {
                if(!create)continue;
                Panel p;p.surface.id=info.id;p.surface.captureId=info.id;p.surface.interactionGroup=group_;
                // Preserve side-by-side native window placement at first open.
                const float x=(float(info.x)+info.width*.5f)/input.width-.5f;
                p.world=compose(origin_,compose(uiPose(input.head),{{x*.8f,-.05f,-1.15f-float(opened++)*.025f},{}}),scale_);
                found=panels.emplace(info.id,p).first;
            }
            auto& p=found->second;p.wrist=info.kind==OKVR_SURFACE_WRIST;
            p.dragImage=info.kind==OKVR_SURFACE_DRAG;
            p.adornment=info.kind==OKVR_SURFACE_ADORNMENT || p.dragImage;
            p.owner=p.dragImage?target:p.adornment?info.ownerId:0;
            auto& s=p.surface;s.widthPixels=input.width;s.heightPixels=input.height;
            s.cropX=info.x;s.cropY=info.y;s.cropWidth=info.width;s.cropHeight=info.height;
            s.widthMeters=p.wrist?.34f:std::clamp(float(info.width)/input.width*1.8f,.28f,1.8f);
            s.heightMeters=s.widthMeters*info.height/info.width;
            if(p.wrist) {
                // The display sits above the back of the left forearm. This
                // mount is a calibration value, not an inferred skeleton bone.
                // The long HUD axis runs from elbow toward wrist, rather than
                // sideways across both hands. Its near edge starts at the wrist.
                s.pose=compose(uiPose(input.hands[wristHand].grip),{{0,.045f,.17f},{-.5f,.5f,.5f,.5f}});
                s.visible=input.hands[wristHand].tracked!=0;
            } else {s.pose=relativePose(origin_,p.world,scale_);s.visible=true;}
        }
        for(auto i=panels.begin();i!=panels.end();)if(!live.count(i->first)){if(grabbed_==i->first)grabbed_=0;i=panels.erase(i);}else ++i;
        for(auto& pair:panels)if(pair.second.adornment) {
            auto& p=pair.second;auto owner=panels.find(p.owner);p.surface.visible=owner!=panels.end() && owner->second.surface.visible;
            if(!p.surface.visible)continue;
            const auto& parent=owner->second.surface;auto& s=p.surface;
            const float factor=parent.widthMeters/uiWidth(parent);
            // Kenshi positions its drag icon from a desktop mouse sample.
            // Keep its actual pixels, but place them at the current VR hit.
            const float centerX=p.dragImage?float(pointer.x):float(s.cropX)+s.cropWidth*.5f;
            const float centerY=p.dragImage?float(pointer.y):float(s.cropY)+s.cropHeight*.5f;
            const float x=(centerX-parent.cropX-uiWidth(parent)*.5f)*factor;
            const float y=(uiHeight(parent)*.5f-(centerY-parent.cropY))*factor;
            s.pose=compose(parent.pose,{{x,y,.004f},{}});
            s.widthMeters=s.cropWidth*factor;s.heightMeters=s.cropHeight*factor;
        }
    }
    void input(OkvrFrameInput& input,float seconds) {
        const bool enabled=input.active && input.focused;
        uint64_t hits[2]{};bool hit[2]{};float distances[2]{11,11};
        for(unsigned hand=0;hand<2;++hand)if(enabled && input.hands[hand].aimTracked)for(const auto& pair:panels) {
            if(pair.second.adornment)continue;
            if(pair.second.wrist && hand!=wristPointerHand)continue;
            const float d=uiHit(pair.second.surface,uiPose(input.hands[hand].aim));
            if(d>=0 && d<distances[hand]){distances[hand]=d;hits[hand]=pair.first;hit[hand]=true;}
        }
        // An existing mouse drag keeps its controller, but may enter another
        // native window without releasing the trigger or losing the source item.
        const int oldHand=pointerHand;
        if(!pointer.captured && !grabbed_) {
            if(hit[0] && (!hit[1] || input.hands[0].trigger>.6f || input.hands[0].squeeze>.6f || panels.at(hits[0]).wrist))pointerHand=0;
            else if(hit[1])pointerHand=1;
        }
        if(hit[pointerHand])target=hits[pointerHand];
        const auto& hand=input.hands[pointerHand];
        const bool squeeze=hand.squeeze>.65f;
        if(grabbed_) {
            if(!enabled || !hand.tracked || !squeeze || !panels.count(grabbed_))grabbed_=0;
            else {auto& p=panels.at(grabbed_);p.world=compose(origin_,compose(uiPose(hand.grip),grabOffset_),scale_);p.surface.pose=relativePose(origin_,p.world,scale_);}
        } else if(enabled && active_ && oldHand==pointerHand && hand.tracked && squeeze && !gripHeld_[pointerHand] && hit[pointerHand] && !pointer.captured && !panels.at(target).wrist && target!=0) {
            grabbed_=target;grabOffset_=relativePose(uiPose(hand.grip),panels.at(target).surface.pose);
        }
        const uint32_t buttons=(hand.select || hand.trigger>.6f?1u:0u)|(hand.primary?2u:0u);
        UiSurface none;none.visible=false;
        auto found=panels.find(target);
        const auto& surface=found!=panels.end()?found->second.surface:none;
        const bool allowed=found==panels.end() || !found->second.wrist || pointerHand==wristPointerHand;
        pointer=router_.update(surface,{uiPose(hand.aim),enabled && !grabbed_ && oldHand==pointerHand && allowed,input.focused!=0,hand.aimTracked!=0,buttons,hand.stickY,seconds});
        input.uiTargetId=target;
        // Visibility only requests native pixels. Merely wearing the HUD or
        // leaving inventory open never captures locomotion.
        input.uiSurfaceVisible=1;
        input.uiInteractionActive=pointer.hover || pointer.captured || grabbed_;
        input.uiEventCount=0;
        for(const auto& e:pointer.events)if(input.uiEventCount<8) {
            const uint32_t kind=e.kind==UiEventKind::Down?OKVR_UI_DOWN:e.kind==UiEventKind::Up?OKVR_UI_UP:e.kind==UiEventKind::Scroll?OKVR_UI_SCROLL:OKVR_UI_MOVE;
            input.uiEvents[input.uiEventCount++]={kind,e.x,e.y,e.value};
        }
        active_=enabled;for(unsigned i=0;i<2;++i)gripHeld_[i]=input.hands[i].squeeze>.65f;
    }
private:
    Pose origin_,grabOffset_;
    float scale_=1;
    uint64_t grabbed_{},serial_=1000000,group_=1000000;
    bool world_{},active_{},gripHeld_[2]{};
    UiPointer router_;
};
}
