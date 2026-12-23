// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/stereo_renderer.hpp"
#include "okvr/shader_stereo.hpp"
#include "okvr/ui_renderer.hpp"
#include "okvr/render_diagnostic.hpp"
#include <wrl/client.h>
#include <array>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
namespace okvr {
using Microsoft::WRL::ComPtr;
namespace {
const GUID shaderCodeId={0x9a2a25f1,0x059e,0x452b,{0x9e,0xb9,0x19,0x14,0x86,0x88,0x68,0x36}};
void check(HRESULT result,const char* operation) {
    if(FAILED(result)) throw std::runtime_error(std::string(operation)+": "+std::to_string(static_cast<unsigned>(result)));
}
std::vector<uint8_t> shaderCode(ID3D11DeviceChild* shader) {
    UINT size=0;
    if(!shader || FAILED(shader->GetPrivateData(shaderCodeId,&size,nullptr)) || !size)
        throw std::runtime_error("Original shader bytecode was not captured before first use");
    std::vector<uint8_t> result(size);
    check(shader->GetPrivateData(shaderCodeId,&size,result.data()),"Read original shader bytecode");
    return result;
}
ComPtr<ID3D11Texture2D> texture(ID3D11View* view) {
    ComPtr<ID3D11Resource> resource;view->GetResource(&resource);
    ComPtr<ID3D11Texture2D> result;check(resource.As(&result),"A stereo view must reference a 2D texture");return result;
}
DXGI_FORMAT resourceFormat(DXGI_FORMAT format) {
    if(format==DXGI_FORMAT_D32_FLOAT) return DXGI_FORMAT_R32_TYPELESS;
    if(format==DXGI_FORMAT_D24_UNORM_S8_UINT) return DXGI_FORMAT_R24G8_TYPELESS;
    if(format==DXGI_FORMAT_D16_UNORM) return DXGI_FORMAT_R16_TYPELESS;
    if(format==DXGI_FORMAT_D32_FLOAT_S8X24_UINT) return DXGI_FORMAT_R32G8X24_TYPELESS;
    return format;
}
struct SavedDraw {
    ID3D11DeviceContext* context;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11GeometryShader> gs;
    ComPtr<ID3D11HullShader> hs;
    ComPtr<ID3D11DomainShader> ds;
    ComPtr<ID3D11Buffer> gsConstants,psConstants;
    std::array<ComPtr<ID3D11RenderTargetView>,8> rt;
    ComPtr<ID3D11DepthStencilView> depth;
    std::array<ComPtr<ID3D11ShaderResourceView>,32> resources;
    std::array<ID3D11ShaderResourceView*,32> resourcePointers{};
    std::array<ID3D11RenderTargetView*,8> rtPointers{};
    bool changed=false;
    explicit SavedDraw(ID3D11DeviceContext* c):context(c) {
        UINT instances=0;c->VSGetShader(&vs,nullptr,&instances);
        if(instances) throw std::runtime_error("Vertex shader class instances need a stereo adapter");
        instances=0;c->PSGetShader(&ps,nullptr,&instances);
        if(instances) throw std::runtime_error("Pixel shader class instances need a stereo adapter");
        c->GSGetShader(&gs,nullptr,nullptr);c->HSGetShader(&hs,nullptr,nullptr);c->DSGetShader(&ds,nullptr,nullptr);
        c->GSGetConstantBuffers(13,1,&gsConstants);c->PSGetConstantBuffers(13,1,&psConstants);
        c->OMGetRenderTargets(8,rtPointers.data(),&depth);
        for(unsigned i=0;i<8;++i) rt[i].Attach(rtPointers[i]);
        c->PSGetShaderResources(0,32,resourcePointers.data());
        for(unsigned i=0;i<32;++i) resources[i].Attach(resourcePointers[i]);
    }
    ~SavedDraw() {
        if(!changed) return;
        // Unbind array inputs before restoring outputs: either may alias the
        // same resource in a subsequent compositor pass.
        ID3D11ShaderResourceView* empty[32]{};context->PSSetShaderResources(0,32,empty);
        context->OMSetRenderTargets(8,rtPointers.data(),depth.Get());
        context->PSSetShaderResources(0,32,resourcePointers.data());
        context->GSSetShader(gs.Get(),nullptr,0);context->PSSetShader(ps.Get(),nullptr,0);
        auto g=gsConstants.Get(),p=psConstants.Get();context->GSSetConstantBuffers(13,1,&g);context->PSSetConstantBuffers(13,1,&p);
    }
};
}
void rememberShader(ID3D11DeviceChild* shader,const void* bytes,size_t length) {
    if(!shader || !bytes || !length || length>std::numeric_limits<UINT>::max()) throw std::invalid_argument("Invalid shader bytecode");
    check(shader->SetPrivateData(shaderCodeId,static_cast<UINT>(length),bytes),"Retain original shader bytecode");
}
struct StereoRenderer::Impl {
    ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Buffer> transforms,mask;
    StereoRenderStats stats;
    RenderDiagnostic diagnostic;
    std::unique_ptr<UiRenderer> ui;
    uint64_t frame=0;
    bool deferredLighting=false,atmosphereFog=false;
    StereoPixelConstants pixelConstants{};
    bool lightingGeometry=false,maskUploaded=false;
    struct Target {
        ComPtr<ID3D11Texture2D> original,eyes;
        ComPtr<ID3D11RenderTargetView> menuSurround;
        ComPtr<ID3D11ShaderResourceView> sceneDepth;
        uint64_t worldFrame{};
        unsigned worldDepthDraws{};
        D3D11_TEXTURE2D_DESC desc{};
        // Stereo is authoritative only after an accepted write. A shared write
        // invalidates it, so old eye data cannot silently survive resource reuse.
        bool written=false,needsRefresh=false;
        uint64_t lastFrame=0;
    };
    template<class T> struct View {ComPtr<T> original,eyes;Target* target{};};
    struct ResourceView {
        ComPtr<ID3D11ShaderResourceView> original,shared,stereo;
        ComPtr<ID3D11Texture2D> source;
        D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
        Target* target{};
        uint64_t touched=0;
    };
    struct Vertex {
        ComPtr<ID3D11VertexShader> original;
        ComPtr<ID3D11GeometryShader> shader[2];
        StereoEyeBinding binding[2];
    };
    struct Pixel {ComPtr<ID3D11PixelShader> original;std::unordered_map<unsigned,ComPtr<ID3D11PixelShader>> variants;std::unordered_map<unsigned,uint32_t> slots;};
    std::unordered_map<ID3D11Texture2D*,std::unique_ptr<Target>> targets;
    std::unordered_map<ID3D11RenderTargetView*,View<ID3D11RenderTargetView>> rtvs;
    std::unordered_map<ID3D11DepthStencilView*,View<ID3D11DepthStencilView>> dsvs;
    std::unordered_map<ID3D11ShaderResourceView*,ResourceView> srvs;
    std::unordered_map<ID3D11VertexShader*,Vertex> vertices;
    std::unordered_map<ID3D11PixelShader*,Pixel> pixels;
    explicit Impl(ID3D11Device* d):device(d) {
        if(!d || d->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0) throw std::invalid_argument("Stereo requires a D3D11 feature-level 11 device");
        d->GetImmediateContext(&context);
        ui=std::make_unique<UiRenderer>(d);
        D3D11_BUFFER_DESC desc{};desc.ByteWidth=128;desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        check(d->CreateBuffer(&desc,nullptr,&transforms),"Stereo transform constants");
        desc.ByteWidth=sizeof(StereoPixelConstants);check(d->CreateBuffer(&desc,nullptr,&mask),"Stereo resource and lighting constants");
    }
    Target* find(ID3D11Texture2D* original) {
        auto i=targets.find(original);return i==targets.end()?nullptr:i->second.get();
    }
    void refresh(Target& target) {
        for(unsigned eye=0;eye<2;++eye) for(unsigned mip=0;mip<target.desc.MipLevels;++mip) {
            context->CopySubresourceRegion(target.eyes.Get(),D3D11CalcSubresource(mip,eye,target.desc.MipLevels),0,0,0,target.original.Get(),mip,nullptr);
            ++stats.initializationCopies;
        }
        target.needsRefresh=false;
    }
    Target& promote(ID3D11Texture2D* original) {
        if(auto existing=find(original)) {
            if(existing->needsRefresh) refresh(*existing);
            return *existing;
        }
        auto result=std::make_unique<Target>();result->original=original;original->GetDesc(&result->desc);
        auto desc=result->desc;
        if(desc.ArraySize!=1 || desc.SampleDesc.Count!=1 || desc.Usage!=D3D11_USAGE_DEFAULT || desc.CPUAccessFlags || (desc.MiscFlags&~D3D11_RESOURCE_MISC_GENERATE_MIPS))
            throw std::runtime_error("Stereo target requires a default, single-sample, non-shared 2D resource");
        desc.ArraySize=2;desc.Format=resourceFormat(desc.Format);desc.BindFlags|=D3D11_BIND_SHADER_RESOURCE;
        check(device->CreateTexture2D(&desc,nullptr,&result->eyes),"Promote game target to two eye layers");
        refresh(*result);++stats.resourceAllocations;
        auto pointer=result.get();targets.emplace(original,std::move(result));return *pointer;
    }
    View<ID3D11RenderTargetView>& rtv(ID3D11RenderTargetView* original) {
        auto found=rtvs.find(original);if(found!=rtvs.end()) {
            if(found->second.target->needsRefresh) refresh(*found->second.target);
            return found->second;
        }
        D3D11_RENDER_TARGET_VIEW_DESC desc{};original->GetDesc(&desc);
        if(desc.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D) throw std::runtime_error("Unsupported stereo RTV dimension");
        const auto mip=desc.Texture2D.MipSlice;auto source=texture(original);auto& target=promote(source.Get());
        desc.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2DARRAY;desc.Texture2DArray={mip,0,2};
        View<ID3D11RenderTargetView> result;result.original=original;result.target=&target;
        check(device->CreateRenderTargetView(target.eyes.Get(),&desc,&result.eyes),"Stereo RTV");
        return rtvs.emplace(original,std::move(result)).first->second;
    }
    View<ID3D11DepthStencilView>& dsv(ID3D11DepthStencilView* original) {
        auto found=dsvs.find(original);if(found!=dsvs.end()) {
            if(found->second.target->needsRefresh) refresh(*found->second.target);
            return found->second;
        }
        D3D11_DEPTH_STENCIL_VIEW_DESC desc{};original->GetDesc(&desc);
        if(desc.ViewDimension!=D3D11_DSV_DIMENSION_TEXTURE2D) throw std::runtime_error("Unsupported stereo DSV dimension");
        const auto mip=desc.Texture2D.MipSlice;auto source=texture(original);auto& target=promote(source.Get());
        desc.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2DARRAY;desc.Texture2DArray={mip,0,2};
        View<ID3D11DepthStencilView> result;result.original=original;result.target=&target;
        check(device->CreateDepthStencilView(target.eyes.Get(),&desc,&result.eyes),"Stereo DSV");
        return dsvs.emplace(original,std::move(result)).first->second;
    }
    ID3D11ShaderResourceView* srv(ID3D11ShaderResourceView* original,bool& stereo) {
        if(!original) return nullptr;
        auto& result=srvs[original];
        result.touched=frame;
        if(!result.original) {
            // A retained view keeps its immutable descriptor and source alive.
            // Commit only after validation, so a failed first use can retry.
            D3D11_SHADER_RESOURCE_VIEW_DESC desc{};original->GetDesc(&desc);
            if(desc.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D) throw std::runtime_error("Transformed texture slot has a non-2D resource view");
            auto source=texture(original);
            result.desc=desc;result.source=std::move(source);result.original=original;
        }
        // Promotion and authoritative writes can change after this view was
        // cached. Resolve them on every bind; never cache the stereo decision.
        result.target=find(result.source.Get());
        stereo=result.target && result.target->written;
        auto& view=stereo?result.stereo:result.shared;
        if(!view) {
            auto desc=result.desc;
            const auto mip=desc.Texture2D.MostDetailedMip,levels=desc.Texture2D.MipLevels;
            desc.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2DARRAY;desc.Texture2DArray={mip,levels,0,stereo?2u:1u};
            check(device->CreateShaderResourceView(stereo?result.target->eyes.Get():result.source.Get(),&desc,&view),"Array shader resource view");
        }
        return view.Get();
    }
    ID3D11ShaderResourceView* gearDepth(ID3D11Texture2D* eyes) {
        if(!eyes)return nullptr;
        D3D11_TEXTURE2D_DESC output{};eyes->GetDesc(&output);
        Target* best=nullptr;
        // Only this frame's world passes at full eye resolution are
        // eligible. Ignore shadow, downsample, cleared and stale targets.
        for(auto& entry:targets) {
            auto& t=*entry.second;
            if(!t.written || t.worldFrame!=frame || !t.worldDepthDraws ||
               t.desc.Width!=output.Width || t.desc.Height!=output.Height || t.desc.MipLevels!=1)continue;
            if(!best || t.worldDepthDraws>best->worldDepthDraws)best=&t;
        }
        if(!best)return nullptr;
        if(!best->sceneDepth) {
            D3D11_SHADER_RESOURCE_VIEW_DESC d{};
            switch(resourceFormat(best->desc.Format)) {
                case DXGI_FORMAT_R32_TYPELESS:d.Format=DXGI_FORMAT_R32_FLOAT;break;
                case DXGI_FORMAT_R16_TYPELESS:d.Format=DXGI_FORMAT_R16_UNORM;break;
                case DXGI_FORMAT_R24G8_TYPELESS:d.Format=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;break;
                case DXGI_FORMAT_R32G8X24_TYPELESS:d.Format=DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;break;
                default:return nullptr;
            }
            d.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2DARRAY;d.Texture2DArray={0,1,0,2};
            if(FAILED(device->CreateShaderResourceView(best->eyes.Get(),&d,&best->sceneDepth)))return nullptr;
        }
        return best->sceneDepth.Get();
    }
    void releaseIdleResourceViews() {
        // Cached array views retain the game's source texture. Let streamed
        // assets unload after they stop being sampled; recreate views on reuse.
        // Targets own stereo history separately and never borrow these entries.
        if(frame%60)return;
        for(auto i=srvs.begin();i!=srvs.end();)
            if(frame-i->second.touched>120)i=srvs.erase(i);else ++i;
    }
    Vertex& vertex(ID3D11VertexShader* original,bool screen) {
        auto& result=vertices[original];if(!result.original) result.original=original;
        if(!result.shader[screen]) {
            auto code=shaderCode(original);auto generated=makeStereoGeometryShader(code.data(),code.size(),screen);
            check(device->CreateGeometryShader(generated.bytecode.data(),generated.bytecode.size(),nullptr,&result.shader[screen]),"Stereo geometry shader");
            result.binding[screen]=generated.eye;++stats.shaderCompilations;
        }
        return result;
    }
    ID3D11PixelShader* pixel(ID3D11PixelShader* original,StereoEyeBinding eye,uint32_t& slots) {
        if(!original) {slots=0;return nullptr;}
        const unsigned key=eye.registerIndex*4+eye.component+(deferredLighting?128:0)+(atmosphereFog?256:0);
        auto& result=pixels[original];if(!result.original) result.original=original;
        auto found=result.variants.find(key);
        if(found==result.variants.end()) {
            auto code=shaderCode(original);auto generated=makeStereoPixelShader(code.data(),code.size(),eye,deferredLighting,deferredLighting,atmosphereFog);
            ComPtr<ID3D11PixelShader> shader;
            check(device->CreatePixelShader(generated.bytecode.data(),generated.bytecode.size(),nullptr,&shader),"Stereo pixel shader");
            found=result.variants.emplace(key,std::move(shader)).first;result.slots.emplace(key,generated.arraySlots);++stats.shaderCompilations;
        }
        slots=result.slots.at(key);return found->second.Get();
    }
    void invalidate(ID3D11View* view) {
        if(!view) return;
        ComPtr<ID3D11Resource> resource;view->GetResource(&resource);ComPtr<ID3D11Texture2D> source;
        if(SUCCEEDED(resource.As(&source))) if(auto target=find(source.Get())) {target->written=false;target->needsRefresh=true;target->worldDepthDraws=0;}
    }
};
StereoRenderer::StereoRenderer(ID3D11Device* device):impl_(std::make_unique<Impl>(device)) {}
StereoRenderer::~StereoRenderer()=default;
void StereoRenderer::beginFrame(const Mat4 (&clipDelta)[2],const StereoLightingGeometry* geometry) {
    auto& p=*impl_;p.stats={};++p.frame;p.releaseIdleResourceViews();p.ui->beginFrame();
    // Native program labels describe this frame's scopes. A loading/menu
    // transition may start drawing before publishing another pixel label.
    p.deferredLighting=false;p.atmosphereFog=false;
    p.maskUploaded=false;
    p.lightingGeometry=geometry!=nullptr;if(geometry)p.pixelConstants.geometry=*geometry;
    p.diagnostic.begin(p.frame,clipDelta,sizeof(clipDelta));
    p.context->UpdateSubresource(p.transforms.Get(),0,nullptr,clipDelta,0,0);
}
void StereoRenderer::passLabels(const char* vertex,const char* pixel) {
    impl_->diagnostic.labels(vertex,pixel);
    if(pixel) {
        impl_->deferredLighting=*pixel && isDeferredLightingProgram(pixel);
        impl_->atmosphereFog=*pixel && isAtmosphereFogProgram(pixel);
    }
}
void StereoRenderer::draw(StereoPass pass,void (*invoke)(void*),void* argument) {
    if(!invoke) throw std::invalid_argument("Missing original draw");
    auto& p=*impl_;
    if(pass==StereoPass::Ui) {p.diagnostic.before(p.context.Get(),unsigned(pass));p.ui->draw(invoke,argument);++p.stats.uiDraws;return;}
    if(pass==StereoPass::Shared) {
        p.diagnostic.before(p.context.Get(),unsigned(pass));
        ID3D11RenderTargetView* rt[8]{};ComPtr<ID3D11DepthStencilView> ds;
        p.context->OMGetRenderTargets(8,rt,&ds);
        for(auto v:rt) {if(v) {p.invalidate(v);v->Release();}}p.invalidate(ds.Get());
        invoke(argument);++p.stats.sharedDraws;return;
    }
    if((p.deferredLighting || p.atmosphereFog) && !p.lightingGeometry)throw std::runtime_error("Deferred lighting or atmosphere has no current eye geometry");
    SavedDraw saved(p.context.Get());
    if(saved.gs||saved.hs||saved.ds) throw std::runtime_error("Existing geometry or tessellation stage requires an explicit stereo adapter");
    D3D11_PRIMITIVE_TOPOLOGY topology;p.context->IAGetPrimitiveTopology(&topology);
    if(topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST && topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP)
        throw std::runtime_error("Stereo conversion currently requires triangle topology");
    // UAV and stream-output writes cannot be duplicated implicitly.
    ID3D11UnorderedAccessView* uavs[8]{};p.context->OMGetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,0,8,uavs);
    bool hasUav=false;for(auto v:uavs) if(v) {hasUav=true;v->Release();}
    if(hasUav) throw std::runtime_error("Pixel UAV writes require a stereo side-effect contract");
    ID3D11Buffer* so[4]{};p.context->SOGetTargets(4,so);bool hasSO=false;
    for(auto buffer:so) if(buffer) {hasSO=true;buffer->Release();}
    if(hasSO) throw std::runtime_error("Stream-output draws require a separate stereo adapter");
    const bool screen=pass==StereoPass::Screen;
    auto& vertex=p.vertex(saved.vs.Get(),screen);uint32_t slots=0;
    auto pixel=p.pixel(saved.ps.Get(),vertex.binding[screen],slots);
    std::array<ID3D11RenderTargetView*,8> targets{};
    std::array<Impl::Target*,9> written{};unsigned writtenCount=0;
    for(unsigned i=0;i<8;++i) if(saved.rt[i]) {
        auto& view=p.rtv(saved.rt[i].Get());targets[i]=view.eyes.Get();written[writtenCount++]=view.target;
    }
    ID3D11DepthStencilView* depth=nullptr;
    if(saved.depth) {
        auto& view=p.dsv(saved.depth.Get());depth=view.eyes.Get();written[writtenCount++]=view.target;
        if(!screen) {
            auto& target=*view.target;
            if(target.worldFrame!=p.frame) {target.worldFrame=p.frame;target.worldDepthDraws=0;}
            ++target.worldDepthDraws;
        }
    }
    if(!writtenCount) throw std::runtime_error("Stereo draw has no color or depth target");
    uint32_t bits=0;auto resources=saved.resourcePointers;
    for(unsigned i=0;i<32;++i) if(slots&(1u<<i)) {
        bool stereo=false;resources[i]=p.srv(saved.resources[i].Get(),stereo);
        if(stereo) bits|=1u<<i;
    }
    // All fallible creation/validation happens before changing caller state.
    // Eye geometry changes at beginFrame; within this frame only the layer
    // bits change. The private buffer remains valid between restored draws.
    if(!p.maskUploaded || p.pixelConstants.layerMask[0]!=bits) {
        p.pixelConstants.layerMask[0]=bits;p.context->UpdateSubresource(p.mask.Get(),0,nullptr,&p.pixelConstants,0,0);p.maskUploaded=true;
    }
    saved.changed=true;
    ID3D11ShaderResourceView* empty[32]{};p.context->PSSetShaderResources(0,32,empty);
    p.context->OMSetRenderTargets(8,targets.data(),depth);
    p.context->PSSetShaderResources(0,32,resources.data());
    p.context->GSSetShader(vertex.shader[screen].Get(),nullptr,0);p.context->PSSetShader(pixel,nullptr,0);
    auto g=p.transforms.Get(),m=p.mask.Get();p.context->GSSetConstantBuffers(13,1,&g);p.context->PSSetConstantBuffers(13,1,&m);
    p.diagnostic.before(p.context.Get(),unsigned(pass),saved.vs.Get(),saved.ps.Get());
    invoke(argument);
    p.diagnostic.after(p.context.Get());
    for(unsigned i=0;i<writtenCount;++i) {written[i]->written=true;written[i]->lastFrame=p.frame;}
    ++p.stats.draws;if(screen) ++p.stats.screenDraws;else ++p.stats.worldDraws;
}
void StereoRenderer::cleared(ID3D11RenderTargetView* original,const float color[4]) {
    if(!original) return;auto& p=*impl_;auto source=texture(original);auto target=p.find(source.Get());if(!target) return;
    // A clear may use a new mip/view of an existing texture. Resolve that view,
    // rather than only clearing the particular view first seen by draw().
    auto& view=p.rtv(original);p.context->ClearRenderTargetView(view.eyes.Get(),color);
}
void StereoRenderer::cleared(ID3D11DepthStencilView* original,UINT flags,float depth,UINT8 stencil) {
    if(!original) return;auto& p=*impl_;auto source=texture(original);auto target=p.find(source.Get());if(!target) return;
    auto& view=p.dsv(original);p.context->ClearDepthStencilView(view.eyes.Get(),flags,depth,stencil);
    if(flags&D3D11_CLEAR_DEPTH)target->worldDepthDraws=0;
}
void StereoRenderer::copied(ID3D11Resource* destination,ID3D11Resource* source) {
    auto& p=*impl_;ComPtr<ID3D11Texture2D> dst,src;
    if(!destination || !source || FAILED(destination->QueryInterface(IID_PPV_ARGS(&dst))) || FAILED(source->QueryInterface(IID_PPV_ARGS(&src)))) return;
    auto from=p.find(src.Get()),to=p.find(dst.Get());
    if(from && from->written) {
        auto& target=p.promote(dst.Get());
        p.context->CopyResource(target.eyes.Get(),from->eyes.Get());target.written=true;target.lastFrame=p.frame;++p.stats.copyOperations;
    } else if(to) {to->written=false;to->needsRefresh=true;}
}
void StereoRenderer::copiedRegion(ID3D11Resource* destination,UINT subresource,UINT x,UINT y,UINT z,ID3D11Resource* source,UINT sourceSubresource,const D3D11_BOX* box) {
    auto& p=*impl_;ComPtr<ID3D11Texture2D> dst,src;
    if(!destination || !source || FAILED(destination->QueryInterface(IID_PPV_ARGS(&dst))) || FAILED(source->QueryInterface(IID_PPV_ARGS(&src)))) return;
    auto from=p.find(src.Get()),to=p.find(dst.Get());
    if(from && from->written) {
        auto& target=p.promote(dst.Get());
        if(subresource>=target.desc.MipLevels || sourceSubresource>=from->desc.MipLevels) throw std::runtime_error("Stereo copy subresource exceeds original 2D mip range");
        for(unsigned eye=0;eye<2;++eye) {
            p.context->CopySubresourceRegion(target.eyes.Get(),D3D11CalcSubresource(subresource,eye,target.desc.MipLevels),x,y,z,from->eyes.Get(),D3D11CalcSubresource(sourceSubresource,eye,from->desc.MipLevels),box);
            ++p.stats.copyOperations;
        }
        target.written=true;target.lastFrame=p.frame;
    } else if(to) {to->written=false;to->needsRefresh=true;}
}
void StereoRenderer::updated(ID3D11Resource* destination) {
    auto& p=*impl_;ComPtr<ID3D11Texture2D> dst;
    if(destination && SUCCEEDED(destination->QueryInterface(IID_PPV_ARGS(&dst)))) if(auto target=p.find(dst.Get())) {target->written=false;target->needsRefresh=true;}
}
void StereoRenderer::generatedMips(ID3D11ShaderResourceView* original) {
    if(!original) return;auto& p=*impl_;auto source=texture(original);auto target=p.find(source.Get());
    if(!target || !target->written) return;
    bool stereo=false;auto view=p.srv(original,stereo);if(stereo) p.context->GenerateMips(view);
}
ID3D11Texture2D* StereoRenderer::stereoTexture(ID3D11Texture2D* original) const {
    auto target=impl_->find(original);return target && target->written && target->lastFrame==impl_->frame?target->eyes.Get():nullptr;
}
ID3D11Texture2D* StereoRenderer::menuBackdrop(ID3D11Texture2D* original) {
    auto& p=*impl_;if(!p.ui->ready())return nullptr;
    // The flat backbuffer may contain last frame's mirror, including the menu
    // itself. Clear a neutral surround so it cannot recursively reappear.
    auto& target=p.promote(original);
    if(!target.menuSurround)check(p.device->CreateRenderTargetView(target.eyes.Get(),nullptr,&target.menuSurround),"Menu surround target");
    const float surround[4]{.018f,.024f,.033f,1.f};p.context->ClearRenderTargetView(target.menuSurround.Get(),surround);
    target.written=true;target.lastFrame=p.frame;return target.eyes.Get();
}
void StereoRenderer::reset() {
    auto& p=*impl_;p.ui->reset();p.srvs.clear();p.rtvs.clear();p.dsvs.clear();p.targets.clear();p.vertices.clear();p.pixels.clear();p.stats={};
    p.deferredLighting=false;p.atmosphereFog=false;p.lightingGeometry=false;p.maskUploaded=false;p.pixelConstants={};
}
const StereoRenderStats& StereoRenderer::stats() const {return impl_->stats;}
bool StereoRenderer::uiReady() const {return impl_->ui->ready();}
void StereoRenderer::compositeUi(ID3D11Texture2D* eyes,const Mat4 (&eyeVP)[2],const UiSurface& surface,const UiPointerResult& pointer) {impl_->ui->composite(eyes,eyeVP,surface,pointer);}
void StereoRenderer::compositeUi(ID3D11Texture2D* eyes,const Mat4 (&eyeVP)[2],const std::vector<UiDraw>& panels,const UiArms* arms) {
    auto scene=impl_->gearDepth(eyes);
    impl_->stats.gearDepth=scene!=nullptr;
    impl_->ui->composite(eyes,eyeVP,panels,scene,arms);
}
void StereoRenderer::uiDrawScope(uint64_t surfaceId){impl_->ui->select(surfaceId);}
bool StereoRenderer::uiSurfaceReady(uint64_t surfaceId)const{return impl_->ui->ready(surfaceId);}
}
