// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/ui_interaction.hpp"
#include "okvr/ui_space.hpp"
#include "../src/game/ui_input.hpp"
#include <chrono>
#include <cstring>
#include <iostream>
#include <memory>
#include <limits>
#include <stdexcept>
#include <thread>
using namespace okvr;

namespace {
void require(bool pass, const char* message) {
    if (!pass)
        throw std::runtime_error(message);
}

int count(const UiPointerResult& r, UiEventKind kind, int value = -1) {
    int n = 0;
    for (const auto& e : r.events)
        if (e.kind == kind && (value < 0 || e.value == value))
            ++n;
    return n;
}

void assign(OkvrPose& out, Pose p) {
    out.position[0] = p.position.x;
    out.position[1] = p.position.y;
    out.position[2] = p.position.z;
    out.orientation[0] = p.orientation.x;
    out.orientation[1] = p.orientation.y;
    out.orientation[2] = p.orientation.z;
    out.orientation[3] = p.orientation.w;
}

bool near(Vec3 a, Vec3 b) {
    return std::abs(a.x - b.x) < .0001f && std::abs(a.y - b.y) < .0001f
        && std::abs(a.z - b.z) < .0001f;
}

void requirePose(Pose actual, Pose expected, const char* message) {
    require(near(actual.position, expected.position)
            && near(rotate(actual.orientation, {1, 0, 0}), rotate(expected.orientation, {1, 0, 0}))
            && near(rotate(actual.orientation, {0, 1, 0}), rotate(expected.orientation, {0, 1, 0})),
        message);
}

// Neutral grips are thumb-up. This turns the inside of a forearm to the sky.
Quat palmUp(unsigned hand) {
    return {0, 0, hand ? -.70710678f : .70710678f, .70710678f};
}

// Publishes a frame with every bracer done swinging.
void render(UiSpace& space, const OkvrGameState& game, const OkvrFrameInput& input) {
    space.syncRender(game, input);
    for (auto& pair : space.panels)
        if (pair.second.presented)
            pair.second.unfolded = 1;
    space.syncRender(game, input);
}

void publishRawWrist(UiSpace& space, OkvrGameState& game, OkvrFrameInput& input) {
    game.frameId = ++input.frameId;
    game.handControllerWrist[0] = game.handTarget[0] = game.handActual[0] = input.hands[0].grip;
    assign(game.elbowActual[0], compose(uiPose(input.hands[0].grip), {{0, 0, .3f}, {}}));
    render(space, game, input);
}

void wristRenderPublication() {
    UiSpace space{std::launch::deferred};
    OkvrGameState game{};
    OkvrFrameInput input{};
    game.size = sizeof(game);
    game.abi = OKVR_GAME_ABI;
    game.frameId = 31;
    game.ready = game.inGame = game.trackingOriginValid = 1;
    game.worldScale = 8.55f;
    assign(game.absoluteTrackingOrigin, {{1000, 20, -300}, yaw(.8f)});
    game.uiSurfaceCount = 2;
    game.uiSurfaces[0] = {17, OKVR_SURFACE_WRIST, 0, 550, 1280, 170, "HUD"};
    game.uiSurfaces[1] = {18, OKVR_SURFACE_WINDOW, 200, 100, 400, 500, "Inventory"};
    input.size = sizeof(input);
    input.abi = OKVR_GAME_ABI;
    input.frameId = game.frameId;
    input.width = 1280;
    input.height = 720;
    input.active = input.focused = 1;
    input.head.orientation[3] = 1;
    input.hands[0].tracked = 1;
    const Pose raw{{-.3f, 1.2f, -.4f}, yaw(.7f)},
        mount{{.063f, 0, .138f}, {0, .70710678f, 0, .70710678f}};
    // The native wrist's bind calibration differs from the controller axes.
    // Equal target/actual wrist poses must preserve the existing grip mount.
    const Pose target = compose(raw, {{}, {-.70710678f, 0, 0, .70710678f}});
    assign(input.hands[0].grip, raw);
    assign(game.handControllerWrist[0], target);
    assign(game.handTarget[0], target);
    assign(game.handActual[0], target);
    assign(game.elbowActual[0], compose(raw, {{0, 0, .3f}, {}}));
    assign(input.head, compose(compose(raw, mount), {{0, 0, .4f}, {}}));
    space.syncInteraction(game, input);
    require(!space.panels.at(17).surface.visible,
        "A new wrist panel must not accept interaction before any rendered publication");
    render(space, game, input);
    require(space.panels.at(17).surface.visible,
        "A valid same-frame solved wrist must render even without handsReady");
    const auto rawMount = compose(raw, mount);
    requirePose(space.panels.at(17).surface.pose, rawMount,
        "A matching native wrist must not reinterpret the mount in bone axes or world units");

    const Vec3 clamp{.2f, -.1f, .12f};
    Pose actual = target;
    actual.position = actual.position + clamp;
    assign(game.handActual[0], actual);
    assign(game.elbowActual[0], {uiPose(game.elbowActual[0]).position + clamp, {}});
    game.handReachClamp[0] = .25f;
    game.handsReady = 0;
    render(space, game, input);
    require(space.panels.at(17).surface.visible,
        "Reach-clamped publication must attach to the actual arm rather than hide by handsReady");
    requirePose(space.panels.at(17).surface.pose, {rawMount.position + clamp, rawMount.orientation},
        "Reach clamping must translate the calibrated wrist HUD onto the solved native arm");

    // A two-hand support target intentionally differs from the original
    // calibrated wrist. An exact solve (actual==target) must retain that shift.
    Pose supportTarget = target;
    supportTarget.position = supportTarget.position + Vec3{-.08f, .03f, .1f};
    const auto delta = yaw(1.5707963268f);
    supportTarget.orientation = multiply(delta, target.orientation);
    actual = supportTarget;
    game.supportGripReady = 1;
    assign(game.handTarget[0], supportTarget);
    assign(game.handActual[0], actual);
    assign(game.elbowActual[0],
        {actual.position + rotate(multiply(delta, raw.orientation), {0, 0, .3f}), {}});
    const Pose supported{actual.position + rotate(delta, rawMount.position - target.position),
        multiply(delta, rawMount.orientation)};
    assign(input.head, compose(supported, {{0, 0, .4f}, {}}));
    render(space, game, input);
    requirePose(space.panels.at(17).surface.pose, supported,
        "An exact support-grip solve must move and rotate the HUD onto the actual wrist using its "
        "original calibration");
    actual.position = actual.position + clamp;
    assign(game.handActual[0], actual);
    assign(game.elbowActual[0],
        {actual.position + rotate(multiply(delta, raw.orientation), {0, 0, .3f}), {}});
    const Pose corrected{supported.position + clamp, supported.orientation};
    assign(input.head, compose(corrected, {{0, 0, .4f}, {}}));
    render(space, game, input);
    requirePose(space.panels.at(17).surface.pose, corrected,
        "Reach clamping after support adjustment must preserve the supported calibrated HUD mount");
    const auto validGame = game;
    const auto validInput = input;
    auto hidden = [&](const OkvrGameState& source, const OkvrFrameInput& sample,
                      const char* message) {
        render(space, source, sample);
        require(!space.panels.count(17) || !space.panels.at(17).surface.visible, message);
        if (space.panels.count(17))
            requirePose(space.panels.at(17).surface.pose, Pose{},
                "Rejected wrist publication must clear its preceding mounted pose");
    };
    input.frameId++;
    input.hands[0].grip.position[0] += .5f;
    space.syncInteraction(game, input);
    require(space.panels.at(17).surface.visible,
        "Fresh interaction must retain the last visibly published wrist with prior menu state");
    requirePose(space.panels.at(17).surface.pose, corrected,
        "Fresh left grip motion cannot move the interactive surface away from its rendered wrist");
    input.hands[1].tracked = input.hands[1].aimTracked = 1;
    input.hands[1].grip.orientation[3] = 1;
    assign(input.hands[1].aim, compose(corrected, {{0, 0, .3f}, {}}));
    space.input(input, .011f);
    space.input(input, .011f);
    input.hands[1].trigger = 1;
    space.input(input, .011f);
    require(space.pointer.captured && input.uiTargetId == 17 && std::abs(space.pointer.x - 701) <= 2
            && std::abs(space.pointer.y - 214) <= 1
            && count(space.pointer, UiEventKind::Down, 0) == 1,
        "Fresh right aim must click the visible clamped HUD at its own center");
    input.hands[1].trigger = 0;
    space.input(input, .011f);
    const auto invisibleRawAim =
        compose(compose(uiPose(input.hands[0].grip), mount), {{0, 0, .3f}, {}});
    require(uiHit(space.panels.at(17).surface, invisibleRawAim) < 0,
        "The raw-grip fixture must point outside the visibly clamped HUD");
    assign(input.hands[1].aim, invisibleRawAim);
    space.input(input, .011f);
    input.hands[1].trigger = 1;
    space.input(input, .011f);
    require(!space.pointer.captured && !count(space.pointer, UiEventKind::Down),
        "The invisible raw-mounted HUD position must not receive a click");
    hidden(game, input, "Fresh interaction sync cannot authorize a stale wrist for render");
    require(space.panels.at(18).surface.visible,
        "Missing wrist lineage must not hide an independently anchored native window");
    space.syncInteraction(game, input);
    space.input(input, .011f);
    require(!space.panels.at(17).surface.visible && !space.pointer.captured,
        "Failed render publication must disable wrist interaction until a valid render recovers");
    game = validGame;
    input = validInput;
    render(space, game, input);
    requirePose(space.panels.at(17).surface.pose, corrected,
        "A matching publication must recover the wrist after a missing frame");
    for (unsigned source = 0; source < 5; ++source) {
        game = validGame;
        input = validInput;
        OkvrPose& pose = source == 0 ? game.handTarget[0]
            : source == 1            ? game.handActual[0]
            : source == 2            ? game.handControllerWrist[0]
            : source == 3            ? input.hands[0].grip
                                     : game.elbowActual[0];
        pose.orientation[0] = pose.orientation[1] = pose.orientation[2] = pose.orientation[3] = 0;
        hidden(game, input,
            "Missing final target, reference, solved wrist or raw grip must hide the current wrist "
            "overlay");
        game = validGame;
        input = validInput;
        OkvrPose& nonfinite = source == 0 ? game.handTarget[0]
            : source == 1                 ? game.handActual[0]
            : source == 2                 ? game.handControllerWrist[0]
            : source == 3                 ? input.hands[0].grip
                                          : game.elbowActual[0];
        nonfinite.position[1] = std::numeric_limits<float>::quiet_NaN();
        hidden(game, input,
            "Nonfinite final target, reference, solved wrist or raw grip must hide the current "
            "wrist overlay");
        game = validGame;
        input = validInput;
        OkvrPose& malformed = source == 0 ? game.handTarget[0]
            : source == 1                 ? game.handActual[0]
            : source == 2                 ? game.handControllerWrist[0]
            : source == 3                 ? input.hands[0].grip
                                          : game.elbowActual[0];
        malformed.orientation[3] = 2;
        hidden(game, input,
            "Malformed final target, reference, solved wrist or raw grip orientation must hide the "
            "current wrist overlay");
    }
    game = validGame;
    input = validInput;
    input.hands[0].tracked = 0;
    hidden(game, input, "Lost HUD-arm tracking must hide the solved wrist overlay");
    game = validGame;
    input = validInput;
    game.ready = 0;
    hidden(game, input, "An unready native publication must not render the wrist");
    game = validGame;
    input = validInput;
    game.abi++;
    hidden(game, input, "Mismatched native ABI must not authorize wrist publication");
    game = validGame;
    input = validInput;
    input.abi++;
    hidden(game, input, "Mismatched input ABI must not authorize wrist publication");
    game = validGame;
    input = validInput;
    game.size--;
    hidden(game, input, "Invalid native publication extent must hide the wrist");
    game = validGame;
    input = validInput;
    input.size--;
    hidden(game, input, "Invalid input extent must hide the wrist");
    game = validGame;
    input = validInput;
    game.frameId = input.frameId = 0;
    hidden(game, input, "Zero frame identifiers must not count as a matched wrist publication");
    game = validGame;
    input = validInput;
    game.loading = 1;
    hidden(game, input, "Loading must not retain a preceding solved wrist overlay");
    game = validGame;
    input = validInput;
    space.syncInteraction(game, input);
    render(space, game, input);
    space = UiSpace{};
    render(space, game, input);
    require(space.panels.empty(),
        "Renderer reset must clear the old mounted wrist and render sync must not recreate it");
    space.syncInteraction(game, input);
    render(space, game, input);
    requirePose(space.panels.at(17).surface.pose, corrected,
        "After reset a newly created panel must use its matching current publication");
}

struct GearFixture {
    UiSpace space;
    OkvrGameState game{};
    OkvrFrameInput input{};

    explicit GearFixture(std::launch work = std::launch::deferred) : space(work) {
        game.size = sizeof(game);
        game.abi = OKVR_GAME_ABI;
        game.ready = game.inGame = game.trackingOriginValid = 1;
        game.worldScale = 8;
        game.characterKey = {1, 2, 3, 4, 5};
        game.characterId = 1;
        assign(game.absoluteTrackingOrigin, {{100, 200, 300}, {}});
        game.uiSurfaceCount = 3;
        game.uiSurfaces[0] = {OKVR_WRIST_ID, OKVR_SURFACE_WRIST};
        game.uiSurfaces[1] = {OKVR_RIGHT_WRIST_ID, OKVR_SURFACE_WRIST};
        game.uiSurfaces[2] = {OKVR_BOOK_ID, OKVR_SURFACE_BOOK};
        input.size = sizeof(input);
        input.abi = OKVR_GAME_ABI;
        input.width = 1280;
        input.height = 720;
        input.active = input.focused = 1;
        assign(input.head, {{0, 1.65f, 0}, {}});
        for (unsigned i = 0; i < 2; ++i) {
            input.hands[i].tracked = input.hands[i].aimTracked = 1;
            assign(input.hands[i].grip, {{i ? .25f : -.25f, 1.f, -.4f}, {}});
            assign(input.hands[i].aim, {{10, 10, 10}, {}});
        }
        tick();
    }

    void tick() {
        space.syncInteraction(game, input);
        space.input(input, .02f);
        game.frameId = ++input.frameId;
        for (unsigned i = 0; i < 2; ++i) {
            game.handActual[i] = game.handTarget[i] = game.handControllerWrist[i] =
                input.hands[i].grip;
            assign(game.elbowActual[i], compose(uiPose(input.hands[i].grip), {{0, 0, .3f}, {}}));
        }
        render(space, game, input);
    }
};

void forearmBracer() {
    // Raised to be read: the fingers up, the inside of the arm to the eyes.
    const auto raised = [](unsigned hand) {
        return multiply(Quat{.57357644f, 0, 0, .81915204f}, palmUp(hand));
    };
    for (unsigned i = 0; i < 2; ++i) {
        GearFixture f;
        auto& arm = f.input.hands[i];
        auto& ray = f.input.hands[1 - i];
        const unsigned id = i ? OKVR_RIGHT_WRIST_ID : OKVR_WRIST_ID;
        const auto& panel = f.space.panels.at(id);
        const auto& surface = panel.surface;
        assign(arm.grip, {{0, 1.42f, -.53f}, {}});
        f.tick();
        require(!surface.visible, "The back of a forearm must show the game's own arm");
        assign(arm.grip, {{0, 1.42f, -.53f}, raised(i)});
        f.tick();
        require(uiSurfaceValid(surface) && panel.wristPublished,
            "Turning the forearm over must bring the bracer out");
        const Pose bare = surface.pose;
        const Vec3 out = rotate(bare.orientation, {0, 0, 1}), axis = rotate(raised(i), {0, 0, 1});
        const float lift = gearDot(out, bare.position - Vec3{0, 1.42f, -.53f});
        require(gearDot(out, rotate(raised(i), {i ? -1.f : 1.f, 0, 0})) > .999f
                && gearDot(rotate(bare.orientation, {i ? 1.f : -1.f, 0, 0}), axis) > .999f,
            "The bracer must lie along the inside of the forearm");
        // Sleeves lift it, and what is worn on the back of the arm does not.
        auto& worn = f.game.forearm[i];
        const auto measure = [&](float inside, float outside, float elbow) {
            worn.zero[0] = out.x;
            worn.zero[1] = out.y;
            worn.zero[2] = out.z;
            for (unsigned half = 0; half < 2; ++half)
                for (unsigned k = 0; k < OKVR_FOREARM_SECTORS; ++k)
                    worn.clearance[half][k] =
                        (k < 5 || k > 11 ? inside : outside) + (half ? elbow : 0);
            f.tick();
            return gearDot(out, surface.pose.position - Vec3{0, 1.42f, -.53f});
        };
        require(std::abs(measure(.05f, .05f, 0) - .053f) < .001f
                && std::abs(measure(.05f, .11f, 0) - .053f) < .001f
                && std::abs(measure(.08f, .05f, 0) - .083f) < .001f,
            "The bracer must rest on what is worn inside the forearm");
        require(measure(.04f, .04f, .03f) > .05f
                && gearDot(rotate(surface.pose.orientation, {0, 0, 1}), axis) < -.1f,
            "The bracer must follow an arm which thickens towards the elbow");
        const auto& bands = surface.bands;
        require(uiBandValid(bands[0]) && uiBandValid(bands[1])
                && std::abs(bands[0].size.z - .086f) < .001f
                && std::abs(bands[1].size.z - .146f) < .001f
                && std::abs(gearDot(axis, bands[1].pose.position - bands[0].pose.position)
                       - .5f * surface.widthMeters)
                    < .001f,
            "The straps did not fit both measured halves of the forearm");
        require(measure(.5f, .05f, 0) < .1f, "A flaring plate carried the bracer away");
        worn.zero[0] = std::numeric_limits<float>::quiet_NaN();
        f.tick();
        require(
            std::abs(gearDot(out, surface.pose.position - Vec3{0, 1.42f, -.53f}) - lift) < .001f,
            "An unmeasured arm must count as a bare one");
        // Half turned, as a pointing hand often is, it stays put away.
        assign(arm.grip,
            {{0, 1.42f, -.53f},
                multiply(Quat{.57357644f, 0, 0, .81915204f},
                    Quat{0, 0, i ? -.2588190f : .2588190f, .9659258f})});
        for (int k = 0; k < 12; ++k)
            f.tick();
        require(!surface.visible && !uiBandValid(bands[0]) && !uiBandValid(bands[1]),
            "A half turned arm must not trail its bracer or straps");
        f.game.weaponPresent = i;
        assign(arm.grip, {{0, 1.42f, -.53f}, raised(i)});
        f.tick();
        f.tick();
        require(surface.visible == !i, "A sword arm must keep its bracer folded");
        f.game.weaponPresent = 0;
        f.tick();
        f.tick();
        // The second key in reading order, with the forearm .3 m long.
        const Pose pack{{.400f * .213f, .076f * .213f, .25f}, {}},
            point = compose(surface.pose, pack);
        assign(arm.aim, point);
        f.tick();
        require(!f.space.pointer.hover, "A bracer accepted its own hand");
        assign(ray.aim, point);
        f.tick();
        require(f.space.pointer.hover && f.space.pointerHand == int(1 - i) && f.space.target == id,
            "Opposite ray missed the bracer");
        ray.trigger = 1;
        f.tick();
        require(f.input.wristAction == OKVR_PACK && f.input.gearHand == i && !f.input.uiEventCount,
            "The PACK key did not resolve on both hands");
        f.tick();
        require(!f.input.wristAction, "A sustained press repeated a wrist command");
        ray.trigger = 0;
        f.tick();
        assign(arm.grip, {{0, .95f, -.53f}, raised(i)});
        f.tick();
        require(surface.visible && !f.space.panels.at(id).wristPublished,
            "A lowered forearm lost its bracer or kept active controls");
        assign(ray.aim, compose(surface.pose, pack));
        f.tick();
        ray.trigger = 1;
        f.tick();
        require(!f.input.wristAction && !f.space.pointer.hover && surface.visible,
            "Dormant wrist button took a press or blinked off");
        ray.trigger = 0;
        assign(arm.grip, {{0, 1.42f, -.53f}, raised(i)});
        assign(ray.aim, point);
        f.tick();
        f.tick();
        ray.trigger = 1;
        f.tick();
        require(f.input.wristAction == OKVR_PACK,
            "Presenting a dormant wrist did not restore its controls");
        f.game.uiSurfaces[3] = {50, OKVR_SURFACE_PACK, 50, 25, 560, 460};
        f.game.uiSurfaceCount = 4;
        f.tick();
        require(
            f.space.panels.at(50).physical(), "The wrist PACK key must open physical inventory");
        arm.tracked = 0;
        f.tick();
        require(!surface.visible && !f.space.pointer.captured && !f.input.uiEventCount,
            "Tracking loss leaked a custom press");
    }
}

void bracerSwing() {
    GearFixture f;
    assign(f.input.hands[0].grip,
        {{0, 1.42f, -.53f}, multiply(Quat{.57357644f, 0, 0, .81915204f}, palmUp(0))});
    f.game.frameId = ++f.input.frameId;
    f.game.handActual[0] = f.game.handTarget[0] = f.game.handControllerWrist[0] =
        f.input.hands[0].grip;
    assign(f.game.elbowActual[0], compose(uiPose(f.input.hands[0].grip), {{0, 0, .3f}, {}}));
    const auto& panel = f.space.panels.at(OKVR_WRIST_ID);
    f.space.syncRender(f.game, f.input);
    require(panel.presented && !panel.surface.visible, "A bracer appeared without swinging out");
    bool felt = false;
    for (int i = 1; i <= 12; ++i) {
        f.space.input(f.input, .02f);
        felt |= f.space.felt == Feel::Buckled && f.space.feltHand == 0;
        f.space.syncRender(f.game, f.input);
        require(panel.surface.visible && panel.wristPublished == (panel.unfolded == 1)
                && felt == panel.wristPublished && (i < 12 || felt),
            "The bracer must snap open, be felt, and only then answer");
    }
}

void armedReach() {
    // A backswing squeezes at the shoulder and crosses the chest. With a
    // weapon out that hand must not fetch gear; the free hand still can.
    const Vec3 places[2] = {{.2f, 1.55f, .08f}, {.03f, 1.36f, -.06f}};
    for (unsigned armed = 0; armed < 2; ++armed)
        for (unsigned i = 0; i < 2; ++i)
            for (const Vec3& at : places) {
                GearFixture f;
                f.game.weaponPresent = armed;
                auto& arm = f.input.hands[i];
                assign(arm.grip, {{i ? at.x : -at.x, at.y, at.z}, {}});
                arm.squeeze = 1;
                f.tick();
                const bool opened =
                    f.space.felt != Feel::Nothing || f.input.wristAction == OKVR_PACK;
                require(opened == !(armed && i),
                    "A drawn weapon changed which hand can reach for gear");
            }
}

void portableGear() {
    for (unsigned i = 0; i < 2; ++i) {
        GearFixture f;
        auto& arm = f.input.hands[i];
        const float sign = i ? 1.f : -1.f;
        assign(arm.grip, {{.2f * sign, 1.55f, .08f}, {}});
        arm.squeeze = 1;
        f.tick();
        require(f.input.wristAction == OKVR_PACK && f.input.gearHand == i
                && f.space.felt == Feel::Leather && f.space.feltHand == i,
            "A fresh same-side shoulder grip must call inventory once");
        f.game.uiSurfaces[3] = {40, OKVR_SURFACE_PACK, 50, 25, 560, 460};
        f.game.uiSurfaceCount = 4;
        auto inventory = std::make_unique<OkvrPackState>();
        auto& data = *inventory;
        f.game.pack = &data;
        data.revision = 19;
        data.owner = f.game.characterKey;
        data.sectionCount = 3;
        data.itemCount = 2;
        data.sections[0] = {7, 1, 0, 1, 1, 1, 0, "hip"};
        data.sections[1] = {8, 10, 7, 0, 1, 0, 0, "main"};
        data.sections[2] = {4, 5, 6, 1, 1, 1, 0, "legs"};
        data.items[0] = {{2, 0, 0, 8, 7}, 0, 3, 0, 0, 7, 1, 1, 5, 0, "Iron Club"};
        data.items[1] = {{3, 0, 0, 9, 8}, 1, 6, 1, 3, 4, 4, 1, 6, 6, "Loincloth"};
        using namespace okvr_pack;
        require(check(data, 0, 1, 1, 9) == Fits && check(data, 0, 1, 2, 9) == Outside
                && check(data, 0, 1, 1, 3) == Occupied && check(data, 0, 2, 0, 0) == WrongSlot
                && check(data, 1, 1, 2, 4) == Fits && check(data, 1, 1, 1, 3) == Unchanged,
            "Inventory footprint, slot or self-overlap rules changed");
        f.tick();
        auto& pack = f.space.panels.at(40);
        require(!f.input.wristAction && pack.physical() && !pack.surface.visible && pack.layout
                && pack.layout->state.itemCount == 2,
            "A held shoulder grip opened the pack twice or put canvas over the eyes");
        f.space.syncInteraction(f.game, f.input);
        require(!pack.surface.visible, "A hidden pack became clickable at its default pin");
        assign(arm.grip, {{sign * .32f, 1.36f, -.55f}, {}});
        f.tick();
        require(pack.surface.visible && pack.surface.shape == Shape::Pack,
            "A pulled pack must emerge with pockets");
        const Pose hold = pack.surface.pose;
        arm.squeeze = 0;
        f.tick();
        f.tick();
        requirePose(
            pack.surface.pose, hold, "Releasing a pack must retain the last solved grip pose");
        auto& other = f.input.hands[1 - i];
        auto aimCell = [&](unsigned section, float x, float y) {
            for (const auto& bay : pack.layout->bays)
                if (bay.section == section) {
                    Vec3 point =
                        packPoint(bay.bounds.x + x * bay.pitch, bay.bounds.y + y * bay.pitch, 0);
                    assign(other.aim,
                        compose(hold,
                            {{point.x * pack.surface.widthMeters,
                                 point.y * pack.surface.heightMeters, .35f},
                                {}}));
                    f.tick();
                    return;
                }
            throw std::runtime_error("Missing inventory section");
        };
        auto lift = [&]() {
            aimCell(0, 3.5f, .5f);
            other.trigger = 1;
            f.tick();
            require(pack.physical() && f.space.loose.visible && f.space.loose.mesh
                    && !f.space.loose.mesh->empty() && !f.input.uiEventCount
                    && !f.input.packMove.revision,
                "Picking an object should only lift its mesh");
        };
        lift();
        aimCell(1, 4.5f, 4.5f);
        require(pack.surface.preview.mode == 3, "An occupied row should mark a blocked footprint");
        other.trigger = 0;
        f.tick();
        require(!f.input.packMove.revision && !f.space.loose.visible, "Invalid drop committed");
        lift();
        aimCell(1, 4.5f, 9.5f);
        require(pack.surface.preview.mode == 2, "A clear seven-cell row did not fit");
        other.trigger = 0;
        f.tick();
        auto move = f.input.packMove;
        require(!f.input.uiEventCount && validMove(data, move, data.owner) && move.x == 1
                && move.y == 9 && move.destination == 1,
            "A physical placement failed to request its exact native cells");
        okvr_game::UiShortcutContext live;
        live.available = live.world = true;
        require(
            okvr_game::packReleaseAllowed(f.input, live), "A genuine release must reach the game");
        auto stale = f.input;
        stale.hands[stale.gearHand].trigger = 1;
        require(!okvr_game::packReleaseAllowed(stale, live), "A held trigger passed as a release");
        stale = f.input;
        stale.hands[stale.gearHand].tracked = 0;
        require(
            !okvr_game::packReleaseAllowed(stale, live), "An untracked grip committed a release");
        stale = f.input;
        stale.uiTargetId = 0;
        require(!okvr_game::packReleaseAllowed(stale, live), "Missing pack window accepted");
        live.modal = true;
        require(!okvr_game::packReleaseAllowed(f.input, live), "Pack release accepted over modal");
        ++move.item.serial;
        require(!validMove(data, move, data.owner), "A stale item handle was accepted");
        f.tick();
        require(!f.input.packMove.revision, "A pack move was replayed");
        lift();
        aimCell(1, 3.5f, 1.5f);
        other.trigger = 0;
        other.aimTracked = 0;
        f.tick();
        require(!f.input.packMove.revision && !f.space.loose.visible,
            "A tracking cancellation became a drop");
        other.aimTracked = 1;
        f.tick();
        lift();
        aimCell(1, 3.5f, 1.5f);
        ++data.revision;
        other.trigger = 0;
        f.tick();
        require(!f.input.packMove.revision && !f.space.loose.visible,
            "Inventory changed during a drag");
        f.game.uiSurfaceCount = 3;
        f.tick();
        require(!f.space.panels.count(40), "Closed native inventory left its bag in the world");
    }
    GearFixture f;
    auto& left = f.input.hands[0];
    auto& right = f.input.hands[1];
    assign(left.grip, {{-.06f, 1.36f, -.14f}, {}});
    left.squeeze = 1;
    f.tick();
    f.tick();
    require(f.space.panels.count(OKVR_BOOK_ID) && !f.space.panels.at(OKVR_BOOK_ID).surface.visible,
        "Chest pull should prepare the book and clear the head before showing it");
    assign(left.grip, {{-.27f, 1.39f, -.51f}, {}});
    f.tick();
    left.squeeze = 0;
    f.tick();
    auto& book = f.space.panels.at(OKVR_BOOK_ID);
    require(uiSurfaceValid(book.surface) && book.surface.shape == Shape::Book,
        "The pulled manual is missing");
    auto press = [&](float u, float v) {
        assign(right.aim,
            compose(book.surface.pose,
                {{(u - .5f) * book.surface.widthMeters, (.5f - v) * book.surface.heightMeters,
                     .32f},
                    {}}));
        f.tick();
        right.trigger = 1;
        f.tick();
        right.trigger = 0;
        f.tick();
        require(!f.input.uiEventCount, "Book ink received a native mouse event");
    };
    require(book.art.page == SquadPage, "A new journal should open at the squad");
    for (unsigned tab = bookPages; tab-- > 0;) {
        press(.095f + tab * .162f, -.052f);
        require(book.art.page == tab, "Physical index tab chose the wrong spread");
    }
    press(.12f, .89f);
    require(book.art.page == HelpPage, "Back from the first spread should reach the last page");
    assign(left.aim, compose(book.surface.pose, {{-.18f, -.08f, .25f}, {}}));
    left.squeeze = 1;
    f.tick();
    require(f.space.manipulating() && f.space.pointerHand == 1,
        "Re-gripping the manual blocked the reading hand");
    const Pose before = book.surface.pose;
    left.grip.position[0] += .045f;
    f.tick();
    requirePose(book.surface.pose, {before.position + Vec3{.045f, 0, 0}, before.orientation},
        "The journal slipped");
    press(.095f, -.052f);
    require(!book.art.page && f.space.manipulating(), "Could not turn pages with the free hand");
    left.squeeze = 0;
    f.tick();
    press(.12f, .89f);
    require(book.art.page == HelpPage && !f.space.manipulating(),
        "Releasing a held journal lost the page");
    press(.12f, .89f);
    require(book.art.page == RigPage, "The rig spread precedes the help spread");
    auto option = [&](int column, int row) {
        press(column ? .75f : .25f, (rigTop + rigPitch * (row + .5f)) / bookHeight);
    };
    option(0, 0);
    require(book.art.rig.arms == 2, "Left and right bracer switches are coupled");
    option(0, 1);
    require(!book.art.rig.arms, "The right bracer could not be stowed");
    option(0, 2);
    require(book.carried, "Book carry did not latch");
    const Pose carried = book.surface.pose;
    f.game.absoluteTrackingOrigin.position[0] += 5;
    f.tick();
    requirePose(book.surface.pose, carried, "A carried book was left at the previous world pin");
    option(1, 0);
    require(!book.carried && book.art.rig.reach == 2,
        "Reach control did not recall the book to a farther pin");
    const Pose recalled = book.surface.pose;
    option(1, 1);
    require(book.art.rig.height == 2 && book.surface.pose.position.y > recalled.position.y + .13f,
        "Desk height did not advance");
    for (unsigned angle : {45u, 0u, 15u, 30u}) {
        option(1, 2);
        require(book.art.rig.snapDegrees == angle && f.input.snapDegrees == angle,
            "The turn setting did not reach gameplay");
    }
    option(1, 3);
    require(book.art.rig.vignette == 1, "The light vignette is unreachable");
    option(0, 4);
    require(!book.art.rig.vibration, "Vibration was not silenced");
    for (float width : {.76f, .53f, .65f}) {
        option(0, 3);
        require(std::abs(book.surface.widthMeters - width) < .001f,
            "The new reading size did not take effect");
    }
    press(.89f, .07f);
    require(!f.space.panels.count(OKVR_BOOK_ID) && !f.space.pointer.captured,
        "Stowing a book left an invisible capture");
    assign(left.grip, {{-.065f, 1.39f, -.13f}, {}});
    left.squeeze = 1;
    f.input.focused = 0;
    f.tick();
    f.input.focused = 1;
    f.tick();
    f.tick();
    require(
        !f.space.panels.count(OKVR_BOOK_ID), "Held grip replayed a chest pull across focus loss");
    GearFixture shell;
    auto& hand = shell.input.hands[1];
    shell.game.uiSurfaces[3] = {41, OKVR_SURFACE_PACK, 60, 50, 520, 500};
    shell.game.uiSurfaceCount = 4;
    shell.tick();
    auto& bag = shell.space.panels.at(41);
    // A ray pointed at the leather loop may move the bag but may not
    // operate a native control behind it.
    const Pose strap = compose(bag.surface.pose,
        {{bag.surface.widthMeters * 365.f / packWidth, bag.surface.heightMeters * .752f, .31f},
            {}});
    assign(hand.aim, strap);
    assign(hand.grip, strap);
    require(uiHit(bag.surface, strap) < 0 && uiHit(bag.surface, strap, true) > 0,
        "Pack handle must be solid and grabbable");
    shell.tick();
    hand.trigger = 1;
    shell.tick();
    require(!shell.input.uiEventCount && shell.input.uiInteractionActive,
        "Handle click reached a game action");
    hand.trigger = 0;
    shell.tick();
    hand.squeeze = 1;
    shell.tick();
    require(shell.space.manipulating(), "Grip missed the pack handle");
    hand.stickY = 1;
    hand.primary = 1;
    shell.tick();
    require(bag.zoom > 1 && bag.carried && shell.space.felt == Feel::Buckled,
        "Resizing or carry toggle failed while holding the handle");
    shell.tick();
    require(bag.carried && shell.space.felt != Feel::Loosened, "Held primary toggled carry twice");
    hand.primary = 0;
    hand.squeeze = 0;
    shell.tick();
    require(!shell.space.manipulating(), "Handle remained gripped after release");
}

void handPacking() {
    for (unsigned hand = 0; hand < 2; ++hand) {
        GearFixture f;
        auto inventory = std::make_unique<OkvrPackState>();
        auto& p = *inventory;
        f.game.pack = &p;
        p.owner = f.game.characterKey;
        p.revision = 12;
        p.sectionCount = 2;
        p.itemCount = 1;
        p.sections[0] = {8, 10, 7, 0, 1, 0, 0, "main"};
        p.sections[1] = {8, 8, 7, 0, 1, 0, 1, "backpack_content"};
        p.items[0] = {{1, 0, 0, 36, 1}, 1, 3, 0, 0, 3, 2, 1, 7, 7, "Fabric"};
        f.game.uiSurfaces[3] = {41, OKVR_SURFACE_PACK, 60, 50, 520, 500};
        f.game.uiSurfaceCount = 4;
        f.tick();
        auto& bag = f.space.panels.at(41);
        auto& h = f.input.hands[hand];
        auto pinch = [&](float u, float v, float away) {
            const auto& s = bag.surface;
            auto at = packPoint(u, v, away * packWidth / s.widthMeters);
            const auto point = compose(s.pose,
                {{at.x * s.widthMeters, at.y * s.heightMeters, at.z * s.widthMeters}, yaw(1.2f)});
            const Vec3 offset{hand ? -.045f : .045f, .006f, -.12f};
            const Pose g{point.position - rotate(point.orientation, offset), point.orientation};
            assign(h.grip, g);
            // Intentionally aim at open air. Only the physical fingers can lift.
            assign(h.aim, {{1.5f, 2.5f, .1f}, yaw(1.7f)});
            f.tick();
        };
        pinch(925, 253, .08f);
        require(!bag.surface.contactHand && !f.space.pointer.hover,
            "Hand in free space selected an item");
        pinch(925, 253, .016f);
        require(bag.surface.contactHand == 1 + hand && bag.art.item == 0 && f.space.pointer.hover,
            "Contact with the bundle did not find the item");
        h.trigger = 1;
        f.tick();
        require(
            f.space.loose.visible && f.input.packHeldMask == (1u << hand), "Direct lift failed");
        pinch(224.5f, 212, .015f);
        require(bag.surface.contactHand == 1 + hand && bag.surface.preview.mode == 2,
            "Contact missed the angled lining");
        h.trigger = 0;
        f.tick();
        require(okvr_pack::validMove(p, f.input.packMove, p.owner)
                && f.input.packMove.destination == 0 && f.input.packMove.x == 1
                && !f.input.packMove.y,
            "A hand release changed the covered cells");
        pinch(925, 253, .016f);
        h.trigger = 1;
        f.tick();
        pinch(224.5f, 212, .18f);
        require(f.space.loose.visible && !f.space.pointer.hover && !bag.surface.preview.mode,
            "Retracting the item left a live contact");
        // A valid distance ray now points at free cells. A direct grab may
        // still be cancelled by letting go out of reach.
        const auto aim = compose(bag.surface.pose, {{.075f, 0, .27f}, {}});
        assign(h.aim, aim);
        h.trigger = 0;
        f.tick();
        require(!f.input.packMove.revision && !f.space.loose.visible,
            "Contact changed into a remote release");
        pinch(925, 253, .016f);
        h.trigger = 1;
        f.tick();
        pinch(224.5f, 212, .015f);
        h.tracked = 0;
        h.trigger = 0;
        f.tick();
        require(!f.input.packMove.revision && !f.space.loose.visible && !bag.surface.contactHand,
            "Lost contact retained a placement");
        h.tracked = 1;
        pinch(925, 253, .18f);
        // Steady a previously pinned bag with the other hand. Neither
        // controller ray is aimed at the bag during this entire transfer.
        const auto pinned = bag.surface.pose;
        const unsigned side = 1 - hand;
        const auto loop = packLoop(side, .375f);
        const auto at = packPoint(loop.x, loop.y, loop.z);
        const float width = bag.surface.widthMeters;
        Pose palm = compose(
            pinned, {{at.x * width, at.y * bag.surface.heightMeters, at.z * width}, yaw(1.46f)});
        palm.position =
            palm.position - rotate(palm.orientation, {side ? -.045f : .045f, .006f, -.12f});
        auto& support = f.input.hands[side];
        assign(support.grip, palm);
        f.tick();
        support.squeeze = 1;
        f.tick();
        require(f.space.manipulating() && f.space.pointerHand == int(hand) && bag.surface.visible,
            "A sideways palm could not grip the sewn loop");
        requirePose(bag.surface.pose, pinned, "Re-gripping the loop shifted the bag");
        pinch(925, 253, .016f);
        h.trigger = 1;
        f.tick();
        require(f.space.loose.visible && f.input.packHeldMask == (1u << hand),
            "Support blocked the free hand");
        // Shift both hands in one frame. A stale hit plane would select
        // different cells from the ones under the item's new position.
        const Vec3 shift{.084f, .019f, .026f};
        palm.position = palm.position + shift;
        assign(support.grip, palm);
        const auto dst = packPoint(224.5f, 212, .015f * packWidth / width);
        Pose place = compose(
            pinned, {{dst.x * width, dst.y * bag.surface.heightMeters, dst.z * width}, yaw(1.2f)});
        place.position = place.position + shift
            - rotate(place.orientation, {hand ? -.045f : .045f, .006f, -.12f});
        assign(h.grip, place);
        h.trigger = 0;
        f.tick();
        requirePose(bag.surface.pose, {pinned.position + shift, pinned.orientation},
            "Support slipped away from the loop");
        require(okvr_pack::validMove(p, f.input.packMove, p.owner) && f.input.gearHand == hand
                && f.input.packMove.destination == 0 && f.input.packMove.x == 1
                && !f.input.packMove.y,
            "The destination did not follow the hand holding the bag");
        pinch(925, 253, .016f);
        h.trigger = 1;
        f.tick();
        pinch(224.5f, 212, .015f);
        require(f.space.loose.visible && bag.surface.preview.mode == 2,
            "A second supported lift failed");
        support.tracked = 0;
        h.trigger = 0;
        f.tick();
        require(!f.input.packMove.revision && !f.space.manipulating(),
            "Tracking loss on the loop committed a drop");
        support.tracked = 1;
        f.tick();
        require(!f.space.manipulating(), "Held support grip replayed on recovery");
    }
}

void packingAcrossFlaps() {
    // No free space to park the club. Transfer it directly from the
    // backpack to the hip, keeping its original pickup pose and size.
    for (unsigned hand = 0; hand < 2; ++hand) {
        GearFixture f;
        auto inventory = std::make_unique<OkvrPackState>();
        auto& p = *inventory;
        f.game.pack = &p;
        p.owner = f.game.characterKey;
        p.revision = 41;
        p.sectionCount = 3;
        p.itemCount = 2;
        p.sections[0] = {8, 10, 7, 0, 1, 0, 0, "main"};
        p.sections[1] = {8, 8, 7, 0, 1, 0, 1, "backpack_content"};
        p.sections[2] = {7, 1, 0, 1, 1, 1, 0, "hip"};
        p.items[0] = {{1, 0, 0, 36, 1}, 1, 7, 0, 0, 7, 1, 1, 5, 0, "Iron Club"};
        p.items[1] = {{1, 0, 0, 42, 2}, 0, 3, 0, 0, 8, 10, 1, 1, 7, "Full lining"};
        f.game.uiSurfaces[3] = {41, OKVR_SURFACE_PACK, 60, 50, 520, 500};
        f.game.uiSurfaceCount = 4;
        f.tick();
        auto& bag = f.space.panels.at(41);
        auto& h = f.input.hands[hand];
        auto aim = [&](float u, float v) {
            const auto q = packPoint(u, v, 0);
            const auto& s = bag.surface;
            assign(h.aim, compose(s.pose, {{q.x * s.widthMeters, q.y * s.heightMeters, .4f}, {}}));
            f.tick();
        };
        aim(1125, 203);
        h.trigger = 1;
        f.tick();
        require(
            f.space.loose.visible && bag.layout->lifted == 0, "Could not lift club from backpack");
        const auto piece = f.space.loose;
        aim(500, 998);
        for (int i = 0; i < 14; ++i)
            f.tick();
        require(bag.layout->page == 0 && bag.art.hover == Next && bag.surface.preview.mode == 1,
            "A passing ray turned the equipment flap");
        aim(1130, 620);
        aim(500, 998);
        for (int i = 0; i < 16; ++i)
            f.tick();
        require(bag.layout->page == 0, "Leaving the tab did not reset dwell");
        for (int i = 0; i < 60; ++i)
            f.tick();
        require(bag.layout->page == 1 && f.space.loose.visible
                && piece.widthMeters == f.space.loose.widthMeters
                && piece.mesh->size() == f.space.loose.mesh->size()
                && f.input.packHeldMask == (1u << hand) && !f.input.packMove.revision
                && !f.input.uiEventCount,
            "Turning a flap repeated, resized or dropped the object");
        requirePose(f.space.loose.pose, piece.pose, "Turning a flap changed the grip");
        aim(239, 252);
        require(bag.surface.preview.mode == 2, "Hip slot failed to register the held club");
        h.trigger = 0;
        f.tick();
        const auto& m = f.input.packMove;
        require(okvr_pack::validMove(p, m, p.owner) && m.destination == 2 && m.x == 0 && m.y == 0
                && m.index == 0 && !f.space.loose.visible,
            "Direct backpack-to-hip placement lost");
        // Simulate the native publication, then go the other way. A
        // release on the tab itself must never place or lose the club.
        p.items[0].section = 2;
        ++p.revision;
        f.tick();
        aim(239, 252);
        h.trigger = 1;
        f.tick();
        aim(500, 998);
        for (int i = 0; i < 28; ++i)
            f.tick();
        require(bag.layout->page == 0 && f.space.loose.visible, "Could not return to the bag");
        h.trigger = 0;
        f.tick();
        require(!f.input.packMove.revision && !f.space.loose.visible,
            "Releasing on a tab changed the inventory");
    }
}

void angledPacking() {
    // The second member of the loaded builder fixture carries these two
    // shapes. The ray through the same lining position must register the
    // same rectangle before and after moving the much thicker bundle.
    GearFixture f;
    auto inventory = std::make_unique<OkvrPackState>();
    auto& p = *inventory;
    f.game.pack = &p;
    p.owner = f.game.characterKey;
    p.revision = 7;
    p.sectionCount = 2;
    p.itemCount = 2;
    p.sections[0] = {8, 10, 7, 0, 1, 0, 0, "main"};
    p.sections[1] = {8, 8, 7, 0, 1, 0, 1, "backpack_content"};
    p.items[0] = {{1, 0, 0, 36, 1}, 1, 3, 0, 6, 3, 2, 1, 2, 7, "Fabric"};
    p.items[1] = {{1, 0, 0, 42, 2}, 0, 3, 0, 0, 6, 3, 1, 1, 7, "Bundle"};
    f.game.uiSurfaces[3] = {41, OKVR_SURFACE_PACK, 60, 50, 520, 500};
    f.game.uiSurfaceCount = 4;
    f.tick();
    auto& bag = f.space.panels.at(41);
    auto& h = f.input.hands[1];
    auto point = [&](float x, float y) {
        auto& s = bag.surface;
        Vec3 target = packPoint(x, y, 0);
        target = compose(s.pose,
            {{target.x * s.widthMeters, target.y * s.heightMeters, target.z * s.widthMeters},
                {}}).position;
        Vec3 d{-.093f, .086f, -.229f};
        const Vec3 origin = target - d;
        d = d * (1 / length(d));
        const float a = 1 / std::sqrt(2 * (1 - d.z));
        Pose aim{origin, {d.y * a, -d.x * a, 0, (1 - d.z) * a}};
        assign(h.grip, aim);
        assign(h.aim, aim);
        f.tick();
    };
    for (int attempt = 0; attempt < 2; ++attempt) {
        point(925, 853);
        h.trigger = 1;
        f.tick();
        f.tick();
        require(bag.surface.preview.mode == 1 && f.input.packHeldMask == 2,
            "An angled lift shifted the source cell");
        const auto width = f.space.loose.widthMeters;
        point(224.5f, 212);
        const auto& r = bag.surface.preview;
        require(r.left == 112 && r.top == 137 && r.right == 337 && r.bottom == 287
                && r.mode == (attempt ? 2 : 3),
            "The same angle must give the same fabric footprint against the full and empty lining");
        require(width == f.space.loose.widthMeters, "Piece resized in hand over a new cell pitch");
        h.trigger = 0;
        f.tick();
        if (!attempt) {
            require(!f.input.packMove.revision, "Fabric displaced the bundle");
            p.itemCount = 1;
            ++p.revision;
            f.tick();
        } else
            require(f.input.packMove.revision == 8 && f.input.packMove.destination == 0
                    && f.input.packMove.x == 1 && f.input.packMove.y == 0,
                "Open lining rejected fabric");
    }
}

void inactiveHandRecovery() {
    // The right ray stays enabled throughout left-hand loss. The single
    // UiPointer activation gate therefore cannot supply left recovery safety.
    for (unsigned invalid = 0; invalid < 2; ++invalid)
        for (unsigned action = 0; action < 4; ++action) {
            UiSpace space{std::launch::deferred};
            OkvrGameState game{};
            OkvrFrameInput input{};
            game.inGame = game.trackingOriginValid = 1;
            game.worldScale = 1;
            game.absoluteTrackingOrigin.orientation[3] = 1;
            game.uiSurfaceCount = 1;
            game.uiSurfaces[0] = {30, OKVR_SURFACE_WINDOW, 200, 100, 400, 500, "Recovery"};
            input.width = 1280;
            input.height = 720;
            input.active = input.focused = 1;
            input.head.orientation[3] = 1;
            space.syncInteraction(game, input);
            const auto aim = compose(space.panels.at(30).surface.pose, {{0, 0, .5f}, {}});
            for (auto& hand : input.hands) {
                hand.tracked = hand.aimTracked = 1;
                assign(hand.aim, aim);
                assign(hand.grip, aim);
            }
            space.input(input, .011f);
            require(space.pointerHand == 1 && space.pointer.hover,
                "Recovery fixture must begin with the valid right ray owning the window");
            auto& left = input.hands[0];
            if (invalid == 0)
                left.tracked = left.aimTracked = 0;
            else
                left.grip.position[0] = left.aim.position[0] =
                    std::numeric_limits<float>::quiet_NaN();
            space.input(input, .011f);
            left.tracked = left.aimTracked = 1;
            assign(left.aim, aim);
            assign(left.grip, aim);
            auto press = [&]() {
                if (action == 0)
                    left.trigger = 1;
                else if (action == 1)
                    left.primary = 1;
                else if (action == 2)
                    left.select = 1;
                else
                    left.squeeze = 1;
            };
            press();
            space.input(input, .011f);
            space.input(input, .011f);
            require(space.pointerHand == 1 && !space.pointer.captured && !space.manipulating()
                    && !count(space.pointer, UiEventKind::Down),
                "Inactive hand recovery with a held trigger, primary, select or grip must not take "
                "ownership or replay an action");
            input.hands[1].trigger = 1;
            space.input(input, .011f);
            require(space.pointerHand == 1 && space.pointer.captured
                    && count(space.pointer, UiEventKind::Down, 0) == 1,
                "A held recovering left hand must not block a fresh valid right click");
            input.hands[1].trigger = 0;
            space.input(input, .011f);
            left.trigger = left.squeeze = 0;
            left.primary = left.select = 0;
            space.input(input, .011f);
            press();
            space.input(input, .011f);
            require(space.pointerHand == 0,
                "A tracked neutral sample must restore fresh same-frame left takeover");
            if (action == 3)
                require(space.manipulating(),
                    "A grip after tracked neutral recovery must grab the window on the same frame");
            else
                require(space.pointer.captured
                        && count(space.pointer, UiEventKind::Down, action == 1 ? 1 : 0) == 1,
                    "A trigger, primary or select after tracked neutral recovery must click on the "
                    "same takeover frame");
        }
}

// A grab made before the hand was last drawn still follows the controller.
void grabWithoutContact() {
    GearFixture f;
    auto& hand = f.input.hands[1];
    f.input.hands[0].secondary = 1;
    f.tick();
    f.input.hands[0].secondary = 0;
    f.tick();
    const auto& book = f.space.panels.at(OKVR_BOOK_ID);
    assign(hand.aim, compose(book.surface.pose, {{0, 0, .35f}, {}}));
    f.tick();
    f.input.frameId += 5;
    hand.squeeze = 1;
    f.tick();
    require(f.space.manipulating(), "The journal was not grabbed");
    hand.primary = 1;
    f.tick();
    require(book.carried && f.space.felt == Feel::Buckled, "A held journal cannot be carried");
    f.tick();
    require(book.carried && f.space.felt != Feel::Loosened, "One press toggled carrying twice");
}

// Workers finish whenever they do. Meanwhile an item may never vanish, nor be
// in the hand and in the bag at once.
void modelsArriveLate() {
    GearFixture f(std::launch::async);
    OkvrPackState p{};
    f.game.pack = &p;
    p.owner = f.game.characterKey;
    p.revision = 41;
    p.sectionCount = p.itemCount = 1;
    p.sections[0] = {8, 10, 7, 0, 1, 0, 0, "main"};
    p.items[0] = {{1, 0, 0, 36, 1}, 0, 1, 0, 0, 7, 1, 1, 5, 0, "Iron Club"};
    f.game.uiSurfaces[3] = {41, OKVR_SURFACE_PACK, 60, 50, 520, 500};
    f.game.uiSurfaceCount = 4;
    const auto tickUntil = [&](auto done, const char* message) {
        for (int i = 0; i < 2000; ++i) {
            f.tick();
            const auto& bag = f.space.panels.at(41);
            require(bag.surface.visible == bool(bag.model), "An unfinished bag was shown");
            if (bag.model)
                require(f.space.loose.visible == bool(bag.model->loose),
                    "An item was shown twice, or not at all");
            if (done(bag))
                return;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        require(false, message);
    };
    const auto current = [](const UiSpace::Panel& bag) {
        return bag.model && bag.model->layout == bag.layout;
    };
    tickUntil(current, "The bag was never finished");
    auto& bag = f.space.panels.at(41);
    auto& hand = f.input.hands[1];
    const auto& bay = bag.layout->bays.front();
    const Vec3 at = packPoint(bay.bounds.x + 3.5f * bay.pitch, bay.bounds.y + .5f * bay.pitch, 0);
    const auto& s = bag.surface;
    assign(hand.aim, compose(s.pose, {{at.x * s.widthMeters, at.y * s.heightMeters, .4f}, {}}));
    f.tick();
    hand.trigger = 1;
    f.tick();
    require(bag.layout->lifted == 0, "The hand had to wait for the model");
    tickUntil(current, "The lifted item never reached the hand");
    require(f.space.loose.visible, "The lifted item is not in the hand");
    hand.trigger = 0;
    f.tick();
    require(bag.layout->lifted == -1, "Letting go had to wait for the model");
    ++p.revision;
    tickUntil(current, "The item never returned to the bag");
    require(!f.space.loose.visible, "The item stayed in the hand");
}

// Everything a finger can do on the squad spread.
struct SquadFixture : GearFixture {
    std::unique_ptr<OkvrRosterState> roster = std::make_unique<OkvrRosterState>();
    okvr_game::UiShortcutContext native;

    SquadFixture() {
        native.available = native.world = true;
        game.roster = roster.get();
        roster->revision = roster->company = 3;
        roster->owner = game.characterKey;
        roster->squadLimit = 10;
        roster->squadRoom = 9;
        roster->squadCount = 2;
        roster->memberCount = 10;
        for (unsigned i = 0; i < 10; ++i) {
            roster->members[i].key = {1, 0, 0, 100 + i, 200 + i};
            roster->members[i].squad = i < 8 ? 0 : 1;
        }
        roster->members[2].key = game.characterKey;
        tick();
        input.hands[0].secondary = 1;
        tick();
        tick();
        input.hands[0].secondary = 0;
        tick();
        require(book().art.page == SquadPage, "The journal did not open at the squad");
    }

    UiSpace::Panel& book() { return space.panels.at(OKVR_BOOK_ID); }

    const SquadView& view() { return book().art.company; }

    OkvrSquadRequest point(int x, int y) {
        const auto& s = book().surface;
        assign(input.hands[1].aim,
            compose(s.pose,
                {{((x + .5f) / bookWidth - .5f) * s.widthMeters,
                     (.5f - (y + .5f) / bookHeight) * s.heightMeters, .35f},
                    {}}));
        tick();
        return input.squadRequest;
    }

    OkvrSquadRequest point(const SlateBox& box) { return point(box.x + 90, box.y + box.h / 2); }

    OkvrSquadRequest press() {
        input.hands[1].trigger = 1;
        tick();
        return input.squadRequest;
    }

    OkvrSquadRequest letGo() {
        input.hands[1].trigger = 0;
        tick();
        return input.squadRequest;
    }

    // What the game would be asked by touching this once.
    OkvrSquadRequest touch(const SlateBox& box) {
        point(box);
        const auto request = press();
        if (request.act)
            require(okvr_game::squadRequestAllowed(input, native), "A squad key was refused");
        const auto released = letGo();
        return request.act ? request : released;
    }

    OkvrSquadRequest drag(const SlateBox& from, const SlateBox& to) {
        point(from);
        press();
        require(!point(to).act, "A plate still in the hand already moved somebody");
        return letGo();
    }

    static bool marks(const OkvrSquadRequest& request, std::initializer_list<unsigned> who) {
        Marks wanted, sent;
        for (const unsigned i : who)
            wanted.set(i);
        for (unsigned i = 0; i < sent.size(); ++i)
            sent[i] = request.members[i / 32] >> i % 32 & 1;
        return wanted == sent;
    }
};

void soloJournal() {
    SquadFixture f;
    f.roster->members[0].key = f.game.characterKey;
    f.roster->squadCount = f.roster->memberCount = 1;
    ++f.roster->company;
    ++f.roster->revision;
    f.tick();
    f.tick();
    require(f.view().solo(), "The lone owner did not get the travel page");
    const auto hit = [&](const SlateBox& b) {
        return bookHit(b.x + b.w / 2, b.y + b.h / 2, SquadPage, f.view());
    };
    require(hit(mapCardBox) == Map && hit(travelTimeBox) == RoadTime && hit(orderBox(0)) == 0
            && hit(f.view().tabBox(0)) == SquadTabKey,
        "Solo page has hidden orders or lacks a visible key");
    for (unsigned i = 0; i < std::size(travelKeys); ++i)
        require(hit(travelBox(i)) == travelKeys[i], "Wrong travel key");
    f.point(travelBox(1));
    f.press();
    require(f.input.wristAction == OKVR_PACK && !f.input.squadRequest.act,
        "The bag shortcut issued a squad command");
    f.letGo();
    const auto dest = f.view().tabBox(1);
    require(f.drag(memberBox(0), dest).act == OKVR_SQUAD_MOVE, "Solo squad formation lost");
    f.touch(travelTimeBox);
    f.tick();
    require(f.book().art.page == TimePage, "The travelling clock did not open time controls");
    f.touch({50, 800, 180, 80});
    f.tick();
    f.touch(travelBox(2));
    f.tick();
    require(f.book().art.page == RigPage, "No direct way to size the journal from its first page");
}

void squadOrders() {
    SquadFixture f;
    require(f.view().squad == 0, "The journal did not open at the owner's squad");
    require(bookHit(200, 600, SquadPage, f.view()) == MemberKey + 4,
        "The map shortcut covered a member on a full page");
    f.touch(squadBox(1));
    require(bookHit(200, 600, SquadPage, f.view()) == Map,
        "The campaign card on a short roster was not actionable");
    f.touch(squadBox(0));
    // With nobody picked an order goes to the whole squad but not to oneself.
    auto sent = f.touch(orderBox(OKVR_ORDER_FOLLOW));
    require(sent.act == OKVR_SQUAD_ORDER && sent.order == OKVR_ORDER_FOLLOW && sent.on
            && sent.company == 3 && f.marks(sent, {0, 1, 3, 4, 5, 6, 7}),
        "Follow me did not reach the whole squad");
    require(!f.touch(orderBox(OKVR_ORDERS)).act, "Nobody was picked to become");
    // Picking narrows it down, and a second touch lets go again.
    require(!f.touch(memberBox(1)).act && f.view().picked.count() == 1, "A name was not picked");
    f.touch(memberBox(4));
    f.touch(memberBox(2));
    require(f.view().picked.count() == 2, "One's own name cannot be picked");
    require(!f.touch(orderBox(OKVR_ORDERS)).act, "Two bodies cannot be taken at once");
    f.touch(memberBox(4));
    for (unsigned order = 0; order < OKVR_ORDERS; ++order) {
        f.roster->members[1].orders = 0;
        ++f.roster->revision;
        f.tick();
        sent = f.touch(orderBox(order));
        require(sent.order == order && sent.on && f.marks(sent, {1}), "An order went astray");
        f.roster->members[1].orders = 1u << order;
        ++f.roster->revision;
        f.tick();
        require(f.view().picked.count() == 1, "New numbers must not drop the picked names");
        require(!f.touch(orderBox(order)).on, "The same key must lift the order again");
    }
    sent = f.touch(orderBox(OKVR_ORDERS));
    require(sent.act == OKVR_SQUAD_BECOME && f.marks(sent, {1}), "The wrong body was asked for");
    f.native.dialogue = true;
    require(!okvr_game::squadRequestAllowed(f.input, f.native),
        "The journal acted during a conversation");
}

void squadMoves() {
    SquadFixture f;
    f.touch(morePeopleBox);
    require(f.view().peopleSpread == 1, "The seventh name cannot be reached");
    auto sent = f.drag(memberBox(1), squadBox(1));
    require(sent.act == OKVR_SQUAD_MOVE && sent.squad == 1 && f.marks(sent, {7})
            && okvr_game::squadRequestAllowed(f.input, f.native),
        "A name plate did not reach the other squad");
    auto held = f.input;
    held.hands[1].trigger = 1;
    require(!okvr_game::squadRequestAllowed(held, f.native), "A move needs an open hand");
    f.tick();
    require(!f.input.squadRequest.act, "A move was sent twice");
    require(f.drag(memberBox(1), squadBox(2)).squad == 2, "No new squad can be formed");
    require(!f.drag(memberBox(1), squadBox(0)).act, "Moving into one's own squad does nothing");
    require(!f.drag(memberBox(1), orderBox(0)).act, "A plate dropped on an order gave it");
    require(!f.drag(memberBox(1), memberBox(0)).act && f.view().picked.none(),
        "A plate dropped on another one picked somebody");
    // A picked plate takes the other picked ones along.
    f.touch(memberBox(0));
    f.touch(memberBox(1));
    require(f.marks(f.drag(memberBox(0), squadBox(1)), {6, 7}), "The picked ones stayed behind");
    sent = f.touch(squadBox(2));
    require(sent.act == OKVR_SQUAD_MOVE && sent.squad == 2 && f.marks(sent, {6, 7}),
        "The picked ones could not form a squad at a touch");
    f.touch(memberBox(0));
    f.touch(memberBox(1));
    require(!f.touch(squadBox(2)).act, "A squad was formed of nobody");
    f.touch(memberBox(0));
    f.touch(memberBox(1));
    // Room, the limit on squads, and an empty squad.
    f.roster->squadRoom = 3;
    f.roster->squadLimit = 2;
    ++f.roster->revision;
    f.tick();
    require(!f.drag(memberBox(0), squadBox(1)).act, "Two people squeezed into one place");
    require(!f.drag(memberBox(0), squadBox(2)).act, "A squad was formed past the limit");
    // Losing the controller drops the plate where it was.
    f.point(memberBox(0));
    f.press();
    f.input.hands[1].aimTracked = 0;
    f.tick();
    f.input.hands[1].aimTracked = 1;
    require(!f.letGo().act && f.view().carried < 0, "A lost controller moved somebody");
    f.point(memberBox(0));
    f.press();
    f.point(squadBox(1));
    f.input.hands[1].trigger = std::numeric_limits<float>::quiet_NaN();
    f.tick();
    require(!f.input.squadRequest.act && !f.letGo().act, "A broken trigger moved a name");
    // When people come or go the marks start over.
    ++f.roster->company;
    ++f.roster->revision;
    f.roster->squadCount = 3;
    f.tick();
    require(f.view().picked.none(), "Marks survived into another company");
    f.touch(squadBox(2));
    require(f.view().squad == 2 && !f.touch(orderBox(0)).act, "An empty squad took an order");
    sent = f.touch(disbandBox);
    require(sent.act == OKVR_SQUAD_DISBAND && sent.squad == 2, "An empty squad cannot be ended");
    // Every tab stays reachable however many squads there are.
    f.roster->squadCount = f.roster->squadLimit = OKVR_SQUADS;
    ++f.roster->company;
    ++f.roster->revision;
    f.tick();
    for (unsigned spread = 1; spread < OKVR_SQUADS / squadTabs; ++spread)
        f.touch(moreSquadsBox);
    f.touch(squadBox(squadTabs - 1));
    require(f.view().squad == OKVR_SQUADS - 1, "The last squad cannot be opened");
}

// The campaign map with you, your two companions and one more squad on it.
struct MapFixture : SquadFixture {
    std::unique_ptr<OkvrAtlasState> atlas = std::make_unique<OkvrAtlasState>();

    MapFixture() {
        atlas->revision = 1;
        atlas->squadCount = 2;
        atlas->owner = {1000, 2000, 0, 0, 0, 1, 0};
        atlas->squads[0] = {1000, 2000, 0, 0, 0, 1, 0};
        atlas->squads[1] = {-20000, 9000, 0, 0, 0, 1, 0};
        game.atlas = atlas.get();
        game.uiSurfaceCount = 4;
        game.uiSurfaces[3] = {OKVR_MAP_ID, OKVR_SURFACE_MAP};
        for (int i = 0; i < 3; ++i)
            tick();
        touch(mapKeyBox);
        for (int i = 0; i < 60; ++i)
            tick();
        require(space.panels.count(OKVR_MAP_ID) && !space.panels.count(OKVR_BOOK_ID),
            "The map did not take the journal's place");
        require(map().surface.visible, "The map has no land");
    }

    UiSpace::Panel& map() { return space.panels.at(OKVR_MAP_ID); }

    const MapMark& mark(unsigned piece) { return map().art.map->marks[piece]; }

    using SquadFixture::point;

    OkvrSquadRequest aim(SheetPoint p) {
        assign(input.hands[1].aim, MapBoard::above(map().surface, p));
        tick();
        return input.squadRequest;
    }

    OkvrSquadRequest aim(const SlateBox& box) {
        return aim(SheetPoint{box.x + box.w / 2.f, box.y + box.h / 2.f});
    }

    OkvrSquadRequest key(const SlateBox& box) {
        aim(box);
        const auto down = press();
        const auto up = letGo();
        return down.act ? down : up;
    }

    template <class From, class To>
    OkvrSquadRequest carry(From from, To to) {
        aim(from);
        press();
        require(!aim(to).act, "A piece still in the hand already sent somebody");
        const auto sent = letGo();
        if (sent.act)
            require(okvr_game::squadRequestAllowed(input, native), "An order from the map failed");
        return sent;
    }
};

void mapSends() {
    MapFixture f;
    const SheetPoint you = f.mark(ownPiece).at, yours = f.mark(0).at, others = f.mark(1).at;
    require(f.mark(1).shown && apart(you, yours) > 50, "Your companions stand inside you");
    const SheetPoint there{300, 800};
    auto sent = f.carry(others, there);
    const MapView& view = f.map().art.map->land->view;
    require(sent.act == OKVR_SQUAD_SEND && f.marks(sent, {8, 9}), "The wrong people were sent");
    require(std::abs(sent.x - view.worldX(there)) < 2 * view.span() / landBox.w
            && std::abs(sent.z - view.worldZ(there)) < 2 * view.span() / landBox.w,
        "They were sent to the wrong place");
    auto held = f.input;
    held.hands[1].trigger = 1;
    require(!okvr_game::squadRequestAllowed(held, f.native), "Sending needs an open hand");
    held = f.input;
    held.uiTargetId = OKVR_BOOK_ID;
    require(!okvr_game::squadRequestAllowed(held, f.native), "Only the map sends people away");
    f.tick();
    require(!f.input.squadRequest.act, "A squad was sent twice");
    sent = f.carry(yours, there);
    require(f.marks(sent, {0, 1, 3, 4, 5, 6, 7}), "You were sent away with your own squad");
    sent = f.carry(others, you);
    require(sent.act == OKVR_SQUAD_ORDER && sent.order == OKVR_ORDER_FOLLOW && sent.on == 1
            && f.marks(sent, {8, 9}),
        "A piece put down beside yours does not follow");
    require(!f.carry(you, there).act, "Your own piece can be sent");
    require(!f.carry(others, others).act && f.map().art.company.squad == 1,
        "Touching a piece did not open its squad");
    require(!f.carry(others, mapStowBox).act, "A piece dropped off the land sent somebody");
    // One person can go alone.
    require(f.marks(f.carry(mapMemberBox(1), there), {9}), "The others went along");
}

void mapKeys() {
    MapFixture f;
    f.carry(f.mark(1).at, f.mark(1).at);
    auto pressed = [&](const SlateBox& box) {
        f.aim(box);
        const auto request = f.press();
        f.letGo();
        return request;
    };
    auto sent = pressed(mapHoldBox);
    require(sent.act == OKVR_SQUAD_ORDER && sent.order == OKVR_ORDER_HOLD && f.marks(sent, {8, 9}),
        "The map gave the wrong order");
    require(f.marks(pressed(mapBecomeBox), {8}), "The first of a squad cannot be taken over");
    pressed(mapMemberBox(1));
    require(f.marks(pressed(mapBecomeBox), {9}), "The one picked cannot be taken over");
    const float span = f.map().art.map->land->view.span();
    pressed(mapNearBox);
    f.tick();
    f.tick();
    require(f.map().art.map->land->view.span() < span * .4f, "The map does not come nearer");
    // Becoming somebody moves the view for a while, and the map waits.
    f.game.trackingOriginValid = 0;
    f.tick();
    f.game.trackingOriginValid = 1;
    f.tick();
    f.tick();
    require(f.space.panels.count(OKVR_MAP_ID), "The map closed while changing bodies");
    const Vec3 held = f.map().surface.pose.position;
    f.game.absoluteTrackingOrigin.position[0] += 40;
    f.tick();
    require(length(f.map().surface.pose.position - held) < .001f,
        "The map stayed behind on the way to a new body");
    for (int i = 0; i < 100; ++i)
        f.tick();
    f.game.absoluteTrackingOrigin.position[0] += 1;
    f.tick();
    require(length(f.map().surface.pose.position - held) > .01f,
        "The map does not lie still in the world once there");
    f.game.absoluteTrackingOrigin.position[0] -= 1;
    f.tick();
    pressed(mapJournalBox);
    f.tick();
    require(f.space.panels.count(OKVR_BOOK_ID) && !f.space.panels.count(OKVR_MAP_ID),
        "The journal did not come back");
}

void mapCompany() {
    MapFixture f;
    const auto& people = f.map().art.company;
    f.key(mapMemberBox(1));
    f.key(mapMoreBox);
    require(people.mapSpread == 1 && people.picked[1], "Turning the map roster lost a pick");
    f.key(mapMemberBox(2));
    require(people.picked[7] && people.picked.count() == 2, "The last name was unreachable");
    require(!f.key(mapBecomeBox).act, "A group pick must never switch to an arbitrary person");
    require(f.marks(f.key(mapHoldBox), {1, 7}), "Hold lost a pick from the first leaf");
    const SheetPoint there{300, 800};
    f.aim(mapMemberBox(2));
    f.press();
    f.aim(there);
    const auto route = f.map().surface.course;
    require(route.kind == 2 && apart({route.fromX, route.fromY}, f.mark(0).at) < 4
            && apart({route.toX, route.toY}, there) < 2,
        "Dragging a name lost the starting point of the march");
    const auto sent = f.letGo();
    require(sent.act == OKVR_SQUAD_SEND && f.marks(sent, {1, 7}), "A march lost a map pick");
    f.key(mapMoreBox);
    require(people.mapSpread == 0, "The last leaf of the legend did not wrap");
    f.key(mapMemberBox(1));
    require(f.marks(f.key(mapBecomeBox), {7}), "The person picked on another leaf was lost");
    f.roster->members[7].dead = 1;
    ++f.roster->revision;
    f.tick();
    require(!f.key(mapBecomeBox).act, "A dead pick switched to a different body");
    f.key(mapMoreBox);
    f.carry(f.mark(1).at, f.mark(1).at);
    require(!people.mapSpread && !people.picked.any() && people.squad == 1,
        "The new squad inherited another squad's leaf or picks");
}

void mapBearing() {
    Pose head{{10, 200, 20}, {}};
    auto b = bearingTo({10, -780}, head, 8);
    require(b.meters == 100 && b.needle.ahead > .999f, "North lost its distance or bearing");
    b = bearingTo({90, 20}, head, 8);
    require(b.meters == 10 && b.needle.right > .999f, "East does not point right");
    head.orientation = yaw(-1.5707963f);
    b = bearingTo({90, 20}, head, 8);
    require(b.needle.ahead > .999f, "Turning to a mark did not bring it ahead");
    b = bearingTo({10, -8400}, head, 8);
    require(b.meters == 1100 && b.needle.right < -.999f, "Long-range bearing lost precision");
    b = bearingTo({15, 19}, head, 8);
    require(!b.meters && !b.needle.ahead && !b.needle.right, "The needle spins at arrival");
    const auto bad = std::numeric_limits<float>::quiet_NaN();
    require(bearingTo({bad, 0}, head, 8).meters < 0 && bearingTo({}, head, 0).meters < 0,
        "The compass displayed invalid tracking");
}

void mapWayfinding() {
    MapFixture f;
    const auto& sheet = f.map().art.map;
    const auto& guide = f.map().surface.course;
    const auto& wrist = f.space.panels.at(OKVR_WRIST_ID);
    const auto oldCount = f.space.pieces.size();
    const SheetPoint start{246, 765}, end{650, 650};
    f.aim(start);
    f.press();
    f.aim(end);
    require(!sheet->pin && sheet->intent == MapIntent::Mark && guide.kind == 1
            && apart({guide.toX, guide.toY}, end) < 2,
        "Moving a personal mark should preview the bearing before committing");
    require(!f.letGo().act && sheet->pin && apart(*sheet->pin, end) < 2
            && f.space.pieces.size() == oldCount + 1,
        "Marking a destination should set one pin and leave the squad alone");
    const auto view = sheet->land->view;
    const Waypoint destination{view.worldX(*sheet->pin), view.worldZ(*sheet->pin)};
    const auto range = wrist.art.pinMeters;
    const auto tip = wrist.surface.needle;
    require(range > 0 && std::abs(std::hypot(tip.right, tip.ahead) - 1) < .001f,
        "The personal mark was not published to the bracer");
    assign(f.input.head, {{0, 1.65f, 0}, yaw(1.5707963f)});
    f.tick();
    const auto turn = f.space.panels.at(OKVR_RIGHT_WRIST_ID).surface.needle;
    require(std::abs(tip.right * turn.right + tip.ahead * turn.ahead) < .001f
            && wrist.art.pinMeters == range,
        "The two bracers do not share a live world bearing");
    assign(f.input.head, {{0, 1.65f, 0}, {}});
    f.key(mapNearBox);
    f.tick();
    const MapView now = sheet->land->view;
    require(now.step > view.step && sheet->pin
            && apart(*sheet->pin, now.place(destination.x, destination.z)) < .01f
            && wrist.art.pinMeters == range,
        "Zooming moved the destination");
    f.key(mapJournalBox);
    f.tick();
    require(wrist.art.pinMeters == range, "Folding the map removed the mark");
    f.touch(mapKeyBox);
    f.tick();
    require(f.map().art.map->pin.has_value(), "An unfolded map lost its destination");
    f.key(mapClearBox);
    require(!f.map().art.map->pin && !f.map().surface.course.kind && wrist.art.pinMeters < 0
            && !wrist.surface.needle.right && !wrist.surface.needle.ahead,
        "Removing a pin left a phantom course");
    f.carry(start, end);
    f.game.loading = 1;
    f.tick();
    f.game.loading = 0;
    f.tick();
    require(f.space.panels.at(OKVR_WRIST_ID).art.pinMeters < 0,
        "A personal mark survived into another save");
}

void newSaveMap() {
    MapBoard board;
    auto atlas = std::make_unique<OkvrAtlasState>();
    atlas->revision = 19;
    atlas->towns[0] = {"First", 100, 120, 0};
    atlas->townCount = 1;
    const auto survey = [&] {
        for (unsigned i = 0; i < 3; ++i)
            board.sync(*atlas, true, std::launch::deferred);
    };
    survey();
    require(board.land() && board.land()->towns->size() == 1, "Missing known town");
    board.held.marking = true;
    board.pin = Waypoint{20, 100};
    board.leaveWorld();
    require(!board.held && !board.pin && !board.land(), "Stale chart after leaving the world");
    atlas->townCount = 0; // New world reuses the revision.
    survey();
    require(board.land() && board.land()->towns->empty(), "Another save inherited a town");
}

void mapTownSnap() {
    MapFixture f;
    const auto& sheet = f.map().art.map;
    const MapView view = sheet->land->view;
    const SheetPoint town{320, 800}, hidden{304, 800}, drop{300, 800};
    f.atlas->towns[0] = {"Crossing", view.worldX(town), view.worldZ(town), view.step};
    f.atlas->towns[1] = {"Hideout", view.worldX(hidden), view.worldZ(hidden), view.step + 1};
    f.atlas->townCount = 2;
    ++f.atlas->revision;
    f.tick();
    f.carry(drop, drop);
    require(sheet->pin && apart(*sheet->pin, town) < .01f,
        "A personal mark missed the nearest visible town");
    f.aim(f.mark(1).at);
    f.press();
    f.aim(drop);
    const auto preview = f.map().surface.course;
    const auto sent = f.letGo();
    require(preview.kind == 2 && sent.act == OKVR_SQUAD_SEND
            && apart({preview.toX, preview.toY}, drop) < 2
            && apart(view.place(sent.x, sent.z), drop) < 2 && apart(*sheet->pin, town) < .01f,
        "The navigation snap moved the marching order");
    f.aim(f.mark(1).at);
    f.press();
    f.aim(f.mark(ownPiece).at);
    require(f.map().surface.course.kind == 3 && sheet->intent == MapIntent::Follow,
        "Follow lacks a distinct preview");
    f.input.hands[1].primary = 1;
    require(!f.letGo().act && f.map().surface.course.kind == 1, "Cancel issued a follow order");
}

void mapDrops() {
    MapFixture f;
    f.map().controlsReady = false;
    require(!f.key(mapHoldBox).act && !f.key(mapMoreBox).act && f.map().art.company.mapSpread == 0,
        "A stale map accepted a new order");
    f.map().controlsReady = true;
    // The oblique ray crosses the crown, then lands a long way past the foot.
    const auto& surface = f.map().surface;
    const auto foot = f.mark(1).at;
    const auto crown = f.map().art.map->land->riseAt(foot) + .058f;
    auto high = MapBoard::above(surface, foot);
    high.position =
        high.position + rotate(high.orientation, {(.3f - crown) * surface.widthMeters, 0, 0});
    high.orientation = multiply(high.orientation, yaw(.78539816f));
    assign(f.input.hands[1].aim, high);
    f.tick();
    f.press();
    require(f.map().art.company.squad == 1 && !f.letGo().act,
        "An unmoved ray at the crown issued a march");
    const SheetPoint there{300, 800};
    for (unsigned loss = 0; loss < 7; ++loss) {
        auto& hand = f.input.hands[1];
        f.aim(f.mark(1).at);
        f.press();
        f.aim(there);
        require(f.map().art.map->intent == MapIntent::Walk, "A march preview was not armed");
        hand.trigger = 0;
        switch (loss) {
        case 0:
            hand.aimTracked = 0;
            break;
        case 1:
            hand.tracked = 0;
            break;
        case 2:
            hand.trigger = std::numeric_limits<float>::quiet_NaN();
            break;
        case 3:
            f.input.focused = 0;
            break;
        case 4:
            hand.primary = 1;
            break;
        case 5:
            ++f.roster->company;
            ++f.roster->revision;
            break;
        case 6:
            hand.trigger = -1;
            break;
        }
        f.tick();
        require(!f.input.squadRequest.act, "Losing a valid release sent a squad");
        hand.tracked = hand.aimTracked = f.input.focused = 1;
        hand.trigger = 0;
        hand.primary = 0;
        f.tick();
        require(!f.input.squadRequest.act, "A cancelled march fired on tracking recovery");
    }
    f.key(mapStowBox);
    f.tick();
    require(!f.space.target && !f.input.uiTargetId && !f.space.manipulating(),
        "A folded map still owns the pointer");
}

// No two targets on the spread overlap, and each is large enough to aim at.
void squadTargets() {
    std::vector<SlateBox> boxes{morePeopleBox, moreSquadsBox, mapKeyBox};
    for (unsigned i = 0; i < peopleRows; ++i)
        boxes.push_back(memberBox(i));
    for (unsigned i = 0; i <= OKVR_ORDERS; ++i)
        boxes.push_back(orderBox(i));
    for (unsigned i = 0; i < squadTabs; ++i)
        boxes.push_back(squadBox(i));
    for (size_t i = 0; i < boxes.size(); ++i) {
        const auto& a = boxes[i];
        require(a.w >= 200 && a.h >= 54 && a.x >= 0 && a.x + a.w <= bookWidth && a.y >= 0
                && a.y + a.h <= 760,
            "A squad key is too small or leaves the page");
        for (size_t j = 0; j < i; ++j) {
            const auto& b = boxes[j];
            require(a.x >= b.x + b.w || b.x >= a.x + a.w || a.y >= b.y + b.h || b.y >= a.y + a.h,
                "Two squad keys overlap");
        }
    }
}

void slateAndJournal() {
    GearFixture f;
    auto& right = f.input.hands[1];
    auto sheet = std::make_unique<OkvrSlateState>();
    auto roster = std::make_unique<OkvrRosterState>();
    f.game.slate = sheet.get();
    f.game.roster = roster.get();
    auto press = [&](UiSpace::Panel& panel, int x, int y) {
        const auto& s = panel.surface;
        const bool slate = s.shape == Shape::Slate;
        const float u = (x + .5f) / uiWidth(s) - .5f, v = .5f - (y + .5f) / uiHeight(s);
        // The sheet sits inside its frame; the open journal is all page.
        const Vec3 at = slate ? Vec3{u * .94f * s.widthMeters, v * .652f * s.widthMeters, .35f}
                              : Vec3{u * s.widthMeters, v * s.heightMeters, .35f};
        right.trigger = 0;
        assign(right.aim, compose(s.pose, {at, {}}));
        f.tick();
        right.trigger = 1;
        f.tick();
        const OkvrFrameInput sent = f.input;
        right.trigger = 0;
        f.tick();
        require(!f.input.slateLine && !f.input.slateDismiss && !f.input.squadRequest.act
                && !f.input.speedRequest,
            "A press was sent twice");
        require(!sent.uiEventCount, "Handheld art must never inject a desktop mouse event");
        return sent;
    };
    okvr_game::UiShortcutContext native;
    native.available = native.world = true;
    // Every layout keeps separate targets of a usable size on the page.
    for (unsigned mode = 1; mode <= 2; ++mode)
        for (unsigned n = 0; n <= OKVR_SLATE_LINES; ++n) {
            SlateLayout layout;
            layout.state.mode = mode;
            layout.state.lineCount = n;
            for (unsigned i = 0; i < n; ++i) {
                const auto a = layout.line(i);
                require(a.x >= 0 && a.y >= 0 && a.x + a.w <= slateWidth && a.y + a.h <= slateHeight
                        && a.w >= 600 && a.h >= 54,
                    "Slate line left the sheet or became too thin to aim at");
                require(layout.hit(a.x + a.w / 2, a.y + a.h / 2) == i + 1,
                    "Slate line and its target disagree");
                const auto body = layout.body(), close = layout.close();
                require(!body.contains(a.x, a.y) && !close.contains(a.x + a.w - 1, a.y),
                    "Slate line covers other content");
                for (unsigned j = 0; j < i; ++j) {
                    const auto b = layout.line(j);
                    require(a.x >= b.x + b.w || b.x >= a.x + a.w || a.y >= b.y + b.h
                            || b.y >= a.y + a.h,
                        "Slate lines overlap");
                }
            }
            require(!layout.line(n).w, "A missing line has a target");
        }
    // A conversation replaces the wrists, and the old window is not drawn.
    sheet->revision = 7;
    sheet->mode = OKVR_SLATE_TALK;
    sheet->lineCount = 5;
    f.game.uiDialogue = 1;
    f.game.uiSurfaceCount = 2;
    f.game.uiSurfaces[0] = {60, OKVR_SURFACE_REPLACED, 10, 10, 400, 300};
    f.game.uiSurfaces[1] = {OKVR_SLATE_ID, OKVR_SURFACE_SLATE};
    f.tick();
    f.tick();
    require(!f.space.panels.count(60) && f.space.panels.count(OKVR_SLATE_ID),
        "The native window was drawn beside its replacement");
    auto* panel = &f.space.panels.at(OKVR_SLATE_ID);
    require(
        panel->surface.shape == Shape::Slate && uiSurfaceValid(panel->surface) && panel->custom(),
        "The slate did not appear");
    native.dialogue = true;
    // No native HUD is offered here, and no answer may depend on one.
    for (unsigned i = 0; i < sheet->lineCount; ++i) {
        const auto box = panel->sheet->line(i);
        const auto sent = press(*panel, box.x + box.w / 2, box.y + box.h / 2);
        require(sent.slateLine == i + 1 && sent.slateRevision == 7 && !sent.slateDismiss,
            "The chosen answer is not the one touched");
        require(okvr_game::handheldRequestAllowed(sent, native, OKVR_SLATE_ID),
            "A genuine answer was refused");
        require(!okvr_game::handheldRequestAllowed(sent, native, OKVR_BOOK_ID),
            "An answer reached another object");
        auto bad = sent;
        bad.hands[1].trigger = 0;
        require(!okvr_game::handheldRequestAllowed(bad, native, OKVR_SLATE_ID),
            "An answer needs a live trigger");
        native.modal = true;
        require(!okvr_game::handheldRequestAllowed(sent, native, OKVR_SLATE_ID),
            "A modal must veto the slate");
        native.modal = false;
    }
    require(!press(*panel, 700, 250).slateLine, "The spoken text is not a button");
    // Words float over the speaker, face the listener, and never catch a ray.
    f.game.uiSurfaces[2] = {61, OKVR_SURFACE_SPEECH, 600, 400, 300, 60};
    f.game.uiSurfaceCount = 3;
    f.game.uiSurfaces[2].anchor[0] = 100 + 8 * 1.f;
    f.game.uiSurfaces[2].anchor[1] = 200 + 8 * 2.f;
    f.game.uiSurfaces[2].anchor[2] = 300 - 8 * 3.f;
    f.tick();
    f.tick();
    {
        const auto& words = f.space.panels.at(61).surface;
        const Vec3 toward = rotate(words.pose.orientation, {0, 0, 1}),
                   way = uiPose(f.input.head).position - words.pose.position;
        require(near({words.pose.position.x, 0, words.pose.position.z}, {1, 0, -3})
                && words.pose.position.y > 2,
            "Speech is not above its speaker");
        require(gearDot(toward, way) > .99f * length(way), "Speech does not face the listener");
        assign(right.aim, compose(words.pose, {{0, 0, .3f}, {}}));
        f.tick();
        f.tick();
        require(f.space.panels.at(61).surface.visible && !f.input.uiInteractionActive,
            "Speech must not catch the pointer");
    }
    f.game.uiSurfaceCount = 2;
    f.tick();
    // Taking hold of the slate must not drop it for want of a journal.
    assign(right.grip, panel->surface.pose);
    const Pose held = compose(panel->surface.pose, {{0, 0, .3f}, {}});
    assign(right.aim, held);
    assign(right.grip, held);
    f.tick();
    right.squeeze = 1;
    f.tick();
    require(f.space.manipulating(), "The slate cannot be gripped");
    const Pose before = panel->surface.pose;
    right.grip.position[1] += .05f;
    f.tick();
    require(f.space.manipulating()
            && std::abs(panel->surface.pose.position.y - before.position.y - .05f) < .002f,
        "A held slate did not follow the hand");
    right.squeeze = 0;
    f.tick();
    // Orders on the same object, with a way to put it down.
    assign(right.aim, compose(panel->surface.pose, {{0, 0, .35f}, {}}));
    right.primary = 1;
    f.tick();
    require(f.input.uiResting && f.input.uiInteractionActive && !f.input.uiEventCount,
        "A hand resting on gear must keep its menu button");
    right.primary = 0;
    right.trigger = 1;
    f.tick();
    require(!f.input.uiResting, "A press is not resting");
    right.trigger = 0;
    f.tick();
    ++sheet->revision;
    sheet->mode = OKVR_SLATE_ORDERS;
    sheet->lineCount = 11;
    f.game.uiDialogue = 0;
    f.game.uiContext = 1;
    f.tick();
    panel = &f.space.panels.at(OKVR_SLATE_ID);
    const auto last = panel->sheet->line(10);
    require(press(*panel, last.x + 20, last.y + 20).slateLine == 11,
        "The second column of orders is dead");
    const auto close = panel->sheet->close();
    const auto away = press(*panel, close.x + 30, close.y + 30);
    require(away.slateDismiss && !away.slateLine && away.slateRevision == 8,
        "PUT AWAY must only dismiss");
    sheet->mode = OKVR_SLATE_NONE;
    f.tick();
    require(!f.space.panels.count(OKVR_SLATE_ID), "An empty slate stayed in the world");

    // The journal: Y opens the skills, squad rows name exact characters.
    GearFixture g;
    auto& pointer = g.input.hands[1];
    g.game.roster = roster.get();
    roster->revision = 3;
    roster->owner = g.game.characterKey;
    roster->skillCount = 28;
    g.tick();
    g.input.hands[0].secondary = 1;
    g.tick();
    g.tick();
    require(
        g.space.panels.count(OKVR_BOOK_ID) && g.space.panels.at(OKVR_BOOK_ID).art.page == SquadPage,
        "Y did not open the journal at the squad");
    g.input.hands[0].secondary = 0;
    g.tick();
    auto touch = [&](int x, int y) {
        auto& s = g.space.panels.at(OKVR_BOOK_ID).surface;
        pointer.trigger = 0;
        assign(pointer.aim,
            compose(s.pose,
                {{((x + .5f) / bookWidth - .5f) * s.widthMeters,
                     (.5f - (y + .5f) / bookHeight) * s.heightMeters, .35f},
                    {}}));
        g.tick();
        pointer.trigger = 1;
        g.tick();
        const OkvrFrameInput sent = g.input;
        pointer.trigger = 0;
        g.tick();
        return sent;
    };
    // The native sheet and strip remain reachable from the footer only.
    g.game.uiSurfaces[3] = {70, OKVR_SURFACE_HUD, 0, 600, 1280, 120};
    g.game.uiSurfaceCount = 4;
    g.tick();
    require(!g.space.panels.count(70), "The desktop strip opened by itself");
    touch(860, 850);
    g.tick();
    require(g.space.panels.count(70) && !g.space.panels.at(70).custom(),
        "The footer did not open the desktop strip");
    touch(860, 850);
    g.tick();
    require(!g.space.panels.count(70), "The footer did not close the desktop strip");
    native = okvr_game::UiShortcutContext();
    native.available = native.world = true;
    const auto stats = touch(560, 850);
    require(stats.wristAction == OKVR_STATS
            && okvr_game::wristCommandAllowed(stats, native, g.game.characterKey, false),
        "The footer lost the native stats sheet");
    touch(1200, 850);
    const unsigned speeds[] = {0, 1, 2, 5};
    for (unsigned i = 1; i < 4; ++i)
        require(touch(timeBox(i).x + 90, timeBox(i).y + 40).speedRequest == speeds[i],
            "Time control sent the wrong pace");
    g.input.hands[0].secondary = 1;
    g.tick();
    g.tick();
    g.input.hands[0].secondary = 0;
    g.tick();
    require(!g.space.panels.count(OKVR_BOOK_ID), "Y should put an open journal away");
    g.input.hands[0].secondary = 1;
    g.tick();
    g.tick();
    require(g.space.panels.at(OKVR_BOOK_ID).art.page == TimePage,
        "The journal forgot where it was left");
    ++g.game.characterId;
    g.tick();
    g.tick();
    require(g.space.panels.count(OKVR_BOOK_ID), "Changing squad or body shut the journal");
}

void trading() {
    GearFixture f;
    auto& right = f.input.hands[1];
    auto pack = std::make_unique<OkvrPackState>();
    auto trade = std::make_unique<OkvrTradeState>();
    f.game.pack = pack.get();
    f.game.trade = trade.get();
    pack->revision = 5;
    pack->owner = f.game.characterKey;
    pack->sectionCount = 1;
    pack->itemCount = 1;
    pack->sections[0] = {8, 10, 7, 0, 1, 0, 0, "main"};
    pack->items[0] = {{2, 0, 0, 8, 7}, 0, 1, 1, 1, 2, 2, 1, 6, 0, "Bread"};
    auto& stock = trade->stock;
    stock.revision = 11;
    stock.owner = {1, 0, 0, 77, 3};
    stock.sectionCount = 1;
    stock.itemCount = 1;
    stock.sections[0] = {10, 14, 0, 0, 1, 0, 0, "stock"};
    stock.items[0] = {{2, 0, 0, 30, 4}, 0, 1, 2, 3, 3, 2, 4, 6, 0, "Sake"};
    trade->paid = 1;
    trade->myMoney = 1200;
    trade->theirMoney = 9000;
    trade->price[0] = 140;
    trade->offer[0] = 30;
    trade->offerRevision = 5;
    strcpy_s(trade->title, "Barman");
    f.game.uiSurfaces[3] = {40, OKVR_SURFACE_PACK, 10, 20, 500, 400};
    f.game.uiSurfaces[4] = {41, OKVR_SURFACE_TRADE, 520, 20, 500, 400};
    f.game.uiSurfaceCount = 5;
    f.tick();
    f.tick();
    auto& mine = f.space.panels.at(40);
    auto& theirs = f.space.panels.at(41);
    require(theirs.physical() && theirs.surface.shape == Shape::Case
            && theirs.surface.captureId == OKVR_TRADE_ID && mine.surface.captureId == OKVR_PACK_ID
            && theirs.layout->stock && !mine.layout->stock,
        "A trade needs two different containers");
    f.input.hands[0].secondary = 1;
    f.tick();
    f.input.hands[0].secondary = 0;
    f.tick();
    require(!f.space.panels.count(OKVR_BOOK_ID), "The journal opened between the cases of a trade");
    const Vec3 eye = uiPose(f.input.head).position;
    for (auto* p : {&mine, &theirs}) {
        const Vec3 way = eye - p->surface.pose.position,
                   out = rotate(p->surface.pose.orientation, {0, 0, 1});
        require(
            gearDot(way, out) > .9f * length(way), "An open container is not turned to its reader");
    }
    const Vec3 apart = mine.surface.pose.position - theirs.surface.pose.position;
    require(mine.surface.pose.position.x < theirs.surface.pose.position.x
            && length(apart) > .98f * mine.surface.widthMeters,
        "The containers stand in each other");
    require(
        mine.art.trade && mine.art.trade == theirs.art.trade && theirs.art.trade->price[0] == 140,
        "The bill of sale is missing");
    auto aim = [&](UiSpace::Panel& p, float x, float y) {
        const auto& bay = p.layout->bays.front();
        const Vec3 at = packPoint(bay.bounds.x + x * bay.pitch, bay.bounds.y + y * bay.pitch, 0);
        const auto& s = p.surface;
        assign(
            right.aim, compose(s.pose, {{at.x * s.widthMeters, at.y * s.heightMeters, .35f}, {}}));
        assign(right.grip, uiPose(right.aim));
        f.tick();
    };
    okvr_game::UiShortcutContext native;
    native.available = native.world = true;
    aim(theirs, 2.5f, 4);
    require(theirs.art.item == 0, "The merchant's goods cannot be aimed at");
    right.trigger = 1;
    f.tick();
    f.tick();
    require(f.space.loose.visible && f.space.manipulating() && !f.input.uiEventCount,
        "Merchant's goods did not lift");
    // Letting go over the same case only puts them back.
    aim(theirs, 6, 10);
    right.trigger = 0;
    f.tick();
    require(!f.input.tradeMode && !f.input.packMove.revision && !f.space.loose.visible,
        "Goods were sorted inside somebody else's case");
    aim(theirs, 2.5f, 4);
    right.trigger = 1;
    f.tick();
    f.tick();
    aim(mine, 5, 5);
    require(mine.art.receiving && f.space.loose.visible && mine.surface.preview.mode == 2
            && !f.input.tradeMode,
        "The pack does not offer to receive");
    right.trigger = 0;
    f.tick();
    auto sent = f.input;
    require(sent.tradeMode == OKVR_TRADE_TAKE && sent.tradeMove.revision == 11
            && okvr_pack::same(sent.tradeMove.item, stock.items[0].key) && !sent.packMove.revision
            && sent.uiTargetId == 41 && !sent.uiEventCount,
        "Buying did not name exactly what was held");
    require(okvr_game::packReleaseAllowed(sent, native), "A genuine purchase was refused");
    auto bad = sent;
    bad.packMove.revision = 5;
    require(!okvr_game::packReleaseAllowed(bad, native), "One release asked for two moves");
    bad = sent;
    bad.hands[1].trigger = 1;
    require(!okvr_game::packReleaseAllowed(bad, native), "A held trigger bought something");
    f.tick();
    require(!f.input.tradeMode && !f.input.tradeMove.revision, "A purchase was repeated");
    aim(mine, 2, 2);
    right.trigger = 1;
    f.tick();
    f.tick();
    aim(theirs, 6, 10);
    require(theirs.art.receiving && theirs.art.lot.price == 30 && theirs.art.lot.name == "Bread",
        "The case does not offer to receive");
    right.trigger = 0;
    f.tick();
    require(f.input.tradeMode == OKVR_TRADE_GIVE && f.input.tradeMove.revision == 5
            && f.input.uiTargetId == 40,
        "Selling did not name exactly what was held");
    f.tick();
    // Any change of stock ends the gesture before it can buy something else.
    aim(theirs, 2.5f, 4);
    right.trigger = 1;
    f.tick();
    f.tick();
    ++stock.revision;
    aim(mine, 5, 5);
    right.trigger = 0;
    f.tick();
    require(!f.input.tradeMode, "A purchase survived a change of stock");
    // Into thin air is a return.
    f.tick();
    aim(theirs, 2.5f, 4);
    right.trigger = 1;
    f.tick();
    f.tick();
    assign(right.aim, {{0, 1.6f, 0}, {0, 1, 0, 0}});
    f.tick();
    right.trigger = 0;
    f.tick();
    require(
        !f.input.tradeMode && !f.input.packMove.revision, "Goods dropped in the air changed owner");
    // The close tab reaches the game as its own request.
    {
        const Vec3 at = packPoint(1455, 48, 0);
        const auto& s = theirs.surface;
        assign(
            right.aim, compose(s.pose, {{at.x * s.widthMeters, at.y * s.heightMeters, .35f}, {}}));
        f.tick();
        right.trigger = 1;
        f.tick();
        require(f.input.tradeMode == OKVR_TRADE_CLOSE
                && okvr_game::handheldRequestAllowed(f.input, native, OKVR_TRADE_ID),
            "The case cannot be closed");
        right.trigger = 0;
        f.tick();
    }
    // Long shop stock is cut where nothing is cut in half.
    {
        struct Tall {
            int y, h;
        } goods[] = {{0, 4}, {4, 3}, {16, 6}, {19, 2}, {40, 22}, {70, 5}};

        auto crosses = [&](int row) {
            for (auto g : goods)
                if (g.y < row && g.y + g.h > row)
                    return true;
            return false;
        };
        int first = 0, pages = 0;
        while (first < 87) {
            const int end = okvr_pack::shelfEnd(first, 87, crosses);
            require(end > first && end <= 87 && (end == 87 || !crosses(end)),
                "A shelf was cut through an item");
            first = end;
            ++pages;
        }
        require(pages == 6 && okvr_pack::shelfEnd(0, 20, crosses) == 20,
            "Shelves were cut in the wrong number");
    }
    stock.sectionCount = 3;
    stock.sections[1] = stock.sections[2] = stock.sections[0];
    ++stock.revision;
    f.tick();
    require(theirs.layout->pages == 3 && theirs.layout->bays.size() == 1
            && theirs.layout->bays[0].section == 0,
        "Shelves do not have a page each");
    {
        const Vec3 at = packPoint(500, 1000, 0);
        const auto& s = theirs.surface;
        assign(
            right.aim, compose(s.pose, {{at.x * s.widthMeters, at.y * s.heightMeters, .35f}, {}}));
        f.tick();
        right.trigger = 1;
        f.tick();
        right.trigger = 0;
        f.tick();
        f.tick();
        require(theirs.layout->page == 1 && theirs.layout->bays[0].section == 1
                && mine.layout->page == 0,
            "The next shelf did not come up");
    }
    trade->stock.sectionCount = 0;
    ++stock.revision;
    f.tick();
    require(!f.space.panels.count(41) && f.space.panels.count(40),
        "A finished trade left its case behind");
}

// Whatever is opened next stands beside what is already open.
void seats() {
    auto pack = std::make_unique<OkvrPackState>();
    pack->revision = 5;
    pack->sectionCount = 1;
    pack->sections[0] = {8, 10, 7, 0, 1, 0, 0, "main"};
    for (unsigned trial = 0; trial < 18; ++trial) {
        GearFixture f;
        RigOptions options;
        options.reach = (trial / 2) % 3;
        options.reading = trial / 6;
        f.space.applyOptions(options);
        pack->owner = f.game.characterKey;
        f.game.pack = pack.get();
        auto openBook = [&] {
            f.input.hands[0].secondary = 1;
            f.tick();
            f.input.hands[0].secondary = 0;
            f.tick();
            f.tick();
        };
        auto openPack = [&] {
            f.game.uiSurfaces[f.game.uiSurfaceCount++] = {40, OKVR_SURFACE_PACK, 10, 20, 500, 400};
            f.tick();
            f.tick();
        };
        if (trial % 2) {
            openPack();
            openBook();
        } else {
            openBook();
            openPack();
        }
        require(f.space.panels.count(OKVR_BOOK_ID) && f.space.panels.count(40),
            "Journal and pack should both be open");
        const auto& book = f.space.panels.at(OKVR_BOOK_ID).surface;
        const auto& bag = f.space.panels.at(40).surface;
        const Vec3 apart = bag.pose.position - book.pose.position;
        require(book.pose.position.x < bag.pose.position.x
                && length(apart) > (book.widthMeters + bag.widthMeters) * .5f,
            "Journal and pack stand in each other");
    }
    GearFixture f;
    f.input.hands[0].secondary = 1;
    f.tick();
    f.input.hands[0].secondary = 0;
    f.tick();
    f.tick();
    f.game.uiSurfaces[f.game.uiSurfaceCount++] = {60, OKVR_SURFACE_WINDOW, 100, 60, 640, 400};
    f.tick();
    f.tick();
    const auto& book = f.space.panels.at(OKVR_BOOK_ID).surface;
    const auto& window = f.space.panels.at(60).surface;
    const Vec3 apart = window.pose.position - book.pose.position;
    require(length(apart) > (book.widthMeters + window.widthMeters) * .5f,
        "A full window hides behind the journal");
}

void gearFiles() {
    // A minimal valid file, then every way a damaged one can lie.
    Mesh mesh;
    GearFinish finish;
    std::vector<uint8_t> file(20 + 3 * sizeof(GearVertex) + 2 * (4 * 16 + 16));
    const uint32_t header[] = {0x31474b4fu, 3, 8, 2, 0};
    std::memcpy(file.data(), header, sizeof(header));
    GearVertex v[3]{};
    v[1].point = {.5f, 0, 0};
    v[2].point = {0, .5f, 0};
    for (auto& p : v)
        p.color = 247u << 24;
    std::memcpy(file.data() + 20, v, sizeof(v));
    require(readGear(file, mesh, finish) && mesh.size() == 3 && finish.colour.size() == 2
            && finish.surface[1].size() == 16,
        "A valid gear file was refused");
    auto reject = [&](size_t offset, uint32_t value, const char* why) {
        auto bad = file;
        std::memcpy(bad.data() + offset, &value, 4);
        require(!readGear(bad, mesh, finish) && mesh.size() == 3, why);
    };
    reject(0, 0x32474b4fu, "Unknown gear version");
    reject(4, 4, "Partial triangle");
    reject(4, 0xffffffffu, "Vertex count overflow");
    reject(8, 9, "Texture size not a power of two");
    reject(12, 1, "Missing mip level");
    reject(16, 1, "Reserved field");
    reject(20, 0x7fc00000u, "Non-finite vertex");
    reject(40, 99u << 24, "Unknown material");
    for (size_t n = 0; n < file.size(); n += 7)
        require(!readGear({file.begin(), file.begin() + n}, mesh, finish),
            "Truncated gear file accepted");
    // The boxes may only skip triangles the ray cannot reach.
    {
        const Mesh copy = gearMesh(Shape::Bracer);
        const GearBounds bounds(copy);
        unsigned hits = 0;
        for (int i = 0; i < 600; ++i) {
            const float a = i * .37f, b = i * .011f - 3;
            const Vec3 from{.9f * std::sin(b), 1.1f * std::sin(a), 1.1f * std::cos(a)};
            const Vec3 to{
                .4f * std::sin(i * .71f), .15f * std::cos(i * 1.3f), .15f * std::sin(i * .9f)};
            Vec3 d = to - from;
            const float n = length(d);
            d = d * (1 / n);
            float u1 = 0, v1 = 0, u2 = 0, v2 = 0;
            const float slow =
                gearRay(Shape::Bracer, from, d, 1, 1 / 2.25f, u1, v1, true, nullptr, &copy);
            const float fast = gearRay(
                Shape::Bracer, from, d, 1, 1 / 2.25f, u2, v2, true, nullptr, &copy, &bounds);
            require(slow == fast && u1 == u2 && v1 == v2, "Bounds changed a controller hit");
            hits += slow > 0;
        }
        require(hits > 200, "Bounds fixture missed the bracer");
    }
}

void wristInspection() {
    UiSpace space{std::launch::deferred};
    OkvrGameState game{};
    OkvrFrameInput input{};
    auto setup = [&]() {
        space = UiSpace{};
        game = {};
        input = {};
        game.size = sizeof(game);
        game.abi = OKVR_GAME_ABI;
        game.ready = game.inGame = game.trackingOriginValid = 1;
        game.worldScale = 1;
        game.absoluteTrackingOrigin.orientation[3] = 1;
        game.uiSurfaceCount = 2;
        game.uiSurfaces[0] = {17, OKVR_SURFACE_WRIST, 0, 1800, 3840, 360, "HUD"};
        game.uiSurfaces[1] = {18, OKVR_SURFACE_WINDOW, 200, 100, 400, 500, "Inventory"};
        input.size = sizeof(input);
        input.abi = OKVR_GAME_ABI;
        input.width = 3840;
        input.height = 2160;
        input.active = input.focused = 1;
        input.head.orientation[3] = 1;
        input.hands[0].tracked = 1;
        assign(input.hands[0].grip, {{-.25f, 1.4f, -.45f}, multiply(yaw(.25f), palmUp(0))});
        assign(input.head, {{-.21f, 1.82f, -.285f}, {-.70710678f, 0, 0, .70710678f}});
        input.hands[1].aimTracked = 1;
        space.syncInteraction(game, input);
        publishRawWrist(space, game, input);
        assign(input.hands[1].aim, compose(space.panels.at(17).surface.pose, {{0, 0, .35f}, {}}));
        space.input(input, .011f);
        require(space.pointer.hover && space.pointerHand == 1,
            "Inspection fixture must begin over the rendered wrist with a valid right ray");
    };
    setup();
    game.uiSurfaces[0] = {OKVR_WRIST_ID, OKVR_SURFACE_WRIST};
    game.uiSurfaces[1] = {18, OKVR_SURFACE_HUD, 0, 1800, 3840, 360};
    game.characterKey = {3, 4, 5, 6, 7};
    game.vitalsValid = 1;
    game.blood = 91;
    game.maxBlood = 130;
    game.hunger = 245.9f;
    space.syncInteraction(game, input);
    publishRawWrist(space, game, input);
    require(space.wrist.blood == 70 && space.wrist.hunger == 245 && !space.panels.count(18),
        "Show character vitals without a desktop strip");
    game.maxBlood = 0;
    game.hunger = std::numeric_limits<float>::quiet_NaN();
    const auto missing = wristState(game, false, true);
    require(
        missing.blood == -1 && missing.hunger == -1, "Unavailable readings must not look healthy");
    okvr_game::UiShortcutContext native;
    native.available = native.world = true;
    for (int i = 0; i < 5; ++i) {
        const int k = i == 0 ? 1 : i == 1 ? 0 : 3;
        const Vec3 key{.252f + .148f * (k % 2), k < 2 ? .076f : -.076f, 0},
            dial{k ? .003f : -.325f, 0, 0};
        const Vec3 at = (i == 0 || i == 2 ? key : dial) * .213f;
        assign(input.hands[1].aim,
            compose(space.panels.at(OKVR_WRIST_ID).surface.pose, {{at.x, at.y, .35f}, {}}));
        input.hands[1].trigger = 0;
        space.input(input, .011f);
        input.hands[1].trigger = 1;
        space.input(input, .011f);
        require(!input.uiEventCount && input.uiInteractionActive,
            "Commands must not inject MyGUI events");
        if (i == 0 || i == 2) {
            require(input.wristAction == unsigned(i + 1)
                    && okvr_game::wristCommandAllowed(input, native, game.characterKey, false),
                "Ray must issue the matching command");
            auto other = game.characterKey;
            ++other.serial;
            require(!okvr_game::wristCommandAllowed(input, native, other, false)
                    && !okvr_game::wristCommandAllowed(input, native, game.characterKey, true),
                "Reject stale owner or stale open state");
            native.modal = true;
            require(!okvr_game::wristCommandAllowed(input, native, game.characterKey, false),
                "Modal must veto wrist presses");
            native.modal = false;
        } else
            require(!input.wristAction, "The dials open the journal, not a native window");
        space.input(input, .011f);
        require(!input.wristAction && !input.uiEventCount, "Held trigger cannot repeat");
        space.syncInteraction(game, input);
        publishRawWrist(space, game, input);
        require(!space.panels.count(18), "The desktop strip must stay out of sight");
        require(!wristHit(keyLeft(k) + keyWidth, 620) && !wristHit(keyLeft(k), 470),
            "Gaps and stitching must be inert");
    }
    setup();
    const auto mount = space.panels.at(17).surface.pose;
    input.hands[0].squeeze = 1;
    space.input(input, .011f);
    require(!space.manipulating() && !count(space.pointer, UiEventKind::Down),
        "Wrist inspection must not grab a window or generate a native mouse press");
    space.syncInteraction(game, input);
    require(!space.panels.at(17).art.inspect,
        "Inspection request must keep the previously rendered hit rectangle until render");
    publishRawWrist(space, game, input);
    require(space.panels.at(17).art.inspect
            && std::abs(space.panels.at(17).surface.widthMeters - .213f) < .0001f,
        "Inspecting the gauges must preserve the bracer's width");
    requirePose(space.panels.at(17).surface.pose, mount,
        "Inspection must preserve the calibrated wrist mount and orientation");
    space.syncInteraction(game, input);
    require(space.panels.at(17).art.inspect, "Interaction must retain the submitted detail view");
    assign(input.hands[1].aim, compose(mount, {{.0152f, .0128f, .35f}, {}}));
    space.input(input, .011f);
    input.hands[1].trigger = 1;
    space.input(input, .011f);
    require(space.pointer.captured && count(space.pointer, UiEventKind::Down, 0) == 1
            && std::abs(space.pointer.x - 795) <= 3 && std::abs(space.pointer.y - 134) <= 3,
        "Wrist controls must map the visible position on a dial independently of desktop "
        "resolution");
    input.hands[1].trigger = 0;
    space.input(input, .011f);
    assign(input.hands[1].aim, {{20, 20, 20}, {}});
    space.input(input, .011f);
    publishRawWrist(space, game, input);
    require(!space.pointer.hover && input.uiInteractionActive && space.panels.at(17).art.inspect,
        "Held inspection must reserve UI input and avoid size oscillation when the ray leaves its "
        "edge");
    input.hands[0].squeeze = 0;
    space.input(input, .011f);
    space.syncInteraction(game, input);
    require(space.panels.at(17).art.inspect,
        "Inspection release must not shrink an invisible hit rectangle before its next render");
    publishRawWrist(space, game, input);
    require(!space.panels.at(17).art.inspect,
        "Releasing left grip must restore forearm size on render");

    for (unsigned loss = 0; loss < 4; ++loss) {
        setup();
        input.hands[0].squeeze = 1;
        space.input(input, .011f);
        publishRawWrist(space, game, input);
        if (loss == 0)
            input.focused = 0;
        else if (loss == 1)
            input.hands[0].tracked = 0;
        else if (loss == 2)
            input.hands[0].grip.position[0] = std::numeric_limits<float>::quiet_NaN();
        else
            input.hands[1].aimTracked = 0;
        space.input(input, .011f);
        publishRawWrist(space, game, input);
        require(!space.panels.at(17).art.inspect, "Focus or tracking loss must cancel inspection");
        input.focused = 1;
        input.hands[0].tracked = 1;
        assign(input.hands[0].grip, {{-.25f, 1.4f, -.45f}, multiply(yaw(.25f), palmUp(0))});
        input.hands[1].aimTracked = 1;
        publishRawWrist(space, game, input);
        space.input(input, .011f);
        publishRawWrist(space, game, input);
        require(!space.panels.at(17).art.inspect,
            "Held squeeze on recovery must not reopen inspection");
        input.hands[0].squeeze = 0;
        space.input(input, .011f);
        input.hands[0].squeeze = 1;
        space.input(input, .011f);
        publishRawWrist(space, game, input);
        require(space.panels.at(17).art.inspect,
            "Neutral then fresh tracked squeeze must recover inspection");
    }
    setup();
    assign(input.hands[1].aim, compose(space.panels.at(18).surface.pose, {{0, 0, .35f}, {}}));
    space.input(input, .011f);
    input.hands[0].squeeze = 1;
    space.input(input, .011f);
    publishRawWrist(space, game, input);
    require(!space.panels.at(17).art.inspect,
        "Pointing at an independent native window must not enlarge the wrist");
    assign(input.hands[1].aim, compose(space.panels.at(17).surface.pose, {{0, 0, .35f}, {}}));
    space.input(input, .011f);
    publishRawWrist(space, game, input);
    require(!space.panels.at(17).art.inspect,
        "Entering the HUD while left grip is already held must not start inspection");
    input.hands[0].squeeze = 0;
    space.input(input, .011f);
    input.hands[1].trigger = 1;
    space.input(input, .011f);
    require(space.pointer.captured, "Drag exclusion fixture must capture a native HUD control");
    input.hands[0].squeeze = 1;
    space.input(input, .011f);
    publishRawWrist(space, game, input);
    require(!space.panels.at(17).art.inspect,
        "An existing native widget drag must not change inspection scale");
    setup();
    input.hands[0].squeeze = 1;
    space.input(input, .011f);
    publishRawWrist(space, game, input);
    game.uiSurfaceCount = 1;
    game.uiSurfaces[0] = game.uiSurfaces[1];
    space.syncInteraction(game, input);
    require(
        !space.panels.count(17), "Closing the native wrist root must discard inspection ownership");
    setup();
    input.hands[0].aimTracked = 1;
    assign(input.hands[0].aim, compose(space.panels.at(18).surface.pose, {{0, 0, .35f}, {}}));
    assign(input.hands[1].aim, {{20, 20, 20}, {}});
    space.input(input, .011f);
    require(space.pointerHand == 0 && space.pointer.hover,
        "Inspection handoff fixture must start with the left ray owning an independent window");
    input.hands[1].trigger = 1;
    space.input(input, .011f);
    assign(input.hands[1].aim, compose(space.panels.at(17).surface.pose, {{0, 0, .35f}, {}}));
    input.hands[0].squeeze = 1;
    space.input(input, .011f);
    publishRawWrist(space, game, input);
    require(space.pointerHand == 1 && !space.pointer.captured
            && !count(space.pointer, UiEventKind::Down) && space.panels.at(17).art.inspect,
        "Inspection takeover must not replay a right trigger already held before the ray entered "
        "the wrist");
}
} // namespace

int main() {
    try {
        wristRenderPublication();
        forearmBracer();
        bracerSwing();
        angledPacking();
        handPacking();
        packingAcrossFlaps();
        armedReach();
        portableGear();
        inactiveHandRecovery();
        grabWithoutContact();
        modelsArriveLate();
        slateAndJournal();
        soloJournal();
        squadOrders();
        squadMoves();
        mapSends();
        mapKeys();
        mapCompany();
        mapBearing();
        mapWayfinding();
        newSaveMap();
        mapTownSnap();
        mapDrops();
        squadTargets();
        trading();
        seats();
        gearFiles();
        wristInspection();
        const Pose presented{{0, -.2f, -.45f}, {}};
        require(wristInView({}, presented, false), "A presented wrist must be readable");
        require(!wristInView({{}, yaw(.92f)}, presented, false)
                && wristInView({{}, yaw(.92f)}, presented, true),
            "The wrist must tolerate small excursions outside the entry cone");
        require(!wristInView({{}, yaw(1.5f)}, presented, true)
                && !wristInView({}, {presented.position, yaw(3.14f)}, true),
            "Looking away or turning the arm back disarms the bracer");
        requirePose(Desk{}.place({{0, 1.7f, 0}, {-.6f, 0, 0, .8f}}, 0, 0),
            Desk{}.place({{0, 1.7f, 0}, {}}, 0, 0),
            "Looking at the belt must not lower the workspace into the floor");
        UiSurface panel;
        panel.pose.position = {0, 1.5f, -1};
        UiPointerInput input;
        input.active = input.focused = input.tracked = true;
        input.aim.position = {0, 1.5f, 0};
        input.seconds = 1.f / 90;
        UiPointer router;
        auto result = router.update(panel, input);
        require(result.hover && result.x == 640 && result.y == 360, "Ray must hit panel center");
        input.buttons = 1;
        result = router.update(panel, input);
        require(result.captured && count(result, UiEventKind::Down, 0) == 1,
            "Trigger must start one left drag");
        require(result.events.front().kind == UiEventKind::Move, "Move must precede button down");
        result = router.update(panel, input);
        require(count(result, UiEventKind::Down) == 0, "Held trigger must not repeat press");
        input.aim.position.x = 2;
        result = router.update(panel, input);
        require(!result.hover && result.captured && result.x == 1279,
            "Drag must clamp to panel edge without dropping capture");
        input.buttons = 0;
        result = router.update(panel, input);
        require(count(result, UiEventKind::Up, 0) == 1 && !result.captured,
            "Release outside panel must finish drag");
        input.buttons = 1;
        router.update(panel, input);
        input.aim.position.x = 0;
        result = router.update(panel, input);
        require(count(result, UiEventKind::Down) == 0,
            "Entering panel with held trigger must not click");
        input.buttons = 0;
        router.update(panel, input);
        input.buttons = 3;
        result = router.update(panel, input);
        require(
            count(result, UiEventKind::Down, 0) == 1 && count(result, UiEventKind::Down, 1) == 1,
            "Left and right buttons are independent");
        input.focused = false;
        result = router.update(panel, input);
        require(count(result, UiEventKind::Up) == 2 && !result.captured,
            "Focus loss releases both owned buttons");
        result = router.update(panel, input);
        require(count(result, UiEventKind::Up) == 0, "Focus loss must not repeat releases");
        input.focused = true;
        result = router.update(panel, input);
        require(
            count(result, UiEventKind::Down) == 0, "Focus recovery must not replay held actions");
        input.buttons = 0;
        router.update(panel, input);
        input.buttons = 1;
        router.update(panel, input);
        input.tracked = false;
        result = router.update(panel, input);
        require(count(result, UiEventKind::Up) == 1, "Tracking loss cancels drag");
        input.tracked = true;
        input.buttons = 0;
        router.update(panel, input);
        input.buttons = 1;
        router.update(panel, input);
        ++panel.id;
        result = router.update(panel, input);
        require(count(result, UiEventKind::Up) == 1 && count(result, UiEventKind::Down) == 0,
            "Changing panels must release previous capture");
        input.buttons = 0;
        router.update(panel, input);
        input.buttons = 1;
        router.update(panel, input);
        panel.visible = false;
        result = router.update(panel, input);
        require(count(result, UiEventKind::Up) == 1, "Hidden UI must release capture");
        panel.visible = true;
        input.buttons = 0;
        router.update(panel, input);
        input.aim.orientation.x = std::numeric_limits<float>::quiet_NaN();
        result = router.update(panel, input);
        require(!result.hover, "Invalid poses must not produce pointer coordinates");
        input.aim.orientation = {};
        input.aim.position.z = -2;
        result = router.update(panel, input);
        require(!result.hover, "Back of panel must not receive clicks");
        input.aim.position.z = 0;
        router.update(panel, input);
        input.scroll = 1;
        int total = 0;
        for (int i = 0; i < 90; ++i) {
            result = router.update(panel, input);
            for (const auto& e : result.events)
                if (e.kind == UiEventKind::Scroll)
                    total += e.value;
        }
        require(total >= 600 && total <= 720,
            "Held scroll must have bounded repeat independent of frame count");
        panel.cropX = 400;
        panel.cropY = 200;
        panel.cropWidth = 300;
        panel.cropHeight = 180;
        input.scroll = 0;
        result = router.update(panel, input);
        require(result.x == 550 && result.y == 290,
            "Cropped panel must map back to native widget pixels");
        panel.interactionGroup = 900;
        input.buttons = 0;
        router.update(panel, input);
        input.buttons = 1;
        router.update(panel, input);
        ++panel.id;
        panel.cropX = 800;
        result = router.update(panel, input);
        require(result.captured && result.x == 950 && !count(result, UiEventKind::Up),
            "Item drag must cross independently placed windows in the same UI session");
        input.buttons = 0;
        result = router.update(panel, input);
        require(count(result, UiEventKind::Up) == 1,
            "Item drag must release in the destination window");

        // Hit selection and event routing must reject the same malformed data.
        // Otherwise an invalid front panel steals a valid window's pointer.
        auto invalidPanel = panel;
        invalidPanel.widthMeters = std::numeric_limits<float>::infinity();
        require(uiHit(invalidPanel, input.aim) < 0,
            "Non-finite panel dimensions must not steal hit selection");
        invalidPanel = panel;
        invalidPanel.pose.orientation.w = 2;
        require(
            uiHit(invalidPanel, input.aim) < 0, "Invalid panel orientation must not receive a hit");
        auto invalidAim = input.aim;
        invalidAim.orientation.w = 2;
        require(uiHit(panel, invalidAim) < 0, "Invalid aim orientation must not receive a hit");
        invalidPanel = panel;
        invalidPanel.cropWidth = panel.widthPixels;
        require(uiHit(invalidPanel, input.aim) < 0,
            "Crop must fit inside the native image before hit selection");
        input.buttons = 1;
        router.update(panel, input);
        result = router.update(invalidPanel, input);
        require(!result.hover && !result.captured && count(result, UiEventKind::Up, 0) == 1,
            "Malformed crop must cancel its owned click without mapping out-of-range pixels");
        invalidPanel.cropX = std::numeric_limits<unsigned>::max();
        result = router.update(invalidPanel, input);
        require(!result.hover && !count(result, UiEventKind::Move),
            "Overflowing crop coordinates must never emit native movement");

        UiSpace space{std::launch::deferred};
        OkvrGameState game{};
        OkvrFrameInput controls{};
        game.size = sizeof(game);
        game.abi = OKVR_GAME_ABI;
        game.ready = game.inGame = game.trackingOriginValid = 1;
        game.worldScale = 8.55f;
        game.absoluteTrackingOrigin.orientation[3] = 1;
        game.absoluteTrackingOrigin.position[0] = 1000;
        game.uiSurfaceCount = 2;
        game.uiSurfaces[0] = {17, OKVR_SURFACE_WRIST, 0, 550, 1280, 170, "HUD"};
        game.uiSurfaces[1] = {18, OKVR_SURFACE_WINDOW, 200, 100, 400, 500, "Inventory"};
        controls.size = sizeof(controls);
        controls.abi = OKVR_GAME_ABI;
        controls.width = 1280;
        controls.height = 720;
        controls.active = controls.focused = 1;
        controls.head.orientation[3] = 1;
        controls.head.position[1] = 1.7f;
        for (auto& h : controls.hands) {
            h.grip.orientation[3] = h.aim.orientation[3] = 1;
            h.tracked = h.aimTracked = 1;
        }
        controls.hands[0].grip.position[0] = -.3f;
        controls.hands[0].grip.position[1] = 1.2f;
        controls.hands[0].grip.orientation[2] = controls.hands[0].grip.orientation[3] = .70710678f;
        space.syncInteraction(game, controls);
        publishRawWrist(space, game, controls);
        const auto anchor = space.panels.at(18).world;
        require(!space.panels.at(17).surface.visible,
            "Resting wrist must leave the forward view clean");
        auto desk = space.panels.at(18).surface;
        require(desk.pose.position.y < 1.3f && rotate(desk.pose.orientation, {0, 0, 1}).y > .4f,
            "Window must open low and tilted toward the viewer");
        assign(controls.head, {{-.3f, 1.65f, .17f}, {-.70710678f, 0, 0, .70710678f}});
        publishRawWrist(space, game, controls);
        const auto wrist = space.panels.at(17).surface.pose.position;
        require(space.panels.at(17).surface.visible,
            "Looking at the presented wrist should reveal controls");
        game.absoluteTrackingOrigin.position[0] += 85.5f;
        const auto rotated = yaw(.8f);
        game.absoluteTrackingOrigin.orientation[1] = rotated.y;
        game.absoluteTrackingOrigin.orientation[3] = rotated.w;
        controls.head.position[0] += .5f;
        controls.hands[0].grip.position[0] += .2f;
        space.syncInteraction(game, controls);
        require(std::abs(space.panels.at(17).surface.pose.position.x - wrist.x) < .0001f,
            "Interaction must retain the last rendered wrist during fresh controller motion");
        publishRawWrist(space, game, controls);
        const auto recovered = compose(
            uiPose(game.absoluteTrackingOrigin), space.panels.at(18).surface.pose, game.worldScale);
        require(std::abs(recovered.position.x - anchor.position.x) < .001f
                && std::abs(recovered.position.z - anchor.position.z) < .001f,
            "Walking, snap turn and head motion must preserve absolute window anchor");
        require(std::abs(space.panels.at(17).surface.pose.position.x - wrist.x - .2f) < .0001f,
            "Wrist render follows the matching solved left arm without moving a floating window");
        controls.hands[1].grip.position[0] += .4f;
        space.syncInteraction(game, controls);
        require(std::abs(space.panels.at(17).surface.pose.position.x - wrist.x - .2f) < .0001f,
            "Right hand movement cannot move the left-arm HUD");
        controls.hands[1].secondary = 1;
        space.input(controls, .011f);
        space.syncInteraction(game, controls);
        require(space.panels.size() == 2, "B must not close or hide persistent native windows");
        // Aim right controller at the floating window and grab it, then move
        // while held. Releasing must preserve its final world transform.
        auto pose = space.panels.at(18).surface.pose;
        auto assign = [](OkvrPose& out, Pose p) {
            out.position[0] = p.position.x;
            out.position[1] = p.position.y;
            out.position[2] = p.position.z;
            out.orientation[0] = p.orientation.x;
            out.orientation[1] = p.orientation.y;
            out.orientation[2] = p.orientation.z;
            out.orientation[3] = p.orientation.w;
        };
        // Exercise the complete wrist route, including hit selection and native
        // events. A mount-only check missed contradictory hand ownership gates.
        UiSpace wristSpace;
        auto wristGame = game;
        auto wristControls = controls;
        wristControls.head.position[0] = -.1f;
        wristGame.uiSurfaceCount = 1;
        wristSpace.syncInteraction(wristGame, wristControls);
        publishRawWrist(wristSpace, wristGame, wristControls);
        const auto wristAim = compose(wristSpace.panels.at(17).surface.pose, {{0, 0, .3f}, {}});
        assign(wristControls.hands[1].aim, wristAim);
        wristControls.hands[0].aimTracked = 0;
        wristSpace.input(wristControls, .011f);
        wristSpace.input(wristControls, .011f);
        require(wristSpace.pointerHand == 1 && wristSpace.pointer.hover,
            "Right pointer must hover over the left forearm HUD");
        wristControls.hands[1].trigger = 1;
        wristSpace.input(wristControls, .011f);
        require(wristSpace.pointer.captured && count(wristSpace.pointer, UiEventKind::Down, 0) == 1,
            "Right trigger must deliver a native wrist click");
        require(wristControls.uiInteractionActive && wristControls.uiTargetId == 17,
            "Wrist click must reserve gameplay input and identify the native HUD");
        const auto validWristGrip = wristControls.hands[0].grip;
        wristControls.hands[0].grip.position[0] = std::numeric_limits<float>::quiet_NaN();
        wristSpace.syncInteraction(wristGame, wristControls);
        publishRawWrist(wristSpace, wristGame, wristControls);
        wristSpace.input(wristControls, .011f);
        require(!wristSpace.panels.at(17).surface.visible && !wristSpace.pointer.captured
                && count(wristSpace.pointer, UiEventKind::Up, 0) == 1,
            "Invalid tracked wrist pose must hide the HUD and release its owned click");
        wristControls.hands[0].grip = validWristGrip;
        wristControls.hands[1].trigger = 0;
        wristSpace.syncInteraction(wristGame, wristControls);
        publishRawWrist(wristSpace, wristGame, wristControls);
        wristSpace.input(wristControls, .011f);
        wristControls.hands[1].trigger = 1;
        wristSpace.input(wristControls, .011f);
        wristControls.hands[0].tracked = 0;
        wristSpace.syncInteraction(wristGame, wristControls);
        wristSpace.input(wristControls, .011f);
        require(!wristSpace.pointer.captured && count(wristSpace.pointer, UiEventKind::Up, 0) == 1,
            "Losing the HUD arm must release its captured click");
        wristControls.hands[0].tracked = wristControls.hands[0].aimTracked = 1;
        wristControls.hands[1].aimTracked = 0;
        wristControls.hands[1].trigger = 0;
        assign(wristControls.hands[0].aim, wristAim);
        wristControls.hands[0].trigger = 1;
        wristSpace.syncInteraction(wristGame, wristControls);
        publishRawWrist(wristSpace, wristGame, wristControls);
        wristSpace.input(wristControls, .011f);
        wristSpace.input(wristControls, .011f);
        require(wristSpace.panels.at(17).surface.visible,
            "The self-pointer fixture must retain a visibly published wrist");
        require(!wristSpace.pointer.hover && !wristSpace.pointer.captured,
            "The HUD arm cannot operate its own wrist display");
        assign(controls.hands[1].aim, compose(pose, {{0, 0, .5f}, {}}));
        assign(controls.hands[1].grip, uiPose(controls.hands[1].aim));
        space.input(controls, .011f);
        space.input(controls, .011f);
        controls.hands[1].squeeze = 1;
        space.input(controls, .011f);
        require(space.manipulating(), "Grip at a window must begin spatial manipulation");
        controls.hands[1].grip.position[1] += .3f;
        space.input(controls, .011f);
        controls.hands[1].squeeze = 0;
        space.input(controls, .011f);
        const auto moved = space.panels.at(18).world;
        space.syncInteraction(game, controls);
        require(!space.manipulating()
                && std::abs(moved.position.y - anchor.position.y - 2.565f) < .001f,
            "Grip moves a panel in 3D and release pins it in the world");
        game.uiSurfaceCount = 3;
        game.uiSurfaces[2] = {19, OKVR_SURFACE_ADORNMENT, 280, 180, 40, 40, "Drag item", 18};
        space.syncInteraction(game, controls);
        require(std::abs(space.panels.at(19).surface.widthMeters
                    - space.panels.at(18).surface.widthMeters * .1f)
                < .0001f,
            "Dragged item preview must use its owner's pixel scale");
        auto localPreview =
            relativePose(space.panels.at(18).surface.pose, space.panels.at(19).surface.pose);
        require(std::abs(localPreview.position.z - .004f) < .0001f,
            "Drag preview must remain attached just above its destination panel");
        game.uiSurfaces[2].kind = OKVR_SURFACE_DRAG;
        game.uiSurfaces[2].x = 600;
        space.target = 18;
        space.pointer.x = 400;
        space.pointer.y = 350;
        space.syncInteraction(game, controls);
        localPreview =
            relativePose(space.panels.at(18).surface.pose, space.panels.at(19).surface.pose);
        require(std::abs(localPreview.position.x) < .0001f
                && std::abs(localPreview.position.y) < .0001f,
            "Drag icon must follow VR hit pixels even when native icon position uses the desktop "
            "mouse");
        game.uiSurfaceCount = 1;
        space.syncInteraction(game, controls);
        require(!space.panels.count(18) && !space.panels.count(19) && space.panels.count(17),
            "Native close destroys its panel and transient previews");

        OkvrGameState switchGame{};
        OkvrFrameInput switchControls{};
        switchGame.inGame = switchGame.trackingOriginValid = 1;
        switchGame.worldScale = 1;
        switchGame.absoluteTrackingOrigin.orientation[3] = 1;
        switchGame.uiSurfaceCount = 1;
        switchGame.uiSurfaces[0] = {
            30, OKVR_SURFACE_WINDOW, 200, 100, 400, 500, "Controller handoff"};
        switchControls.width = 1280;
        switchControls.height = 720;
        switchControls.active = switchControls.focused = 1;
        switchControls.head.orientation[3] = 1;
        for (auto& h : switchControls.hands) {
            h.grip.orientation[3] = h.aim.orientation[3] = 1;
            h.tracked = h.aimTracked = 1;
        }
        UiSpace switchSpace;
        switchSpace.syncInteraction(switchGame, switchControls);
        const auto switchAim = compose(switchSpace.panels.at(30).surface.pose, {{0, 0, .5f}, {}});
        for (auto& h : switchControls.hands) {
            assign(h.aim, switchAim);
            assign(h.grip, switchAim);
        }
        switchSpace.input(switchControls, .011f);
        require(switchSpace.pointerHand == 1 && switchSpace.pointer.hover,
            "Unpressed controllers must preserve default right pointer ownership");
        switchControls.hands[0].trigger = 1;
        switchSpace.input(switchControls, .011f);
        require(switchSpace.pointerHand == 0 && switchSpace.pointer.captured
                && count(switchSpace.pointer, UiEventKind::Down, 0) == 1,
            "A fresh left trigger must click on the same frame that it takes pointer ownership");
        require(switchSpace.pointer.events.front().kind == UiEventKind::Move,
            "Controller handoff must move to the new ray before clicking");
        switchControls.hands[0].trigger = 0;
        switchSpace.input(switchControls, .011f);
        switchSpace.input(switchControls, .011f);
        require(switchSpace.pointerHand == 1,
            "Release must allow the right controller to recover pointer ownership");
        switchControls.hands[0].select = 1;
        switchSpace.input(switchControls, .011f);
        require(switchSpace.pointerHand == 0 && switchSpace.pointer.captured
                && count(switchSpace.pointer, UiEventKind::Down, 0) == 1,
            "A simple-controller select press must take ownership and click immediately");
        switchControls.hands[0].select = 0;
        switchSpace.input(switchControls, .011f);
        switchSpace.input(switchControls, .011f);
        switchControls.hands[0].primary = 1;
        switchSpace.input(switchControls, .011f);
        require(switchSpace.pointerHand == 0 && switchSpace.pointer.captured
                && count(switchSpace.pointer, UiEventKind::Down, 1) == 1,
            "A left primary press must take ownership and deliver the contextual native action "
            "immediately");
        switchControls.hands[0].primary = 0;
        switchSpace.input(switchControls, .011f);
        switchSpace.input(switchControls, .011f);
        switchControls.hands[0].aim.position[0] += 3;
        switchControls.hands[0].trigger = 1;
        switchSpace.input(switchControls, .011f);
        assign(switchControls.hands[0].aim, switchAim);
        switchSpace.input(switchControls, .011f);
        require(switchSpace.pointerHand == 0 && switchSpace.pointer.hover
                && !switchSpace.pointer.captured && !count(switchSpace.pointer, UiEventKind::Down),
            "Taking ownership with a previously held trigger must not replay a click");
        switchControls.hands[0].trigger = 0;
        switchSpace.input(switchControls, .011f);
        switchControls.hands[0].squeeze = 1;
        switchSpace.input(switchControls, .011f);
        require(switchSpace.pointerHand == 0 && switchSpace.manipulating(),
            "A fresh left grip must grab on the same frame that it takes pointer ownership");
        const auto beforeInvalidGrip = switchSpace.panels.at(30).world;
        switchControls.hands[0].grip.position[0] = std::numeric_limits<float>::quiet_NaN();
        switchSpace.input(switchControls, .011f);
        require(!switchSpace.manipulating() && uiPoseValid(switchSpace.panels.at(30).world)
                && switchSpace.panels.at(30).world.position.x == beforeInvalidGrip.position.x,
            "Invalid tracked grip must release manipulation and preserve the last valid window "
            "anchor");
        switchControls.hands[0].squeeze = 0;
        assign(switchControls.hands[0].grip, switchAim);
        switchControls.active = 0;
        switchSpace.input(switchControls, .011f);
        switchControls.hands[0].trigger = 1;
        switchControls.active = 1;
        switchSpace.input(switchControls, .011f);
        require(!switchSpace.pointer.captured && !count(switchSpace.pointer, UiEventKind::Down),
            "Session activation must still suppress held trigger input after a handoff");
        switchGame.uiSurfaces[0].x = std::numeric_limits<int32_t>::max();
        switchGame.uiSurfaces[0].width = std::numeric_limits<int32_t>::max();
        switchSpace.syncInteraction(switchGame, switchControls);
        require(switchSpace.panels.empty(),
            "Overflowing native crop descriptors must be rejected without creating a panel");

        okvr_game::UiShortcutRouter shortcuts;
        okvr_game::UiShortcutContext native;
        native.available = native.world = true;
        OkvrFrameInput buttons{};
        buttons.active = buttons.focused = 1;
        for (auto& h : buttons.hands) {
            h.tracked = 1;
            h.grip.orientation[3] = 1;
        }
        {
            auto belt = buttons;
            okvr_game::UiShortcutRouter hip;
            assign(belt.head, {{0, 1.7f, 0}, {}});
            auto& left = belt.hands[0];
            assign(left.grip, {{-.27f, .94f, 0}, {}});
            hip.update(belt, native);
            left.squeeze = 1;
            require(hip.update(belt, native).menus == 1 && !hip.update(belt, native).menus,
                "Hip squeeze toggles inventory once");
            belt.focused = 0;
            hip.update(belt, native);
            belt.focused = 1;
            require(!hip.update(belt, native).menus,
                "Focus recovery must not repeat a held hip squeeze");
            left.squeeze = 0;
            hip.update(belt, native);
            left.squeeze = 1;
            left.grip.position[1] = 1.4f;
            require(!hip.update(belt, native).menus, "Raised grip cannot open inventory");
            left.grip.position[1] = .94f;
            require(!hip.update(belt, native).menus,
                "Moving a held grip into the belt cannot open inventory");
            // The reach is judged at the palm, however the wrist is turned.
            const Quat turn =
                multiply(multiply(yaw(.5f), Quat{std::sin(-.6f), 0, 0, std::cos(.6f)}),
                    Quat{0, 0, std::sin(.4f), std::cos(.4f)});
            for (float drop : {.56f, .92f, .52f, .96f}) {
                left.squeeze = 0;
                hip.update(belt, native);
                left.squeeze = 1;
                const Vec3 palm{-.27f, 1.7f - drop, 0}, reach = rotate(turn, palmPoint(0));
                assign(left.grip, {{palm.x - reach.x, palm.y - reach.y, palm.z - reach.z}, turn});
                require(hip.update(belt, native).menus == (drop > .54f && drop < .94f ? 1u : 0u),
                    "The hip reach did not follow the palm");
            }
        }
        buttons.hands[0].primary = 1;
        require(!shortcuts.update(buttons, native).menus,
            "Initial held menu button must wait for a tracked neutral sample");
        buttons.hands[0].secondary = 1;
        require(shortcuts.update(buttons, native).menus == 2,
            "Neutral recovery must arm each button independently");
        buttons.hands[0].primary = buttons.hands[0].secondary = 0;
        shortcuts.update(buttons, native);
        buttons.hands[0].primary = 1;
        require(shortcuts.update(buttons, native).menus == 1,
            "Fresh left primary must retain inventory shortcut");
        require(
            !shortcuts.update(buttons, native).menus, "Held inventory shortcut must never repeat");
        buttons.hands[0].tracked = 0;
        buttons.hands[0].primary = 0;
        shortcuts.update(buttons, native);
        buttons.hands[0].tracked = 1;
        buttons.hands[0].primary = 1;
        require(!shortcuts.update(buttons, native).menus,
            "Tracking recovery with a physically held button must not open inventory");
        buttons.hands[0].primary = 0;
        shortcuts.update(buttons, native);
        buttons.hands[0].primary = 1;
        require(shortcuts.update(buttons, native).menus == 1,
            "Tracking recovery must allow a new press after neutral");
        buttons.hands[0].grip.position[0] = std::numeric_limits<float>::quiet_NaN();
        buttons.hands[0].primary = 0;
        shortcuts.update(buttons, native);
        buttons.hands[0].grip.position[0] = 0;
        buttons.hands[0].primary = 1;
        require(!shortcuts.update(buttons, native).menus,
            "Invalid tracked grip must disarm shortcuts until neutral recovery");
        buttons.hands[1].stickClick = 1;
        require(shortcuts.update(buttons, native).replies == 8,
            "An invalid or recovering left hand must not block a fresh right pause shortcut");
        native.dialogue = true;
        require(!shortcuts.update(buttons, native).replies,
            "A menu press held while dialogue opens must not select a reply");
        buttons.hands[0].primary = buttons.hands[0].secondary = buttons.hands[1].primary =
            buttons.hands[1].stickClick = 0;
        shortcuts.update(buttons, native);
        buttons.hands[1].tracked = 0;
        buttons.hands[1].primary = 1;
        buttons.hands[0].secondary = 1;
        require(shortcuts.update(buttons, native).replies == 4,
            "Dialogue must accept the tracked left response without accepting an untracked right "
            "response");
        buttons.hands[1].tracked = 1;
        require(!shortcuts.update(buttons, native).replies,
            "Held right reply must not fire when its controller recovers");
        buttons.hands[0].secondary = buttons.hands[1].primary = 0;
        shortcuts.update(buttons, native);
        buttons.hands[0].primary = buttons.hands[0].secondary = buttons.hands[1].primary =
            buttons.hands[1].stickClick = 1;
        require(shortcuts.update(buttons, native).replies == 15,
            "All four native dialogue shortcut mappings must remain available");
        native.modal = true;
        buttons.hands[0].primary = buttons.hands[0].secondary = buttons.hands[1].primary =
            buttons.hands[1].stickClick = 0;
        shortcuts.update(buttons, native);
        buttons.hands[1].primary = 1;
        require(!shortcuts.update(buttons, native).replies,
            "An unrelated native modal must prevent direct dialogue response activation");
        native.modal = false;
        require(!shortcuts.update(buttons, native).replies,
            "Closing a modal must not replay its held response button");
        buttons.hands[1].primary = 0;
        shortcuts.update(buttons, native);
        buttons.hands[1].primary = 1;
        require(shortcuts.update(buttons, native).replies == 1,
            "Dialogue shortcut must recover after modal close and neutral");
        native.dialogue = false;
        buttons.hands[1].primary = 0;
        buttons.hands[0].primary = 0;
        shortcuts.update(buttons, native);
        buttons.uiInteractionActive = 1;
        shortcuts.update(buttons, native);
        buttons.hands[0].primary = 1;
        require(!shortcuts.update(buttons, native).menus,
            "Pointer contextual click must not also open inventory");
        buttons.uiInteractionActive = 0;
        require(!shortcuts.update(buttons, native).menus,
            "Pointer capture exit must not replay a held contextual click");
        buttons.hands[0].primary = 0;
        shortcuts.update(buttons, native);
        buttons.uiInteractionActive = buttons.uiResting = 1;
        shortcuts.update(buttons, native);
        buttons.hands[0].primary = 1;
        require(shortcuts.update(buttons, native).menus == 1,
            "X must put the pack away while a pointer rests on it");
        buttons.hands[0].primary = 0;
        buttons.uiInteractionActive = buttons.uiResting = 0;
        shortcuts.update(buttons, native);
        native.modal = true;
        buttons.hands[0].primary = 1;
        buttons.hands[1].stickClick = 1;
        const auto modalActions = shortcuts.update(buttons, native);
        require(!modalActions.menus && !modalActions.replies,
            "A native modal must block inventory, stats and pause shortcuts");
        native.modal = false;
        shortcuts.update(buttons, native);
        buttons.hands[0].primary = buttons.hands[1].stickClick = 0;
        shortcuts.update(buttons, native);
        native.editor = true;
        buttons.hands[0].secondary = 1;
        require(!shortcuts.update(buttons, native).menus,
            "Character editor must not receive global stats shortcuts");
        native.editor = false;
        buttons.hands[0].secondary = 0;
        shortcuts.update(buttons, native);
        buttons.focused = 0;
        shortcuts.update(buttons, native);
        buttons.focused = 1;
        buttons.hands[0].secondary = 1;
        require(!shortcuts.update(buttons, native).menus,
            "Focus recovery must require a new stats press after neutral");
        buttons.hands[0].secondary = 0;
        shortcuts.update(buttons, native);
        native.loading = true;
        shortcuts.update(buttons, native);
        native.loading = false;
        buttons.hands[0].secondary = 1;
        require(!shortcuts.update(buttons, native).menus,
            "Loading recovery must not replay a held menu shortcut");
        buttons.hands[0].secondary = 0;
        shortcuts.update(buttons, native);
        shortcuts.reset();
        buttons.hands[0].primary = 1;
        require(!shortcuts.update(buttons, native).menus,
            "Stale queue cancellation must disarm held shortcuts");
        std::cout << "VR UI solved-wrist frame joins, reach/orientation correction, ray mapping, "
                     "left/right drag, recovery, panel lifetime and scrolling passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
