// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/shader_stereo.hpp"
#include "shader_lighting.hpp"
#include "shader_listing.hpp"
#include <algorithm>
#include <cstring>
#include <regex>
#include <sstream>
#include <stdexcept>

namespace okvr {
using namespace dxbc;

namespace {
constexpr unsigned registerCount = 32, textureSlots = 32;

std::regex wholeWord(const std::string& word) {
    return std::regex("\\b" + word + "\\b");
}

std::string inputRegister(unsigned index) {
    return "v" + std::to_string(index);
}

// The pixel input which carries the eye index, and whatever the original
// shader keeps in that register.
struct EyeInput {
    enum Occupant { None, Unused, FrontFace };

    StereoEyeBinding binding;
    Occupant occupant = None;
    unsigned freeRegister{};

    std::string component() const { return std::string(1, "xyzw"[binding.component]); }

    std::string operand() const { return inputRegister(binding.registerIndex) + "." + component(); }
};

EyeInput inspectInputs(ID3D11ShaderReflection* shader, StereoEyeBinding eye) {
    if (eye.registerIndex >= registerCount || eye.component >= 4)
        throw std::runtime_error("Invalid producing geometry shader eye binding");
    EyeInput input{eye, EyeInput::None, eye.registerIndex + 1};
    const unsigned count = describe(shader).InputParameters;
    for (unsigned i = 0; i < count; ++i) {
        const auto p = inputParameter(shader, i);
        if (std::strcmp(p.SemanticName, "OKVR_EYE") == 0)
            throw std::runtime_error("Shader is already stereo");
        if (p.Register < registerCount)
            input.freeRegister = std::max(input.freeRegister, p.Register + 1);
        if (p.Register != eye.registerIndex)
            continue;
        // Unused signature entries need no producer. Front-face is supplied
        // by the rasterizer and can use a different pixel input register.
        if (p.ReadWriteMask && p.SystemValueType != D3D_NAME_IS_FRONT_FACE)
            throw std::runtime_error(
                std::string("Geometry eye register overlaps used pixel input: ") + p.SemanticName
                + std::to_string(p.SemanticIndex));
        if (p.ReadWriteMask)
            input.occupant = EyeInput::FrontFace;
        else if (input.occupant == EyeInput::None)
            input.occupant = EyeInput::Unused;
    }
    if (input.occupant == EyeInput::FrontFace && input.freeRegister >= registerCount)
        throw std::runtime_error("No free pixel input for rasterizer front-face value");
    return input;
}

std::string disassemble(const void* bytecode, size_t size) {
    Microsoft::WRL::ComPtr<ID3DBlob> text;
    // Decimal formatting rounds coefficients. Hex literals preserve every bit.
    if (FAILED(D3DDisassemble(bytecode, size, D3D_DISASM_PRINT_HEX_LITERALS, nullptr, &text)))
        throw std::runtime_error("Cannot disassemble DXBC");
    return static_cast<const char*>(text->GetBufferPointer());
}

// The input signature is a table in the comments above the code, which the
// assembler reads back. Its rows start on the line after this separator.
size_t findInputTable(std::string& source) {
    constexpr char rule[] = "// ----------------", noInput[] = "// no Input";
    const auto header = source.find("// Input signature:");
    if (header == source.npos)
        throw std::runtime_error("DXBC input signature missing");
    auto separator = source.find(rule, header);
    const auto empty = source.find(noInput, header);
    if (empty != source.npos && (separator == source.npos || empty < separator)) {
        source.replace(empty, std::strlen(noInput),
            "// Name                 Index   Mask Register SysValue  Format   Used\n"
            "// -------------------- ----- ------ -------- -------- ------- ------");
        separator = source.find(rule, header);
    }
    if (separator == source.npos)
        throw std::runtime_error("Malformed input signature");
    return separator;
}

size_t firstRow(const std::string& source, size_t separator) {
    return source.find('\n', separator) + 1;
}

// Captures the register number.
const std::regex& inputRow() {
    static const std::regex row(R"(^//\s+\S+\s+\d+\s+[xyzw ]+\s+(\d+)\s+\S+\s+\S+.*)");
    return row;
}

// Removes an unused input from the eye's register, or moves the front face to
// the free one.
void vacateRegister(std::string& source, size_t separator, const EyeInput& input) {
    const auto start = firstRow(source, separator), end = source.find("//\n", start);
    if (end == source.npos)
        throw std::runtime_error("Malformed pixel input table");
    const bool move = input.occupant == EyeInput::FrontFace;
    const auto freeRegister = std::to_string(input.freeRegister);
    std::istringstream rows(source.substr(start, end - start));
    std::string row;
    std::vector<std::pair<unsigned, std::string>> kept;
    while (std::getline(rows, row)) {
        std::smatch match;
        if (!std::regex_match(row, match, inputRow()))
            throw std::runtime_error("Unrecognized pixel input signature row");
        unsigned index = std::stoul(match[1]);
        if (index == input.binding.registerIndex) {
            if (!move)
                continue;
            row.replace(match.position(1), match.length(1), freeRegister);
            index = input.freeRegister;
        }
        kept.emplace_back(index, row);
    }
    std::stable_sort(
        kept.begin(), kept.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::string table;
    for (const auto& item : kept)
        table += item.second + '\n';
    source.replace(start, end - start, table);
    if (move)
        source = std::regex_replace(source, wholeWord(inputRegister(input.binding.registerIndex)),
            inputRegister(input.freeRegister));
}

// DXBC signatures must be ordered by register, including unused inputs. The
// producing geometry signature determines the eye register, which can precede
// unused pixel input declarations.
void insertEyeRow(std::string& source, size_t separator, const EyeInput& input) {
    auto row = firstRow(source, separator);
    const auto end = source.find("//\n", row);
    if (end == source.npos)
        throw std::runtime_error("DXBC input signature terminator missing");
    while (row < end) {
        const auto next = source.find('\n', row) + 1;
        const auto text = source.substr(row, next - 1 - row);
        std::smatch match;
        if (std::regex_match(text, match, inputRow())
            && std::stoul(match[1]) > input.binding.registerIndex)
            break;
        row = next;
    }
    const auto component = input.component();
    source.insert(std::min(row, end),
        "// OKVR_EYE                 0      " + component + "        "
            + std::to_string(input.binding.registerIndex) + "     NONE    uint      " + component
            + "\n");
}

struct Listing {
    std::string declarations; // everything before the first instruction
    std::vector<std::string> instructions;
    unsigned temps{};
    uint32_t arraySlots{};
};

// An immediate constant buffer continues over several lines. Upstream
// tokenization uses spaces, so keeps a separating space before each
// continuation row as fxc emits it.
std::string readImmediateConstants(std::istream& source, std::string text) {
    auto depth = [](const std::string& s) {
        return int(std::count(s.begin(), s.end(), '{') - std::count(s.begin(), s.end(), '}'));
    };
    int nesting = depth(text);
    while (nesting > 0) {
        std::string next;
        if (!std::getline(source, next))
            throw std::runtime_error("Unterminated immediate constant buffer");
        nesting += depth(next);
        text += "\n " + trim(next);
    }
    if (nesting != 0)
        throw std::runtime_error("Unbalanced immediate constant buffer");
    return text;
}

// Widens a 2D texture to an array with one slice per eye.
void declareArray(std::string& declaration, uint32_t& arraySlots) {
    static const std::regex texture(R"(^dcl_resource_texture2d\s+\([^)]*\)\s+t(\d+)\b.*)");
    std::smatch match;
    if (!std::regex_match(declaration, match, texture))
        return;
    const auto slot = std::stoul(match[1]);
    if (slot >= textureSlots)
        throw std::runtime_error("Texture slot beyond supported stereo mask");
    arraySlots |= 1u << slot;
    declaration.replace(0, std::strlen("dcl_resource_texture2d"), "dcl_resource_texture2darray");
}

bool usesStereoConstants(const std::string& declaration) {
    return declaration.find("dcl_constantbuffer CB13[") != declaration.npos
        || declaration.find("dcl_constantbuffer cb13[") != declaration.npos;
}

Listing readListing(const std::string& source, const EyeInput& input) {
    static const std::regex temps(R"(^dcl_temps\s+(\d+))");
    const auto eyeRegister = wholeWord(inputRegister(input.binding.registerIndex));
    Listing out;
    std::istringstream lines(source);
    std::string line;
    while (std::getline(lines, line)) {
        line = trim(line);
        out.declarations += line + '\n';
        if (startsWith(line, "ps_"))
            break;
    }
    while (std::getline(lines, line)) {
        line = trim(line);
        if (!startsWith(line, "dcl_")) {
            out.instructions.push_back(line);
            continue;
        }
        if (input.occupant == EyeInput::Unused && startsWith(line, "dcl_input")
            && std::regex_search(line, eyeRegister))
            continue;
        if (startsWith(line, "dcl_immediateConstantBuffer"))
            line = readImmediateConstants(lines, line);
        declareArray(line, out.arraySlots);
        if (usesStereoConstants(line))
            throw std::runtime_error("Reserved stereo constant slot is in use");
        std::smatch match;
        if (std::regex_match(line, match, temps))
            out.temps = unsigned(std::stoul(match[1]));
        else
            out.declarations += line + '\n';
    }
    return out;
}

// Points texture reads at the slice of the eye being shaded.
class TextureRedirect {
    std::string location_, layer_, eye_;
    uint32_t arraySlots_;

    // DXBC ld keeps the mip in w for both 2D and 2DArray. Only z changes from
    // ignored to array index.
    std::string locate(const std::string& coordinates, unsigned slot, bool integer) const {
        std::ostringstream bit;
        bit << "0x" << std::hex << (1u << slot);
        std::string out = "mov " + location_ + ".xyzw, " + coordinates + "\n";
        out += "and " + layer_ + ".x, cb13[0].x, l(" + bit.str() + ")\n";
        out += "movc " + location_ + ".z, " + layer_ + ".x, " + eye_ + ", l(0)\n";
        if (!integer)
            out += "utof " + location_ + ".z, " + location_ + ".z\n";
        return out;
    }

    // Hides the number of slices from a shader which asks for the size.
    std::string measure(
        const std::string& op, const std::vector<std::string>& args, unsigned slot) const {
        const auto dot = args[2].find('.');
        const auto swizzle = dot == std::string::npos ? ".xyzw" : args[2].substr(dot);
        return op + " " + location_ + ".xyzw, " + args[1] + ", t" + std::to_string(slot)
            + ".xyzw\nmov " + location_ + ".z, l(0)\nmov " + args[0] + ", " + location_ + swizzle;
    }

    bool redirected(const std::string& texture, unsigned& slot) const {
        static const std::regex direct(R"(^t(\d+)\b)");
        std::smatch match;
        if (std::regex_search(texture, match, direct)) {
            slot = unsigned(std::stoul(match[1]));
            return slot < textureSlots && (arraySlots_ & (1u << slot));
        }
        if (texture.find("t[") != texture.npos)
            throw std::runtime_error("Dynamic texture indexing requires a separate adapter");
        return false;
    }

public:
    TextureRedirect(const Listing& listing, std::string eye)
        : location_("r" + std::to_string(listing.temps)),
          layer_("r" + std::to_string(listing.temps + 1)), eye_(std::move(eye)),
          arraySlots_(listing.arraySlots) {}

    std::string operator()(const std::string& instruction) const {
        const auto space = instruction.find(' ');
        if (space == instruction.npos || startsWith(instruction, "//"))
            return instruction;
        auto op = instruction.substr(0, space);
        const bool sample = startsWith(op, "sample") || startsWith(op, "gather4");
        const bool load = op == "ld" || startsWith(op, "ld_");
        const bool size = startsWith(op, "resinfo");
        if (!sample && !load && !size)
            return instruction;
        auto args = operands(instruction.substr(space + 1));
        if (args.size() < 3)
            throw std::runtime_error("Invalid texture instruction");
        const bool programmableOffset = startsWith(op, "gather4_po");
        const size_t textureOperand = programmableOffset ? 3 : 2;
        if (args.size() <= textureOperand)
            throw std::runtime_error("Missing texture operand");
        unsigned slot = 0;
        if (!redirected(args[textureOperand], slot))
            return instruction;
        if (size)
            return measure(op, args, slot);
        if (programmableOffset)
            throw std::runtime_error("Programmable-offset gather needs a verified stereo adapter");
        const auto locating = locate(args[1], slot, load);
        args[1] = location_ + ".xyzw";
        const auto dimension = op.find("texture2d)");
        if (dimension != op.npos)
            op.replace(dimension, std::strlen("texture2d"), "texture2darray");
        return locating + op + " " + join(args);
    }
};

// Shader model 5 allows 4096 temporaries. Nine are the most added here.
constexpr unsigned redirectTemps = 2, maxTemps = 4096 - redirectTemps - reconstructionTemps;
constexpr unsigned rowBytes = 16, maskRows = sizeof(StereoPixelConstants::layerMask) / rowBytes,
                   geometryRows = sizeof(StereoPixelConstants) / rowBytes;

std::string stereoDeclarations(const Listing& listing, const EyeInput& input, bool reconstructed) {
    const unsigned temps = redirectTemps + (reconstructed ? reconstructionTemps : 0);
    return "dcl_input_ps constant " + input.operand() + "\ndcl_constantbuffer CB13["
        + std::to_string(reconstructed ? geometryRows : maskRows)
        + "], immediateIndexed\ndcl_temps " + std::to_string(listing.temps + temps) + "\n";
}
} // namespace

StereoPixelShader makeStereoPixelShader(const void* bytecode, size_t bytes, StereoEyeBinding eye,
    bool nearGeometry, bool radialGeometry, bool atmosphereFog) {
    const auto shader = reflect(bytecode, bytes);
    if (D3D11_SHVER_GET_TYPE(describe(shader.Get()).Version) != D3D11_SHVER_PIXEL_SHADER)
        throw std::runtime_error("Pixel shader expected");
    const auto input = inspectInputs(shader.Get(), eye);

    auto source = disassemble(bytecode, bytes);
    const auto inputTable = findInputTable(source);
    if (input.occupant != EyeInput::None)
        vacateRegister(source, inputTable, input);
    insertEyeRow(source, inputTable, input);

    auto listing = readListing(source, input);
    if (nearGeometry)
        lightNearSurfaces(listing.instructions);
    if (listing.temps > maxTemps)
        throw std::runtime_error("No free stereo temporary registers");
    if (atmosphereFog && (nearGeometry || radialGeometry))
        throw std::runtime_error("Atmosphere and lighting reconstruction contracts are distinct");
    const bool reconstruct = radialGeometry || atmosphereFog;
    if (reconstruct)
        reconstructRadialDepth(listing.instructions, shader.Get(),
            atmosphereFog ? DeferredPass::AtmosphereFog : DeferredPass::Lighting,
            listing.temps + redirectTemps, input.operand());

    auto text = listing.declarations + stereoDeclarations(listing, input, reconstruct);
    const TextureRedirect redirect(listing, input.operand());
    for (const auto& instruction : listing.instructions)
        text += redirect(instruction) + '\n';
    return {assembleShaderText(text), listing.arraySlots, eye};
}
} // namespace okvr
