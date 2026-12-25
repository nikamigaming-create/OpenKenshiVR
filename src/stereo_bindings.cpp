// SPDX-License-Identifier: GPL-3.0-or-later
#include "stereo_bindings.hpp"
#include <stdexcept>

namespace okvr {
using Microsoft::WRL::ComPtr;

namespace {
// The constant buffer slot which generated shaders read.
constexpr UINT stereoSlot = 13;

template <class T>
bool release(T*& object) {
    if (!object)
        return false;
    object->Release();
    object = nullptr;
    return true;
}

template <class T, size_t N>
bool release(std::array<T*, N>& objects) {
    bool any = false;
    for (auto& object : objects)
        any |= release(object);
    return any;
}

template <class T>
T* original(T* current, T* stereo, T* native) {
    return current == stereo ? native : current;
}

template <class T, size_t N>
std::array<T*, N> original(const std::array<T*, N>& current, const std::array<T*, N>& stereo,
    const std::array<T*, N>& native) {
    std::array<T*, N> result;
    for (size_t i = 0; i < N; ++i)
        result[i] = original(current[i], stereo[i], native[i]);
    return result;
}

Bindings original(const Bindings& current, const Bindings& stereo, const Bindings& native) {
    return {original(current.colors, stereo.colors, native.colors),
        original(current.depth, stereo.depth, native.depth),
        original(current.resources, stereo.resources, native.resources),
        original(current.geometry, stereo.geometry, native.geometry),
        original(current.pixel, stereo.pixel, native.pixel),
        original(current.geometryConstants, stereo.geometryConstants, native.geometryConstants),
        original(current.pixelConstants, stereo.pixelConstants, native.pixelConstants)};
}

void requireNoShaderClasses(ID3D11DeviceContext* context) {
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    UINT vertexInstances = 0, pixelInstances = 0;
    context->VSGetShader(&vertex, nullptr, &vertexInstances);
    context->PSGetShader(&pixel, nullptr, &pixelInstances);
    if (vertexInstances || pixelInstances)
        throw std::runtime_error("Shader class instances need a stereo adapter");
}

void requireNoTessellation(ID3D11DeviceContext* context) {
    ComPtr<ID3D11HullShader> hull;
    ComPtr<ID3D11DomainShader> domain;
    context->HSGetShader(&hull, nullptr, nullptr);
    context->DSGetShader(&domain, nullptr, nullptr);
    if (hull || domain)
        throw std::runtime_error("Tessellation requires an explicit stereo adapter");
}

void requireTriangles(ID3D11DeviceContext* context) {
    D3D11_PRIMITIVE_TOPOLOGY topology;
    context->IAGetPrimitiveTopology(&topology);
    if (topology != D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST
        && topology != D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP)
        throw std::runtime_error("Stereo conversion currently requires triangle topology");
}

// UAV and stream-output writes cannot be duplicated implicitly.
void requireNoSideEffects(ID3D11DeviceContext* context) {
    std::array<ID3D11UnorderedAccessView*, D3D11_PS_CS_UAV_REGISTER_COUNT> writes{};
    context->OMGetRenderTargetsAndUnorderedAccessViews(
        0, nullptr, nullptr, 0, UINT(writes.size()), writes.data());
    if (release(writes))
        throw std::runtime_error("Pixel UAV writes require a stereo side-effect contract");
    std::array<ID3D11Buffer*, D3D11_SO_BUFFER_SLOT_COUNT> streams{};
    context->SOGetTargets(UINT(streams.size()), streams.data());
    if (release(streams))
        throw std::runtime_error("Stream-output draws require a separate stereo adapter");
}
} // namespace

StereoBindings::~StereoBindings() {
    releaseCurrent();
}

void StereoBindings::releaseCurrent() {
    release(current_.colors);
    release(current_.depth);
    release(current_.resources);
    release(current_.geometry);
    release(current_.pixel);
    release(current_.geometryConstants);
    release(current_.pixelConstants);
}

void StereoBindings::readCurrent() {
    releaseCurrent();
    context_->PSGetShader(&current_.pixel, nullptr, nullptr);
    context_->GSGetShader(&current_.geometry, nullptr, nullptr);
    context_->GSGetConstantBuffers(stereoSlot, 1, &current_.geometryConstants);
    context_->PSGetConstantBuffers(stereoSlot, 1, &current_.pixelConstants);
    context_->OMGetRenderTargets(Bindings::colorCount, current_.colors.data(), &current_.depth);
    context_->PSGetShaderResources(0, Bindings::resourceCount, current_.resources.data());
}

const Bindings& StereoBindings::read() {
    context_->VSGetShader(vertex_.ReleaseAndGetAddressOf(), nullptr, nullptr);
    readCurrent();
    native_ = original(current_, stereo_, native_);
    if (native_.geometry)
        throw std::runtime_error("An existing geometry stage requires a stereo adapter");
    requireNoShaderClasses(context_);
    requireNoTessellation(context_);
    requireTriangles(context_);
    requireNoSideEffects(context_);
    return native_;
}

// Outputs come first: a texture which was drawn to can then be read.
void StereoBindings::bind(const Bindings& wanted) {
    if (wanted.colors != current_.colors || wanted.depth != current_.depth)
        context_->OMSetRenderTargets(Bindings::colorCount, wanted.colors.data(), wanted.depth);
    for (unsigned first = 0; first < Bindings::resourceCount; ++first) {
        unsigned end = first;
        while (end < Bindings::resourceCount && wanted.resources[end] != current_.resources[end])
            ++end;
        if (end == first)
            continue;
        context_->PSSetShaderResources(first, end - first, &wanted.resources[first]);
        first = end;
    }
    if (wanted.geometry != current_.geometry)
        context_->GSSetShader(wanted.geometry, nullptr, 0);
    if (wanted.pixel != current_.pixel)
        context_->PSSetShader(wanted.pixel, nullptr, 0);
    if (wanted.geometryConstants != current_.geometryConstants)
        context_->GSSetConstantBuffers(stereoSlot, 1, &wanted.geometryConstants);
    if (wanted.pixelConstants != current_.pixelConstants)
        context_->PSSetConstantBuffers(stereoSlot, 1, &wanted.pixelConstants);
}

void StereoBindings::replace(const Bindings& stereo) {
    geometryConstants_ = native_.geometryConstants;
    pixelConstants_ = native_.pixelConstants;
    bind(stereo);
    stereo_ = stereo;
    replaced_ = true;
}

void StereoBindings::restore() noexcept {
    if (replaced_) {
        readCurrent();
        bind(original(current_, stereo_, native_));
    }
    releaseCurrent();
    vertex_.Reset();
    native_ = {};
    stereo_ = {};
    geometryConstants_.Reset();
    pixelConstants_.Reset();
    replaced_ = false;
}
} // namespace okvr
