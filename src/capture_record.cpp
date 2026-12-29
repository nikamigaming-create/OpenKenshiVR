// SPDX-License-Identifier: GPL-3.0-or-later
#include "capture_record.hpp"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <iterator>
#include <locale>
#include <sstream>

namespace okvr {
namespace {
constexpr unsigned hands = 2, eyes = 2;

bool finite(float value) {
    return std::isfinite(value);
}

template <size_t N>
bool finite(const float (&values)[N]) {
    return std::all_of(values, values + N, [](float v) { return std::isfinite(v); });
}

bool finite(const OkvrPose& pose) {
    return finite(pose.position) && finite(pose.orientation);
}

bool finiteHand(const OkvrFrameInput& input, const OkvrGameState& game, unsigned hand) {
    const auto& sample = input.hands[hand];
    return finite(sample.grip) && finite(sample.aim) && finite(sample.trigger)
        && finite(sample.squeeze) && finite(game.handTarget[hand]) && finite(game.elbowActual[hand])
        && finite(game.handActual[hand]) && finite(game.handControllerWrist[hand])
        && finite(game.handReachClamp[hand]) && finite(game.handSolveError[hand]);
}

bool finiteFrame(const OkvrFrameInput& input, const OkvrGameState& game) {
    for (unsigned hand = 0; hand < hands; ++hand)
        if (!finiteHand(input, game, hand))
            return false;
    for (unsigned eye = 0; eye < eyes; ++eye)
        if (!finite(input.eyePose[eye]) || !finite(input.eyeProjection[eye]))
            return false;
    return finite(input.head) && finite(game.trackingOrigin) && finite(game.absoluteTrackingOrigin)
        && finite(game.heldWeaponWorld) && finite(game.worldScale);
}

bool validSurface(const UiSurface& surface) {
    for (const auto& b : surface.bands)
        if ((b.size.x || b.size.y || b.size.z) && !uiBandValid(b))
            return false;
    const auto& r = surface.preview;
    const auto& c = surface.course;
    return uiSurfaceValid(surface) && finite(r.left) && finite(r.top) && finite(r.right)
        && finite(r.bottom) && finite(r.mode) && surface.contactHand <= 2
        && finite(surface.needle.right) && finite(surface.needle.ahead) && finite(c.fromX)
        && finite(c.fromY) && finite(c.toX) && finite(c.toY) && finite(c.kind);
}

const char* truth(bool value) {
    return value ? "true" : "false";
}

// Writes the items of an array, separated by commas.
template <class Write>
void writeList(std::ostream& out, unsigned count, Write write) {
    out << '[';
    for (unsigned i = 0; i < count; ++i) {
        if (i)
            out << ',';
        write(i);
    }
    out << ']';
}

void writePose(std::ostream& out, const OkvrPose& p) {
    out << "{\"position\":[" << p.position[0] << ',' << p.position[1] << ',' << p.position[2]
        << "],\"orientation_xyzw\":[" << p.orientation[0] << ',' << p.orientation[1] << ','
        << p.orientation[2] << ',' << p.orientation[3] << "]}";
}

void writePose(std::ostream& out, const char* name, const OkvrPose& pose) {
    out << ",\"" << name << "\":";
    writePose(out, pose);
}

void writeText(std::ostream& out, const char* value, size_t capacity) {
    out << '"';
    for (auto p = reinterpret_cast<const unsigned char*>(value); capacity && *p; ++p, --capacity) {
        if (*p == '"' || *p == '\\')
            out << '\\' << char(*p);
        else if (*p < 32) {
            char escaped[7];
            snprintf(escaped, sizeof(escaped), "\\u%04x", unsigned(*p));
            out << escaped;
        } else
            out << char(*p);
    }
    out << '"';
}

void writeKey(std::ostream& out, const char* name, const OkvrObjectKey& key) {
    out << ",\"" << name << "\":[" << key.type << ',' << key.container << ',' << key.containerSerial
        << ',' << key.index << ',' << key.serial << ']';
}

void writeFrame(std::ostream& out, const CapturedFrame& c) {
    out << "\"schema\":2,\"abi\":" << OKVR_GAME_ABI << ",\"pid\":" << GetCurrentProcessId()
        << ",\"frame\":" << c.frame << ",\"submitted\":" << c.submitted
        << ",\"source_input_frame\":" << c.input.frameId
        << ",\"source_game_frame\":" << c.game.frameId
        << ",\"capture_tick_ms\":" << GetTickCount64()
        << ",\"predicted_display_time\":" << c.input.predictedTime
        << ",\"predicted_time_clock\":\"OpenXR XrTime nanoseconds\",\"width\":" << c.width
        << ",\"height\":" << c.height << ",\"in_game\":" << truth(c.game.inGame)
        << ",\"loading\":" << truth(c.game.loading) << ",\"paused\":" << truth(c.game.gamePaused)
        << ",\"focused\":" << truth(c.input.focused) << ",\"snap_degrees\":" << c.input.snapDegrees
        << ",\"vignette_opacity\":" << c.vignette;
}

void writeCharacter(std::ostream& out, const OkvrGameState& game) {
    const char* modes[] = {"tracked", "stock", "camera", "palette", "arms"};
    out << ",\"hands\":" << game.handsReady << ",\"weapon\":" << truth(game.heldWeaponReady)
        << ",\"weapon_present\":" << truth(game.weaponPresent) << ",\"weapon_name\":";
    writeText(out, game.weaponName, sizeof(game.weaponName));
    writeKey(out, "character_key", game.characterKey);
    writeKey(out, "weapon_key", game.weaponKey);
    out << ",\"rig_mode\":\"" << (game.rigMode < std::size(modes) ? modes[game.rigMode] : "unknown")
        << '"';
}

void writeHand(std::ostream& out, const CapturedFrame& c, unsigned hand) {
    const auto& sample = c.input.hands[hand];
    const auto& game = c.game;
    out << "{\"grip_tracked\":" << truth(sample.tracked)
        << ",\"aim_tracked\":" << truth(sample.aimTracked);
    writePose(out, "grip_xr_local", sample.grip);
    writePose(out, "aim_xr_local", sample.aim);
    writePose(out, "controller_wrist_reference_xr_local", game.handControllerWrist[hand]);
    writePose(out, "solver_target_xr_local", game.handTarget[hand]);
    writePose(out, "native_wrist_xr_local", game.handActual[hand]);
    writePose(out, "elbow_xr_local", game.elbowActual[hand]);
    out << ",\"reach_clamp_m\":" << game.handReachClamp[hand]
        << ",\"solve_error_m\":" << game.handSolveError[hand] << ",\"trigger\":" << sample.trigger
        << ",\"squeeze\":" << sample.squeeze << ",\"primary\":" << sample.primary
        << ",\"secondary\":" << sample.secondary << '}';
}

void writeEye(std::ostream& out, const OkvrFrameInput& input, unsigned eye) {
    const auto& projection = input.eyeProjection[eye];
    out << "{\"pose_xr_local\":";
    writePose(out, input.eyePose[eye]);
    out << ",\"projection_row_major\":";
    writeList(out, unsigned(std::size(projection)), [&](unsigned i) { out << projection[i]; });
    out << '}';
}

void writeTracking(std::ostream& out, const OkvrGameState& game) {
    out << ",\"tracking_origin_valid\":" << truth(game.trackingOriginValid)
        << ",\"units_per_meter\":" << game.worldScale;
    writePose(out, "tracking_origin_scene_relative", game.trackingOrigin);
    writePose(out, "tracking_origin_absolute", game.absoluteTrackingOrigin);
    writePose(out, "held_weapon_absolute", game.heldWeaponWorld);
}

void writeInventory(std::ostream& out, const OkvrPackState& pack) {
    out << ",\"inventory\":{\"revision\":" << pack.revision << ",\"sections\":";
    writeList(out, pack.sectionCount, [&](unsigned i) {
        const auto& s = pack.sections[i];
        out << "{\"section\":";
        writeText(out, s.name, sizeof(s.name));
        out << ",\"cells\":[" << s.width << ',' << s.height << "],\"bag\":" << s.bag << '}';
    });
    out << ",\"items\":";
    writeList(out, pack.itemCount, [&](unsigned i) {
        const auto& it = pack.items[i];
        out << "{\"id\":" << it.key.index << ",\"serial\":" << it.key.serial
            << ",\"section\":" << it.section << ",\"rect\":[" << it.x << ',' << it.y << ','
            << it.width << ',' << it.height << "],\"quantity\":" << it.quantity << '}';
    });
    out << '}';
}

void writeLocalPose(std::ostream& out, const Pose& p) {
    out << "{\"position\":[" << p.position.x << ',' << p.position.y << ',' << p.position.z
        << "],\"orientation_xyzw\":[" << p.orientation.x << ',' << p.orientation.y << ','
        << p.orientation.z << ',' << p.orientation.w << "]}";
}

void writeSurface(std::ostream& out, const UiSurface& surface, bool depth) {
    const auto& r = surface.preview;
    out << "{\"id\":" << surface.id << ",\"shape\":" << unsigned(surface.shape)
        << ",\"capture_id\":" << surface.captureId
        << ",\"interaction_group\":" << surface.interactionGroup << ",\"pose_xr_local\":";
    writeLocalPose(out, surface.pose);
    out << ",\"size_meters\":[" << surface.widthMeters << ',' << surface.heightMeters
        << "],\"pixel_extent\":[" << surface.widthPixels << ',' << surface.heightPixels
        << "],\"crop_pixels\":[" << surface.cropX << ',' << surface.cropY << ',' << uiWidth(surface)
        << ',' << uiHeight(surface) << ']';
    if (surface.mesh)
        out << ",\"mesh_vertices\":" << surface.mesh->size();
    if (depth && surface.shape == Shape::Bracer && uiBandValid(surface.bands[0])
        && uiBandValid(surface.bands[1])) {
        out << ",\"bands\":";
        writeList(out, 2, [&](unsigned i) {
            const auto& band = surface.bands[i];
            out << "{\"pose_xr_local\":";
            writeLocalPose(out, band.pose);
            out << ",\"size_meters\":[" << band.size.x << ',' << band.size.y << ',' << band.size.z
                << "]}";
        });
    }
    if (surface.needle.right || surface.needle.ahead)
        out << ",\"compass_right_ahead\":[" << surface.needle.right << ',' << surface.needle.ahead
            << ']';
    const auto& c = surface.course;
    if (c.kind)
        out << ",\"map_course\":[" << c.fromX << ',' << c.fromY << ',' << c.toX << ',' << c.toY
            << ',' << c.kind << ']';
    if (surface.contactHand)
        out << ",\"pack_contact_hand\":" << surface.contactHand;
    if (surface.turningFlap)
        out << ",\"turning_flap\":true";
    else if (r.mode)
        out << ",\"footprint\":[" << r.left << ',' << r.top << ',' << r.right << ',' << r.bottom
            << ',' << r.mode << ']';
    out << '}';
}

void writeInterface(std::ostream& out, const CapturedFrame& c) {
    out << ",\"gear_scene_depth\":" << truth(c.gearDepth)
        << ",\"ui_surface_count\":" << c.game.uiSurfaceCount
        << ",\"ui_target_id\":" << c.input.uiTargetId
        << ",\"ui_interaction\":" << truth(c.input.uiInteractionActive)
        << ",\"ui_rendered_surfaces\":";
    writeList(
        out, c.surfaceCount, [&](unsigned i) { writeSurface(out, c.surfaces[i], c.gearDepth); });
}

void writeImages(std::ostream& out, uint64_t frame) {
    const auto stem =
        "pid-" + std::to_string(GetCurrentProcessId()) + "-frame-" + std::to_string(frame);
    out << ",\"left\":\"" << stem << "-left.bmp\",\"right\":\"" << stem << "-right.bmp\"";
}
} // namespace

const char* captureProblem(const CapturedFrame& c) {
    const auto& input = c.input;
    const auto& game = c.game;
    if (input.frameId != c.frame || game.frameId != c.frame || input.abi != OKVR_GAME_ABI
        || game.abi != OKVR_GAME_ABI || input.size != sizeof(input) || game.size != sizeof(game))
        return "Eye capture rejected an unmatched input/game/image frame";
    if (!finiteFrame(input, game) || !(c.vignette >= 0 && c.vignette <= 1))
        return "Eye capture rejected non-finite pose or metadata values";
    // The bridge counts windows. The final eyes also contain individual
    // markers, flags, settlements and the item in the player's hand.
    constexpr unsigned extras = 2 * (OKVR_SQUADS + 1) + 4;
    const auto end = game.uiSurfaces + std::min(game.uiSurfaceCount, OKVR_MAX_UI_SURFACES);
    const bool table =
        std::any_of(game.uiSurfaces, end, [](const auto& s) { return s.kind == OKVR_SURFACE_MAP; });
    const unsigned limit = OKVR_MAX_UI_SURFACES + (table ? extras : 0);
    if (c.surfaceCount > limit || (c.surfaceCount && !c.surfaces))
        return "Eye capture rejected invalid rendered UI surface array";
    if (c.surfaceCount && !std::all_of(c.surfaces, c.surfaces + c.surfaceCount, validSurface))
        return "Eye capture rejected invalid rendered UI surface metadata";
    return nullptr;
}

std::string captureJson(const CapturedFrame& c) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(9) << '{';
    writeFrame(out, c);
    writeCharacter(out, c.game);
    writePose(out, "head_xr_local", c.input.head);
    out << ",\"hand_samples\":";
    writeList(out, hands, [&](unsigned hand) { writeHand(out, c, hand); });
    out << ",\"eyes\":";
    writeList(out, eyes, [&](unsigned eye) { writeEye(out, c.input, eye); });
    writeTracking(out, c.game);
    const auto* pack = c.game.pack;
    if (pack && pack->sectionCount && pack->sectionCount <= OKVR_PACK_SECTIONS
        && pack->itemCount <= OKVR_PACK_ITEMS)
        writeInventory(out, *pack);
    writeInterface(out, c);
    writeImages(out, c.frame);
    out << "}\n";
    return out.str();
}
} // namespace okvr
