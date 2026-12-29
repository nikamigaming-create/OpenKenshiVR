// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>

namespace okvr {
struct FrameDrawCounts {
    uint64_t world{}, screen{}, shared{}, compilations{};
};

struct FrameTimingSample {
    uint64_t frame{};
    double cpuRenderSubmitMs{}, gpuRenderMs{}, cycleMs{};
    bool gpuValid{}, inGame{}, submitted{};
    FrameDrawCounts draws;
};

// Optional measurement, with eight outstanding frames and no GPU wait/flush.
// The CPU interval begins after xrWaitFrame and ends before capture readback.
// GPU timestamps surround native rendering, UI composition and eye copies.
class FrameTiming {
    struct Slot {
        Microsoft::WRL::ComPtr<ID3D11Query> disjoint, start, end;
        FrameTimingSample sample;
        LARGE_INTEGER cpuStart{};
        bool pending{}, gpuClosed{}, gpuOpened{};
    };

    std::array<Slot, 8> slots_;
    LARGE_INTEGER frequency_{}, lastBegin_{};
    int active_{-1};
    bool initialized_{};
    uint64_t omitted_{};

    Slot* oldestPending() {
        Slot* oldest = nullptr;
        for (auto& s : slots_)
            if (s.pending && (!oldest || s.sample.frame < oldest->sample.frame))
                oldest = &s;
        return oldest;
    }

    // False while the GPU is still busy with the frame. A failed or disjoint
    // measurement is complete, but not valid.
    static bool readGpuTime(ID3D11DeviceContext* context, Slot& s) {
        if (!s.gpuOpened)
            return true;
        auto read = [context](ID3D11Query* query, auto& result) {
            return context->GetData(query, &result, sizeof(result), D3D11_ASYNC_GETDATA_DONOTFLUSH);
        };
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
        const HRESULT known = read(s.disjoint.Get(), clock);
        if (known == S_FALSE)
            return false;
        if (FAILED(known))
            return true;
        UINT64 start = 0, end = 0;
        const HRESULT first = read(s.start.Get(), start), last = read(s.end.Get(), end);
        if (first == S_FALSE || last == S_FALSE)
            return false;
        s.sample.gpuValid =
            !clock.Disjoint && clock.Frequency && first == S_OK && last == S_OK && end >= start;
        if (s.sample.gpuValid)
            s.sample.gpuRenderMs = double(end - start) * 1000 / clock.Frequency;
        return true;
    }

public:
    bool initialize(ID3D11Device* device) {
        reset();
        if (!device || !QueryPerformanceFrequency(&frequency_) || frequency_.QuadPart <= 0)
            return false;
        for (auto& s : slots_) {
            D3D11_QUERY_DESC desc{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
            if (FAILED(device->CreateQuery(&desc, &s.disjoint))) {
                reset();
                return false;
            }
            desc.Query = D3D11_QUERY_TIMESTAMP;
            if (FAILED(device->CreateQuery(&desc, &s.start))
                || FAILED(device->CreateQuery(&desc, &s.end))) {
                reset();
                return false;
            }
        }
        initialized_ = true;
        return true;
    }

    bool begin(ID3D11DeviceContext* context, uint64_t frame) {
        if (!initialized_ || !context || !frame || active_ >= 0)
            return false;
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        const double cycle = lastBegin_.QuadPart
            ? double(now.QuadPart - lastBegin_.QuadPart) * 1000 / frequency_.QuadPart
            : 0;
        lastBegin_ = now;
        for (size_t i = 0; i < slots_.size(); ++i)
            if (!slots_[i].pending) {
                auto& s = slots_[i];
                s.sample = {};
                s.sample.frame = frame;
                s.sample.cycleMs = cycle;
                s.cpuStart = now;
                s.gpuClosed = s.gpuOpened = false;
                active_ = int(i);
                return true;
            }
        ++omitted_;
        return false;
    }

    void openGpu(ID3D11DeviceContext* context) {
        if (active_ < 0 || !context || slots_[active_].gpuOpened)
            return;
        auto& s = slots_[active_];
        context->Begin(s.disjoint.Get());
        context->End(s.start.Get());
        s.gpuOpened = true;
    }

    void closeGpu(ID3D11DeviceContext* context) {
        if (active_ < 0 || !context || !slots_[active_].gpuOpened || slots_[active_].gpuClosed)
            return;
        auto& s = slots_[active_];
        context->End(s.end.Get());
        context->End(s.disjoint.Get());
        s.gpuClosed = true;
    }

    void end(ID3D11DeviceContext* context, bool inGame = false, bool submitted = false,
        FrameDrawCounts draws = {}) {
        if (active_ < 0 || !context)
            return;
        closeGpu(context);
        auto& s = slots_[active_];
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        s.sample.cpuRenderSubmitMs =
            double(now.QuadPart - s.cpuStart.QuadPart) * 1000 / frequency_.QuadPart;
        s.sample.inGame = inGame;
        s.sample.submitted = submitted;
        s.sample.draws = draws;
        s.pending = true;
        active_ = -1;
    }

    bool consume(ID3D11DeviceContext* context, FrameTimingSample& sample) {
        auto* oldest = oldestPending();
        if (!context || !oldest || !readGpuTime(context, *oldest))
            return false;
        sample = oldest->sample;
        oldest->pending = false;
        return true;
    }

    void reset(ID3D11DeviceContext* context = nullptr) {
        if (context && active_ >= 0)
            end(context);
        for (auto& s : slots_)
            s = Slot{};
        active_ = -1;
        initialized_ = false;
        frequency_ = {};
        lastBegin_ = {};
        omitted_ = 0;
    }

    uint64_t omitted() const { return omitted_; }
};
} // namespace okvr
