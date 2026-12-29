// SPDX-License-Identifier: GPL-3.0-or-later
#define NOMINMAX
#include "../src/game/rig_math.hpp"
#include "../src/game/rig_visibility_math.hpp"
#include <ogre/OgreMatrix4.h>
#include <iostream>
#include <cstdlib>
#include <limits>
using namespace Ogre;

void expect(bool good, const char* message) {
    if (!good) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

void close(const Vector3& a, const Vector3& b, const char* message) {
    expect((a - b).length() < .0001f, message);
}

struct VisibilityBone {
    VisibilityBone* parent;

    explicit VisibilityBone(VisibilityBone* p = 0) : parent(p) {}

    VisibilityBone* getParent() const { return parent; }
};

void visibilityTests() {
    VisibilityBone root, pelvis(&root), spine(&pelvis), neck(&spine), head(&neck), face(&head);
    VisibilityBone shoulder(&spine), upperArm(&shoulder), forearm(&upperArm), hand(&forearm),
        thigh(&pelvis), foot(&thigh);
    VisibilityBone* body[] = {
        &root, &pelvis, &spine, &neck, &shoulder, &upperArm, &forearm, &hand, &thigh, &foot};
    for (unsigned i = 0; i < sizeof(body) / sizeof(body[0]); ++i)
        expect(okvr_game::eyeBoneVisible(body[i], &head, 12),
            "First-person mask removed connected torso, shoulder, pelvis or limb geometry");
    expect(!okvr_game::eyeBoneVisible(&head, &head, 12)
            && !okvr_game::eyeBoneVisible(&face, &head, 12),
        "First-person mask retained head or facial geometry");
    VisibilityBone cycle;
    cycle.parent = &cycle;
    expect(!okvr_game::eyeBoneVisible(&cycle, &head, 12), "Unsupported cyclic ancestry accepted");
    // A shoulder corner is blended into spine; a trouser corner into pelvis.
    // The former limb-only mask cut both despite unchanged skinning.
    const float shoulderVisible = (okvr_game::eyeBoneVisible(&upperArm, &head, 12) ? .8f : 0)
        + (okvr_game::eyeBoneVisible(&spine, &head, 12) ? .2f : 0);
    const float clothingVisible = (okvr_game::eyeBoneVisible(&thigh, &head, 12) ? .6f : 0)
        + (okvr_game::eyeBoneVisible(&pelvis, &head, 12) ? .4f : 0);
    const float neckVisible = (okvr_game::eyeBoneVisible(&neck, &head, 12) ? .5f : 0)
        + (okvr_game::eyeBoneVisible(&head, &head, 12) ? .5f : 0);
    expect(okvr_game::eyeSkinCornerVisible(shoulderVisible, 1)
            && okvr_game::eyeSkinCornerVisible(clothingVisible, 1),
        "Blended shoulder and pelvis skin must remain connected");
    expect(!okvr_game::eyeSkinCornerVisible(neckVisible, 1),
        "Head-blended skin must be omitted from the eye view");
}

void controllerWristTests() {
    const Vector3 origin(20, 8, -15);
    const float units = 8.55f;
    const Quaternion heading(Radian(.9f), Vector3::UNIT_Y);
    const Quaternion rightGrip(Radian(-.35f), Vector3::UNIT_Y),
        rightCalibration(Radian(.42f), Vector3::UNIT_Z);
    okvr_game::RigControllerWrist right, left;
    right.capture(Vector3(.22f, 1.3f, -.3f), rightGrip, rightCalibration);
    const Vector3 rightWorld = right.worldPosition(origin, heading, units),
                  stockSpan = Vector3(0, 0, -.3f) * units;
    Quaternion rightRotation = right.worldOrientation(heading);
    const Vector3 leftWorld =
        rightWorld + rightRotation * stockSpan + Vector3(.05f, .04f, .02f) * units;
    const Vector3 leftRawPosition = heading.Inverse() * (leftWorld - origin) / units;
    const Quaternion leftGrip(Radian(.3f), Vector3::UNIT_Z),
        leftCalibration(Radian(.5f), Vector3::UNIT_X);
    left.capture(leftRawPosition, leftGrip, leftCalibration);
    close(left.worldPosition(origin, heading, units), leftWorld,
        "Calibrated controller wrist changed tracking-origin units");
    Vector3 support;
    expect(okvr_game::supportGrip(
               rightWorld, leftWorld, stockSpan, .18f * units, rightRotation, support),
        "Reference fixture must engage the native support grip");
    const Quaternion supportRotation = rightRotation * Quaternion(Radian(.4f), Vector3::UNIT_Z);
    close(left.position, leftRawPosition,
        "Support engagement overwrote the original controller wrist reference");
    Matrix4 raw, reference, finalTarget;
    raw.makeTransform(leftRawPosition, Vector3::UNIT_SCALE, leftGrip);
    reference.makeTransform(left.position, Vector3::UNIT_SCALE, left.orientation);
    finalTarget.makeTransform(heading.Inverse() * (support - origin) / units, Vector3::UNIT_SCALE,
        heading.Inverse() * supportRotation);
    const Matrix4 gripToWrist = raw.inverseAffine() * reference;
    Vector3 elbow, clamped;
    const Vector3 shoulder = support + Vector3(0, .8f, 0) * units,
                  oldElbow = shoulder + Vector3(-.18f, -.24f, 0) * units,
                  oldWrist = oldElbow + Vector3(0, -.22f, -.18f) * units;
    expect(okvr_game::solveArm(shoulder, oldElbow, oldWrist, support, 0, elbow, clamped),
        "Support reach-clamp fixture failed to solve");
    expect((clamped - support).length() / units > .1f,
        "Support reference fixture must distinguish reach clamping");
    const Vector3 actualWorld[2] = {support, clamped};
    for (unsigned sample = 0; sample < 2; ++sample) {
        Matrix4 actual;
        actual.makeTransform(heading.Inverse() * (actualWorld[sample] - origin) / units,
            Vector3::UNIT_SCALE, heading.Inverse() * supportRotation);
        const Matrix4 transported = actual * reference.inverseAffine() * raw;
        const Matrix4 attachedWrist = transported * gripToWrist;
        close(attachedWrist * Vector3::ZERO, actual * Vector3::ZERO,
            "Wrist HUD detached after support or reach correction");
        close(attachedWrist * Vector3::UNIT_X, actual * Vector3::UNIT_X,
            "Wrist HUD lost the support-driven wrist orientation");
        close(attachedWrist * Vector3::UNIT_Y, actual * Vector3::UNIT_Y,
            "Wrist HUD used a different anatomical calibration");
        const Matrix4 former = actual * finalTarget.inverseAffine() * raw * gripToWrist;
        expect((former * Vector3::UNIT_X - actual * Vector3::UNIT_X).length() > .1f,
            "Support fixture fails to distinguish the former final-target denominator");
    }
}

void headAnchorTests() {
    const float units = 8.55f;
    const Vector3 nativeHead(-.004f * units, 1.852f * units, .067f * units);
    const Vector3 feet(100, 8, -200), reference(.2f, 1.7f, -.1f), head(.45f, 1.4f, -.5f);
    for (unsigned facing = 0; facing < 12; ++facing) {
        const Quaternion character(Radian(facing * .5235987756f), Vector3::UNIT_Y);
        Quaternion heading = character * Quaternion(Radian(3.1415926536f), Vector3::UNIT_Y);
        Vector3 trackedReference = reference;
        const Vector3 nativeWorld = feet + character * nativeHead;
        Vector3 origin = okvr_game::headTrackingOrigin(
            feet, character, nativeHead, heading, trackedReference, units);
        close(origin + heading * (reference * units), nativeWorld,
            "Neutral XR view discarded native head horizontal placement");
        const Vector3 before = origin + heading * (head * units);
        const Vector3 former =
            feet + Vector3(0, nativeHead.y, 0) + heading * ((head - reference) * units);
        expect((before - former).length() / units > .06f,
            "Head anchor fixture does not distinguish the former feet-axis camera");
        for (unsigned turn = 0; turn < 12; ++turn) {
            okvr_game::turnTrackingOrigin(heading, trackedReference, head, .5235987756f);
            origin = okvr_game::headTrackingOrigin(
                feet, character, nativeHead, heading, trackedReference, units);
            close(origin + heading * (head * units), before,
                "Native head placement moved the current-head snap pivot");
        }
        const Vector3 rebase(-40, 3, 80);
        const Vector3 shifted = okvr_game::headTrackingOrigin(
            feet + rebase, character, nativeHead, heading, trackedReference, units);
        close(
            shifted - origin, rebase, "Scene rebasing changed the measured native head placement");
    }
}

void postureAnchorTests() {
    // Recorded normal/sneaking geometry has both a height and lateral change.
    const Vector3 standing(-.004f, 1.852f, .064f), sneaking(.33f, 1.075f, .205f);
    for (unsigned scale = 0; scale < 3; ++scale) {
        const float units = scale == 0 ? 1.f : scale == 1 ? 8.55f : 30.f;
        const Vector3 stand = standing * units, sneak = sneaking * units;
        okvr_game::RigPostureAnchor anchor;
        anchor.capture(0, stand, 0);
        for (unsigned i = 0; i < 20; ++i) {
            expect(!anchor.sample(0, stand + Vector3(0, .03f, 0) * units, units, i * 100),
                "Same-stance head bob requested a native recenter");
            close(anchor.value(i * 100), stand,
                "Same-stance animation moved the native camera anchor");
        }
        // The stealth flag precedes native animation; it must not supply a height.
        expect(!anchor.sample(1, stand, units, 2000), "A posture flag alone changed the anchor");
        for (unsigned i = 0; i < 10; ++i)
            expect(!anchor.sample(1, stand, units, 2100 + i * 100),
                "Unchanged native geometry accepted as a posture transition");
        for (unsigned i = 0; i < 6; ++i) {
            const Vector3 bob(float(i) * .004f - .01f, float(i) * .02f - .05f, 0);
            expect(anchor.sample(1, sneak + bob * units, units, 3100 + i * 100) == (i == 5),
                "Measured sneak window did not settle once after bounded bob");
        }
        close(anchor.value(3600), stand, "Native posture blend jumped at its first sample");
        close(anchor.value(3750), (stand + sneak) * .5f,
            "Native posture blend did not interpolate the full vector");
        close(anchor.value(3900), sneak, "Measured sneak target lost native horizontal placement");
        close(anchor.target(), sneak, "Posture target differs from the measured native mean");
        expect(!anchor.sample(1, sneak + Vector3(.02f, .05f, -.01f) * units, units, 4000),
            "Same-sneak animation restarted anchor sampling");
        close(anchor.value(4000), sneak, "Sneak animation bob changed the committed native anchor");
        const Vector3 feet(10, 3, -20), reference(.2f, 1.7f, -.1f),
            physicalCrouch = reference + Vector3(0, -.4f, 0);
        const Quaternion character(Radian(.7f), Vector3::UNIT_Y),
            heading(Radian(2.3f), Vector3::UNIT_Y);
        const Vector3 before =
            okvr_game::headTrackingOrigin(feet, character, stand, heading, reference, units);
        const Vector3 after = okvr_game::headTrackingOrigin(
            feet, character, anchor.value(4000), heading, reference, units);
        close(after - before, character * (sneak - stand),
            "Native posture recentered physical XR motion");
        close(after + heading * (reference * units), feet + character * sneak,
            "Fixed HMD did not follow measured native posture");
        close(
            (after + heading * (physicalCrouch * units)) - (after + heading * (reference * units)),
            Vector3(0, -.4f, 0) * units,
            "Physical crouch was lost or counted twice during native sneak");
        expect(!anchor.sample(0, stand, units, 4100), "Returning posture skipped debounce");
        for (unsigned i = 0; i < 6; ++i)
            expect(anchor.sample(0, stand, units, 4600 + i * 100) == (i == 5),
                "Standing return did not settle from native geometry");
        close(anchor.value(5400), stand,
            "Standing return failed to restore the measured head vector");
    }
    okvr_game::RigPostureAnchor anchor;
    anchor.capture(0, standing, 0);
    anchor.sample(1, sneaking, 1, 100);
    for (unsigned i = 0; i < 6; ++i)
        anchor.sample(1, sneaking, 1, 600 + i * 100);
    // Reverse while <15cm into the blend. Admission uses the committed target,
    // avoiding a forever-stranded partial crouch after this quick reversal.
    expect((anchor.value(1150) - standing).length() < .15f,
        "Rapid reversal fixture started too late in the blend");
    anchor.sample(0, standing, 1, 1150);
    for (unsigned i = 0; i < 6; ++i)
        expect(anchor.sample(0, standing, 1, 1650 + i * 100) == (i == 5),
            "Interrupted posture blend stranded a partial native crouch");
    close(anchor.value(2450), standing, "Quick reverse failed to finish at standing");
    anchor.capture(0, standing, 0);
    anchor.sample(1, sneaking, 1, 100);
    for (unsigned i = 0; i < 3; ++i)
        anchor.sample(1, sneaking, 1, 600 + i * 100);
    expect(!anchor.sample(-1, sneaking, 1, 900), "Unsupported posture was measured");
    expect(!anchor.sample(1, sneaking, 1, 1000), "Unsupported interruption reused old samples");
    expect(!anchor.sample(1, sneaking, 1, 1500), "Single sample accepted a native posture");
    expect(!anchor.sample(1, sneaking, 1, 3000), "A stalled frame completed the posture window");
    expect(!anchor.sample(1, Vector3(0, std::numeric_limits<float>::quiet_NaN(), 0), 1, 3100),
        "Nonfinite posture sample was accepted");
    expect(!anchor.sample(1, Vector3(std::numeric_limits<float>::infinity(), 1, 0), 1, 3200),
        "Nonfinite horizontal posture sample was accepted");
    expect(!anchor.sample(1, sneaking, 0, 3300), "Invalid world scale was accepted");
    for (unsigned i = 0; i < 6; ++i)
        expect(anchor.sample(1, sneaking, 1, 3400 + i * 100) == (i == 5),
            "Valid measurements did not recover after sample rejection");
    close(
        anchor.value(4200), sneaking, "Rejected measurements contaminated the native posture mean");
    anchor.capture(0, standing, 0);
    anchor.sample(1, sneaking, 1, 100);
    for (unsigned i = 0; i < 10; ++i)
        expect(!anchor.sample(1, sneaking + Vector3(i % 2 ? .3f : 0, 0, 0), 1, 600 + i * 100),
            "Unsettled horizontal motion was committed as a posture");
    close(anchor.value(2000), standing, "Unsettled posture changed the active native anchor");
    anchor.capture(1, sneaking, 2100);
    close(anchor.value(2500), sneaking, "Replacement-body capture retained previous posture state");
    anchor.reset();
    close(anchor.value(3000), Vector3::ZERO, "Rig reset retained a previous posture target");
}

void eyeRegionTests() {
    std::vector<Vector3> geometry;
    std::vector<size_t> region;
    // An authored eyelid region may be duplicated at mesh/UV seams. Bounds
    // preserve its midpoint independently of the duplicated triangle counts.
    const Vector3 expected(.2f, 2.1f, .17f);
    for (unsigned i = 0; i < 16; ++i) {
        geometry.push_back(
            expected + Vector3(i & 1 ? .06f : -.06f, i & 2 ? .01f : -.01f, i & 4 ? .008f : -.008f));
        region.push_back(i);
    }
    geometry.push_back(Vector3(500, -300, 2)); // another body region is irrelevant
    Vector3 centre;
    expect(
        okvr_game::nativeEyeRegion(geometry, region, centre), "Valid authored eye region rejected");
    close(centre, expected, "Eye landmark ignored its final morphed native geometry");
    region.push_back(0);
    region.push_back(0);
    expect(
        okvr_game::nativeEyeRegion(geometry, region, centre), "Native seam duplication rejected");
    close(centre, expected, "Repeated seam vertices biased the eye midpoint");
    const Vector3 scale(1.2f, .8f, 1.3f), translation(2, 1, -4);
    for (size_t i = 0; i < geometry.size(); ++i)
        geometry[i] = geometry[i] * scale + translation;
    expect(okvr_game::nativeEyeRegion(geometry, region, centre),
        "Morphed eye-region proportions rejected");
    close(centre, expected * scale + translation,
        "Camera landmark substituted a stock fixed eye offset");
    Matrix4 bind, current;
    bind.makeTransform(
        Vector3(1, 2, 3), Vector3(.8f, 1.1f, .9f), Quaternion(Radian(.3f), Vector3::UNIT_Z));
    current.makeTransform(
        Vector3(-4, 2, 8), Vector3(1.2f, .8f, 1.1f), Quaternion(Radian(-.7f), Vector3::UNIT_Y));
    const Matrix4 nativeHeadSkin = current * bind.inverseAffine();
    close(nativeHeadSkin * centre, current * (bind.inverseAffine() * centre),
        "Authored eye region diverges from its native Head skin transform");
    const Vector3 accepted = centre;
    region.push_back(geometry.size());
    expect(!okvr_game::nativeEyeRegion(geometry, region, centre),
        "Out-of-range authored eye vertex accepted");
    close(centre, accepted, "Rejected eye region changed the last usable landmark");
    region.pop_back();
    geometry[0].z = std::numeric_limits<float>::infinity();
    expect(!okvr_game::nativeEyeRegion(geometry, region, centre),
        "Nonfinite native eye position accepted");
    geometry.assign(20, Vector3::ZERO);
    expect(!okvr_game::nativeEyeRegion(geometry, region, centre), "Collapsed eye region accepted");
}

int main() {
    visibilityTests();
    controllerWristTests();
    headAnchorTests();
    postureAnchorTests();
    eyeRegionTests();
    okvr_game::RigBodyIdentity baseline;
    int appearanceA, appearanceB, bodyA, bodyB, skeletonA, skeletonB;
    expect(!baseline.matches(&appearanceA, &bodyA, &skeletonA),
        "An uncaptured body must not reuse a previous eye baseline");
    baseline.assign(&appearanceA, &bodyA, &skeletonA);
    expect(baseline.matches(&appearanceA, &bodyA, &skeletonA),
        "Unchanged native identity must preserve its baseline during animation bob");
    expect(!baseline.matches(&appearanceB, &bodyA, &skeletonA),
        "Same-handle replacement appearance must invalidate the cached eye baseline");
    expect(!baseline.matches(&appearanceA, &bodyB, &skeletonA),
        "Same-handle replacement body must invalidate the cached eye baseline");
    expect(!baseline.matches(&appearanceA, &bodyA, &skeletonB),
        "Same-handle replacement skeleton must restart head-height settling");
    expect(!baseline.matches(&appearanceA, &bodyA, 0),
        "An absent native skeleton cannot preserve a valid baseline");
    baseline.assign(&appearanceB, &bodyB, &skeletonB);
    expect(baseline.matches(&appearanceB, &bodyB, &skeletonB)
            && !baseline.matches(&appearanceA, &bodyA, &skeletonA),
        "Committed replacement body must own the new baseline");
    baseline.reset();
    expect(!baseline.matches(&appearanceB, &bodyB, &skeletonB),
        "Rig shutdown must clear baseline identity");
    okvr_game::SnapTurnLatch turn;
    expect(!turn.update(.9f, true), "Initial held stick must not snap on activation");
    expect(!turn.update(0, true) && turn.update(.9f, true) == 1,
        "Neutral then fresh right deflection must snap once");
    expect(!turn.update(.9f, true) && !turn.update(-.9f, true),
        "Held or reversed deflection must not repeat a snap");
    expect(!turn.update(0, true) && turn.update(-.9f, true) == -1,
        "Neutral must rearm the opposite snap direction");
    turn.update(0, true);
    turn.update(0, false);
    expect(!turn.update(.9f, true),
        "Blocked-context recovery must not replay an already-deflected stick");
    expect(!turn.update(0, true) && !turn.update(.5f, true) && turn.update(.9f, true) == 1,
        "Fresh deflection beyond hysteresis after recovery must snap normally");
    turn.update(0, true);
    expect(!turn.update(std::numeric_limits<float>::quiet_NaN(), true) && !turn.update(.9f, true),
        "Invalid stick must disarm snapping until neutral returns");
    for (unsigned degrees = 15; degrees <= 45; degrees += 15) {
        const float angle = degrees * .01745329252f;
        expect(!turn.angle(0, true, degrees) && std::abs(turn.angle(1, true, degrees) + angle) < 1e-6f
                && !turn.angle(1, true, degrees), "A right snap must turn once by the chosen angle");
        expect(!turn.angle(0, true, degrees) && std::abs(turn.angle(-1, true, degrees) - angle) < 1e-6f,
            "Left snap did not mirror the chosen angle");
    }
    expect(!turn.angle(0, true, 30) && !turn.angle(1, true, 0) && !turn.angle(1, true, 30)
            && !turn.angle(0, true, 30) && !turn.angle(1, true, 360),
        "Off and invalid settings must disarm a held turn");
    for (unsigned side = 0; side < 2; ++side)
        for (int i = 0; i < 64; ++i) {
            const Quaternion basis(Radian(i * .071f), Vector3(1, 2, 3).normalisedCopy());
            const Vector3 forward = basis * Vector3(side ? 1.f : -1.f, 0, 0),
                          up = basis * Vector3::UNIT_Y;
            Quaternion calibration;
            expect(okvr_game::wristCalibration(forward, up, calibration),
                "Valid anatomical hand basis rejected");
            close(calibration * forward, Vector3::NEGATIVE_UNIT_Z,
                "Hand long axis does not follow grip forward");
            close(calibration * up, Vector3::UNIT_Y, "Hand back does not follow grip up");
        }
    Quaternion invalid;
    expect(!okvr_game::wristCalibration(Vector3::ZERO, Vector3::UNIT_Y, invalid),
        "Missing hand axis accepted");
    expect(!okvr_game::wristCalibration(Vector3::UNIT_Y, Vector3::UNIT_Y, invalid),
        "Collinear hand basis accepted");
    for (unsigned side = 0; side < 2; ++side)
        for (int i = 0; i < 128; ++i) {
            const Vector3 axis = Vector3(side ? 1.f : -1.f, 1, 2).normalisedCopy();
            const Quaternion base(Radian(.81f), Vector3::UNIT_Y);
            const Quaternion roll(Radian(.0490874f * i), axis);
            const Quaternion bend(Radian(.92f), axis.perpendicular().normalisedCopy());
            const Quaternion twist = okvr_game::forearmRoll(axis, base, bend * roll * base);
            close(twist * axis, axis, "Forearm turn moved the solved wrist");
            close(twist * Vector3::UNIT_X, roll * Vector3::UNIT_X,
                "Forearm turn left axial roll in the wrist");
        }
    close(okvr_game::forearmRoll(Vector3::UNIT_Z, Quaternion::IDENTITY,
              Quaternion(Radian(3.14159265f), Vector3::UNIT_Y))
            * Vector3::UNIT_X,
        Vector3::UNIT_X, "A degenerate swing invented an axial twist");
    okvr_game::ArmRoll history;
    for (int side = -1; side <= 1; side += 2) {
        history.reset();
        for (int i = 0; i <= 440; ++i) {
            const float a = side * std::min(i, 440 - i) * .0174532925f;
            const Quaternion q(Radian(a), Vector3::UNIT_X);
            const float angle = history.angle(Vector3::UNIT_X, (i & 1) ? -q : q);
            expect(std::abs(angle - a) < .0001f,
                "Axial roll jumped at a quaternion sign change or palm-up turn");
        }
    }
    {
        // Every corner of a skewed projection must fall inside the plain view.
        const float left = 1.4f, right = 1.1f, up = .9f, down = 1.3f;
        const float skewed[16] = {2 / (left + right), 0, (right - left) / (left + right), 0, 0,
            2 / (up + down), (up - down) / (up + down), 0, 0, 0, -1, -.1f, 0, 0, -1, 0};
        float fovy = 0, aspect = 0;
        expect(okvr_game::shadowView(skewed, fovy, aspect), "A headset projection was refused");
        const float y = std::tan(fovy * .5f), x = y * aspect;
        expect(std::abs(x - left) < 1e-4f && std::abs(y - down) < 1e-4f,
            "The shadow view does not just contain both sides");
        const float empty[16] = {};
        expect(!okvr_game::shadowView(empty, fovy, aspect), "An empty projection was accepted");
    }
    {
        // Within reach nothing moves; past it the hand still arrives.
        const Vector3 at(0, 1.4f, 0), bent(0, 1.15f, .05f), hand(0, 1.1f, -.2f);
        const float length = (bent - at).length() + (hand - bent).length();
        Vector3 before = at;
        for (int i = 0; i <= 200; ++i) {
            const float far = length * (.5f + i * .006f);
            const Vector3 goal = at + Vector3(.3f, -.4f, -1).normalisedCopy() * far;
            const Vector3 moved = okvr_game::reachingShoulder(at, bent, hand, goal),
                          shift = moved - at;
            if (far < length * .98f)
                close(moved, at, "An arm within reach moved its shoulder");
            expect((moved - before).length() < length * .0061f, "A reaching shoulder jumped");
            before = moved;
            Vector3 elbowAt, wristAt;
            expect(
                okvr_game::solveArm(moved, bent + shift, hand + shift, goal, 1, elbowAt, wristAt),
                "A long reach failed to solve");
            expect((wristAt - goal).length() < length * .0005f,
                "A hand within a leaning reach missed its controller");
        }
    }
    // An arm along a slanted axis, with a plate on one side of its elbow half.
    const Vector3 wristAt(1, 2, 3), along(Vector3(.3f, -.8f, .4f).normalisedCopy() * 2);
    okvr_game::ForearmShape forearm(wristAt, wristAt + along);
    const Vector3 ninety = along.normalisedCopy().crossProduct(forearm.zero);
    const auto around = [&](float way, float angle, float radius) {
        return wristAt + along * way
            + (forearm.zero * std::cos(angle) + ninety * std::sin(angle)) * radius;
    };
    for (int i = 0; i < 64; ++i)
        for (int j = 0; j <= 10; ++j)
            forearm.add(around(j * .1f, i * .0981748f, j == 0 || j == 9 || j == 10 ? .8f : .2f));
    forearm.add(around(.6f, 1.5707963f, .5f));
    forearm.add(around(.6f, 3.1415927f, 1.2f));
    expect(forearm.measured && std::abs(forearm.zero.dotProduct(along)) < .0001f,
        "The forearm's first direction does not lie across it");
    for (unsigned half = 0; half < 2; ++half)
        for (unsigned i = 0; i < OKVR_FOREARM_SECTORS; ++i)
            expect(std::abs(forearm.clearance[half][i] - (half && i == 4 ? .5f : .2f)) < .0001f,
                "A sleeve or plate was measured in the wrong place");
    expect(
        !okvr_game::ForearmShape(wristAt, wristAt).measured, "Two joints in one place are no arm");
    // Sweep reachable, nearly straight, beyond-reach and cross-body targets.
    for (unsigned side = 0; side < 2; ++side)
        for (int i = 0; i < 128; ++i) {
            const Vector3 shoulder(side ? .2f : -.2f, 1.4f, 0),
                oldElbow = shoulder + Vector3(side ? .18f : -.18f, -.24f, 0),
                oldWrist = oldElbow + Vector3(0, -.22f, -.18f);
            const float angle = i * .049f;
            Vector3 elbow, wrist;
            const Vector3 target =
                shoulder + Vector3(std::cos(angle) * .85f, std::sin(angle) * .4f, -.15f);
            expect(okvr_game::solveArm(shoulder, oldElbow, oldWrist, target, side, elbow, wrist),
                "Valid arm rejected");
            expect(std::abs((elbow - shoulder).length() - (oldElbow - shoulder).length()) < .0001f,
                "Upper arm stretched");
            expect(std::abs((wrist - elbow).length() - (oldWrist - oldElbow).length()) < .0001f,
                "Forearm stretched");
            const float reach = (oldElbow - shoulder).length() + (oldWrist - oldElbow).length();
            if ((target - shoulder).length() < reach - .001f)
                close(target, wrist, "Reachable wrist missed target");
        }
    Quaternion heading(Radian(.9f), Vector3::UNIT_Y);
    Vector3 reference(.2f, 1.7f, -.1f), head(.45f, 1.4f, -.5f);
    const Vector3 before = heading * (head - reference);
    for (int i = 0; i < 12; ++i) {
        okvr_game::turnTrackingOrigin(heading, reference, head, .5235987756f);
        close(heading * (head - reference), before, "Snap turn moved the current head");
    }
    for (float turned = -3; turned < 3; turned += .7f) {
        const Quaternion facing(Radian(1.1f), Vector3::UNIT_Y);
        const Quaternion view =
            Quaternion(Radian(turned), Vector3::UNIT_Y) * Quaternion(Radian(-.4f), Vector3::UNIT_X);
        Vector3 seen = okvr_game::headingTowards(facing, view) * (view * Vector3::NEGATIVE_UNIT_Z);
        seen.y = 0;
        seen.normalise();
        close(seen, facing * Vector3::UNIT_Z, "A new body does not look the way it faces");
    }
    Quaternion rotation = Quaternion::IDENTITY;
    Vector3 support;
    expect(okvr_game::supportGrip(Vector3::ZERO, Vector3(.025f, 0, -.3f), Vector3(0, 0, -.3f), .15f,
               rotation, support),
        "Nearby support grip rejected");
    close(support, rotation * Vector3(0, 0, -.3f), "Support hand detached from weapon");
    expect(!okvr_game::supportGrip(
               Vector3::ZERO, Vector3(2, 0, 0), Vector3(0, 0, -.3f), .15f, rotation, support),
        "Distant support grip accepted");
    Matrix4 stockWrist, stockWeapon, newWrist;
    stockWrist.makeTransform(
        Vector3(2, 3, -4), Vector3::UNIT_SCALE, Quaternion(Radian(.8f), Vector3::UNIT_Y));
    stockWeapon.makeTransform(
        Vector3(3, 2, -3), Vector3::UNIT_SCALE, Quaternion(Radian(.3f), Vector3::UNIT_X));
    newWrist.makeTransform(
        Vector3(-2, 2, 1), Vector3::UNIT_SCALE, Quaternion(Radian(-1), Vector3::UNIT_Z));
    const Matrix4 grip = stockWrist.inverseAffine() * stockWeapon, moved = newWrist * grip;
    close(moved * Vector3(.1f, 0, .3f), newWrist * (grip * Vector3(.1f, 0, .3f)),
        "Weapon and wrist use different pose chains");
    // A native item node keeps its authored scale after its position and
    // orientation follow the socket. Contact must use the visible rigid root.
    Matrix4 socket, published;
    const Vector3 itemPosition(3, 2, -4), itemScale(2, .5f, 3), center(.1f, .2f, .3f),
        half(.2f, .4f, 1.5f);
    const Quaternion itemRotation(Radian(.8f), Vector3::UNIT_Y);
    socket.makeTransform(itemPosition, Vector3::UNIT_SCALE, itemRotation);
    published.makeTransform(itemPosition, itemScale, itemRotation);
    Vector3 segmentStart, segmentEnd;
    okvr_game::weaponSegment(published, center, half, segmentStart, segmentEnd);
    close(segmentStart, published * Vector3(center.x, center.y, center.z - half.z),
        "Melee start disagrees with scaled native weapon root");
    close(segmentEnd, published * Vector3(center.x, center.y, center.z + half.z),
        "Melee end disagrees with scaled native weapon root");
    expect((segmentEnd - socket * Vector3(center.x, center.y, center.z + half.z)).length() > 1.f,
        "Scale fixture fails to distinguish the former socket-only contact segment");
    expect(std::abs((segmentEnd - segmentStart).length() - 9.f) < .0001f,
        "Scaled native blade length was lost");
    okvr_game::weaponSegment(published, center, Vector3(2, .3f, .4f), segmentStart, segmentEnd);
    close(segmentEnd, published * Vector3(center.x + 2, center.y, center.z),
        "Native weapon segment chose the wrong bound axis");
    std::cout << "Source-bound eye-region geometry, measured standing/sneak transitions, "
                 "independent physical crouch, full native head placement, body identity recovery, "
                 "head-only visibility, connected body skin, snap recovery, 128 wrist bases, "
                 "controller wrist references, 256 arm targets, current-head turns, support grip "
                 "and equipped-root transforms passed\n";
}
