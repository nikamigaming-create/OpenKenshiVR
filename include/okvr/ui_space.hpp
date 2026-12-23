// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "game_bridge.h"
#include "ui_interaction.hpp"
#include "wrist.hpp"
#include <map>
#include <set>
namespace okvr {
inline Pose uiPose(const OkvrPose& p){return {{p.position[0],p.position[1],p.position[2]},{p.orientation[0],p.orientation[1],p.orientation[2],p.orientation[3]}};}
inline Pose relativePose(Pose origin,Pose world,float scale=1) {
    const auto q=conjugate(origin.orientation);
    return {rotate(q,world.position-origin.position)*(1/scale),multiply(q,world.orientation)};
}
inline bool uiWristRenderGrip(const OkvrGameState& game,const OkvrFrameInput& input,unsigned hand,Pose& grip) {
    if(hand>=2 || game.size!=sizeof(game) || game.abi!=OKVR_GAME_ABI || input.size!=sizeof(input) || input.abi!=OKVR_GAME_ABI
        || !input.frameId || game.frameId!=input.frameId || !game.ready || !game.inGame || game.loading || !game.trackingOriginValid
        || !input.hands[hand].tracked)return false;
    Pose raw=uiPose(input.hands[hand].grip),reference=uiPose(game.handControllerWrist[hand]);
    Pose target=uiPose(game.handTarget[hand]),actual=uiPose(game.handActual[hand]);
    if(!uiPoseValid(raw) || !uiPoseValid(reference) || !uiPoseValid(target) || !uiPoseValid(actual))return false;
    // A native wrist and a controller grip have different calibrated axes.
    // Transfer the original controller calibration onto the actual wrist.
    // The final solver target may include a two-hand support adjustment.
    // Normalize the validated samples before using conjugate as the inverse.
    for(Pose* p:{&raw,&reference,&actual}) {
        auto& q=p->orientation;const float norm=std::sqrt(q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w);
        q={q.x/norm,q.y/norm,q.z/norm,q.w/norm};
    }
    grip=compose(actual,relativePose(reference,raw));
    return uiPoseValid(grip);
}
inline float uiDot(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline UiArms uiArms(const OkvrGameState& game,const OkvrFrameInput& input) {
    UiArms arms;
    for(unsigned side=0;side<2;++side) {
        auto& arm=arms.arm[side];
        Pose grip;
        const Pose elbow=uiPose(game.elbowActual[side]);
        if(!uiWristRenderGrip(game,input,side,grip) || !uiPoseValid(elbow))continue;
        arm.elbow=elbow.position;arm.wrist=uiPose(game.handActual[side]).position;
        arm.tip=arm.wrist+rotate(grip.orientation,{0,0,-.17f});
        arm.valid=true;
    }
    if(game.meleeShapeValid && game.trackingOriginValid && game.frameId==input.frameId && game.worldScale>0) {
        const Pose origin=uiPose(game.absoluteTrackingOrigin);
        const auto local=[&](const float (&p)[3]){return relativePose(origin,{{p[0],p[1],p[2]},{}},game.worldScale).position;};
        auto& held=arms.arm[2];
        held.elbow=local(game.meleeStart);held.wrist=local(game.meleeEnd);
        // The striking part alone leaves out the length next to the fist.
        held.tip=arms.arm[1].valid?arms.arm[1].wrist:held.elbow;
        const Vec3 span=held.wrist-held.elbow;
        held.valid=std::isfinite(uiDot(span,span)) && uiDot(span,span)<9.f;
    }
    return arms;
}
inline bool wristInView(Pose head,Pose panel,bool open) {
    if(!uiPoseValid(head) || !uiPoseValid(panel))return false;
    const Vec3 toEye=head.position-panel.position;
    const float distance=std::sqrt(uiDot(toEye,toEye));
    // Keep both sides and the connecting leather visible during a flip.
    return distance>.135f && distance<(open?1.f:.9f)
        && toEye.y<(open?.59f:.46f)
        && uiDot(toEye,rotate(head.orientation,{0,0,1}))>distance*(open?.46f:.63f);
}
inline Pose lowerWorkspace(Pose head,float x,float depth) {
    // Use heading once. Looking down at the belt should never spawn a
    // window in the floor, and head roll should not tip the desk.
    const Vec3 right=rotate(head.orientation,{1,0,0});
    const float half=.5f*std::atan2(-right.z,right.x);
    head.orientation={0,std::sin(half),0,std::cos(half)};
    return compose(head,{{x,-.47f,-.86f-depth},{-.247404f,0,0,.968912f}});
}
// Local +X runs along the forearm, +Z is the dial side. Transport
// controller roll onto the solved elbow axis, keeping both ends fitted.
inline bool cuffPose(const OkvrGameState& game,const OkvrFrameInput& input,unsigned side,UiSurface& surface) {
    Pose grip;
    if(!input.focused || !uiWristRenderGrip(game,input,side,grip))return false;
    const Pose elbow=uiPose(game.elbowActual[side]);
    if(!uiPoseValid(elbow))return false;
    const Vec3 wrist=uiPose(game.handActual[side]).position,arm=elbow.position-wrist;
    const float length=std::sqrt(uiDot(arm,arm));
    if(!(length>.12f && length<.65f))return false;
    // The measured skin centers lie at 7% and 85% of the forearm.
    // Missing landmarks (e.g. a non-human mesh) retain the bone taper.
    surface.taper={};
    surface.widthMeters=length*.71f;
    const auto& fit=game.cuffFit[side];
    Vec3 center=wrist+arm*.46f,axisVector=arm*(1.f/length);
    const auto offset=[&](unsigned i) {return Vec3{fit.offset[i][0],fit.offset[i][1],fit.offset[i][2]};};
    const Vec3 distal=offset(0),proximal=offset(1);
    const float wristScale=(fit.radius[0]+.0025f)/(surface.widthMeters*(.258f-.088f*.557f));
    const float elbowScale=(fit.radius[1]+.0025f)/(surface.widthMeters*(.258f+.088f*.557f));
    const bool measured=wristScale>.5f && wristScale<1.8f && elbowScale>.5f && elbowScale<1.8f &&
       uiDot(distal,distal)<length*length*.02f && uiDot(proximal,proximal)<length*length*.02f;
    if(measured) {
        const Vec3 span=arm*.78f+proximal-distal;
        const float spanLength=std::sqrt(uiDot(span,span));
        center=center+(distal+proximal)*.5f;
        axisVector=span*(1.f/spanLength);
    }
    // Neutral grips are thumb-up. The back of the native left hand
    // faces grip -X, the right +X. Keep the shared lettering upright
    // when either arm is held across the chest and turned palm-up.
    constexpr float h=.70710678f;
    Quat base=multiply(grip.orientation,{side?h:-h,0,h,0});
    const Vec3 from=rotate(base,{1,0,0}),to=axisVector*(side?1.f:-1.f);
    const Vec3 axis=gearCross(from,to);
    const float w=1+uiDot(from,to);
    Quat align;
    if(w<.001f) {
        Vec3 perp=gearCross(from,{0,1,0});
        float len=std::sqrt(uiDot(perp,perp));
        if(len<.001f){perp=gearCross(from,{0,0,1});len=std::sqrt(uiDot(perp,perp));}
        if(len<.001f)return false;
        align={perp.x/len,perp.y/len,perp.z/len,0};
    } else {
        const float f=1/std::sqrt(w*w+uiDot(axis,axis));
        align={axis.x*f,axis.y*f,axis.z*f,w*f};
    }
    surface.pose={center,multiply(align,base)};
    if(measured) {
        // Project each skin ellipse onto the local YZ plane. A turn of the
        // controller changes the dial angle, never the fitted arm silhouette.
        auto ellipse=[&](unsigned end,float scale) {
            const auto* c=fit.compression[end];
            const Vec3 local=rotate(conjugate(surface.pose.orientation),{c[0],c[1],c[2]});
            const float d=std::sqrt(local.y*local.y+local.z*local.z);
            if(!(d>.0001f && d<.46f*fit.radius[end]))return Vec3{scale,0,scale};
            const float k=scale/(d*(fit.radius[end]+.0025f));
            return Vec3{scale-k*local.y*local.y,-k*local.y*local.z,scale-k*local.z*local.z};
        };
        const Vec3 a=ellipse(0,wristScale),b=ellipse(1,elbowScale);
        surface.taper={(a+b)*.5f,(b-a)*((side?1.f:-1.f)/1.114f)};
    }
    surface.heightMeters=surface.widthMeters/2.25f;
    surface.shape=side?Shape::RightCuff:Shape::LeftCuff;
    return uiPoseValid(surface.pose);
}
inline Pose levelHead(Pose head) {
    const Vec3 right=rotate(head.orientation,{1,0,0});
    head.orientation=yaw(std::atan2(-right.z,right.x));return head;
}
// World pins use absolute game coordinates. Carried items use an XR-local
// pose so locomotion and snap turns bring them along without head locking.
class UiSpace {
public:
    struct Panel {
        UiSurface surface;
        Pose world,carriedPose;
        bool pulledVisible{},physical{},wrist{},wristPublished{},adornment{},dragImage{},book{},pack{},hud{},carried{},slate{},stock{};
        unsigned arm{};
        float zoom=1;
        uint64_t owner{};
        WristState art;
        std::shared_ptr<const PackLayout> layout;
        std::shared_ptr<const SlateLayout> sheet;
        bool custom()const{return wrist || book || physical || slate;}
        bool speech{};
        bool handheld()const{return book || physical || slate;}
        bool kit()const{return pack || stock;}
        unsigned grip()const{return book?unsigned(Guide):slate?unsigned(Board):pack?unsigned(OKVR_PACK):stock?unsigned(Counter):0;}
    };
    std::map<uint64_t,Panel> panels;
    UiPointerResult pointer;
    WristState wrist;
    UiSurface loose;
    bool pulse{};
    unsigned pulseHand{};
    bool carryChange{},carryOn{};
    uint64_t target{};
    int pointerHand=1;
    bool manipulating()const{return grabbed_!=0 || pull_!=0 || lift_.id!=0;}
    // Interaction uses fresh aim against the last rendered wrist surface.
    // Menu descriptors and the world origin precede native publication.
    void syncInteraction(const OkvrGameState& game,const OkvrFrameInput& input) {sync(game,input,true,false);}
    // Rendering uses the exact publication that produced the submitted image.
    // A missing solved wrist must not fall back to a previous or raw pose.
    void syncRender(const OkvrGameState& game,const OkvrFrameInput& input) {sync(game,input,false,true);}
private:
    void sync(const OkvrGameState& game,const OkvrFrameInput& input,bool create,bool renderPose) {
        armed_=game.weaponPresent!=0;
        if(renderPose)loose.visible=false;
        const bool world=game.inGame && !game.loading && game.trackingOriginValid;
        for(unsigned hand=0;hand<2;++hand) {
            auto& contact=contacts_[hand];
            if(!world || !input.active || !input.focused || !input.hands[hand].tracked ||
               contact.owner!=game.characterId)contact={};
            if(renderPose && world) {
                Pose grip;
                contact={};
                if(input.active && input.focused && uiWristRenderGrip(game,input,hand,grip)) {
                    // Keep the reach clamp and controller calibration of the
                    // hand actually seen in the last submitted pair of eyes.
                    contact={game.characterId,input.frameId,relativePose(uiPose(input.hands[hand].grip),grip)};
                }
            }
        }
        if(world!=world_){panels.clear();grabbed_=inspectingWrist_=0;target=0;++group_;world_=world;}
        origin_=world?uiPose(game.absoluteTrackingOrigin):Pose{};
        scale_=world?game.worldScale:1.f;
        if(!std::isfinite(scale_) || scale_<=0)scale_=1;
        if(!world){hudOpen_=bookOpen_=false;pressedKey_=pull_=0;page_=0;lift_={};}
        if(world && selected_!=game.characterId) {
            selected_=game.characterId;pull_=pressedKey_=0;bookOpen_=hudOpen_=false;lift_={};
            grabbed_=inspectingWrist_=target=0;panels.clear();++group_;
        }
        if(!world) {
            if(!panels.count(0) && create) {Panel p;p.surface.id=++serial_;p.surface.interactionGroup=group_;p.world=compose(uiPose(input.head),{{0,-.05f,-1.15f},{}});panels[0]=p;}
            if(panels.count(0)){auto& p=panels[0];p.surface.pose=p.world;p.surface.widthPixels=input.width;p.surface.heightPixels=input.height;p.surface.widthMeters=1.8f;p.surface.heightMeters=input.width?1.8f*input.height/input.width:1;p.surface.visible=true;}
            return;
        }
        std::set<uint64_t> live;
        unsigned opened=0;
        bool hasHud=false;
        for(unsigned i=0;i<std::min(game.uiSurfaceCount,OKVR_MAX_UI_SURFACES);++i)
            if(game.uiSurfaces[i].kind==OKVR_SURFACE_HUD)hasHud=true;
        if(!hasHud)hudOpen_=false;
        if(renderPose) {
            wrist=wristState(game,hudOpen_,hasHud);
            wristOwner_=game.characterKey;
        }
        bool gearAvailable=false,showChild=false,slateAvailable=false,trading=false;
        if(game.roster && okvr_pack::same(game.roster->owner,game.characterKey) && game.roster->revision) {
            if(!roster_ || roster_->revision!=game.roster->revision)roster_=std::make_shared<OkvrRosterState>(*game.roster);
        } else roster_.reset();
        for(unsigned i=0;i<std::min(game.uiSurfaceCount,OKVR_MAX_UI_SURFACES);++i) {
            if(game.uiSurfaces[i].kind==OKVR_SURFACE_BOOK)gearAvailable=true;
            if(game.uiSurfaces[i].kind==OKVR_SURFACE_SLATE)slateAvailable=game.slate && game.slate->mode;
            if(game.uiSurfaces[i].kind==OKVR_SURFACE_TRADE)trading=game.trade && game.trade->stock.sectionCount;
            if(game.uiSurfaces[i].kind==OKVR_SURFACE_PACK) {
                auto it=panels.find(game.uiSurfaces[i].id);
                showChild=it!=panels.end() && !it->second.physical;
            }
        }
        if(!trading)trade_.reset();
        else if(!trade_ || trade_->revision!=game.trade->stock.revision) {
            const auto& t=*game.trade;
            auto note=std::make_shared<TradeNote>();
            note->title.assign(t.title,strnlen(t.title,sizeof(t.title)));
            note->myMoney=t.myMoney;note->theirMoney=t.theirMoney;note->paid=t.paid!=0;
            note->serial=t.resultSerial;note->result=t.result;note->mode=t.resultMode;
            note->revision=t.stock.revision;note->offerRevision=t.offerRevision;
            note->price.assign(t.price,t.price+std::min(t.stock.itemCount,OKVR_PACK_ITEMS));
            if(game.pack)note->offer.assign(t.offer,t.offer+std::min(game.pack->itemCount,OKVR_PACK_ITEMS));
            trade_=note;
        }
        if(trading && !trading_ && gearAvailable) {
            // The two containers stand side by side, both turned to face you.
            bookOpen_=false;if(pull_==Guide)pull_=0;
            for(auto& item:panels)if(item.second.pack && !item.second.carried && pull_!=OKVR_PACK) {
                item.second.world=compose(origin_,beside(uiPose(input.head),-1),scale_);
                item.second.zoom=tradeZoom;
            }
        }
        trading_=trading;
        if(!gearAvailable){bookOpen_=false;lift_={};if(!slateAvailable || pull_!=Board)pull_=0;}
        if(!pull_)support_=0;
        if(!gearAvailable && (game.uiModal || game.uiDialogue || game.uiCharacterEditor || game.uiContext))hudOpen_=false;
        for(unsigned i=0;i<std::min(game.uiSurfaceCount,OKVR_MAX_UI_SURFACES);++i) {
            const auto& info=game.uiSurfaces[i];
            const bool book=info.kind==OKVR_SURFACE_BOOK,pack=info.kind==OKVR_SURFACE_PACK,stock=info.kind==OKVR_SURFACE_TRADE;
            if(stock && !trading)continue;
            if(info.kind==OKVR_SURFACE_BAG && !showChild)continue;
            const bool slate=info.kind==OKVR_SURFACE_SLATE,speech=info.kind==OKVR_SURFACE_SPEECH;
            const bool custom=info.kind==OKVR_SURFACE_WRIST || book || slate;
            // Its words are on the slate. The old window stays out of sight.
            if(info.kind==OKVR_SURFACE_REPLACED || (slate && !slateAvailable))continue;
            if(book && !bookOpen_)continue;
            if(info.kind==OKVR_SURFACE_HUD && !hudOpen_)continue;
            if(!info.id || (!custom && (info.x<0 || info.y<0 || info.width<=0 || info.height<=0
                || uint64_t(info.x)+uint64_t(info.width)>input.width || uint64_t(info.y)+uint64_t(info.height)>input.height)))continue;
            live.insert(info.id);
            auto found=panels.find(info.id);
            if(found==panels.end()) {
                if(!create)continue;
                Panel p;p.surface.id=info.id;p.surface.captureId=info.id;p.surface.interactionGroup=group_;
                // Preserve side-by-side native window placement at first open.
                const float x=custom?0.f:(float(info.x)+info.width*.5f)/input.width-.5f;
                const float depth=info.kind==OKVR_SURFACE_WINDOW?float(opened++)*.025f:0.f;
                const float raise=(info.kind==OKVR_SURFACE_WINDOW && hudOpen_)?.34f:0.f;
                p.world=compose(origin_,workspace(uiPose(input.head),x*1.3f,depth,raise),scale_);
                p.physical=pack || stock;
                if(pack || stock)pages_[stock]=0;
                if(pack || book)p.world=compose(origin_,workspace(uiPose(input.head),0,-.18f,.19f),scale_);
                // The strip of native readouts lies under an open journal.
                if(info.kind==OKVR_SURFACE_HUD && bookOpen_)p.world=compose(origin_,workspace(uiPose(input.head),0,-.16f,-.18f),scale_);
                // A full window asked for from the journal opens next to it.
                const bool leaf=info.kind==OKVR_SURFACE_WINDOW && bookOpen_ && !wrist.pack && !trading && uiPoseValid(uiPose(input.head));
                if(leaf) {
                    p.world=compose(origin_,beside(uiPose(input.head),1,.50f),scale_);
                    for(auto& item:panels)if(item.second.book && !item.second.carried && pull_!=Guide && grabbed_!=item.first)
                        item.second.world=compose(origin_,beside(uiPose(input.head),-1),scale_);
                }
                if((pack || stock) && trading){p.world=compose(origin_,beside(uiPose(input.head),stock?1.f:-1.f),scale_);p.zoom=tradeZoom;}
                // Below the face of whoever is speaking, tilted to the reader.
                if(slate)p.world=compose(origin_,workspace(uiPose(input.head),game.slate->mode==OKVR_SLATE_TALK?0.f:.12f,-.23f,.17f),scale_);
                found=panels.emplace(info.id,p).first;
                found->second.book=book;found->second.pack=pack;
                if((pack || book) && !trading && !(pull_ && pull_==found->second.grip()))seat(uiPose(input.head),info.id);
            }
            auto& p=found->second;p.wrist=info.kind==OKVR_SURFACE_WRIST;
            p.arm=info.id==OKVR_RIGHT_WRIST_ID?1:0;p.book=book;p.pack=pack;p.stock=stock;p.slate=slate;p.speech=speech;p.hud=info.kind==OKVR_SURFACE_HUD;
            p.dragImage=info.kind==OKVR_SURFACE_DRAG;
            p.adornment=info.kind==OKVR_SURFACE_ADORNMENT || p.dragImage;
            p.owner=p.dragImage?target:p.adornment?info.ownerId:0;
            auto& s=p.surface;s.widthPixels=input.width;s.heightPixels=input.height;
            s.cropX=info.x;s.cropY=info.y;s.cropWidth=info.width;s.cropHeight=info.height;
            if(!pack && !stock)p.physical=false;
            if(p.physical) {
                static const OkvrPackState empty{};
                const auto& state=stock?game.trade->stock:game.pack && okvr_pack::same(game.pack->owner,game.characterKey)?*game.pack:empty;
                unsigned& page=pages_[stock];
                if(lift_.id==info.id && (state.revision!=lift_.revision || !gearAvailable))lift_={};
                const int lifted=lift_.id==info.id?int(lift_.index):-1;
                if(!p.layout || p.layout->state.revision!=state.revision || p.layout->lifted!=lifted || p.layout->page!=page) {
                    p.layout=makePack(state,page,lifted,stock);
                    page=p.layout->page;
                }
                s.mesh=p.layout->mesh;s.bounds=p.layout->bounds;
            } else {s.mesh.reset();s.bounds.reset();s.preview={};s.contactHand=0;s.turningFlap=false;}

            if(slate && (!p.sheet || p.sheet->state.revision!=game.slate->revision)) {
                auto sheet=std::make_shared<SlateLayout>();
                sheet->state=*game.slate;
                p.sheet=std::move(sheet);
            }
            s.captureId=p.physical?(stock?OKVR_TRADE_ID:OKVR_PACK_ID):info.id;
            // Native widget drags may cross windows. Custom actions cannot
            // transfer a held button into an inventory or a different book.
            s.interactionGroup=p.custom()?s.captureId:group_;
            if(p.custom()) {
                s.widthPixels=p.physical?packWidth:slate?slateWidth:book?bookWidth:wristWidth;
                s.heightPixels=p.physical?packHeight:slate?slateHeight:book?bookHeight:wristHeight;
                s.cropX=s.cropY=s.cropWidth=s.cropHeight=0;
                if(renderPose) {
                    p.art=wrist;p.art.book=book;p.art.guide=bookOpen_;
                    if(book) {
                        p.art.roster=roster_;p.art.spread=spread_;
                        p.art.page=page_;p.art.arms=arms_;p.art.reach=reach_;p.art.height=height_;p.art.carried=p.carried;
                    }
                    if(slate)p.art.slate=p.sheet;
                    if(p.physical)p.art.trade=trade_;
                    p.art.inspect=inspectingWrist_==info.id;
                    if(target==info.id) {
                        if(!p.physical && pointer.hover && !pointer.tab)p.art.hover=slate?p.sheet->hit(pointer.x,pointer.y):book?bookHit(pointer.x,pointer.y,page_,p.art.membersShown()):wristHit(pointer.x,pointer.y);
                        p.art.down=pressedKey_;
                    }
                }
            }
            if(p.wrist) {
                if(renderPose) {
                    const bool solved=cuffPose(game,input,p.arm,s);
                    if(!solved)s.pose={};
                    // Looking away disarms the keys. Keep the physical band
                    // on a visible forearm as it drops out of reading range.
                    const Pose head=uiPose(input.head);
                    s.visible=solved && (arms_&(1u<<p.arm)) && uiPoseValid(head);
                    if(s.visible) {
                        const Vec3 local=relativePose(head,s.pose).position;
                        s.visible=uiDot(local,local)>.135f*.135f && local.z-.72f*s.widthMeters<-.03f;
                    }
                    p.wristPublished=s.visible && wristInView(head,s.pose,p.wristPublished);
                } else {
                    const auto& h=input.hands[p.arm];
                    if(!h.tracked || !uiPoseValid(uiPose(h.grip))){p.wristPublished=false;s.pose={};}
                    // Interaction sees only a previously presented control.
                    s.visible=p.wristPublished;
                }
                continue;
            }
            if(speech) {
                // Over the speaker, facing the listener, and as readable
                // across a square as across a table.
                const Vec3 eye=input.head.position[0]==input.head.position[0]?uiPose(input.head).position:Vec3{};
                Vec3 at=relativePose(origin_,{{info.anchor[0],info.anchor[1],info.anchor[2]},{}},scale_).position;
                const Vec3 way=at-eye;
                const float distance=std::sqrt(uiDot(way,way));
                s.shape=Shape::Plane;
                s.visible=std::isfinite(distance) && distance>.4f && distance<30.f && uiPoseValid(uiPose(input.head));
                if(!s.visible)continue;
                const float metres=.00085f*std::clamp(distance,1.2f,14.f)*1600.f/std::max(1u,input.width);
                s.widthMeters=metres*info.width;s.heightMeters=metres*info.height;
                at.y+=s.heightMeters*.5f;
                const float level=std::sqrt(way.x*way.x+way.z*way.z),pitch=.5f*std::atan2(way.y,std::max(level,.01f));
                s.pose={at,multiply(yaw(std::atan2(-way.x,-way.z)),{std::sin(pitch),0,0,std::cos(pitch)})};
                continue;
            }
            s.shape=p.physical?(stock?Shape::Case:Shape::Pack):book?Shape::Book:slate?Shape::Slate:Shape::Plane;
            const float base=book?.53f:slate?.50f:p.physical?.605f:std::min(std::clamp(float(info.width)/input.width*1.3f,.28f,1.3f),.82f*info.width/info.height);
            s.widthMeters=base*p.zoom;s.heightMeters=s.widthMeters*uiHeight(s)/uiWidth(s);
            s.pose=p.carried?p.carriedPose:relativePose(origin_,p.world,scale_);s.visible=true;
            const bool pulling=pull_ && pull_==p.grip();
            if(!pulling)p.pulledVisible=false;
            else if(!renderPose) {
                s.visible=p.pulledVisible;
                // Take the free hand's hit in the moving bag's frame.
                // Rendering will refine the grip with this frame's IK.
                Pose grip;
                if(support_==info.id && input.hands[pullHand_].squeeze>.65f &&
                    contactGrip(input,pullHand_,grip))s.pose=supportedPose(grip,s);
            }
            else {
                Pose grip;
                const Pose head=uiPose(input.head);
                s.visible=uiPoseValid(head) && uiWristRenderGrip(game,input,pullHand_,grip);
                if(s.visible && !support_){
                    const Vec3 hand=relativePose(levelHead(head),grip).position;
                    s.visible=hand.z<-.16f && uiDot(hand,hand)>.065f;
                }
                if(s.visible){
                    s.pose=supportedPose(grip,s);
                    const Vec3 eye=relativePose(s.pose,head).position;
                    // A grip at the shoulder can put the eye inside the canvas.
                    // Keep the last safe pin until the object clears the head.
                    s.visible=std::abs(eye.x)>s.widthMeters*.72f || std::abs(eye.y)>s.heightMeters*.8f
                        || eye.z>.18f || eye.z<-(.18f+.42f*s.widthMeters);
                    if(s.visible){p.world=compose(origin_,s.pose,scale_);p.carriedPose=s.pose;}
                }
                p.pulledVisible=s.visible;
            }
            if(p.physical) {
                s.visible=s.visible && gearAvailable;
                if(renderPose)packRender(p,game,input);
            }
        }
        for(auto i=panels.begin();i!=panels.end();)if(!live.count(i->first)){if(grabbed_==i->first)grabbed_=0;if(lift_.id==i->first)lift_={};if(inspectingWrist_==i->first)inspectingWrist_=0;i=panels.erase(i);}else ++i;
        if(support_ && !live.count(support_)){support_=pull_=0;lift_={};}
        for(auto& pair:panels)if(pair.second.adornment) {
            auto& p=pair.second;auto owner=panels.find(p.owner);p.surface.visible=owner!=panels.end() && owner->second.surface.visible;
            if(!p.surface.visible)continue;
            const auto& parent=owner->second.surface;auto& s=p.surface;
            if(owner->second.physical){p.surface.visible=false;continue;}
            const float factor=parent.widthMeters/uiWidth(parent);
            // Kenshi positions its drag icon from a desktop mouse sample.
            // Keep its actual pixels, but place them at the current VR hit.
            const float centerX=p.dragImage?float(pointer.x):float(s.cropX)+s.cropWidth*.5f;
            const float centerY=p.dragImage?float(pointer.y):float(s.cropY)+s.cropHeight*.5f;
            const float x=(centerX-parent.cropX-uiWidth(parent)*.5f)*factor;
            const float y=(uiHeight(parent)*.5f-(centerY-parent.cropY))*factor;
            s.pose=compose(parent.pose,{{x,y,.004f},{}});
            s.widthMeters=s.cropWidth*factor;s.heightMeters=s.cropHeight*factor;
        }
    }
public:
    void input(OkvrFrameInput& input,float seconds) {
        const bool enabled=input.active && input.focused;
        input.packMove=input.tradeMove={};input.packHeldMask=input.tradeMode=0;
        input.slateRevision=0;input.slateLine=input.slateDismiss=input.selectValid=input.speedRequest=0;input.selectMember={};
        if(!enabled)lift_={};
        input.uiResting=input.wristAction=input.wristWasOpen=input.gearHand=input.uiEventCount=0;
        pulse=carryChange=false;
        bool gripUsable[2]{},aimUsable[2]{},squeeze[2]{};uint32_t buttons[2]{};
        // Each hand recovers independently. An untracked zero is not a neutral
        // sample, including when the other controller currently owns the ray.
        for(unsigned i=0;i<2;++i) {
            const auto& h=input.hands[i];
            gripUsable[i]=h.tracked && uiPoseValid(uiPose(h.grip)) && std::isfinite(h.squeeze) && h.squeeze>=0 && h.squeeze<=1;
            aimUsable[i]=h.aimTracked && uiPoseValid(uiPose(h.aim));squeeze[i]=h.squeeze>.65f;
            if(!enabled || !gripUsable[i])gripReady_[i]=false;
            else if(!squeeze[i])gripReady_[i]=true;
            const uint32_t physical=(h.select || h.trigger>.6f?1u:0u)|(h.primary?2u:0u);
            if(!enabled || !aimUsable[i])buttonReady_[i]=0;
            else {
                buttonReady_[i]|=(~physical)&3u;
                if(!std::isfinite(h.trigger) || h.trigger<0 || h.trigger>1)buttonReady_[i]&=~1u;
            }
            buttons[i]=physical&buttonReady_[i];
        }
        const int oldHand=pointerHand;
        auto freshGrip=[&](unsigned i){
            return enabled && active_ && gripUsable[i] && gripReady_[i] && squeeze[i] && !gripHeld_[i];
        };
        if(pull_ && (!enabled || !gripUsable[pullHand_] || !squeeze[pullHand_])) {
            if(!enabled || !gripUsable[pullHand_])lift_={};
            support_=pull_=0;
        }
        // A loop can be caught from either side with a sideways controller.
        // Only the supporting hand is reserved. The other hand can still
        // turn pages and pack items while the bag is being steadied.
        auto support=[&](Panel& p,unsigned hand,Pose grip) {
            support_=p.surface.id;pullHand_=hand;pointerHand=1-hand;
            pull_=p.grip();
            supportOffset_=relativePose(compose(grip,{graspPoint(hand),{}}),p.surface.pose,p.surface.widthMeters);
            p.pulledVisible=true;target=0;pulse=true;pulseHand=hand;
        };
        if(!pointer.captured && !grabbed_ && !inspectingWrist_ && !pull_)for(unsigned i=0;i<2 && !pull_;++i) {
            Pose grip;
            if(!freshGrip(i) || !contactGrip(input,i,grip))continue;
            for(auto& pair:panels) {
                auto& p=pair.second;
                if(p.physical && nearLoop(p.surface,grip,i)){support(p,i,grip);break;}
            }
        }
        Pose rays[2]{uiPose(input.hands[0].aim),uiPose(input.hands[1].aim)};
        uint64_t hits[2]{};bool hit[2]{};float distances[2]{11,11};
        contactTarget_=0;
        if(enabled && !grabbed_ && !inspectingWrist_)for(unsigned hand=0;hand<2;++hand) {
            if(!gripUsable[hand] || !aimUsable[hand] || (pull_ && hand==pullHand_))continue;
            const bool direct=lift_.id && lift_.direct && hand==lift_.hand;
            if(!direct && (pointer.captured || squeeze[hand]))continue;
            Pose grip;
            if(!contactGrip(input,hand,grip))continue;
            const Vec3 tip=compose(grip,{graspPoint(hand),{}}).position;
            for(const auto& pair:panels) {
                const auto& p=pair.second;
                if(!p.physical || !p.layout || !p.surface.visible)continue;
                if(touchPack(p,tip,direct,rays[hand])) {
                    hits[hand]=pair.first;hit[hand]=true;
                    break;
                }
            }
        }
        const bool touching[2]{hit[0],hit[1]};
        for(unsigned hand=0;hand<2;++hand)if(enabled && aimUsable[hand])for(const auto& pair:panels) {
            // A direct grip can return only by contact. Never reinterpret a
            // withdrawn hand as a distance drop through a different section.
            if(touching[hand] || (lift_.id && lift_.direct && hand==lift_.hand))continue;
            if(pair.second.adornment || pair.second.speech)continue;
            // While somebody is waiting for an answer the cuffs only show.
            if(pair.second.wrist && (hand==pair.second.arm || panels.count(OKVR_SLATE_ID)))continue;
            if(pull_ && hand==pullHand_)continue;
            // Straps, the spine and rims occlude windows. A grip can
            // move a loose object by its shell. A trigger only hits ink,
            // widgets, or one of the colored index tabs.
            const float d=uiHit(pair.second.surface,uiPose(input.hands[hand].aim),true);
            if(d>=0 && d<distances[hand]){distances[hand]=d;hits[hand]=pair.first;hit[hand]=true;}
        }
        if(inspectingWrist_) {
            auto it=panels.find(inspectingWrist_);
            if(!enabled || it==panels.end() || !it->second.surface.visible || !it->second.wrist
                || !gripUsable[it->second.arm] || !aimUsable[1-it->second.arm] || !squeeze[it->second.arm])inspectingWrist_=0;
        }
        if(!pointer.captured && !grabbed_ && !inspectingWrist_ && !pull_)for(unsigned arm=0;arm<2;++arm) {
            const unsigned ray=1-arm;
            if(freshGrip(arm) && hit[ray] && panels.at(hits[ray]).wrist) {
                inspectingWrist_=hits[ray];pointerHand=ray;break;
            }
        }
        // Pull at the same-side shoulder for a pack or the sternum for a
        // guide. An already-held grip crossing a pocket is deliberately inert,
        // and so is a hand with a drawn weapon: its grip arms a swing, and a
        // backswing passes both places.
        if(!pointer.captured && !grabbed_ && !inspectingWrist_ && !pull_ && uiPoseValid(uiPose(input.head))
            && panels.count(OKVR_WRIST_ID) && panels.count(OKVR_RIGHT_WRIST_ID)) {
            for(unsigned i=0;i<2;++i)if(freshGrip(i) && !buttons[i] && !(i && armed_)) {
                const Vec3 p=relativePose(levelHead(uiPose(input.head)),compose(uiPose(input.hands[i].grip),{palmPoint(i),{}})).position;
                const float side=p.x*(i?1.f:-1.f);
                bool shoulder=side>.115f && side<.45f && p.z>-.09f && p.z<.27f && p.y>-.35f && p.y<.07f;
                bool chest=std::abs(p.x)<.175f && p.y>-.49f && p.y<-.19f && p.z>-.24f && p.z<-.09f;
                if(!shoulder && !chest)continue;
                if(chest && hit[i] && panels.at(hits[i]).book)continue;
                if(shoulder){
                    pages_[0]=0;
                    for(auto& item:panels)if(item.second.pack){item.second.physical=true;item.second.carried=false;}
                }
                if(shoulder && !wrist.pack){
                    input.wristAction=OKVR_PACK;input.gearHand=i;input.wristOwner=wristOwner_;
                }
                if(chest){
                    bookOpen_=true;
                    for(auto& item:panels)if(item.second.book)item.second.carried=false;
                }
                pull_=shoulder?unsigned(OKVR_PACK):unsigned(Guide);pullHand_=i;pointerHand=1-i;
                pulse=true;pulseHand=i;target=0;break;
            }
        }
        if(!pointer.captured && !grabbed_ && !inspectingWrist_ && !pull_) {
            if(hit[0] && (!hit[1] || buttons[0] || freshGrip(0) || (panels.at(hits[0]).wrist && !buttons[1])))pointerHand=0;
            else if(hit[1])pointerHand=1;
            if(hit[pointerHand] && freshGrip(pointerHand)) {
                auto& p=panels.at(hits[pointerHand]);
                Pose grip;
                if(p.handheld() && contactGrip(input,pointerHand,grip))support(p,pointerHand,grip);
            }
        }
        // Preserve cross-window drag within the native domain only.
        if(hit[pointerHand] && (!pointer.captured || (panels.count(target)
            && !panels.at(target).custom() && !panels.at(hits[pointerHand]).custom())))target=hits[pointerHand];
        const auto& hand=input.hands[pointerHand];
        auto adjust=[&](Panel& p,unsigned side) {
            if((buttons[side]&2) && !(buttonHeld_[side]&2)) {
                p.carried=!p.carried;carryChange=pulse=true;carryOn=p.carried;pulseHand=side;
            }
            const float y=input.hands[side].stickY;
            if(std::isfinite(y) && std::abs(y)>.3f && std::isfinite(seconds))
                p.zoom=std::clamp(p.zoom+std::clamp(seconds,0.f,.05f)*std::clamp(y,-1.f,1.f),.5f,2.5f);
        };
        if(pull_)for(auto& entry:panels) {
            auto& p=entry.second;
            if(p.pulledVisible && pull_==p.grip() && p.custom())adjust(p,pullHand_);
        }
        if(grabbed_) {
            if(!enabled || !gripUsable[pointerHand] || !squeeze[pointerHand] || !panels.count(grabbed_))grabbed_=0;
            else {
                auto& p=panels.at(grabbed_);
                p.surface.pose=compose(uiPose(hand.grip),grabOffset_);
                p.world=compose(origin_,p.surface.pose,scale_);p.carriedPose=p.surface.pose;
                adjust(p,pointerHand);
            }
        } else if(!pull_ && !inspectingWrist_ && freshGrip(pointerHand) && hit[pointerHand]
            && !pointer.captured && !panels.at(target).wrist && target!=0) {
            grabbed_=target;grabOffset_=relativePose(uiPose(hand.grip),panels.at(target).surface.pose);
        }
        UiSurface none;none.visible=false;
        auto found=panels.find(target);
        const auto& surface=found!=panels.end()?found->second.surface:none;
        const bool allowed=found==panels.end() || !found->second.wrist || unsigned(pointerHand)!=found->second.arm;
        // VR gear has no context click, so its hand keeps A and X free.
        if(found!=panels.end() && found->second.custom())buttons[pointerHand]&=1u;
        const Pose ray=rays[pointerHand];
        if(touching[pointerHand])contactTarget_=hits[pointerHand];
        pointer=router_.update(surface,{ray,enabled && !grabbed_ && allowed && !input.wristAction,input.focused!=0,aimUsable[pointerHand],buttons[pointerHand],hand.stickY,seconds,buttonHeld_[pointerHand],active_ && oldHand!=pointerHand});
        if(lift_.id && lift_.direct && !contactTarget_)pointer.hover=false;
        input.uiTargetId=input.wristAction?0:target;
        // Visibility only requests native pixels. Merely wearing the HUD or
        // leaving inventory open never captures locomotion.
        input.uiSurfaceVisible=1;
        input.uiInteractionActive=pointer.hover || pointer.captured || grabbed_ || inspectingWrist_ || pull_
            || (hit[pointerHand] && buttons[pointerHand]);
        const bool custom=found!=panels.end() && found->second.custom();
        input.uiResting=custom && pointer.hover && !pointer.captured && !grabbed_ && !inspectingWrist_ && !pull_ && !lift_.id && !buttons[pointerHand];
        if(!custom || !(pointer.held&1))pressedKey_=0;
        if(custom) {
            Panel& p=found->second;
            for(const auto& e:pointer.events)if(e.kind==UiEventKind::Down && !e.value) {
                if(p.book && pointer.tab){page_=pointer.tab-1;pulse=true;pulseHand=pointerHand;continue;}
                const unsigned key=p.physical?packHit(e.x,e.y,p.layout.get()):p.slate?p.sheet->hit(e.x,e.y):p.book?bookHit(e.x,e.y,page_,p.art.membersShown()):wristHit(e.x,e.y);
                if(!key || (key==OKVR_HUD && !wrist.hasHud))continue;
                pressedKey_=key;pulse=true;pulseHand=pointerHand;
                if(p.slate) {
                    input.slateRevision=p.sheet->state.revision;
                    if(key>OKVR_SLATE_LINES)input.slateDismiss=1;else input.slateLine=key;
                }
                else if(p.physical) {
                    if(key==Stow && p.stock){input.uiTargetId=OKVR_TRADE_ID;input.tradeMode=OKVR_TRADE_CLOSE;}
                    else if(key==Stow) {
                        input.uiTargetId=OKVR_PACK_ID;input.gearHand=1-pointerHand;
                        input.wristAction=OKVR_PACK;input.wristWasOpen=1;input.wristOwner=wristOwner_;
                        if(pull_==OKVR_PACK)pull_=0;
                    }
                    else if(key==Next && p.layout && p.layout->pages>1)pages_[p.stock]=(pages_[p.stock]+1)%p.layout->pages;
                    else if(key==Unpack){p.physical=false;if(pull_==p.grip())pull_=0;}
                    else if(key==Take)beginLift(p,hand,ray);
                }
                else if(key==OKVR_HUD)hudOpen_=!hudOpen_;
                else if(key==Guide || key==Stow){bookOpen_=!bookOpen_;if(pull_==Guide)pull_=0;}
                else if(key==Body)turnTo(BodyPage);
                else if(key==Squad)turnTo(SquadPage);
                else if(key==More) {
                    const unsigned all=roster_?std::min(roster_->memberCount,OKVR_SQUAD):0;
                    spread_=(spread_+1)*squadRows<all?spread_+1:0;
                }
                else if(key==Speed1 || key==Speed2 || key==Speed5)
                    input.speedRequest=key==Speed1?1:key==Speed2?2:5;
                else if(key>=Member) {
                    const unsigned index=spread_*squadRows+key-Member;
                    if(roster_ && index<std::min(roster_->memberCount,OKVR_SQUAD)) {
                        input.selectMember=roster_->members[index].key;input.selectValid=1;
                    }
                }
                else if(key==ArmLeft || key==ArmRight)arms_^=(key==ArmRight?2u:1u);
                else if(key==Carry) {
                    p.carried=!p.carried;p.carriedPose=p.surface.pose;p.world=compose(origin_,p.surface.pose,scale_);
                    carryChange=true;carryOn=p.carried;
                }
                else if(key==Reach || key==Height || key==Recall) {
                    if(key==Reach)reach_=(reach_+1)%3;
                    if(key==Height)height_=(height_+1)%3;
                    if(uiPoseValid(uiPose(input.head)))recall(uiPose(input.head));
                }
                else if(key==Previous || key==Next)page_=(page_+(key==Next?1:bookPages-1))%bookPages;
                else if(key<=OKVR_PAUSE) {
                    input.wristAction=key;input.wristOwner=wristOwner_;input.gearHand=1-pointerHand;
                    input.wristWasOpen=key==OKVR_PACK?wrist.pack:key==OKVR_STATS?wrist.stats:wrist.paused;
                }
            }
        } else if(!input.wristAction)for(const auto& e:pointer.events)if(input.uiEventCount<8) {
            if(wasCustom_ && e.kind==UiEventKind::Up)continue;
            const uint32_t kind=e.kind==UiEventKind::Down?OKVR_UI_DOWN:e.kind==UiEventKind::Up?OKVR_UI_UP:e.kind==UiEventKind::Scroll?OKVR_UI_SCROLL:OKVR_UI_MOVE;
            input.uiEvents[input.uiEventCount++]={kind,e.x,e.y,e.value};
        }
        // The left face button brings the journal's skill page to hand.
        const bool journal=enabled && input.hands[0].tracked && input.hands[0].secondary;
        if(!enabled || !input.hands[0].tracked)journalReady_=false;
        else if(!journal)journalReady_=true;
        else if(journalReady_) {
            journalReady_=false;
            if(!pointer.captured && !manipulating() && panels.count(OKVR_WRIST_ID))turnTo(SkillPage);
        }
        updateLift(input,hit[pointerHand]?hits[pointerHand]:0,seconds,ray);
        if(lift_.id)input.packHeldMask=1u<<lift_.hand;
        wasCustom_=custom;active_=enabled;for(unsigned i=0;i<2;++i) {
            gripHeld_[i]=squeeze[i];buttonHeld_[i]=buttons[i];
        }
    }
private:
    struct HandContact {uint64_t owner{},frame{};Pose correction;};
    HandContact contacts_[2];
    uint64_t contactTarget_{};
    static Vec3 graspPoint(unsigned hand) {return {hand?-.045f:.045f,.006f,-.12f};}
    bool contactGrip(const OkvrFrameInput& input,unsigned hand,Pose& grip)const {
        const auto& sample=contacts_[hand];
        if(!sample.frame || input.frameId<sample.frame || input.frameId-sample.frame>1 ||
            !input.hands[hand].tracked)return false;
        grip=compose(uiPose(input.hands[hand].grip),sample.correction);
        return uiPoseValid(grip);
    }
    static bool nearLoop(const UiSurface& s,Pose grip,unsigned hand) {
        if(!uiSurfaceValid(s))return false;
        const Vec3 palm=relativePose(s.pose,compose(grip,{graspPoint(hand),{}})).position;
        const float tolerance=.023f+35*s.widthMeters/packWidth;
        for(unsigned side=0;side<2;++side)for(int i=2;i<=14;++i) {
            const auto p=packLoop(side,i/16.f);
            const auto point=packPoint(p.x,p.y,p.z);
            const Vec3 d=palm-Vec3{point.x*s.widthMeters,point.y*s.heightMeters,point.z*s.widthMeters};
            if(uiDot(d,d)<tolerance*tolerance)return true;
        }
        return false;
    }
    Pose supportedPose(Pose grip,const UiSurface& surface)const {
        // Re-grasp at the current angle. A fresh shoulder or chest pull
        // instead seats the sewn loop or book edge in the solved hand.
        if(support_)return compose(compose(grip,{graspPoint(pullHand_),{}}),supportOffset_,surface.widthMeters);
        const float inward=pullHand_?-1.f:1.f;
        const Quat tilt={-.14944f,0,0,.98877f};
        const Vec3 handle=packHandle(pullHand_);
        const Vec3 anchor=surface.shape==Shape::Pack || surface.shape==Shape::Case?packPoint(handle.x,handle.y,handle.z):Vec3{-.5f*inward,0,0};
        const Vec3 pivot=rotate(tilt,{anchor.x*surface.widthMeters,anchor.y*surface.heightMeters,anchor.z*surface.widthMeters});
        return compose(grip,{{inward*.034f-pivot.x,-pivot.y,-.115f-pivot.z},tilt});
    }
    static bool touchPack(const Panel& p,Vec3 tip,bool holding,Pose& probe) {
        const auto& s=p.surface;
        if(!uiSurfaceValid(s) || !s.mesh)return false;
        // Project normal to each leaf at the pinch point. A short probe
        // crosses the finger pad, so the controller can face sideways.
        for(bool flap:{false,true}) {
            const Pose face=flap?compose(s.pose,{{(float(packSpine)/packWidth-.5f)*s.widthMeters,0,0},
                yaw(flapAngle)}):s.pose;
            const Vec3 at=rotate(conjugate(face.orientation),tip-face.position);
            const float reach=std::clamp(.1f*s.widthMeters,.045f,.14f);
            if(at.z<-.012f || at.z>reach)continue;
            const float front=std::max(.12f*s.widthMeters,at.z+.02f);
            auto aim=compose(face,{{at.x,at.y,front},{}});
            int u=0,v=0;
            if(!packProjection(s.pose,s.widthMeters,aim,flap,u,v))continue;
            if(!holding && p.layout->itemAt(u,v)<0)continue;
            const float hit=uiHit(s,aim);
            if(hit<0)continue;
            const float height=front-hit;
            // Only raised goods and real keeper bands start a touch lift.
            // The entire rectangular footprint remains valid for aiming.
            if(!holding && (height<.0001f || std::abs(at.z-height)>.017f))continue;
            probe=aim;
            return true;
        }
        return false;
    }
    // The source item stays in Kenshi until release. Only the render mesh
    // leaves its bay. Any new publication invalidates the entire gesture.
    struct Lift {
        uint64_t id{},revision{},over{};
        unsigned index{},hand{},sourcePage{};
        float turnTime{};
        bool turned{},direct{};
        float grabX{},grabY{},holdX{},holdY{},cell{};
        Vec3 contact;
        Quat relative;
        PackDrop drop;
    } lift_;
    bool beginLift(Panel& p,const OkvrHandInput& hand,Pose ray) {
        if(!p.layout || lift_.id || !hand.tracked || !hand.aimTracked)return false;
        const auto& layout=*p.layout;
        const int index=layout.itemAt(pointer.x,pointer.y);
        if(index<0)return false;
        const auto& item=layout.state.items[index];
        if(!item.compatible)return false;
        const auto& bay=*layout.at(pointer.x,pointer.y);
        const float pitch=float(bay.pitch);
        const auto& s=p.surface;
        const Pose grip=uiPose(hand.grip);
        if(!uiPoseValid(grip))return false;
        Lift drag;
        drag.id=s.id;drag.revision=layout.state.revision;drag.index=unsigned(index);drag.hand=pointerHand;
        drag.sourcePage=layout.page;
        drag.direct=contactTarget_==s.id;
        drag.holdX=(pointer.x-bay.bounds.x)/pitch-item.x;
        drag.holdY=(pointer.y-bay.bounds.y)/pitch-item.y;
        drag.cell=pitch*s.widthMeters/packWidth;
        const float hit=uiHit(s,ray);
        if(hit<0)return false;
        const bool flap=bay.bounds.x<packSpine;
        int u=pointer.x,v=pointer.y;
        packProjection(s.pose,s.widthMeters,ray,flap,u,v);
        drag.grabX=std::clamp((u-bay.bounds.x)/pitch-item.x,0.f,float(item.width));
        drag.grabY=std::clamp((v-bay.bounds.y)/pitch-item.y,0.f,float(item.height));
        drag.contact=relativePose(s.pose,compose(ray,{{0,0,-hit},{}}),s.widthMeters).position;
        Quat face=s.pose.orientation;
        if(flap)face=multiply(face,yaw(flapAngle));
        drag.relative=multiply(conjugate(grip.orientation),face);
        lift_=drag;
        return true;
    }
    static constexpr float turnDelay=.45f;
    void updateLift(OkvrFrameInput& input,uint64_t aimed,float seconds,Pose ray) {
        if(!lift_.id)return;
        const bool clearRay=aimed && aimed==target;
        const auto it=panels.find(lift_.id);
        const auto& hand=input.hands[lift_.hand];
        if(!input.active || !input.focused || it==panels.end() || !it->second.surface.visible ||
            !it->second.physical || !it->second.layout || it->second.layout->state.revision!=lift_.revision ||
            !hand.tracked || !hand.aimTracked || !uiPoseValid(uiPose(hand.aim)) || !uiPoseValid(uiPose(hand.grip)) ||
            !(hand.trigger>=0 && hand.trigger<=1) || hand.primary || target!=lift_.id ||
            unsigned(pointerHand)!=lift_.hand) {lift_={};return;}
        const auto& layout=*it->second.layout;
        const bool stock=it->second.stock;
        lift_.drop={};lift_.over=0;
        // Over the other container the goods change hands. Kenshi finds the
        // place, takes the price and decides whether anybody objects.
        const auto other=panels.find(aimed);
        if(other!=panels.end() && aimed!=lift_.id && other->second.physical && other->second.layout &&
            other->second.surface.visible && other->second.stock!=stock) {
            lift_.over=aimed;lift_.turnTime=0;lift_.turned=false;
            input.uiInteractionActive=1;
            if(pointer.held&1)return;
            if(!hand.select && hand.trigger<=.6f) {
                input.gearHand=lift_.hand;input.tradeMode=stock?OKVR_TRADE_TAKE:OKVR_TRADE_GIVE;
                input.tradeMove={lift_.revision,layout.state.items[lift_.index].key,lift_.index,0,0,0};
                pulse=true;pulseHand=lift_.hand;
            }
            lift_={};
            return;
        }
        // An equipped item needn't make a detour through a full inventory.
        // Turn the flap once per dwell and keep the source in native storage
        // until the user releases on a valid cell on either side.
        if(pointer.hover && clearRay && (pointer.held&1) && packHit(pointer.x,pointer.y,&layout)==Next) {
            if(!lift_.turned && std::isfinite(seconds)) {
                lift_.turnTime+=std::clamp(seconds,0.f,.05f);
                if(lift_.turnTime>=turnDelay) {
                    lift_.turned=true;
                    pages_[stock]=(layout.page+1)%layout.pages;
                    pulse=true;pulseHand=lift_.hand;
                }
            }
            input.uiInteractionActive=1;
            return;
        }
        lift_.turnTime=0;lift_.turned=false;
        if(pointer.hover && clearRay) {
            const auto& s=it->second.surface;
            int u=0,y=0;
            if(packProjection(s.pose,s.widthMeters,ray,pointer.x<packSpine,u,y))
                lift_.drop=layout.placement(lift_.index,u,y,lift_.grabX,lift_.grabY);
            // Removing a thick pile exposes fabric behind it. At an oblique
            // angle the very same ray can now hit another cell. Keep the
            // pickup registered to the original 3D contact for half a cell.
            const auto& item=layout.state.items[lift_.index];
            const Vec3 contact=compose(s.pose,{lift_.contact,{}},s.widthMeters).position;
            const Vec3 v=contact-ray.position,d=rotate(ray.orientation,{0,0,-1});
            const float along=uiDot(v,d);
            for(const auto& bay:layout.bays)if(lift_.sourcePage==layout.page && bay.section==item.section && along>0) {
                const float radius=.49f*bay.pitch*s.widthMeters/packWidth;
                if(uiDot(v-d*along,v-d*along)<radius*radius) {
                    lift_.drop={int(item.section),item.x,item.y,bay.rect(item.x,item.y,item.width,item.height),okvr_pack::Unchanged};
                }
            }
        }
        // Their goods can be put back, not sorted.
        if(stock && lift_.drop.section>=0)lift_.drop.fit=okvr_pack::Unchanged;
        input.uiInteractionActive=1;
        if(pointer.held&1)return;
        // A tracking cancellation can also generate Up. Require a neutral
        // physical trigger as well as a live unobstructed destination.
        if(!hand.select && hand.trigger<=.6f && okvr_pack::allowed(lift_.drop.fit)) {
            const auto& d=lift_.drop;
            input.gearHand=lift_.hand;
            input.packMove={lift_.revision,layout.state.items[lift_.index].key,lift_.index,unsigned(d.section),d.x,d.y};
            pulse=true;pulseHand=lift_.hand;
        }
        lift_={};
    }
    void packRender(Panel& p,const OkvrGameState& game,const OkvrFrameInput& input) {
        auto& s=p.surface;
        s.preview={};s.mesh=p.layout->mesh;
        s.contactHand=contactTarget_==s.id?1+pointerHand:0;
        s.turningFlap=false;
        auto& art=p.art;art.lining=p.layout;
        const auto& layout=*p.layout;
        const bool hover=target==s.id && pointer.hover;
        if(!s.visible)return;
        auto mark=[&](PackRect r,float mode) {
            s.preview={float(r.x),float(r.y),float(r.x+r.w),float(r.y+r.h),mode};
        };
        art.lot={};
        if(layout.stock && lift_.id && lift_.id!=s.id) {
            const auto from=panels.find(lift_.id);
            if(from!=panels.end() && from->second.layout && lift_.index<from->second.layout->state.itemCount) {
                const auto& item=from->second.layout->state.items[lift_.index];
                art.lot={item.name,item.width,item.height,item.quantity};
                if(trade_ && trade_->paid && trade_->offerRevision==lift_.revision && lift_.index<trade_->offer.size())
                    art.lot.price=trade_->offer[lift_.index];
            }
        }
        if(lift_.id && lift_.over==s.id) {
            art.receiving=true;
            if(!layout.bays.empty())mark(layout.bays.front().bounds,2);
            return;
        }
        if(lift_.id!=s.id || !layout.loose) {
            if(!hover)return;
            art.hover=packHit(pointer.x,pointer.y,&layout);
            art.item=layout.itemAt(pointer.x,pointer.y);
            if(art.item>=0) {
                const auto& item=layout.state.items[art.item];
                const auto& bay=*layout.at(pointer.x,pointer.y);
                mark(bay.rect(item.x,item.y,item.width,item.height),item.compatible?1.f:3.f);
            }
            return;
        }
        const PackDrop& d=lift_.drop;
        art.item=int(lift_.index);
        art.fit=lift_.over?okvr_pack::Fits:d.section<0?okvr_pack::InHand:d.fit;
        const auto& item=layout.state.items[lift_.index];
        Pose grip;
        if(!uiWristRenderGrip(game,input,lift_.hand,grip)){lift_={};return;}
        // A ray selects the destination. The picked point itself stays in
        // the solved palm even if the ray crosses a rim or leaves the bag.
        // The preview may change cell pitch, the hand-held object cannot.
        const float cell=lift_.cell;
        Pose pose=compose(grip,{graspPoint(lift_.hand),lift_.relative});
        if(lift_.turnTime>0 && !lift_.turned) {
            art.hover=Next;
            s.turningFlap=true;
            mark({363,1021,int(276*lift_.turnTime/turnDelay),9},1);
        } else if(d.section>=0) {
            mark(d.rect,okvr_pack::allowed(d.fit)?2.f:d.fit==okvr_pack::Unchanged?1.f:3.f);
        }
        pose.position=pose.position+rotate(pose.orientation,{(item.width*.5f-lift_.holdX)*cell,
            (lift_.holdY-item.height*.5f)*cell,-.38f*cell});
        loose={};
        loose.id=OKVR_ITEM_ID;loose.captureId=s.captureId;loose.shape=Shape::Item;loose.pose=pose;
        loose.mesh=layout.loose;loose.widthMeters=cell*item.width;loose.heightMeters=cell*item.height;
        loose.widthPixels=packWidth;loose.heightPixels=packHeight;
    }
    uint64_t selected_{};
    unsigned arms_=3,reach_=1,height_=1;
    Pose workspace(Pose head,float x,float depth,float raise=0)const {
        Pose result=lowerWorkspace(head,x,depth+.14f*(int(reach_)-1));
        result.position.y+=raise+.14f*(int(height_)-1);
        return result;
    }
    // Two open containers on an arc around the reader.
    static constexpr float tradeZoom=.86f;
    Pose beside(Pose head,float side,float angle=.43f)const {
        head=levelHead(head);
        head.orientation=multiply(head.orientation,yaw(-side*angle));
        return workspace(head,0,-.16f,.19f);
    }
    // Journal and pack each have a seat, journal on the left. Only something
    // left standing where the other one opens has to move over.
    void seat(Pose head,uint64_t opening) {
        const auto added=panels.find(opening);
        if(added==panels.end() || !uiPoseValid(head))return;
        for(auto& item:panels) {
            auto& other=item.second;
            if(item.first==opening || other.book==added->second.book || !(other.book || other.pack) || other.carried ||
               (pull_ && pull_==other.grip()) || grabbed_==item.first)continue;
            const float side=other.book?-1.f:1.f;
            const Pose next=beside(head,-side);
            const Vec3 apart=relativePose(origin_,other.world,scale_).position-next.position;
            added->second.world=compose(origin_,next,scale_);
            if(uiDot(apart,apart)<.55f*.55f)other.world=compose(origin_,beside(head,side),scale_);
        }
    }
    void turnTo(unsigned page) {
        bookOpen_=!(bookOpen_ && page_==page);
        page_=page;
        if(!bookOpen_ && pull_==Guide)pull_=0;
    }
    std::shared_ptr<const OkvrRosterState> roster_;
    unsigned spread_{};
    bool journalReady_{};
    bool hudOpen_{},bookOpen_{};
    bool armed_{};
    unsigned page_{},pages_[2]{},pull_{},pullHand_{};
    std::shared_ptr<const TradeNote> trade_;
    bool trading_{};
    uint64_t support_{};
    Pose supportOffset_;
    void recall(Pose head) {
        unsigned index=0;
        for(auto& pair:panels) {
            Panel& p=pair.second;
            if(p.wrist || p.adornment || p.slate || p.speech || !pair.first)continue;
            const float x=p.book || p.pack || index==0?0.f:((index&1)?-.5f:.5f);
            const bool gear=p.book || p.pack;
            if(p.kit() && trading_) {
                p.world=compose(origin_,beside(head,p.stock?1.f:-1.f),scale_);
                p.carried=false;p.zoom=tradeZoom;
                continue;
            }
            if(gear && bookOpen_ && wrist.pack) {
                p.world=compose(origin_,beside(head,p.book?-1.f:1.f),scale_);
                p.carried=false;p.zoom=1;
                continue;
            }
            const float raise=gear?.19f:p.hud && bookOpen_?-.18f:((!p.hud && hudOpen_)?.34f:0.f);
            p.world=compose(origin_,workspace(head,x,gear?-.18f:.025f*index,raise),scale_);
            if(!gear)++index;
            p.carried=false;p.zoom=1;
        }
    }
    unsigned pressedKey_{};
    OkvrObjectKey wristOwner_{};
    Pose origin_,grabOffset_;
    float scale_=1;
    uint64_t grabbed_{},inspectingWrist_{},serial_=1000000,group_=1000000;
    bool world_{},active_{},wasCustom_{},gripHeld_[2]{},gripReady_[2]{};
    uint32_t buttonHeld_[2]{},buttonReady_[2]{};
    UiPointer router_;
};
}
