// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/pack.hpp"
#include "gear_builder.hpp"
#include "pack_model.hpp"
#include <cstring>
#include <string>

namespace okvr {
const PackBay* PackLayout::at(int u,int v)const {
    for(const auto& bay:bays)if(bay.bounds.contains(u,v))return &bay;
    return nullptr;
}
int PackLayout::itemAt(int u,int v)const {
    const auto* bay=at(u,v);
    if(!bay)return -1;
    for(unsigned i=0;i<state.itemCount;++i) {
        const auto& it=state.items[i];
        if(it.section==bay->section && bay->rect(it.x,it.y,it.width,it.height).contains(u,v))return int(i);
    }
    return -1;
}
PackDrop PackLayout::placement(unsigned index,int u,int v,float grabX,float grabY)const {
    const auto* bay=at(u,v);
    if(!bay || index>=state.itemCount)return {};
    const auto& item=state.items[index];
    // Grip offsets are measured in cells so the same end stays in hand as
    // a long object crosses from a compact scabbard to the main compartment.
    const int x=int(std::round((u-bay->bounds.x)/float(bay->pitch)-grabX));
    const int y=int(std::round((v-bay->bounds.y)/float(bay->pitch)-grabY));
    return {int(bay->section),x,y,bay->rect(x,y,item.width,item.height),
        okvr_pack::check(state,index,bay->section,x,y)};
}
namespace {
using namespace gear;
void arrange(PackLayout& out,unsigned page) {
    auto& state=out.state;
    // The left leaf has a separate stitched compartment for each equipped
    // section. Unknown or oversized modded sections get a full extra leaf.
    struct Pocket {const char* name;int x,y,w,h;};
    static constexpr Pocket slots[]={
        {"back",55,65,576,102},{"hip",55,226,368,52},{"belt",492,226,116,102},
        {"head",64,342,224,150},{"shirt",64,553,224,100},{"legs",64,712,224,216},
        {"boots",64,985,224,106},{"backpack_attach",350,388,272,215},{"armour",350,671,272,268}};
    std::vector<PackBay> equipment;
    std::vector<unsigned> extra;
    int main=-1;
    auto fit=[&](unsigned id,int x,int y,int w,int h) {
        const auto& s=state.sections[id];
        const int pitch=std::min(w/s.width,h/s.height);
        const int a=pitch*s.width,b=pitch*s.height;
        return PackBay{id,{x+(w-a)/2,y+(h-b)/2,a,b},pitch};
    };
    for(unsigned i=0;i<state.sectionCount;++i) {
        const auto& s=state.sections[i];
        if(!s.equipped && !s.bag && main<0){main=int(i);continue;}
        bool placed=false;
        if(s.equipped && !s.bag)for(auto& slot:slots)if(!std::strcmp(slot.name,s.name)) {
            auto bay=fit(i,slot.x,slot.y,slot.w,slot.h);
            if(bay.pitch<20)break;
            equipment.push_back(bay);placed=true;break;
        }
        if(!placed)extra.push_back(i);
    }
    if(out.stock) {
        // One shelf at a time. The lid keeps the bill or their clothing.
        if(main>=0)extra.insert(extra.begin(),unsigned(main));
        out.pages=std::max(1u,unsigned(extra.size()));out.page=page%out.pages;
        if(!extra.empty())out.bays.push_back(fit(extra[out.page],773,101,804,905));
        out.bays.insert(out.bays.end(),equipment.begin(),equipment.end());
        return;
    }
    out.pages=1+unsigned(extra.size());
    out.page=page%out.pages;
    if(out.page<extra.size()) {
        // Open straight into an equipped backpack. The inventory lining
        // stays accessible on the left for transfers in either direction.
        if(main>=0)out.bays.push_back(fit(unsigned(main),34,100,606,824));
        out.bays.push_back(fit(extra[out.page],773,101,804,905));
    } else {
        if(main>=0)out.bays.push_back(fit(unsigned(main),773,101,804,905));
        out.bays.insert(out.bays.end(),equipment.begin(),equipment.end());
    }
}
// Distances here are in units of the lining texture. Work in a Y-up
// frame until final conversion so drops, fabric and models share one scale.
struct Bag:MeshBuilder {
    void padAt(float x,float y,float z,float w,float h,float d,float r,uint32_t col) {
        const int segments=std::max(w,h)<160?12:std::min(w,h)<80?16:32;
        pad({x,-y,z},{w*.5f,h*.5f,d*.5f},r,col,segments);
    }
    template<class F> void tube(int segments,int sides,float radius,uint32_t col,F curve) {
        patch(segments,sides,col,[&](float u,float v) {
            Vec3 p=curve(u),dir=curve(u+.001f)-curve(u-.001f);
            const float distance=std::sqrt(std::max(1.e-8f,dir.x*dir.x+dir.y*dir.y));
            const float a=2*pi*v,r=radius*std::cos(a)/distance;
            return p+Vec3{-dir.y*r,dir.x*r,radius*std::sin(a)};
        });
    }
    void trim(float a,float b,float y,float z,float r,uint32_t color) {
        tube(12,8,r,color,[&](float t){return Vec3{a+(b-a)*t,-y+std::sin(t*6.28f)*r*.22f,z};});
    }
    void sideTrim(float x,float a,float b,float z,float r,uint32_t color) {
        tube(14,8,r,color,[&](float t){return Vec3{x+r*.35f*std::sin(t*9),-a-(b-a)*t,z};});
    }
    void buckle(float x,float y,float z,float size) {
        padAt(x,y,z,1.12f*size,.82f*size,14,12,brass);
        padAt(x,y,z+8,.81f*size,.52f*size,6,7,edge);
        padAt(x,y,z+12,.15f*size,.67f*size,5,4,brass);
    }
    void handles() {
        for(unsigned hand=0;hand<2;++hand) {
            const auto at=packHandle(hand);
            const float side=hand?1.f:-1.f;
            auto loop=[&](float t) {
                const auto v=packLoop(hand,t);
                return Vec3{v.x,-v.y,v.z};
            };
            tube(24,12,31,hide,loop);
            for(int j=0;j<9;++j) {
                tube(3,10,35,j==0||j==8?brass:rgb(0x856043),[&](float u){
                    return loop(.247f+(j+.94f*u)*.056f);
                });
            }
            for(float y:{at.y+217,at.y-217}) {
                padAt(at.x-side*74,y,8,65,83,28,15,hide);
                padAt(at.x-side*74,y,24,26,26,11,11,brass);
            }
        }
    }
    void back() {
        // Padded waxed-canvas channels, edge binding, and stitched anchor
        // tabs on the side that rests against the wearer's back.
        for(int i=0;i<6;++i) {
            patch(22,10,i%2?rgb(0x6a604c):rgb(0x70644c),[&](float u,float v) {
                float x=778+767*u;
                float y=33+i*174+v*174+13*std::sin(u*4+i*.5f);
                const float soft=std::sin(v*pi)*std::sin(u*pi);
                return Vec3{x,-y,-381-54*soft+2*std::sin(17*u+4*v)};
            });
            trim(782,1539,31+i*174.f,-384,6,hide);
        }
        for(float sign:{-1.f,1.f}) {
            const float x=1165+sign*296;
            sideTrim(1165+sign*389,33,1079,-381,15,hide);
            for(float y:{76.f,1007.f}) {
                padAt(x,y,-393,175,118,36,20,hide);
                for(float s:{-1.f,1.f})padAt(x+s*63,y,-414,23,23,13,10,brass);
            }
            // Rolled piping follows both edges of each shoulder strap.
            for(float s:{-1.f,1.f})tube(22,7,7,rgb(0x856044),[&](float u){
                const float bow=std::sin(pi*u);
                return Vec3{x+sign*53*bow+60*s,-40-1010*u,-364-277*bow};
            });
        }
        for(float y:{22.f,1084.f})trim(775,1555,y,-380,13,hide);
        // Repair patch on the exposed back of the fold-out flap.
        for(float x:{65.f,612.f})sideTrim(x,42,1081,-70,16,edge);
        for(float y:{49.f,1076.f})trim(68,614,y,-70,16,edge);
        padAt(357,796,-73,274,132,16,22,canvas);
        for(float y:{746.f,843.f})for(int j=0;j<11;++j)
            padAt(243+j*23.f,y,-83,14,5,5,2,ropeColor);
    }
    static constexpr auto ropeColor=rgb(0xb49a75);
    // The modelled pack brings everything except the live lining.
    void lining() {
        for(auto span:{std::pair<float,float>{0.f,688.f},{728.f,1600.f}}) {
            const size_t first=m.size();
            patch(1,1,0,[&](float u,float v) {
                return Vec3{span.first+u*(span.second-span.first),-packHeight*v,0};
            });
            for(size_t i=first;i<m.size();++i)m[i].u=m[i].point.x/packWidth;
        }
    }
    void shell() {
        constexpr auto khaki=rgb(0x877656),suede=rgb(0x724832),rope=rgb(0xb29b71);
        // Gusseted main bag and a thin leather equipment flap on the hinge.
        padAt(1162,557,-208,927,1198,342,114,khaki);
        padAt(1162,557,-51,933,1176,97,70,edge);
        padAt(339,555,-37,734,1164,66,51,hide);
        padAt(340,559,-10,710,1147,17,32,edge);
        // Lining. Separate halves preserve the hinge and flat square cells.
        lining();
        sideTrim(1,0,1120,4,13,suede);
        for(float y:{1.f,1119.f})trim(0,689,y,5,12,suede);
        // Front lips rise from the base. Coloured piping and whipstitching
        // outline the opening without placing a divider through any item.
        for(float x:{726.f,1606.f}) {
            const float sign=x<1000?-1.f:1.f;
            patch(22,9,canvas,[&](float u,float v) {
                const float bulge=std::sin(v*pi)*10+std::sin(u*23)*4;
                return Vec3{x+sign*bulge,-u*1124,153*v-40};
            });
            sideTrim(x,0,1120,106,20,suede);
            sideTrim(x+sign*9,0,1120,118,11,hide);
        }
        for(float y:{2.f,1119.f}) {
            padAt(1165,y,27,886,31,143,11,canvas);
            trim(722,1608,y,92,19,suede);
            trim(722,1608,y,105,8,hide);
        }
        for(int i=0;i<19;++i) {
            const float y=i*59.f;
            tube(6,6,7,i%3?rope:khaki,[&](float t) {
                return Vec3{673+70*t,-y-18-26*t,8+120*std::sin(pi*t*.7f)};
            });
        }
        // A loose draw loop, bedroll and two compression straps.
        tube(30,10,28,hide,[](float t) {
            return Vec3{1165+207*std::cos(t*pi),15+267*std::sin(t*pi),-232+31*std::sin(t*2*pi)};
        });
        auto cylinder=[&](float x,float w,float radius,uint32_t color) {
            patch(10,26,color,[&](float u,float v) {
                const float a=v*2*pi,r=radius+std::sin(5*a+u*5)*3;
                return Vec3{x+w*(u-.5f),68+r*std::sin(a),-116+r*std::cos(a)};
            });
        };
        cylinder(1165,1053,119,rgb(0x998767));
        for(float sign:{-1.f,1.f}) {
            const float x=1165+sign*296;
            cylinder(x,98,127,hide);
            cylinder(x-43,7,131,suede);cylinder(x+43,7,131,suede);
            buckle(x,-75,17,83);
            for(int i=0;i<4;++i) {
                const float a=i*.28f-.72f;
                padAt(x, -68+128*std::sin(a), 16-30*std::abs(a),11,10,8,4,edge);
            }
            patch(5,26,canvas,[&](float u,float v) {
                return Vec3{1165+sign*527,68+u*119*std::sin(v*2*pi),-116+u*119*std::cos(v*2*pi)};
            });
            tube(38,6,6,edge,[&](float u) {
                return Vec3{1165+sign*530,68+111*u*std::sin(u*19),-116+111*u*std::cos(u*19)};
            });
            // Webbing loops run over the back, clear of the lining.
            patch(24,12,hide,[&](float u,float v) {
                const float bow=std::sin(pi*u),a=v*2*pi;
                return Vec3{x+sign*53*bow+65*std::cos(a),-40-1010*u,-350-277*bow+28*std::sin(a)};
            });
            padAt(x,910,-471,154,86,33,23,brass);
            padAt(x,910,-490,112,54,10,18,edge);
        }
        // A bellows pocket and its strap give the outer side a handle.
        padAt(1685,654,-165,264,541,280,93,canvas);
        padAt(1709,463,-57,212,178,150,71,suede);
        padAt(1715,688,-3,60,352,58,24,hide);
        buckle(1714,586,34,87);
        // Diagonal lacing along the bellows. Twin mouldings on the end
        // cap and small clasps break up the silhouette at grazing angles.
        for(int i=0;i<7;++i)for(float side:{-1.f,1.f})
            tube(4,6,6,rope,[&](float t) {
                return Vec3{1716+79*side*(1-2*t),-646-i*31.f-30*t,-9+46*std::sin(t*pi)};
            });
        for(int i=0;i<4;++i)sideTrim(1678+31.f*i,501,866,-5,9,i%2?canvas:khaki);
        for(float x:{-11.f,1610.f})for(float y:{110.f,1014.f}) {
            padAt(x,y,9,49,161,26,22,hide);
            padAt(x,y,25,29,89,10,13,brass);
            padAt(x,y,32,15,58,6,7,edge);
        }
        handles();
        back();
    }
    void stitch(const PackBay& bay) {
        const auto r=bay.bounds;
        const float x=float(r.x),y=float(r.y),w=float(r.w),h=float(r.h);
        const float thick=x<packSpine?6.f:10.f;
        for(float edgeX:{x-thick,x+w+thick})sideTrim(edgeX,y-4,y+h+4,6,thick,hide);
        for(float edgeY:{y-thick,y+h+thick})trim(x-4,x+w+4,edgeY,6,thick,hide);
    }
    void finish() {
        for(auto& vertex:m) {
            auto& p=vertex.point;
            // Planar fabric grain on the shell, independent of the UVs of
            // the individual bevels, straps, trim and triangle-fan caps.
            if((vertex.color>>24)==255) {
                vertex.u=(p.x+.57f*p.z)/478;
                vertex.v=(p.y-.78f*p.z)/342;
            }
            p=packPoint(p.x,-p.y,p.z);
        }
    }
};
// Project the actual packed silhouette onto the canvas in lining space.
// Bake a quarter-scale contact mask once per loadout, shared by both eyes.
// Its shadow leaves with the object as soon as the trigger lifts it.
void contact(PackLayout& out,const Mesh& mesh) {
    constexpr int width=packWidth/4,height=packHeight/4;
    auto& shade=out.shade;
    shade.resize(width*height);
    auto project=[](Vec3 p) {
        return Vec3{.25f*(p.x+3+.27f*p.z),.25f*(-p.y+4+.36f*p.z),0};
    };
    for(size_t i=0;i+2<mesh.size();i+=3) {
        const unsigned tag=mesh[i].color>>24;
        if(tag!=250 && tag!=248)continue;
        auto a=project(mesh[i].point),b=project(mesh[i+1].point),c=project(mesh[i+2].point);
        const int x0=std::max(0,int(std::min({a.x,b.x,c.x})));
        const int y0=std::max(0,int(std::min({a.y,b.y,c.y})));
        const int x1=std::min(width-1,int(std::max({a.x,b.x,c.x})));
        const int y1=std::min(height-1,int(std::max({a.y,b.y,c.y})));
        const float area=gearCross(b-a,c-a).z;
        if(std::abs(area)<1.e-5f)continue;
        for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x) {
            const Vec3 p{x+.5f,y+.5f,0};
            if(gearCross(b-a,p-a).z*area>=0 && gearCross(c-b,p-b).z*area>=0 &&
                gearCross(a-c,p-c).z*area>=0)shade[y*width+x]=140;
        }
    }
    auto tmp=shade;
    for(int stride:{1,width,1,width}) {
        for(int i=stride;i<width*height-stride;++i)
            tmp[i]=uint8_t((shade[i-stride]+shade[i]*2+shade[i+stride])/4);
        tmp.swap(shade);
    }
}
struct Goods:MeshBuilder {
    // Work in cells. Look down on floor props so a flat bundle shows its
    // whole top, keep garments upright, lay a weapon along its long axis.
    bool model(const OkvrPackItem& item,const ItemShape& points) {
        if(points.empty())return false;
        const bool weapon=item.function==5,cloth=item.function==6;
        auto orient=[&](Vec3 p) {
            if(weapon || cloth || item.function==4)return p;
            return Vec3{p.x,.43589f*p.y-.9f*p.z,.9f*p.y+.43589f*p.z};
        };
        Vec3 low=orient(points.front()),high=low;
        for(const auto& vertex:points) {
            const Vec3 p=orient(vertex);
            low={std::min(low.x,p.x),std::min(low.y,p.y),std::min(low.z,p.z)};
            high={std::max(high.x,p.x),std::max(high.y,p.y),std::max(high.z,p.z)};
        }
        Vec3 size=high-low,mid=(high+low)*.5f;
        const bool turn=!cloth && ((size.y>size.x && item.width>item.height) || (size.y<size.x && item.height>item.width));
        if(turn)std::swap(size.x,size.y);
        if(!(size.x>.0001f && size.y>.0001f))return false;
        const float w=item.width-.14f,h=item.height-.14f;
        const float fit=std::min(w/size.x,h/size.y);
        const float sx=std::min(w/size.x,fit*(cloth?1.34f:1.f));
        const float sy=std::min(h/size.y,fit*(weapon?2.18f:1.f));
        const float sz=std::min(.85f/std::max(.001f,size.z),fit*(weapon?1.48f:1.f));
        for(const auto& vertex:points) {
            Vec3 p=orient(vertex)-mid;
            if(turn)p={p.y,-p.x,p.z};
            const float x=p.x*sx,y=p.y*sy,z=(p.z+size.z*.5f)*sz+.026f;
            const float u=x/item.width+.5f,v=.5f-y/item.height;
            uint32_t tint=rgb(0xb39564);
            if(weapon) {
                // Dark binding, old iron, a broken oxide line at the pommel.
                tint=u<.035f?brass:u<.255f?(int(u*93)%2?hide:rgb(0x896344)):
                    u<.289f?brass:u>.85f?rgb(0x978274):rgb(0xada292);
            } else if(cloth) {
                tint=v<.18f?rgb(0xb09870):v>.76f?rgb(0x917b5c):rgb(0xd8c4a0);
            } else if(item.function==3 || item.function==15)tint=rgb(0xb87547);
            else if(item.function==1)tint=paper;
            else if(item.function==4)tint=canvas;
            m.push_back({{x,y,z},u,v,tint,vertex.u,vertex.v});
        }
        return true;
    }
    void proxy(const OkvrPackItem& item) {
        const float w=item.width-.12f,h=item.height-.12f;
        const float x=w*.5f,y=h*.5f;
        const auto cloth=rgb(0xc2ac88);
        if(item.function==5 || item.function==16) {
            // Wrapped haft and blade or a quiver of bolts.
            const int n=item.function==16?3:1;
            for(int i=0;i<n;++i) {
                const float offset=h*((i+.5f)/n-.5f);
                patch(6,10,brass,[&](float u,float v) {
                    const float a=2*pi*v;
                    return Vec3{w*(u-.5f),offset+.09f*std::sin(a),.15f+.09f*std::cos(a)};
                });
                pad({-x*.69f,offset,.15f},{x*.25f,.12f,.12f},.07f,hide);
                pad({-x*.43f,offset,.17f},{.05f,.26f/n,.17f},.04f,brass);
                pad({x*.26f,offset,.15f},{x*.68f,.17f/n,.07f},.04f,wearMetal);
            }
        } else if(item.function==13 || item.function==11) {
            pad({0,0,.155f},{x-.04f,y-.04f,.12f},.06f,paper);
            for(float d:{.032f,.29f})pad({0,0,d},{x,y,.03f},.075f,hide);
            pad({-x+.09f,0,.17f},{.09f,y,.16f},.045f,brass);
            pad({.05f,0,.328f},{x*.52f,y*.25f,.01f},.026f,cloth);
        } else if(item.function==3 || item.function==15 || item.function==0) {
            // Asymmetric lump of food or raw material.
            patch(9,13,item.function?rgb(0xc17f44):rgb(0x958474),[&](float u,float v) {
                const float a=pi*u,b=2*pi*v,r=std::sin(a)*(.88f+.075f*std::cos(5*b+a));
                return Vec3{x*r*std::cos(b),y*r*std::sin(b),.35f+.33f*std::cos(a)};
            });
        } else {
            const bool kit=item.function==1 || item.function==2 || item.function==12;
            pad({0,0,.20f},{x,y,.2f},.18f,kit?cloth:canvas);
            for(float s:{-.63f,.63f})pad({s*x,0,.414f},{.067f,y,.032f},.04f,hide);
            if(kit)for(int j=0;j<2;++j)
                pad({0,0,.413f},{j?.06f:.2f,j?.2f:.06f,.01f},.035f,rgb(0xa24326));
            else pad({0,0,.421f},{x,.057f,.032f},.046f,ropeColor);
        }
    }
    // A few offset layers make the pile readable edge-on. The whole native
    // stack moves as one object and the stamp always carries its exact count.
    void pile(const OkvrPackItem& item,size_t budget) {
        if(item.quantity<2 || m.empty())return;
        const size_t count=m.size();
        const int copies=std::clamp(int(budget/count),1,std::min(3,item.quantity));
        float depth=.001f;
        for(const auto& v:m)depth=std::max(depth,v.point.z);
        if(copies>1) {
            Mesh original;
            original.swap(m);
            m.reserve(count*copies);
            for(int i=0;i<copies;++i) {
                const float t=float(i)/(copies-1)-.5f;
                for(auto v:original) {
                    auto& p=v.point;
                    p.x=.947f*p.x+t*std::min(item.width*.07f,.23f);
                    p.y=.88f*p.y+t*std::min(item.height*.125f,.32f);
                    p.z=(p.z/depth+i)*1.02f/copies;
                    m.push_back(v);
                }
            }
        }
    }
    // Stretch a leather keeper between two slits in the lining. Clip the
    // actual triangles to the narrow strip and wrap their upper convex hull
    // so the band touches the object, even for a curved blade or pile.
    void retain(const OkvrPackItem& item,bool flap) {
        const bool weapon=item.function==5 || item.function==16;
        if(m.empty() || (item.width==1 && item.height==1))return;
        const size_t count=m.size();
        const bool vertical=weapon?item.width>=item.height:item.width>2*item.height;
        const float across=float(vertical?item.width:item.height);
        const float span=float(vertical?item.height:item.width)*.5f-.025f;
        const float width=std::min(.23f,.098f*across);
        struct Point {float t,z;};
        std::vector<Point> samples,hull;
        auto loop=[&](float center) {
            samples.clear();hull.clear();
            samples.push_back({-span,0});samples.push_back({span,0});
            auto axis=[&](Vec3 p){return vertical?p.x:p.y;};
            auto add=[&](Vec3 p) {
                const float t=vertical?p.y:p.x;
                if(std::abs(t)<span)samples.push_back({t,p.z});
            };
            for(size_t i=0;i<count;i+=3)for(int j=0;j<3;++j) {
                const auto a=m[i+j].point,b=m[i+(j+1)%3].point;
                const float at=axis(a)-center,bt=axis(b)-center;
                if(std::abs(at)<=.5f*width)add(a);
                for(float edgeAt:{-.5f*width,.5f*width})
                    if((at<edgeAt && bt>edgeAt) || (at>edgeAt && bt<edgeAt))
                        add(a+(b-a)*((edgeAt-at)/(bt-at)));
            }
            if(samples.size()<3)return;
            std::sort(samples.begin(),samples.end(),[](Point a,Point b){
                return a.t==b.t?a.z>b.z:a.t<b.t;
            });
            for(auto p:samples) {
                if(!hull.empty() && p.t==hull.back().t)continue;
                while(hull.size()>1) {
                    const Point a=hull[hull.size()-2],b=hull.back();
                    if((b.z-a.z)*(p.t-b.t)>(p.z-b.z)*(b.t-a.t))break;
                    hull.pop_back();
                }
                hull.push_back(p);
            }
            for(size_t i=1;i<hull.size();++i) {
                const Point a=hull[i-1],b=hull[i];
                // Bound edges catch light along the darkened grain.
                auto ribbon=[&](float lo,float hi,float z0,float z1,uint32_t tint) {
                    patch(1,1,tint,[&](float u,float v) {
                        const float t=a.t+u*(b.t-a.t),k=center+(lo+(hi-lo)*v)*width;
                        const float z=a.z+u*(b.z-a.z)+z0+(z1-z0)*v;
                        return vertical?Vec3{k,t,z}:Vec3{t,k,z};
                    });
                };
                ribbon(-.50f,-.41f,0,.038f,rgb(0x9e7951));
                ribbon(-.41f,.41f,.038f,.038f,flap?rgb(0x74472c):hide);
                ribbon(.41f,.50f,.038f,0,rgb(0xac8255));
                ribbon(.50f,-.50f,0,0,edge);
            }
        };
        if(weapon && across>=4) {
            loop(-.26f*across);loop(.26f*across);
        } else loop(vertical?-.19f*across:-.205f*across);
        for(size_t i=count;i<m.size();++i)m[i].color=(m[i].color&0xffffffu)|(248u<<24);
    }
    void tally(const OkvrPackItem& item) {
        if(item.quantity<2)return;
        float depth=0;
        for(const auto& v:m)depth=std::max(depth,v.point.z);
        const auto digits=std::to_string(item.quantity);
        const float advance=std::min(.38f,(item.width-.29f)/digits.size());
        const float w=advance*digits.size()+.16f,h=std::min(.66f,advance*2);
        const float x=item.width*.5f-w*.5f-.08f,y=-item.height*.5f+h*.5f+.08f;
        // A crimp on the binding, with an old dark leather tally face.
        pad({x,y,depth*.5f+.017f},{w*.45f,h*.32f,depth*.5f+.017f},.035f,brass,8);
        pad({x,y,depth+.037f},{w*.5f,h*.5f,.032f},.06f,edge,12);
        for(unsigned i=0;i<digits.size();++i) {
            const float digit=digits[i]-'0';
            const auto start=m.size();
            patch(1,1,249u<<24,[&](float u,float v) {
                return Vec3{x-w*.5f+.08f+(i+u)*advance,y+(.5f-v)*.94f*h,depth+.071f};
            });
            for(size_t j=start;j<m.size();++j) {
                m[j].materialU=(691+m[j].u*34)/packWidth;
                m[j].materialV=(6+digit*66+m[j].v*56)/packHeight;
            }
        }
    }
    static constexpr auto wearMetal=rgb(0xb3a992),ropeColor=rgb(0xb49a75);
};
}
std::shared_ptr<const PackLayout> makePack(const OkvrPackState& state,unsigned page,int lifted,bool stock) {
    auto layout=std::make_shared<PackLayout>();
    auto& out=*layout;
    if(state.itemCount<=OKVR_PACK_ITEMS && state.sectionCount<=OKVR_PACK_SECTIONS) {
        std::memcpy(&out.state,&state,offsetof(OkvrPackState,items)+state.itemCount*sizeof(OkvrPackItem));
        for(unsigned i=0;i<state.sectionCount;++i) {
            const auto& s=state.sections[i];
            if(!okvr_pack::insideSize(s.width,s.height))out.state.overflow=1;
        }
        for(unsigned i=0;i<state.itemCount;++i) {
            const auto& it=state.items[i];
            if(it.section>=state.sectionCount || !okvr_pack::inside(state.sections[it.section],it.x,it.y,it.width,it.height))
                out.state.overflow=1;
        }
    } else out.state.overflow=1;
    out.lifted=lifted;out.stock=stock;
    if(!out.state.overflow)arrange(out,page);
    Bag bag;
    const Mesh& model=gearMesh(stock?Shape::Case:Shape::Pack);
    if(model.empty())bag.shell();
    else bag.lining();
    for(const auto& bay:out.bays)bag.stitch(bay);
    // The user's hand can turn to a different compartment. Its mesh,
    // finish and tally remain independent of the visible page's contents.
    if(!out.state.overflow)for(unsigned i=0;i<state.itemCount;++i) {
        const auto& it=state.items[i];
        const bool loose=int(i)==lifted;
        const PackBay* bay=nullptr;
        for(const auto& b:out.bays)if(b.section==it.section){bay=&b;break;}
        if(!bay && !loose)continue;
        Goods goods;
        const auto& points=itemShape(it.model);
        const size_t used=loose?0:bag.m.size();
        const size_t budget=used<240000?240000-used:0;
        const bool model=points.size()<=budget && goods.model(it,points);
        if(model)++out.models;
        else goods.proxy(it);
        goods.pile(it,budget);
        if(model && it.diffuse[0] && points.front().textured) {
            auto& finishes=loose?out.looseFinishes:out.finishes;
            finishes.push_back({loose?0u:unsigned(bag.m.size()),unsigned(goods.m.size()),it.diffuse});
        }
        if(!loose)goods.retain(it,bay->bounds.x<packSpine);
        goods.tally(it);
        const auto rect=bay?bay->rect(it.x,it.y,it.width,it.height):PackRect{};
        const float x=rect.x+.5f*rect.w,y=rect.y+.5f*rect.h;
        for(auto& vertex:goods.m) {
            auto& p=vertex.point;
            const unsigned tag=vertex.color>>24;
            if(tag!=249 && tag!=248)vertex.color=(vertex.color&0xffffffu)|(250u<<24);
            if(loose) {
                p={p.x/it.width,p.y/it.height,p.z/it.width};
                vertex.u=.5f+p.x;vertex.v=.5f-p.y;
            } else {
                p={x+p.x*bay->pitch,-y+p.y*bay->pitch,p.z*bay->pitch};
                vertex.u=p.x/packWidth;vertex.v=-p.y/packHeight;
            }
        }
        if(loose)out.loose=std::make_shared<Mesh>(std::move(goods.m));
        else bag.m.insert(bag.m.end(),goods.m.begin(),goods.m.end());
    }
    contact(out,bag.m);
    bag.finish();
    // Appended last, so every finish span above keeps its position.
    bag.m.insert(bag.m.end(),model.begin(),model.end());
    out.mesh=std::make_shared<Mesh>(std::move(bag.m));
    out.bounds=std::make_shared<GearBounds>(*out.mesh);
    return layout;
}
}
