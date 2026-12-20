// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <limits>
#include "okvr/game_bridge.h"

namespace okvr_game {
inline bool uiShortcutFinite(float value) {
    return value==value && value<=std::numeric_limits<float>::max() && value>=-std::numeric_limits<float>::max();
}
inline bool uiShortcutPoseValid(const OkvrPose& pose) {
    float norm=0;
    for(unsigned i=0;i<3;++i) if(!uiShortcutFinite(pose.position[i]))return false;
    for(unsigned i=0;i<4;++i) {
        if(!uiShortcutFinite(pose.orientation[i]))return false;
        norm+=pose.orientation[i]*pose.orientation[i];
    }
    return norm>.998f && norm<1.002f;
}
struct UiShortcutContext {
    bool available,world,dialogue,modal,editor,loading;
    UiShortcutContext():available(false),world(false),dialogue(false),modal(false),editor(false),loading(false) {}
};
struct UiShortcutActions {
    unsigned menus,replies;
    UiShortcutActions():menus(0),replies(0) {}
};
// A release observed while tracking is lost cannot arm a held physical button.
// Each button needs a neutral sample in the current native UI context.
class UiShortcutButtons {
    unsigned ready_,down_;
public:
    UiShortcutButtons():ready_(0),down_(3) {}
    void reset(){ready_=0;down_=3;}
    unsigned update(bool enabled,unsigned down) {
        if(!enabled){reset();return 0;}
        down&=3;ready_|=(~down)&3;
        const unsigned pressed=ready_ & down & ~down_;
        down_=down;return pressed;
    }
};
inline bool packReleaseAllowed(const OkvrFrameInput& input,const UiShortcutContext& native) {
    if(input.gearHand>1 || !input.uiTargetId || !input.packMove.revision)return false;
    const OkvrHandInput& h=input.hands[input.gearHand];
    return input.active && input.focused && input.uiInteractionActive && input.uiSurfaceVisible &&
        native.available && native.world && !native.loading && !native.dialogue && !native.editor && !native.modal &&
        !input.wristAction && !input.uiEventCount && h.tracked && h.aimTracked &&
        uiShortcutPoseValid(h.grip) && uiShortcutPoseValid(h.aim) && !h.select && !h.primary &&
        h.trigger>=0 && h.trigger<=.6f;
}
// A delayed command cannot toggle the next selection or undo a newer change.
inline bool wristCommandAllowed(const OkvrFrameInput& input,const UiShortcutContext& native,
                                const OkvrObjectKey& selected,bool open) {
    const OkvrObjectKey& owner=input.wristOwner;
    if(input.gearHand>1)return false;
    const OkvrHandInput& arm=input.hands[input.gearHand];
    const OkvrHandInput& ray=input.hands[1-input.gearHand];
    const bool shoulder=!input.uiTargetId && input.wristAction==OKVR_PACK && arm.squeeze>.65f && arm.squeeze<=1;
    const bool wrist=input.uiTargetId==(input.gearHand?OKVR_RIGHT_WRIST_ID:OKVR_WRIST_ID)
        && ray.aimTracked && uiShortcutPoseValid(ray.aim);
    const bool handheld=((input.uiTargetId==OKVR_BOOK_ID && input.wristAction==OKVR_STATS) ||
        (input.uiTargetId==OKVR_PACK_ID && input.wristAction==OKVR_PACK && open))
        && ray.aimTracked && uiShortcutPoseValid(ray.aim);
    return input.active && input.focused && input.uiInteractionActive
        && (handheld || ((shoulder || wrist) && arm.tracked && uiShortcutPoseValid(arm.grip))) && !input.uiEventCount
        && native.available && native.world && !native.loading && !native.dialogue && !native.editor && !native.modal
        && input.wristAction>=OKVR_PACK && input.wristAction<=OKVR_PAUSE && input.wristWasOpen==unsigned(open)
        && owner.type==selected.type && owner.index==selected.index && owner.serial==selected.serial
        && owner.container==selected.container && owner.containerSerial==selected.containerSerial;
}
class UiShortcutRouter {
    UiShortcutButtons hands_[2];
    bool hipReady_;
    unsigned context_;
    // A squeeze must start at the left hip. Never turn a held grip into
    // inventory on entry, tracking recovery, or a dialogue transition.
    bool hipPress(const OkvrFrameInput& input,bool world) {
        const OkvrHandInput& left=input.hands[0];
        if(!world || !left.tracked || !uiShortcutPoseValid(left.grip) || !uiShortcutPoseValid(input.head)
            || !(left.squeeze>=0 && left.squeeze<=1)) {hipReady_=false;return false;}
        if(left.squeeze<.25f)hipReady_=true;
        if(!hipReady_ || left.squeeze<.75f)return false;
        hipReady_=false;
        const float* q=input.head.orientation;
        const float rx=1-2*(q[1]*q[1]+q[2]*q[2]),rz=2*(q[0]*q[2]-q[1]*q[3]);
        const float x=left.grip.position[0]-input.head.position[0],z=left.grip.position[2]-input.head.position[2];
        const float drop=input.head.position[1]-left.grip.position[1],side=x*rx+z*rz,front=x*rz-z*rx;
        return rx*rx+rz*rz>.85f && drop>.54f && drop<.94f && side<-.12f && side>-.48f
            && front>-.19f && front<.23f && left.trigger<.25f && !left.select;
    }
public:
    UiShortcutRouter():hipReady_(false),context_(0) {}
    void reset(){hipReady_=false;context_=0;hands_[0].reset();hands_[1].reset();}
    UiShortcutActions update(const OkvrFrameInput& input,const UiShortcutContext& native) {
        const bool enabled=input.active && input.focused && !input.uiInteractionActive && native.available
            && !native.loading && !native.modal && !native.editor;
        const unsigned context=enabled?(native.dialogue?2:(native.world?1:0)):0;
        if(context!=context_){reset();context_=context;}
        unsigned pressed[2];
        for(unsigned i=0;i<2;++i) {
            const OkvrHandInput& hand=input.hands[i];
            const unsigned down=(hand.primary?1:0)|((i?hand.stickClick:hand.secondary)?2:0);
            pressed[i]=hands_[i].update(context && hand.tracked && uiShortcutPoseValid(hand.grip),down);
        }
        UiShortcutActions result;
        const bool hip=hipPress(input,context==1);
        if(context==1){result.menus=pressed[0] | (hip && !pressed[0]?1u:0u);result.replies=(pressed[1]&2)?8:0;}
        else if(context==2) result.replies=(pressed[1]&1)|((pressed[0]&1)<<1)|((pressed[0]&2)<<1)|((pressed[1]&2)<<2);
        return result;
    }
};
}
