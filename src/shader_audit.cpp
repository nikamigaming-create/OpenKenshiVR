// SPDX-License-Identifier: GPL-3.0-or-later
// Read-only audit of locally owned shader source. No game code is embedded.
#include "okvr/shader_stereo.hpp"
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

namespace {
std::vector<std::string> split(const std::string& s, char delimiter) {
    std::istringstream stream(s);
    std::string part;
    std::vector<std::string> out;
    while (std::getline(stream, part, delimiter))
        out.push_back(part);
    return out;
}

std::string json(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (c == '\n')
            out += "\\n";
        else if (c == '\r')
            out += "\\r";
        else if (c == '\t')
            out += "\\t";
        else if (c >= 32)
            out += c;
    }
    return out + '"';
}

// Finds included files beside the including one, or anywhere by a unique name.
class Includes : public ID3DInclude {
public:
    explicit Includes(const fs::path& root) {
        for (const auto& entry : fs::recursive_directory_iterator(root))
            if (entry.is_regular_file())
                files_.emplace(entry.path().filename().string(), entry.path());
    }

    void startFrom(const fs::path& source) { source_ = source; }

    HRESULT __stdcall Open(
        D3D_INCLUDE_TYPE, LPCSTR name, LPCVOID parent, LPCVOID* data, UINT* bytes) override {
        const auto file = find(name, parent);
        std::ifstream input(file, std::ios::binary | std::ios::ate);
        const auto size = input ? std::streamoff(input.tellg()) : -1;
        if (size < 0 || size > UINT_MAX)
            return E_FAIL;
        auto text = std::make_unique<char[]>(size_t(size));
        input.seekg(0);
        if (!input.read(text.get(), size))
            return E_FAIL;
        *data = text.get();
        *bytes = UINT(size);
        opened_[*data] = {file, std::move(text)};
        return S_OK;
    }

    HRESULT __stdcall Close(LPCVOID data) override {
        opened_.erase(data);
        return S_OK;
    }

private:
    struct OpenedFile {
        fs::path path;
        std::unique_ptr<char[]> text;
    };

    // An empty path when nothing, or more than one file, has the name.
    fs::path find(LPCSTR name, LPCVOID parent) const {
        const auto including = opened_.find(parent);
        const auto& source = including == opened_.end() ? source_ : including->second.path;
        const auto beside = source.parent_path() / name;
        if (fs::is_regular_file(beside))
            return beside;
        const auto [first, last] = files_.equal_range(fs::path(name).filename().string());
        return std::distance(first, last) == 1 ? first->second : fs::path();
    }

    fs::path source_;
    std::multimap<std::string, fs::path> files_;
    std::map<const void*, OpenedFile> opened_;
};

// One row of the manifest.
struct Program {
    std::string name, entry, profile, source;
    std::vector<std::pair<std::string, std::string>> definitions;
    bool backwardsCompatible{}, rowMajor{};

    bool isVertex() const { return profile.rfind("vs_", 0) == 0; }
};

Program parseProgram(std::string line) {
    if (!line.empty() && line.back() == '\r')
        line.pop_back();
    const auto fields = split(line, '\t');
    if (fields.size() != 7)
        throw std::runtime_error("Invalid shader manifest row");
    Program program{
        fields[0], fields[1], fields[2], fields[3], {}, fields[5] == "true", fields[6] == "false"};
    for (const auto& definition : split(fields[4], ',')) {
        if (definition.empty() || definition == "-")
            continue;
        const auto equals = definition.find('=');
        program.definitions.emplace_back(definition.substr(0, equals),
            equals == std::string::npos ? "1" : definition.substr(equals + 1));
    }
    return program;
}

struct Compiled {
    ComPtr<ID3DBlob> code;
    std::string error;
};

Compiled compile(const Program& program, Includes& includes) {
    std::vector<D3D_SHADER_MACRO> macros;
    for (const auto& [name, value] : program.definitions)
        macros.push_back({name.c_str(), value.c_str()});
    macros.push_back({nullptr, nullptr});
    UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL3;
    if (program.backwardsCompatible)
        flags |= D3DCOMPILE_ENABLE_BACKWARDS_COMPATIBILITY;
    if (program.rowMajor)
        flags |= D3DCOMPILE_PACK_MATRIX_ROW_MAJOR;
    const auto source = fs::u8path(program.source);
    includes.startFrom(source);
    ComPtr<ID3DBlob> code, errors;
    if (SUCCEEDED(D3DCompileFromFile(source.c_str(), macros.data(), &includes,
            program.entry.c_str(), program.profile.c_str(), flags, 0, &code, &errors)))
        return {code, {}};
    return {nullptr,
        errors ? static_cast<const char*>(errors->GetBufferPointer())
               : "Original compilation failed"};
}

class Audit {
public:
    Audit(const fs::path& materials, const fs::path& report)
        : includes_(materials), directory_(report.parent_path()), report_(report) {
        if (!report_)
            throw std::runtime_error("Cannot open audit input/output");
        const D3D_FEATURE_LEVEL feature = D3D_FEATURE_LEVEL_11_0;
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &feature, 1,
                D3D11_SDK_VERSION, &device_, nullptr, nullptr)))
            throw std::runtime_error("Headless D3D11 creation failed");
        report_ << "{\"kind\":\"local-shader-compile-audit\",\"gameplayValidated\":false,"
                   "\"programs\":[\n";
    }

    void add(const Program& program) {
        if (total_++)
            report_ << ",\n";
        report_ << "{\"name\":" << json(program.name) << ",\"source\":" << json(program.source)
                << ",\"profile\":" << json(program.profile);
        const auto compiled = compile(program, includes_);
        if (!compiled.code) {
            report_ << ",\"original\":false,\"stereo\":false,\"error\":" << json(compiled.error)
                    << '}';
            return;
        }
        ++original_;
        report_ << ",\"original\":true";
        try {
            if (program.isVertex())
                createGeometryShader(*compiled.code.Get());
            else
                createPixelShader(program, *compiled.code.Get());
            ++stereo_;
            report_ << ",\"stereo\":true}";
        } catch (const std::exception& e) {
            report_ << ",\"stereo\":false,\"error\":" << json(e.what())
                    << ",\"diagnostic\":" << json(dumpAssembly(*compiled.code.Get())) << '}';
        }
    }

    void finish() {
        report_ << "\n],\"total\":" << total_ << ",\"originalCompiled\":" << original_
                << ",\"stereoCreated\":" << stereo_ << "}\n";
        std::cout << total_ << " programs, " << original_ << " original shaders compiled, "
                  << stereo_ << " stereo shaders created on GPU\n";
    }

private:
    static void requireAccepted(HRESULT result) {
        if (FAILED(result))
            throw std::runtime_error(
                "GPU rejected stereo shader: " + std::to_string(static_cast<unsigned>(result)));
    }

    void createGeometryShader(ID3DBlob& code) {
        const auto stereo =
            okvr::makeStereoGeometryShader(code.GetBufferPointer(), code.GetBufferSize(), false);
        ComPtr<ID3D11GeometryShader> shader;
        requireAccepted(device_->CreateGeometryShader(
            stereo.bytecode.data(), stereo.bytecode.size(), nullptr, &shader));
    }

    void createPixelShader(const Program& program, ID3DBlob& code) {
        // This audit creates shaders independently; real draws
        // must use the producing GS binding, as the GPU tests do.
        const bool lighting = okvr::isDeferredLightingProgram(program.name.c_str());
        const auto stereo =
            okvr::makeStereoPixelShader(code.GetBufferPointer(), code.GetBufferSize(), {31, 0},
                lighting, lighting, okvr::isAtmosphereFogProgram(program.name.c_str()));
        ComPtr<ID3D11PixelShader> shader;
        const auto result = device_->CreatePixelShader(
            stereo.bytecode.data(), stereo.bytecode.size(), nullptr, &shader);
        report_ << ",\"arraySlots\":" << stereo.arraySlots;
        requireAccepted(result);
    }

    // Returns the name of the file, beside the report.
    std::string dumpAssembly(ID3DBlob& code) const {
        const auto filename = "failure-" + std::to_string(total_) + ".asm";
        ComPtr<ID3DBlob> assembly;
        if (SUCCEEDED(D3DDisassemble(code.GetBufferPointer(), code.GetBufferSize(),
                D3D_DISASM_PRINT_HEX_LITERALS, nullptr, &assembly))) {
            std::ofstream dump(directory_ / filename, std::ios::binary);
            dump.write(
                static_cast<const char*>(assembly->GetBufferPointer()), assembly->GetBufferSize());
        }
        return filename;
    }

    Includes includes_;
    fs::path directory_;
    std::ofstream report_;
    ComPtr<ID3D11Device> device_;
    unsigned total_ = 0, original_ = 0, stereo_ = 0;
};
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 4) {
        std::cerr << "Usage: okvr_shader_audit material-root manifest.tsv report.json\n";
        return 2;
    }
    try {
        std::ifstream manifest(argv[2]);
        if (!manifest)
            throw std::runtime_error("Cannot open audit input/output");
        Audit audit(argv[1], argv[3]);
        std::string line;
        while (std::getline(manifest, line))
            audit.add(parseProgram(line));
        audit.finish();
        return 0; // Coverage failures are recorded individually, not hidden.
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
