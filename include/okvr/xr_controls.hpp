// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <openxr/openxr.h>
#include <array>
#include <vector>
#include "math.hpp"

namespace okvr {
struct Hand {
    Pose pose, aim;
    Vec3 linearVelocity, angularVelocity;
    bool tracked{}, aimTracked{}, velocityValid{}, select{}, primary{}, secondary{}, stickClick{},
        menu{};
    float trigger{}, squeeze{}, stickX{}, stickY{};
};

using Hands = std::array<Hand, 2>;

// Both motion controllers, as OpenXR actions.
class XrControls {
public:
    // Declares every action with its suggested bindings, and attaches them.
    void attach(XrInstance instance, XrSession session);
    // All released and untracked while another application has the focus.
    Hands sample(XrSession session, XrSpace space, XrTime time) const;
    bool haptic(XrSession session, unsigned hand, float amplitude, float seconds) const;
    // The spaces belong to the session, the actions to the instance.
    void destroySpaces() noexcept;
    void destroyActions() noexcept;

private:
    struct Binding {
        XrAction action;
        const char* path; // below the hand
    };

    using Bindings = std::vector<Binding>;

    XrAction create(const char* name, const char* label, XrActionType type) const;
    void createActions(XrInstance instance);
    void suggestBindings(XrInstance instance) const;
    void suggest(XrInstance instance, const char* profile, const Bindings& left,
        const Bindings& right) const;
    void createSpaces(XrSession session);

    XrActionStateGetInfo query(XrAction action, unsigned hand) const;
    bool isPoseActive(XrSession session, XrAction action, unsigned hand) const;
    bool isPressed(XrSession session, XrAction action, unsigned hand) const;
    float pull(XrSession session, XrAction action, unsigned hand) const;
    XrVector2f stick(XrSession session, unsigned hand) const;
    void locate(XrSession session, XrSpace space, XrTime time, unsigned hand, Hand& out) const;

    XrActionSet set_{};
    XrAction grip_{}, aim_{}, select_{}, stick_{}, trigger_{}, squeeze_{}, primary_{}, secondary_{},
        stickClick_{}, menu_{}, haptic_{};
    std::array<XrPath, 2> hands_{};
    std::array<XrSpace, 2> gripSpaces_{}, aimSpaces_{};
};
} // namespace okvr
