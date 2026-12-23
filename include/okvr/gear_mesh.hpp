// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "math.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace okvr {
enum class Shape { Plane,LeftCuff,RightCuff,Pack,Book,Item,Slate,Case };
struct GearVertex {
    Vec3 point;
    float u,v;
    // Material alpha byte: 0 live surface, 1 skin depth, 241..246 index
    // tabs, 247 baked finish, 248 retaining loop, 249 quantity stamp,
    // 250 packed object, 255 plain solid.
    uint32_t color;
    // Local texture coordinates are independent of lining/hit coordinates.
    // Baked finishes address their own atlas with these.
    float materialU{},materialV{};
};
using Mesh=std::vector<GearVertex>;
constexpr unsigned gearTabs=6;
constexpr unsigned gearTab(unsigned material){return material>240 && material<=240+gearTabs?material-240:0;}
const Mesh& gearMesh(Shape shape);
struct GearBounds;
const GearBounds* gearBounds(Shape shape);
// Modelled gear, built by tools/build_gear.py. Two BC3 mip chains follow:
// colour with roughness, then object-space normal with metalness.
struct GearFinish {
    unsigned size{};
    std::vector<std::vector<uint8_t>> colour,surface;
};
// Null while a shape uses the built-in fallback.
const GearFinish* gearFinish(Shape shape);
// Load once, before the first gearMesh call. Every asset is validated in
// full, and a damaged or missing one leaves only that shape on its fallback.
unsigned loadGear(const std::wstring& directory,std::string& report);
bool readGear(const std::vector<uint8_t>& bytes,Mesh& mesh,GearFinish& finish);
// x is the mesh's longitudinal coordinate. Both render and picking apply
// the same radial scale at each vertex, before the panel transform.
struct CuffTaper {
    // Symmetric radial matrix (yy,yz,zz), expressed in physical units.
    Vec3 center{1,0,1},slope{};
    bool valid()const {
        for(float x:{-.557f,.557f}) {
            const Vec3 k=center+slope*x;
            const float mean=.5f*(k.x+k.z),diff=.5f*(k.x-k.z);
            const float spread=std::sqrt(diff*diff+k.y*k.y);
            if(!(mean-spread>.26f && mean+spread<1.81f))return false;
        }
        return true;
    }
    Vec3 apply(Vec3 p)const {
        const Vec3 k=center+slope*std::clamp(p.x,-.557f,.557f);
        return {p.x,p.y*k.x+2.25f*p.z*k.y,p.z*k.z+p.y*k.y/2.25f};
    }
};
inline Vec3 gearCross(Vec3 a,Vec3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline float gearDot(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}

// The pack mesh is immutable for the life of a loadout. Reject spatially
// local batches before doing exact per-triangle tests on either hand.
struct GearBounds {
    static constexpr size_t batch=96; // whole triangles, in original order
    struct Bound {
        Vec3 lo,hi;
        bool intersects(Vec3 o,Vec3 d,float farthest)const {
            float nearT=0;
            auto slab=[&](float a,float b,float p,float v) {
                if(std::abs(v)<1.e-9f)return p>=a && p<=b;
                const float u=(a-p)/v,w=(b-p)/v;
                nearT=std::max(nearT,std::min(u,w));
                farthest=std::min(farthest,std::max(u,w));
                return nearT<=farthest;
            };
            return slab(lo.x,hi.x,o.x,d.x) && slab(lo.y,hi.y,o.y,d.y) && slab(lo.z,hi.z,o.z,d.z);
        }
    };
    const Mesh* source;
    std::vector<Bound> blocks;
    // The arm fit is linear in each axis, so the corners bound a warped box.
    static Bound warp(const Bound& b,const CuffTaper& taper) {
        Bound r{taper.apply(b.lo),taper.apply(b.lo)};
        for(int i=1;i<8;++i) {
            const Vec3 p=taper.apply({i&1?b.hi.x:b.lo.x,i&2?b.hi.y:b.lo.y,i&4?b.hi.z:b.lo.z});
            r.lo={std::min(r.lo.x,p.x),std::min(r.lo.y,p.y),std::min(r.lo.z,p.z)};
            r.hi={std::max(r.hi.x,p.x),std::max(r.hi.y,p.y),std::max(r.hi.z,p.z)};
        }
        return r;
    }
    explicit GearBounds(const Mesh& mesh):source(&mesh) {
        blocks.reserve((mesh.size()+batch-1)/batch);
        constexpr Vec3 margin{.00005f,.00005f,.00005f};
        for(size_t start=0;start<mesh.size();start+=batch) {
            Vec3 low=mesh[start].point,high=low;
            for(size_t j=start+1;j<std::min(start+batch,mesh.size());++j) {
                const auto p=mesh[j].point;
                low={std::min(low.x,p.x),std::min(low.y,p.y),std::min(low.z,p.z)};
                high={std::max(high.x,p.x),std::max(high.y,p.y),std::max(high.z,p.z)};
            }
            blocks.push_back({low-margin,high+margin});
        }
    }
};

// The exact triangles sent to both eyes are also the controller collision
// geometry. Painted leather and page backs occlude controls behind them.
inline float gearRay(Shape shape,Vec3 origin,Vec3 direction,float width,float height,float& u,float& v,
                     CuffTaper taper={},bool includeShell=false,unsigned* tab=nullptr,const Mesh* custom=nullptr,
                     const GearBounds* bounds=nullptr) {
    auto local=[&](Vec3 a){return Vec3{a.x/width,a.y/height,a.z/width};};
    origin=local(origin);direction=local(direction);
    float best=11;
    bool active=false;
    const bool cuff=shape==Shape::LeftCuff || shape==Shape::RightCuff;
    // All meshes, including the arm depth mask, fit this sphere.
    const float y=cuff?1.f/2.25f:1.f;
    const Vec3 o{origin.x,origin.y*y,origin.z},ray{direction.x,direction.y*y,direction.z};
    const Vec3 closest=o+ray*std::max(0.f,-gearDot(o,ray)/gearDot(ray,ray));
    if(gearDot(closest,closest)>1.f)return -1;
    const auto& mesh=custom?*custom:gearMesh(shape);
    if(!bounds && !custom)bounds=gearBounds(shape);
    const bool indexed=bounds && bounds->source==&mesh;
    for(size_t i=0;i+2<mesh.size();i+=3) {
        if(indexed && i%GearBounds::batch==0) {
            const auto& block=bounds->blocks[i/GearBounds::batch];
            if(!(cuff?GearBounds::warp(block,taper):block).intersects(origin,direction,best)) {
                i+=GearBounds::batch-3;
                continue;
            }
        }
        const auto& a=mesh[i];const auto& b=mesh[i+1];const auto& c=mesh[i+2];
        const Vec3 start=cuff?taper.apply(a.point):a.point;
        const Vec3 e=(cuff?taper.apply(b.point):b.point)-start,f=(cuff?taper.apply(c.point):c.point)-start,h=gearCross(direction,f);
        const float det=gearDot(e,h);
        if(std::abs(det)<1.e-8f)continue;
        const Vec3 s=origin-start;
        const float t=gearDot(s,h)/det;
        if(t<-.00001f || t>1.00001f)continue;
        const Vec3 q=gearCross(s,e);
        const float r=gearDot(direction,q)/det;
        if(r<-.00001f || t+r>1.00001f)continue;
        const float d=gearDot(f,q)/det;
        if(!(d>0 && d<best))continue;
        const unsigned material=a.color>>24;
        const unsigned section=gearTab(material);
        if(tab)*tab=section;
        best=d;active=section || (material>=248 && material<=250) || (!a.color && det>0);
        u=std::clamp(a.u+t*(b.u-a.u)+r*(c.u-a.u),0.f,1.f);
        v=std::clamp(a.v+t*(b.v-a.v)+r*(c.v-a.v),0.f,1.f);
    }
    return (active || includeShell) && best<=10?best:-1;
}
}
