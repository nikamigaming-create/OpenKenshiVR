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
#include <sstream>
#include <stdexcept>
using Microsoft::WRL::ComPtr;
namespace fs=std::filesystem;
namespace {
std::vector<std::string> split(const std::string& s,char delimiter) {std::istringstream stream(s);std::string part;std::vector<std::string> out;while(std::getline(stream,part,delimiter)) out.push_back(part);return out;}
std::string json(const std::string& s) {
    std::string out="\"";for(unsigned char c:s) {if(c=='"'||c=='\\') {out+='\\';out+=c;} else if(c=='\n') out+="\\n";else if(c=='\r') out+="\\r";else if(c=='\t') out+="\\t";else if(c>=32) out+=c;}return out+'"';
}
struct Includes:ID3DInclude {
    fs::path current;
    std::multimap<std::string,fs::path> files;
    std::map<const void*,fs::path> opened;
    explicit Includes(const fs::path& root) {for(const auto& p:fs::recursive_directory_iterator(root)) if(p.is_regular_file()) files.emplace(p.path().filename().string(),p.path());}
    HRESULT __stdcall Open(D3D_INCLUDE_TYPE,LPCSTR name,LPCVOID parent,LPCVOID* data,UINT* bytes) override {
        fs::path dir=current.parent_path();auto found=opened.find(parent);if(found!=opened.end()) dir=found->second.parent_path();
        fs::path file=dir/name;
        if(!fs::is_regular_file(file)) {
            auto range=files.equal_range(fs::path(name).filename().string());
            if(range.first==range.second) return E_FAIL;
            file=range.first->second;
            if(++range.first!=range.second) return E_FAIL; // Ambiguous basename is not evidence.
        }
        std::ifstream input(file,std::ios::binary|std::ios::ate);if(!input) return E_FAIL;
        auto size=input.tellg();if(size<0||size>UINT_MAX) return E_FAIL;
        auto buffer=new char[static_cast<size_t>(size)];input.seekg(0);input.read(buffer,size);
        if(!input) {delete[] buffer;return E_FAIL;}
        opened[buffer]=file;*data=buffer;*bytes=static_cast<UINT>(size);return S_OK;
    }
    HRESULT __stdcall Close(LPCVOID data) override {opened.erase(data);delete[] static_cast<const char*>(data);return S_OK;}
};
}
int wmain(int argc,wchar_t** argv) {
    if(argc!=4) {std::cerr<<"Usage: okvr_shader_audit material-root manifest.tsv report.json\n";return 2;}
    try {
        Includes includes(argv[1]);std::ifstream manifest(argv[2]);std::ofstream report(argv[3]);
        if(!manifest||!report) throw std::runtime_error("Cannot open audit input/output");
        ComPtr<ID3D11Device> device;D3D_FEATURE_LEVEL feature=D3D_FEATURE_LEVEL_11_0;
        if(FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,&feature,1,D3D11_SDK_VERSION,&device,nullptr,nullptr))) throw std::runtime_error("Headless D3D11 creation failed");
        report<<"{\"kind\":\"local-shader-compile-audit\",\"gameplayValidated\":false,\"programs\":[\n";
        unsigned total=0,original=0,stereo=0;std::string line;
        while(std::getline(manifest,line)) {
            if(!line.empty()&&line.back()=='\r') line.pop_back();auto fields=split(line,'\t');
            if(fields.size()!=7) throw std::runtime_error("Invalid shader manifest row");
            auto definitions=split(fields[4],',');std::vector<std::pair<std::string,std::string>> pairs;
            for(const auto& d:definitions) {auto eq=d.find('=');if(!d.empty()&&d!="-") pairs.emplace_back(d.substr(0,eq),eq==d.npos?"1":d.substr(eq+1));}
            std::vector<D3D_SHADER_MACRO> macros;for(const auto& p:pairs) macros.push_back({p.first.c_str(),p.second.c_str()});macros.push_back({nullptr,nullptr});
            includes.current=fs::u8path(fields[3]);ComPtr<ID3DBlob> code,errors;
            UINT flags=D3DCOMPILE_OPTIMIZATION_LEVEL3;
            if(fields[5]=="true") flags|=D3DCOMPILE_ENABLE_BACKWARDS_COMPATIBILITY;
            if(fields[6]=="false") flags|=D3DCOMPILE_PACK_MATRIX_ROW_MAJOR;
            HRESULT hr=D3DCompileFromFile(includes.current.c_str(),macros.data(),&includes,fields[1].c_str(),fields[2].c_str(),flags,0,&code,&errors);
            if(total++) report<<",\n";report<<"{\"name\":"<<json(fields[0])<<",\"source\":"<<json(fields[3])<<",\"profile\":"<<json(fields[2]);
            if(FAILED(hr)) {
                report<<",\"original\":false,\"stereo\":false,\"error\":"<<json(errors?static_cast<const char*>(errors->GetBufferPointer()):"Original compilation failed")<<'}';continue;
            }
            ++original;report<<",\"original\":true";
            try {
                if(fields[2].rfind("vs_",0)==0) {
                    auto transformed=okvr::makeStereoGeometryShader(code->GetBufferPointer(),code->GetBufferSize(),false);
                    ComPtr<ID3D11GeometryShader> gs;hr=device->CreateGeometryShader(transformed.bytecode.data(),transformed.bytecode.size(),nullptr,&gs);
                } else {
                    // This audit creates shaders independently; real draws
                    // must use the producing GS binding, as the GPU tests do.
                    const bool lighting=okvr::isDeferredLightingProgram(fields[0]);
                    auto transformed=okvr::makeStereoPixelShader(code->GetBufferPointer(),code->GetBufferSize(),{31,0},lighting,lighting,okvr::isAtmosphereFogProgram(fields[0]));
                    ComPtr<ID3D11PixelShader> ps;hr=device->CreatePixelShader(transformed.bytecode.data(),transformed.bytecode.size(),nullptr,&ps);
                    report<<",\"arraySlots\":"<<transformed.arraySlots;
                }
                if(FAILED(hr)) throw std::runtime_error("GPU rejected stereo shader: "+std::to_string(static_cast<unsigned>(hr)));
                ++stereo;report<<",\"stereo\":true}";
            } catch(const std::exception& e) {
                const auto filename="failure-"+std::to_string(total)+".asm";
                ComPtr<ID3DBlob> assembly;
                if(SUCCEEDED(D3DDisassemble(code->GetBufferPointer(),code->GetBufferSize(),D3D_DISASM_PRINT_HEX_LITERALS,nullptr,&assembly))) {
                    std::ofstream dump(fs::path(argv[3]).parent_path()/filename,std::ios::binary);
                    dump.write(static_cast<const char*>(assembly->GetBufferPointer()),assembly->GetBufferSize());
                }
                report<<",\"stereo\":false,\"error\":"<<json(e.what())<<",\"diagnostic\":"<<json(filename)<<'}';
            }
        }
        report<<"\n],\"total\":"<<total<<",\"originalCompiled\":"<<original<<",\"stereoCreated\":"<<stereo<<"}\n";
        std::cout<<total<<" programs, "<<original<<" original shaders compiled, "<<stereo<<" stereo shaders created on GPU\n";
        return 0; // Coverage failures are recorded individually, not hidden.
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
