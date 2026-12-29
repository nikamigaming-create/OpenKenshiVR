// SPDX-License-Identifier: GPL-3.0-or-later
#include "comfort.hpp"
#include "okvr/rig_options.hpp"
#include <windows.h>
#include <filesystem>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace okvr;

void require(bool pass, const char* message) {
    if (!pass)
        throw std::runtime_error(message);
}

void settings() {
    wchar_t file[MAX_PATH]{};
    const auto dir = std::filesystem::temp_directory_path();
    require(GetTempFileNameW(dir.c_str(), L"rig", 0, file) != 0, "No temporary profile");
    struct Remove {
        const wchar_t* path;
        ~Remove() { DeleteFileW(path); }
    } remove{file};
    const RigOptions standard;
    require(readRigOptions(file) == standard && standard.snapDegrees == 30
            && !standard.vignette && standard.pulse(.75f) == .75f,
        "An empty profile changed the defaults");
    RigOptions rig;
    rig.arms = 2;
    rig.reach = 0;
    rig.height = 2;
    rig.reading = 2;
    rig.snapDegrees = 0;
    rig.vibration = 1;
    rig.vignette = 2;
    require(writeRigOptions(file, rig) && readRigOptions(file) == rig,
        "The journal did not restore every setting");
    require(WritePrivateProfileStringW(L"rig", L"book_size", L"2xl", file)
            && WritePrivateProfileStringW(L"rig", L"bracers", L"-1", file)
            && WritePrivateProfileStringW(L"rig", L"snap_degrees", L"19", file)
            && WritePrivateProfileStringW(L"rig", L"vignette", L"9", file),
        "Could not arrange the damaged settings fixture");
    const auto repaired = readRigOptions(file);
    require(repaired.arms == 3 && repaired.snapDegrees == 30 && repaired.reading == 1
            && !repaired.vignette && repaired.height == 2 && repaired.vibration == 1,
        "Invalid fields affected the rest of the profile");
    require(std::abs(rig.pulse(.75f) - .30f) < .0001f && !rig.pulse(-1)
            && !rig.pulse(std::numeric_limits<float>::quiet_NaN()), "Unsafe light vibration");
    rig.vibration = 0;
    require(!rig.pulse(1), "Off still sent a pulse");
    require(writeRigOptions(file, rig) && readRigOptions(file) == rig,
        "A new choice could not replace a damaged profile");
}

struct Travel {
    OkvrGameState game{};
    OkvrFrameInput input{};
    MotionVignette mask;
    Travel() {
        game.inGame = game.trackingOriginValid = game.characterCanAct = 1;
        input.active = input.focused = input.hands[0].tracked = 1;
        input.hands[0].grip.orientation[3] = input.head.orientation[3] = 1;
        input.predictedTime = 1000000000;
        mask.update(input, game, 2);
    }
    float step(unsigned setting = 2, int64_t ns = 10000000) {
        game.frameId = ++input.frameId;
        input.predictedTime += ns;
        mask.update(input, game, setting);
        return mask.opacity();
    }
};

void travel() {
    Travel t;
    auto& stick = t.input.hands[0];
    stick.stickX = .2f;
    for (int i = 0; i < 40; ++i) {
        const auto q = yaw(i * .1f);
        t.input.head.orientation[1] = q.y;
        t.input.head.orientation[3] = q.w;
        t.input.head.position[0] = std::sin(i * .2f);
        require(!t.step(), "A lean, turn or centred stick dimmed the world");
    }
    stick.stickX = 1;
    require(!t.step(0), "Default play enabled the vignette");
    t.game.uiDialogue = 1;
    require(!t.step(), "A conversation caused motion shading");
    t.game.uiDialogue = 0;
    t.input.uiInteractionActive = 1;
    require(!t.step(), "Moving a panel caused motion shading");
    t.input.uiInteractionActive = 0;
    Travel slower = t;
    const float onset = t.step();
    require(onset > 0 && onset < .2f, "The vignette snapped on");
    for (int i = 1; i < 20; ++i)
        t.step();
    for (int i = 0; i < 10; ++i)
        slower.step(2, 20000000);
    const float dark = t.mask.opacity();
    require(dark > .85f && std::abs(slower.mask.opacity() - dark) < .0001f,
        "The vignette depends on frame rate");
    stick.stickX = 0;
    const float fading = t.step();
    require(fading > 0 && fading < dark, "Stopping travel snapped the field of view");
    for (int i = 0; i < 100; ++i)
        t.step();
    require(!t.mask.opacity(), "Motion shading lingered while standing still");
    stick.stickY = -1;
    for (int i = 0; i < 100; ++i)
        t.step(1);
    require(t.mask.opacity() == .52f, "Light mode used the wrong strength");
    t.input.focused = 0;
    require(!t.step(), "A focus change reused old movement");
    t.input.focused = 1;
    require(t.step() && !t.step(2, 500000000), "A stale interval did not reset the fade");
    stick.stickY = std::numeric_limits<float>::quiet_NaN();
    require(!t.step(), "An invalid stick dimmed the world");
    stick.stickY = 1;
    t.game.loading = 1;
    require(!t.step(), "A load screen received movement shading");
}
} // namespace

int main() {
    try {
        settings();
        travel();
        std::cout << "Rig profile, vibration and movement vignette passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
