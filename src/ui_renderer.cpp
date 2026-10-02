// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/ui_renderer.hpp"
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <cstring>
#include <stdexcept>
#include <string>
#include <unordered_map>
namespace okvr {
using Microsoft::WRL::ComPtr;
namespace {
void check(HRESULT hr,const char* text) {if(FAILED(hr)) throw std::runtime_error(std::string(text)+": "+std::to_string(static_cast<unsigned>(hr)));}
ComPtr<ID3DBlob> compile(const char* source,const char* entry,const char* profile) {
    ComPtr<ID3DBlob> code,error;auto hr=D3DCompile(source,std::strlen(source),"OpenKenshiVR live menu surface",nullptr,nullptr,entry,profile,D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&error);
    if(FAILED(hr)) throw std::runtime_error(error?static_cast<const char*>(error->GetBufferPointer()):"UI shader compilation failed");return code;
}
struct SavedState {
    ID3D11DeviceContext* context;
    std::array<ComPtr<ID3D11RenderTargetView>,8> rt;
    std::array<ID3D11RenderTargetView*,8> pointers{};
    ComPtr<ID3D11DepthStencilView> depth;
    ComPtr<ID3D11BlendState> blend;float factors[4]{};UINT sampleMask{};
    ComPtr<ID3D11DepthStencilState> depthState;UINT stencil{};
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11VertexShader> vs;ComPtr<ID3D11PixelShader> ps;ComPtr<ID3D11GeometryShader> gs;
    ComPtr<ID3D11HullShader> hs;ComPtr<ID3D11DomainShader> ds;
    ComPtr<ID3D11Buffer> vcb,gcb,pcb;
    std::array<ComPtr<ID3D11ShaderResourceView>,32> resources;std::array<ID3D11ShaderResourceView*,32> resourcePointers{};ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11InputLayout> layout;D3D11_PRIMITIVE_TOPOLOGY topology{};
    std::array<D3D11_VIEWPORT,16> viewports{};UINT viewportCount=16;
    bool full;
    explicit SavedState(ID3D11DeviceContext* c,bool all):context(c),full(all) {
        c->OMGetRenderTargets(8,pointers.data(),&depth);for(unsigned i=0;i<8;++i) rt[i].Attach(pointers[i]);
        c->OMGetBlendState(&blend,factors,&sampleMask);c->OMGetDepthStencilState(&depthState,&stencil);
        if(!full) return;
        c->RSGetState(&raster);c->RSGetViewports(&viewportCount,viewports.data());
        c->VSGetShader(&vs,nullptr,nullptr);c->PSGetShader(&ps,nullptr,nullptr);c->GSGetShader(&gs,nullptr,nullptr);c->HSGetShader(&hs,nullptr,nullptr);c->DSGetShader(&ds,nullptr,nullptr);
        c->VSGetConstantBuffers(0,1,&vcb);c->GSGetConstantBuffers(0,1,&gcb);c->PSGetConstantBuffers(0,1,&pcb);
        c->PSGetShaderResources(0,32,resourcePointers.data());for(unsigned i=0;i<32;++i)resources[i].Attach(resourcePointers[i]);
        c->PSGetSamplers(0,1,&sampler);c->IAGetInputLayout(&layout);c->IAGetPrimitiveTopology(&topology);
    }
    ~SavedState() {
        if(full) {ID3D11ShaderResourceView* empty[32]{};context->PSSetShaderResources(0,32,empty);}
        context->OMSetRenderTargets(8,pointers.data(),depth.Get());context->OMSetBlendState(blend.Get(),factors,sampleMask);context->OMSetDepthStencilState(depthState.Get(),stencil);
        if(!full) return;
        context->RSSetState(raster.Get());context->RSSetViewports(viewportCount,viewports.data());
        context->VSSetShader(vs.Get(),nullptr,0);context->PSSetShader(ps.Get(),nullptr,0);context->GSSetShader(gs.Get(),nullptr,0);context->HSSetShader(hs.Get(),nullptr,0);context->DSSetShader(ds.Get(),nullptr,0);
        auto a=vcb.Get(),b=gcb.Get(),c=pcb.Get();context->VSSetConstantBuffers(0,1,&a);context->GSSetConstantBuffers(0,1,&b);context->PSSetConstantBuffers(0,1,&c);
        auto s=sampler.Get();context->PSSetShaderResources(0,32,resourcePointers.data());context->PSSetSamplers(0,1,&s);context->IASetInputLayout(layout.Get());context->IASetPrimitiveTopology(topology);
    }
};
struct Constants {Mat4 vp[2],panel;float cursor[4];float dimensions[4];float crop[4];};
}
struct UiRenderer::Impl {
    ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;
    struct Capture {ComPtr<ID3D11Texture2D> texture;ComPtr<ID3D11RenderTargetView> target;ComPtr<ID3D11ShaderResourceView> source;UINT width{},height{};uint64_t touched{};};
    std::unordered_map<uint64_t,Capture> captures;
    uint64_t frame=1,selected=0;
    ComPtr<ID3D11VertexShader> vs;ComPtr<ID3D11GeometryShader> gs;ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> constants;ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11BlendState> captureBlend,compositeBlend;ComPtr<ID3D11DepthStencilState> depth;ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11DepthStencilState> panelDepthWrite,panelDepthRead;
    struct Target {ComPtr<ID3D11Texture2D> texture,depth;ComPtr<ID3D11RenderTargetView> view;ComPtr<ID3D11DepthStencilView> depthView;};
    Target output;
    explicit Impl(ID3D11Device* d):device(d) {
        d->GetImmediateContext(&context);
        const char* shader=R"(
cbuffer Panel:register(b0){row_major float4x4 eyeVP[2];row_major float4x4 panel;float4 cursor;float4 dimensions;float4 crop;};
struct V{float4 position:SV_POSITION;float2 uv:TEXCOORD;};
struct G{float4 position:SV_POSITION;float2 uv:TEXCOORD;uint layer:SV_RenderTargetArrayIndex;};
V vertex(uint id:SV_VertexID){const float2 uv[6]={float2(0,0),float2(1,0),float2(0,1),float2(0,1),float2(1,0),float2(1,1)};V o;o.uv=uv[id];o.position=mul(panel,float4((o.uv.x-.5)*dimensions.x,(.5-o.uv.y)*dimensions.y,0,1));return o;}
[maxvertexcount(6)]void geometry(triangle V v[3],inout TriangleStream<G> stream){for(uint eye=0;eye<2;++eye){for(uint j=0;j<3;++j){G o;o.position=mul(eyeVP[eye],v[j].position);o.uv=v[j].uv;o.layer=eye;stream.Append(o);}stream.RestartStrip();}}
Texture2D image:register(t0);SamplerState linearClamp:register(s0);
float4 pixel(G p):SV_TARGET{
 float4 color=image.Sample(linearClamp,crop.xy+p.uv*crop.zw);
 // A faint backing keeps sparse UI text readable over the moving world.
 float4 backing=float4(float3(.018,.024,.033)*.10,.10);color=color+backing*(1-color.a);
 if(cursor.z>0){float2 delta=(p.uv-cursor.xy)*dimensions.zw;float distance=length(delta);if(distance<7 && distance>3)color=float4(cursor.w>0?1:.2,1,.8,1);if(distance<2)color=float4(1,1,1,1);}
 return color;
})";
        auto v=compile(shader,"vertex","vs_4_0"),g=compile(shader,"geometry","gs_5_0"),p=compile(shader,"pixel","ps_4_0");
        check(d->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs),"Panel VS");check(d->CreateGeometryShader(g->GetBufferPointer(),g->GetBufferSize(),nullptr,&gs),"Panel GS");check(d->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&ps),"Panel PS");
        D3D11_BUFFER_DESC cb{};cb.ByteWidth=sizeof(Constants);cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;check(d->CreateBuffer(&cb,nullptr,&constants),"Panel constants");
        D3D11_BLEND_DESC bd{};auto& rt=bd.RenderTarget[0];rt.BlendEnable=TRUE;rt.SrcBlend=D3D11_BLEND_SRC_ALPHA;rt.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;rt.BlendOp=D3D11_BLEND_OP_ADD;rt.SrcBlendAlpha=D3D11_BLEND_ONE;rt.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        check(d->CreateBlendState(&bd,&captureBlend),"GUI alpha capture");rt.SrcBlend=D3D11_BLEND_ONE;check(d->CreateBlendState(&bd,&compositeBlend),"Premultiplied panel composite");
        D3D11_DEPTH_STENCIL_DESC dd{};dd.DepthEnable=FALSE;dd.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;dd.DepthFunc=D3D11_COMPARISON_ALWAYS;check(d->CreateDepthStencilState(&dd,&depth),"Panel depth policy");
        dd.DepthEnable=TRUE;dd.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;dd.DepthFunc=D3D11_COMPARISON_LESS;
        check(d->CreateDepthStencilState(&dd,&panelDepthWrite),"Panel visibility depth");
        dd.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;dd.DepthFunc=D3D11_COMPARISON_EQUAL;
        check(d->CreateDepthStencilState(&dd,&panelDepthRead),"Panel visibility read");
        D3D11_RASTERIZER_DESC rd{};rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;rd.DepthClipEnable=TRUE;check(d->CreateRasterizerState(&rd,&raster),"Panel rasterizer");
        D3D11_SAMPLER_DESC sd{};sd.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;sd.MaxLOD=D3D11_FLOAT32_MAX;check(d->CreateSamplerState(&sd,&sampler),"GUI sampling");
    }
    void ensure(Capture& c,UINT w,UINT h) {
        if(c.texture && c.width==w && c.height==h) return;
        if(!w||!h||w>16384||h>16384) throw std::runtime_error("Invalid live GUI surface dimensions");
        c={};c.width=w;c.height=h;
        D3D11_TEXTURE2D_DESC desc{};desc.Width=w;desc.Height=h;desc.MipLevels=desc.ArraySize=1;desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        check(device->CreateTexture2D(&desc,nullptr,&c.texture),"Live GUI texture");check(device->CreateRenderTargetView(c.texture.Get(),nullptr,&c.target),"Live GUI RTV");check(device->CreateShaderResourceView(c.texture.Get(),nullptr,&c.source),"Live GUI SRV");
    }
};
UiRenderer::UiRenderer(ID3D11Device* device):impl_(std::make_unique<Impl>(device)){}
UiRenderer::~UiRenderer()=default;
void UiRenderer::beginFrame(){auto& p=*impl_;++p.frame;p.selected=0;for(auto i=p.captures.begin();i!=p.captures.end();)if(p.frame-i->second.touched>120)i=p.captures.erase(i);else ++i;}
void UiRenderer::reset(){auto& p=*impl_;p.output={};p.captures.clear();p.selected=0;}
void UiRenderer::select(uint64_t id){impl_->selected=id;}
bool UiRenderer::ready(uint64_t id)const{const auto& p=*impl_;if(id==UINT64_MAX){for(const auto& c:p.captures)if(c.second.touched==p.frame)return true;return false;}auto i=p.captures.find(id);return i!=p.captures.end() && i->second.touched==p.frame;}
void UiRenderer::draw(void (*invoke)(void*),void* argument) {
    auto& p=*impl_;SavedState state(p.context.Get(),false);
    if(!p.captures.count(p.selected) && p.captures.size()>=25) {
        auto oldest=p.captures.end();for(auto i=p.captures.begin();i!=p.captures.end();++i)if(i->second.touched!=p.frame && (oldest==p.captures.end()||i->second.touched<oldest->second.touched))oldest=i;
        if(oldest==p.captures.end())throw std::runtime_error("Too many live native GUI surfaces");p.captures.erase(oldest);
    }
    auto& capture=p.captures[p.selected];
    if(!state.rt[0]) throw std::runtime_error("MyGUI draw has no render target");
    ComPtr<ID3D11Resource> resource;state.rt[0]->GetResource(&resource);ComPtr<ID3D11Texture2D> texture;check(resource.As(&texture),"GUI destination is not 2D");D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);p.ensure(capture,desc.Width,desc.Height);
    if(capture.touched!=p.frame) {const float clear[4]{};p.context->ClearRenderTargetView(capture.target.Get(),clear);}
    auto target=capture.target.Get();p.context->OMSetRenderTargets(1,&target,nullptr);p.context->OMSetBlendState(p.captureBlend.Get(),nullptr,0xffffffff);p.context->OMSetDepthStencilState(p.depth.Get(),0);
    invoke(argument);capture.touched=p.frame;
}
void UiRenderer::composite(ID3D11Texture2D* eyes,const Mat4 (&eyeVP)[2],const UiSurface& surface,const UiPointerResult& pointer) {
    composite(eyes,eyeVP,std::vector<UiDraw>{{surface,pointer}});
}
void UiRenderer::composite(ID3D11Texture2D* eyes,const Mat4 (&eyeVP)[2],const std::vector<UiDraw>& panels) {
    auto& p=*impl_;
    if(p.output.texture.Get()!=eyes)p.output={};
    if(p.output.depthView)p.context->ClearDepthStencilView(p.output.depthView.Get(),D3D11_CLEAR_DEPTH,1,0);
    // UI owns a separate depth buffer. The nearest complete panel rectangle
    // wins at each eye pixel, matching geometric input even for intersecting
    // windows. Sparse panel pixels show the world, not a clickable window
    // hidden behind them. The world itself is still traversed only once.
    for(const auto& panel:panels)compositeOne(eyes,eyeVP,panel.surface,panel.pointer,true);
    // On exactly coplanar ties the first candidate wins, as in UiSpace::input.
    for(auto i=panels.rbegin();i!=panels.rend();++i)compositeOne(eyes,eyeVP,i->surface,i->pointer,false);
}
void UiRenderer::compositeOne(ID3D11Texture2D* eyes,const Mat4 (&eyeVP)[2],const UiSurface& surface,const UiPointerResult& pointer,bool depthOnly) {
    auto& p=*impl_;if(!ready(surface.captureId) || !uiSurfaceValid(surface)) return;
    auto& capture=p.captures.at(surface.captureId);
    auto& output=p.output;if(output.texture.Get()!=eyes)output={};D3D11_TEXTURE2D_DESC desc{};eyes->GetDesc(&desc);
    if(desc.ArraySize!=2 || desc.SampleDesc.Count!=1) throw std::runtime_error("GUI composite requires two final eye layers");
    if(!output.view) {
        output.texture=eyes;check(p.device->CreateRenderTargetView(eyes,nullptr,&output.view),"Final eye panel target");
        D3D11_TEXTURE2D_DESC dd=desc;dd.Format=DXGI_FORMAT_D32_FLOAT;dd.BindFlags=D3D11_BIND_DEPTH_STENCIL;dd.MiscFlags=0;dd.CPUAccessFlags=0;dd.Usage=D3D11_USAGE_DEFAULT;
        check(p.device->CreateTexture2D(&dd,nullptr,&output.depth),"Final eye panel depth");
        check(p.device->CreateDepthStencilView(output.depth.Get(),nullptr,&output.depthView),"Final eye panel DSV");
        p.context->ClearDepthStencilView(output.depthView.Get(),D3D11_CLEAR_DEPTH,1,0);
    }
    SavedState saved(p.context.Get(),true);
    const float w=float(uiWidth(surface)),h=float(uiHeight(surface));
    Constants constants{{eyeVP[0],eyeVP[1]},inverse(view(surface.pose)),{(float(pointer.x)-surface.cropX)/w,(float(pointer.y)-surface.cropY)/h,pointer.hover||pointer.captured?1.f:0.f,pointer.held?1.f:0.f},{surface.widthMeters,surface.heightMeters,w,h},{float(surface.cropX)/surface.widthPixels,float(surface.cropY)/surface.heightPixels,w/surface.widthPixels,h/surface.heightPixels}};
    p.context->UpdateSubresource(p.constants.Get(),0,nullptr,&constants,0,0);
    auto target=output.view.Get();p.context->OMSetRenderTargets(depthOnly?0:1,depthOnly?nullptr:&target,output.depthView.Get());p.context->OMSetBlendState(p.compositeBlend.Get(),nullptr,0xffffffff);p.context->OMSetDepthStencilState(depthOnly?p.panelDepthWrite.Get():p.panelDepthRead.Get(),0);
    D3D11_VIEWPORT viewport{0,0,float(desc.Width),float(desc.Height),0,1};p.context->RSSetViewports(1,&viewport);p.context->RSSetState(p.raster.Get());
    p.context->IASetInputLayout(nullptr);p.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    p.context->VSSetShader(p.vs.Get(),nullptr,0);p.context->GSSetShader(p.gs.Get(),nullptr,0);p.context->PSSetShader(depthOnly?nullptr:p.ps.Get(),nullptr,0);p.context->HSSetShader(nullptr,nullptr,0);p.context->DSSetShader(nullptr,nullptr,0);
    auto cb=p.constants.Get();p.context->VSSetConstantBuffers(0,1,&cb);p.context->GSSetConstantBuffers(0,1,&cb);p.context->PSSetConstantBuffers(0,1,&cb);
    auto source=capture.source.Get();auto sampler=p.sampler.Get();p.context->PSSetShaderResources(0,1,&source);p.context->PSSetSamplers(0,1,&sampler);p.context->Draw(6,0);
}
}
