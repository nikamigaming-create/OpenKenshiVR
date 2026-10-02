// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>

namespace okvr {
struct FrameTimingSample {
    uint64_t frame{};
    double cpuRenderSubmitMs{}, gpuRenderMs{}, cycleMs{};
    bool gpuValid{},inGame{},submitted{};
};
// Optional measurement, with eight outstanding frames and no GPU wait/flush.
// The CPU interval begins after xrWaitFrame and ends before capture readback.
// GPU timestamps surround native rendering, UI composition and eye copies.
class FrameTiming {
    struct Slot {
        Microsoft::WRL::ComPtr<ID3D11Query> disjoint,start,end;
        FrameTimingSample sample;
        LARGE_INTEGER cpuStart{};
        bool pending{},gpuClosed{},gpuOpened{};
    };
    std::array<Slot,8> slots_;
    LARGE_INTEGER frequency_{},lastBegin_{};
    int active_{-1};
    bool initialized_{};
    uint64_t omitted_{};
public:
    bool initialize(ID3D11Device* device) {
        reset();
        if(!device || !QueryPerformanceFrequency(&frequency_) || frequency_.QuadPart<=0)return false;
        for(auto& s:slots_) {
            D3D11_QUERY_DESC desc{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
            if(FAILED(device->CreateQuery(&desc,&s.disjoint))){reset();return false;}
            desc.Query=D3D11_QUERY_TIMESTAMP;
            if(FAILED(device->CreateQuery(&desc,&s.start)) || FAILED(device->CreateQuery(&desc,&s.end))){reset();return false;}
        }
        initialized_=true;return true;
    }
    bool begin(ID3D11DeviceContext* context,uint64_t frame) {
        if(!initialized_ || !context || !frame || active_>=0)return false;
        LARGE_INTEGER now{};QueryPerformanceCounter(&now);
        const double cycle=lastBegin_.QuadPart?double(now.QuadPart-lastBegin_.QuadPart)*1000/frequency_.QuadPart:0;
        lastBegin_=now;
        for(size_t i=0;i<slots_.size();++i)if(!slots_[i].pending) {
            auto& s=slots_[i];s.sample={};s.sample.frame=frame;s.sample.cycleMs=cycle;s.cpuStart=now;s.gpuClosed=s.gpuOpened=false;
            active_=int(i);return true;
        }
        ++omitted_;return false;
    }
    void openGpu(ID3D11DeviceContext* context) {
        if(active_<0 || !context || slots_[active_].gpuOpened)return;
        auto& s=slots_[active_];context->Begin(s.disjoint.Get());context->End(s.start.Get());s.gpuOpened=true;
    }
    void closeGpu(ID3D11DeviceContext* context) {
        if(active_<0 || !context || !slots_[active_].gpuOpened || slots_[active_].gpuClosed)return;
        auto& s=slots_[active_];context->End(s.end.Get());context->End(s.disjoint.Get());s.gpuClosed=true;
    }
    void end(ID3D11DeviceContext* context,bool inGame=false,bool submitted=false) {
        if(active_<0 || !context)return;
        closeGpu(context);auto& s=slots_[active_];
        LARGE_INTEGER now{};QueryPerformanceCounter(&now);
        s.sample.cpuRenderSubmitMs=double(now.QuadPart-s.cpuStart.QuadPart)*1000/frequency_.QuadPart;
        s.sample.inGame=inGame;s.sample.submitted=submitted;
        s.pending=true;active_=-1;
    }
    bool consume(ID3D11DeviceContext* context,FrameTimingSample& sample) {
        if(!context)return false;
        Slot* oldest=nullptr;
        for(auto& s:slots_)if(s.pending && (!oldest || s.sample.frame<oldest->sample.frame))oldest=&s;
        if(!oldest)return false;
        if(!oldest->gpuOpened){sample=oldest->sample;oldest->pending=false;return true;}
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT data{};UINT64 start=0,end=0;
        const HRESULT disjoint=context->GetData(oldest->disjoint.Get(),&data,sizeof(data),D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if(disjoint==S_FALSE)return false;
        HRESULT first=E_FAIL,last=E_FAIL;
        if(SUCCEEDED(disjoint)) {
            first=context->GetData(oldest->start.Get(),&start,sizeof(start),D3D11_ASYNC_GETDATA_DONOTFLUSH);
            last=context->GetData(oldest->end.Get(),&end,sizeof(end),D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if(first==S_FALSE || last==S_FALSE)return false;
        }
        sample=oldest->sample;
        sample.gpuValid=SUCCEEDED(disjoint) && !data.Disjoint && data.Frequency && first==S_OK && last==S_OK && end>=start;
        if(sample.gpuValid)sample.gpuRenderMs=double(end-start)*1000/data.Frequency;
        oldest->pending=false;return true;
    }
    void reset(ID3D11DeviceContext* context=nullptr) {
        if(context && active_>=0)end(context);
        for(auto& s:slots_)s=Slot{};
        active_=-1;initialized_=false;frequency_={};lastBegin_={};omitted_=0;
    }
    uint64_t omitted()const{return omitted_;}
};
}
