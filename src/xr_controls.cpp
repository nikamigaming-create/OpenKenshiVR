// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/xr_controls.hpp"
#include "xr_support.hpp"
#include <windows.h>
#include <algorithm>
#include <cmath>

namespace okvr {
namespace {
constexpr const char* handNames[] = {"/user/hand/left", "/user/hand/right"};

XrPath toPath(XrInstance instance, const std::string& text) {
    XrPath result{};
    check(xrStringToPath(instance, text.c_str(), &result), "xrStringToPath");
    return result;
}

float axis(float value) {
    return std::isfinite(value) ? std::clamp(value, -1.f, 1.f) : 0;
}

Vec3 toVec3(XrVector3f v) {
    return {v.x, v.y, v.z};
}
} // namespace

void XrControls::attach(XrInstance instance, XrSession session) {
    createActions(instance);
    suggestBindings(instance);
    XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    attach.countActionSets = 1;
    attach.actionSets = &set_;
    check(xrAttachSessionActionSets(session, &attach), "attach actions");
    createSpaces(session);
}

XrAction XrControls::create(const char* name, const char* label, XrActionType type) const {
    XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
    strcpy_s(info.actionName, name);
    strcpy_s(info.localizedActionName, label);
    info.actionType = type;
    info.countSubactionPaths = uint32_t(hands_.size());
    info.subactionPaths = hands_.data();
    XrAction action{};
    check(xrCreateAction(set_, &info, &action), "action");
    return action;
}

void XrControls::createActions(XrInstance instance) {
    XrActionSetCreateInfo info{XR_TYPE_ACTION_SET_CREATE_INFO};
    strcpy_s(info.actionSetName, "gameplay");
    strcpy_s(info.localizedActionSetName, "Gameplay");
    check(xrCreateActionSet(instance, &info, &set_), "action set");
    hands_ = {toPath(instance, handNames[0]), toPath(instance, handNames[1])};
    grip_ = create("grip", "Hand pose", XR_ACTION_TYPE_POSE_INPUT);
    aim_ = create("aim_pose", "Pointer pose", XR_ACTION_TYPE_POSE_INPUT);
    select_ = create("select", "Select", XR_ACTION_TYPE_BOOLEAN_INPUT);
    trigger_ = create("trigger", "Trigger", XR_ACTION_TYPE_FLOAT_INPUT);
    squeeze_ = create("grip_value", "Squeeze", XR_ACTION_TYPE_FLOAT_INPUT);
    stick_ = create("thumbstick", "Move and turn", XR_ACTION_TYPE_VECTOR2F_INPUT);
    primary_ = create("primary", "Primary button", XR_ACTION_TYPE_BOOLEAN_INPUT);
    secondary_ = create("secondary", "Secondary button", XR_ACTION_TYPE_BOOLEAN_INPUT);
    stickClick_ = create("thumbstick_click", "Stick click", XR_ACTION_TYPE_BOOLEAN_INPUT);
    menu_ = create("menu", "Menu", XR_ACTION_TYPE_BOOLEAN_INPUT);
    haptic_ = create("haptic", "Haptic feedback", XR_ACTION_TYPE_VIBRATION_OUTPUT);
}

void XrControls::suggestBindings(XrInstance instance) const {
    const Bindings simple = {{grip_, "input/grip/pose"}, {aim_, "input/aim/pose"},
        {select_, "input/select/click"}, {haptic_, "output/haptic"}, {menu_, "input/menu/click"}};
    suggest(instance, "/interaction_profiles/khr/simple_controller", simple, simple);

    const Bindings common = {{grip_, "input/grip/pose"}, {aim_, "input/aim/pose"},
        {select_, "input/trigger/value"}, {haptic_, "output/haptic"},
        {trigger_, "input/trigger/value"}, {stick_, "input/thumbstick"},
        {stickClick_, "input/thumbstick/click"}, {squeeze_, "input/squeeze/value"}};
    auto with = [&](std::initializer_list<Binding> buttons) {
        auto all = common;
        all.insert(all.end(), buttons);
        return all;
    };
    suggest(instance, "/interaction_profiles/oculus/touch_controller",
        with({{primary_, "input/x/click"}, {secondary_, "input/y/click"},
            {menu_, "input/menu/click"}}),
        with({{primary_, "input/a/click"}, {secondary_, "input/b/click"}}));
    suggest(instance, "/interaction_profiles/valve/index_controller",
        with(
            {{primary_, "input/a/click"}, {secondary_, "input/b/click"}, {menu_, "input/b/click"}}),
        with({{primary_, "input/a/click"}, {secondary_, "input/b/click"}}));
}

void XrControls::suggest(
    XrInstance instance, const char* profile, const Bindings& left, const Bindings& right) const {
    std::vector<XrActionSuggestedBinding> suggested;
    auto add = [&](const char* hand, const Bindings& bindings) {
        for (const auto& binding : bindings)
            suggested.push_back(
                {binding.action, toPath(instance, std::string(hand) + "/" + binding.path)});
    };
    add(handNames[0], left);
    add(handNames[1], right);
    XrInteractionProfileSuggestedBinding info{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    info.interactionProfile = toPath(instance, profile);
    info.countSuggestedBindings = uint32_t(suggested.size());
    info.suggestedBindings = suggested.data();
    check(xrSuggestInteractionProfileBindings(instance, &info), "controller bindings");
}

void XrControls::createSpaces(XrSession session) {
    for (unsigned hand = 0; hand < 2; ++hand) {
        XrActionSpaceCreateInfo info{XR_TYPE_ACTION_SPACE_CREATE_INFO};
        info.action = grip_;
        info.subactionPath = hands_[hand];
        info.poseInActionSpace = identityPose();
        check(xrCreateActionSpace(session, &info, &gripSpaces_[hand]), "hand space");
        info.action = aim_;
        check(xrCreateActionSpace(session, &info, &aimSpaces_[hand]), "aim space");
    }
}

Hands XrControls::sample(XrSession session, XrSpace space, XrTime time) const {
    Hands out{};
    const XrActiveActionSet active{set_, XR_NULL_PATH};
    XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active;
    const auto result = xrSyncActions(session, &sync);
    if (result == XR_SESSION_NOT_FOCUSED)
        return out;
    check(result, "sync input");
    for (unsigned hand = 0; hand < 2; ++hand) {
        auto& h = out[hand];
        locate(session, space, time, hand, h);
        h.select = isPressed(session, select_, hand);
        const auto tilt = stick(session, hand);
        h.stickX = tilt.x;
        h.stickY = tilt.y;
        h.trigger = pull(session, trigger_, hand);
        h.squeeze = pull(session, squeeze_, hand);
        h.primary = isPressed(session, primary_, hand);
        h.secondary = isPressed(session, secondary_, hand);
        h.stickClick = isPressed(session, stickClick_, hand);
        h.menu = isPressed(session, menu_, hand);
    }
    return out;
}

void XrControls::locate(
    XrSession session, XrSpace space, XrTime time, unsigned hand, Hand& out) const {
    if (isPoseActive(session, grip_, hand)) {
        XrSpaceVelocity velocity{XR_TYPE_SPACE_VELOCITY};
        XrSpaceLocation location{XR_TYPE_SPACE_LOCATION};
        location.next = &velocity;
        check(xrLocateSpace(gripSpaces_[hand], space, time, &location), "hand pose");
        out.tracked = isLocated(location);
        if (out.tracked)
            out.pose = toPose(location.pose);
        out.velocityValid = (velocity.velocityFlags & XR_SPACE_VELOCITY_LINEAR_VALID_BIT) != 0;
        if (out.velocityValid)
            out.linearVelocity = toVec3(velocity.linearVelocity);
        if (velocity.velocityFlags & XR_SPACE_VELOCITY_ANGULAR_VALID_BIT)
            out.angularVelocity = toVec3(velocity.angularVelocity);
    }
    if (isPoseActive(session, aim_, hand)) {
        XrSpaceLocation location{XR_TYPE_SPACE_LOCATION};
        check(xrLocateSpace(aimSpaces_[hand], space, time, &location), "aim pose");
        out.aimTracked = isLocated(location);
        if (out.aimTracked)
            out.aim = toPose(location.pose);
    }
}

XrActionStateGetInfo XrControls::query(XrAction action, unsigned hand) const {
    XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
    info.action = action;
    info.subactionPath = hands_[hand];
    return info;
}

bool XrControls::isPoseActive(XrSession session, XrAction action, unsigned hand) const {
    const auto info = query(action, hand);
    XrActionStatePose state{XR_TYPE_ACTION_STATE_POSE};
    check(xrGetActionStatePose(session, &info, &state), "pose active");
    return state.isActive;
}

bool XrControls::isPressed(XrSession session, XrAction action, unsigned hand) const {
    const auto info = query(action, hand);
    XrActionStateBoolean state{XR_TYPE_ACTION_STATE_BOOLEAN};
    check(xrGetActionStateBoolean(session, &info, &state), "button input");
    return state.isActive && state.currentState;
}

float XrControls::pull(XrSession session, XrAction action, unsigned hand) const {
    const auto info = query(action, hand);
    XrActionStateFloat state{XR_TYPE_ACTION_STATE_FLOAT};
    check(xrGetActionStateFloat(session, &info, &state), "analog input");
    return state.isActive ? std::max(0.f, axis(state.currentState)) : 0.f;
}

XrVector2f XrControls::stick(XrSession session, unsigned hand) const {
    const auto info = query(stick_, hand);
    XrActionStateVector2f state{XR_TYPE_ACTION_STATE_VECTOR2F};
    check(xrGetActionStateVector2f(session, &info, &state), "stick input");
    if (!state.isActive)
        return {};
    return {axis(state.currentState.x), axis(state.currentState.y)};
}

bool XrControls::haptic(XrSession session, unsigned hand, float amplitude, float seconds) const {
    if (hand >= hands_.size() || !std::isfinite(amplitude) || !std::isfinite(seconds)
        || seconds <= 0)
        return false;
    XrHapticActionInfo action{XR_TYPE_HAPTIC_ACTION_INFO};
    action.action = haptic_;
    action.subactionPath = hands_[hand];
    XrHapticVibration vibration{XR_TYPE_HAPTIC_VIBRATION};
    vibration.amplitude = std::clamp(amplitude, 0.f, 1.f);
    vibration.frequency = XR_FREQUENCY_UNSPECIFIED;
    vibration.duration = static_cast<XrDuration>(std::clamp(seconds, 0.001f, 0.5f) * 1000000000.0);
    return XR_SUCCEEDED(xrApplyHapticFeedback(
        session, &action, reinterpret_cast<const XrHapticBaseHeader*>(&vibration)));
}

void XrControls::destroySpaces() noexcept {
    for (auto& space : gripSpaces_)
        destroy(space, xrDestroySpace);
    for (auto& space : aimSpaces_)
        destroy(space, xrDestroySpace);
}

void XrControls::destroyActions() noexcept {
    destroy(set_, xrDestroyActionSet);
    *this = {};
}
} // namespace okvr
