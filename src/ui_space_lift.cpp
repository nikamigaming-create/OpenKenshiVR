// SPDX-License-Identifier: GPL-3.0-or-later
// Carrying one item from its bay to another, or across to the other container.
#include "okvr/ui_space.hpp"

namespace okvr {
namespace {
// How long goods are held over the page key before the flap turns.
constexpr float turnDelay = .45f;
constexpr PackRect turnBar{363, 1021, 276, 9};

// Preview frames drawn into a container by the shader.
enum Mark { MarkHere = 1, MarkAccepted = 2, MarkRefused = 3 };

void mark(UiSurface& s, PackRect r, Mark mode) {
    s.preview = {float(r.x), float(r.y), float(r.x + r.w), float(r.y + r.h), float(mode)};
}
} // namespace

void UiSpace::beginLift(const Panel& p, const OkvrHandInput& hand, Pose ray) {
    if (lift_.id || !hand.tracked || !hand.aimTracked)
        return;
    const auto& layout = *p.layout;
    const int index = layout.itemAt(pointer.x, pointer.y);
    if (index < 0 || !layout.state.items[index].compatible)
        return;
    const auto& s = p.surface;
    const Pose grip = uiPose(hand.grip);
    const float hit = uiHit(s, ray);
    if (!uiPoseValid(grip) || hit < 0)
        return;
    const auto& item = layout.state.items[index];
    const auto& bay = *layout.at(pointer.x, pointer.y);
    const float pitch = float(bay.pitch);
    const bool flap = bay.bounds.x < packSpine;
    int u = pointer.x, v = pointer.y;
    packProjection(s.pose, s.widthMeters, ray, flap, u, v);

    lift_ = {};
    lift_.id = s.id;
    lift_.revision = layout.state.revision;
    lift_.index = unsigned(index);
    lift_.hand = pointerHand;
    lift_.sourcePage = layout.page;
    lift_.direct = touched_ == s.id;
    lift_.cell = pitch * s.widthMeters / packWidth;
    lift_.holdX = (pointer.x - bay.bounds.x) / pitch - item.x;
    lift_.holdY = (pointer.y - bay.bounds.y) / pitch - item.y;
    lift_.grabX = std::clamp((u - bay.bounds.x) / pitch - item.x, 0.f, float(item.width));
    lift_.grabY = std::clamp((v - bay.bounds.y) / pitch - item.y, 0.f, float(item.height));
    lift_.contact = relativePose(s.pose, compose(ray, {{0, 0, -hit}, {}}), s.widthMeters).position;
    const Quat face = flap ? multiply(s.pose.orientation, yaw(flapAngle)) : s.pose.orientation;
    lift_.relative = multiply(conjugate(grip.orientation), face);
    feel(lift_.hand, Feel::Lift);
}

void UiSpace::updateLift(OkvrFrameInput& input, const Aim& aim, float seconds) {
    if (!lift_.id)
        return;
    const Panel* const p = liftSource(input);
    if (!p) {
        lift_ = {};
        return;
    }
    input.uiInteractionActive = 1;
    lift_.drop = {};
    lift_.over = 0;
    const uint64_t aimed = aim.hit ? aim.panel : 0;
    if (carryAcross(*p, aimed, input))
        return;
    const bool overSource = pointer.hover && aimed == lift_.id;
    if (overSource && dwellOnFlap(*p, seconds))
        return;
    lift_.turnTime = 0;
    lift_.turned = false;
    if (overSource)
        aimDrop(*p, aim.ray);
    if (pointer.held & UseButton)
        return;
    // A tracking cancellation can also generate Up. Require a neutral
    // physical trigger as well as a live unobstructed destination.
    const PackDrop& drop = lift_.drop;
    if (!triggerPulled(input.hands[lift_.hand]) && okvr_pack::allowed(drop.fit)) {
        input.gearHand = lift_.hand;
        input.packMove = {lift_.revision, p->layout->state.items[lift_.index].key, lift_.index,
            unsigned(drop.section), drop.x, drop.y};
        feel(lift_.hand, Feel::Drop);
    }
    lift_ = {};
}

// The container the item came from, while the gesture still stands.
const UiSpace::Panel* UiSpace::liftSource(const OkvrFrameInput& input) const {
    const auto found = panels.find(lift_.id);
    if (!signals_.enabled || found == panels.end() || target != lift_.id
        || unsigned(pointerHand) != lift_.hand)
        return nullptr;
    const Panel& p = found->second;
    if (!p.surface.visible || !p.physical() || !p.layout
        || p.layout->state.revision != lift_.revision)
        return nullptr;
    const auto& hand = input.hands[lift_.hand];
    const bool followed = hand.tracked && hand.aimTracked && uiPoseValid(uiPose(hand.aim))
        && uiPoseValid(uiPose(hand.grip));
    const bool triggerUsable = hand.trigger >= 0 && hand.trigger <= 1;
    return followed && triggerUsable && !hand.primary ? &p : nullptr;
}

// Over the other container the goods change hands. Kenshi finds the place,
// takes the price and decides whether anybody objects.
bool UiSpace::carryAcross(const Panel& from, uint64_t aimed, OkvrFrameInput& input) {
    const auto other = panels.find(aimed);
    if (other == panels.end() || aimed == lift_.id || !other->second.physical()
        || !other->second.layout || !other->second.surface.visible
        || other->second.kind == from.kind)
        return false;
    lift_.over = aimed;
    lift_.turnTime = 0;
    lift_.turned = false;
    if (pointer.held & UseButton)
        return true;
    if (!triggerPulled(input.hands[lift_.hand])) {
        input.gearHand = lift_.hand;
        input.tradeMode = from.is(OKVR_SURFACE_TRADE) ? OKVR_TRADE_TAKE : OKVR_TRADE_GIVE;
        input.tradeMove = {
            lift_.revision, from.layout->state.items[lift_.index].key, lift_.index, 0, 0, 0};
        feel(lift_.hand, Feel::Drop);
    }
    lift_ = {};
    return true;
}

// An equipped item needn't make a detour through a full inventory. Turn the
// flap once per dwell and keep the source in native storage until the user
// releases on a valid cell on either side.
bool UiSpace::dwellOnFlap(const Panel& p, float seconds) {
    if (!(pointer.held & UseButton) || packHit(pointer.x, pointer.y, p.layout.get()) != Next)
        return false;
    if (lift_.turned || !std::isfinite(seconds))
        return true;
    lift_.turnTime += std::clamp(seconds, 0.f, .05f);
    if (lift_.turnTime >= turnDelay) {
        lift_.turned = true;
        pageOf(p) = (p.layout->page + 1) % p.layout->pages;
        feel(lift_.hand, Feel::Page);
    }
    return true;
}

void UiSpace::aimDrop(const Panel& p, Pose ray) {
    const auto& s = p.surface;
    const auto& layout = *p.layout;
    PackDrop& drop = lift_.drop;
    int u = 0, v = 0;
    if (packProjection(s.pose, s.widthMeters, ray, pointer.x < packSpine, u, v))
        drop = layout.placement(lift_.index, u, v, lift_.grabX, lift_.grabY);
    // Removing a thick pile exposes fabric behind it. At an oblique angle the
    // very same ray can now hit another cell. Keep the pickup registered to
    // the original 3D contact for half a cell.
    const Vec3 contact = compose(s.pose, {lift_.contact, {}}, s.widthMeters).position;
    const Vec3 toContact = contact - ray.position, direction = rotate(ray.orientation, {0, 0, -1});
    const float along = gearDot(toContact, direction);
    const Vec3 miss = toContact - direction * along;
    if (lift_.sourcePage == layout.page && along > 0) {
        const auto& item = layout.state.items[lift_.index];
        for (const auto& bay : layout.bays) {
            const float radius = .49f * bay.pitch * s.widthMeters / packWidth;
            if (bay.section == item.section && gearDot(miss, miss) < radius * radius)
                drop = {int(item.section), item.x, item.y,
                    bay.rect(item.x, item.y, item.width, item.height), okvr_pack::Unchanged};
        }
    }
    // Their goods can be put back, not sorted.
    if (p.is(OKVR_SURFACE_TRADE) && drop.section >= 0)
        drop.fit = okvr_pack::Unchanged;
}

void UiSpace::renderContainer(Panel& p, const OkvrGameState& game, const OkvrFrameInput& input) {
    auto& s = p.surface;
    const auto& layout = *p.layout;
    WristState& art = p.art;
    s.preview = {};
    s.contactHand = touched_ == s.id ? 1 + pointerHand : 0;
    s.turningFlap = false;
    art.lining = p.model;
    if (!s.visible)
        return;
    // An item just let go of stays where it was until the bag shows it again.
    if (p.model->loose && loose.mesh == p.model->loose)
        loose.visible = true;
    if (p.is(OKVR_SURFACE_TRADE) && lift_.id && lift_.id != s.id)
        art.lot = offeredLot();
    if (lift_.id && lift_.over == s.id) {
        art.receiving = true;
        if (!layout.bays.empty())
            mark(s, layout.bays.front().bounds, MarkAccepted);
        return;
    }
    if (lift_.id == s.id) {
        renderLifted(p, game, input);
        return;
    }
    if (target != s.id || !pointer.hover)
        return;
    art.hover = packHit(pointer.x, pointer.y, &layout);
    art.item = layout.itemAt(pointer.x, pointer.y);
    if (art.item >= 0) {
        const auto& item = layout.state.items[art.item];
        const auto& bay = *layout.at(pointer.x, pointer.y);
        mark(s, bay.rect(item.x, item.y, item.width, item.height),
            item.compatible ? MarkHere : MarkRefused);
    }
}

// What the other side sees of the item held up to it.
Lot UiSpace::offeredLot() const {
    const auto from = panels.find(lift_.id);
    if (from == panels.end() || !from->second.layout
        || lift_.index >= from->second.layout->state.itemCount)
        return {};
    const auto& item = from->second.layout->state.items[lift_.index];
    Lot lot{item.name, item.width, item.height, item.quantity};
    if (trade_ && trade_->paid && trade_->offerRevision == lift_.revision
        && lift_.index < trade_->offer.size())
        lot.price = trade_->offer[lift_.index];
    return lot;
}

// A ray selects the destination. The picked point itself stays in the solved
// palm even if the ray crosses a rim or leaves the bag.
void UiSpace::renderLifted(Panel& p, const OkvrGameState& game, const OkvrFrameInput& input) {
    auto& s = p.surface;
    const auto& layout = *p.layout;
    const PackDrop& drop = lift_.drop;
    p.art.item = int(lift_.index);
    p.art.fit = lift_.over ? okvr_pack::Fits : drop.section < 0 ? okvr_pack::InHand : drop.fit;
    Pose grip;
    if (!uiWristRenderGrip(game, input, lift_.hand, grip)) {
        lift_ = {};
        return;
    }
    if (lift_.turnTime > 0 && !lift_.turned) {
        p.art.hover = Next;
        s.turningFlap = true;
        PackRect bar = turnBar;
        bar.w = int(bar.w * lift_.turnTime / turnDelay);
        mark(s, bar, MarkHere);
    } else if (drop.section >= 0) {
        mark(s, drop.rect,
            okvr_pack::allowed(drop.fit)           ? MarkAccepted
                : drop.fit == okvr_pack::Unchanged ? MarkHere
                                                   : MarkRefused);
    }
    const auto& shown = *p.model;
    const bool inHand = shown.loose && shown.layout->lifted == int(lift_.index)
        && shown.layout->state.revision == lift_.revision;
    if (!inHand)
        return;
    // The preview may change cell pitch, the hand-held object cannot.
    const auto& item = layout.state.items[lift_.index];
    const float cell = lift_.cell;
    Pose pose = compose(grip, {graspPoint(lift_.hand), lift_.relative});
    pose.position = pose.position
        + rotate(pose.orientation,
            {(item.width * .5f - lift_.holdX) * cell, (lift_.holdY - item.height * .5f) * cell,
                -.38f * cell});
    loose = {};
    loose.id = OKVR_ITEM_ID;
    loose.captureId = s.captureId;
    loose.shape = Shape::Item;
    loose.pose = pose;
    loose.mesh = shown.loose;
    loose.finishes = {p.model, &shown.looseFinishes};
    loose.widthMeters = cell * item.width;
    loose.heightMeters = cell * item.height;
    loose.widthPixels = packWidth;
    loose.heightPixels = packHeight;
}
} // namespace okvr
