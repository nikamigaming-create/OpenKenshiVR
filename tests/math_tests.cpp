// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/math.hpp"
#include "okvr/eye_size.hpp"
#include <iostream>
#include <cstdlib>
using namespace okvr;

void near(float a, float b, const char* label) {
    if (std::abs(a - b) > 0.0001f) {
        std::cerr << label << ": " << a << " != " << b << '\n';
        std::exit(1);
    }
}

float project(const Mat4& m, Vec3 p, int row) {
    return (m.m[row][0] * p.x + m.m[row][1] * p.y + m.m[row][2] * p.z + m.m[row][3]) / (-p.z);
}

// Written from the OpenXR definition of a grip pose, not from the code.
void handOnController() {
    for (unsigned side = 0; side < 2; ++side) {
        // Forearm level, thumb up: the handle stands upright (-Z is up) and
        // +X points to the right through either palm.
        const Pose grip{{.2f, 1.f, -.4f}, {std::sin(.785398163f), 0, 0, std::cos(.785398163f)}};
        const Vec3 thumb = rotate(grip.orientation, {0, 0, -1}),
                   through = rotate(grip.orientation, {1, 0, 0});
        near(thumb.y, 1, "An upright handle");
        near(through.x, 1, "The palm axis");
        const Pose hand = handFromGrip(grip, side);
        const Vec3 fingers = rotate(hand.orientation, {0, 0, -1}),
                   up = rotate(hand.orientation, {0, 1, 0}),
                   back = rotate(hand.orientation, {side ? 1.f : -1.f, 0, 0});
        near(fingers.z, -1, "Fingers must point ahead");
        near(fingers.y, 0, "Fingers must be level");
        near(up.y, 1, "The thumb must be on top");
        // The left palm faces right, the right palm faces left.
        near(back.x, side ? 1.f : -1.f, "The palms must face each other");
        near(hand.position.z, -.4f + wristBehindPalm, "The wrist must lie behind the palm");
        near(hand.position.y, 1, "The wrist must be level with the palm");
        near(hand.position.x, .2f + (side ? 1.f : -1.f) * wristAbovePalm,
            "The wrist must be on the back's side of the handle");
        // Turning the controller turns the hand about the palm, not the wrist.
        const Pose tipped = handFromGrip(grip, side, .4f);
        const Vec3 palm = compose(tipped, {palmPoint(side), {}}).position;
        near(palm.x, .2f, "palm x");
        near(palm.y, 1, "palm y");
        near(palm.z, -.4f, "palm z");
        near(rotate(tipped.orientation, {0, 0, -1}).y, std::sin(.4f),
            "Positive pitch raises the thumb and the fingers");
    }
}

void eyeSizes() {
    auto same = [](EyeSize a, unsigned w, unsigned h) {
        if (a.width != w || a.height != h) {
            std::cerr << "eye size " << a.width << "x" << a.height << '\n';
            std::exit(1);
        }
    };
    same(chooseEyeSize({1440, 1600}, {4096, 4096}, 1, 16), 1440, 1600);
    same(chooseEyeSize({1440, 1600}, {4096, 4096}, .5f, 16), 720, 800);
    same(chooseEyeSize({3000, 3200}, {2048, 2048}, 1, 16), 1920, 2048);
    same(chooseEyeSize({0, 1600}, {}, 1, 16), 0, 0);
    const auto capped = chooseEyeSize({2496, 2592}, {8192, 8192}, 1, 2.6f);
    if (capped.width * capped.height > 2600000u || capped.width * capped.height < 2500000u
        || capped.width % 8 || capped.height % 8)
        std::exit(1);
    // Rounding to eights may bend the shape by half a percent, no more.
    if (std::abs(float(capped.width) / capped.height - 2496.f / 2592) > .005f)
        std::exit(1);
}

int main() {
    handOnController();
    eyeSizes();
    Fov f{-0.9f, 0.7f, 0.8f, -0.6f};
    for (bool d3d : {false, true}) {
        const auto m = projection(f, 0.1f, 100.f, d3d);
        near(project(m, {std::tan(f.left), 0, -1}, 0), -1, "left boundary");
        near(project(m, {std::tan(f.right), 0, -1}, 0), 1, "right boundary");
        near(project(m, {0, std::tan(f.up), -1}, 1), 1, "upper boundary");
        near(project(m, {0, std::tan(f.down), -1}, 1), -1, "lower boundary");
        near(project(m, {0, 0, -0.1f}, 2), d3d ? 0.f : -1.f, "near depth");
        near(project(m, {0, 0, -100}, 2), 1, "far depth");
        near(project(projection(f, 0.1f, 0, d3d), {0, 0, -100000}, 2), 1, "infinite far");
    }
    Pose origin{{10, 2, -4}, yaw(1.2f)};
    Vec3 localHead{0.3f, 1.7f, -0.2f};
    const auto before = compose(origin, {localHead, {}}, 100);
    const auto turned = turnAboutHead(origin, localHead, 0.785398f, 100);
    const auto after = compose(turned, {localHead, {}}, 100);
    near(before.position.x, after.position.x, "turn pivot X");
    near(before.position.z, after.position.z, "turn pivot Z");
    auto v = view(before);
    for (int i = 0; i < 3; ++i)
        near(v.m[i][0] * before.position.x + v.m[i][1] * before.position.y
                + v.m[i][2] * before.position.z + v.m[i][3],
            0, "view origin");
    auto left = compose(origin, {{-0.032f, 0, 0}, {}}, 100),
         right = compose(origin, {{0.032f, 0, 0}, {}}, 100);
    auto delta = right.position - left.position;
    near(std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z), 6.4f, "scaled IPD");
    bool rejected = false;
    try {
        projection(f, 0, 100);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    if (!rejected)
        return 2;
    const auto vp = multiply(projection(f, .1f, 100, true), view({{2, 3, 4}, yaw(.6f)}));
    const auto identity = multiply(vp, inverse(vp));
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col)
            near(identity.m[row][col], row == col ? 1.f : 0.f, "General view-projection inverse");
    rejected = false;
    try {
        inverse(Mat4{});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    if (!rejected)
        return 3;
    const Pose head{{3, 1.6f, -2}, yaw(.7f)};
    const Pose eyePoses[2]{compose(head, {{-.036f, 0, -.004f}, yaw(.12f)}),
        compose(head, {{.036f, 0, -.004f}, yaw(-.12f)})};
    const Fov eyeFovs[2]{{-.9f, .7f, .8f, -.6f}, {-.7f, .9f, .8f, -.6f}};
    const auto enclosure = stereoCullingFrustum(head, eyePoses, eyeFovs, .03f, 200.f);
    const auto camera =
        multiply(projection(enclosure.fov, enclosure.nearZ, enclosure.farZ, true), view(head));
    for (unsigned eye = 0; eye < 2; ++eye)
        for (float depth : {.03f, .1f, 1.f, 20.f, 200.f})
            for (float x : {eyeFovs[eye].left, eyeFovs[eye].right})
                for (float y : {eyeFovs[eye].down, eyeFovs[eye].up}) {
                    const auto point = compose(eyePoses[eye],
                        {{std::tan(x) * depth, std::tan(y) * depth, -depth},
                            {}}).position;
                    const float a[4]{point.x, point.y, point.z, 1};
                    float clip[4]{};
                    for (unsigned row = 0; row < 4; ++row)
                        for (unsigned col = 0; col < 4; ++col)
                            clip[row] += camera.m[row][col] * a[col];
                    if (clip[3] <= 0 || std::abs(clip[0]) > clip[3] + .00001f
                        || std::abs(clip[1]) > clip[3] + .00001f || clip[2] < -.00001f
                        || clip[2] > clip[3] + .00001f) {
                        std::cerr << "Eye-visible corner culled by center camera\n";
                        return 4;
                    }
                }
    rejected = false;
    try {
        const Pose behind[2]{{{0, 0, 1}, {}}, {{0, 0, 1}, {}}};
        stereoCullingFrustum({}, behind, eyeFovs, .03f, 200);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    if (!rejected)
        return 5;
    std::cout << "Projection boundaries, depth conventions, camera inverse, IPD and head-pivot "
                 "tests passed\n";
}
