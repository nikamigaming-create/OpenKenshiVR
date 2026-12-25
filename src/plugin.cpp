// SPDX-License-Identifier: GPL-3.0-or-later
#include "eye_resolution.hpp"
#include "game_adapter.hpp"
#include "plugin_config.hpp"
#include "vr_session.hpp"
#include "okvr/d3d_hooks.hpp"
#include "okvr/gear_mesh.hpp"
#include "okvr/log.hpp"
#include <MinHook.h>
#include <windows.h>
#include <d3d11.h>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace okvr;
// Only opaque this-pointers and primitive arguments
// cross the OGRE boundary. No STL objects, SDK classes, allocators or CRT ownership.
using Update = void (*)(void*);
using GetPointer = void* (*)(void*);
using GetUInt = unsigned (*)(void*);
using Present = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Resize = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
HMODULE module{};

struct Ogre {
    Update updateManager{}, updateWorkspace{};
    GetPointer camera{}, target{};
    GetUInt width{}, height{};
};

// The hooked functions as they were.
struct Natives {
    Present present{};
    Resize resize{};
    Update updateManager{}, updateWorkspace{};
};

// What the adapter publishes each frame, and the storage it fills.
struct GameView {
    OkvrGameState state{};
    OkvrPackState pack{};
    OkvrSlateState slate{};
    OkvrTradeState trade{};
    OkvrRosterState roster{};
    OkvrAtlasState atlas{};

    void clear() {
        state = {};
        state.size = sizeof(state);
        state.pack = &pack;
        state.slate = &slate;
        state.trade = &trade;
        state.roster = &roster;
        state.atlas = &atlas;
    }
};

struct Plugin {
    Plugin(std::wstring home, const PluginConfig& config)
        : directory(std::move(home)),
          vr(graphics, config.stereo, config.unitsPerMeter, config.gripPitch, config.gearVolume) {}

    const std::wstring directory;
    Ogre ogre;
    Natives natives;
    std::vector<void*> hookedFunctions;
    GameGraphics graphics;
    GameAdapter game;
    GameView view;
    VrSession vr;
    uint64_t frame = 0, workspaces = 0;
    bool inFrame = false, presentFailureReported = false;
};

std::unique_ptr<Plugin> plugin;

void gameLog(const char* message) {
    log("Game: %s", message);
}

void gameUiDrawScope(uint64_t surface) {
    if (plugin)
        plugin->vr.uiDrawScope(surface);
}

void gameHaptic(uint32_t hand, float amplitude, float seconds) {
    if (plugin)
        plugin->vr.haptic(hand, amplitude, seconds);
}

void gameRenderScope(const OkvrRenderScope* scope) {
    if (plugin && scope && scope->size == sizeof(*scope) && scope->abi == OKVR_GAME_ABI)
        plugin->vr.renderScope(*scope);
}

void pollGame() {
    static const OkvrHostServices services{sizeof(OkvrHostServices), OKVR_GAME_ABI, gameLog,
        gameHaptic, gameRenderScope, gameUiDrawScope};
    plugin->game.poll(plugin->directory, services);
}

HRESULT removedReason() {
    const auto& device = plugin->graphics.device;
    return device ? device->GetDeviceRemovedReason() : S_OK;
}

void logException(const char* boundary) noexcept {
    try {
        log("D3D11 state at exception: boundary=%s removed-reason=0x%08X frame=%llu", boundary,
            unsigned(removedReason()), plugin->frame);
    } catch (...) {}
}

void logPresentFailure(HRESULT result) noexcept {
    try {
        log("D3D11 failure: boundary=Present result=0x%08X removed-reason=0x%08X frame=%llu",
            unsigned(result), unsigned(removedReason()), plugin->frame);
    } catch (...) {}
}

// Remembers the first swap chain that is large enough to be the game's window.
void captureGraphics(IDXGISwapChain* chain) {
    constexpr UINT smallestMainWindow = 64;
    auto& graphics = plugin->graphics;
    DXGI_SWAP_CHAIN_DESC desc{};
    if (graphics.swapchain || FAILED(chain->GetDesc(&desc))
        || desc.BufferDesc.Width <= smallestMainWindow
        || desc.BufferDesc.Height <= smallestMainWindow)
        return;
    if (FAILED(chain->GetDevice(IID_PPV_ARGS(&graphics.device))) || !graphics.device)
        return;
    graphics.swapchain = chain;
    graphics.device->GetImmediateContext(&graphics.context);
    log("Captured game swapchain: %ux%u", desc.BufferDesc.Width, desc.BufferDesc.Height);
}

HRESULT STDMETHODCALLTYPE presentHook(IDXGISwapChain* chain, UINT interval, UINT flags) {
    captureGraphics(chain);
    const HRESULT result = plugin->natives.present(chain, interval, flags);
    if (FAILED(result) && plugin->graphics.swapchain.Get() == chain
        && !plugin->presentFailureReported) {
        plugin->presentFailureReported = true;
        logPresentFailure(result);
    }
    return result;
}

HRESULT STDMETHODCALLTYPE resizeHook(
    IDXGISwapChain* chain, UINT count, UINT width, UINT height, DXGI_FORMAT format, UINT flags) {
    if (plugin->graphics.swapchain.Get() == chain)
        plugin->vr.reset();
    return plugin->natives.resize(chain, count, width, height, format, flags);
}

void logWorkspace(void* workspace) {
    const auto& ogre = plugin->ogre;
    void* target = ogre.target(workspace);
    log("Workspace=%p camera=%p target=%p size=%ux%u", workspace, ogre.camera(workspace), target,
        target ? ogre.width(target) : 0, target ? ogre.height(target) : 0);
}

void workspaceHook(void* workspace) {
    if (plugin->inFrame) {
        ++plugin->workspaces;
        if (plugin->frame == 1)
            logWorkspace(workspace);
    }

    struct Restore {
        bool& flag;
        const bool before;

        ~Restore() { flag = before; }
    };

    bool& isMain = plugin->vr.mainWorkspace();
    const Restore restore{isMain, isMain};
    const auto& game = plugin->view.state;
    isMain = game.ready
        && reinterpret_cast<uint64_t>(plugin->ogre.camera(workspace)) == game.renderCamera;
    plugin->natives.updateWorkspace(workspace);
}

void prepareFrame() {
    auto& p = *plugin;
    try {
        pollGame();
        if (!p.game.ready())
            return;
        p.vr.begin(p.frame, p.view.state);
        const auto input = p.vr.input(p.view.state);
        p.view.clear();
        p.game.beginFrame(input, p.view.state);
        p.vr.redirectDraws(p.view.state);
    } catch (const std::exception& e) {
        log("Game/XR frame preparation failed: %s", e.what());
        logException("frame preparation");
        p.game.endFrame();
        p.vr.disable();
    }
}

// Exactly one traversal; GPU hooks redirect supported draws into two layers.
void renderFrame(void* manager) {
    auto& p = *plugin;
    try {
        p.natives.updateManager(manager);
    } catch (...) {
        logException("native render traversal");
        p.inFrame = false;
        p.vr.reset();
        p.game.endFrame();
        throw;
    }
    p.inFrame = false;
    p.game.endFrame();
}

void submitFrame() {
    try {
        plugin->vr.finish(plugin->view.state);
    } catch (const std::exception& e) {
        log("Stereo submission failed: %s", e.what());
        logException("stereo submission");
        plugin->vr.disable();
    }
}

void managerHook(void* manager) {
    auto& p = *plugin;
    if (p.inFrame)
        return p.natives.updateManager(manager);
    ++p.frame;
    p.workspaces = 0;
    p.inFrame = true;
    prepareFrame();
    renderFrame(manager);
    submitFrame();
    if (p.frame == 1)
        log("Game adapter active: %llu workspaces; experimental stereo=%u", p.workspaces,
            unsigned(p.vr.enabled()));
}

template <class T>
void resolve(HMODULE ogre, const char* name, T& function) {
    function = reinterpret_cast<T>(GetProcAddress(ogre, name));
    if (!function)
        throw std::runtime_error(std::string("Missing OGRE interface: ") + name);
}

Ogre findOgre() {
    const HMODULE library = GetModuleHandleW(L"OgreMain_x64.dll");
    if (!library)
        throw std::runtime_error("OgreMain_x64.dll is not loaded");
    Ogre ogre;
    resolve(library, "?_update@CompositorManager2@Ogre@@QEAAXXZ", ogre.updateManager);
    resolve(library, "?_update@CompositorWorkspace@Ogre@@QEAAXXZ", ogre.updateWorkspace);
    resolve(
        library, "?getDefaultCamera@CompositorWorkspace@Ogre@@QEBAPEAVCamera@2@XZ", ogre.camera);
    resolve(library, "?getFinalTarget@CompositorWorkspace@Ogre@@QEBAPEAVRenderTarget@2@XZ",
        ogre.target);
    resolve(library, "?getWidth@RenderTarget@Ogre@@UEBAIXZ", ogre.width);
    resolve(library, "?getHeight@RenderTarget@Ogre@@UEBAIXZ", ogre.height);
    return ogre;
}

// A hidden window, only to create a device whose functions can be found.
class ProbeWindow {
public:
    static constexpr UINT side = 32;

    ProbeWindow() {
        WNDCLASSW description{};
        description.lpfnWndProc = DefWindowProcW;
        description.hInstance = module;
        description.lpszClassName = className;
        RegisterClassW(&description);
        window_ = CreateWindowW(
            className, L"", WS_OVERLAPPED, 0, 0, side, side, nullptr, nullptr, module, nullptr);
        if (!window_)
            throw std::runtime_error("Cannot create hidden D3D11 probe window");
    }

    ~ProbeWindow() {
        DestroyWindow(window_);
        UnregisterClassW(className, module);
    }

    ProbeWindow(const ProbeWindow&) = delete;
    ProbeWindow& operator=(const ProbeWindow&) = delete;

    HWND handle() const { return window_; }

private:
    static constexpr const wchar_t* className = L"OpenKenshiVRDeviceProbe";
    HWND window_{};
};

struct SwapchainFunctions {
    void *present, *resize;
};

// Hooks the device functions, and finds the two of the swap chain.
SwapchainFunctions hookDevice() {
    const ProbeWindow window;
    DXGI_SWAP_CHAIN_DESC desc{};
    desc.BufferDesc.Width = ProbeWindow::side;
    desc.BufferDesc.Height = ProbeWindow::side;
    desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 1;
    desc.OutputWindow = window.handle();
    desc.Windowed = TRUE;
    ComPtr<ID3D11Device> device;
    ComPtr<IDXGISwapChain> chain;
    if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr,
            0, D3D11_SDK_VERSION, &desc, &chain, &device, nullptr, nullptr)))
        throw std::runtime_error("Cannot inspect DXGI Present");
    installD3D11Hooks(device.Get());
    // The documented COM ABI of IDXGISwapChain.
    constexpr unsigned presentSlot = 8, resizeBuffersSlot = 13;
    void** functions = *reinterpret_cast<void***>(chain.Get());
    return {functions[presentSlot], functions[resizeBuffersSlot]};
}

template <class Function>
void hook(void* target, Function replacement, Function& original) {
    const auto status = MH_CreateHook(
        target, reinterpret_cast<void*>(replacement), reinterpret_cast<void**>(&original));
    if (status != MH_OK)
        throw std::runtime_error(std::string("Create hook: ") + MH_StatusToString(status));
    plugin->hookedFunctions.push_back(target);
}

void install() {
    auto& p = *plugin;
    p.ogre = findOgre();
    if (MH_Initialize() != MH_OK)
        throw std::runtime_error("Cannot initialize render hooks");
    const auto swapchain = hookDevice();
    hook<Present>(swapchain.present, presentHook, p.natives.present);
    hook<Resize>(swapchain.resize, resizeHook, p.natives.resize);
    hook<Update>(
        reinterpret_cast<void*>(p.ogre.updateWorkspace), workspaceHook, p.natives.updateWorkspace);
    hook<Update>(
        reinterpret_cast<void*>(p.ogre.updateManager), managerHook, p.natives.updateManager);
    for (void* function : p.hookedFunctions) {
        const auto status = MH_EnableHook(function);
        if (status != MH_OK)
            throw std::runtime_error(std::string("Enable hook: ") + MH_StatusToString(status));
    }
}

void removeHooks() {
    stopD3D11Hooks();
    for (void* function : plugin->hookedFunctions)
        MH_DisableHook(function);
    MH_Uninitialize();
}

std::string configPath() {
    char path[MAX_PATH];
    GetModuleFileNameA(module, path, MAX_PATH);
    const std::string library = path;
    return library.substr(0, library.find_last_of('.')) + ".ini";
}

std::wstring pluginDirectory() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(module, path, MAX_PATH);
    const std::wstring library = path;
    return library.substr(0, library.find_last_of(L"\\/"));
}

void loadGearModels() {
    std::string report;
    const unsigned models = loadGear(plugin->directory + L"\\OpenKenshiVR\\gear", report);
    log("VR gear models loaded=%u: %s", models, report.c_str());
}
} // namespace

extern "C" __declspec(dllexport) void dllStartPlugin() {
    if (plugin)
        return;
    const auto config = readConfig(configPath());
    plugin = std::make_unique<Plugin>(pluginDirectory(), config);
    loadGearModels();
    if (!config.enabled) {
        log("OpenKenshiVR observer disabled in configuration");
        return;
    }
    // The adapter applies it while the game renderer starts.
    if (config.stereo && config.cascadeShadows)
        SetEnvironmentVariableA("OKVR_CASCADE_SHADOWS", "1");
    try {
        install();
        if (config.stereo)
            chooseEyeResolution(config);
        pollGame();
        log("OpenKenshiVR x64 hooks installed; experimental stereo=%u", unsigned(config.stereo));
    } catch (const std::exception& e) {
        log("Plugin initialization failed: %s", e.what());
        plugin->game.stop();
        removeHooks();
    }
}

extern "C" __declspec(dllexport) void dllStopPlugin() {
    if (!plugin)
        return;
    plugin->game.stop();
    plugin->vr.reset();
    removeHooks();
    plugin.reset();
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        module = instance;
        DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}
