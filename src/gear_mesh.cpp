// SPDX-License-Identifier: GPL-3.0-or-later
#include "gear_builder.hpp"
#include <cstring>
#include <fstream>
#include <memory>
#include <string>

namespace okvr {
namespace {
using namespace gear;
struct Builder:MeshBuilder {
    void cuff(float side) {
        // Center at the wrist-to-elbow axis. Radii taper from the muscle
        // belly to the carpal end. The active arc spans 104 degrees.
        auto polar=[&](float x,float angle,float lift){
            const float r=.258f+.088f*side*x+lift;
            return Vec3{x,2.25f*r*std::sin(angle),r*std::cos(angle)};
        };
        for(float roll:{0.f,pi}) {
            size_t start=m.size();
            // Raise each bezel out of the leather. Keep UV and position on
            // the same tessellation so grazing hits land on the relief.
            patch(88,40,0,[&](float u,float v){
                const float x=u-.5f,a=(.5f-v)*1.82f;
                const bool dial=roll==0;
                const float cx=dial?(u<.5f?255.f:705.f):132.f+232.f*std::min(3.f,std::floor(u*4));
                const float dx=u*960-cx,dy=v*432-(dial?214.f:174.f);
                const float r=std::sqrt(dx*dx+dy*dy)/(dial?202.f:109.f);
                const float relief=std::clamp((1.02f-r)*10,0.f,1.f);
                const float lip=std::clamp(1-std::abs(r-.93f)*9,0.f,1.f);
                const float lift=relief*(dial?.026f:.031f)+.014f*lip;
                // Flatten the glass slightly at its center.
                Vec3 p=polar(x,roll+a,lift);
                if(dial)p.z+=relief*.055f*(1-std::cos(a));
                return p;
            });
            for(size_t i=start;i<m.size();++i)m[i].v=.5f*m[i].v+(roll==0?0:.5f);
        }
        for(float roll:{0.f,pi})
            patch(1,24,hide,[&](float u,float v){return polar(u-.5f,roll+.91f+v*(pi-1.82f),0);});
        for(float sign:{-1.f,1.f}){
            auto band=[&](float x1,float x2,float a,float b,uint32_t col){
                patch(1,64,col,[&](float u,float v){return polar(sign*(x1+u*(x2-x1)),2*pi*v,a+(b-a)*u);});
            };
            band(.5f,.505f,0,.016f,edge);band(.505f,.548f,.016f,.016f,hide);
            band(.548f,.557f,.016f,.009f,brass);band(.557f,.557f,.009f,-.027f,edge);
            // Rolled lining presses into the arm. Continue a depth-only
            // skin proxy up to the wrist and elbow. A flat end disk alone
            // leaves the back of the rim drawn over the arm at grazing angles.
            // Two overlapping turns of cloth compress under each leather
            // end. Slightly uneven selvages keep the wrap legible edge-on.
            for(int layer=0;layer<2;++layer) {
                patch(7,64,layer?rgb(0x978164):rgb(0x77644d),[&](float u,float v){
                    const float t=2*pi*v;
                    const float end=.551f+layer*.024f+.004f*std::sin(3*t);
                    const float lift=-.006f-.006f*layer+.007f*std::sin(pi*u)-.012f*std::pow(u,6.f);
                    return polar(sign*(end+u*.034f),t,lift);
                });
            }
            band(.599f,.612f,-.014f,-.033f,edge);
            const float reach=sign==side?.242f:.09f;
            patch(1,64,0x01000000u,[&](float u,float v){
                Vec3 p=polar(sign*.557f,v*2*pi,-.024f-.006f*u);
                return Vec3{sign*(.556f+u*reach),p.y,p.z};
            });
            patch(1,64,0x01000000u,[&](float u,float v){
                Vec3 p=polar(sign*.557f,v*2*pi,-.030f);
                return Vec3{sign*(.556f+reach),p.y*u,p.z*u};
            });
            band(.521f,.531f,.017f,.017f,brass);
            for(int j=0;j<12;++j) {
                const float t=j*2*pi/12.f;
                patch(12,4,brass,[&](float u,float v){
                    const float r=.020f*std::sin(v*pi*.5f);
                    return polar(sign*.525f+r*std::cos(u*2*pi),t+4*r*std::sin(u*2*pi),.016f+.014f*std::cos(v*pi*.5f));
                });
            }
            // Cross-lacing down the side seam.
            for(int j=0;j<9;++j) {
                for(float slope:{-1.f,1.f})patch(6,4,canvas,[&](float u,float v){
                    const float t=(u-.5f)*slope;
                    return polar((j+.05f+u*.9f)/9-.5f,sign*(1.57f+t*.61f+.08f*(v-.5f)),
                        .007f+.006f*std::sin(v*pi)+.004f*slope);
                });
            }
            for(int i=0;i<14;++i){
                const float angle=sign*(.916f+.015f*(i%2));
                patch(1,1,paper,[&](float u,float v){return polar((i+.2f+u*.55f)/14-.5f,angle+v*.028f,.003f);});
            }
        }
    }
    void book() {
        for(float sign:{-1.f,1.f}) {
            pad({sign*.265f,0,-.052f},{.267f,.545f,.013f},.035f,hide);
            pad({sign*.26f,0,-.021f},{.246f,.508f,.017f},.019f,paper);
            for(int i=0;i<4;++i)pad({sign*.26f,0,-.034f+i*.008f},{.249f,.511f,.002f},.015f,rgb(0x917859));
        }
        pad({0,0,-.048f},{.037f,.55f,.028f},.026f,edge);
        pad({.36f,-.53f,-.024f},{.023f,.09f,.003f},.012f,rgb(0x982d1b));
        patch(48,4,0,[](float u,float v){
            float t=2*std::abs(u-.5f);
            return Vec3{u-.5f,.5f-v,.003f+.027f*std::sin(pi*std::sqrt(t))};
        });
        for(int i=-2;i<=2;++i) {
            patch(24,8,brass,[&](float u,float v){
                const float r=.032f+.004f*std::cos(v*2*pi);
                return Vec3{r*std::cos(u*2*pi),i*.20f+.006f*std::sin(v*2*pi),r*std::sin(u*2*pi)};
            });
        }
        const uint32_t colors[]={rgb(0xa0452c),rgb(0x37766c),brass,rgb(0x505d75),rgb(0x6f5a7d),rgb(0x5f7040)};
        for(unsigned j=0;j<gearTabs;++j)
            pad({-.405f+j*.162f,.552f,-.026f},{.066f,.083f,.006f},.012f,(colors[j]&0xffffffu)|((241+j)<<24));
    }
    void slate() {
        constexpr float tall=1400.f/980;
        pad({0,0,-.032f},{.5f,.37f*tall,.010f},.02f,hide);
        for(float s:{-1.f,1.f}) {
            pad({s*.512f,0,-.012f},{.026f,.40f*tall,.025f},.012f,rgb(0x6a4a30));
            pad({0,s*.362f*tall,-.010f},{.55f,.025f*tall,.023f},.012f,rgb(0x6a4a30));
        }
        patch(8,4,0,[=](float u,float v){return Vec3{.94f*(u-.5f),.652f*tall*(.5f-v),-.016f};});
    }
};
struct Asset {Mesh mesh;std::unique_ptr<GearBounds> bounds;std::shared_ptr<GearFinish> finish;};
Asset& asset(Shape shape){static Asset all[8];return all[unsigned(shape)<8?unsigned(shape):0];}
}
const Mesh& gearMesh(Shape shape) {
    if(!asset(shape).mesh.empty())return asset(shape).mesh;
    auto make=[](Shape k) {
        Builder b;
        if(k==Shape::Book)b.book();
        if(k==Shape::Slate)b.slate();
        if(k==Shape::LeftCuff || k==Shape::RightCuff)b.cuff(k==Shape::LeftCuff?-1.f:1.f);
        return std::move(b.m);
    };
    static const Mesh meshes[]={{},make(Shape::LeftCuff),make(Shape::RightCuff),{},make(Shape::Book),{},make(Shape::Slate)};
    const unsigned idx=unsigned(shape);
    return idx<std::size(meshes)?meshes[idx]:meshes[0];
}
const GearBounds* gearBounds(Shape shape){return asset(shape).bounds.get();}
const GearFinish* gearFinish(Shape shape){return asset(shape).finish.get();}
bool readGear(const std::vector<uint8_t>& bytes,Mesh& mesh,GearFinish& finish) {
    static_assert(sizeof(GearVertex)==32,"Gear files store engine vertices");
    struct Header {char magic[4];uint32_t vertices,size,levels,reserved;} h{};
    if(bytes.size()<sizeof(h))return false;
    std::memcpy(&h,bytes.data(),sizeof(h));
    if(std::memcmp(h.magic,"OKG1",4) || h.reserved || !h.vertices || h.vertices%3 || h.vertices>300000 ||
        h.size<4 || h.size>4096 || (h.size&(h.size-1)))return false;
    unsigned levels=1;
    size_t chain=0;
    for(unsigned n=h.size;;n/=2,++levels){chain+=size_t(n/4)*(n/4)*16;if(n==4)break;}
    if(h.levels!=levels || bytes.size()!=sizeof(h)+h.vertices*sizeof(GearVertex)+2*chain)return false;
    Mesh points(h.vertices);
    std::memcpy(points.data(),bytes.data()+sizeof(h),points.size()*sizeof(GearVertex));
    for(const auto& p:points) {
        for(float x:{p.point.x,p.point.y,p.point.z,p.u,p.v,p.materialU,p.materialV})
            if(!(std::abs(x)<4))return false;
        const unsigned tag=p.color>>24;
        if(tag>1 && tag!=247 && !gearTab(tag))return false;
    }
    const uint8_t* at=bytes.data()+sizeof(h)+points.size()*sizeof(GearVertex);
    finish={};finish.size=h.size;
    for(auto* side:{&finish.colour,&finish.surface})for(unsigned n=h.size;n>=4;n/=2) {
        const size_t count=size_t(n/4)*(n/4)*16;
        side->emplace_back(at,at+count);at+=count;
    }
    mesh=std::move(points);
    return true;
}
unsigned loadGear(const std::wstring& directory,std::string& report) {
    const struct {const wchar_t* file;const char* name;Shape shape;} files[]={
        {L"book.okg","book",Shape::Book},{L"slate.okg","slate",Shape::Slate},
        {L"cuff.okg","cuff",Shape::RightCuff},{L"pack.okg","pack",Shape::Pack},
        {L"case.okg","case",Shape::Case}};
    unsigned count=0;
    for(const auto& f:files) {
        std::ifstream in(directory+L"\\"+f.file,std::ios::binary|std::ios::ate);
        const auto length=in?std::streamoff(in.tellg()):0;
        std::vector<uint8_t> bytes;
        if(length>0 && length<64<<20) {
            bytes.resize(size_t(length));in.seekg(0);
            in.read(reinterpret_cast<char*>(bytes.data()),length);
        }
        Mesh mesh;auto finish=std::make_shared<GearFinish>();
        const bool valid=in && readGear(bytes,mesh,*finish);
        report+=std::string(report.empty()?"":", ")+f.name+(valid?"="+std::to_string(mesh.size()/3)+" triangles":"=built-in shape");
        if(!valid)continue;
        ++count;
        auto put=[&](Shape shape,Mesh points) {
            auto& slot=asset(shape);
            slot.mesh=std::move(points);slot.finish=finish;
            slot.bounds=std::make_unique<GearBounds>(slot.mesh);
        };
        if(f.shape==Shape::RightCuff) {
            // The left arm wears the reflection. Its art still reads forward.
            Mesh left=mesh;
            for(auto& v:left){v.point.x=-v.point.x;if(!v.color)v.u=1-v.u;}
            for(size_t i=0;i<left.size();i+=3)std::swap(left[i+1],left[i+2]);
            put(Shape::LeftCuff,std::move(left));
        }
        put(f.shape,std::move(mesh));
    }
    return count;
}
}
