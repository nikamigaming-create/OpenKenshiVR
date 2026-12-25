// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/ui_interaction.hpp"

namespace okvr {
namespace {
constexpr float reachMeters = 10;

struct Ray {
    Vec3 origin, direction;
};

Ray localRay(const UiSurface& surface, Pose aim) {
    const Quat rotation = conjugate(surface.pose.orientation);
    return {rotate(rotation, aim.position - surface.pose.position),
        rotate(rotation, rotate(aim.orientation, {0, 0, -1}))};
}

// Where a ray from the front meets the surface's plane, in reach or not at all.
bool meetPlane(const Ray& ray, float& distance, Vec3& point) {
    if (!(ray.origin.z > 0 && ray.direction.z < -.00001f))
        return false;
    distance = -ray.origin.z / ray.direction.z;
    point = ray.origin + ray.direction * distance;
    return distance <= reachMeters && std::isfinite(point.x) && std::isfinite(point.y);
}

float meetGear(const UiSurface& s, const Ray& ray, float& u, float& v, bool shell, unsigned* tab) {
    return gearRay(s.shape, ray.origin, ray.direction, s.widthMeters, s.heightMeters, u, v, shell,
        tab, s.mesh.get(), s.bounds.get());
}

int pixel(float fraction, unsigned size) {
    return std::min(int(size) - 1, int(std::clamp(fraction, 0.f, 1.f) * size));
}
} // namespace

float uiHit(const UiSurface& surface, Pose aim, bool includeShell) {
    if (!uiSurfaceValid(surface) || !uiPoseValid(aim))
        return -1;
    const Ray ray = localRay(surface, aim);
    if (surface.shape != Shape::Plane) {
        float u, v;
        return meetGear(surface, ray, u, v, includeShell, nullptr);
    }
    float distance;
    Vec3 point;
    const bool inside = meetPlane(ray, distance, point)
        && std::abs(point.x) <= surface.widthMeters * .5f
        && std::abs(point.y) <= surface.heightMeters * .5f;
    return inside ? distance : -1;
}

UiPointer::Contact UiPointer::contact(const UiSurface& surface, Pose aim) {
    Contact c;
    const Ray ray = localRay(surface, aim);
    if (surface.shape != Shape::Plane) {
        c.inside = c.onSurfacePlane = meetGear(surface, ray, c.u, c.v, false, &c.tab) > 0;
        return c;
    }
    float distance;
    Vec3 point;
    if (!meetPlane(ray, distance, point))
        return c;
    c.u = point.x / surface.widthMeters + .5f;
    c.v = .5f - point.y / surface.heightMeters;
    c.onSurfacePlane = true;
    c.inside = c.u >= 0 && c.u <= 1 && c.v >= 0 && c.v <= 1;
    return c;
}

void UiPointer::emit(UiPointerResult& out, UiEventKind kind, int value) const {
    out.events.push_back({kind, x_, y_, value});
}

void UiPointer::emitButtons(UiPointerResult& out, UiEventKind kind, uint32_t buttons) const {
    for (unsigned button = 0; button < 2; ++button)
        if (buttons & (1u << button))
            emit(out, kind, button);
}

// Whole wheel steps for the time the stick was held over, carrying the rest.
int UiPointer::scrollTicks(const UiPointerInput& input) {
    constexpr float deadZone = .25f, ticksPerSecond = 6;
    const float magnitude = std::abs(input.scroll);
    if (!std::isfinite(input.scroll) || !std::isfinite(input.seconds) || magnitude <= deadZone) {
        scrollRemainder_ = 0;
        return 0;
    }
    const float amount =
        std::copysign(std::min(1.f, (magnitude - deadZone) / (1 - deadZone)), input.scroll);
    scrollRemainder_ += amount * ticksPerSecond * std::clamp(input.seconds, 0.f, .1f);
    const int ticks = int(scrollRemainder_);
    scrollRemainder_ -= ticks;
    return ticks;
}

UiPointerResult UiPointer::update(const UiSurface& surface, const UiPointerInput& input) {
    UiPointerResult out;
    const uint32_t buttons = input.buttons & 3;
    const bool enabled = input.active && input.focused && input.tracked && uiSurfaceValid(surface)
        && uiPoseValid(input.aim);
    const uint64_t group = surface.interactionGroup ? surface.interactionGroup : surface.id;
    const bool handoff = input.handoff && group == surface_;
    // Never replay a held trigger on activation, focus recovery, or a new panel.
    if (!enabled || !enabled_ || group != surface_ || handoff) {
        emitButtons(out, UiEventKind::Up, held_);
        held_ = 0;
        previous_ = handoff && enabled ? input.previousButtons & 3 : buttons;
        scrollRemainder_ = 0;
    }
    if (enabled) {
        const Contact at = contact(surface, input.aim);
        out.hover = at.inside;
        out.tab = at.tab;
        if (at.inside || (at.onSurfacePlane && held_)) {
            x_ = int(surface.cropX) + pixel(at.u, uiWidth(surface));
            y_ = int(surface.cropY) + pixel(at.v, uiHeight(surface));
            // A move precedes a press at the current ray hit, including when
            // focus returns and the coordinate did not change.
            emit(out, UiEventKind::Move);
        }
        emitButtons(out, UiEventKind::Up, held_ & ~buttons);
        held_ &= buttons;
        if (at.inside) {
            const uint32_t pressed = buttons & ~previous_;
            held_ |= pressed;
            emitButtons(out, UiEventKind::Down, pressed);
        }
        if (at.inside && !held_) {
            if (const int ticks = scrollTicks(input))
                emit(out, UiEventKind::Scroll, ticks * 120);
        } else
            scrollRemainder_ = 0;
    }
    enabled_ = enabled;
    surface_ = group;
    previous_ = buttons;
    out.captured = held_ != 0;
    out.held = held_;
    out.x = x_;
    out.y = y_;
    return out;
}
} // namespace okvr
