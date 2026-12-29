// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/ui_renderer.hpp"
#include "d3d_check.hpp"
#include "finish_textures.hpp"
#include "gear_shapes.hpp"
#include "okvr/background.hpp"
#include "panel_pipeline.hpp"
#include "panel_shader.hpp"
#include <array>
#include <optional>
#include <unordered_map>

namespace okvr {
using Microsoft::WRL::ComPtr;

namespace {
constexpr unsigned colorTargets = D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, textureSlots = 32;
constexpr UINT everySample = 0xffffffff;

// Texture registers of the panel shader.
enum TextureSlot : UINT { ImageSlot = 0, ItemSlot = 1, SceneSlot = 2, BakedSlot = 3 };

// The game's render targets and how it blends into them, put back on
// destruction.
class SavedOutputs {
    ID3D11DeviceContext* context_;
    std::array<ID3D11RenderTargetView*, colorTargets> colors_{};
    ComPtr<ID3D11DepthStencilView> depth_;
    ComPtr<ID3D11BlendState> blend_;
    float factors_[4]{};
    UINT sampleMask_{};
    ComPtr<ID3D11DepthStencilState> depthState_;
    UINT stencil_{};

public:
    explicit SavedOutputs(ID3D11DeviceContext* context) : context_(context) {
        context->OMGetRenderTargets(colorTargets, colors_.data(), &depth_);
        context->OMGetBlendState(&blend_, factors_, &sampleMask_);
        context->OMGetDepthStencilState(&depthState_, &stencil_);
    }

    ~SavedOutputs() {
        context_->OMSetRenderTargets(colorTargets, colors_.data(), depth_.Get());
        context_->OMSetBlendState(blend_.Get(), factors_, sampleMask_);
        context_->OMSetDepthStencilState(depthState_.Get(), stencil_);
        for (auto view : colors_)
            if (view)
                view->Release();
    }

    SavedOutputs(const SavedOutputs&) = delete;
    SavedOutputs& operator=(const SavedOutputs&) = delete;

    ID3D11RenderTargetView* firstColor() const { return colors_[0]; }
};

// Everything the panels change, put back on destruction.
class SavedPipeline {
    ID3D11DeviceContext* context_;
    std::optional<SavedOutputs> outputs_;
    ComPtr<ID3D11RasterizerState> raster_;
    std::array<D3D11_VIEWPORT, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE>
        viewports_{};
    UINT viewportCount_ = UINT(viewports_.size());
    ComPtr<ID3D11VertexShader> vertex_;
    ComPtr<ID3D11PixelShader> pixel_;
    ComPtr<ID3D11GeometryShader> geometry_;
    ComPtr<ID3D11HullShader> hull_;
    ComPtr<ID3D11DomainShader> domain_;
    ComPtr<ID3D11Buffer> vertexConstants_, geometryConstants_, pixelConstants_, vertices_;
    UINT stride_{}, offset_{};
    std::array<ID3D11ShaderResourceView*, textureSlots> resources_{};
    ComPtr<ID3D11SamplerState> sampler_;
    ComPtr<ID3D11InputLayout> layout_;
    D3D11_PRIMITIVE_TOPOLOGY topology_{};

public:
    explicit SavedPipeline(ID3D11DeviceContext* context) : context_(context) {
        outputs_.emplace(context);
        context->RSGetState(&raster_);
        context->RSGetViewports(&viewportCount_, viewports_.data());
        context->VSGetShader(&vertex_, nullptr, nullptr);
        context->PSGetShader(&pixel_, nullptr, nullptr);
        context->GSGetShader(&geometry_, nullptr, nullptr);
        context->HSGetShader(&hull_, nullptr, nullptr);
        context->DSGetShader(&domain_, nullptr, nullptr);
        context->IAGetVertexBuffers(0, 1, &vertices_, &stride_, &offset_);
        context->VSGetConstantBuffers(0, 1, &vertexConstants_);
        context->GSGetConstantBuffers(0, 1, &geometryConstants_);
        context->PSGetConstantBuffers(0, 1, &pixelConstants_);
        context->PSGetShaderResources(0, textureSlots, resources_.data());
        context->PSGetSamplers(0, 1, &sampler_);
        context->IAGetInputLayout(&layout_);
        context->IAGetPrimitiveTopology(&topology_);
    }

    ~SavedPipeline() {
        // Panels' inputs go before the outputs return, and the game's inputs
        // return after them: the same resource may be on both sides.
        ID3D11ShaderResourceView* empty[textureSlots]{};
        context_->PSSetShaderResources(0, textureSlots, empty);
        outputs_.reset();
        context_->RSSetState(raster_.Get());
        context_->RSSetViewports(viewportCount_, viewports_.data());
        context_->VSSetShader(vertex_.Get(), nullptr, 0);
        context_->PSSetShader(pixel_.Get(), nullptr, 0);
        context_->GSSetShader(geometry_.Get(), nullptr, 0);
        context_->HSSetShader(hull_.Get(), nullptr, 0);
        context_->DSSetShader(domain_.Get(), nullptr, 0);
        context_->IASetVertexBuffers(0, 1, vertices_.GetAddressOf(), &stride_, &offset_);
        context_->VSSetConstantBuffers(0, 1, vertexConstants_.GetAddressOf());
        context_->GSSetConstantBuffers(0, 1, geometryConstants_.GetAddressOf());
        context_->PSSetConstantBuffers(0, 1, pixelConstants_.GetAddressOf());
        context_->PSSetShaderResources(0, textureSlots, resources_.data());
        context_->PSSetSamplers(0, 1, sampler_.GetAddressOf());
        context_->IASetInputLayout(layout_.Get());
        context_->IASetPrimitiveTopology(topology_);
        for (auto view : resources_)
            if (view)
                view->Release();
    }

    SavedPipeline(const SavedPipeline&) = delete;
    SavedPipeline& operator=(const SavedPipeline&) = delete;
};

bool isContainer(Shape shape) {
    return shape == Shape::Pack || shape == Shape::Case;
}

// What the shader draws for the pointer: nothing, a small ring on a flat
// panel, or a larger one on gear, which also has worn metal under it.
float cursorStyle(const UiSurface& surface, const UiPointerResult& pointer) {
    const bool gear = surface.shape != Shape::Plane;
    // A lifted item keeps trigger capture out in the air. Only mark a
    // destination while the tip or ray actually intersects the pack.
    const bool shown = pointer.hover || (pointer.captured && !isContainer(surface.shape));
    if (shown && !pointer.tab)
        return gear ? 2.f : 1.f;
    return gear ? -1.f : 0.f;
}

// Where an eye's projection collapses: clip (0,0,1,0).
Float4 eyePosition(const Mat4& clipToWorld) {
    const auto& m = clipToWorld.m;
    if (!(std::abs(m[3][2]) > 1.e-9f))
        return {};
    return {m[0][2] / m[3][2], m[1][2] / m[3][2], m[2][2] / m[3][2], 0};
}

void setArms(PanelConstants& constants, const UiArms& arms) {
    constexpr float forearm = .075f, thickForearm = .08f, hand = .10f;
    for (unsigned i = 0; i < 3; ++i) {
        const auto& arm = arms.arm[i];
        if (!arm.valid)
            continue;
        auto* capsule = constants.arm + i * 3;
        capsule[0] = {arm.elbow.x, arm.elbow.y, arm.elbow.z, i == 2 ? thickForearm : forearm};
        capsule[1] = {arm.wrist.x, arm.wrist.y, arm.wrist.z, hand};
        capsule[2] = {arm.tip.x, arm.tip.y, arm.tip.z, 0};
    }
}
} // namespace

struct UiRenderer::Impl {
    struct Image {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11RenderTargetView> target;
        ComPtr<ID3D11ShaderResourceView> source;
        UINT width{}, height{};
    };

    struct Painting {
        WristState art;
        std::vector<uint32_t> pixels;
    };

    // One live surface: pixels which MyGUI drew, or art painted for gear.
    struct Capture {
        Image image;
        uint64_t touched{};
        std::optional<WristState> art; // which the image shows
        Background<Painting> painting;
    };

    // The final eye layers with a depth buffer for panels alone.
    struct EyeOutput {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11RenderTargetView> color;
        ComPtr<ID3D11DepthStencilView> depth;
        unsigned width{}, height{};
    };

    struct GearBuffer {
        ComPtr<ID3D11Buffer> vertices;
        std::shared_ptr<const Mesh> custom; // null for a shape's own mesh
        UINT count = 0;
        uint64_t drawn = 0;
    };

    enum class Pass { Visibility, Color };

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    std::launch work;
    PanelPipeline pipeline;
    FinishTextures finishes;
    std::unordered_map<uint64_t, Capture> captures;
    std::unordered_map<const Mesh*, GearBuffer> gear;
    EyeOutput output;
    uint64_t frame = 1, selected = 0;

    Impl(ID3D11Device* d, std::launch w, bool allowInstancing)
        : device(d), work(w), pipeline(d, allowInstancing), finishes(d, w) {
        d->GetImmediateContext(&context);
    }

    // Art which is still being painted for the first time has no image yet.
    bool live(const Capture& capture) const {
        return capture.touched == frame && capture.image.texture;
    }

    bool ready(uint64_t id, const WristState* controls = nullptr) const {
        const auto found = captures.find(id);
        if (found == captures.end() || !live(found->second))
            return false;
        const auto& art = found->second.art;
        return !controls || (art && art->sameControls(*controls));
    }

    void create(Image& image, UINT width, UINT height, bool mipmaps) {
        if (image.texture && image.width == width && image.height == height)
            return;
        constexpr UINT largest = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
        if (!width || !height || width > largest || height > largest)
            throw std::runtime_error("Invalid live GUI surface dimensions");
        image = {};
        image.width = width;
        image.height = height;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = width;
        desc.Height = height;
        desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.MipLevels = mipmaps ? 0 : 1;
        desc.MiscFlags = mipmaps ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        check(device->CreateTexture2D(&desc, nullptr, &image.texture), "Live GUI texture");
        check(device->CreateRenderTargetView(image.texture.Get(), nullptr, &image.target),
            "Live GUI RTV");
        check(device->CreateShaderResourceView(image.texture.Get(), nullptr, &image.source),
            "Live GUI SRV");
    }

    // Makes room for one more surface by dropping the one unused the longest.
    void limitCaptures() {
        constexpr size_t most = 28;
        if (captures.count(selected) || captures.size() < most)
            return;
        const auto oldest = std::min_element(captures.begin(), captures.end(),
            [](const auto& a, const auto& b) { return a.second.touched < b.second.touched; });
        if (oldest->second.touched == frame)
            throw std::runtime_error("Too many live native GUI surfaces");
        captures.erase(oldest);
    }

    // Shows the latest finished art, while newer art may still be painted.
    void paint(uint64_t id, const WristState& art) {
        auto& capture = captures[id];
        capture.touched = frame;
        if (!capture.painting.busy() && capture.art != art)
            capture.painting.start(work, [art] { return Painting{art, paintWrist(art)}; });
        auto painted = capture.painting.take();
        if (!painted || capture.art == art)
            return;
        // Do not leave the worker idle for a frame when the player turned
        // the page again before it finished painting.
        if (painted->art != art)
            capture.painting.start(work, [art] { return Painting{art, paintWrist(art)}; });
        auto& image = capture.image;
        create(image, artWidth(painted->art), artHeight(painted->art), true);
        context->UpdateSubresource(
            image.texture.Get(), 0, nullptr, painted->pixels.data(), image.width * 4, 0);
        context->GenerateMips(image.source.Get());
        capture.art = std::move(painted->art);
    }

    void openOutput(ID3D11Texture2D* eyes) {
        if (output.color) {
            context->ClearDepthStencilView(output.depth.Get(), D3D11_CLEAR_DEPTH, 1, 0);
            return;
        }
        D3D11_TEXTURE2D_DESC desc{};
        eyes->GetDesc(&desc);
        if (desc.ArraySize != 2 || desc.SampleDesc.Count != 1)
            throw std::runtime_error("GUI composite requires two final eye layers");
        EyeOutput opened;
        opened.texture = eyes;
        opened.width = desc.Width;
        opened.height = desc.Height;
        check(
            device->CreateRenderTargetView(eyes, nullptr, &opened.color), "Final eye panel target");
        desc.Format = DXGI_FORMAT_D32_FLOAT;
        desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        desc.MiscFlags = 0;
        desc.CPUAccessFlags = 0;
        desc.Usage = D3D11_USAGE_DEFAULT;
        ComPtr<ID3D11Texture2D> depth;
        check(device->CreateTexture2D(&desc, nullptr, &depth), "Final eye panel depth");
        check(device->CreateDepthStencilView(depth.Get(), nullptr, &opened.depth),
            "Final eye panel DSV");
        output = std::move(opened);
        context->ClearDepthStencilView(output.depth.Get(), D3D11_CLEAR_DEPTH, 1, 0);
    }

    PanelConstants eyeConstants(const Mat4 (&eyeVP)[2], const UiArms* arms) const {
        PanelConstants constants{};
        for (unsigned i = 0; i < 2; ++i) {
            constants.eyeVP[i] = eyeVP[i];
            constants.back[i] = inverse(eyeVP[i]);
            constants.eye[i] = eyePosition(constants.back[i]);
        }
        constants.reach = {1.f / output.width, 1.f / output.height, arms ? 1.f : 0.f, 0};
        if (arms)
            setArms(constants, *arms);
        return constants;
    }

    static void describePanel(
        PanelConstants& constants, const UiDraw& panel, const Capture& capture, bool sceneDepth) {
        const auto& surface = panel.surface;
        const auto& pointer = panel.pointer;
        const auto& drop = surface.preview;
        const float w = float(uiWidth(surface)), h = float(uiHeight(surface));
        const float imageWidth = float(surface.widthPixels),
                    imageHeight = float(surface.heightPixels);
        const bool gear = surface.shape != Shape::Plane, book = surface.shape == Shape::Book;
        constants.panel = inverse(view(surface.pose));
        constants.cursor = {(float(pointer.x) - surface.cropX) / w,
            (float(pointer.y) - surface.cropY) / h, cursorStyle(surface, pointer),
            pointer.held ? 1.f : 0.f};
        constants.dimensions = {surface.widthMeters, surface.heightMeters, w, h};
        constants.crop = {surface.cropX / imageWidth, surface.cropY / imageHeight, w / imageWidth,
            h / imageHeight};
        constants.preview = {drop.left, drop.top, drop.right, drop.bottom};
        const auto& course = surface.course;
        if (surface.shape == Shape::Map && course.kind) {
            constants.course = {course.fromX, course.fromY, course.toX, course.toY};
            constants.compass.z = course.kind;
        }
        if (surface.shape == Shape::Bracer && capture.art && capture.art->pinMeters > 0) {
            constants.compass.x = surface.needle.right;
            constants.compass.y = -surface.needle.ahead;
        }
        if (book)
            constants.tabs = {float(pointer.tab), capture.art ? float(1 + capture.art->page) : 0};
        // The relief on the map is shaded in ink already.
        constants.reach.w = surface.shape == Shape::Map ? 1.f : 0.f;
        constants.mode = {drop.mode, 0, sceneDepth && gear ? 1.f : 0.f, 0};
        // Worn on the arm, it stays part of the scenery around it.
        if (surface.shape == Shape::Bracer)
            constants.reach.z = 0;
    }

    const GearBuffer& gearBuffer(const UiSurface& surface) {
        const auto& vertices = surface.mesh ? *surface.mesh : gearMesh(surface.shape);
        auto& buffer = gear[&vertices];
        buffer.drawn = frame;
        if (buffer.vertices || vertices.empty())
            return buffer;
        buffer.custom = surface.mesh;
        buffer.count = UINT(vertices.size());
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = sizeof(GearVertex) * buffer.count;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        const D3D11_SUBRESOURCE_DATA data{vertices.data(), 0, 0};
        check(device->CreateBuffer(&desc, &data, &buffer.vertices), "Gear mesh");
        return buffer;
    }

    void bindOutputs(Pass pass) {
        const bool color = pass == Pass::Color;
        context->OMSetRenderTargets(
            color ? 1 : 0, color ? output.color.GetAddressOf() : nullptr, output.depth.Get());
        context->OMSetDepthStencilState(
            color ? pipeline.matchDepth.Get() : pipeline.writeDepth.Get(), 0);
    }

    // The state which is the same for every panel. Follows bindOutputs, which
    // unbinds the eyes wherever the game still reads them.
    void bindPipeline(ID3D11ShaderResourceView* sceneDepth) {
        const D3D11_VIEWPORT viewport{0, 0, float(output.width), float(output.height), 0, 1};
        context->OMSetBlendState(pipeline.compositeBlend.Get(), nullptr, everySample);
        context->RSSetViewports(1, &viewport);
        context->RSSetState(pipeline.raster.Get());
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->GSSetShader(pipeline.bothEyes.Get(), nullptr, 0);
        context->HSSetShader(nullptr, nullptr, 0);
        context->DSSetShader(nullptr, nullptr, 0);
        const auto constants = pipeline.constants.GetAddressOf();
        context->VSSetConstantBuffers(0, 1, constants);
        context->GSSetConstantBuffers(0, 1, constants);
        context->PSSetConstantBuffers(0, 1, constants);
        context->PSSetSamplers(0, 1, pipeline.sampler.GetAddressOf());
        context->PSSetShaderResources(SceneSlot, 1, &sceneDepth);
    }

    void upload(const PanelConstants& constants) {
        context->UpdateSubresource(pipeline.constants.Get(), 0, nullptr, &constants, 0, 0);
    }

    // Where vertex-stage layer selection is supported, feed one instance
    // per eye directly to the rasterizer. Older devices expand in the GS.
    void drawBoth(UINT count, UINT first = 0) {
        if (pipeline.bothEyes)
            context->Draw(count, first);
        else
            context->DrawInstanced(count, 2, first, 0);
    }

    void drawPlane(const Capture& capture, const PanelConstants& constants, Pass pass) {
        upload(constants);
        context->IASetInputLayout(nullptr);
        context->VSSetShader(pipeline.planeVertex.Get(), nullptr, 0);
        context->PSSetShader(pass == Pass::Color ? pipeline.surface.Get() : nullptr, nullptr, 0);
        context->PSSetShaderResources(ImageSlot, 1, capture.image.source.GetAddressOf());
        drawBoth(6);
    }

    void fadeEdges(PanelConstants constants, VignetteDraw fade) {
        // Project a screen quad, retaining the actual inverse view projections
        // for the pixel shader. Neither native nor panel depth is modified.
        constants.panel = constants.eyeVP[0] = constants.eyeVP[1] = view({});
        constants.dimensions = {2, 2};
        constants.motion = {fade.forward.x, fade.forward.y, fade.forward.z, fade.opacity};
        upload(constants);
        context->OMSetRenderTargets(1, output.color.GetAddressOf(), nullptr);
        context->OMSetDepthStencilState(pipeline.noDepth.Get(), 0);
        context->IASetInputLayout(nullptr);
        context->VSSetShader(pipeline.planeVertex.Get(), nullptr, 0);
        context->PSSetShader(pipeline.vignette.Get(), nullptr, 0);
        drawBoth(6);
    }

    void drawGear(
        const UiSurface& surface, const Capture& capture, PanelConstants& constants, Pass pass) {
        const auto& buffer = gearBuffer(surface);
        if (!buffer.count)
            return;
        if (const auto* baked = pass == Pass::Color ? finishes.gear(surface.shape) : nullptr) {
            constants.mode.w = 1;
            ID3D11ShaderResourceView* views[] = {baked->colour.Get(), baked->surface.Get()};
            context->PSSetShaderResources(BakedSlot, 2, views);
        }
        upload(constants);
        const UINT stride = sizeof(GearVertex), offset = 0;
        context->IASetVertexBuffers(0, 1, buffer.vertices.GetAddressOf(), &stride, &offset);
        context->IASetInputLayout(pipeline.gearLayout.Get());
        context->VSSetShader(pipeline.gearVertex.Get(), nullptr, 0);
        auto* depth = constants.mode.z ? pipeline.visibility.Get() : nullptr;
        context->PSSetShader(pass == Pass::Color ? pipeline.surface.Get() : depth, nullptr, 0);
        context->PSSetShaderResources(ImageSlot, 1, capture.image.source.GetAddressOf());
        // The prepass and controller use the single unsplit mesh. Only colour
        // rendering needs a resource change between differently finished goods.
        if (pass == Pass::Color && surface.finishes)
            drawGoods(*surface.finishes, buffer.count, constants);
        else
            drawBoth(buffer.count);
    }

    // Draws the vertices in order, each span of them with its own texture.
    void drawGoods(const std::vector<ItemFinish>& spans, UINT count, PanelConstants& constants) {
        UINT drawn = 0;
        auto drawTo = [&](UINT end, ID3D11ShaderResourceView* texture) {
            if (drawn >= end)
                return;
            const float textured = texture ? 1.f : 0.f;
            if (constants.mode.y != textured) {
                constants.mode.y = textured;
                upload(constants);
            }
            context->PSSetShaderResources(ItemSlot, 1, &texture);
            drawBoth(end - drawn, drawn);
            drawn = end;
        };
        for (const auto& span : spans) {
            if (span.first < drawn || span.first > count || span.count > count - span.first)
                continue;
            if (const auto texture = finishes.item(span.diffuse, frame)) {
                drawTo(span.first, nullptr);
                drawTo(span.first + span.count, texture);
            }
        }
        drawTo(count, nullptr);
    }

    void drawBands(
        const UiSurface& plate, const Capture& capture, PanelConstants constants, Pass pass) {
        // The same immutable mesh wraps either support point. Native arm
        // depth hides the far sides, with no second input or UI surface.
        static const UiSurface strap = [] {
            UiSurface s;
            s.shape = Shape::Item;
            s.mesh = std::make_shared<const Mesh>(gear::buildBand());
            return s;
        }();
        for (const auto& band : plate.bands) {
            const auto d = band.size;
            if (!uiBandValid(band))
                continue;
            constants.panel = inverse(view(band.pose));
            for (unsigned row = 0; row < 3; ++row) {
                constants.panel.m[row][0] *= d.x;
                constants.panel.m[row][1] *= d.y;
                constants.panel.m[row][2] *= d.z;
            }
            constants.dimensions = {1, 1};
            drawGear(strap, capture, constants, pass);
        }
    }

    void drawPanel(const UiDraw& panel, const PanelConstants& eyes, bool sceneDepth, Pass pass) {
        const auto& capture = captures.at(panel.surface.captureId);
        PanelConstants constants = eyes;
        describePanel(constants, panel, capture, sceneDepth);
        if (panel.surface.shape == Shape::Bracer && sceneDepth)
            drawBands(panel.surface, capture, constants, pass);
        if (panel.surface.shape == Shape::Plane)
            drawPlane(capture, constants, pass);
        else
            drawGear(panel.surface, capture, constants, pass);
    }
};

UiRenderer::UiRenderer(ID3D11Device* device, std::launch work, bool allowInstancing)
    : impl_(std::make_unique<Impl>(device, work, allowInstancing)) {}

UiRenderer::~UiRenderer() = default;

void UiRenderer::beginFrame() {
    constexpr uint64_t idleFrames = 120;
    auto& p = *impl_;
    ++p.frame;
    p.selected = 0;
    for (auto i = p.captures.begin(); i != p.captures.end();)
        if (p.frame - i->second.touched > idleFrames)
            i = p.captures.erase(i);
        else
            ++i;
    // A bag repacked while it is open makes a new mesh each time.
    constexpr uint64_t idleMesh = 2;
    for (auto i = p.gear.begin(); i != p.gear.end();)
        if (i->second.custom && p.frame - i->second.drawn > idleMesh)
            i = p.gear.erase(i);
        else
            ++i;
}

void UiRenderer::reset() {
    auto& p = *impl_;
    p.output = {};
    p.captures.clear();
    p.gear.clear();
    p.selected = 0;
}

void UiRenderer::select(uint64_t id) {
    impl_->selected = id;
}

bool UiRenderer::ready() const {
    const auto& p = *impl_;
    return std::any_of(p.captures.begin(), p.captures.end(),
        [&](const auto& entry) { return p.live(entry.second); });
}

bool UiRenderer::ready(uint64_t id, const WristState* controls) const {
    return impl_->ready(id, controls);
}

void UiRenderer::draw(void (*invoke)(void*), void* argument) {
    auto& p = *impl_;
    const SavedOutputs saved(p.context.Get());
    p.limitCaptures();
    auto& capture = p.captures[p.selected];
    if (!saved.firstColor())
        throw std::runtime_error("MyGUI draw has no render target");
    ComPtr<ID3D11Resource> resource;
    saved.firstColor()->GetResource(&resource);
    ComPtr<ID3D11Texture2D> texture;
    check(resource.As(&texture), "GUI destination is not 2D");
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    p.create(capture.image, desc.Width, desc.Height, false);
    if (capture.touched != p.frame) {
        const float clear[4]{};
        p.context->ClearRenderTargetView(capture.image.target.Get(), clear);
    }
    p.context->OMSetRenderTargets(1, capture.image.target.GetAddressOf(), nullptr);
    p.context->OMSetBlendState(p.pipeline.captureBlend.Get(), nullptr, everySample);
    p.context->OMSetDepthStencilState(p.pipeline.noDepth.Get(), 0);
    invoke(argument);
    capture.touched = p.frame;
}

void UiRenderer::composite(ID3D11Texture2D* eyes, const Mat4 (&eyeVP)[2], const UiSurface& surface,
    const UiPointerResult& pointer) {
    composite(eyes, eyeVP, std::vector<UiDraw>{{surface, pointer}});
}

void UiRenderer::composite(ID3D11Texture2D* eyes, const Mat4 (&eyeVP)[2],
    const std::vector<UiDraw>& panels, ID3D11ShaderResourceView* sceneDepth, const UiArms* arms,
    VignetteDraw vignette) {
    auto& p = *impl_;
    for (const auto& panel : panels)
        if (panel.wrist && uiSurfaceValid(panel.surface))
            p.paint(panel.surface.captureId, *panel.wrist);
    std::vector<const UiDraw*> shown;
    for (const auto& panel : panels)
        if (uiSurfaceValid(panel.surface) && p.ready(panel.surface.captureId))
            shown.push_back(&panel);
    if (p.output.texture.Get() != eyes)
        p.output = {};
    const bool dim = vignette.opacity > 0 && vignette.opacity <= 1
        && std::abs(gearDot(vignette.forward, vignette.forward) - 1) < .004f;
    if (shown.empty() && !dim)
        return;
    const SavedPipeline saved(p.context.Get());
    p.openOutput(eyes);
    const auto constants = p.eyeConstants(eyeVP, arms);
    // UI owns a separate depth buffer. The nearest complete panel rectangle
    // wins at each eye pixel, matching geometric input even for intersecting
    // windows. Sparse panel pixels show the world, not a clickable window
    // hidden behind them. The world itself is still traversed only once.
    p.bindOutputs(Impl::Pass::Visibility);
    p.bindPipeline(sceneDepth);
    if (dim) {
        p.fadeEdges(constants, vignette);
        if (shown.empty())
            return;
        p.bindOutputs(Impl::Pass::Visibility);
    }
    for (const auto* panel : shown)
        p.drawPanel(*panel, constants, sceneDepth != nullptr, Impl::Pass::Visibility);
    p.bindOutputs(Impl::Pass::Color);
    // On exactly coplanar ties the first candidate wins, as in UiSpace::input.
    for (auto i = shown.rbegin(); i != shown.rend(); ++i)
        p.drawPanel(**i, constants, sceneDepth != nullptr, Impl::Pass::Color);
}
} // namespace okvr
