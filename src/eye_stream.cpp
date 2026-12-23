// SPDX-License-Identifier: GPL-3.0-or-later
// Development recorder. A script creates the pipe below, and every submitted
// left eye is copied into it until the script goes away. Without
// OKVR_CAPTURE_DIR, or without that pipe, this does nothing.
#include <windows.h>
#include <wrl/client.h>
#include <cstring>
#include <vector>
#include "okvr/eye_capture.hpp"
#include "okvr/log.hpp"
namespace okvr {
namespace {
constexpr wchar_t pipeName[]=L"\\\\.\\pipe\\openkenshivr-eye";
#pragma pack(push,1)
struct StreamHeader {char magic[4];uint32_t width,height,rgba;uint64_t frame;int64_t ticks,frequency;};
#pragma pack(pop)
struct Stream {
    static constexpr unsigned slots=3;
    HANDLE pipe=INVALID_HANDLE_VALUE;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging[slots];
    StreamHeader headers[slots]{};
    D3D11_TEXTURE2D_DESC shape{};
    std::vector<unsigned char> bytes;
    unsigned next{},pending{};
    void close() {
        if(pipe!=INVALID_HANDLE_VALUE)CloseHandle(pipe);
        pipe=INVALID_HANDLE_VALUE;pending=next=0;shape={};
        for(auto& s:staging)s.Reset();
    }
    bool send(const void* data,size_t size) {
        auto at=static_cast<const unsigned char*>(data);
        while(size) {
            DWORD done=0;
            if(!WriteFile(pipe,at,DWORD(size),&done,nullptr) || !done)return false;
            at+=done;size-=done;
        }
        return true;
    }
};
}
void streamEyeImages(ID3D11DeviceContext* context,ID3D11Texture2D* eyes,uint64_t frame) noexcept {
    try {
    static Stream s;
    static const bool allowed=GetEnvironmentVariableW(L"OKVR_CAPTURE_DIR",nullptr,0)!=0;
    if(!allowed || !context || !eyes)return;
    if(s.pipe==INVALID_HANDLE_VALUE) {
        static ULONGLONG poll=0;
        const auto now=GetTickCount64();if(now<poll)return;poll=now+250;
        // Identification only: a pipe owner must not act as this process.
        s.pipe=CreateFileW(pipeName,GENERIC_WRITE,0,nullptr,OPEN_EXISTING,SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr);
        if(s.pipe==INVALID_HANDLE_VALUE)return;
        log("Eye stream connected");
    }
    D3D11_TEXTURE2D_DESC desc{};eyes->GetDesc(&desc);
    const bool rgba=desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM || desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    const bool bgra=desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM || desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    if((!rgba && !bgra) || desc.SampleDesc.Count!=1 || desc.Width>8192 || desc.Height>8192){s.close();return;}
    if(s.shape.Width!=desc.Width || s.shape.Height!=desc.Height || s.shape.Format!=desc.Format) {
        Microsoft::WRL::ComPtr<ID3D11Device> device;context->GetDevice(&device);
        auto wish=desc;wish.MipLevels=wish.ArraySize=1;wish.Usage=D3D11_USAGE_STAGING;
        wish.BindFlags=wish.MiscFlags=0;wish.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        for(auto& texture:s.staging)if(FAILED(device->CreateTexture2D(&wish,nullptr,texture.ReleaseAndGetAddressOf()))){s.close();return;}
        s.shape=desc;s.pending=s.next=0;s.bytes.resize(size_t(desc.Width)*desc.Height*4);
    }
    // Read two frames behind, so the copy does not hold up the renderer.
    if(s.pending==Stream::slots) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if(FAILED(context->Map(s.staging[s.next].Get(),0,D3D11_MAP_READ,0,&mapped))){s.close();return;}
        const size_t row=size_t(desc.Width)*4;
        for(UINT y=0;y<desc.Height;++y)
            std::memcpy(s.bytes.data()+row*y,static_cast<const unsigned char*>(mapped.pData)+size_t(mapped.RowPitch)*y,row);
        context->Unmap(s.staging[s.next].Get(),0);
        --s.pending;
        if(!s.send(&s.headers[s.next],sizeof(StreamHeader)) || !s.send(s.bytes.data(),s.bytes.size())) {
            log("Eye stream closed");s.close();return;
        }
    }
    context->CopySubresourceRegion(s.staging[s.next].Get(),0,0,0,0,eyes,0,nullptr);
    LARGE_INTEGER ticks,frequency;QueryPerformanceCounter(&ticks);QueryPerformanceFrequency(&frequency);
    s.headers[s.next]={{'O','K','V','S'},desc.Width,desc.Height,rgba?1u:0u,frame,ticks.QuadPart,frequency.QuadPart};
    s.next=(s.next+1)%Stream::slots;++s.pending;
    } catch(...) { OutputDebugStringA("OpenKenshiVR eye stream failed unexpectedly\n"); }
}
}
