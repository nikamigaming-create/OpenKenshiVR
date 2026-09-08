// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/render_diagnostic.hpp"
#include <windows.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstdio>
#include <string>
#include <set>
#include <vector>
namespace okvr {
using Microsoft::WRL::ComPtr;
struct RenderDiagnostic::Impl {
    std::wstring directory;
    std::string vertex,pixel;
    FILE* trace=nullptr;
    unsigned draw=0,group=0;
    bool capture=false;
    size_t bytes=0;
    ULONGLONG nextPoll=0;
    std::set<std::string> captured;
    ~Impl(){if(trace)fclose(trace);}
    std::wstring path(const std::wstring& suffix) const{return directory+L"\\"+std::to_wstring(group)+L"-"+suffix;}
    void write(const std::wstring& name,const void* data,size_t size) {
        if(bytes+size>256u*1024*1024){if(trace)fputs("# byte budget exceeded\n",trace);return;}
        FILE* file=nullptr;_wfopen_s(&file,name.c_str(),L"wb");
        if(file){fwrite(data,1,size,file);fclose(file);bytes+=size;}
    }
    void texture(ID3D11DeviceContext* context,ID3D11View* view,const std::wstring& label) {
        if(!view || bytes>=256u*1024*1024)return;
        ComPtr<ID3D11Resource> resource;view->GetResource(&resource);
        ComPtr<ID3D11Texture2D> original;if(FAILED(resource.As(&original)))return;
        D3D11_TEXTURE2D_DESC desc{};original->GetDesc(&desc);
        if(desc.SampleDesc.Count!=1 || desc.Width>4096 || desc.Height>4096 || desc.ArraySize>2)return;
        auto stageDesc=desc;stageDesc.ArraySize=1;stageDesc.MipLevels=1;stageDesc.BindFlags=0;stageDesc.MiscFlags=0;stageDesc.Usage=D3D11_USAGE_STAGING;stageDesc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Device> device;context->GetDevice(&device);ComPtr<ID3D11Texture2D> stage;
        if(FAILED(device->CreateTexture2D(&stageDesc,nullptr,&stage)))return;
        for(unsigned eye=0;eye<desc.ArraySize;++eye) {
            context->CopySubresourceRegion(stage.Get(),0,0,0,0,original.Get(),D3D11CalcSubresource(0,eye,desc.MipLevels),nullptr);
            D3D11_MAPPED_SUBRESOURCE mapped{};if(FAILED(context->Map(stage.Get(),0,D3D11_MAP_READ,0,&mapped)))continue;
            auto stem=path(label+L"-"+std::to_wstring(eye));
            char metadata[512];int count=snprintf(metadata,sizeof(metadata),"{\"width\":%u,\"height\":%u,\"format\":%u,\"row_pitch\":%u,\"array_size\":%u,\"draw\":%u}\n",desc.Width,desc.Height,unsigned(desc.Format),mapped.RowPitch,desc.ArraySize,draw);
            write(stem+L".json",metadata,count);write(stem+L".raw",mapped.pData,size_t(mapped.RowPitch)*desc.Height);
            context->Unmap(stage.Get(),0);
        }
    }
    void outputs(ID3D11DeviceContext* context,const wchar_t* prefix) {
        ID3D11RenderTargetView* views[8]{};context->OMGetRenderTargets(8,views,nullptr);
        for(unsigned i=0;i<8;++i)if(views[i]){texture(context,views[i],std::wstring(prefix)+std::to_wstring(i));views[i]->Release();}
    }
    void constants(ID3D11DeviceContext* context,bool vs) {
        ID3D11Buffer* buffers[14]{};
        if(vs)context->VSGetConstantBuffers(0,14,buffers);else context->PSGetConstantBuffers(0,14,buffers);
        for(unsigned i=0;i<14;++i)if(buffers[i]) {
            ComPtr<ID3D11Buffer> original;original.Attach(buffers[i]);D3D11_BUFFER_DESC desc{};original->GetDesc(&desc);
            desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.MiscFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            ComPtr<ID3D11Device> device;context->GetDevice(&device);ComPtr<ID3D11Buffer> stage;
            if(FAILED(device->CreateBuffer(&desc,nullptr,&stage)))continue;
            context->CopyResource(stage.Get(),original.Get());D3D11_MAPPED_SUBRESOURCE mapped{};
            if(SUCCEEDED(context->Map(stage.Get(),0,D3D11_MAP_READ,0,&mapped))) {
                write(path(std::wstring(vs?L"vs-cb":L"ps-cb")+std::to_wstring(i)+L".bin"),mapped.pData,desc.ByteWidth);context->Unmap(stage.Get(),0);
            }
        }
    }
    void shader(ID3D11DeviceChild* shader,const wchar_t* label) {
        if(!shader)return;
        const GUID id={0x9a2a25f1,0x059e,0x452b,{0x9e,0xb9,0x19,0x14,0x86,0x88,0x68,0x36}};
        UINT size=0;if(FAILED(shader->GetPrivateData(id,&size,nullptr)) || !size)return;
        std::vector<unsigned char> code(size);if(FAILED(shader->GetPrivateData(id,&size,code.data())))return;
        write(path(std::wstring(label)+L".dxbc"),code.data(),code.size());ComPtr<ID3DBlob> assembly;
        if(SUCCEEDED(D3DDisassemble(code.data(),code.size(),0,nullptr,&assembly)))write(path(std::wstring(label)+L".txt"),assembly->GetBufferPointer(),assembly->GetBufferSize());
    }
};
RenderDiagnostic::RenderDiagnostic():impl_(std::make_unique<Impl>()){}
RenderDiagnostic::~RenderDiagnostic()=default;
void RenderDiagnostic::begin(uint64_t frame,const void* transforms,size_t size) {
    auto& p=*impl_;if(p.trace){fclose(p.trace);p.trace=nullptr;}
    p.capture=false;
    const auto now=GetTickCount64();if(now<p.nextPoll)return;p.nextPoll=now+200;
    wchar_t root[32768];auto n=GetEnvironmentVariableW(L"OKVR_CAPTURE_DIR",root,32768);if(!n||n>=32768)return;
    const std::wstring request=std::wstring(root)+L"\\render-request.txt";if(!DeleteFileW(request.c_str()))return;
    p.directory=std::wstring(root)+L"\\render-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(frame);
    if(!CreateDirectoryW(p.directory.c_str(),nullptr))return;
    _wfopen_s(&p.trace,(p.directory+L"\\draws.csv").c_str(),L"wb");
    if(!p.trace)return;
    p.draw=0;p.group=0;p.bytes=0;p.captured.clear();
    fputs("draw,pass,group,vertex,pixel,depth_clip,depth_test,depth_write,depth_func\n",p.trace);p.write(p.directory+L"\\clip-delta.bin",transforms,size);
}
void RenderDiagnostic::labels(const char* vertex,const char* pixel) {
    auto& p=*impl_;if(vertex&&*vertex)p.vertex=vertex;if(pixel&&*pixel)p.pixel=pixel;
}
void RenderDiagnostic::before(ID3D11DeviceContext* context,unsigned pass,ID3D11VertexShader* vertex,ID3D11PixelShader* pixel) {
    auto& p=*impl_;p.capture=false;if(!p.trace)return;
    ++p.draw;if(p.draw>8192)return;
    const auto key=p.vertex+"|"+p.pixel;
    // Include the actual sky matrices and coverage, then the screen passes
    // exposing geometry buffers, lighting and postprocessing. Individual
    // scene objects are deliberately excluded from the bounded readback.
    const bool sky=pass==1 && p.vertex.rfind("SkyX",0)==0;
    p.capture=(pass==2 || sky) && p.captured.size()<24 && p.captured.insert(key).second;
    if(p.capture)++p.group;
    ComPtr<ID3D11RasterizerState> raster;context->RSGetState(&raster);
    D3D11_RASTERIZER_DESC rs{};rs.DepthClipEnable=TRUE;if(raster)raster->GetDesc(&rs);
    ComPtr<ID3D11DepthStencilState> depth;context->OMGetDepthStencilState(&depth,nullptr);
    D3D11_DEPTH_STENCIL_DESC ds{};ds.DepthEnable=TRUE;ds.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;ds.DepthFunc=D3D11_COMPARISON_LESS;if(depth)depth->GetDesc(&ds);
    fprintf(p.trace,"%u,%u,%u,\"%s\",\"%s\",%u,%u,%u,%u\n",p.draw,pass,p.capture?p.group:0,p.vertex.c_str(),p.pixel.c_str(),unsigned(rs.DepthClipEnable),unsigned(ds.DepthEnable),unsigned(ds.DepthWriteMask),unsigned(ds.DepthFunc));
    if(!p.capture)return;
    p.shader(vertex,L"vs");p.shader(pixel,L"ps");p.constants(context,true);p.constants(context,false);
    ID3D11ShaderResourceView* views[8]{};context->PSGetShaderResources(0,8,views);
    for(unsigned i=0;i<8;++i)if(views[i]){p.texture(context,views[i],L"input"+std::to_wstring(i));views[i]->Release();}
}
void RenderDiagnostic::after(ID3D11DeviceContext* context) {auto& p=*impl_;if(p.capture)p.outputs(context,L"output");p.capture=false;}
}
