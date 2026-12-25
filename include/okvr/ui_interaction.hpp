// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gear_mesh.hpp"
#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

namespace okvr {
struct UiSurface {
    uint64_t id{1};
    uint64_t captureId{}, interactionGroup{};
    Pose pose; // Local XY plane, +Z faces the viewer; poses are in meters.
    float widthMeters{1.2f}, heightMeters{0.675f};
    unsigned widthPixels{1280}, heightPixels{720};
    unsigned cropX{}, cropY{}, cropWidth{}, cropHeight{};
    bool visible{true};
    Shape shape{Shape::Plane};
    std::shared_ptr<const Mesh> mesh;
    std::shared_ptr<const GearBounds> bounds;
    std::shared_ptr<const std::vector<ItemFinish>> finishes; // of its own mesh

    struct Preview {
        float left{}, top{}, right{}, bottom{}, mode{};
    } preview;

    unsigned contactHand{}; // 1 left, 2 right, 0 for distance pointing.
    bool turningFlap{};
};

inline unsigned uiWidth(const UiSurface& s) {
    return s.cropWidth ? s.cropWidth : s.widthPixels;
}

inline unsigned uiHeight(const UiSurface& s) {
    return s.cropHeight ? s.cropHeight : s.heightPixels;
}

inline bool uiPoseValid(Pose p) {
    const auto q = p.orientation;
    const float norm = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    return std::isfinite(p.position.x) && std::isfinite(p.position.y) && std::isfinite(p.position.z)
        && std::isfinite(norm) && std::abs(norm - 1) < .002f;
}

inline bool uiSurfaceValid(const UiSurface& s) {
    return s.visible && uiPoseValid(s.pose) && s.widthPixels > 0 && s.heightPixels > 0
        && s.widthPixels <= 32768 && s.heightPixels <= 32768 && s.cropX < s.widthPixels
        && s.cropY < s.heightPixels && uiWidth(s) <= s.widthPixels - s.cropX
        && uiHeight(s) <= s.heightPixels - s.cropY && std::isfinite(s.widthMeters)
        && std::isfinite(s.heightMeters) && s.widthMeters > 0 && s.heightMeters > 0;
}

// Distance along an aim ray, or -1 for a miss. The shell of a modelled object
// counts only when asked for.
float uiHit(const UiSurface& surface, Pose aim, bool includeShell = false);

struct UiPointerInput {
    Pose aim;
    bool active{}, focused{}, tracked{};
    uint32_t buttons{}; // Bit zero left, bit one right; physical action state.
    float scroll{}, seconds{};
    // A controller handoff uses that controller's preceding physical sample.
    // A fresh press then works immediately without replaying an old held action.
    uint32_t previousButtons{};
    bool handoff{};
};
enum class UiEventKind { Move, Down, Up, Scroll };

struct UiEvent {
    UiEventKind kind;
    int x{}, y{}, value{};
};

// The player's own arms, elbow to wrist to fingertips, and then whatever
// weapon is held, from end to end, in tracking space.
// Only they may cover an open book, slate or container: a shelf the reader
// happens to stand in must not cut the page in half.
struct UiArms {
    struct Arm {
        Vec3 elbow, wrist, tip;
        bool valid{};
    } arm[3];
};

struct UiPointerResult {
    std::vector<UiEvent> events;
    bool hover{}, captured{};
    int x{}, y{};
    uint32_t held{};
    unsigned tab{};
};

// Turns one hand's ray and buttons into pointer events on a surface.
class UiPointer {
public:
    UiPointerResult update(const UiSurface& surface, const UiPointerInput& input);

private:
    struct Contact {
        bool onSurfacePlane{}, inside{};
        float u{}, v{};
        unsigned tab{};
    };

    static Contact contact(const UiSurface& surface, Pose aim);
    void emit(UiPointerResult& out, UiEventKind kind, int value = 0) const;
    void emitButtons(UiPointerResult& out, UiEventKind kind, uint32_t buttons) const;
    int scrollTicks(const UiPointerInput& input);

    uint64_t surface_{};
    uint32_t previous_{}, held_{};
    int x_{}, y_{};
    float scrollRemainder_{};
    bool enabled_{};
};
} // namespace okvr
