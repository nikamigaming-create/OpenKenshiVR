// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/xr_host.hpp"
#include "okvr/test_scene.hpp"
#include "okvr/log.hpp"
#include <charconv>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace okvr;
constexpr UINT eyeWidth = 1280, eyeHeight = 720;

struct Options {
    unsigned frames = 120;
    bool exerciseHaptics = false;
    std::filesystem::path output = "local/probe";
};

unsigned parseFrames(const std::string& value) {
    unsigned frames = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), frames);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
        throw std::runtime_error("Frame count must be an integer in 1..10000");
    if (frames < 1 || frames > 10000)
        throw std::runtime_error("Frame count must be 1..10000");
    return frames;
}

Options parseOptions(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string name = argv[i];
        const bool hasValue = i + 1 < argc;
        if (name == "--frames" && hasValue)
            options.frames = parseFrames(argv[++i]);
        else if (name == "--out" && hasValue)
            options.output = argv[++i];
        else if (name == "--exercise-haptics")
            options.exerciseHaptics = true;
        else
            throw std::runtime_error(
                "Usage: okvr_probe [--frames N] [--out DIRECTORY] [--exercise-haptics]");
    }
    return options;
}

ComPtr<ID3D11Device> createDevice() {
    ComPtr<ID3D11Device> device;
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &level, 1,
            D3D11_SDK_VERSION, &device, nullptr, nullptr)))
        throw std::runtime_error("D3D11 device creation failed");
    return device;
}

// One line for each submitted frame: its poses and controller samples.
class Trace {
public:
    explicit Trace(const std::filesystem::path& path) {
        file_.exceptions(std::ios::failbit | std::ios::badbit);
        file_.open(path);
        file_ << "frame,predicted_time,head_x,head_y,head_z,left_x,right_x,left_tracked,right_"
                 "tracked,left_select,right_select,left_stick_x,left_stick_y,right_stick_x,right_"
                 "stick_y,focused,right_aim_tracked,right_trigger,right_squeeze,right_primary,"
                 "right_secondary,right_stick_click,right_menu,haptic_accepted\n";
    }

    void write(const XrHost& xr, bool hapticAccepted) {
        const auto head = xr.head().position;
        const auto& l = xr.hand(0);
        const auto& r = xr.hand(1);
        file_ << xr.submittedFrames() << ',' << xr.predictedTime() << ',' << head.x << ',' << head.y
              << ',' << head.z << ',' << xr.eye(0).pose.position.x << ','
              << xr.eye(1).pose.position.x << ',' << l.tracked << ',' << r.tracked << ','
              << l.select << ',' << r.select << ',' << l.stickX << ',' << l.stickY << ','
              << r.stickX << ',' << r.stickY << ',' << xr.focused() << ',' << r.aimTracked << ','
              << r.trigger << ',' << r.squeeze << ',' << r.primary << ',' << r.secondary << ','
              << r.stickClick << ',' << r.menu << ',' << hapticAccepted << '\n';
    }

    void close() { file_.close(); }

private:
    std::ofstream file_;
};

bool exerciseHaptics(XrHost& xr) {
    if (xr.haptic(2, .1f, .01f) || xr.haptic(1, .1f, 0))
        throw std::runtime_error("Invalid haptic request was accepted");
    return xr.haptic(1, .1f, .01f);
}

void submitFrames(XrHost& xr, TestScene& scene, const Options& options) {
    constexpr auto patience = std::chrono::seconds(45);
    Trace trace(options.output / "frames.csv");
    bool hapticAccepted = false;
    const auto start = std::chrono::steady_clock::now();
    while (xr.submittedFrames() < options.frames && !xr.exiting()) {
        if (std::chrono::steady_clock::now() - start > patience)
            throw std::runtime_error("Timed out waiting for simulator frames");
        if (!xr.begin()) {
            Sleep(5);
            continue;
        }
        auto* target = xr.acquireStereoTarget();
        scene.renderStereo(target, xr.eye(0), xr.eye(1), xr.hand(0), xr.hand(1));
        if (xr.submittedFrames() == options.frames - 1) {
            scene.save(target, 0, options.output / "left.bmp");
            scene.save(target, 1, options.output / "right.bmp");
        }
        xr.releaseStereoTarget();
        if (options.exerciseHaptics && !hapticAccepted && xr.focused())
            hapticAccepted = exerciseHaptics(xr);
        trace.write(xr, hapticAccepted);
        xr.end();
    }
    if (xr.submittedFrames() != options.frames)
        throw std::runtime_error("Runtime exited before completing requested frames");
    if (options.exerciseHaptics && !hapticAccepted)
        throw std::runtime_error("Runtime did not accept haptic action");
    trace.close();
}
} // namespace

int main(int argc, char** argv) {
    try {
        const auto options = parseOptions(argc, argv);
        std::filesystem::create_directories(options.output);
        const auto device = createDevice();
        XrHost xr;
        xr.initialize(device.Get(), eyeWidth, eyeHeight, DXGI_FORMAT_R8G8B8A8_UNORM);
        TestScene scene(device.Get(), eyeWidth, eyeHeight);
        submitFrames(xr, scene, options);
        scene.writeMetrics(options.output / "metrics.json");
        std::cout << "Submitted " << xr.submittedFrames()
                  << " single-pass stereo frames (one draw, two GPU instances, zero eye copies). "
                     "Captures: "
                  << options.output.string() << '\n';
        log("Probe passed: %llu stereo frames", xr.submittedFrames());
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        log("Probe failed: %s", e.what());
        return 1;
    }
}
