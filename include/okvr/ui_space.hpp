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
inline bool uiWristRenderGrip(const OkvrGameState& game,const OkvrFrameInput& input,unsigned hand,Pose& grip) {
    if(hand>=2 || game.size!=sizeof(game) || game.abi!=OKVR_GAME_ABI || input.size!=sizeof(input) || input.abi!=OKVR_GAME_ABI
        || !input.frameId || game.frameId!=input.frameId || !game.ready || !game.inGame || game.loading || !game.trackingOriginValid
        || !input.hands[hand].tracked)return false;
    Pose raw=uiPose(input.hands[hand].grip),reference=uiPose(game.handControllerWrist[hand]);
    Pose target=uiPose(game.handTarget[hand]),actual=uiPose(game.handActual[hand]);
    if(!uiPoseValid(raw) || !uiPoseValid(reference) || !uiPoseValid(target) || !uiPoseValid(actual))return false;
    // A native wrist and a controller grip have different calibrated axes.
    // Transfer the original controller calibration onto the actual wrist.
    // The final solver target may include a two-hand support adjustment.
    // Normalize the validated samples before using conjugate as the inverse.
    for(Pose* p:{&raw,&reference,&actual}) {
        auto& q=p->orientation;const float norm=std::sqrt(q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w);
        q={q.x/norm,q.y/norm,q.z/norm,q.w/norm};
    }
    grip=compose(actual,relativePose(reference,raw));
    return uiPoseValid(grip);
}
// Pose storage uses absolute game world coordinates. Engine origin rebasing,
// locomotion, snap turns and head motion do not move an unattended window.
class UiSpace {
public:
    static constexpr unsigned wristHand=0;
    static constexpr unsigned wristPointerHand=1-wristHand;
    struct Panel {UiSurface surface;Pose world;bool wrist{},wristPublished{},adornment{},dragImage{};uint64_t owner{};};
    std::map<uint64_t,Panel> panels;
    UiPointerResult pointer;
    uint64_t target{};
    int pointerHand=1;
    bool manipulating()const{return grabbed_!=0;}
    // Interaction uses fresh aim against the last rendered wrist surface.
    // Menu descriptors and the world origin precede native publication.
    void syncInteraction(const OkvrGameState& game,const OkvrFrameInput& input) {sync(game,input,true,false);}
    // Rendering uses the exact publication that produced the submitted image.
    // A missing solved wrist must not fall back to a previous or raw pose.
    void syncRender(const OkvrGameState& game,const OkvrFrameInput& input) {sync(game,input,false,true);}
private:
    void sync(const OkvrGameState& game,const OkvrFrameInput& input,bool create,bool renderPose) {
        const bool world=game.inGame && !game.loading && game.trackingOriginValid;
        if(world!=world_){panels.clear();grabbed_=inspectingWrist_=0;target=0;++group_;world_=world;}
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
            if(!info.id || info.x<0 || info.y<0 || info.width<=0 || info.height<=0
                || uint64_t(info.x)+uint64_t(info.width)>input.width || uint64_t(info.y)+uint64_t(info.height)>input.height)continue;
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
            // Wrist interaction keeps the last rendered physical rectangle,
            // including an inspection size change pending this image's render.
            if(!p.wrist) {
                s.widthMeters=std::clamp(float(info.width)/input.width*1.8f,.28f,1.8f);
                s.heightMeters=s.widthMeters*info.height/info.width;
            }
            if(p.wrist) {
                // The display sits above the back of the left forearm. This
                // mount is a calibration value, not an inferred skeleton bone.
                // The long HUD axis runs from elbow toward wrist, rather than
                // sideways across both hands. Its near edge starts at the wrist.
                if(renderPose) {
                    Pose grip;
                    s.widthMeters=info.id==inspectingWrist_?.8f:.34f;
                    s.heightMeters=s.widthMeters*info.height/info.width;
                    s.visible=uiWristRenderGrip(game,input,wristHand,grip);p.wristPublished=s.visible;
                    s.pose=s.visible?compose(grip,{{0,.045f,.17f},{-.5f,.5f,.5f,.5f}}):Pose{};
                } else {
                    s.visible=p.wristPublished && input.hands[wristHand].tracked && uiPoseValid(uiPose(input.hands[wristHand].grip));
                    if(!s.visible){p.wristPublished=false;s.pose={};}
                }
            } else {s.pose=relativePose(origin_,p.world,scale_);s.visible=true;}
        }
        for(auto i=panels.begin();i!=panels.end();)if(!live.count(i->first)){if(grabbed_==i->first)grabbed_=0;if(inspectingWrist_==i->first)inspectingWrist_=0;i=panels.erase(i);}else ++i;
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
public:
    void input(OkvrFrameInput& input,float seconds) {
        const bool enabled=input.active && input.focused;
        bool gripUsable[2]{},aimUsable[2]{},squeeze[2]{};uint32_t buttons[2]{};
        // Each hand recovers independently. An untracked zero is not a neutral
        // sample, including when the other controller currently owns the ray.
        for(unsigned i=0;i<2;++i) {
            const auto& h=input.hands[i];
            gripUsable[i]=h.tracked && uiPoseValid(uiPose(h.grip)) && std::isfinite(h.squeeze) && h.squeeze>=0 && h.squeeze<=1;
            aimUsable[i]=h.aimTracked && uiPoseValid(uiPose(h.aim));squeeze[i]=h.squeeze>.65f;
            if(!enabled || !gripUsable[i])gripReady_[i]=false;
            else if(!squeeze[i])gripReady_[i]=true;
            const uint32_t physical=(h.select || h.trigger>.6f?1u:0u)|(h.primary?2u:0u);
            if(!enabled || !aimUsable[i])buttonReady_[i]=0;
            else {
                buttonReady_[i]|=(~physical)&3u;
                if(!std::isfinite(h.trigger) || h.trigger<0 || h.trigger>1)buttonReady_[i]&=~1u;
            }
            buttons[i]=physical&buttonReady_[i];
        }
        uint64_t hits[2]{};bool hit[2]{};float distances[2]{11,11};
        for(unsigned hand=0;hand<2;++hand)if(enabled && aimUsable[hand])for(const auto& pair:panels) {
            if(pair.second.adornment)continue;
            if(pair.second.wrist && hand!=wristPointerHand)continue;
            const float d=uiHit(pair.second.surface,uiPose(input.hands[hand].aim));
            if(d>=0 && d<distances[hand]){distances[hand]=d;hits[hand]=pair.first;hit[hand]=true;}
        }
        const int oldHand=pointerHand;
        if(inspectingWrist_ && (!enabled || !gripUsable[wristHand] || !aimUsable[wristPointerHand] || !squeeze[wristHand]
            || !panels.count(inspectingWrist_) || !panels.at(inspectingWrist_).wrist || !panels.at(inspectingWrist_).surface.visible))inspectingWrist_=0;
        // A fresh left squeeze while the right ray points at the display
        // inspects its native pixels. Hold through ray movement so resizing
        // cannot repeatedly toggle at the changing edge; release ends it.
        if(!inspectingWrist_ && enabled && active_ && !pointer.captured && !grabbed_
            && gripReady_[wristHand] && gripUsable[wristHand] && squeeze[wristHand] && !gripHeld_[wristHand]
            && hit[wristPointerHand] && panels.at(hits[wristPointerHand]).wrist) {
            inspectingWrist_=hits[wristPointerHand];pointerHand=wristPointerHand;
        }
        // An existing mouse drag keeps its controller, but may enter another
        // native window without releasing the trigger or losing the source item.
        if(!pointer.captured && !grabbed_ && !inspectingWrist_) {
            if(hit[0] && (!hit[1] || buttons[0] || (gripReady_[0] && gripUsable[0] && squeeze[0]) || panels.at(hits[0]).wrist))pointerHand=0;
            else if(hit[1])pointerHand=1;
        }
        if(hit[pointerHand])target=hits[pointerHand];
        const auto& hand=input.hands[pointerHand];
        if(grabbed_) {
            if(!enabled || !gripUsable[pointerHand] || !squeeze[pointerHand] || !panels.count(grabbed_))grabbed_=0;
            else {auto& p=panels.at(grabbed_);p.world=compose(origin_,compose(uiPose(hand.grip),grabOffset_),scale_);p.surface.pose=relativePose(origin_,p.world,scale_);}
        } else if(enabled && active_ && !inspectingWrist_ && gripReady_[pointerHand] && gripUsable[pointerHand] && squeeze[pointerHand] && !gripHeld_[pointerHand]
            && hit[pointerHand] && !pointer.captured && !panels.at(target).wrist && target!=0) {
            grabbed_=target;grabOffset_=relativePose(uiPose(hand.grip),panels.at(target).surface.pose);
        }
        UiSurface none;none.visible=false;
        auto found=panels.find(target);
        const auto& surface=found!=panels.end()?found->second.surface:none;
        const bool allowed=found==panels.end() || !found->second.wrist || pointerHand==wristPointerHand;
        pointer=router_.update(surface,{uiPose(hand.aim),enabled && !grabbed_ && allowed,input.focused!=0,aimUsable[pointerHand],buttons[pointerHand],hand.stickY,seconds,buttonHeld_[pointerHand],active_ && oldHand!=pointerHand});
        input.uiTargetId=target;
        // Visibility only requests native pixels. Merely wearing the HUD or
        // leaving inventory open never captures locomotion.
        input.uiSurfaceVisible=1;
        input.uiInteractionActive=pointer.hover || pointer.captured || grabbed_ || inspectingWrist_;
        input.uiEventCount=0;
        for(const auto& e:pointer.events)if(input.uiEventCount<8) {
            const uint32_t kind=e.kind==UiEventKind::Down?OKVR_UI_DOWN:e.kind==UiEventKind::Up?OKVR_UI_UP:e.kind==UiEventKind::Scroll?OKVR_UI_SCROLL:OKVR_UI_MOVE;
            input.uiEvents[input.uiEventCount++]={kind,e.x,e.y,e.value};
        }
        active_=enabled;for(unsigned i=0;i<2;++i) {
            gripHeld_[i]=squeeze[i];buttonHeld_[i]=buttons[i];
        }
    }
private:
    Pose origin_,grabOffset_;
    float scale_=1;
    uint64_t grabbed_{},inspectingWrist_{},serial_=1000000,group_=1000000;
    bool world_{},active_{},gripHeld_[2]{},gripReady_[2]{};
    uint32_t buttonHeld_[2]{},buttonReady_[2]{};
    UiPointer router_;
};
}
