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
class UiShortcutRouter {
    UiShortcutButtons hands_[2];
    unsigned context_;
public:
    UiShortcutRouter():context_(0) {}
    void reset(){context_=0;hands_[0].reset();hands_[1].reset();}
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
        if(context==1){result.menus=pressed[0];result.replies=(pressed[1]&2)?8:0;}
        else if(context==2) result.replies=(pressed[1]&1)|((pressed[0]&1)<<1)|((pressed[0]&2)<<1)|((pressed[1]&2)<<2);
        return result;
    }
};
}
