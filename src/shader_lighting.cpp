// SPDX-License-Identifier: GPL-3.0-or-later
#include "shader_lighting.hpp"
#include "okvr/shader_stereo.hpp"
#include <algorithm>
#include <cstring>
#include <map>
#include <optional>
#include <regex>
#include <stdexcept>

namespace okvr {
using namespace dxbc;

namespace {
template <size_t N>
bool isOneOf(const char* const (&names)[N], const char* name) {
    return std::any_of(
        names, names + N, [name](const char* known) { return !std::strcmp(known, name); });
}

// Whether an instruction reads or writes one register component, like r3.x.
bool touches(const std::string& instruction, const std::string& component) {
    static const std::regex use(R"((r\d+)\.([xyzw]+))");
    const auto reg = component.substr(0, component.size() - 2);
    for (std::sregex_iterator it(instruction.begin(), instruction.end(), use), end; it != end; ++it)
        if ((*it)[1].str() == reg && (*it)[2].str().find(component.back()) != std::string::npos)
            return true;
    return false;
}

// Turns "discard if depth - 1e-5 < 0" at this position into "discard if 0 >=
// depth".
bool relaxThreshold(std::vector<std::string>& code, size_t at) {
    static const std::regex threshold(
        R"(^add (r\d+\.[xyzw]), (r\d+\.[xyzw]), l\(0xb727c5ac\)$)", std::regex::icase);
    static const std::regex zero(R"(^l\((0|0x0+|0\.0+)\)$)", std::regex::icase);
    std::smatch match;
    if (!std::regex_match(code[at], match, threshold))
        return false;
    const auto dest = match[1].str(), depth = match[2].str();
    size_t test = at + 1;
    // Some native variants schedule their depth-to-distance multiply between
    // subtraction and comparison. Accept it only when it neither reads nor
    // writes the changed temporary component.
    if (startsWith(code[test], "mul ")) {
        if (touches(code[test], dest))
            return false;
        ++test;
    }
    if (test + 1 >= code.size() || !startsWith(code[test], "lt ")
        || code[test + 1] != "discard_nz " + dest)
        return false;
    const auto compare = operands(code[test].substr(3));
    if (compare.size() != 3 || compare[0] != dest || compare[1] != dest
        || !std::regex_match(compare[2], zero))
        return false;
    code[at] = "mov " + dest + ", " + depth;
    code[test] = "ge " + dest + ", l(0), " + dest;
    return true;
}

// The rows of the constant buffer which turn a view ray into world space.
struct CameraBasis {
    std::string buffer;
    unsigned firstRow{};

    std::string row(unsigned index, const char* swizzle) const {
        return buffer + "[" + std::to_string(firstRow + index) + "]." + swizzle;
    }
};

// Fog keeps its rotation in three separate variables, which must be adjacent.
void requireFogColumns(ID3D11ShaderReflection* shader, const D3D11_SHADER_VARIABLE_DESC& first,
    const D3D11_SHADER_BUFFER_DESC& buffer) {
    for (unsigned i = 1; i < 3; ++i) {
        auto column = shader->GetVariableByName(("mat" + std::to_string(i)).c_str());
        D3D11_SHADER_VARIABLE_DESC part{};
        D3D11_SHADER_BUFFER_DESC owner{};
        if (FAILED(column->GetDesc(&part)) || FAILED(column->GetBuffer()->GetDesc(&owner))
            || part.Size != 16 || part.StartOffset != first.StartOffset + 16 * i
            || std::strcmp(owner.Name, buffer.Name) != 0)
            throw std::runtime_error("Atmosphere camera basis is unavailable");
    }
}

CameraBasis findCameraBasis(ID3D11ShaderReflection* shader, DeferredPass pass) {
    const bool fog = pass == DeferredPass::AtmosphereFog;
    auto variable = shader->GetVariableByName(fog ? "mat0" : "inverseView");
    D3D11_SHADER_VARIABLE_DESC matrix{};
    if (!fog && FAILED(variable->GetDesc(&matrix)))
        variable = shader->GetVariableByName("viewMatrix");
    if (FAILED(variable->GetDesc(&matrix)) || matrix.Size != (fog ? 16u : 64u)
        || matrix.StartOffset % 16)
        throw std::runtime_error("Lighting camera-relative matrix is unavailable");
    D3D11_SHADER_BUFFER_DESC buffer{};
    variable->GetBuffer()->GetDesc(&buffer);
    if (fog)
        requireFogColumns(shader, matrix, buffer);
    D3D11_SHADER_INPUT_BIND_DESC binding{};
    if (FAILED(shader->GetResourceBindingDescByName(buffer.Name, &binding)))
        throw std::runtime_error("Lighting matrix buffer is unavailable");
    return {"cb" + std::to_string(binding.BindPoint), matrix.StartOffset / 16};
}

unsigned findDepthSlot(ID3D11ShaderReflection* shader) {
    constexpr unsigned none = 32;
    unsigned slot = none;
    const unsigned resources = describe(shader).BoundResources;
    for (unsigned i = 0; i < resources; ++i) {
        D3D11_SHADER_INPUT_BIND_DESC resource{};
        shader->GetResourceBindingDesc(i, &resource);
        if (resource.Type == D3D_SIT_TEXTURE && isOneOf({"gBuf2", "$gBuf2"}, resource.Name))
            slot = resource.BindPoint;
    }
    if (slot >= none)
        throw std::runtime_error("Lighting radial depth texture is unavailable");
    return slot;
}

struct DepthRead {
    size_t at;
    std::string coordinates;
};

std::optional<DepthRead> findDepthRead(const std::vector<std::string>& code, unsigned slot) {
    const std::string texture = "t" + std::to_string(slot) + ".";
    std::optional<DepthRead> found;
    for (size_t i = 0; i < code.size(); ++i) {
        if (!startsWith(code[i], "sample "))
            continue;
        const auto args = operands(code[i].substr(7));
        if (args.size() != 4 || !startsWith(args[2], texture.c_str()))
            continue;
        if (found)
            throw std::runtime_error("Ambiguous lighting depth read");
        found = DepthRead{i, args[1]};
    }
    return found;
}

// The instruction which scales a view ray by the distance read from depth.
struct ScaledRay {
    std::string result; // register, written as .xyz
    std::string ray;
    std::string distance;
};

std::optional<ScaledRay> readScaledRay(const std::string& instruction) {
    static const std::regex scalar(R"(^r\d+\.([xyzw])\1\1\1$)");
    if (!startsWith(instruction, "mul "))
        return {};
    const auto args = operands(instruction.substr(4));
    if (args.size() != 3)
        return {};
    const auto dot = args[0].find('.');
    if (dot == std::string::npos || args[0].substr(dot) != ".xyz")
        return {};
    const auto reg = args[0].substr(0, dot);
    auto isRay = [&](const std::string& value) {
        const auto prefix = reg + ".";
        if (!startsWith(value, prefix.c_str()) || value.size() != prefix.size() + 4)
            return false;
        const auto lanes = value.substr(prefix.size(), 3);
        return lanes[0] != lanes[1] && lanes[0] != lanes[2] && lanes[1] != lanes[2];
    };
    if (isRay(args[1]) && std::regex_match(args[2], scalar))
        return ScaledRay{reg, args[1], args[2]};
    if (isRay(args[2]) && std::regex_match(args[1], scalar))
        return ScaledRay{reg, args[2], args[1]};
    return {};
}

// Fog stores its inverse-view rotation as three float4 columns. Matches the
// native normalize(ray)*radialDistance producer, leaving that rotation and
// all atmosphere/ground-plane equations intact.
bool isFogPosition(const std::vector<std::string>& code, size_t at, const ScaledRay& scaled,
    const CameraBasis& basis) {
    if (at < 3 || at + 3 >= code.size())
        return false;
    const auto rayWrite = "mul " + scaled.ray.substr(0, scaled.ray.size() - 1) + ",";
    if (!startsWith(code[at - 3], "dp3 ") || !startsWith(code[at - 2], "rsq ")
        || !startsWith(code[at - 1], rayWrite.c_str()) || !startsWith(code[at + 1], "mul "))
        return false;
    const auto first = operands(code[at + 1].substr(4));
    if (first.size() != 3)
        return false;
    const auto& reg = scaled.result;
    const bool xFirst = first[1] == reg + ".xxxx" && first[2] == basis.row(0, "xyzx");
    const bool yFirst = first[1] == reg + ".yyyy" && first[2] == basis.row(1, "xyzx");
    if (!xFirst && !yFirst)
        return false;
    const auto temp = first[0].substr(0, first[0].find('.'));
    return first[0] == temp + ".xyz"
        && code[at + 2]
        == "mad " + reg + ".xyw, " + reg + (xFirst ? ".yyyy, " : ".xxxx, ")
            + basis.row(xFirst ? 1 : 0, "xyxz") + ", " + temp + ".xyxz"
        && code[at + 3]
        == "mad " + reg + ".xyz, " + reg + ".zzzz, " + basis.row(2, "xyzx") + ", " + reg + ".xywx";
}

// Whether three dot products, in any order, transform one vector by the basis.
bool isBasisTransform(const std::vector<std::string>& code, size_t at, const CameraBasis& basis,
    std::string& vector) {
    std::string target;
    unsigned rows = 0;
    for (unsigned i = 0; i < 3; ++i) {
        if (!startsWith(code[at + i], "dp4 "))
            return false;
        const auto args = operands(code[at + i].substr(4));
        if (args.size() != 3 || (i && args[1] != vector))
            return false;
        if (!i) {
            vector = args[1];
            target = args[0].substr(0, args[0].find('.')) + ".";
        }
        for (unsigned row = 0; row < 3; ++row)
            if (args[2] == basis.row(row, "xyzw") && args[0] == target + "xyz"[row])
                rows |= 1u << row;
    }
    return rows == 7;
}

bool isLightingPosition(const std::vector<std::string>& code, size_t at, const ScaledRay& scaled,
    const CameraBasis& basis) {
    std::string vector;
    if (at + 4 >= code.size() || !isBasisTransform(code, at + 2, basis, vector))
        return false;
    return vector.substr(0, vector.find('.')) == scaled.result
        && startsWith(code[at + 1], ("mov " + scaled.result + ".w, l(").c_str());
}

struct PositionWrite {
    size_t at;
    ScaledRay scaled;
};

std::optional<PositionWrite> findPosition(
    const std::vector<std::string>& code, const CameraBasis& basis, DeferredPass pass) {
    const bool fog = pass == DeferredPass::AtmosphereFog;
    std::optional<PositionWrite> found;
    for (size_t i = 0; i < code.size(); ++i) {
        const auto scaled = readScaledRay(code[i]);
        if (!scaled
            || !(fog ? isFogPosition(code, i, *scaled, basis)
                     : isLightingPosition(code, i, *scaled, basis)))
            continue;
        if (found)
            throw std::runtime_error(fog ? "Ambiguous atmosphere position reconstruction"
                                         : "Ambiguous lighting position reconstruction");
        found = PositionWrite{i, *scaled};
    }
    return found;
}

// In cb13, after the layer mask in row 0: clip to center for each eye in rows
// 1 and 5, center to clip in rows 9 and 13, and eye origins in rows 17 and 18.
constexpr char intersectEyeRay[] = R"(
mov $uv.w, $distance
mad $ndc.xy, $uv.xyxx, l(2.000000,-2.000000,0,0), l(-1.000000,1.000000,0,0)
mov $ndc.zw, l(0,0,0,1.000000)
movc $row.xyzw, $eye, cb13[5].xyzw, cb13[1].xyzw
dp4 $point.x, $ndc.xyzw, $row.xyzw
movc $row.xyzw, $eye, cb13[6].xyzw, cb13[2].xyzw
dp4 $point.y, $ndc.xyzw, $row.xyzw
movc $row.xyzw, $eye, cb13[7].xyzw, cb13[3].xyzw
dp4 $point.z, $ndc.xyzw, $row.xyzw
movc $row.xyzw, $eye, cb13[8].xyzw, cb13[4].xyzw
dp4 $point.w, $ndc.xyzw, $row.xyzw
div $point.xyz, $point.xyzx, $point.wwww
movc $origin.xyz, $eye, cb13[18].xyzx, cb13[17].xyzx
add $direction.xyz, $point.xyzx, -$origin.xyzx
dp3 $work.x, $direction.xyzx, $direction.xyzx
rsq $work.x, $work.x
mul $direction.xyz, $direction.xyzx, $work.xxxx
dp3 $work.x, $origin.xyzx, $direction.xyzx
dp3 $work.y, $origin.xyzx, $origin.xyzx
mul $work.z, $uv.w, $uv.w
mad $work.y, $work.x, $work.x, -$work.y
add $work.y, $work.y, $work.z
max $work.y, $work.y, l(0)
sqrt $work.y, $work.y
add $work.x, -$work.x, $work.y
max $work.x, $work.x, l(0)
mad $point.xyz, $direction.xyzx, $work.xxxx, $origin.xyzx
lt $work.z, l(0), $uv.w
movc $point.xyz, $work.zzzz, $point.xyzx, l(0,0,0,0)
mov $point.w, l(1.000000)
mov $destination.xyz, $point.xyzx
)";

constexpr char writeEyeDepth[] = R"(
movc $row.xyzw, $eye, cb13[15].xyzw, cb13[11].xyzw
dp4 $work.x, $point.xyzw, $row.xyzw
movc $row.xyzw, $eye, cb13[16].xyzw, cb13[12].xyzw
dp4 $work.y, $point.xyzw, $row.xyzw
div oDepth, $work.x, $work.y
)";

// Replaces each $name.
std::string expand(const std::string& text, const std::map<std::string, std::string>& names) {
    static const std::regex name(R"(\$(\w+))");
    std::string out;
    auto rest = text.begin();
    for (std::sregex_iterator it(text.begin(), text.end(), name), end; it != end; ++it) {
        out.append(rest, (*it)[0].first);
        out += names.at((*it)[1].str());
        rest = (*it)[0].second;
    }
    return out.append(rest, text.end());
}
} // namespace

bool isDeferredLightingProgram(const char* name) {
    return isOneOf(
        {"Deferred_MainLight_RTW", "Deferred_MainLight_CSM", "Deferred_MainLight_NoShadow",
            "Deferred_MainLight_HLSL", "Deferred_MainLight_CSM_HLSL",
            "Deferred_MainLight_HLSL_NoShadow", "Deferred_Light_FP", "Deferred_Spotlight_FP"},
        name);
}

bool isAtmosphereFogProgram(const char* name) {
    return isOneOf({"Deferred_AtmosphereFog", "Deferred_AtmosphereFog_HLSL"}, name);
}

void lightNearSurfaces(std::vector<std::string>& code) {
    unsigned changed = 0;
    for (size_t i = 0; i + 2 < code.size(); ++i)
        changed += relaxThreshold(code, i);
    if (changed != 1)
        throw std::runtime_error(
            "Deferred lighting depth rejection does not match the supported contract");
}

void reconstructRadialDepth(std::vector<std::string>& code, ID3D11ShaderReflection* shader,
    DeferredPass pass, unsigned firstTemp, const std::string& eye) {
    const auto basis = findCameraBasis(shader, pass);
    const auto depth = findDepthRead(code, findDepthSlot(shader));
    const auto position = findPosition(code, basis, pass);
    if (!depth || !position || depth->at >= position->at)
        throw std::runtime_error("Unsupported lighting radial reconstruction");
    std::map<std::string, std::string> names{{"eye", eye}, {"coordinates", depth->coordinates},
        {"distance", position->scaled.distance}, {"destination", position->scaled.result}};
    unsigned temp = firstTemp;
    for (const char* name : {"uv", "point", "direction", "origin", "work", "row", "ndc"})
        names[name] = "r" + std::to_string(temp++);
    std::vector<std::string> rewritten;
    bool depthWritten = false;
    for (size_t i = 0; i < code.size(); ++i) {
        if (i == depth->at)
            appendLines(rewritten, expand("mov $uv.xy, $coordinates", names));
        if (i == position->at)
            appendLines(rewritten, expand(intersectEyeRay, names));
        else if (startsWith(code[i], "div oDepth,")) {
            if (i <= position->at || depthWritten)
                throw std::runtime_error("Unsupported lighting output depth order");
            depthWritten = true;
            appendLines(rewritten, expand(writeEyeDepth, names));
        } else if (code[i].find("oDepth") != std::string::npos)
            throw std::runtime_error("Unsupported lighting output depth instruction");
        else
            appendLines(rewritten, code[i]);
    }
    code.swap(rewritten);
}
} // namespace okvr
