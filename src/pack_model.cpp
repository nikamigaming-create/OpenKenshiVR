// SPDX-License-Identifier: GPL-3.0-or-later
#include "pack_model.hpp"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>

namespace okvr {
namespace {
struct Invalid {};
struct Stream {
    const uint8_t* data;
    size_t size;
    Stream take(size_t bytes) {
        if(bytes>size)throw Invalid{};
        Stream span{data,bytes};
        data+=bytes;size-=bytes;
        return span;
    }
    template<class T> T read() {
        T value;
        std::memcpy(&value,take(sizeof(value)).data,sizeof(value));
        return value;
    }
    uint16_t tag()const {
        if(!size)return 0;
        auto copy=*this;
        return copy.read<uint16_t>();
    }
    std::string line() {
        size_t length=0;
        while(length<size && length<512 && data[length]!='\n')++length;
        if(length==size || length==512)throw Invalid{};
        return std::string(reinterpret_cast<const char*>(take(length+1).data),length);
    }
    void header(uint16_t expected) {
        if(read<uint16_t>()!=expected || read<uint32_t>()<6)throw Invalid{};
    }
    Stream chunk(uint16_t expected) {
        if(read<uint16_t>()!=expected)throw Invalid{};
        const auto n=read<uint32_t>();
        if(n<6)throw Invalid{};
        return take(n-6);
    }
};
ItemShape vertices(Stream s) {
    const auto count=s.read<uint32_t>();
    if(!count || count>100000)throw Invalid{};
    Stream declaration=s.chunk(0x5100);
    int source=-1,offset=0,uvSource=-1,uvOffset=0;
    while(declaration.size) {
        Stream element=declaration.chunk(0x5110);
        const auto binding=element.read<uint16_t>(),type=element.read<uint16_t>(),semantic=element.read<uint16_t>();
        const auto start=element.read<uint16_t>(),index=element.read<uint16_t>();
        if(semantic==1 && type==2) {source=binding;offset=start;} // position, float3
        if(semantic==7 && type==1 && !index){uvSource=binding;uvOffset=start;} // UV0, float2
    }
    ItemShape points(count);
    bool havePositions=false;
    while(s.size) {
        Stream binding=s.chunk(0x5200);
        const auto id=binding.read<uint16_t>(),stride=binding.read<uint16_t>();
        if(id!=source && id!=uvSource)continue;
        Stream data=binding.chunk(0x5210);
        if(size_t(stride)*count>data.size)throw Invalid{};
        for(auto& p:points) {
            auto row=data.take(stride);
            if(id==source) {
                auto pos=row;pos.take(offset);
                static_cast<Vec3&>(p)=pos.read<Vec3>();
                for(float value:{p.x,p.y,p.z})if(!(std::abs(value)<1.e5f))throw Invalid{};
                havePositions=true;
            }
            if(id==uvSource) {
                row.take(uvOffset);
                p.u=row.read<float>();p.v=row.read<float>();
                p.textured=std::abs(p.u)<4096 && std::abs(p.v)<4096;
                if(!p.textured)throw Invalid{};
            }
        }
    }
    if(!havePositions)throw Invalid{};
    return points;
}
constexpr unsigned vertexBudget=60000;
ItemShape triangles(Stream s) {
    if(s.read<uint16_t>()!=0x1000)return {};
    const auto header=s.line();
    if(header!="[MeshSerializer_v1.8]" && header!="[MeshSerializer_v1.100]")return {};
    // Older writers undercount the two container lengths. Their geometry
    // and buffer chunks still have exact, independently checked sizes.
    s.header(0x3000);s.take(1);
    ItemShape shared,local,result;
    if(s.tag()==0x5000)shared=vertices(s.chunk(0x5000));
    while(s.tag()==0x4000) {
        s.header(0x4000);s.line();
        const bool useShared=s.read<uint8_t>()!=0;
        const auto count=s.read<uint32_t>();
        const bool wide=s.read<uint8_t>()!=0;
        if(!count || count%3 || count>vertexBudget-result.size())throw Invalid{};
        Stream indices=s.take(count*(wide?4u:2u));
        if(!useShared)local=vertices(s.chunk(0x5000));
        const auto& points=useShared?shared:local;
        while(indices.size) {
            const unsigned index=wide?indices.read<uint32_t>():indices.read<uint16_t>();
            if(index>=points.size())throw Invalid{};
            result.push_back(points[index]);
        }
        while(s.tag()==0x4010 || s.tag()==0x4100 || s.tag()==0x4200) {
            const auto type=s.tag();
            Stream part=s.chunk(type);
            if(type==0x4010 && part.read<uint16_t>()!=4)throw Invalid{};
        }
    }
    return result;
}
std::ifstream openAsset(std::string model,const char* extension) {
    namespace fs=std::filesystem;
    std::replace(model.begin(),model.end(),'\\','/');
    if(model.compare(0,2,"./")==0)model.erase(0,2);
    if((model.compare(0,5,"data/")!=0 && model.compare(0,5,"mods/")!=0)
        || model.find(':')!=std::string::npos || model.find("..")!=std::string::npos)return {};
    fs::path path=fs::u8path(model);
    std::string ext=path.extension().string();
    std::transform(ext.begin(),ext.end(),ext.begin(),[](unsigned char c){return char(std::tolower(c));});
    if(ext!=extension)return {};
    std::error_code error;
    // Some armour records keep a historical "new" folder in the model name.
    if(!fs::exists(path,error) && path.parent_path().filename()=="new")
        path=path.parent_path().parent_path()/path.filename();
    // The isolated installation mounts individual data subdirectories
    // (not the data directory itself) as junctions to the owned assets.
    auto component=path.begin();
    fs::path mount=*component++;
    if(component==path.end())return {};
    mount/=*component++;
    if(component==path.end())return {};
    const auto root=fs::weakly_canonical(mount,error);
    if(error || root.empty())return {};
    const auto resolved=fs::weakly_canonical(path,error);
    if(error || !fs::is_regular_file(resolved,error))return {};
    auto rel=resolved.lexically_relative(root);
    if(rel.empty() || *rel.begin()=="..")return {};
    return std::ifstream(resolved,std::ios::binary|std::ios::ate);
}
ItemShape load(const std::string& model) {
    auto file=openAsset(model,".mesh");
    const auto n=file.tellg();
    if(n<=0 || n>8*1024*1024)return {};
    std::vector<uint8_t> bytes(static_cast<size_t>(n));
    file.seekg(0);
    if(!file.read(reinterpret_cast<char*>(bytes.data()),n))return {};
    return readItemShape(bytes);
}
ItemTexture mipChain(Stream header,std::ifstream* file) {
    if(header.read<uint32_t>()!=0x20534444 || header.read<uint32_t>()!=124)return {};
    header.take(4);
    unsigned h=header.read<uint32_t>(),w=header.read<uint32_t>();
    header.take(8);
    unsigned levels=std::max(1u,header.read<uint32_t>());
    if(!w || !h || w>8192 || h>8192 || levels>14)return {};
    header.take(44);
    if(header.read<uint32_t>()!=32 || !(header.read<uint32_t>()&4))return {};
    const auto format=header.read<uint32_t>();
    if(format!=0x31545844 && format!=0x33545844 && format!=0x35545844)return {};
    header.take(24);
    if(header.read<uint32_t>())return {}; // no cube maps or volumes
    header.take(12);
    ItemTexture result;
    result.dxt=(format>>24)-'0';
    // Seek past the large source mips, retaining compressed blocks only.
    // Unsupported or truncated chains use the procedural finish.
    for(unsigned i=0;i<levels;++i) {
        const unsigned pitch=((w+3)/4)*(result.dxt==1?8:16);
        const unsigned size=pitch*((h+3)/4);
        if(w<=ItemTexture::maxSize && h<=ItemTexture::maxSize) {
            ItemTexture::Level level{w,h,pitch,{}};
            level.blocks.resize(size);
            if(file) {
                if(!file->read(reinterpret_cast<char*>(level.blocks.data()),size))return {};
            } else std::memcpy(level.blocks.data(),header.take(size).data,size);
            result.mips.push_back(std::move(level));
        } else if(file)file->seekg(size,std::ios::cur);
        else header.take(size);
        if(w==1 && h==1)break;
        w=std::max(1u,w/2);h=std::max(1u,h/2);
    }
    return result;
}
}
ItemTexture readItemTexture(const std::vector<uint8_t>& bytes) {
    try {return mipChain({bytes.data(),bytes.size()},nullptr);}catch(const Invalid&){return {};}
}
ItemTexture itemTexture(const std::string& diffuse) {
    try {
        auto file=openAsset(diffuse,".dds");
        if(!file || file.tellg()>100*1024*1024)return {};
        uint8_t header[128];
        file.seekg(0);
        if(file.read(reinterpret_cast<char*>(header),sizeof(header)))return mipChain({header,sizeof(header)},&file);
    }catch(const Invalid&){}catch(const std::exception&){}
    return {};
}
ItemShape readItemShape(const std::vector<uint8_t>& bytes) {
    try {return triangles({bytes.data(),bytes.size()});}catch(const Invalid&){return {};}
}
const ItemShape& itemShape(const std::string& model) {
    // Accessed only when making a new layout on the render thread.
    static std::map<std::string,ItemShape> cache;
    if(const auto it=cache.find(model);it!=cache.end())return it->second;
    if(cache.size()>=64)cache.erase(cache.begin());
    auto& value=cache[model];
    try {value=load(model);}catch(const std::exception&){} // use a physical proxy
    return value;
}
}
