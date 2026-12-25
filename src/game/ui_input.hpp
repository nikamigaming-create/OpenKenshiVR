// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/pack_rules.hpp"
#include "finite.hpp"

namespace okvr_game {
inline bool uiShortcutPoseValid(const OkvrPose& pose) {
    float norm = 0;
    for (unsigned i = 0; i < 3; ++i)
        if (!finiteFloat(pose.position[i]))
            return false;
    for (unsigned i = 0; i < 4; ++i) {
        if (!finiteFloat(pose.orientation[i]))
            return false;
        norm += pose.orientation[i] * pose.orientation[i];
    }
    return norm > .998f && norm < 1.002f;
}

inline bool uiViewValid(uint32_t width, uint32_t height) {
    const uint32_t limit = 32768;
    return width && height && width <= limit && height <= limit;
}

// The state of the native interface when a packet arrives.
struct UiShortcutContext {
    bool available, world, dialogue, modal, editor, loading;

    UiShortcutContext()
        : available(false), world(false), dialogue(false), modal(false), editor(false),
          loading(false) {}

    // Nothing native covers the world or waits for an answer.
    bool worldOnly() const { return worldOrDialogue() && !dialogue; }

    bool worldOrDialogue() const { return available && world && !loading && !editor && !modal; }
};

enum { UI_INVENTORY = 1, UI_STATS = 2 };

enum { UI_PAUSE = 8 }; // Doubles as the fourth reply in a conversation.

struct UiShortcutActions {
    unsigned menus, replies; // One bit each, as named above.

    UiShortcutActions() : menus(0), replies(0) {}
};

// A release observed while tracking is lost cannot arm a held physical button.
// Each button needs a neutral sample in the current native UI context.
class UiShortcutButtons {
    unsigned ready_, down_;

public:
    UiShortcutButtons() : ready_(0), down_(3) {}

    void reset() {
        ready_ = 0;
        down_ = 3;
    }

    unsigned update(bool enabled, unsigned down) {
        if (!enabled) {
            reset();
            return 0;
        }
        down &= 3;
        ready_ |= (~down) & 3;
        const unsigned pressed = ready_ & down & ~down_;
        down_ = down;
        return pressed;
    }
};

inline bool uiRayTracked(const OkvrHandInput& hand) {
    return hand.aimTracked && uiShortcutPoseValid(hand.aim);
}

inline bool uiGripTracked(const OkvrHandInput& hand) {
    return hand.tracked && uiShortcutPoseValid(hand.grip);
}

// The packet comes from a hand on VR gear, not from a pointer on a window.
inline bool gearInUse(const OkvrFrameInput& input) {
    return input.active && input.focused && input.uiInteractionActive && !input.uiEventCount;
}

// A live hand which has let go of the trigger.
inline bool handOpenOverGear(const OkvrHandInput& hand) {
    const bool open = !hand.select && !hand.primary && hand.trigger >= 0 && hand.trigger <= .6f;
    return open && uiGripTracked(hand) && uiRayTracked(hand);
}

inline bool packReleaseAllowed(const OkvrFrameInput& input, const UiShortcutContext& native) {
    const bool trade = input.tradeMode == OKVR_TRADE_TAKE || input.tradeMode == OKVR_TRADE_GIVE;
    const bool oneRequest =
        trade != (input.packMove.revision != 0) && trade == (input.tradeMove.revision != 0);
    if (input.gearHand > 1 || !input.uiTargetId || !oneRequest)
        return false;
    if (!gearInUse(input) || !input.uiSurfaceVisible || input.wristAction || !native.worldOnly())
        return false;
    return handOpenOverGear(input.hands[input.gearHand]);
}

// A trigger press on the slate or journal. The pointing hand must still be
// tracked, and only the slate may act while a conversation is running.
inline bool handheldRequestAllowed(
    const OkvrFrameInput& input, const UiShortcutContext& native, uint64_t object) {
    if (!gearInUse(input) || input.uiTargetId != object || input.wristAction
        || input.packMove.revision || input.tradeMove.revision)
        return false;
    if (object == OKVR_SLATE_ID ? !native.worldOrDialogue() : !native.worldOnly())
        return false;
    for (unsigned i = 0; i < 2; ++i) {
        const OkvrHandInput& hand = input.hands[i];
        const bool pressed = hand.select || (hand.trigger > .6f && hand.trigger <= 1);
        if (pressed && uiRayTracked(hand))
            return true;
    }
    return false;
}

// Squad keys act on the press. A name plate moves when it is let go over a
// squad, like goods over a pack, and so does a piece on the map.
inline bool squadRequestAllowed(const OkvrFrameInput& input, const UiShortcutContext& native) {
    const uint32_t act = input.squadRequest.act;
    const uint64_t object = input.uiTargetId;
    if (object != OKVR_BOOK_ID && object != OKVR_MAP_ID)
        return false;
    const bool putDown = object == OKVR_BOOK_ID ? act == OKVR_SQUAD_MOVE : act == OKVR_SQUAD_SEND;
    // A piece put down beside yours has its people follow you.
    const bool follows = object == OKVR_MAP_ID && act == OKVR_SQUAD_ORDER;
    if (!putDown && handheldRequestAllowed(input, native, object))
        return act != OKVR_SQUAD_MOVE && act != OKVR_SQUAD_SEND;
    return (putDown || follows) && gearInUse(input) && native.worldOnly() && !input.wristAction
        && !input.packMove.revision && !input.tradeMove.revision && input.gearHand <= 1
        && handOpenOverGear(input.hands[input.gearHand]);
}

// Reaching over the shoulder, touching the wrist, or using a page in the hand.
inline bool wristGestureMade(const OkvrFrameInput& input, bool open) {
    if (input.gearHand > 1)
        return false;
    const OkvrHandInput& arm = input.hands[input.gearHand];
    const OkvrHandInput& ray = input.hands[1 - input.gearHand];
    const uint64_t wrist = input.gearHand ? OKVR_RIGHT_WRIST_ID : OKVR_WRIST_ID;
    if (!input.uiTargetId)
        return input.wristAction == OKVR_PACK && arm.squeeze > .65f && arm.squeeze <= 1
            && uiGripTracked(arm);
    if (input.uiTargetId == wrist)
        return uiRayTracked(ray) && uiGripTracked(arm);
    const bool handheld = (input.uiTargetId == OKVR_BOOK_ID && input.wristAction == OKVR_STATS)
        || (input.uiTargetId == OKVR_PACK_ID && input.wristAction == OKVR_PACK && open);
    return handheld && uiRayTracked(ray);
}

// A delayed command cannot toggle the next selection or undo a newer change.
inline bool wristCommandAllowed(const OkvrFrameInput& input, const UiShortcutContext& native,
    const OkvrObjectKey& selected, bool open) {
    return gearInUse(input) && native.worldOnly() && input.wristAction >= OKVR_PACK
        && input.wristAction <= OKVR_PAUSE && input.wristWasOpen == unsigned(open)
        && okvr_pack::same(input.wristOwner, selected) && wristGestureMade(input, open);
}

class UiShortcutRouter {
    enum Context { OFF, WORLD, DIALOGUE };

    UiShortcutButtons hands_[2];
    bool hipReady_;
    Context context_;

    // Resting a pointer on a page is not using it, so the menu buttons can
    // still put that page away. Native windows keep their context click.
    static Context contextOf(const OkvrFrameInput& input, const UiShortcutContext& native) {
        const bool resting =
            input.uiResting && !native.dialogue && !input.packHeldMask && !input.uiEventCount;
        if (!input.active || !input.focused || (input.uiInteractionActive && !resting)
            || !native.available || native.loading || native.modal || native.editor)
            return OFF;
        return native.dialogue ? DIALOGUE : native.world ? WORLD : OFF;
    }

    // Palm of the left hand from its grip, as palmPoint(0) in okvr/math.hpp.
    static void leftPalmOffset(const float* o, float* palm) {
        const float px = .030f, pz = -.080f;
        palm[0] = px * (1 - 2 * (o[1] * o[1] + o[2] * o[2])) + pz * 2 * (o[0] * o[2] + o[1] * o[3]);
        palm[1] = px * 2 * (o[0] * o[1] + o[2] * o[3]) + pz * 2 * (o[1] * o[2] - o[0] * o[3]);
        palm[2] = px * 2 * (o[0] * o[2] - o[1] * o[3]) + pz * (1 - 2 * (o[0] * o[0] + o[1] * o[1]));
    }

    static bool palmAtLeftHip(const OkvrPose& head, const OkvrPose& grip) {
        const float* q = head.orientation;
        const float rx = 1 - 2 * (q[1] * q[1] + q[2] * q[2]), rz = 2 * (q[0] * q[2] - q[1] * q[3]);
        float palm[3];
        leftPalmOffset(grip.orientation, palm);
        const float x = grip.position[0] + palm[0] - head.position[0],
                    z = grip.position[2] + palm[2] - head.position[2];
        const float drop = head.position[1] - grip.position[1] - palm[1], side = x * rx + z * rz,
                    front = x * rz - z * rx;
        return rx * rx + rz * rz > .85f && drop > .54f && drop < .94f && side < -.12f
            && side > -.48f && front > -.19f && front < .23f;
    }

    // A squeeze must start at the left hip. Never turn a held grip into
    // inventory on entry, tracking recovery, or a dialogue transition.
    bool hipPress(const OkvrFrameInput& input, bool world) {
        const OkvrHandInput& left = input.hands[0];
        if (!world || !uiGripTracked(left) || !uiShortcutPoseValid(input.head)
            || !(left.squeeze >= 0 && left.squeeze <= 1)) {
            hipReady_ = false;
            return false;
        }
        if (left.squeeze < .25f)
            hipReady_ = true;
        if (!hipReady_ || left.squeeze < .75f)
            return false;
        hipReady_ = false;
        return left.trigger < .25f && !left.select && palmAtLeftHip(input.head, left.grip);
    }

public:
    UiShortcutRouter() : hipReady_(false), context_(OFF) {}

    void reset() {
        hipReady_ = false;
        context_ = OFF;
        hands_[0].reset();
        hands_[1].reset();
    }

    UiShortcutActions update(const OkvrFrameInput& input, const UiShortcutContext& native) {
        const Context context = contextOf(input, native);
        if (context != context_) {
            reset();
            context_ = context;
        }
        // Bit 0 is the lower face button. Bit 1 is the upper one on the left
        // hand and the stick on the right, whose upper button draws a weapon.
        const OkvrHandInput &left = input.hands[0], &right = input.hands[1];
        const unsigned leftPressed = hands_[0].update(context != OFF && uiGripTracked(left),
            (left.primary ? 1 : 0) | (left.secondary ? 2 : 0));
        const unsigned rightPressed = hands_[1].update(context != OFF && uiGripTracked(right),
            (right.primary ? 1 : 0) | (right.stickClick ? 2 : 0));
        const bool hip = hipPress(input, context == WORLD);
        UiShortcutActions result;
        if (context == WORLD) {
            result.menus = leftPressed ? leftPressed : (hip ? UI_INVENTORY : 0u);
            result.replies = (rightPressed & 2) ? UI_PAUSE : 0;
        } else if (context == DIALOGUE)
            result.replies = (rightPressed & 1) | ((leftPressed & 1) << 1)
                | ((leftPressed & 2) << 1) | ((rightPressed & 2) << 2);
        return result;
    }
};
} // namespace okvr_game
