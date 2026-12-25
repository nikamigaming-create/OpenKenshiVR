// SPDX-License-Identifier: GPL-3.0-or-later
#include "render_scopes.hpp"
#include <algorithm>
#include <cstring>
#include <iterator>

namespace okvr {
namespace {
template <size_t N>
bool isOneOf(const char* const (&names)[N], const char* name) {
    return std::any_of(
        names, names + N, [name](const char* known) { return !std::strcmp(known, name); });
}

bool isInterface(const char* vertexProgram) {
    return vertexProgram && std::strstr(vertexProgram, "MyGUI");
}

bool isMainLight(const OkvrRenderScope& scope) {
    return isOneOf({"Deferred_VP", "Deferred_VP_HLSL"}, scope.vertexProgram)
        && isOneOf(
            {"Deferred_MainLight_RTW", "Deferred_MainLight_CSM", "Deferred_MainLight_NoShadow"},
            scope.pixelProgram);
}

bool isLocalLight(const OkvrRenderScope& scope) {
    return isOneOf({"Deferred_Light_VP"}, scope.vertexProgram)
        && isOneOf({"Deferred_Light_FP", "Deferred_Spotlight_FP"}, scope.pixelProgram);
}
} // namespace

StereoPass RenderScopes::classify(const OkvrRenderScope& scope) const {
    // Kenshi issues its main light and local light volumes directly between
    // compositor scopes. Their observed material programs consume the stereo
    // geometry buffers even though no workspace/scene scope is active here.
    if (scope.kind == OKVR_RENDER_OBJECT && scope.vertexProgram && scope.pixelProgram) {
        if (isMainLight(scope))
            return StereoPass::Screen;
        if (isLocalLight(scope))
            return StereoPass::World;
    }
    if (!mainWorkspace)
        return StereoPass::Shared;
    if (isInterface(scope.vertexProgram))
        return StereoPass::Ui;
    switch (scope.kind) {
    case OKVR_RENDER_WORLD:
        return StereoPass::World;
    case OKVR_RENDER_SCREEN:
        return StereoPass::Screen;
    case OKVR_RENDER_OBJECT:
        return scope.identityView && current() != StereoPass::Shared ? StereoPass::Screen
                                                                     : current();
    default:
        return StereoPass::Shared;
    }
}

StereoPass RenderScopes::enter(const OkvrRenderScope& scope) {
    const auto pass = classify(scope);
    passes_.push_back(pass);
    return pass;
}

StereoPass RenderScopes::leave() {
    if (!passes_.empty())
        passes_.pop_back();
    return current();
}

StereoPass RenderScopes::bound(const OkvrRenderScope& scope) const {
    // MyGUI can also render after all compositor workspaces have ended.
    const bool interfaceProgram =
        scope.vertexProgram && !std::strcmp(scope.vertexProgram, "MyGUI_VP");
    return interfaceProgram ? StereoPass::Ui : current();
}
} // namespace okvr
