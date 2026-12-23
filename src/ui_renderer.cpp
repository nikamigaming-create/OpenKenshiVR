// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/ui_renderer.hpp"
#include "pack_model.hpp"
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
    ComPtr<ID3D11Buffer> vcb,gcb,pcb,vertices;UINT stride{},offset{};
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
        c->IAGetVertexBuffers(0,1,&vertices,&stride,&offset);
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
        auto vb=vertices.Get();context->IASetVertexBuffers(0,1,&vb,&stride,&offset);
        auto a=vcb.Get(),b=gcb.Get(),c=pcb.Get();context->VSSetConstantBuffers(0,1,&a);context->GSSetConstantBuffers(0,1,&b);context->PSSetConstantBuffers(0,1,&c);
        auto s=sampler.Get();context->PSSetShaderResources(0,32,resourcePointers.data());context->PSSetSamplers(0,1,&s);context->IASetInputLayout(layout.Get());context->IASetPrimitiveTopology(topology);
    }
};
struct Constants {Mat4 vp[2],panel;float cursor[4];float dimensions[4];float crop[4];float preview[4];float mode[4];float taper[4],slope[4];float eye[2][4];Mat4 back[2];float arm[9][4];float reach[4];};
}
struct UiRenderer::Impl {
    ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;
    struct Capture {ComPtr<ID3D11Texture2D> texture;ComPtr<ID3D11RenderTargetView> target;ComPtr<ID3D11ShaderResourceView> source;UINT width{},height{};uint64_t touched{};};
    std::unordered_map<uint64_t,Capture> captures;
    std::unordered_map<uint64_t,WristState> artwork;
    std::unordered_map<Shape,ComPtr<ID3D11Buffer>> geometry;
    std::unordered_map<Shape,std::shared_ptr<const Mesh>> layout;
    struct Finish {ComPtr<ID3D11ShaderResourceView> view;uint64_t lastUsed{};};
    std::unordered_map<std::string,Finish> finishes;
    struct Baked {ComPtr<ID3D11ShaderResourceView> colour,surface;};
    std::unordered_map<const GearFinish*,Baked> baked;
    const Baked* gearTextures(Shape shape) {
        const auto* finish=gearFinish(shape);
        if(!finish)return nullptr;
        auto& slot=baked[finish];
        auto make=[&](const std::vector<std::vector<uint8_t>>& chain,ComPtr<ID3D11ShaderResourceView>& view) {
            std::vector<D3D11_SUBRESOURCE_DATA> data;
            unsigned size=finish->size;
            for(const auto& level:chain){data.push_back({level.data(),std::max(1u,size/4)*16,0});size/=2;}
            D3D11_TEXTURE2D_DESC d{};
            d.Width=d.Height=finish->size;d.MipLevels=UINT(data.size());d.ArraySize=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_BC3_UNORM;d.Usage=D3D11_USAGE_IMMUTABLE;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            ComPtr<ID3D11Texture2D> texture;
            check(device->CreateTexture2D(&d,data.data(),&texture),"Gear finish");
            check(device->CreateShaderResourceView(texture.Get(),nullptr,&view),"Gear finish view");
        };
        if(!slot.surface){make(finish->colour,slot.colour);make(finish->surface,slot.surface);}
        return &slot;
    }
    ComPtr<ID3D11InputLayout> gearLayout;
    ComPtr<ID3D11VertexShader> gearVS;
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
cbuffer Panel:register(b0){row_major float4x4 eyeVP[2];row_major float4x4 panel;float4 cursor;float4 dimensions;float4 crop;float4 preview;float4 mode;float4 taper;float4 slope;float4 eye[2];row_major float4x4 back[2];float4 arm[9];float4 reach;};
struct V{float4 position:SV_POSITION;float2 uv:TEXCOORD;float4 material:COLOR;float2 itemUV:TEXCOORD2;};
struct G{float4 position:SV_POSITION;float2 uv:TEXCOORD;float4 material:COLOR;float3 local:TEXCOORD1;float2 itemUV:TEXCOORD2;uint layer:SV_RenderTargetArrayIndex;};
V gearVertex(float3 pos:POSITION,float2 uv:TEXCOORD,float4 col:COLOR,float2 itemUV:TEXCOORD2){
 float3 k=taper.xyz+clamp(pos.x,-.557,.557)*slope.xyz;
 pos.yz=float2(k.x*pos.y+2.25*pos.z*k.y,k.z*pos.z+pos.y*k.y/2.25);
 V o;o.position=mul(panel,float4(pos*dimensions.xyx,1));o.uv=uv;o.material=col;o.itemUV=itemUV;return o;
}
V vertex(uint id:SV_VertexID){
 const float2 uv[6]={float2(0,0),float2(1,0),float2(0,1),float2(0,1),float2(1,0),float2(1,1)};
 return gearVertex(float3(uv[id].x-.5,.5-uv[id].y,0),uv[id],0,0);
}
[maxvertexcount(6)]void geometry(triangle V v[3],inout TriangleStream<G> stream){
 for(uint eye=0;eye<2;++eye){
  for(uint j=0;j<3;++j){
   G o;o.position=mul(eyeVP[eye],v[j].position);o.uv=v[j].uv;o.layer=eye;
   o.material=v[j].material;o.itemUV=v[j].itemUV;o.local=v[j].position.xyz;stream.Append(o);
  }
  stream.RestartStrip();
 }
}
Texture2D image:register(t0);Texture2D finish:register(t1);SamplerState linearClamp:register(s0);
Texture2DArray<float> scene:register(t2);
Texture2D bakeColour:register(t3);Texture2D bakeSurface:register(t4);
// Baked gear: warm key light, cool sky, ground bounce and a GGX highlight.
float3 lit(float3 albedo,float rough,float metal,float3 n,float3 v) {
 float3 l=normalize(float3(-.5,.8,.45)),h=normalize(l+v);
 float nl=saturate(dot(n,l)),nv=saturate(dot(n,v))+.0001,nh=saturate(dot(n,h)),vh=saturate(dot(v,h));
 float a=rough*rough,a2=a*a,d=nh*nh*(a2-1)+1;
 float k=(rough+1)*(rough+1)*.125;
 float3 f0=lerp(.04,albedo,metal),f=f0+(1-f0)*pow(1-vh,5);
 float3 spec=f*(a2/(3.14159*d*d))/(4*(nl*(1-k)+k)*(nv*(1-k)+k));
 float3 sky=lerp(float3(.30,.25,.20),float3(.50,.56,.66),n.y*.5+.5);
 float3 r=reflect(-v,n);
 float3 env=lerp(float3(.16,.13,.10),float3(.62,.66,.72),smoothstep(-.35,.75,r.y))*lerp(1,.45,rough);
 float3 fr=f0+(max(1-rough,f0)-f0)*pow(1-nv,5);
 return albedo*(1-metal)*(sky+nl*float3(1.05,.96,.82))+env*fr+min(spec,4)*nl*float3(1.05,.96,.82);
}
// Does this point of the world belong to the player's own arms?
bool limb(float2 xy,float depth,uint layer) {
 float2 ndc=float2(xy.x*reach.x*2-1,1-xy.y*reach.y*2);
 float4 at=mul(back[layer],float4(ndc,depth,1));
 float3 s=at.xyz/at.w;
 bool found=false;
 for(int i=0;i<3;++i)for(int j=0;j<2;++j) {
   float3 a=arm[i*3+j].xyz,b=arm[i*3+j+1].xyz-a;
   float t=saturate(dot(s-a,b)/max(dot(b,b),1e-6)),r=arm[i*3+j].w;
   float3 d=s-a-b*t;
   if(dot(d,d)<r*r)found=true;
 }
 return found;
}
float4 pixel(G p):SV_TARGET{
 // The stereo world and the gear share clip space. Let nearer fingers
 // and scenery occlude a physical object independently in each eye.
 if(mode.z>0) {
   float world=scene.Load(int4(p.position.xy,p.layer,0));
   if(world+.00008<p.position.z && (reach.z==0 || limb(p.position.xy,world,p.layer)))discard;
 }
 if(eye[0].w>0)return 0; // visibility pass
 float3 n=normalize(cross(ddy(p.local),ddx(p.local)));
 if(p.material.a>0 && p.material.a<.01)return 0; // arm aperture
 float3 sun=normalize(float3(-.5,.8,.45));
 float light=.69+.31*saturate(dot(n,sun))+.04*n.y;
 float sheen=pow(saturate(dot(n,normalize(sun+float3(0,0,1)))),18);
 int tag=(int)round(255*p.material.a);
 if(mode.w!=0 && tag>240 && tag<248) {
   float4 c=bakeColour.Sample(linearClamp,p.itemUV),b=bakeSurface.Sample(linearClamp,p.itemUV);
   float3 bn=b.xyz*2-1;bn.x*=mode.w;
   bn=normalize(mul((float3x3)panel,bn));
   float3 v=normalize(eye[p.layer].xyz-p.local);
   // Thin straps are single sheets. Light the side that is seen.
   if(dot(bn,v)<-.3)bn=-bn;
   float3 albedo=pow(abs(c.rgb),2.2);
   int index=tag<247?tag-240:0;
   if(index>0 && index==(int)slope.w)albedo*=1.55;
   if(index>0 && index==(int)taper.w)albedo=lerp(albedo,float3(.17,.70,.46),.6);
   float3 shade=lit(albedo,c.a,b.a,bn,v);
   return float4(pow(shade/(1+.18*shade),1/2.2),1);
 }
 bool goods=tag>=248 && tag<=250;
 float4 color;
 if(tag>1){
   int tab=tag>240 && tag<247?tag-240:0;
   if(tab>0 && tab==(int)taper.w)return float4(.45,.86,.71,1);
   float2 grid=floor(p.uv*(goods?float2(1024,768):float2(175,85)));
   float speckle=frac(sin(dot(grid,float2(12.9898,78.233)))*43758.5453);
   float selected=tab>0 && tab==(int)slope.w?.25:0;
   if(goods)light=.55+.52*saturate(dot(n,sun))+.12*n.y;
   color=float4(p.material.rgb*(light+selected+.16*(speckle-.5))+.026*sheen*p.material.r,1);
   if(tag==250 && mode.y>0) {
       float3 texel=finish.SampleGrad(linearClamp,frac(p.itemUV),ddx(p.itemUV),ddy(p.itemUV)).rgb;
       color.rgb=texel*(light+.24)+.03;
   }
   if(tag==249)color=image.Sample(linearClamp,p.itemUV);
   if(!goods)return color;
 } else {
   color=image.Sample(linearClamp,crop.xy+p.uv*crop.zw);
 }
 if(mode.x>0) {
    float2 xy=p.uv*dimensions.zw;
    float2 d=min(xy-preview.xy,preview.zw-xy);
    float edge=min(d.x,d.y);
    float3 tint=mode.x==1?float3(1,.77,.35):mode.x==2?float3(.38,.87,.65):float3(1,.32,.16);
    if(edge>=0)color.rgb=lerp(color.rgb,tint,edge<6?.95:goods?.16:.28);
 }
 if(!goods && (cursor.z<0 || cursor.z>1)) {
   float metal=saturate((color.r-color.b)*2.2-.28);
   color.rgb=color.rgb*light+sheen*metal*float3(.035,.027,.019);
 }
 // A faint backing keeps sparse UI text readable over the moving world.
 float4 backing=float4(float3(.018,.024,.033)*.10,.10);color=color+backing*(1-color.a);
 if(cursor.z>0){float2 delta=(p.uv-cursor.xy)*dimensions.zw;float distance=length(delta);if(cursor.z>1 && distance<20)color=float4(.01,.01,.01,1);if(cursor.z>1?distance<15 && distance>8:distance<7 && distance>3)color=float4(cursor.w>0?1:.2,1,.8,1);if(distance<2)color=float4(1,1,1,1);}
 return color;
})";
        auto v=compile(shader,"vertex","vs_4_0"),g=compile(shader,"geometry","gs_5_0"),p=compile(shader,"pixel","ps_4_0");
        auto mesh=compile(shader,"gearVertex","vs_4_0");
        check(d->CreateVertexShader(mesh->GetBufferPointer(),mesh->GetBufferSize(),nullptr,&gearVS),"Gear VS");
        const D3D11_INPUT_ELEMENT_DESC elements[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,20,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",2,DXGI_FORMAT_R32G32_FLOAT,0,24,D3D11_INPUT_PER_VERTEX_DATA,0}};
        check(d->CreateInputLayout(elements,4,mesh->GetBufferPointer(),mesh->GetBufferSize(),&gearLayout),"Gear vertices");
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
        D3D11_SAMPLER_DESC sd{};sd.Filter=D3D11_FILTER_ANISOTROPIC;sd.MaxAnisotropy=4;sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;sd.MaxLOD=D3D11_FLOAT32_MAX;check(d->CreateSamplerState(&sd,&sampler),"GUI sampling");
    }
    ID3D11ShaderResourceView* itemFinish(const std::string& path) {
        auto found=finishes.find(path);
        if(found!=finishes.end()) {
            found->second.lastUsed=frame;
            return found->second.view.Get();
        }
        // Retain at most 32 compressed mip chains (under 43 MiB at BC3).
        if(finishes.size()>=32) {
            auto old=std::min_element(finishes.begin(),finishes.end(),[](const auto& a,const auto& b){
                return a.second.lastUsed<b.second.lastUsed;
            });
            if(old->second.lastUsed==frame)return nullptr;
            finishes.erase(old);
        }
        auto& slot=finishes[path];slot.lastUsed=frame;
        const auto texture=itemTexture(path);
        if(texture.mips.empty())return nullptr;
        std::vector<D3D11_SUBRESOURCE_DATA> initial;
        for(const auto& mip:texture.mips)initial.push_back({mip.blocks.data(),mip.pitch,0});
        D3D11_TEXTURE2D_DESC d{};
        d.Width=texture.mips.front().width;d.Height=texture.mips.front().height;
        d.MipLevels=UINT(initial.size());d.SampleDesc.Count=d.ArraySize=1;
        d.Format=texture.dxt==1?DXGI_FORMAT_BC1_UNORM:texture.dxt==3?DXGI_FORMAT_BC2_UNORM:DXGI_FORMAT_BC3_UNORM;
        d.Usage=D3D11_USAGE_IMMUTABLE;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> tex;
        if(FAILED(device->CreateTexture2D(&d,initial.data(),&tex)) ||
           FAILED(device->CreateShaderResourceView(tex.Get(),nullptr,&slot.view)))return nullptr;
        return slot.view.Get();
    }
    void ensure(Capture& c,UINT w,UINT h,bool artworkTexture=false) {
        if(c.texture && c.width==w && c.height==h) return;
        if(!w||!h||w>16384||h>16384) throw std::runtime_error("Invalid live GUI surface dimensions");
        c={};c.width=w;c.height=h;
        D3D11_TEXTURE2D_DESC desc{};desc.Width=w;desc.Height=h;desc.MipLevels=desc.ArraySize=1;desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        if(artworkTexture){desc.MipLevels=0;desc.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;}
        check(device->CreateTexture2D(&desc,nullptr,&c.texture),"Live GUI texture");check(device->CreateRenderTargetView(c.texture.Get(),nullptr,&c.target),"Live GUI RTV");check(device->CreateShaderResourceView(c.texture.Get(),nullptr,&c.source),"Live GUI SRV");
    }
};
UiRenderer::UiRenderer(ID3D11Device* device):impl_(std::make_unique<Impl>(device)){}
UiRenderer::~UiRenderer()=default;
void UiRenderer::beginFrame(){auto& p=*impl_;++p.frame;p.selected=0;for(auto i=p.captures.begin();i!=p.captures.end();)if(p.frame-i->second.touched>120)i=p.captures.erase(i);else ++i;}
void UiRenderer::reset(){auto& p=*impl_;p.output={};p.captures.clear();p.artwork.clear();p.layout.clear();p.geometry.clear();p.selected=0;}
void UiRenderer::select(uint64_t id){impl_->selected=id;}
bool UiRenderer::ready(uint64_t id)const{const auto& p=*impl_;if(id==UINT64_MAX){for(const auto& c:p.captures)if(c.second.touched==p.frame)return true;return false;}auto i=p.captures.find(id);return i!=p.captures.end() && i->second.touched==p.frame;}
void UiRenderer::draw(void (*invoke)(void*),void* argument) {
    auto& p=*impl_;SavedState state(p.context.Get(),false);
    if(!p.captures.count(p.selected) && p.captures.size()>=27) {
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
void UiRenderer::composite(ID3D11Texture2D* eyes,const Mat4 (&eyeVP)[2],const std::vector<UiDraw>& panels,
                           ID3D11ShaderResourceView* sceneDepth,const UiArms* arms) {
    auto& p=*impl_;
    for(const auto& panel:panels)if(panel.wrist && uiSurfaceValid(panel.surface)) {
        auto& capture=p.captures[panel.surface.captureId];
        auto& art=p.artwork[panel.surface.captureId];
        if(!capture.texture || !(art==*panel.wrist)) {
            const auto pixels=paintWrist(*panel.wrist);
            const auto& a=*panel.wrist;
            p.ensure(capture,artWidth(a),artHeight(a),true);
            p.context->UpdateSubresource(capture.texture.Get(),0,nullptr,pixels.data(),capture.width*4,0);
            p.context->GenerateMips(capture.source.Get());
            art=*panel.wrist;
        }
        capture.touched=p.frame;
    }
    if(p.output.texture.Get()!=eyes)p.output={};
    SavedState saved(p.context.Get(),true);
    if(p.output.depthView)p.context->ClearDepthStencilView(p.output.depthView.Get(),D3D11_CLEAR_DEPTH,1,0);
    // UI owns a separate depth buffer. The nearest complete panel rectangle
    // wins at each eye pixel, matching geometric input even for intersecting
    // windows. Sparse panel pixels show the world, not a clickable window
    // hidden behind them. The world itself is still traversed only once.
    for(const auto& panel:panels)compositeOne(eyes,eyeVP,panel.surface,panel.pointer,true,sceneDepth,arms);
    // On exactly coplanar ties the first candidate wins, as in UiSpace::input.
    for(auto i=panels.rbegin();i!=panels.rend();++i)compositeOne(eyes,eyeVP,i->surface,i->pointer,false,sceneDepth,arms);
}
void UiRenderer::compositeOne(ID3D11Texture2D* eyes,const Mat4 (&eyeVP)[2],const UiSurface& surface,const UiPointerResult& pointer,
                              bool depthOnly,ID3D11ShaderResourceView* sceneDepth,const UiArms* arms) {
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
    const float w=float(uiWidth(surface)),h=float(uiHeight(surface));
    const bool mesh=surface.shape!=Shape::Plane;
    // A lifted item keeps trigger capture out in the air. Only mark a
    // destination while the tip or ray actually intersects the pack.
    const bool showCursor=pointer.hover || (pointer.captured && surface.shape!=Shape::Pack && surface.shape!=Shape::Case);
    const float cursor=showCursor && !pointer.tab?(mesh?2.f:1.f):(mesh?-1.f:0.f);
    Constants constants{{eyeVP[0],eyeVP[1]},inverse(view(surface.pose)),{(float(pointer.x)-surface.cropX)/w,(float(pointer.y)-surface.cropY)/h,cursor,pointer.held?1.f:0.f},{surface.widthMeters,surface.heightMeters,w,h},{float(surface.cropX)/surface.widthPixels,float(surface.cropY)/surface.heightPixels,w/surface.widthPixels,h/surface.heightPixels}};
    const auto& t=surface.taper;
    constants.taper[0]=t.center.x;constants.taper[1]=t.center.y;constants.taper[2]=t.center.z;
    constants.slope[0]=t.slope.x;constants.slope[1]=t.slope.y;constants.slope[2]=t.slope.z;
    if(surface.shape==Shape::Book) {
        constants.taper[3]=float(pointer.tab);
        const auto art=p.artwork.find(surface.captureId);
        if(art!=p.artwork.end())constants.slope[3]=float(1+art->second.page);
    }
    const auto& rect=surface.preview;
    constants.preview[0]=rect.left;constants.preview[1]=rect.top;
    constants.preview[2]=rect.right;constants.preview[3]=rect.bottom;constants.mode[0]=rect.mode;
    constants.mode[2]=(sceneDepth && mesh)?1.f:0.f;
    constants.eye[0][3]=depthOnly?1.f:0.f;
    const auto* finish=mesh?p.gearTextures(surface.shape):nullptr;
    constants.mode[3]=!finish?0.f:surface.shape==Shape::LeftCuff?-1.f:1.f;
    for(unsigned i=0;i<2;++i) {
        // Each eye is where its projection collapses: clip (0,0,1,0).
        const auto back=inverse(eyeVP[i]);
        constants.back[i]=back;
        const float depth=back.m[3][2];
        for(unsigned j=0;j<3;++j)constants.eye[i][j]=std::abs(depth)>1.e-9f?back.m[j][2]/depth:0.f;
    }
    constants.reach[0]=1.f/desc.Width;constants.reach[1]=1.f/desc.Height;
    // A cuff is worn on the arm and stays part of the scenery around it.
    constants.reach[2]=arms && surface.shape!=Shape::LeftCuff && surface.shape!=Shape::RightCuff?1.f:0.f;
    if(arms)for(unsigned i=0;i<3;++i)if(arms->arm[i].valid) {
        const auto& a=arms->arm[i];
        const Vec3 joints[]={a.elbow,a.wrist,a.tip};
        for(unsigned j=0;j<3;++j) {
            float* to=constants.arm[i*3+j];
            to[0]=joints[j].x;to[1]=joints[j].y;to[2]=joints[j].z;to[3]=j==1?.10f:j?0.f:i==2?.08f:.075f;
        }
    }
    p.context->UpdateSubresource(p.constants.Get(),0,nullptr,&constants,0,0);
    auto target=output.view.Get();p.context->OMSetRenderTargets(depthOnly?0:1,depthOnly?nullptr:&target,output.depthView.Get());p.context->OMSetBlendState(p.compositeBlend.Get(),nullptr,0xffffffff);p.context->OMSetDepthStencilState(depthOnly?p.panelDepthWrite.Get():p.panelDepthRead.Get(),0);
    D3D11_VIEWPORT viewport{0,0,float(desc.Width),float(desc.Height),0,1};p.context->RSSetViewports(1,&viewport);p.context->RSSetState(p.raster.Get());
    UINT count=6;
    if(mesh) {
        auto& buffer=p.geometry[surface.shape];
        if(surface.mesh && p.layout[surface.shape]!=surface.mesh) {
            buffer.Reset();p.layout[surface.shape]=surface.mesh;
        }
        const auto& vertices=surface.mesh?*surface.mesh:gearMesh(surface.shape);
        if(vertices.empty())return;
        count=UINT(vertices.size());
        UINT stride=sizeof(GearVertex),offset=0;
        if(!buffer) {
            D3D11_BUFFER_DESC bd{};bd.ByteWidth=stride*count;bd.Usage=D3D11_USAGE_IMMUTABLE;bd.BindFlags=D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA data{vertices.data(),0,0};
            check(p.device->CreateBuffer(&bd,&data,&buffer),"Gear mesh");
        }
        auto vb=buffer.Get();p.context->IASetVertexBuffers(0,1,&vb,&stride,&offset);
    }
    p.context->IASetInputLayout(mesh?p.gearLayout.Get():nullptr);p.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    p.context->VSSetShader(mesh?p.gearVS.Get():p.vs.Get(),nullptr,0);p.context->GSSetShader(p.gs.Get(),nullptr,0);p.context->PSSetShader((depthOnly && !mesh)?nullptr:p.ps.Get(),nullptr,0);p.context->HSSetShader(nullptr,nullptr,0);p.context->DSSetShader(nullptr,nullptr,0);
    auto cb=p.constants.Get();p.context->VSSetConstantBuffers(0,1,&cb);p.context->GSSetConstantBuffers(0,1,&cb);p.context->PSSetConstantBuffers(0,1,&cb);
    auto source=capture.source.Get();auto sampler=p.sampler.Get();p.context->PSSetShaderResources(0,1,&source);p.context->PSSetSamplers(0,1,&sampler);
    if(!depthOnly || mesh)p.context->PSSetShaderResources(2,1,&sceneDepth);
    if(finish) {
        ID3D11ShaderResourceView* views[]={finish->colour.Get(),finish->surface.Get()};
        p.context->PSSetShaderResources(3,2,views);
    }
    // The prepass and controller use the single unsplit mesh. Only colour
    // rendering needs a resource change between differently finished goods.
    auto art=p.artwork.find(surface.captureId);
    unsigned first=0;
    if(!depthOnly && (surface.shape==Shape::Pack || surface.shape==Shape::Case || surface.shape==Shape::Item) &&
       art!=p.artwork.end() && art->second.lining) {
        const auto& lining=*art->second.lining;
        auto draw=[&](unsigned end,ID3D11ShaderResourceView* view) {
            if(first>=end)return;
            const float textured=view?1.f:0.f;
            if(constants.mode[1]!=textured) {
                constants.mode[1]=textured;
                p.context->UpdateSubresource(p.constants.Get(),0,nullptr,&constants,0,0);
            }
            p.context->PSSetShaderResources(1,1,&view);
            p.context->Draw(end-first,first);first=end;
        };
        const auto& spans=surface.shape==Shape::Item?lining.looseFinishes:lining.finishes;
        for(const auto& span:spans) {
            if(span.first<first || span.first>count || span.count>count-span.first)continue;
            if(auto view=p.itemFinish(span.diffuse)) {
                draw(span.first,nullptr);
                draw(span.first+span.count,view);
            }
        }
        draw(count,nullptr);
    } else p.context->Draw(count,0);
}
}
