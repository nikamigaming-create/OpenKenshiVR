// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/map_board.hpp"
#include "okvr/ui_body.hpp"

namespace okvr {
Bearing bearingTo(Waypoint pin, Pose worldHead, float unitsPerMeter) {
    if (!uiPoseValid(worldHead) || !(unitsPerMeter > 0) || !std::isfinite(unitsPerMeter))
        return {};
    const float x = pin.x - worldHead.position.x, z = pin.z - worldHead.position.z;
    const float length = std::hypot(x, z), meters = length / unitsPerMeter;
    if (!std::isfinite(meters) || meters > 1.e8f)
        return {};
    // At the pin the horizontal bearing is unstable, especially during a lean.
    if (meters < 5)
        return {0, {}};
    const auto local = rotate(conjugate(levelHead(worldHead).orientation), {x, 0, z});
    const int step = meters < 100 ? 1 : meters < 1000 ? 10 : 100;
    return {int(std::round(meters / step)) * step, {local.x / length, -local.z / length}};
}

// Only the player's personal marker snaps to a discovered settlement. Native
// movement orders always use the precise point that the player indicated.
Waypoint MapBoard::destination(SheetPoint at) const {
    const MapView& view = land_->view;
    Waypoint spot{view.worldX(at), view.worldZ(at)};
    float nearest = 24;
    for (const auto& town : *land_->towns) {
        if (town.detail > view.step)
            continue;
        const auto onMap = view.place(town.x, town.z);
        const float distance = apart(onMap, at);
        if (distance < nearest && landBox.contains(int(onMap.x), int(onMap.y))) {
            nearest = distance;
            spot = {town.x, town.z};
        }
    }
    return spot;
}

// The line follows the live pointing hand. It does not require repainting
// the map, and its endpoint is the same one used on release.
UiSurface::Course MapBoard::course() const {
    if (!land_)
        return {};
    const auto& view = land_->view;
    const auto& owner = marches_[ownPiece];
    const auto here = view.place(owner.x, owner.z);
    if (held.intent == MapIntent::Walk || held.intent == MapIntent::Follow) {
        const auto from = held.squad < ownPiece && marches_[held.squad].present
            ? pieces_[held.squad].place : here;
        const bool follow = held.intent == MapIntent::Follow;
        const auto to = follow ? here : held.over;
        return {from.x, from.y, to.x, to.y, follow ? 3.f : 2.f};
    }
    if ((!pin && held.intent != MapIntent::Mark) || !owner.present)
        return {};
    const auto spot = held.intent == MapIntent::Mark ? destination(held.over) : *pin;
    const auto to = view.place(spot.x, spot.z);
    return {here.x, here.y, to.x, to.y, 1};
}
} // namespace okvr
