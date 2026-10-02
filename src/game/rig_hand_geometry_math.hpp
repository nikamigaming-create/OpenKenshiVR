// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cfloat>
#include <cstddef>
#include <cstring>
#include <map>
#include <vector>
namespace okvr_game {
inline bool handGeometryFinite(float value) {return value==value && value<=FLT_MAX && value>=-FLT_MAX;}
struct HandPositionLayout {
    size_t first,count,stride,offset,readOffset,readBytes;
    HandPositionLayout():first(0),count(0),stride(0),offset(0),readOffset(0),readBytes(0){}
};
// Validate native ranges before multiplying or locking. Initial support is
// exactly FLOAT3; rejecting other encodings is preferable to guessing them.
inline bool checkedHandPositionLayout(size_t vertices,size_t bytes,size_t first,size_t count,
                                     size_t stride,size_t offset,size_t elementBytes,HandPositionLayout& result) {
    if(!count || count>100000 || first>100000 || stride<12 || stride>4096 || elementBytes!=12 || offset>stride-12
       || first>vertices || count>vertices-first || first>bytes/stride)return false;
    const size_t start=first*stride;
    if(count>(bytes-start)/stride || count>size_t(8*1024*1024)/stride)return false;
    HandPositionLayout good;good.first=first;good.count=count;good.stride=stride;good.offset=offset;
    good.readOffset=start;good.readBytes=count*stride;result=good;return true;
}
struct HandGeometryPoint {float xyz[3];};
inline bool decodeHandPositions(const std::vector<unsigned char>& bytes,const HandPositionLayout& layout,
                                std::vector<HandGeometryPoint>& points) {
    // Revalidate the owned copy too; callers cannot bypass checks by supplying
    // a manually assembled layout. No unaligned float pointer is dereferenced.
    HandPositionLayout checked;
    if(!checkedHandPositionLayout(layout.count,bytes.size(),0,layout.count,layout.stride,layout.offset,12,checked)
       || bytes.size()!=layout.readBytes)return false;
    std::vector<HandGeometryPoint> decoded(layout.count);
    for(size_t i=0;i<layout.count;++i) {
        memcpy(decoded[i].xyz,&bytes[i*layout.stride+layout.offset],12);
        for(unsigned axis=0;axis<3;++axis)if(!handGeometryFinite(decoded[i].xyz[axis]))return false;
    }
    points.swap(decoded);return true;
}
struct HandGeometryWeight {
    float total,hand[2],forearm[2];
    HandGeometryWeight():total(0){hand[0]=hand[1]=forearm[0]=forearm[1]=0;}
};
inline bool addHandGeometryWeight(HandGeometryWeight& value,float weight,int side,bool forearm) {
    if(!handGeometryFinite(weight) || weight<0 || side<-1 || side>1)return false;
    const float total=value.total+weight;
    if(!handGeometryFinite(total))return false;
    value.total=total;
    if(side>=0){if(forearm)value.forearm[side]+=weight;else value.hand[side]+=weight;}
    return true;
}
struct HandGeometrySummary {
    size_t referenced,selected,weightBands[4],forearmBlended,triangles,mixedTriangles;
    size_t components,boundaryEdges,nonmanifoldEdges,degenerateTriangles,seamDuplicates;
    size_t sliceVertices[8],sliceComponents[8];unsigned sliceAxis;
    float minimum[3],maximum[3];
    HandGeometrySummary():referenced(0),selected(0),forearmBlended(0),triangles(0),mixedTriangles(0),
        components(0),boundaryEdges(0),nonmanifoldEdges(0),degenerateTriangles(0),seamDuplicates(0),sliceAxis(0) {
        for(unsigned i=0;i<4;++i)weightBands[i]=0;
        for(unsigned i=0;i<8;++i)sliceVertices[i]=sliceComponents[i]=0;
        for(unsigned i=0;i<3;++i){minimum[i]=FLT_MAX;maximum[i]=-FLT_MAX;}
    }
};
struct HandGeometrySets {
    std::vector<size_t> parents;
    explicit HandGeometrySets(size_t count):parents(count){for(size_t i=0;i<count;++i)parents[i]=i;}
    size_t root(size_t value){while(parents[value]!=value){parents[value]=parents[parents[value]];value=parents[value];}return value;}
    void join(size_t a,size_t b){a=root(a);b=root(b);if(a!=b)parents[b]=a;}
};
struct HandGeometryPositionLess {
    bool operator()(const HandGeometryPoint& a,const HandGeometryPoint& b)const {
        for(unsigned i=0;i<3;++i){if(a.xyz[i]<b.xyz[i])return true;if(a.xyz[i]>b.xyz[i])return false;}return false;
    }
};
// This is descriptive topology, not digit or joint identification. Native UV
// seams retain their original indices; exact coincident vertices are counted
// separately rather than silently welded into an invented anatomy.
inline bool summarizeHandGeometry(const std::vector<HandGeometryPoint>& points,
                                  const std::vector<HandGeometryWeight>& weights,
                                  const std::vector<unsigned>& indices,unsigned side,HandGeometrySummary& result) {
    if(side>1 || points.empty() || points.size()>100000 || points.size()!=weights.size()
       || indices.empty() || indices.size()>600000 || indices.size()%3)return false;
    const size_t count=points.size();
    std::vector<unsigned char> used(count,0),selected(count,0),slices(count,0);
    for(size_t i=0;i<indices.size();++i){if(indices[i]>=count)return false;used[indices[i]]=1;}
    HandGeometrySummary summary;
    std::map<HandGeometryPoint,size_t,HandGeometryPositionLess> positions;
    const float bands[]={.25f,.5f,.75f,.95f};
    for(size_t i=0;i<count;++i) {
        for(unsigned axis=0;axis<3;++axis)if(!handGeometryFinite(points[i].xyz[axis]))return false;
        const HandGeometryWeight& weight=weights[i];
        if(!handGeometryFinite(weight.total) || weight.total<=0)return false;
        for(unsigned hand=0;hand<2;++hand)if(!handGeometryFinite(weight.hand[hand]) || weight.hand[hand]<0
           || weight.hand[hand]>weight.total || !handGeometryFinite(weight.forearm[hand]) || weight.forearm[hand]<0
           || weight.forearm[hand]>weight.total)return false;
        if(!used[i])continue;
        ++summary.referenced;const float ratio=weight.hand[side]/weight.total;
        for(unsigned band=0;band<4;++band)if(ratio>=bands[band])++summary.weightBands[band];
        if(ratio<.5f)continue;
        selected[i]=1;++summary.selected;
        if(weight.forearm[side]>0)++summary.forearmBlended;
        if(!positions.insert(std::make_pair(points[i],i)).second)++summary.seamDuplicates;
        for(unsigned axis=0;axis<3;++axis){summary.minimum[axis]=std::min(summary.minimum[axis],points[i].xyz[axis]);summary.maximum[axis]=std::max(summary.maximum[axis],points[i].xyz[axis]);}
    }
    if(!summary.selected)return false;
    float span=0;
    for(unsigned axis=0;axis<3;++axis) {
        const double extent=double(summary.maximum[axis])-summary.minimum[axis];
        if(extent>FLT_MAX)return false;
        if(extent>span){span=float(extent);summary.sliceAxis=axis;}
    }
    for(size_t i=0;i<count;++i)if(selected[i]) {
        const double distance=double(points[i].xyz[summary.sliceAxis])-summary.minimum[summary.sliceAxis];
        slices[i]=span>0?static_cast<unsigned char>(std::min(size_t(7),size_t(distance/double(span)*8))):0;
        ++summary.sliceVertices[slices[i]];
    }
    HandGeometrySets connected(count),sliceConnected(count);
    std::map<std::pair<unsigned,unsigned>,size_t> edges;
    for(size_t i=0;i<indices.size();i+=3) {
        unsigned chosen=0;for(unsigned corner=0;corner<3;++corner)chosen+=selected[indices[i+corner]];
        if(chosen && chosen<3)++summary.mixedTriangles;
        if(chosen!=3)continue;
        const unsigned a=indices[i],b=indices[i+1],c=indices[i+2];
        if(a==b || b==c || c==a){++summary.degenerateTriangles;continue;}
        ++summary.triangles;
        for(unsigned corner=0;corner<3;++corner) {
            const unsigned from=indices[i+corner],to=indices[i+(corner+1)%3];
            connected.join(from,to);if(slices[from]==slices[to])sliceConnected.join(from,to);
            ++edges[std::make_pair(std::min(from,to),std::max(from,to))];
        }
    }
    for(std::map<std::pair<unsigned,unsigned>,size_t>::const_iterator i=edges.begin();i!=edges.end();++i) {
        if(i->second==1)++summary.boundaryEdges;else if(i->second>2)++summary.nonmanifoldEdges;
    }
    for(size_t i=0;i<count;++i)if(selected[i]) {
        if(connected.root(i)==i)++summary.components;
        if(sliceConnected.root(i)==i)++summary.sliceComponents[slices[i]];
    }
    result=summary;return true;
}
}
