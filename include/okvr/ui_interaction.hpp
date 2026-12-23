// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gear_mesh.hpp"
#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>
namespace okvr {
struct UiSurface {
    uint64_t id{1};
    uint64_t captureId{},interactionGroup{};
    Pose pose; // Local XY plane, +Z faces the viewer; poses are in meters.
    float widthMeters{1.2f},heightMeters{0.675f};
    unsigned widthPixels{1280},heightPixels{720};
    unsigned cropX{},cropY{},cropWidth{},cropHeight{};
    bool visible{true};
    Shape shape{Shape::Plane};
    CuffTaper taper;
    std::shared_ptr<const Mesh> mesh;
    std::shared_ptr<const GearBounds> bounds;
    struct Preview {float left{},top{},right{},bottom{},mode{};} preview;
    unsigned contactHand{}; // 1 left, 2 right, 0 for distance pointing.
    bool turningFlap{};
};
inline unsigned uiWidth(const UiSurface& s){return s.cropWidth?s.cropWidth:s.widthPixels;}
inline unsigned uiHeight(const UiSurface& s){return s.cropHeight?s.cropHeight:s.heightPixels;}
inline bool uiPoseValid(Pose p) {
    const auto q=p.orientation;
    const float norm=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
    return std::isfinite(p.position.x)&&std::isfinite(p.position.y)&&std::isfinite(p.position.z)&&std::isfinite(norm)&&std::abs(norm-1)<.002f;
}
inline bool uiSurfaceValid(const UiSurface& s) {
    return s.visible && uiPoseValid(s.pose)
        && s.taper.valid()
        && s.widthPixels>0 && s.heightPixels>0 && s.widthPixels<=32768 && s.heightPixels<=32768
        && s.cropX<s.widthPixels && s.cropY<s.heightPixels
        && uiWidth(s)<=s.widthPixels-s.cropX && uiHeight(s)<=s.heightPixels-s.cropY
        && std::isfinite(s.widthMeters) && std::isfinite(s.heightMeters) && s.widthMeters>0 && s.heightMeters>0;
}
inline float uiHit(const UiSurface& surface,Pose aim,bool includeShell=false) {
    if(!uiSurfaceValid(surface) || !uiPoseValid(aim))return -1;
    auto rotation=conjugate(surface.pose.orientation);
    auto origin=rotate(rotation,aim.position-surface.pose.position);
    auto direction=rotate(rotation,rotate(aim.orientation,{0,0,-1}));
    float u,v;
    if(surface.shape!=Shape::Plane)return gearRay(surface.shape,origin,direction,surface.widthMeters,surface.heightMeters,u,v,surface.taper,includeShell,nullptr,surface.mesh.get(),surface.bounds.get());
    if(origin.z<=0 || direction.z>=-.00001f)return -1;
    const float distance=-origin.z/direction.z;
    auto p=origin+direction*distance;
    return std::isfinite(distance) && distance<=10 && std::abs(p.x)<=surface.widthMeters*.5f && std::abs(p.y)<=surface.heightMeters*.5f?distance:-1;
}
struct UiPointerInput {
    Pose aim;
    bool active{},focused{},tracked{};
    uint32_t buttons{}; // Bit zero left, bit one right; physical action state.
    float scroll{},seconds{};
    // A controller handoff uses that controller's preceding physical sample.
    // A fresh press then works immediately without replaying an old held action.
    uint32_t previousButtons{};
    bool handoff{};
};
enum class UiEventKind { Move,Down,Up,Scroll };
struct UiEvent {UiEventKind kind;int x{},y{},value{};};
// The player's own arms, elbow to wrist to fingertips, and then whatever
// weapon is held, from end to end, in tracking space.
// Only they may cover an open book, slate or container: a shelf the reader
// happens to stand in must not cut the page in half.
struct UiArms {struct Arm {Vec3 elbow,wrist,tip;bool valid{};} arm[3];};
struct UiPointerResult {
    std::vector<UiEvent> events;
    bool hover{},captured{};
    int x{},y{};
    uint32_t held{};
    unsigned tab{};
};
class UiPointer {
public:
    UiPointerResult update(const UiSurface& surface,const UiPointerInput& input) {
        UiPointerResult out;
        auto emit=[&](UiEventKind kind,int value=0) {out.events.push_back({kind,x_,y_,value});};
        const uint32_t buttons=input.buttons&3;
        const bool enabled=input.active && input.focused && input.tracked && uiSurfaceValid(surface) && uiPoseValid(input.aim);
        // Never replay a held trigger on activation, focus recovery, or a new panel.
        const uint64_t group=surface.interactionGroup?surface.interactionGroup:surface.id;
        const bool handoff=input.handoff && group==surface_;
        if(!enabled || !enabled_ || group!=surface_ || handoff) {
            for(unsigned button=0;button<2;++button) if(held_&(1u<<button)) emit(UiEventKind::Up,button);
            held_=0;previous_=handoff && enabled?input.previousButtons&3:buttons;scrollRemainder_=0;
        }
        bool intersects=false,inside=false;
        if(enabled) {
            auto inverse=conjugate(surface.pose.orientation);
            Vec3 origin=rotate(inverse,input.aim.position-surface.pose.position);
            Vec3 direction=rotate(inverse,rotate(input.aim.orientation,{0,0,-1}));
            float u=0,v=0;
            if(surface.shape!=Shape::Plane) {
                inside=intersects=gearRay(surface.shape,origin,direction,surface.widthMeters,surface.heightMeters,u,v,surface.taper,false,&out.tab,surface.mesh.get(),surface.bounds.get())>0;
            } else if(origin.z>0 && direction.z<-0.00001f) {
                const float distance=-origin.z/direction.z;
                const auto point=origin+direction*distance;
                u=point.x/surface.widthMeters+.5f;v=.5f-point.y/surface.heightMeters;
                intersects=std::isfinite(u)&&std::isfinite(v)&&std::isfinite(distance)&&distance<=10;
                inside=intersects&&u>=0&&u<=1&&v>=0&&v<=1;
            }
            if(intersects && (inside||held_)) {
                    x_=int(surface.cropX)+std::min(int(uiWidth(surface))-1,int(std::clamp(u,0.f,1.f)*uiWidth(surface)));
                    y_=int(surface.cropY)+std::min(int(uiHeight(surface))-1,int(std::clamp(v,0.f,1.f)*uiHeight(surface)));
                    // A move precedes a press at the current ray hit, including
                    // when focus returns and the coordinate did not change.
                    emit(UiEventKind::Move);
            }
            const uint32_t released=held_&~buttons;
            for(unsigned button=0;button<2;++button) if(released&(1u<<button)) emit(UiEventKind::Up,button);
            held_&=buttons;
            const uint32_t pressed=buttons&~previous_;
            if(inside) for(unsigned button=0;button<2;++button) if(pressed&(1u<<button)) {held_|=1u<<button;emit(UiEventKind::Down,button);}
            if(inside && !held_ && std::isfinite(input.scroll) && std::isfinite(input.seconds)) {
                const float magnitude=std::abs(input.scroll);
                if(magnitude>.25f) {
                    const float amount=std::copysign(std::min(1.f,(magnitude-.25f)/.75f),input.scroll);
                    scrollRemainder_+=amount*6*std::clamp(input.seconds,0.f,.1f);
                    int ticks=int(scrollRemainder_);
                    if(ticks) {emit(UiEventKind::Scroll,ticks*120);scrollRemainder_-=ticks;}
                } else scrollRemainder_=0;
            } else scrollRemainder_=0;
        }
        enabled_=enabled;surface_=group;previous_=buttons;
        out.hover=inside;out.captured=held_!=0;out.held=held_;out.x=x_;out.y=y_;return out;
    }
private:
    uint64_t surface_{};
    uint32_t previous_{},held_{};
    int x_{},y_{};
    float scrollRemainder_{};
    bool enabled_{};
};
}
