// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/ui_body.hpp"

namespace okvr {
namespace {
Quat normalized(Quat q) {
    const float norm = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return {q.x / norm, q.y / norm, q.z / norm, q.w / norm};
}

Vec3 vector(const float (&p)[3]) {
    return {p[0], p[1], p[2]};
}

bool sameFrame(const OkvrGameState& game, const OkvrFrameInput& input) {
    return game.size == sizeof(game) && game.abi == OKVR_GAME_ABI && input.size == sizeof(input)
        && input.abi == OKVR_GAME_ABI && input.frameId && game.frameId == input.frameId;
}

// The shortest turn from one unit vector to another.
bool turnBetween(Vec3 from, Vec3 to, Quat& turn) {
    const Vec3 axis = gearCross(from, to);
    const float w = 1 + gearDot(from, to);
    if (w >= .001f) {
        const float f = 1 / std::sqrt(w * w + gearDot(axis, axis));
        turn = {axis.x * f, axis.y * f, axis.z * f, w * f};
        return true;
    }
    // Opposite directions: half a turn about any perpendicular.
    for (Vec3 reference : {Vec3{0, 1, 0}, Vec3{0, 0, 1}}) {
        const Vec3 across = gearCross(from, reference);
        const float size = length(across);
        if (size >= .001f) {
            turn = {across.x / size, across.y / size, across.z / size, 0};
            return true;
        }
    }
    return false;
}

// How far out a flat board of this half width lies clear of everything worn
// on one half of a forearm. An arm that was not measured counts as bare.
float boardLift(
    const OkvrForearm& arm, unsigned half, Vec3 axis, Vec3 out, float halfWidth, float armLength) {
    const float bare = armLength * .2f, most = armLength * .3f;
    const Vec3 zero = vector(arm.zero);
    if (!(gearDot(zero, zero) > .5f))
        return bare;
    const float facing = std::atan2(gearDot(out, gearCross(axis, zero)), gearDot(out, zero));
    float lift = 0;
    for (unsigned i = 0; i < OKVR_FOREARM_SECTORS; ++i) {
        const float away = i * 6.2831853f / OKVR_FOREARM_SECTORS - facing,
                    radius = arm.clearance[half][i];
        if (std::abs(radius * std::sin(away)) < halfWidth)
            lift = std::max(lift, radius * std::cos(away));
    }
    // A plate that flares out further than this pokes through instead.
    return std::isfinite(lift) && lift > 0 ? std::min(lift, most) : bare;
}
} // namespace

Pose levelHead(Pose head) {
    const Vec3 right = rotate(head.orientation, {1, 0, 0});
    head.orientation = yaw(std::atan2(-right.z, right.x));
    return head;
}

bool uiWristRenderGrip(
    const OkvrGameState& game, const OkvrFrameInput& input, unsigned hand, Pose& grip) {
    if (hand >= 2 || !sameFrame(game, input) || !game.ready || !game.inGame || game.loading
        || !game.trackingOriginValid || !input.hands[hand].tracked)
        return false;
    Pose raw = uiPose(input.hands[hand].grip), reference = uiPose(game.handControllerWrist[hand]),
         actual = uiPose(game.handActual[hand]);
    if (!uiPoseValid(raw) || !uiPoseValid(reference) || !uiPoseValid(actual)
        || !uiPoseValid(uiPose(game.handTarget[hand])))
        return false;
    // A native wrist and a controller grip have different calibrated axes.
    // Transfer the original controller calibration onto the actual wrist.
    // The final solver target may include a two-hand support adjustment.
    // Normalize the validated samples before using conjugate as the inverse.
    for (Pose* p : {&raw, &reference, &actual})
        p->orientation = normalized(p->orientation);
    grip = compose(actual, relativePose(reference, raw));
    return uiPoseValid(grip);
}

UiArms uiArms(const OkvrGameState& game, const OkvrFrameInput& input) {
    UiArms arms;
    for (unsigned side = 0; side < 2; ++side) {
        Pose grip;
        const Pose elbow = uiPose(game.elbowActual[side]);
        if (!uiWristRenderGrip(game, input, side, grip) || !uiPoseValid(elbow))
            continue;
        auto& arm = arms.arm[side];
        arm.elbow = elbow.position;
        arm.wrist = uiPose(game.handActual[side]).position;
        arm.tip = arm.wrist + rotate(grip.orientation, {0, 0, -.17f});
        arm.valid = true;
    }
    if (game.meleeShapeValid && game.trackingOriginValid && game.frameId == input.frameId
        && game.worldScale > 0) {
        const Pose origin = uiPose(game.absoluteTrackingOrigin);
        const auto local = [&](const float(&p)[3]) {
            return relativePose(origin, {vector(p), {}}, game.worldScale).position;
        };
        auto& held = arms.arm[2];
        held.elbow = local(game.meleeStart);
        held.wrist = local(game.meleeEnd);
        // The striking part alone leaves out the length next to the fist.
        held.tip = arms.arm[1].valid ? arms.arm[1].wrist : held.elbow;
        const Vec3 span = held.wrist - held.elbow;
        held.valid = std::isfinite(gearDot(span, span)) && gearDot(span, span) < 9.f;
    }
    return arms;
}

bool bracerPose(
    const OkvrGameState& game, const OkvrFrameInput& input, unsigned side, UiSurface& surface) {
    Pose grip;
    if (!input.focused || !uiWristRenderGrip(game, input, side, grip))
        return false;
    const Pose elbow = uiPose(game.elbowActual[side]);
    if (!uiPoseValid(elbow))
        return false;
    const Vec3 wrist = uiPose(game.handActual[side]).position, arm = elbow.position - wrist;
    const float armLength = length(arm);
    if (!(armLength > .12f && armLength < .65f))
        return false;
    const Vec3 axis = arm * (1.f / armLength);
    // Neutral grips are thumb-up, so that the left palm faces grip +X and the
    // right one -X. The writing runs along the arm and stands upright when it
    // is held across the chest, palm up.
    const float outward = side ? 1.f : -1.f;
    constexpr float h = .70710678f;
    const Quat palm = multiply(grip.orientation, {0, h, 0, -outward * h});
    Quat align;
    if (!turnBetween(rotate(palm, {1, 0, 0}), axis * outward, align))
        return false;
    const Quat flat = multiply(align, palm);
    surface.shape = Shape::Bracer;
    surface.widthMeters = armLength * .71f;
    surface.heightMeters = surface.widthMeters / 2.25f;
    const Vec3 out = rotate(flat, {0, 0, 1});
    float lift[2];
    for (unsigned half = 0; half < 2; ++half)
        lift[half] = boardLift(
            game.forearm[side], half, axis, out, surface.widthMeters * bracerHalf, armLength);
    // Rest on both halves of the arm, which thickens towards the elbow.
    const float slope = std::atan2(lift[1] - lift[0], surface.widthMeters * .5f) * outward;
    const Quat tilt{0, -std::sin(slope * .5f), 0, std::cos(slope * .5f)};
    constexpr float gap = .003f;
    surface.pose = {
        wrist + arm * .46f + out * ((lift[0] + lift[1]) * .5f + gap), multiply(flat, tilt)};
    // Strap the plate down at its two support points. The forearm can be
    // wider across than it is high, especially with a sleeve or gauntlet.
    const Vec3 across = rotate(flat, {0, 1, 0});
    for (unsigned half = 0; half < 2; ++half) {
        const auto sideLift = [&](float sign) {
            return boardLift(
                game.forearm[side], half, axis, across * sign, armLength * .3f, armLength);
        };
        const float along = .46f * armLength + (half ? .25f : -.25f) * surface.widthMeters;
        auto& band = surface.bands[half];
        band.pose = {wrist + axis * along, flat};
        band.size = {surface.widthMeters * .11f, sideLift(-1) + sideLift(1) + 2 * gap,
            (lift[half] + gap) * 2};
    }
    return uiPoseValid(surface.pose);
}

Pose foldedBracer(Pose open, float width, float unfolded) {
    // Put away it lies face down under the arm, which hides it, and it swings
    // three quarters of the way round to open. Quaternions take half the angle.
    constexpr float swing = 4.712389f;
    const float eased = unfolded * unfolded * (3 - 2 * unfolded), angle = (1 - eased) * swing * .5f;
    const Vec3 hinge{0, -width * bracerHalf, 0};
    const Quat turn{std::sin(angle), 0, 0, std::cos(angle)};
    return compose(open, {hinge - rotate(turn, hinge), turn});
}

bool wristInView(Pose head, Pose panel, bool open) {
    if (!uiPoseValid(head) || !uiPoseValid(panel))
        return false;
    const Vec3 toEye = head.position - panel.position;
    const float distance = length(toEye);
    const auto towards = [&](Quat q) {
        return gearDot(toEye, rotate(q, {0, 0, 1})) / distance;
    };
    return distance > .135f && distance < (open ? 1.f : .9f) && toEye.y < (open ? .59f : .46f)
        && towards(head.orientation) > (open ? .46f : .63f)
        && towards(panel.orientation) > (open ? .42f : .62f);
}
} // namespace okvr
