// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <vector>
#include <ogre/OgreVector3.h>
#include "rig_hand_geometry_math.hpp"
namespace okvr_game {
// A virtual joint is inferred from the connected native digit branch. These
// values contain no asset indices or replacement geometry.
struct RigGripJoint {
    Ogre::Vector3 pivot,axis,normal,lateral;
    float length,maximumAngle,opposition,blendWidth;
    RigGripJoint():length(0),maximumAngle(0),opposition(0),blendWidth(0){}
};
struct RigGripVertex {int joint;float influence,slope;RigGripVertex():joint(-1),influence(0),slope(0){}};
struct RigGripAnatomy {
    std::vector<RigGripJoint> joints;
    std::vector<RigGripVertex> vertices;
    size_t welded;
    RigGripAnatomy():welded(0){}
};
inline bool gripFinite(const Ogre::Vector3& p){return handGeometryFinite(p.x)&&handGeometryFinite(p.y)&&handGeometryFinite(p.z);}
inline Ogre::Vector3 gripPoint(const HandGeometryPoint& p){return Ogre::Vector3(p.xyz[0],p.xyz[1],p.xyz[2]);}
inline Ogre::Vector3 gripTurn(const Ogre::Vector3& v,const Ogre::Vector3& axis,float angle) {
    return v*std::cos(angle)+axis.crossProduct(v)*std::sin(angle)+axis*(axis.dotProduct(v)*(1-std::cos(angle)));
}
inline bool deformRigGrip(const RigGripAnatomy& anatomy,size_t vertex,float amount,
                          const Ogre::Vector3& source,Ogre::Vector3& position,
                          const Ogre::Vector3* sourceDirection=0,Ogre::Vector3* direction=0,bool normalDirection=true) {
    if(vertex>=anatomy.vertices.size() || !handGeometryFinite(amount) || amount<0 || amount>1 || !gripFinite(source))return false;
    const RigGripVertex& binding=anatomy.vertices[vertex];
    if(binding.joint<0 || amount==0){position=source;if(sourceDirection&&direction)*direction=*sourceDirection;return true;}
    if(size_t(binding.joint)>=anatomy.joints.size() || !handGeometryFinite(binding.influence) || binding.influence<0 || binding.influence>1 || !handGeometryFinite(binding.slope) || binding.slope<0)return false;
    const RigGripJoint& joint=anatomy.joints[binding.joint];
    const float bend=amount*binding.influence*joint.maximumAngle,oppose=amount*binding.influence*joint.opposition;
    Ogre::Vector3 relative=source-joint.pivot;
    relative=gripTurn(relative,joint.normal,oppose);
    const Ogre::Vector3 opposed=relative;
    relative=gripTurn(relative,joint.lateral,-bend);
    const Ogre::Vector3 changed=joint.pivot+relative;if(!gripFinite(changed))return false;
    if(sourceDirection&&direction) {
        if(!gripFinite(*sourceDirection))return false;
        Ogre::Vector3 changedDirection=gripTurn(gripTurn(*sourceDirection,joint.normal,oppose),joint.lateral,-bend);
        // J = R + u * axis^T, where u is the spatial derivative of the
        // rotation. Tangents use J; normals use inverse-transpose J. Merely
        // rotating both would shade the blended knuckle incorrectly.
        const Ogre::Vector3 u=(joint.lateral.crossProduct(relative)*-joint.maximumAngle
            +gripTurn(joint.normal.crossProduct(opposed),joint.lateral,-bend)*joint.opposition)*(amount*binding.slope);
        const Ogre::Vector3 rotatedAxis=gripTurn(gripTurn(joint.axis,joint.normal,oppose),joint.lateral,-bend);
        const float determinant=1+rotatedAxis.dotProduct(u);
        if(!handGeometryFinite(determinant) || determinant<=.1f)return false;
        if(normalDirection)changedDirection-=rotatedAxis*(u.dotProduct(changedDirection)/determinant);
        else changedDirection+=u*joint.axis.dotProduct(*sourceDirection);
        const float oldLength=sourceDirection->length(),newLength=changedDirection.normalise();
        // Some authored degenerate UV corners carry a zero tangent/binormal.
        // Preserve that native value; inventing a basis would change shading.
        if(!normalDirection && oldLength==0){*direction=*sourceDirection;position=changed;return true;}
        if(!handGeometryFinite(oldLength) || newLength<1e-6f || !gripFinite(changedDirection))return false;
        *direction=changedDirection*oldLength;
    }
    position=changed;return true;
}
namespace grip_detail {
struct TipOrder {
    const std::vector<float>* distance;
    explicit TipOrder(const std::vector<float>& d):distance(&d){}
    bool operator()(size_t a,size_t b)const{return (*distance)[a]>(*distance)[b] || ((*distance)[a]==(*distance)[b]&&a<b);}
};
struct Branch {float cut;std::vector<size_t> points;};
inline size_t root(std::vector<size_t>& parent,size_t at){while(parent[at]!=at){parent[at]=parent[parent[at]];at=parent[at];}return at;}
}
// Infer exactly five connected terminal branches from the native hand skin
// region, after welding coincident seam copies for analysis only. Every output
// remains indexed to the original, unchanged native topology.
inline bool buildRigGripAnatomy(const std::vector<HandGeometryPoint>& points,
                               const std::vector<HandGeometryWeight>& weights,
                               const std::vector<unsigned>& indices,unsigned side,
                               const Ogre::Vector3& wrist,const Ogre::Vector3& distalInput,
                               const Ogre::Vector3& palmInput,RigGripAnatomy& result) {
    if(side>1 || points.size()!=weights.size() || points.empty() || points.size()>100000 || indices.empty() || indices.size()>600000 || indices.size()%3
       || !gripFinite(wrist) || !gripFinite(distalInput) || !gripFinite(palmInput))return false;
    Ogre::Vector3 distal=distalInput,palm=palmInput;
    if(distal.normalise()<1e-6f)return false;palm-=distal*distal.dotProduct(palm);
    if(palm.normalise()<1e-6f)return false;const Ogre::Vector3 lateral=palm.crossProduct(distal);
    std::map<HandGeometryPoint,size_t,HandGeometryPositionLess> welded;
    std::vector<int> remap(points.size(),-1);std::vector<Ogre::Vector3> unique;
    std::vector<float> distance;
    for(size_t i=0;i<points.size();++i) {
        if(!gripFinite(gripPoint(points[i])) || !handGeometryFinite(weights[i].total) || weights[i].total<=0
           || !handGeometryFinite(weights[i].hand[side]) || weights[i].hand[side]<0 || weights[i].hand[side]>weights[i].total)return false;
        if(weights[i].hand[side]<.5f*weights[i].total)continue;
        std::map<HandGeometryPoint,size_t,HandGeometryPositionLess>::iterator found=welded.find(points[i]);
        if(found==welded.end()) {
            const size_t id=unique.size();welded[points[i]]=id;unique.push_back(gripPoint(points[i]));distance.push_back((unique.back()-wrist).dotProduct(distal));remap[i]=int(id);
        } else remap[i]=int(found->second);
    }
    if(unique.size()<60 || unique.size()>4000)return false;
    const float lower=*std::min_element(distance.begin(),distance.end()),upper=*std::max_element(distance.begin(),distance.end()),span=upper-lower;
    if(!handGeometryFinite(span) || span<1e-5f)return false;
    std::vector<std::set<size_t> > neighbors(unique.size());
    for(size_t i=0;i<indices.size();i+=3) {
        for(unsigned k=0;k<3;++k)if(indices[i+k]>=points.size())return false;
        if(remap[indices[i]]<0 || remap[indices[i+1]]<0 || remap[indices[i+2]]<0)continue;
        for(unsigned k=0;k<3;++k){const size_t a=remap[indices[i+k]],b=remap[indices[i+(k+1)%3]];if(a!=b){neighbors[a].insert(b);neighbors[b].insert(a);}}
    }
    std::vector<size_t> order(unique.size()),parent(unique.size());std::vector<bool> active(unique.size(),false);
    std::vector<float> birth=distance;std::vector<std::vector<size_t> > members(unique.size());
    for(size_t i=0;i<order.size();++i)order[i]=parent[i]=i;
    std::sort(order.begin(),order.end(),grip_detail::TipOrder(distance));
    std::vector<grip_detail::Branch> branches;std::vector<bool> claimed(unique.size(),false);
    for(size_t o=0;o<order.size();++o) {
        const size_t i=order[o];active[i]=true;members[i].push_back(i);
        for(std::set<size_t>::const_iterator j=neighbors[i].begin();j!=neighbors[i].end();++j)if(active[*j]) {
            size_t a=grip_detail::root(parent,i),b=grip_detail::root(parent,*j);if(a==b)continue;
            if(birth[a]<birth[b] || (birth[a]==birth[b]&&a>b))std::swap(a,b);
            if(birth[b]-distance[i]>.1f*span){
                grip_detail::Branch branch;branch.cut=distance[i];
                // Several digit roots can meet at the same web height. Keep
                // their terminal regions disjoint regardless of edge order.
                for(size_t k=0;k<members[b].size();++k){const size_t v=members[b][k];if(!claimed[v] && distance[v]>branch.cut){branch.points.push_back(v);claimed[v]=true;}}
                if(branch.points.empty())return false;branches.push_back(branch);if(branches.size()>4)return false;
            }
            parent[b]=a;members[a].insert(members[a].end(),members[b].begin(),members[b].end());members[b].clear();
        }
    }
    if(branches.size()!=4)return false;
    for(size_t i=1;i<parent.size();++i)if(grip_detail::root(parent,i)!=grip_detail::root(parent,0))return false;
    std::vector<int> belongs(unique.size(),-1);float lastCut=-FLT_MAX;
    for(size_t d=0;d<branches.size();++d) {
        lastCut=std::max(lastCut,branches[d].cut);
        for(size_t j=0;j<branches[d].points.size();++j){const size_t i=branches[d].points[j];if(belongs[i]>=0)return false;belongs[i]=int(d);}
    }
    grip_detail::Branch longest;longest.cut=lastCut;
    for(size_t i=0;i<unique.size();++i)if(belongs[i]<0 && distance[i]>lastCut){belongs[i]=4;longest.points.push_back(i);}
    branches.push_back(longest);
    RigGripAnatomy anatomy;anatomy.welded=unique.size();anatomy.vertices.resize(points.size());
    size_t thumb=0;for(size_t d=1;d<5;++d)if(branches[d].cut<branches[thumb].cut)thumb=d;
    // The thumb must branch clearly closer to the wrist than the fingers.
    for(size_t d=0;d<5;++d)if(d!=thumb && branches[d].cut-branches[thumb].cut<.1f*span)return false;
    for(size_t d=0;d<5;++d) {
        std::vector<size_t>& ids=branches[d].points;if(ids.size()<12 || ids.size()>400)return false;
        std::vector<size_t> boundary;
        for(size_t j=0;j<ids.size();++j)for(std::set<size_t>::const_iterator n=neighbors[ids[j]].begin();n!=neighbors[ids[j]].end();++n)
            if(belongs[*n]!=int(d)){boundary.push_back(ids[j]);break;}
        if(boundary.size()<3 || boundary.size()>32)return false;
        RigGripJoint joint;joint.pivot=Ogre::Vector3::ZERO;joint.normal=palm;
        for(size_t j=0;j<boundary.size();++j)joint.pivot+=unique[boundary[j]];joint.pivot/=float(boundary.size());
        std::sort(ids.begin(),ids.end(),grip_detail::TipOrder(distance));Ogre::Vector3 tip=Ogre::Vector3::ZERO;
        for(unsigned j=0;j<4;++j)tip+=unique[ids[j]];tip/=4.f;
        joint.axis=tip-joint.pivot;joint.axis-=palm*joint.axis.dotProduct(palm);if(joint.axis.normalise()<1e-6f || joint.axis.dotProduct(distal)<.65f)return false;
        joint.lateral=palm.crossProduct(joint.axis);
        float proximal=FLT_MAX;for(size_t j=0;j<boundary.size();++j)proximal=std::min(proximal,(unique[boundary[j]]-joint.pivot).dotProduct(joint.axis));
        joint.pivot+=joint.axis*proximal;
        for(size_t j=0;j<ids.size();++j)joint.length=std::max(joint.length,(unique[ids[j]]-joint.pivot).dotProduct(joint.axis));
        if(joint.length<.1f*span || joint.length>.6f*span)return false;
        // Limited MCP flexion adds closure to the authored, already curved
        // digits. Thumb opposition is toward the other measured branches.
        joint.maximumAngle=d==thumb?.65f:1.05f;
        joint.opposition=d==thumb?-.8f*(((joint.pivot-wrist).dotProduct(lateral)>0)?1.f:-1.f):0;
        // Widen the source-derived proximal transition until its Jacobian
        // remains positive for every source vertex across the full curl range.
        // In this orthonormal basis det(J)=1-a*slope*(bend*cos(opposition*a*w)*n
        // +opposition*l). Bound cos over a,w in [0,1], not a few sampled poses.
        joint.blendWidth=joint.length*.22f;bool safe=false;
        for(unsigned attempt=0;attempt<40 && joint.blendWidth<=joint.length*4;++attempt) {
            safe=true;
            for(size_t j=0;j<ids.size();++j) {
                const Ogre::Vector3 delta=unique[ids[j]]-joint.pivot;
                const float fraction=std::max(0.f,std::min(1.f,delta.dotProduct(joint.axis)/joint.blendWidth));
                const float slope=6*fraction*(1-fraction)/joint.blendWidth,n=delta.dotProduct(palm),l=delta.dotProduct(joint.lateral);
                const float bound=std::max(0.f,joint.maximumAngle*n*(n>=0?1.f:std::cos(std::fabs(joint.opposition)))+joint.opposition*l);
                if(slope*bound>.85f){safe=false;break;}
            }
            if(safe)break;joint.blendWidth*=1.15f;
        }
        if(!safe)return false;
        anatomy.joints.push_back(joint);
    }
    for(size_t i=0;i<points.size();++i)if(remap[i]>=0 && belongs[remap[i]]>=0) {
        const int d=belongs[remap[i]];if(weights[i].hand[side]<.95f*weights[i].total)return false;
        const RigGripJoint& joint=anatomy.joints[d];const float t=(gripPoint(points[i])-joint.pivot).dotProduct(joint.axis);
        const float width=joint.blendWidth,fraction=std::max(0.f,std::min(1.f,t/width));
        anatomy.vertices[i].joint=d;anatomy.vertices[i].influence=fraction*fraction*(3-2*fraction);
        anatomy.vertices[i].slope=6*fraction*(1-fraction)/width;
    }
    result=anatomy;return true;
}
}
