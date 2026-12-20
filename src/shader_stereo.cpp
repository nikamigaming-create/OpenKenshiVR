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
void reconstructRadialDepth(std::vector<std::string>& code,ID3D11ShaderReflection* reflection,
                            unsigned temporary,const std::string& eye,bool atmosphereFog=false) {
    // Native geometry stores distance from the center camera. Reconstruct the
    // intersection of that sphere with the actual eye ray; simply multiplying
    // an eye ray by center distance shifts shadows at close range.
    auto variable=reflection->GetVariableByName(atmosphereFog?"mat0":"inverseView");D3D11_SHADER_VARIABLE_DESC matrix{};
    if(!atmosphereFog && FAILED(variable->GetDesc(&matrix)))variable=reflection->GetVariableByName("viewMatrix");
    if(FAILED(variable->GetDesc(&matrix)) || matrix.Size!=(atmosphereFog?16u:64u) || matrix.StartOffset%16)
        throw std::runtime_error("Lighting camera-relative matrix is unavailable");
    D3D11_SHADER_BUFFER_DESC buffer{};variable->GetBuffer()->GetDesc(&buffer);
    if(atmosphereFog)for(unsigned i=1;i<3;++i) {
        auto column=reflection->GetVariableByName(("mat"+std::to_string(i)).c_str());
        D3D11_SHADER_VARIABLE_DESC part{};D3D11_SHADER_BUFFER_DESC owner{};
        if(FAILED(column->GetDesc(&part)) || FAILED(column->GetBuffer()->GetDesc(&owner)) ||
           part.Size!=16 || part.StartOffset!=matrix.StartOffset+16*i || std::strcmp(owner.Name,buffer.Name)!=0)
            throw std::runtime_error("Atmosphere camera basis is unavailable");
    }
    D3D11_SHADER_INPUT_BIND_DESC binding{};
    if(FAILED(reflection->GetResourceBindingDescByName(buffer.Name,&binding)))throw std::runtime_error("Lighting matrix buffer is unavailable");
    const std::string cb="cb"+std::to_string(binding.BindPoint);
    const unsigned matrixRow=matrix.StartOffset/16;
    D3D11_SHADER_DESC desc{};reflection->GetDesc(&desc);
    unsigned depthSlot=32;
    for(unsigned i=0;i<desc.BoundResources;++i) {
        D3D11_SHADER_INPUT_BIND_DESC resource{};reflection->GetResourceBindingDesc(i,&resource);
        if(resource.Type==D3D_SIT_TEXTURE && (std::strcmp(resource.Name,"gBuf2")==0 || std::strcmp(resource.Name,"$gBuf2")==0))depthSlot=resource.BindPoint;
    }
    if(depthSlot>=32)throw std::runtime_error("Lighting radial depth texture is unavailable");
    size_t sample=code.size(),position=code.size();std::string coordinates,destination,distance;
    for(size_t i=0;i<code.size();++i) {
        if(code[i].rfind("sample ",0)==0) {
            auto a=operands(code[i].substr(7));
            if(a.size()==4 && a[2].rfind("t"+std::to_string(depthSlot)+".",0)==0) {
                if(sample!=code.size())throw std::runtime_error("Ambiguous lighting depth read");
                sample=i;coordinates=a[1];
            }
        }
        if(atmosphereFog) {
            // Fog stores its inverse-view rotation as three float4 columns.
            // Match the native normalize(ray)*radialDistance producer, leaving
            // that rotation and all atmosphere/ground-plane equations intact.
            if(i<3 || i+3>=code.size() || code[i].rfind("mul ",0)!=0)continue;
            const auto scaled=operands(code[i].substr(4));if(scaled.size()!=3)continue;
            const auto dot=scaled[0].find('.');if(dot==std::string::npos || scaled[0].substr(dot)!=".xyz")continue;
            const auto reg=scaled[0].substr(0,dot);
            const std::regex scalar(R"(^r\d+\.([xyzw])\1\1\1$)");
            const auto vector=[&](const std::string& value) {
                const auto prefix=reg+".";if(value.rfind(prefix,0)!=0 || value.size()!=prefix.size()+4)return false;
                const auto lanes=value.substr(prefix.size(),3);return lanes[0]!=lanes[1] && lanes[0]!=lanes[2] && lanes[1]!=lanes[2];
            };
            std::string radius,normalized;
            if(vector(scaled[1]) && std::regex_match(scaled[2],scalar)){radius=scaled[2];normalized=scaled[1];}
            else if(vector(scaled[2]) && std::regex_match(scaled[1],scalar)){radius=scaled[1];normalized=scaled[2];}
            else continue;
            if(code[i-3].rfind("dp3 ",0)!=0 || code[i-2].rfind("rsq ",0)!=0 || code[i-1].rfind("mul "+normalized.substr(0,normalized.size()-1)+",",0)!=0)continue;
            const auto column=[&](unsigned row,const char* lanes){return cb+"["+std::to_string(matrixRow+row)+"]."+lanes;};
            const auto first=operands(code[i+1].substr(4));
            if(code[i+1].rfind("mul ",0)!=0 || first.size()!=3)continue;
            const bool xFirst=first[1]==reg+".xxxx" && first[2]==column(0,"xyzx");
            const bool yFirst=first[1]==reg+".yyyy" && first[2]==column(1,"xyzx");
            if(!xFirst && !yFirst)continue;
            const auto temp=first[0].substr(0,first[0].find('.'));
            if(first[0]!=temp+".xyz" || code[i+2]!="mad "+reg+".xyw, "+reg+(xFirst?".yyyy, ":".xxxx, ")+column(xFirst?1:0,"xyxz")+", "+temp+".xyxz" ||
               code[i+3]!="mad "+reg+".xyz, "+reg+".zzzz, "+column(2,"xyzx")+", "+reg+".xywx")continue;
            if(position!=code.size())throw std::runtime_error("Ambiguous atmosphere position reconstruction");
            position=i;destination=reg;distance=radius;continue;
        }
        if(i<2 || i+2>=code.size() || code[i].rfind("dp4 ",0)!=0)continue;
        const auto a=operands(code[i].substr(4));if(a.size()!=3)continue;
        bool match=true;unsigned rows=0;
        for(unsigned j=0;j<3;++j) {
            if(code[i+j].rfind("dp4 ",0)!=0){match=false;break;}
            auto b=operands(code[i+j].substr(4));
            if(b.size()!=3 || b[1]!=a[1]){match=false;break;}
            for(unsigned row=0;row<3;++row)if(b[2]==cb+"["+std::to_string(matrixRow+row)+"].xyzw" &&
                b[0]==a[0].substr(0,a[0].find('.'))+"."+"xyz"[row])rows|=1u<<row;
        }
        match=match && rows==7;
        const std::string reg=a[1].substr(0,a[1].find('.'));
        if(!match || code[i-1].rfind("mov "+reg+".w, l(",0)!=0 || code[i-2].rfind("mul ",0)!=0)continue;
        auto scaled=operands(code[i-2].substr(4));
        if(scaled.size()!=3 || scaled[0]!=reg+".xyz")continue;
        const std::regex scalar(R"(^r\d+\.([xyzw])\1\1\1$)");
        auto vector=[&](const std::string& value) {const auto prefix=reg+".";if(value.rfind(prefix,0)!=0 || value.size()!=prefix.size()+4)return false;
            const auto lanes=value.substr(prefix.size(),3);return lanes[0]!=lanes[1] && lanes[0]!=lanes[2] && lanes[1]!=lanes[2];};
        if(vector(scaled[1]) && std::regex_match(scaled[2],scalar))distance=scaled[2];
        else if(vector(scaled[2]) && std::regex_match(scaled[1],scalar))distance=scaled[1];
        else continue;
        if(position!=code.size())throw std::runtime_error("Ambiguous lighting position reconstruction");
        position=i-2;destination=reg;
    }
    if(sample>=position || position==code.size())throw std::runtime_error("Unsupported lighting radial reconstruction");
    const auto reg=[&](unsigned i){return "r"+std::to_string(temporary+i);};
    const auto uv=reg(0),point=reg(1),direction=reg(2),origin=reg(3),work=reg(4),row=reg(5),ndc=reg(6);
    auto select=[&](unsigned left,unsigned right) {return "movc "+row+".xyzw, "+eye+", cb13["+std::to_string(right)+"].xyzw, cb13["+std::to_string(left)+"].xyzw\n";};
    std::string reconstruct="mov "+uv+".w, "+distance+"\n";
    reconstruct+="mad "+ndc+".xy, "+uv+".xyxx, l(2.000000,-2.000000,0,0), l(-1.000000,1.000000,0,0)\nmov "+ndc+".zw, l(0,0,0,1.000000)\n";
    for(unsigned i=0;i<4;++i)reconstruct+=select(1+i,5+i)+"dp4 "+point+"."+"xyzw"[i]+", "+ndc+".xyzw, "+row+".xyzw\n";
    reconstruct+="div "+point+".xyz, "+point+".xyzx, "+point+".wwww\n";
    reconstruct+="movc "+origin+".xyz, "+eye+", cb13[18].xyzx, cb13[17].xyzx\n";
    reconstruct+="add "+direction+".xyz, "+point+".xyzx, -"+origin+".xyzx\n";
    reconstruct+="dp3 "+work+".x, "+direction+".xyzx, "+direction+".xyzx\nrsq "+work+".x, "+work+".x\n";
    reconstruct+="mul "+direction+".xyz, "+direction+".xyzx, "+work+".xxxx\n";
    reconstruct+="dp3 "+work+".x, "+origin+".xyzx, "+direction+".xyzx\ndp3 "+work+".y, "+origin+".xyzx, "+origin+".xyzx\n";
    reconstruct+="mul "+work+".z, "+uv+".w, "+uv+".w\nmad "+work+".y, "+work+".x, "+work+".x, -"+work+".y\n";
    reconstruct+="add "+work+".y, "+work+".y, "+work+".z\nmax "+work+".y, "+work+".y, l(0)\nsqrt "+work+".y, "+work+".y\n";
    reconstruct+="add "+work+".x, -"+work+".x, "+work+".y\nmax "+work+".x, "+work+".x, l(0)\n";
    reconstruct+="mad "+point+".xyz, "+direction+".xyzx, "+work+".xxxx, "+origin+".xyzx\n";
    reconstruct+="lt "+work+".z, l(0), "+uv+".w\nmovc "+point+".xyz, "+work+".zzzz, "+point+".xyzx, l(0,0,0,0)\n";
    reconstruct+="mov "+point+".w, l(1.000000)\nmov "+destination+".xyz, "+point+".xyzx\n";
    std::string eyeDepth=select(11,15)+"dp4 "+work+".x, "+point+".xyzw, "+row+".xyzw\n";
    eyeDepth+=select(12,16)+"dp4 "+work+".y, "+point+".xyzw, "+row+".xyzw\ndiv oDepth, "+work+".x, "+work+".y\n";
    std::vector<std::string> rewritten;
    unsigned depthWrites=0;
    auto append=[&](const std::string& text) {std::istringstream lines(text);std::string line;while(std::getline(lines,line))if(!line.empty())rewritten.push_back(line);};
    for(size_t i=0;i<code.size();++i) {
        if(i==sample)append("mov "+uv+".xy, "+coordinates);
        if(i==position)append(reconstruct);
        else if(code[i].rfind("div oDepth,",0)==0) {
            if(i<=position || ++depthWrites>1)throw std::runtime_error("Unsupported lighting output depth order");
            append(eyeDepth);
        }
        else if(code[i].find("oDepth")!=std::string::npos)throw std::runtime_error("Unsupported lighting output depth instruction");
        else append(code[i]);
    }
    code.swap(rewritten);
}
}
bool isDeferredLightingProgram(const std::string& name) {
    return name=="Deferred_MainLight_RTW" || name=="Deferred_MainLight_CSM" || name=="Deferred_MainLight_NoShadow" ||
           name=="Deferred_MainLight_HLSL" || name=="Deferred_MainLight_CSM_HLSL" || name=="Deferred_MainLight_HLSL_NoShadow" ||
           name=="Deferred_Light_FP" || name=="Deferred_Spotlight_FP";
}
bool isAtmosphereFogProgram(const std::string& name) {return name=="Deferred_AtmosphereFog" || name=="Deferred_AtmosphereFog_HLSL";}
StereoPixelShader makeStereoPixelShader(const void* data,size_t size,StereoEyeBinding eye,bool nearGeometry,bool radialGeometry,bool atmosphereFog) {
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
    if(nearGeometry) {
        // The native lighting pass rejects normalized radial depths below
        // 1e-5 (14 cm at the owned game's far plane). VR's near plane is closer.
        // Change only its verified subtract/compare/discard sequence: zero is
        // the cleared background; every positive geometry depth needs lighting.
        const std::regex threshold(R"(^add (r\d+\.[xyzw]), (r\d+\.[xyzw]), l\(0xb727c5ac\)$)",std::regex::icase);
        const std::regex zero(R"(^l\((0|0x0+|0\.0+)\)$)",std::regex::icase);
        unsigned changed=0;
        for(size_t i=0;i+2<instructions.size();++i) {
            std::smatch match;if(!std::regex_match(instructions[i],match,threshold))continue;
            const auto dest=match[1].str(),depth=match[2].str();
            size_t test=i+1;
            // Some native variants schedule their depth-to-distance multiply
            // between subtraction and comparison. Accept it only when it
            // neither reads nor writes the changed temporary component.
            if(instructions[test].rfind("mul ",0)==0) {
                const std::regex reg(R"((r\d+)\.([xyzw]+))");bool touches=false;
                for(std::sregex_iterator r(instructions[test].begin(),instructions[test].end(),reg),end;r!=end;++r)
                    if((*r)[1].str()==dest.substr(0,dest.size()-2) && (*r)[2].str().find(dest.back())!=std::string::npos)touches=true;
                if(touches)continue;++test;
            }
            if(test+1>=instructions.size() || instructions[test].rfind("lt ",0)!=0 || instructions[test+1]!="discard_nz "+dest)continue;
            const auto compare=operands(instructions[test].substr(3));
            if(compare.size()!=3 || compare[0]!=dest || compare[1]!=dest || !std::regex_match(compare[2],zero))continue;
            instructions[i]="mov "+dest+", "+depth;
            instructions[test]="ge "+dest+", l(0), "+dest;++changed;
        }
        if(changed!=1)throw std::runtime_error("Deferred lighting depth rejection does not match the supported contract");
    }
    if(temps>4087) throw std::runtime_error("No free stereo temporary registers");
    if(atmosphereFog && (nearGeometry || radialGeometry))throw std::runtime_error("Atmosphere and lighting reconstruction contracts are distinct");
    if(radialGeometry || atmosphereFog)reconstructRadialDepth(instructions,reflection.Get(),temps+2,"v"+std::to_string(eye.registerIndex)+"."+component,atmosphereFog);
    headerText+="dcl_input_ps constant v"+std::to_string(eye.registerIndex)+"."+component+"\n";
    headerText+="dcl_constantbuffer CB13["+std::to_string(radialGeometry || atmosphereFog?19:1)+"], immediateIndexed\n";
    headerText+="dcl_temps "+std::to_string(temps+(radialGeometry || atmosphereFog?9:2))+"\n";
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
    D3D11_SHADER_DESC originalDesc{};reflection->GetDesc(&originalDesc);
    for(unsigned i=0;i<originalDesc.OutputParameters;++i) {
        D3D11_SIGNATURE_PARAMETER_DESC original{};reflection->GetOutputParameterDesc(i,&original);
        for(bool output:{false,true}) {
            bool matched=false;
            for(unsigned j=0;j<(output?desc.OutputParameters:desc.InputParameters);++j) {
                D3D11_SIGNATURE_PARAMETER_DESC linked{};
                if(output)generated->GetOutputParameterDesc(j,&linked);else generated->GetInputParameterDesc(j,&linked);
                if(original.SemanticIndex==linked.SemanticIndex && _stricmp(original.SemanticName,linked.SemanticName)==0) {
                    matched=original.Register==linked.Register && original.Mask==linked.Mask;
                    if(!matched)throw std::runtime_error(std::string("Stereo geometry signature repacked ")+(output?"output ":"input ")+original.SemanticName+std::to_string(original.SemanticIndex)+" original="+std::to_string(original.Register)+":"+std::to_string(original.Mask)+" generated="+std::to_string(linked.Register)+":"+std::to_string(linked.Mask));
                    break;
                }
            }
            if(!matched)throw std::runtime_error("Stereo geometry signature lost an original semantic");
        }
    }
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
