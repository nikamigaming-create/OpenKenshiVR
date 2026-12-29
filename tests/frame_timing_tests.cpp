// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/frame_timing.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using Microsoft::WRL::ComPtr;

void require(bool value, const char* message) {
    if (!value)
        throw std::runtime_error(message);
}

int main() {
    try {
        okvr::FrameTiming timing;
        okvr::FrameTimingSample sample;
        require(!timing.initialize(nullptr), "Missing device must disable timing");
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11DeviceContext> context;
        require(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
                    D3D11_SDK_VERSION, &device, nullptr, &context)),
            "WARP device");
        require(timing.initialize(device.Get()), "Timestamp query initialization");
        require(
            !timing.begin(nullptr, 1) && !timing.begin(context.Get(), 0), "Invalid begin accepted");
        for (uint64_t frame = 1; frame <= 8; ++frame) {
            require(timing.begin(context.Get(), frame), "Available query slot rejected");
            require(!timing.begin(context.Get(), frame + 100),
                "Nested measurement corrupted the open query");
            timing.openGpu(context.Get());
            timing.end(context.Get(), true, true, {frame, frame * 3, 4, frame % 2});
        }
        require(!timing.begin(context.Get(), 9) && timing.omitted() == 1,
            "Full ring must omit measurement without waiting");
        context->Flush(); // Fixture completion only; production consume never flushes.
        unsigned count = 0, validGpu = 0;
        const ULONGLONG deadline = GetTickCount64() + 5000;
        while (count < 8 && GetTickCount64() < deadline) {
            if (!timing.consume(context.Get(), sample)) {
                Sleep(1);
                continue;
            }
            require(sample.frame == ++count, "Query results lost frame provenance/order");
            require(sample.inGame && sample.submitted, "Scene/submission provenance lost");
            require(sample.draws.world == count && sample.draws.screen == count * 3
                    && sample.draws.shared == 4 && sample.draws.compilations == count % 2,
                "Draw counts belong to a different frame");
            require(std::isfinite(sample.cpuRenderSubmitMs) && sample.cpuRenderSubmitMs >= 0,
                "Invalid CPU interval");
            require(
                !sample.gpuValid || (std::isfinite(sample.gpuRenderMs) && sample.gpuRenderMs >= 0),
                "Invalid GPU interval");
            if (sample.gpuValid)
                ++validGpu;
        }
        require(count == 8, "Asynchronous timestamp results did not complete");
        require(validGpu > 0, "No valid GPU timestamp sample measured");
        require(timing.begin(context.Get(), 10), "Consumed slots were not reusable");
        timing.reset(context.Get());
        require(!timing.consume(context.Get(), sample) && !timing.begin(context.Get(), 11),
            "Reset retained a stale frame/query");
        require(timing.initialize(device.Get()) && timing.begin(context.Get(), 12),
            "Reinitialization failed");
        timing.openGpu(context.Get());
        timing.closeGpu(context.Get());
        Sleep(30); // Simulate a blocked xrEndFrame after rendering completed.
        timing.end(context.Get(), true, true);
        context->Flush();
        const ULONGLONG submitDeadline = GetTickCount64() + 5000;
        bool received = false;
        while (!(received = timing.consume(context.Get(), sample))
            && GetTickCount64() < submitDeadline)
            Sleep(1);
        require(received && sample.frame == 12 && sample.cpuRenderSubmitMs >= 25,
            "CPU interval omitted runtime submission wait");
        require(!sample.gpuValid || sample.gpuRenderMs < sample.cpuRenderSubmitMs - 20,
            "GPU render interval included the blocked runtime submission");
        timing.reset(context.Get());
        std::cout << "Bounded asynchronous frame timing passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
