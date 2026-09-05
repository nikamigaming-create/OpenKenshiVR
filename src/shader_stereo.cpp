// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/shader_stereo.hpp"
#include <windows.h>
#include <d3dcompiler.h>
#include <d3d11shader.h>
#include <wrl/client.h>
#include <algorithm>
#include <sstream>
#include <regex>
#include <stdexcept>
#include <cstring>
namespace okvr {
namespace {
using Microsoft::WRL::ComPtr;
std::string trim(std::string s) {
    const auto a=s.find_first_not_of(" \r\n\t");
    return a==s.npos?"":s.substr(a,s.find_last_not_of(" \r\n\t")-a+1);
}
std::vector<std::string> operands(const std::string& line) {
    std::vector<std::string> out; size_t begin=0; int nesting=0;
    for(size_t i=0;i<line.size();++i) {
        if(line[i]=='('||line[i]=='[') ++nesting;
        if(line[i]==')'||line[i]==']') --nesting;
        if(!nesting&&line[i]==',') { out.push_back(trim(line.substr(begin,i-begin))); begin=i+1; }
    }
    out.push_back(trim(line.substr(begin))); return out;
}
std::string join(const std::vector<std::string>& parts) { std::string out; for(const auto& p:parts) {if(!out.empty()) out+=", ";out+=p;}return out; }
ComPtr<ID3D11ShaderReflection> reflect(const void* data,size_t size) {
    ComPtr<ID3D11ShaderReflection> r;
    if(FAILED(D3DReflect(data,size,IID_PPV_ARGS(&r)))) throw std::runtime_error("Invalid DXBC shader");
    return r;
}
std::vector<uint8_t> compile(const std::string& source,const char* profile) {
    ComPtr<ID3DBlob> code,error;
    if(FAILED(D3DCompile(source.data(),source.size(),"OpenKenshiVR generated stereo",nullptr,nullptr,"main",profile,D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&error)))
        throw std::runtime_error(error?static_cast<const char*>(error->GetBufferPointer()):"Stereo shader compilation failed");
    auto begin=static_cast<const uint8_t*>(code->GetBufferPointer()); return {begin,begin+code->GetBufferSize()};
}
}
StereoPixelShader makeStereoPixelShader(const void* data,size_t size,StereoEyeBinding eye) {
    auto reflection=reflect(data,size); D3D11_SHADER_DESC desc{}; reflection->GetDesc(&desc);
    if(D3D11_SHVER_GET_TYPE(desc.Version)!=D3D11_SHVER_PIXEL_SHADER) throw std::runtime_error("Pixel shader expected");
    StereoPixelShader result;result.eye=eye;
    if(eye.registerIndex>=32 || eye.component>=4) throw std::runtime_error("Invalid producing geometry shader eye binding");
    const std::string component(1,"xyzw"[eye.component]);
    bool collision=false,rasterCollision=false;unsigned freeRegister=eye.registerIndex+1;
    for(unsigned i=0;i<desc.InputParameters;++i) {
        D3D11_SIGNATURE_PARAMETER_DESC p{}; reflection->GetInputParameterDesc(i,&p);
        if(strcmp(p.SemanticName,"OKVR_EYE")==0) throw std::runtime_error("Shader is already stereo");
        if(p.Register<32)freeRegister=std::max(freeRegister,p.Register+1);
        if(p.Register==eye.registerIndex) {
            collision=true;
            // Unused signature entries need no producer. Front-face is supplied
            // by the rasterizer and can use a different pixel input register.
            if(p.ReadWriteMask && p.SystemValueType!=D3D_NAME_IS_FRONT_FACE)
                throw std::runtime_error(std::string("Geometry eye register overlaps used pixel input: ")+p.SemanticName+std::to_string(p.SemanticIndex));
            rasterCollision=rasterCollision || p.ReadWriteMask!=0;
        }
    }
    if(rasterCollision && freeRegister>=32)throw std::runtime_error("No free pixel input for rasterizer front-face value");
    ComPtr<ID3DBlob> disassembly;
    // Decimal formatting rounds coefficients. Hex literals preserve every bit.
    if(FAILED(D3DDisassemble(data,size,D3D_DISASM_PRINT_HEX_LITERALS,nullptr,&disassembly))) throw std::runtime_error("Cannot disassemble DXBC");
    std::string source(static_cast<const char*>(disassembly->GetBufferPointer()));
    auto header=source.find("// Input signature:");
    if(header==source.npos) throw std::runtime_error("DXBC input signature missing");
    auto separator=source.find("// ----------------",header);
    const auto noInput=source.find("// no Input",header);
    if(noInput!=source.npos && (separator==source.npos || noInput<separator)) {
        source.replace(noInput,strlen("// no Input"),"// Name                 Index   Mask Register SysValue  Format   Used\n// -------------------- ----- ------ -------- -------- ------- ------");
        separator=source.find("// ----------------",header);
    }
    if(separator==source.npos) throw std::runtime_error("Malformed input signature");
    if(collision) {
        const auto start=source.find('\n',separator)+1,end=source.find("//\n",start);
        if(end==source.npos)throw std::runtime_error("Malformed pixel input table");
        std::istringstream rows(source.substr(start,end-start));std::string row;
        std::vector<std::pair<unsigned,std::string>> kept;
        const std::regex entry(R"(^//\s+\S+\s+\d+\s+[xyzw ]+\s+(\d+)\s+\S+\s+\S+.*)");
        while(std::getline(rows,row)) {
            std::smatch match;if(!std::regex_match(row,match,entry))throw std::runtime_error("Unrecognized pixel input signature row");
            unsigned reg=std::stoul(match[1]);
            if(reg==eye.registerIndex) {
                if(!rasterCollision)continue;
                row.replace(match.position(1),match.length(1),std::to_string(freeRegister));reg=freeRegister;
            }
            kept.emplace_back(reg,row);
        }
        std::stable_sort(kept.begin(),kept.end(),[](const auto& a,const auto& b){return a.first<b.first;});
        std::string table;for(const auto& item:kept)table+=item.second+'\n';source.replace(start,end-start,table);
        if(rasterCollision)source=std::regex_replace(source,std::regex("\\bv"+std::to_string(eye.registerIndex)+"\\b"),"v"+std::to_string(freeRegister));
    }
    // DXBC signatures must be ordered by register, including unused inputs.
    auto row=source.find("//\n",source.find('\n',separator)+1);
    if(row==source.npos) throw std::runtime_error("DXBC input signature terminator missing");
    std::string eyeRow="// OKVR_EYE                 0      "+component+"        "+std::to_string(eye.registerIndex)+"     NONE    uint      "+component+"\n";
    // The producing geometry signature determines the eye register. It can
    // precede unused pixel input declarations, so insert it in register order.
    const std::regex signatureRow(R"(^//\s+\S+\s+\d+\s+[xyzw ]+\s+(\d+)\s+\S+\s+\S+.*)");
    size_t candidate=source.find('\n',separator)+1;
    while(candidate<row) {
        size_t end=source.find('\n',candidate);std::string existing=source.substr(candidate,end-candidate);std::smatch match;
        if(std::regex_match(existing,match,signatureRow) && std::stoul(match[1])>eye.registerIndex) {row=candidate;break;}
        candidate=end+1;
    }
    source.insert(row,eyeRow);
    std::istringstream input(source); std::string line,headerText,body;
    unsigned temps=0; bool codeStarted=false;
    const std::regex resource(R"(^dcl_resource_texture2d\s+\([^)]*\)\s+t(\d+)\b.*)");
    const std::regex tempDecl(R"(^dcl_temps\s+(\d+))");
    std::vector<std::string> instructions;
    while(std::getline(input,line)) {
        line=trim(line);
        if(!codeStarted) {
            headerText+=line+'\n';
            if(line.rfind("ps_",0)==0) codeStarted=true;
            continue;
        }
        if(collision && !rasterCollision && line.rfind("dcl_input",0)==0 && std::regex_search(line,std::regex("\\bv"+std::to_string(eye.registerIndex)+"\\b")))continue;
        if(line.rfind("dcl_immediateConstantBuffer",0)==0) {
            auto depth=[](const std::string& s) { return int(std::count(s.begin(),s.end(),'{'))-int(std::count(s.begin(),s.end(),'}')); };
            int nesting=depth(line);
            while(nesting>0) {
                std::string next;
                if(!std::getline(input,next)) throw std::runtime_error("Unterminated immediate constant buffer");
                // Upstream tokenization uses spaces, so keep a separating
                // space before each continuation row as fxc emits it.
                nesting+=depth(next);line+="\n "+trim(next);
            }
            if(nesting!=0) throw std::runtime_error("Unbalanced immediate constant buffer");
        }
        std::smatch m;
        if(std::regex_match(line,m,resource)) {
            const unsigned slot=static_cast<unsigned>(std::stoul(m[1]));
            if(slot>=32) throw std::runtime_error("Texture slot beyond supported stereo mask");
            result.arraySlots|=1u<<slot;
            line.replace(0,strlen("dcl_resource_texture2d"),"dcl_resource_texture2darray");
        }
        if(line.find("dcl_constantbuffer CB13[")!=line.npos||line.find("dcl_constantbuffer cb13[")!=line.npos) throw std::runtime_error("Reserved stereo constant slot is in use");
        if(std::regex_match(line,m,tempDecl)) { temps=static_cast<unsigned>(std::stoul(m[1])); continue; }
        if(line.rfind("dcl_",0)==0) headerText+=line+'\n';
        else instructions.push_back(line);
    }
    if(temps>4094) throw std::runtime_error("No free stereo temporary registers");
    headerText+="dcl_input_ps constant v"+std::to_string(eye.registerIndex)+"."+component+"\n";
    headerText+="dcl_constantbuffer CB13[1], immediateIndexed\n";
    headerText+="dcl_temps "+std::to_string(temps+2)+"\n";
    const std::string location="r"+std::to_string(temps),layer="r"+std::to_string(temps+1);
    for(auto& instruction:instructions) {
        auto space=instruction.find(' ');
        if(space==instruction.npos||instruction.rfind("//",0)==0) {body+=instruction+'\n';continue;}
        auto op=instruction.substr(0,space);
        auto args=operands(instruction.substr(space+1));
        bool sample=op.rfind("sample",0)==0||op.rfind("gather4",0)==0;
        bool load=op=="ld"||op.rfind("ld_",0)==0;
        if(sample||load||op.rfind("resinfo",0)==0) {
            if(args.size()<3) throw std::runtime_error("Invalid texture instruction");
            const unsigned resourceOperand=op.rfind("gather4_po",0)==0?3:2;
            if(args.size()<=resourceOperand) throw std::runtime_error("Missing texture operand");
            std::smatch match;
            if(std::regex_search(args[resourceOperand],match,std::regex(R"(^t(\d+)\b)"))) {
                unsigned slot=static_cast<unsigned>(std::stoul(match[1]));
                if(slot<32 && (result.arraySlots&(1u<<slot))) {
                    if(op.rfind("resinfo",0)==0) {
                        auto dot=args[2].find('.');
                        auto swizzle=dot==std::string::npos?".xyzw":args[2].substr(dot);
                        body+=op+" "+location+".xyzw, "+args[1]+", t"+std::to_string(slot)+".xyzw\n";
                        body+="mov "+location+".z, l(0)\n";
                        body+="mov "+args[0]+", "+location+swizzle+'\n';
                        continue;
                    }
                    if(op.rfind("gather4_po",0)==0) throw std::runtime_error("Programmable-offset gather needs a verified stereo adapter");
                    body+="mov "+location+".xyzw, "+args[1]+"\n";
                    // DXBC ld keeps the mip in w for both 2D and 2DArray.
                    // Only z changes from ignored to array index.
                    std::ostringstream bit;bit<<"0x"<<std::hex<<(1u<<slot);
                    body+="and "+layer+".x, cb13[0].x, l("+bit.str()+")\n";
                    body+="movc "+location+".z, "+layer+".x, v"+std::to_string(eye.registerIndex)+"."+component+", l(0)\n";
                    if(sample) body+="utof "+location+".z, "+location+".z\n";
                    args[1]=location+".xyzw";
                    auto dim=op.find("texture2d)");
                    if(dim!=op.npos) op.replace(dim,strlen("texture2d"),"texture2darray");
                    instruction=op+" "+join(args);
                }
            } else if(args[resourceOperand].find("t[")!=args[resourceOperand].npos) throw std::runtime_error("Dynamic texture indexing requires a separate adapter");
        }
        body+=instruction+'\n';
    }
    result.bytecode=assembleShaderText(headerText+body);
    return result;
}
StereoGeometryShader makeStereoGeometryShader(const void* data,size_t size,bool screenSpace) {
    auto reflection=reflect(data,size); D3D11_SHADER_DESC desc{}; reflection->GetDesc(&desc);
    if(D3D11_SHVER_GET_TYPE(desc.Version)!=D3D11_SHVER_VERTEX_SHADER) throw std::runtime_error("Vertex shader expected");
    std::string fields,copy,position;
    for(unsigned i=0;i<desc.OutputParameters;++i) {
        D3D11_SIGNATURE_PARAMETER_DESC p{}; reflection->GetOutputParameterDesc(i,&p);
        if(p.SystemValueType==D3D_NAME_CLIP_DISTANCE||p.SystemValueType==D3D_NAME_CULL_DISTANCE) throw std::runtime_error("Clip-distance stereo requires a dedicated shader adapter");
        unsigned components=0; for(unsigned mask=p.Mask;mask;mask>>=1) components+=mask&1;
        const std::string field="a"+std::to_string(i);
        const std::string type=p.ComponentType==D3D_REGISTER_COMPONENT_UINT32?"uint":p.ComponentType==D3D_REGISTER_COMPONENT_SINT32?"int":"float";
        const std::string qualifier=type=="float"?"":"nointerpolation ";
        const std::string semantic=p.SystemValueType==D3D_NAME_POSITION?"SV_POSITION":std::string(p.SemanticName)+std::to_string(p.SemanticIndex);
        fields+=qualifier+type+std::to_string(components)+" "+field+" : "+semantic+";\n";
        copy+="o."+field+"=v[j]."+field+";\n";
        if(p.SystemValueType==D3D_NAME_POSITION) position=field;
    }
    if(position.empty()) throw std::runtime_error("Vertex shader has no clip position");
    std::string source="cbuffer Stereo : register(b13) { row_major float4x4 clipDelta[2]; };\nstruct In {"+fields+"};\nstruct Out {"+fields+"nointerpolation uint eye : OKVR_EYE; uint slice : SV_RenderTargetArrayIndex;};\n";
    source+="[maxvertexcount(6)] void main(triangle In v[3], inout TriangleStream<Out> stream) { for(uint eye=0;eye<2;++eye) { for(uint j=0;j<3;++j) { Out o; "+copy;
    if(!screenSpace) source+="o."+position+"=mul(clipDelta[eye],o."+position+");\n";
    source+="o.eye=eye;o.slice=eye;stream.Append(o);} stream.RestartStrip();}}";
    StereoGeometryShader result;result.bytecode=compile(source,"gs_5_0");
    auto generated=reflect(result.bytecode.data(),result.bytecode.size());generated->GetDesc(&desc);
    for(unsigned i=0;i<desc.OutputParameters;++i) {
        D3D11_SIGNATURE_PARAMETER_DESC p{};generated->GetOutputParameterDesc(i,&p);
        if(strcmp(p.SemanticName,"OKVR_EYE")==0) {
            result.eye.registerIndex=p.Register;
            while(result.eye.component<4 && !(p.Mask&(1<<result.eye.component))) ++result.eye.component;
            if(result.eye.component==4) throw std::runtime_error("Generated eye output has no component");
            return result;
        }
    }
    throw std::runtime_error("Generated geometry shader lost eye output");
}
}
