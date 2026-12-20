// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/ui_interaction.hpp"
#include "okvr/ui_space.hpp"
#include "../src/game/ui_input.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace okvr;
namespace {
void require(bool pass,const char* message) {if(!pass) throw std::runtime_error(message);}
int count(const UiPointerResult& r,UiEventKind kind,int value=-1) {int n=0;for(const auto& e:r.events) if(e.kind==kind && (value<0 || e.value==value)) ++n;return n;}
void assign(OkvrPose& out,Pose p) {
    out.position[0]=p.position.x;out.position[1]=p.position.y;out.position[2]=p.position.z;
    out.orientation[0]=p.orientation.x;out.orientation[1]=p.orientation.y;out.orientation[2]=p.orientation.z;out.orientation[3]=p.orientation.w;
}
bool near(Vec3 a,Vec3 b) {return std::abs(a.x-b.x)<.0001f && std::abs(a.y-b.y)<.0001f && std::abs(a.z-b.z)<.0001f;}
void requirePose(Pose actual,Pose expected,const char* message) {
    require(near(actual.position,expected.position) && near(rotate(actual.orientation,{1,0,0}),rotate(expected.orientation,{1,0,0}))
        && near(rotate(actual.orientation,{0,1,0}),rotate(expected.orientation,{0,1,0})),message);
}
void publishRawWrist(UiSpace& space,OkvrGameState& game,OkvrFrameInput& input) {
    game.frameId=++input.frameId;
    game.handControllerWrist[0]=game.handTarget[0]=game.handActual[0]=input.hands[0].grip;
    assign(game.elbowActual[0],compose(uiPose(input.hands[0].grip),{{0,0,.3f},{}}));
    space.syncRender(game,input);
}
void wristRenderPublication() {
    UiSpace space;OkvrGameState game{};OkvrFrameInput input{};
    game.size=sizeof(game);game.abi=OKVR_GAME_ABI;game.frameId=31;game.ready=game.inGame=game.trackingOriginValid=1;game.worldScale=8.55f;
    assign(game.absoluteTrackingOrigin,{{1000,20,-300},yaw(.8f)});
    game.uiSurfaceCount=2;game.uiSurfaces[0]={17,OKVR_SURFACE_WRIST,0,550,1280,170,"HUD"};
    game.uiSurfaces[1]={18,OKVR_SURFACE_WINDOW,200,100,400,500,"Inventory"};
    input.size=sizeof(input);input.abi=OKVR_GAME_ABI;input.frameId=game.frameId;
    input.width=1280;input.height=720;input.active=input.focused=1;input.head.orientation[3]=1;
    input.hands[0].tracked=1;
    const Pose raw{{-.3f,1.2f,-.4f},yaw(.7f)},mount{{0,0,.138f},{-.70710678f,0,.70710678f,0}};
    // The native wrist's bind calibration differs from the controller axes.
    // Equal target/actual wrist poses must preserve the existing grip mount.
    const Pose target=compose(raw,{{},{-.70710678f,0,0,.70710678f}});
    assign(input.hands[0].grip,raw);assign(game.handControllerWrist[0],target);assign(game.handTarget[0],target);assign(game.handActual[0],target);
    assign(game.elbowActual[0],compose(raw,{{0,0,.3f},{}}));
    assign(input.head,compose(compose(raw,mount),{{0,0,.4f},{}}));
    space.syncInteraction(game,input);
    require(!space.panels.at(17).surface.visible,"A new wrist panel must not accept interaction before any rendered publication");
    space.syncRender(game,input);
    require(space.panels.at(17).surface.visible,"A valid same-frame solved wrist must render even without handsReady");
    const auto rawMount=compose(raw,mount);
    requirePose(space.panels.at(17).surface.pose,rawMount,"A matching native wrist must not reinterpret the mount in bone axes or world units");

    const Vec3 clamp{.2f,-.1f,.12f};Pose actual=target;actual.position=actual.position+clamp;
    assign(game.handActual[0],actual);assign(game.elbowActual[0],{uiPose(game.elbowActual[0]).position+clamp,{}});game.handReachClamp[0]=.25f;game.handsReady=0;
    space.syncRender(game,input);
    require(space.panels.at(17).surface.visible,"Reach-clamped publication must attach to the actual arm rather than hide by handsReady");
    requirePose(space.panels.at(17).surface.pose,{rawMount.position+clamp,rawMount.orientation},"Reach clamping must translate the calibrated wrist HUD onto the solved native arm");

    // A two-hand support target intentionally differs from the original
    // calibrated wrist. An exact solve (actual==target) must retain that shift.
    Pose supportTarget=target;supportTarget.position=supportTarget.position+Vec3{-.08f,.03f,.1f};
    const auto delta=yaw(1.5707963268f);supportTarget.orientation=multiply(delta,target.orientation);
    actual=supportTarget;game.supportGripReady=1;
    assign(game.handTarget[0],supportTarget);assign(game.handActual[0],actual);
    assign(game.elbowActual[0],{actual.position+rotate(multiply(delta,raw.orientation),{0,0,.3f}),{}});
    space.syncRender(game,input);
    const Pose supported{actual.position+rotate(delta,rawMount.position-target.position),multiply(delta,rawMount.orientation)};
    requirePose(space.panels.at(17).surface.pose,supported,"An exact support-grip solve must move and rotate the HUD onto the actual wrist using its original calibration");
    actual.position=actual.position+clamp;assign(game.handActual[0],actual);
    assign(game.elbowActual[0],{actual.position+rotate(multiply(delta,raw.orientation),{0,0,.3f}),{}});
    space.syncRender(game,input);
    const Pose corrected{supported.position+clamp,supported.orientation};
    requirePose(space.panels.at(17).surface.pose,corrected,"Reach clamping after support adjustment must preserve the supported calibrated HUD mount");
    const auto validGame=game;
    const auto validInput=input;
    auto hidden=[&](const OkvrGameState& source,const OkvrFrameInput& sample,const char* message) {
        space.syncRender(source,sample);
        require(!space.panels.count(17) || !space.panels.at(17).surface.visible,message);
        if(space.panels.count(17))requirePose(space.panels.at(17).surface.pose,Pose{},"Rejected wrist publication must clear its preceding mounted pose");
    };
    input.frameId++;
    input.hands[0].grip.position[0]+=.5f;
    space.syncInteraction(game,input);
    require(space.panels.at(17).surface.visible,"Fresh interaction must retain the last visibly published wrist with prior menu state");
    requirePose(space.panels.at(17).surface.pose,corrected,"Fresh left grip motion cannot move the interactive surface away from its rendered wrist");
    input.hands[1].tracked=input.hands[1].aimTracked=1;input.hands[1].grip.orientation[3]=1;
    assign(input.hands[1].aim,compose(corrected,{{0,0,.3f},{}}));
    space.input(input,.011f);space.input(input,.011f);input.hands[1].trigger=1;space.input(input,.011f);
    require(space.pointer.captured && input.uiTargetId==17 && std::abs(space.pointer.x-480)<=1 && std::abs(space.pointer.y-216)<=1
        && count(space.pointer,UiEventKind::Down,0)==1,"Fresh right aim must click the visible clamped HUD at its own center");
    input.hands[1].trigger=0;space.input(input,.011f);
    const auto invisibleRawAim=compose(compose(uiPose(input.hands[0].grip),mount),{{0,0,.3f},{}});
    require(uiHit(space.panels.at(17).surface,invisibleRawAim)<0,"The raw-grip fixture must point outside the visibly clamped HUD");
    assign(input.hands[1].aim,invisibleRawAim);space.input(input,.011f);input.hands[1].trigger=1;space.input(input,.011f);
    require(!space.pointer.captured && !count(space.pointer,UiEventKind::Down),"The invisible raw-mounted HUD position must not receive a click");
    hidden(game,input,"Fresh interaction sync cannot authorize a stale wrist for render");
    require(space.panels.at(18).surface.visible,"Missing wrist lineage must not hide an independently anchored native window");
    space.syncInteraction(game,input);space.input(input,.011f);
    require(!space.panels.at(17).surface.visible && !space.pointer.captured,"Failed render publication must disable wrist interaction until a valid render recovers");
    game=validGame;input=validInput;space.syncRender(game,input);
    requirePose(space.panels.at(17).surface.pose,corrected,"A matching publication must recover the wrist after a missing frame");
    for(unsigned source=0;source<5;++source) {
        game=validGame;input=validInput;
        OkvrPose& pose=source==0?game.handTarget[0]:source==1?game.handActual[0]:source==2?game.handControllerWrist[0]:source==3?input.hands[0].grip:game.elbowActual[0];
        pose.orientation[0]=pose.orientation[1]=pose.orientation[2]=pose.orientation[3]=0;
        hidden(game,input,"Missing final target, reference, solved wrist or raw grip must hide the current wrist overlay");
        game=validGame;input=validInput;
        OkvrPose& nonfinite=source==0?game.handTarget[0]:source==1?game.handActual[0]:source==2?game.handControllerWrist[0]:source==3?input.hands[0].grip:game.elbowActual[0];
        nonfinite.position[1]=std::numeric_limits<float>::quiet_NaN();
        hidden(game,input,"Nonfinite final target, reference, solved wrist or raw grip must hide the current wrist overlay");
        game=validGame;input=validInput;
        OkvrPose& malformed=source==0?game.handTarget[0]:source==1?game.handActual[0]:source==2?game.handControllerWrist[0]:source==3?input.hands[0].grip:game.elbowActual[0];
        malformed.orientation[3]=2;
        hidden(game,input,"Malformed final target, reference, solved wrist or raw grip orientation must hide the current wrist overlay");
    }
    game=validGame;input=validInput;input.hands[0].tracked=0;
    hidden(game,input,"Lost HUD-arm tracking must hide the solved wrist overlay");
    game=validGame;input=validInput;game.ready=0;
    hidden(game,input,"An unready native publication must not render the wrist");
    game=validGame;input=validInput;game.abi++;
    hidden(game,input,"Mismatched native ABI must not authorize wrist publication");
    game=validGame;input=validInput;input.abi++;
    hidden(game,input,"Mismatched input ABI must not authorize wrist publication");
    game=validGame;input=validInput;game.size--;
    hidden(game,input,"Invalid native publication extent must hide the wrist");
    game=validGame;input=validInput;input.size--;
    hidden(game,input,"Invalid input extent must hide the wrist");
    game=validGame;input=validInput;game.frameId=input.frameId=0;
    hidden(game,input,"Zero frame identifiers must not count as a matched wrist publication");
    game=validGame;input=validInput;game.loading=1;
    hidden(game,input,"Loading must not retain a preceding solved wrist overlay");
    game=validGame;input=validInput;space.syncInteraction(game,input);space.syncRender(game,input);
    space=UiSpace{};space.syncRender(game,input);
    require(space.panels.empty(),"Renderer reset must clear the old mounted wrist and render sync must not recreate it");
    space.syncInteraction(game,input);space.syncRender(game,input);
    requirePose(space.panels.at(17).surface.pose,corrected,"After reset a newly created panel must use its matching current publication");
}
struct GearFixture {
    UiSpace space;
    OkvrGameState game{};
    OkvrFrameInput input{};
    GearFixture() {
        game.size=sizeof(game);game.abi=OKVR_GAME_ABI;game.ready=game.inGame=game.trackingOriginValid=1;
        game.worldScale=8;game.characterKey={1,2,3,4,5};game.characterId=1;
        assign(game.absoluteTrackingOrigin,{{100,200,300},{}});
        game.uiSurfaceCount=3;
        game.uiSurfaces[0]={OKVR_WRIST_ID,OKVR_SURFACE_WRIST};
        game.uiSurfaces[1]={OKVR_RIGHT_WRIST_ID,OKVR_SURFACE_WRIST};
        game.uiSurfaces[2]={OKVR_BOOK_ID,OKVR_SURFACE_BOOK};
        input.size=sizeof(input);input.abi=OKVR_GAME_ABI;input.width=1280;input.height=720;
        input.active=input.focused=1;assign(input.head,{{0,1.65f,0},{}});
        for(unsigned i=0;i<2;++i){
            input.hands[i].tracked=input.hands[i].aimTracked=1;
            assign(input.hands[i].grip,{{i?.25f:-.25f,1.f,-.4f},{}});
            assign(input.hands[i].aim,{{10,10,10},{}});
        }
        tick();
    }
    void tick() {
        space.syncInteraction(game,input);space.input(input,.02f);
        game.frameId=++input.frameId;
        for(unsigned i=0;i<2;++i) {
            game.handActual[i]=game.handTarget[i]=game.handControllerWrist[i]=input.hands[i].grip;
            assign(game.elbowActual[i],compose(uiPose(input.hands[i].grip),{{0,0,.3f},{}}));
        }
        space.syncRender(game,input);
    }
};
void cuffFitAndControls() {
    for(unsigned i=0;i<2;++i) {
        GearFixture f;auto& arm=f.input.hands[i];auto& ray=f.input.hands[1-i];
        const unsigned id=i?OKVR_RIGHT_WRIST_ID:OKVR_WRIST_ID;
        assign(arm.grip,{{0,1.42f,-.53f},{}});
        auto& fit=f.game.cuffFit[i];
        fit.offset[0][0]=.006f;fit.offset[1][0]=-.006f;
        fit.radius[0]=.039f;fit.radius[1]=.058f;
        fit.compression[0][0]=.008f;fit.compression[1][0]=.012f;
        f.tick();
        const auto& surface=f.space.panels.at(id).surface;
        require(uiSurfaceValid(surface),"A measured cuff disappeared");
        require(rotate(surface.pose.orientation,{0,0,1}).x*(i?1.f:-1.f)>.99f,
            "Gauge face is misaligned with the back of the hand");
        const Vec3 axis=rotate(surface.pose.orientation,{i?1.f:-1.f,0,0});
        require(axis.x<-.04f && axis.z>.99f,"The skin centers did not control the longitudinal axis");
        for(float x:{-.557f,.557f}) {
            const bool wrist=(x<0)==bool(i);
            const Vec3 p=surface.taper.apply({x,0,.258f+.088f*x*(i?1.f:-1.f)});
            const Vec3 q=surface.taper.apply({x,2.25f*(.258f+.088f*x*(i?1.f:-1.f)),0});
            const auto radius=[&](Vec3 r){return surface.widthMeters*std::sqrt(r.y*r.y/(2.25f*2.25f)+r.z*r.z);};
            require(std::abs(std::max(radius(p),radius(q))-(wrist?.0415f:.0605f))<.0002f &&
                    std::abs(std::min(radius(p),radius(q))-(wrist?.0335f:.0485f))<.0002f,
                "A mirrored rim failed to fit the two radii of the skin ellipse");
        }
        const Pose point=compose(surface.pose,{{-.0255f,0,-.25f},{1,0,0,0}});
        assign(arm.aim,point);f.tick();require(!f.space.pointer.hover,"A cuff accepted its own hand");
        assign(ray.aim,point);f.tick();
        require(f.space.pointer.hover && f.space.pointerHand==int(1-i) && f.space.target==id,"Opposite ray missed a fitted cuff");
        ray.trigger=1;f.tick();
        require(f.input.wristAction==OKVR_PACK && f.input.gearHand==i && !f.input.uiEventCount,
            "Reverse pouch key did not resolve on both hands");
        f.tick();require(!f.input.wristAction,"A sustained press repeated a wrist command");
        ray.trigger=0;f.tick();
        assign(arm.grip,{{0,.95f,-.53f},{}});f.tick();
        require(surface.visible && !f.space.panels.at(id).wristPublished,"Lowered forearm lost its band or kept active controls");
        assign(ray.aim,compose(surface.pose,{{-.0255f,0,-.25f},{1,0,0,0}}));f.tick();
        ray.trigger=1;f.tick();
        require(!f.input.wristAction && !f.space.pointer.hover && surface.visible,
            "Dormant wrist button took a press or blinked off");
        ray.trigger=0;assign(arm.grip,{{0,1.42f,-.53f},{}});assign(ray.aim,point);f.tick();f.tick();
        ray.trigger=1;f.tick();
        require(f.input.wristAction==OKVR_PACK,"Presenting a dormant wrist did not restore its controls");
        f.game.uiSurfaces[3]={50,OKVR_SURFACE_PACK,50,25,560,460};f.game.uiSurfaceCount=4;f.tick();
        require(f.space.panels.at(50).physical,"The wrist PACK key must open physical inventory");
        arm.tracked=0;f.tick();
        require(!surface.visible && !f.space.pointer.captured && !f.input.uiEventCount,"Tracking loss leaked a custom press");
        arm.tracked=1;fit.radius[1]=std::numeric_limits<float>::quiet_NaN();f.tick();
        require(surface.visible && near(surface.taper.center,{1,0,1}) && near(surface.taper.slope,{}),
            "A missing section reused stale skin measurements");
    }
}
void portableGear() {
    for(unsigned i=0;i<2;++i) {
        GearFixture f;auto& arm=f.input.hands[i];const float sign=i?1.f:-1.f;
        assign(arm.grip,{{.2f*sign,1.55f,.08f},{}});
        arm.squeeze=1;f.tick();
        require(f.input.wristAction==OKVR_PACK && f.input.gearHand==i && f.space.pulse && f.space.pulseHand==i,
            "A fresh same-side shoulder grip must call inventory once");
        f.game.uiSurfaces[3]={40,OKVR_SURFACE_PACK,50,25,560,460};f.game.uiSurfaceCount=4;
        auto inventory=std::make_unique<OkvrPackState>();
        auto& data=*inventory;f.game.pack=&data;
        data.revision=19;data.owner=f.game.characterKey;data.sectionCount=3;data.itemCount=2;
        data.sections[0]={7,1,0,1,1,1,0,"hip"};data.sections[1]={8,10,7,0,1,0,0,"main"};
        data.sections[2]={4,5,6,1,1,1,0,"legs"};
        data.items[0]={{2,0,0,8,7},0,3,0,0,7,1,1,5,0,"Iron Club"};
        data.items[1]={{3,0,0,9,8},1,6,1,3,4,4,1,6,6,"Loincloth"};
        using namespace okvr_pack;
        require(check(data,0,1,1,9)==Fits && check(data,0,1,2,9)==Outside &&
            check(data,0,1,1,3)==Occupied && check(data,0,2,0,0)==WrongSlot &&
            check(data,1,1,2,4)==Fits && check(data,1,1,1,3)==Unchanged,
            "Inventory footprint, slot or self-overlap rules changed");
        f.tick();auto& pack=f.space.panels.at(40);
        require(!f.input.wristAction && pack.physical && !pack.surface.visible && pack.layout && pack.layout->state.itemCount==2,
            "A held shoulder grip opened the pack twice or put canvas over the eyes");
        f.space.syncInteraction(f.game,f.input);
        require(!pack.surface.visible,"A hidden pack became clickable at its default pin");
        assign(arm.grip,{{sign*.32f,1.36f,-.55f},{}});f.tick();
        require(pack.surface.visible && pack.surface.shape==Shape::Pack,"A pulled pack must emerge with pockets");
        const Pose hold=pack.surface.pose;
        arm.squeeze=0;f.tick();f.tick();
        requirePose(pack.surface.pose,hold,"Releasing a pack must retain the last solved grip pose");
        auto& other=f.input.hands[1-i];
        auto aimCell=[&](unsigned section,float x,float y) {
            for(const auto& bay:pack.layout->bays)if(bay.section==section) {
                Vec3 point=packPoint(bay.bounds.x+x*bay.pitch,bay.bounds.y+y*bay.pitch,0);
                assign(other.aim,compose(hold,{{point.x*pack.surface.widthMeters,point.y*pack.surface.heightMeters,.35f},{}}));
                f.tick();return;
            }
            throw std::runtime_error("Missing inventory section");
        };
        auto lift=[&]() {
            aimCell(0,3.5f,.5f);other.trigger=1;f.tick();
            require(pack.physical && f.space.loose.visible && f.space.loose.mesh && !f.space.loose.mesh->empty()
                && !f.input.uiEventCount && !f.input.packMove.revision,"Picking an object should only lift its mesh");
        };
        lift();aimCell(1,4.5f,4.5f);
        require(pack.surface.preview.mode==3,"An occupied row should mark a blocked footprint");
        other.trigger=0;f.tick();require(!f.input.packMove.revision && !f.space.loose.visible,"Invalid drop committed");
        lift();aimCell(1,4.5f,9.5f);
        require(pack.surface.preview.mode==2,"A clear seven-cell row did not fit");
        other.trigger=0;f.tick();
        auto move=f.input.packMove;
        require(!f.input.uiEventCount && validMove(data,move,data.owner) && move.x==1 && move.y==9 && move.destination==1,
            "A physical placement failed to request its exact native cells");
        okvr_game::UiShortcutContext live;
        live.available=live.world=true;
        require(okvr_game::packReleaseAllowed(f.input,live),"A genuine release must reach the game");
        auto stale=f.input;
        stale.hands[stale.gearHand].trigger=1;
        require(!okvr_game::packReleaseAllowed(stale,live),"A held trigger passed as a release");
        stale=f.input;stale.hands[stale.gearHand].tracked=0;
        require(!okvr_game::packReleaseAllowed(stale,live),"An untracked grip committed a release");
        stale=f.input;stale.uiTargetId=0;
        require(!okvr_game::packReleaseAllowed(stale,live),"Missing pack window accepted");
        live.modal=true;
        require(!okvr_game::packReleaseAllowed(f.input,live),"Pack release accepted over modal");
        ++move.item.serial;require(!validMove(data,move,data.owner),"A stale item handle was accepted");
        f.tick();require(!f.input.packMove.revision,"A pack move was replayed");
        lift();aimCell(1,3.5f,1.5f);other.trigger=0;other.aimTracked=0;f.tick();
        require(!f.input.packMove.revision && !f.space.loose.visible,"A tracking cancellation became a drop");
        other.aimTracked=1;f.tick();
        lift();aimCell(1,3.5f,1.5f);++data.revision;other.trigger=0;f.tick();
        require(!f.input.packMove.revision && !f.space.loose.visible,"Inventory changed during a drag");
        f.game.uiSurfaceCount=3;f.tick();
        require(!f.space.panels.count(40),"Closed native inventory left its bag in the world");
    }
    GearFixture f;auto& left=f.input.hands[0];auto& right=f.input.hands[1];
    assign(left.grip,{{-.06f,1.36f,-.14f},{}});left.squeeze=1;f.tick();f.tick();
    require(f.space.panels.count(OKVR_BOOK_ID) && !f.space.panels.at(OKVR_BOOK_ID).surface.visible,
        "Chest pull should prepare the book and clear the head before showing it");
    assign(left.grip,{{-.27f,1.39f,-.51f},{}});f.tick();left.squeeze=0;f.tick();
    auto& book=f.space.panels.at(OKVR_BOOK_ID);
    require(uiSurfaceValid(book.surface) && book.surface.shape==Shape::Book,"The pulled manual is missing");
    auto press=[&](float u,float v) {
        assign(right.aim,compose(book.surface.pose,{{(u-.5f)*book.surface.widthMeters,(.5f-v)*book.surface.heightMeters,.32f},{}}));
        f.tick();right.trigger=1;f.tick();right.trigger=0;f.tick();
        require(!f.input.uiEventCount,"Book ink received a native mouse event");
    };
    press(.12f,.89f);
    require(book.art.page==3,"Back from the first spread should reach the rig page");
    for(unsigned tab=0;tab<4;++tab) {
        press(.105f+tab*.109f,-.085f);
        require(book.art.page==tab,"Physical index tab chose the wrong spread");
    }
    assign(left.aim,compose(book.surface.pose,{{-.18f,-.08f,.25f},{}}));
    left.squeeze=1;f.tick();
    require(f.space.manipulating() && f.space.pointerHand==1,"Re-gripping the manual blocked the reading hand");
    const Pose before=book.surface.pose;
    left.grip.position[0]+=.045f;f.tick();
    requirePose(book.surface.pose,{before.position+Vec3{.045f,0,0},before.orientation},"The journal slipped");
    press(.105f,-.085f);
    require(!book.art.page && f.space.manipulating(),"Could not turn pages with the free hand");
    left.squeeze=0;f.tick();
    press(.12f,.89f);
    require(book.art.page==3 && !f.space.manipulating(),"Releasing a held journal lost the page");
    press(.25f,.26f);require(book.art.arms==2,"Left and right cuff switches are coupled");
    press(.25f,.45f);require(!book.art.arms,"The right cuff could not be stowed");
    press(.25f,.65f);require(book.carried,"Book carry did not latch");
    const Pose carried=book.surface.pose;
    f.game.absoluteTrackingOrigin.position[0]+=5;f.tick();
    requirePose(book.surface.pose,carried,"A carried book was left at the previous world pin");
    press(.75f,.27f);
    require(!book.carried && book.art.reach==2,"Reach control did not recall the book to a farther pin");
    const Pose recalled=book.surface.pose;
    press(.75f,.46f);
    require(book.art.height==2 && book.surface.pose.position.y>recalled.position.y+.13f,"Desk height did not advance");
    press(.89f,.07f);
    require(!f.space.panels.count(OKVR_BOOK_ID) && !f.space.pointer.captured,"Stowing a book left an invisible capture");
    assign(left.grip,{{-.065f,1.39f,-.13f},{}});left.squeeze=1;f.input.focused=0;f.tick();
    f.input.focused=1;f.tick();f.tick();
    require(!f.space.panels.count(OKVR_BOOK_ID),"Held grip replayed a chest pull across focus loss");
    GearFixture shell;auto& hand=shell.input.hands[1];
    shell.game.uiSurfaces[3]={41,OKVR_SURFACE_PACK,60,50,520,500};shell.game.uiSurfaceCount=4;shell.tick();
    auto& bag=shell.space.panels.at(41);
    // A ray pointed at the leather loop may move the bag but may not
    // operate a native control behind it.
    const Pose strap=compose(bag.surface.pose,{{bag.surface.widthMeters*365.f/packWidth,bag.surface.heightMeters*.752f,.31f},{}});
    assign(hand.aim,strap);assign(hand.grip,strap);
    require(uiHit(bag.surface,strap)<0 && uiHit(bag.surface,strap,true)>0,"Pack handle must be solid and grabbable");
    shell.tick();hand.trigger=1;shell.tick();
    require(!shell.input.uiEventCount && shell.input.uiInteractionActive,"Handle click reached a game action");
    hand.trigger=0;shell.tick();hand.squeeze=1;shell.tick();
    require(shell.space.manipulating(),"Grip missed the pack handle");
    hand.stickY=1;hand.primary=1;shell.tick();
    require(bag.zoom>1 && bag.carried && shell.space.carryChange,"Resizing or carry toggle failed while holding the handle");
    shell.tick();require(bag.carried && !shell.space.carryChange,"Held primary toggled carry twice");
    hand.primary=0;hand.squeeze=0;shell.tick();require(!shell.space.manipulating(),"Handle remained gripped after release");
}
void handPacking() {
    for(unsigned hand=0;hand<2;++hand) {
        GearFixture f;
        auto inventory=std::make_unique<OkvrPackState>();
        auto& p=*inventory;f.game.pack=&p;p.owner=f.game.characterKey;
        p.revision=12;p.sectionCount=2;p.itemCount=1;
        p.sections[0]={8,10,7,0,1,0,0,"main"};
        p.sections[1]={8,8,7,0,1,0,1,"backpack_content"};
        p.items[0]={{1,0,0,36,1},1,3,0,0,3,2,1,7,7,"Fabric"};
        f.game.uiSurfaces[3]={41,OKVR_SURFACE_PACK,60,50,520,500};f.game.uiSurfaceCount=4;f.tick();
        auto& bag=f.space.panels.at(41);
        auto& h=f.input.hands[hand];
        auto pinch=[&](float u,float v,float away) {
            const auto& s=bag.surface;
            auto at=packPoint(u,v,away*packWidth/s.widthMeters);
            const auto point=compose(s.pose,{{at.x*s.widthMeters,at.y*s.heightMeters,at.z*s.widthMeters},yaw(1.2f)});
            const Vec3 offset{hand?-.045f:.045f,.006f,-.12f};
            const Pose g{point.position-rotate(point.orientation,offset),point.orientation};
            assign(h.grip,g);
            // Intentionally aim at open air. Only the physical fingers can lift.
            assign(h.aim,{{1.5f,2.5f,.1f},yaw(1.7f)});
            f.tick();
        };
        pinch(925,253,.08f);
        require(!bag.surface.contactHand && !f.space.pointer.hover,"Hand in free space selected an item");
        pinch(925,253,.016f);
        require(bag.surface.contactHand==1+hand && bag.art.item==0 && f.space.pointer.hover,
            "Contact with the bundle did not find the item");
        h.trigger=1;f.tick();
        require(f.space.loose.visible && f.input.packHeldMask==(1u<<hand),"Direct lift failed");
        pinch(224.5f,212,.015f);
        require(bag.surface.contactHand==1+hand && bag.surface.preview.mode==2,"Contact missed the angled lining");
        h.trigger=0;f.tick();
        require(okvr_pack::validMove(p,f.input.packMove,p.owner) && f.input.packMove.destination==0 &&
            f.input.packMove.x==1 && !f.input.packMove.y,"A hand release changed the covered cells");
        pinch(925,253,.016f);h.trigger=1;f.tick();
        pinch(224.5f,212,.18f);
        require(f.space.loose.visible && !f.space.pointer.hover && !bag.surface.preview.mode,
            "Retracting the item left a live contact");
        // A valid distance ray now points at free cells. A direct grab may
        // still be cancelled by letting go out of reach.
        const auto aim=compose(bag.surface.pose,{{.075f,0,.27f},{}});
        assign(h.aim,aim);h.trigger=0;f.tick();
        require(!f.input.packMove.revision && !f.space.loose.visible,"Contact changed into a remote release");
        pinch(925,253,.016f);h.trigger=1;f.tick();
        pinch(224.5f,212,.015f);
        h.tracked=0;h.trigger=0;f.tick();
        require(!f.input.packMove.revision && !f.space.loose.visible && !bag.surface.contactHand,
            "Lost contact retained a placement");
        h.tracked=1;
        pinch(925,253,.18f);
        // Steady a previously pinned bag with the other hand. Neither
        // controller ray is aimed at the bag during this entire transfer.
        const auto pinned=bag.surface.pose;
        const unsigned side=1-hand;
        const auto loop=packLoop(side,.375f);
        const auto at=packPoint(loop.x,loop.y,loop.z);
        const float width=bag.surface.widthMeters;
        Pose palm=compose(pinned,{{at.x*width,at.y*bag.surface.heightMeters,at.z*width},yaw(1.46f)});
        palm.position=palm.position-rotate(palm.orientation,{side?-.045f:.045f,.006f,-.12f});
        auto& support=f.input.hands[side];
        assign(support.grip,palm);f.tick();
        support.squeeze=1;f.tick();
        require(f.space.manipulating() && f.space.pointerHand==int(hand) && bag.surface.visible,
            "A sideways palm could not grip the sewn loop");
        requirePose(bag.surface.pose,pinned,"Re-gripping the loop shifted the bag");
        pinch(925,253,.016f);h.trigger=1;f.tick();
        require(f.space.loose.visible && f.input.packHeldMask==(1u<<hand),"Support blocked the free hand");
        // Shift both hands in one frame. A stale hit plane would select
        // different cells from the ones under the item's new position.
        const Vec3 shift{.084f,.019f,.026f};
        palm.position=palm.position+shift;assign(support.grip,palm);
        const auto dst=packPoint(224.5f,212,.015f*packWidth/width);
        Pose place=compose(pinned,{{dst.x*width,dst.y*bag.surface.heightMeters,dst.z*width},yaw(1.2f)});
        place.position=place.position+shift-rotate(place.orientation,{hand?-.045f:.045f,.006f,-.12f});
        assign(h.grip,place);h.trigger=0;f.tick();
        requirePose(bag.surface.pose,{pinned.position+shift,pinned.orientation},"Support slipped away from the loop");
        require(okvr_pack::validMove(p,f.input.packMove,p.owner) && f.input.gearHand==hand &&
            f.input.packMove.destination==0 && f.input.packMove.x==1 && !f.input.packMove.y,
            "The destination did not follow the hand holding the bag");
        pinch(925,253,.016f);h.trigger=1;f.tick();pinch(224.5f,212,.015f);
        require(f.space.loose.visible && bag.surface.preview.mode==2,"A second supported lift failed");
        support.tracked=0;h.trigger=0;f.tick();
        require(!f.input.packMove.revision && !f.space.manipulating(),"Tracking loss on the loop committed a drop");
        support.tracked=1;f.tick();
        require(!f.space.manipulating(),"Held support grip replayed on recovery");
    }
}
void packingAcrossFlaps() {
    // No free space to park the club. Transfer it directly from the
    // backpack to the hip, keeping its original pickup pose and size.
    for(unsigned hand=0;hand<2;++hand) {
        GearFixture f;
        auto inventory=std::make_unique<OkvrPackState>();
        auto& p=*inventory;f.game.pack=&p;p.owner=f.game.characterKey;
        p.revision=41;p.sectionCount=3;p.itemCount=2;
        p.sections[0]={8,10,7,0,1,0,0,"main"};
        p.sections[1]={8,8,7,0,1,0,1,"backpack_content"};
        p.sections[2]={7,1,0,1,1,1,0,"hip"};
        p.items[0]={{1,0,0,36,1},1,7,0,0,7,1,1,5,0,"Iron Club"};
        p.items[1]={{1,0,0,42,2},0,3,0,0,8,10,1,1,7,"Full lining"};
        f.game.uiSurfaces[3]={41,OKVR_SURFACE_PACK,60,50,520,500};
        f.game.uiSurfaceCount=4;f.tick();
        auto& bag=f.space.panels.at(41);
        auto& h=f.input.hands[hand];
        auto aim=[&](float u,float v) {
            const auto q=packPoint(u,v,0);
            const auto& s=bag.surface;
            assign(h.aim,compose(s.pose,{{q.x*s.widthMeters,q.y*s.heightMeters,.4f},{}}));
            f.tick();
        };
        aim(1125,203);h.trigger=1;f.tick();
        require(f.space.loose.visible && bag.layout->lifted==0,"Could not lift club from backpack");
        const auto piece=f.space.loose;
        aim(500,998);
        for(int i=0;i<14;++i)f.tick();
        require(bag.layout->page==0 && bag.art.hover==Next && bag.surface.preview.mode==1,
            "A passing ray turned the equipment flap");
        aim(1130,620);aim(500,998);
        for(int i=0;i<16;++i)f.tick();
        require(bag.layout->page==0,"Leaving the tab did not reset dwell");
        for(int i=0;i<60;++i)f.tick();
        require(bag.layout->page==1 && f.space.loose.visible && piece.widthMeters==f.space.loose.widthMeters &&
            piece.mesh->size()==f.space.loose.mesh->size() && f.input.packHeldMask==(1u<<hand) &&
            !f.input.packMove.revision && !f.input.uiEventCount,"Turning a flap repeated, resized or dropped the object");
        requirePose(f.space.loose.pose,piece.pose,"Turning a flap changed the grip");
        aim(239,252);
        require(bag.surface.preview.mode==2,"Hip slot failed to register the held club");
        h.trigger=0;f.tick();
        const auto& m=f.input.packMove;
        require(okvr_pack::validMove(p,m,p.owner) && m.destination==2 && m.x==0 && m.y==0 &&
            m.index==0 && !f.space.loose.visible,"Direct backpack-to-hip placement lost");
        // Simulate the native publication, then go the other way. A
        // release on the tab itself must never place or lose the club.
        p.items[0].section=2;++p.revision;f.tick();
        aim(239,252);h.trigger=1;f.tick();aim(500,998);
        for(int i=0;i<28;++i)f.tick();
        require(bag.layout->page==0 && f.space.loose.visible,"Could not return to the bag");
        h.trigger=0;f.tick();
        require(!f.input.packMove.revision && !f.space.loose.visible,"Releasing on a tab changed the inventory");
    }
}
void angledPacking() {
    // The second member of the loaded builder fixture carries these two
    // shapes. The ray through the same lining position must register the
    // same rectangle before and after moving the much thicker bundle.
    GearFixture f;
    auto inventory=std::make_unique<OkvrPackState>();
    auto& p=*inventory;f.game.pack=&p;p.owner=f.game.characterKey;
    p.revision=7;p.sectionCount=2;p.itemCount=2;
    p.sections[0]={8,10,7,0,1,0,0,"main"};
    p.sections[1]={8,8,7,0,1,0,1,"backpack_content"};
    p.items[0]={{1,0,0,36,1},1,3,0,6,3,2,1,2,7,"Fabric"};
    p.items[1]={{1,0,0,42,2},0,3,0,0,6,3,1,1,7,"Bundle"};
    f.game.uiSurfaces[3]={41,OKVR_SURFACE_PACK,60,50,520,500};f.game.uiSurfaceCount=4;f.tick();
    auto& bag=f.space.panels.at(41);
    auto& h=f.input.hands[1];
    auto point=[&](float x,float y) {
        auto& s=bag.surface;
        Vec3 target=packPoint(x,y,0);
        target=compose(s.pose,{{target.x*s.widthMeters,target.y*s.heightMeters,target.z*s.widthMeters},{}}).position;
        Vec3 d{-.093f,.086f,-.229f};
        const Vec3 origin=target-d;
        d=d*(1/std::sqrt(gearDot(d,d)));
        const float a=1/std::sqrt(2*(1-d.z));
        Pose aim{origin,{d.y*a,-d.x*a,0,(1-d.z)*a}};
        assign(h.grip,aim);assign(h.aim,aim);f.tick();
    };
    for(int attempt=0;attempt<2;++attempt) {
        point(925,853);
        h.trigger=1;f.tick();f.tick();
        require(bag.surface.preview.mode==1 && f.input.packHeldMask==2,"An angled lift shifted the source cell");
        const auto width=f.space.loose.widthMeters;
        point(224.5f,212);
        const auto& r=bag.surface.preview;
        require(r.left==112 && r.top==137 && r.right==337 && r.bottom==287 && r.mode==(attempt?2:3),
            "The same angle must give the same fabric footprint against the full and empty lining");
        require(width==f.space.loose.widthMeters,"Piece resized in hand over a new cell pitch");
        h.trigger=0;f.tick();
        if(!attempt) {
            require(!f.input.packMove.revision,"Fabric displaced the bundle");
            p.itemCount=1;++p.revision;f.tick();
        } else require(f.input.packMove.revision==8 && f.input.packMove.destination==0 &&
            f.input.packMove.x==1 && f.input.packMove.y==0,"Open lining rejected fabric");
    }
}
void inactiveHandRecovery() {
    // The right ray stays enabled throughout left-hand loss. The single
    // UiPointer activation gate therefore cannot supply left recovery safety.
    for(unsigned invalid=0;invalid<2;++invalid)for(unsigned action=0;action<4;++action) {
        UiSpace space;OkvrGameState game{};OkvrFrameInput input{};
        game.inGame=game.trackingOriginValid=1;game.worldScale=1;game.absoluteTrackingOrigin.orientation[3]=1;
        game.uiSurfaceCount=1;game.uiSurfaces[0]={30,OKVR_SURFACE_WINDOW,200,100,400,500,"Recovery"};
        input.width=1280;input.height=720;input.active=input.focused=1;input.head.orientation[3]=1;
        space.syncInteraction(game,input);
        const auto aim=compose(space.panels.at(30).surface.pose,{{0,0,.5f},{}});
        for(auto& hand:input.hands){hand.tracked=hand.aimTracked=1;assign(hand.aim,aim);assign(hand.grip,aim);}
        space.input(input,.011f);
        require(space.pointerHand==1 && space.pointer.hover,"Recovery fixture must begin with the valid right ray owning the window");
        auto& left=input.hands[0];
        if(invalid==0)left.tracked=left.aimTracked=0;
        else left.grip.position[0]=left.aim.position[0]=std::numeric_limits<float>::quiet_NaN();
        space.input(input,.011f);
        left.tracked=left.aimTracked=1;assign(left.aim,aim);assign(left.grip,aim);
        auto press=[&]() {
            if(action==0)left.trigger=1;
            else if(action==1)left.primary=1;
            else if(action==2)left.select=1;
            else left.squeeze=1;
        };
        press();space.input(input,.011f);space.input(input,.011f);
        require(space.pointerHand==1 && !space.pointer.captured && !space.manipulating() && !count(space.pointer,UiEventKind::Down),
            "Inactive hand recovery with a held trigger, primary, select or grip must not take ownership or replay an action");
        input.hands[1].trigger=1;space.input(input,.011f);
        require(space.pointerHand==1 && space.pointer.captured && count(space.pointer,UiEventKind::Down,0)==1,
            "A held recovering left hand must not block a fresh valid right click");
        input.hands[1].trigger=0;space.input(input,.011f);
        left.trigger=left.squeeze=0;left.primary=left.select=0;space.input(input,.011f);
        press();space.input(input,.011f);
        require(space.pointerHand==0,"A tracked neutral sample must restore fresh same-frame left takeover");
        if(action==3)require(space.manipulating(),"A grip after tracked neutral recovery must grab the window on the same frame");
        else require(space.pointer.captured && count(space.pointer,UiEventKind::Down,action==1?1:0)==1,
            "A trigger, primary or select after tracked neutral recovery must click on the same takeover frame");
    }
}
void wristInspection() {
    UiSpace space;OkvrGameState game{};OkvrFrameInput input{};
    auto setup=[&]() {
        space=UiSpace{};game={};input={};
        game.size=sizeof(game);game.abi=OKVR_GAME_ABI;game.ready=game.inGame=game.trackingOriginValid=1;game.worldScale=1;
        game.absoluteTrackingOrigin.orientation[3]=1;
        game.uiSurfaceCount=2;game.uiSurfaces[0]={17,OKVR_SURFACE_WRIST,0,1800,3840,360,"HUD"};
        game.uiSurfaces[1]={18,OKVR_SURFACE_WINDOW,200,100,400,500,"Inventory"};
        input.size=sizeof(input);input.abi=OKVR_GAME_ABI;input.width=3840;input.height=2160;input.active=input.focused=1;input.head.orientation[3]=1;
        input.hands[0].tracked=1;assign(input.hands[0].grip,{{-.25f,1.4f,-.45f},yaw(.25f)});
        assign(input.head,{{-.21f,1.82f,-.285f},{-.70710678f,0,0,.70710678f}});
        input.hands[1].aimTracked=1;
        space.syncInteraction(game,input);publishRawWrist(space,game,input);
        assign(input.hands[1].aim,compose(space.panels.at(17).surface.pose,{{0,0,.35f},{}}));
        space.input(input,.011f);
        require(space.pointer.hover && space.pointerHand==1,"Inspection fixture must begin over the rendered wrist with a valid right ray");
    };
    setup();
    game.uiSurfaces[0]={OKVR_WRIST_ID,OKVR_SURFACE_WRIST};
    game.uiSurfaces[1]={18,OKVR_SURFACE_HUD,0,1800,3840,360};
    game.characterKey={3,4,5,6,7};
    game.vitalsValid=1;game.blood=91;game.maxBlood=130;game.hunger=245.9f;
    space.syncInteraction(game,input);publishRawWrist(space,game,input);
    require(space.wrist.blood==70 && space.wrist.hunger==245 && !space.panels.count(18),"Show character vitals without a desktop strip");
    game.maxBlood=0;game.hunger=std::numeric_limits<float>::quiet_NaN();
    const auto missing=wristState(game,false,true);
    require(missing.blood==-1 && missing.hunger==-1,"Unavailable readings must not look healthy");
    okvr_game::UiShortcutContext native;native.available=native.world=true;
    for(int i=0;i<5;++i) {
        const int k=i==0?1:i==1?0:3;
        const float x=((keyLeft(k)+keyWidth*.5f)/wristWidth-.5f)*.213f;
        const float face=i==0 || i==2?-1.f:1.f;
        assign(input.hands[1].aim,compose(space.panels.at(OKVR_WRIST_ID).surface.pose,{{x,0,.35f*face},face<0?Quat{1,0,0,0}:Quat{}}));
        input.hands[1].trigger=0;space.input(input,.011f);
        input.hands[1].trigger=1;space.input(input,.011f);
        require(!input.uiEventCount && input.uiInteractionActive,"Commands must not inject MyGUI events");
        if(i<3) {
            require(input.wristAction==unsigned(i+1) && okvr_game::wristCommandAllowed(input,native,game.characterKey,false),"Ray must issue the matching command");
            auto other=game.characterKey;++other.serial;
            require(!okvr_game::wristCommandAllowed(input,native,other,false) && !okvr_game::wristCommandAllowed(input,native,game.characterKey,true),"Reject stale owner or stale open state");
            native.modal=true;require(!okvr_game::wristCommandAllowed(input,native,game.characterKey,false),"Modal must veto wrist presses");native.modal=false;
        }
        space.input(input,.011f);require(!input.wristAction && !input.uiEventCount,"Held trigger cannot repeat");
        space.syncInteraction(game,input);publishRawWrist(space,game,input);
        require(space.panels.count(18)==size_t(i==3),"HUD must open once and close on next press");
        if(i==3)require(!space.panels.at(18).wrist,"Desktop controls must open off the arm");
        require(!wristHit(keyLeft(k)+keyWidth,620) && !wristHit(keyLeft(k),470),"Gaps and stitching must be inert");
    }
    setup();const auto mount=space.panels.at(17).surface.pose;
    input.hands[0].squeeze=1;space.input(input,.011f);
    require(!space.manipulating() && !count(space.pointer,UiEventKind::Down),"Wrist inspection must not grab a window or generate a native mouse press");
    space.syncInteraction(game,input);
    require(!space.panels.at(17).art.inspect,"Inspection request must keep the previously rendered hit rectangle until render");
    publishRawWrist(space,game,input);
    require(space.panels.at(17).art.inspect && std::abs(space.panels.at(17).surface.widthMeters-.213f)<.0001f,
        "Inspecting the gauges must preserve the fitted cuff width");
    requirePose(space.panels.at(17).surface.pose,mount,"Inspection must preserve the calibrated wrist mount and orientation");
    space.syncInteraction(game,input);
    require(space.panels.at(17).art.inspect,"Interaction must retain the submitted detail view");
    assign(input.hands[1].aim,compose(mount,{{.0852f,0,.35f},{}}));space.input(input,.011f);
    input.hands[1].trigger=1;space.input(input,.011f);
    require(space.pointer.captured && count(space.pointer,UiEventKind::Down,0)==1 && std::abs(space.pointer.x-864)<=1 && std::abs(space.pointer.y-216)<=1,
        "Curved wrist controls must map the visible 90-percent position independently of desktop resolution");
    input.hands[1].trigger=0;space.input(input,.011f);
    assign(input.hands[1].aim,{{20,20,20},{}});space.input(input,.011f);publishRawWrist(space,game,input);
    require(!space.pointer.hover && input.uiInteractionActive && space.panels.at(17).art.inspect,
        "Held inspection must reserve UI input and avoid size oscillation when the ray leaves its edge");
    input.hands[0].squeeze=0;space.input(input,.011f);space.syncInteraction(game,input);
    require(space.panels.at(17).art.inspect,"Inspection release must not shrink an invisible hit rectangle before its next render");
    publishRawWrist(space,game,input);
    require(!space.panels.at(17).art.inspect,"Releasing left grip must restore forearm size on render");

    for(unsigned loss=0;loss<4;++loss) {
        setup();input.hands[0].squeeze=1;space.input(input,.011f);publishRawWrist(space,game,input);
        if(loss==0)input.focused=0;
        else if(loss==1)input.hands[0].tracked=0;
        else if(loss==2)input.hands[0].grip.position[0]=std::numeric_limits<float>::quiet_NaN();
        else input.hands[1].aimTracked=0;
        space.input(input,.011f);publishRawWrist(space,game,input);
        require(!space.panels.at(17).art.inspect,"Focus or tracking loss must cancel inspection");
        input.focused=1;input.hands[0].tracked=1;assign(input.hands[0].grip,{{-.25f,1.4f,-.45f},yaw(.25f)});input.hands[1].aimTracked=1;
        publishRawWrist(space,game,input);space.input(input,.011f);publishRawWrist(space,game,input);
        require(!space.panels.at(17).art.inspect,"Held squeeze on recovery must not reopen inspection");
        input.hands[0].squeeze=0;space.input(input,.011f);input.hands[0].squeeze=1;space.input(input,.011f);publishRawWrist(space,game,input);
        require(space.panels.at(17).art.inspect,"Neutral then fresh tracked squeeze must recover inspection");
    }
    setup();assign(input.hands[1].aim,compose(space.panels.at(18).surface.pose,{{0,0,.35f},{}}));
    space.input(input,.011f);input.hands[0].squeeze=1;space.input(input,.011f);publishRawWrist(space,game,input);
    require(!space.panels.at(17).art.inspect,"Pointing at an independent native window must not enlarge the wrist");
    assign(input.hands[1].aim,compose(space.panels.at(17).surface.pose,{{0,0,.35f},{}}));space.input(input,.011f);publishRawWrist(space,game,input);
    require(!space.panels.at(17).art.inspect,"Entering the HUD while left grip is already held must not start inspection");
    input.hands[0].squeeze=0;space.input(input,.011f);input.hands[1].trigger=1;space.input(input,.011f);
    require(space.pointer.captured,"Drag exclusion fixture must capture a native HUD control");
    input.hands[0].squeeze=1;space.input(input,.011f);publishRawWrist(space,game,input);
    require(!space.panels.at(17).art.inspect,"An existing native widget drag must not change inspection scale");
    setup();input.hands[0].squeeze=1;space.input(input,.011f);publishRawWrist(space,game,input);
    game.uiSurfaceCount=1;game.uiSurfaces[0]=game.uiSurfaces[1];space.syncInteraction(game,input);
    require(!space.panels.count(17),"Closing the native wrist root must discard inspection ownership");
    setup();input.hands[0].aimTracked=1;
    assign(input.hands[0].aim,compose(space.panels.at(18).surface.pose,{{0,0,.35f},{}}));
    assign(input.hands[1].aim,{{20,20,20},{}});space.input(input,.011f);
    require(space.pointerHand==0 && space.pointer.hover,"Inspection handoff fixture must start with the left ray owning an independent window");
    input.hands[1].trigger=1;space.input(input,.011f);
    assign(input.hands[1].aim,compose(space.panels.at(17).surface.pose,{{0,0,.35f},{}}));
    input.hands[0].squeeze=1;space.input(input,.011f);publishRawWrist(space,game,input);
    require(space.pointerHand==1 && !space.pointer.captured && !count(space.pointer,UiEventKind::Down) && space.panels.at(17).art.inspect,
        "Inspection takeover must not replay a right trigger already held before the ray entered the wrist");
}
}
int main() {
    try {
        wristRenderPublication();
        cuffFitAndControls();
        angledPacking();
        handPacking();
        packingAcrossFlaps();
        portableGear();
        inactiveHandRecovery();
        wristInspection();
        const Pose presented{{0,-.2f,-.45f},{}};
        require(wristInView({},presented,false),"A presented wrist must be readable");
        require(!wristInView({{},yaw(.92f)},presented,false) && wristInView({{},yaw(.92f)},presented,true),
            "The wrist must tolerate small excursions outside the entry cone");
        require(!wristInView({{},yaw(1.5f)},presented,true) && wristInView({},{presented.position,yaw(3.14f)},true),
            "Looking away hides the cuff, while reversing it shows the tools");
        requirePose(lowerWorkspace({{0,1.7f,0},{-.6f,0,0,.8f}},0,0),lowerWorkspace({{0,1.7f,0},{}},0,0),
            "Looking at the belt must not lower the workspace into the floor");
        UiSurface panel;panel.pose.position={0,1.5f,-1};
        UiPointerInput input;input.active=input.focused=input.tracked=true;input.aim.position={0,1.5f,0};input.seconds=1.f/90;
        UiPointer router;
        auto result=router.update(panel,input);
        require(result.hover && result.x==640 && result.y==360,"Ray must hit panel center");
        input.buttons=1;result=router.update(panel,input);
        require(result.captured && count(result,UiEventKind::Down,0)==1,"Trigger must start one left drag");
        require(result.events.front().kind==UiEventKind::Move,"Move must precede button down");
        result=router.update(panel,input);require(count(result,UiEventKind::Down)==0,"Held trigger must not repeat press");
        input.aim.position.x=2;result=router.update(panel,input);
        require(!result.hover && result.captured && result.x==1279,"Drag must clamp to panel edge without dropping capture");
        input.buttons=0;result=router.update(panel,input);require(count(result,UiEventKind::Up,0)==1 && !result.captured,"Release outside panel must finish drag");
        input.buttons=1;router.update(panel,input);input.aim.position.x=0;result=router.update(panel,input);
        require(count(result,UiEventKind::Down)==0,"Entering panel with held trigger must not click");
        input.buttons=0;router.update(panel,input);input.buttons=3;result=router.update(panel,input);
        require(count(result,UiEventKind::Down,0)==1 && count(result,UiEventKind::Down,1)==1,"Left and right buttons are independent");
        input.focused=false;result=router.update(panel,input);
        require(count(result,UiEventKind::Up)==2 && !result.captured,"Focus loss releases both owned buttons");
        result=router.update(panel,input);require(count(result,UiEventKind::Up)==0,"Focus loss must not repeat releases");
        input.focused=true;result=router.update(panel,input);require(count(result,UiEventKind::Down)==0,"Focus recovery must not replay held actions");
        input.buttons=0;router.update(panel,input);input.buttons=1;router.update(panel,input);input.tracked=false;
        result=router.update(panel,input);require(count(result,UiEventKind::Up)==1,"Tracking loss cancels drag");
        input.tracked=true;input.buttons=0;router.update(panel,input);input.buttons=1;router.update(panel,input);++panel.id;
        result=router.update(panel,input);require(count(result,UiEventKind::Up)==1 && count(result,UiEventKind::Down)==0,"Changing panels must release previous capture");
        input.buttons=0;router.update(panel,input);input.buttons=1;router.update(panel,input);panel.visible=false;
        result=router.update(panel,input);require(count(result,UiEventKind::Up)==1,"Hidden UI must release capture");
        panel.visible=true;input.buttons=0;router.update(panel,input);
        input.aim.orientation.x=std::numeric_limits<float>::quiet_NaN();result=router.update(panel,input);require(!result.hover,"Invalid poses must not produce pointer coordinates");
        input.aim.orientation={};input.aim.position.z=-2;result=router.update(panel,input);require(!result.hover,"Back of panel must not receive clicks");
        input.aim.position.z=0;router.update(panel,input);input.scroll=1;int total=0;
        for(int i=0;i<90;++i) {result=router.update(panel,input);for(const auto& e:result.events) if(e.kind==UiEventKind::Scroll) total+=e.value;}
        require(total>=600 && total<=720,"Held scroll must have bounded repeat independent of frame count");
        panel.cropX=400;panel.cropY=200;panel.cropWidth=300;panel.cropHeight=180;
        input.scroll=0;result=router.update(panel,input);
        require(result.x==550 && result.y==290,"Cropped panel must map back to native widget pixels");
        panel.interactionGroup=900;input.buttons=0;router.update(panel,input);
        input.buttons=1;router.update(panel,input);++panel.id;panel.cropX=800;
        result=router.update(panel,input);
        require(result.captured && result.x==950 && !count(result,UiEventKind::Up),"Item drag must cross independently placed windows in the same UI session");
        input.buttons=0;result=router.update(panel,input);
        require(count(result,UiEventKind::Up)==1,"Item drag must release in the destination window");

        // Hit selection and event routing must reject the same malformed data.
        // Otherwise an invalid front panel steals a valid window's pointer.
        auto invalidPanel=panel;
        invalidPanel.widthMeters=std::numeric_limits<float>::infinity();
        require(uiHit(invalidPanel,input.aim)<0,"Non-finite panel dimensions must not steal hit selection");
        invalidPanel=panel;invalidPanel.pose.orientation.w=2;
        require(uiHit(invalidPanel,input.aim)<0,"Invalid panel orientation must not receive a hit");
        auto invalidAim=input.aim;invalidAim.orientation.w=2;
        require(uiHit(panel,invalidAim)<0,"Invalid aim orientation must not receive a hit");
        invalidPanel=panel;invalidPanel.cropWidth=panel.widthPixels;
        require(uiHit(invalidPanel,input.aim)<0,"Crop must fit inside the native image before hit selection");
        input.buttons=1;router.update(panel,input);
        result=router.update(invalidPanel,input);
        require(!result.hover && !result.captured && count(result,UiEventKind::Up,0)==1,"Malformed crop must cancel its owned click without mapping out-of-range pixels");
        invalidPanel.cropX=std::numeric_limits<unsigned>::max();
        result=router.update(invalidPanel,input);
        require(!result.hover && !count(result,UiEventKind::Move),"Overflowing crop coordinates must never emit native movement");

        UiSpace space;OkvrGameState game{};OkvrFrameInput controls{};
        game.size=sizeof(game);game.abi=OKVR_GAME_ABI;game.ready=game.inGame=game.trackingOriginValid=1;game.worldScale=8.55f;game.absoluteTrackingOrigin.orientation[3]=1;
        game.absoluteTrackingOrigin.position[0]=1000;game.uiSurfaceCount=2;
        game.uiSurfaces[0]={17,OKVR_SURFACE_WRIST,0,550,1280,170,"HUD"};
        game.uiSurfaces[1]={18,OKVR_SURFACE_WINDOW,200,100,400,500,"Inventory"};
        controls.size=sizeof(controls);controls.abi=OKVR_GAME_ABI;controls.width=1280;controls.height=720;controls.active=controls.focused=1;
        controls.head.orientation[3]=1;controls.head.position[1]=1.7f;
        for(auto& h:controls.hands){h.grip.orientation[3]=h.aim.orientation[3]=1;h.tracked=h.aimTracked=1;}
        controls.hands[0].grip.position[0]=-.3f;controls.hands[0].grip.position[1]=1.2f;
        space.syncInteraction(game,controls);publishRawWrist(space,game,controls);const auto anchor=space.panels.at(18).world;
        require(!space.panels.at(17).surface.visible,"Resting wrist must leave the forward view clean");
        auto desk=space.panels.at(18).surface;
        require(desk.pose.position.y<1.3f && rotate(desk.pose.orientation,{0,0,1}).y>.4f,"Window must open low and tilted toward the viewer");
        assign(controls.head,{{-.3f,1.65f,.17f},{-.70710678f,0,0,.70710678f}});
        publishRawWrist(space,game,controls);
        const auto wrist=space.panels.at(17).surface.pose.position;
        require(space.panels.at(17).surface.visible,"Looking at the presented wrist should reveal controls");
        game.absoluteTrackingOrigin.position[0]+=85.5f;
        const auto rotated=yaw(.8f);game.absoluteTrackingOrigin.orientation[1]=rotated.y;game.absoluteTrackingOrigin.orientation[3]=rotated.w;
        controls.head.position[0]+=.5f;controls.hands[0].grip.position[0]+=.2f;
        space.syncInteraction(game,controls);
        require(std::abs(space.panels.at(17).surface.pose.position.x-wrist.x)<.0001f,"Interaction must retain the last rendered wrist during fresh controller motion");
        publishRawWrist(space,game,controls);
        const auto recovered=compose(uiPose(game.absoluteTrackingOrigin),space.panels.at(18).surface.pose,game.worldScale);
        require(std::abs(recovered.position.x-anchor.position.x)<.001f && std::abs(recovered.position.z-anchor.position.z)<.001f,"Walking, snap turn and head motion must preserve absolute window anchor");
        require(std::abs(space.panels.at(17).surface.pose.position.x-wrist.x-.2f)<.0001f,"Wrist render follows the matching solved left arm without moving a floating window");
        controls.hands[1].grip.position[0]+=.4f;space.syncInteraction(game,controls);
        require(std::abs(space.panels.at(17).surface.pose.position.x-wrist.x-.2f)<.0001f,"Right hand movement cannot move the left-arm HUD");
        controls.hands[1].secondary=1;space.input(controls,.011f);space.syncInteraction(game,controls);
        require(space.panels.size()==2,"B must not close or hide persistent native windows");
        // Aim right controller at the floating window and grab it, then move
        // while held. Releasing must preserve its final world transform.
        auto pose=space.panels.at(18).surface.pose;
        auto assign=[](OkvrPose& out,Pose p){out.position[0]=p.position.x;out.position[1]=p.position.y;out.position[2]=p.position.z;out.orientation[0]=p.orientation.x;out.orientation[1]=p.orientation.y;out.orientation[2]=p.orientation.z;out.orientation[3]=p.orientation.w;};
        // Exercise the complete wrist route, including hit selection and native
        // events. A mount-only check missed contradictory hand ownership gates.
        UiSpace wristSpace;auto wristGame=game;auto wristControls=controls;
        wristControls.head.position[0]=-.1f;
        wristGame.uiSurfaceCount=1;wristSpace.syncInteraction(wristGame,wristControls);publishRawWrist(wristSpace,wristGame,wristControls);
        const auto wristAim=compose(wristSpace.panels.at(17).surface.pose,{{0,0,.3f},{}});
        assign(wristControls.hands[1].aim,wristAim);
        wristControls.hands[0].aimTracked=0;
        wristSpace.input(wristControls,.011f);wristSpace.input(wristControls,.011f);
        require(wristSpace.pointerHand==1 && wristSpace.pointer.hover,"Right pointer must hover over the left forearm HUD");
        wristControls.hands[1].trigger=1;wristSpace.input(wristControls,.011f);
        require(wristSpace.pointer.captured && count(wristSpace.pointer,UiEventKind::Down,0)==1,"Right trigger must deliver a native wrist click");
        require(wristControls.uiInteractionActive && wristControls.uiTargetId==17,"Wrist click must reserve gameplay input and identify the native HUD");
        const auto validWristGrip=wristControls.hands[0].grip;
        wristControls.hands[0].grip.position[0]=std::numeric_limits<float>::quiet_NaN();
        wristSpace.syncInteraction(wristGame,wristControls);publishRawWrist(wristSpace,wristGame,wristControls);wristSpace.input(wristControls,.011f);
        require(!wristSpace.panels.at(17).surface.visible && !wristSpace.pointer.captured && count(wristSpace.pointer,UiEventKind::Up,0)==1,"Invalid tracked wrist pose must hide the HUD and release its owned click");
        wristControls.hands[0].grip=validWristGrip;wristControls.hands[1].trigger=0;
        wristSpace.syncInteraction(wristGame,wristControls);publishRawWrist(wristSpace,wristGame,wristControls);wristSpace.input(wristControls,.011f);
        wristControls.hands[1].trigger=1;wristSpace.input(wristControls,.011f);
        wristControls.hands[0].tracked=0;wristSpace.syncInteraction(wristGame,wristControls);wristSpace.input(wristControls,.011f);
        require(!wristSpace.pointer.captured && count(wristSpace.pointer,UiEventKind::Up,0)==1,"Losing the HUD arm must release its captured click");
        wristControls.hands[0].tracked=wristControls.hands[0].aimTracked=1;
        wristControls.hands[1].aimTracked=0;wristControls.hands[1].trigger=0;
        assign(wristControls.hands[0].aim,wristAim);wristControls.hands[0].trigger=1;
        wristSpace.syncInteraction(wristGame,wristControls);publishRawWrist(wristSpace,wristGame,wristControls);wristSpace.input(wristControls,.011f);wristSpace.input(wristControls,.011f);
        require(wristSpace.panels.at(17).surface.visible,"The self-pointer fixture must retain a visibly published wrist");
        require(!wristSpace.pointer.hover && !wristSpace.pointer.captured,"The HUD arm cannot operate its own wrist display");
        assign(controls.hands[1].aim,compose(pose,{{0,0,.5f},{}}));
        assign(controls.hands[1].grip,uiPose(controls.hands[1].aim));
        space.input(controls,.011f);space.input(controls,.011f);controls.hands[1].squeeze=1;space.input(controls,.011f);
        require(space.manipulating(),"Grip at a window must begin spatial manipulation");
        controls.hands[1].grip.position[1]+=.3f;space.input(controls,.011f);controls.hands[1].squeeze=0;space.input(controls,.011f);
        const auto moved=space.panels.at(18).world;space.syncInteraction(game,controls);
        require(!space.manipulating() && std::abs(moved.position.y-anchor.position.y-2.565f)<.001f,"Grip moves a panel in 3D and release pins it in the world");
        game.uiSurfaceCount=3;game.uiSurfaces[2]={19,OKVR_SURFACE_ADORNMENT,280,180,40,40,"Drag item",18};
        space.syncInteraction(game,controls);
        require(std::abs(space.panels.at(19).surface.widthMeters-space.panels.at(18).surface.widthMeters*.1f)<.0001f,"Dragged item preview must use its owner's pixel scale");
        auto localPreview=relativePose(space.panels.at(18).surface.pose,space.panels.at(19).surface.pose);
        require(std::abs(localPreview.position.z-.004f)<.0001f,"Drag preview must remain attached just above its destination panel");
        game.uiSurfaces[2].kind=OKVR_SURFACE_DRAG;game.uiSurfaces[2].x=600;
        space.target=18;space.pointer.x=400;space.pointer.y=350;space.syncInteraction(game,controls);
        localPreview=relativePose(space.panels.at(18).surface.pose,space.panels.at(19).surface.pose);
        require(std::abs(localPreview.position.x)<.0001f && std::abs(localPreview.position.y)<.0001f,"Drag icon must follow VR hit pixels even when native icon position uses the desktop mouse");
        game.uiSurfaceCount=1;space.syncInteraction(game,controls);
        require(!space.panels.count(18) && !space.panels.count(19) && space.panels.count(17),"Native close destroys its panel and transient previews");

        OkvrGameState switchGame{};OkvrFrameInput switchControls{};
        switchGame.inGame=switchGame.trackingOriginValid=1;switchGame.worldScale=1;
        switchGame.absoluteTrackingOrigin.orientation[3]=1;switchGame.uiSurfaceCount=1;
        switchGame.uiSurfaces[0]={30,OKVR_SURFACE_WINDOW,200,100,400,500,"Controller handoff"};
        switchControls.width=1280;switchControls.height=720;switchControls.active=switchControls.focused=1;
        switchControls.head.orientation[3]=1;
        for(auto& h:switchControls.hands){h.grip.orientation[3]=h.aim.orientation[3]=1;h.tracked=h.aimTracked=1;}
        UiSpace switchSpace;switchSpace.syncInteraction(switchGame,switchControls);
        const auto switchAim=compose(switchSpace.panels.at(30).surface.pose,{{0,0,.5f},{}});
        for(auto& h:switchControls.hands){assign(h.aim,switchAim);assign(h.grip,switchAim);}
        switchSpace.input(switchControls,.011f);
        require(switchSpace.pointerHand==1 && switchSpace.pointer.hover,"Unpressed controllers must preserve default right pointer ownership");
        switchControls.hands[0].trigger=1;switchSpace.input(switchControls,.011f);
        require(switchSpace.pointerHand==0 && switchSpace.pointer.captured && count(switchSpace.pointer,UiEventKind::Down,0)==1,"A fresh left trigger must click on the same frame that it takes pointer ownership");
        require(switchSpace.pointer.events.front().kind==UiEventKind::Move,"Controller handoff must move to the new ray before clicking");
        switchControls.hands[0].trigger=0;switchSpace.input(switchControls,.011f);switchSpace.input(switchControls,.011f);
        require(switchSpace.pointerHand==1,"Release must allow the right controller to recover pointer ownership");
        switchControls.hands[0].select=1;switchSpace.input(switchControls,.011f);
        require(switchSpace.pointerHand==0 && switchSpace.pointer.captured && count(switchSpace.pointer,UiEventKind::Down,0)==1,"A simple-controller select press must take ownership and click immediately");
        switchControls.hands[0].select=0;switchSpace.input(switchControls,.011f);switchSpace.input(switchControls,.011f);
        switchControls.hands[0].primary=1;switchSpace.input(switchControls,.011f);
        require(switchSpace.pointerHand==0 && switchSpace.pointer.captured && count(switchSpace.pointer,UiEventKind::Down,1)==1,"A left primary press must take ownership and deliver the contextual native action immediately");
        switchControls.hands[0].primary=0;switchSpace.input(switchControls,.011f);switchSpace.input(switchControls,.011f);
        switchControls.hands[0].aim.position[0]+=3;switchControls.hands[0].trigger=1;
        switchSpace.input(switchControls,.011f);
        assign(switchControls.hands[0].aim,switchAim);switchSpace.input(switchControls,.011f);
        require(switchSpace.pointerHand==0 && switchSpace.pointer.hover && !switchSpace.pointer.captured && !count(switchSpace.pointer,UiEventKind::Down),"Taking ownership with a previously held trigger must not replay a click");
        switchControls.hands[0].trigger=0;switchSpace.input(switchControls,.011f);
        switchControls.hands[0].squeeze=1;switchSpace.input(switchControls,.011f);
        require(switchSpace.pointerHand==0 && switchSpace.manipulating(),"A fresh left grip must grab on the same frame that it takes pointer ownership");
        const auto beforeInvalidGrip=switchSpace.panels.at(30).world;
        switchControls.hands[0].grip.position[0]=std::numeric_limits<float>::quiet_NaN();
        switchSpace.input(switchControls,.011f);
        require(!switchSpace.manipulating() && uiPoseValid(switchSpace.panels.at(30).world)
            && switchSpace.panels.at(30).world.position.x==beforeInvalidGrip.position.x,"Invalid tracked grip must release manipulation and preserve the last valid window anchor");
        switchControls.hands[0].squeeze=0;assign(switchControls.hands[0].grip,switchAim);
        switchControls.active=0;switchSpace.input(switchControls,.011f);
        switchControls.hands[0].trigger=1;switchControls.active=1;switchSpace.input(switchControls,.011f);
        require(!switchSpace.pointer.captured && !count(switchSpace.pointer,UiEventKind::Down),"Session activation must still suppress held trigger input after a handoff");
        switchGame.uiSurfaces[0].x=std::numeric_limits<int32_t>::max();
        switchGame.uiSurfaces[0].width=std::numeric_limits<int32_t>::max();
        switchSpace.syncInteraction(switchGame,switchControls);
        require(switchSpace.panels.empty(),"Overflowing native crop descriptors must be rejected without creating a panel");

        okvr_game::UiShortcutRouter shortcuts;
        okvr_game::UiShortcutContext native;
        native.available=native.world=true;
        OkvrFrameInput buttons{};buttons.active=buttons.focused=1;
        for(auto& h:buttons.hands){h.tracked=1;h.grip.orientation[3]=1;}
        {
            auto belt=buttons;okvr_game::UiShortcutRouter hip;
            assign(belt.head,{{0,1.7f,0},{}});
            auto& left=belt.hands[0];assign(left.grip,{{-.27f,.94f,0},{}});
            hip.update(belt,native);left.squeeze=1;
            require(hip.update(belt,native).menus==1 && !hip.update(belt,native).menus,"Hip squeeze toggles inventory once");
            belt.focused=0;hip.update(belt,native);belt.focused=1;
            require(!hip.update(belt,native).menus,"Focus recovery must not repeat a held hip squeeze");
            left.squeeze=0;hip.update(belt,native);left.squeeze=1;left.grip.position[1]=1.4f;
            require(!hip.update(belt,native).menus,"Raised grip cannot open inventory");
            left.grip.position[1]=.94f;
            require(!hip.update(belt,native).menus,"Moving a held grip into the belt cannot open inventory");
        }
        buttons.hands[0].primary=1;
        require(!shortcuts.update(buttons,native).menus,"Initial held menu button must wait for a tracked neutral sample");
        buttons.hands[0].secondary=1;
        require(shortcuts.update(buttons,native).menus==2,"Neutral recovery must arm each button independently");
        buttons.hands[0].primary=buttons.hands[0].secondary=0;shortcuts.update(buttons,native);
        buttons.hands[0].primary=1;
        require(shortcuts.update(buttons,native).menus==1,"Fresh left primary must retain inventory shortcut");
        require(!shortcuts.update(buttons,native).menus,"Held inventory shortcut must never repeat");
        buttons.hands[0].tracked=0;buttons.hands[0].primary=0;shortcuts.update(buttons,native);
        buttons.hands[0].tracked=1;buttons.hands[0].primary=1;
        require(!shortcuts.update(buttons,native).menus,"Tracking recovery with a physically held button must not open inventory");
        buttons.hands[0].primary=0;shortcuts.update(buttons,native);buttons.hands[0].primary=1;
        require(shortcuts.update(buttons,native).menus==1,"Tracking recovery must allow a new press after neutral");
        buttons.hands[0].grip.position[0]=std::numeric_limits<float>::quiet_NaN();
        buttons.hands[0].primary=0;shortcuts.update(buttons,native);
        buttons.hands[0].grip.position[0]=0;buttons.hands[0].primary=1;
        require(!shortcuts.update(buttons,native).menus,"Invalid tracked grip must disarm shortcuts until neutral recovery");
        buttons.hands[1].stickClick=1;
        require(shortcuts.update(buttons,native).replies==8,"An invalid or recovering left hand must not block a fresh right pause shortcut");
        native.dialogue=true;
        require(!shortcuts.update(buttons,native).replies,"A menu press held while dialogue opens must not select a reply");
        buttons.hands[0].primary=buttons.hands[0].secondary=buttons.hands[1].primary=buttons.hands[1].stickClick=0;
        shortcuts.update(buttons,native);
        buttons.hands[1].tracked=0;buttons.hands[1].primary=1;buttons.hands[0].secondary=1;
        require(shortcuts.update(buttons,native).replies==4,"Dialogue must accept the tracked left response without accepting an untracked right response");
        buttons.hands[1].tracked=1;
        require(!shortcuts.update(buttons,native).replies,"Held right reply must not fire when its controller recovers");
        buttons.hands[0].secondary=buttons.hands[1].primary=0;shortcuts.update(buttons,native);
        buttons.hands[0].primary=buttons.hands[0].secondary=buttons.hands[1].primary=buttons.hands[1].stickClick=1;
        require(shortcuts.update(buttons,native).replies==15,"All four native dialogue shortcut mappings must remain available");
        native.modal=true;buttons.hands[0].primary=buttons.hands[0].secondary=buttons.hands[1].primary=buttons.hands[1].stickClick=0;
        shortcuts.update(buttons,native);buttons.hands[1].primary=1;
        require(!shortcuts.update(buttons,native).replies,"An unrelated native modal must prevent direct dialogue response activation");
        native.modal=false;
        require(!shortcuts.update(buttons,native).replies,"Closing a modal must not replay its held response button");
        buttons.hands[1].primary=0;shortcuts.update(buttons,native);buttons.hands[1].primary=1;
        require(shortcuts.update(buttons,native).replies==1,"Dialogue shortcut must recover after modal close and neutral");
        native.dialogue=false;buttons.hands[1].primary=0;buttons.hands[0].primary=0;shortcuts.update(buttons,native);
        buttons.uiInteractionActive=1;shortcuts.update(buttons,native);buttons.hands[0].primary=1;
        require(!shortcuts.update(buttons,native).menus,"Pointer contextual click must not also open inventory");
        buttons.uiInteractionActive=0;
        require(!shortcuts.update(buttons,native).menus,"Pointer capture exit must not replay a held contextual click");
        buttons.hands[0].primary=0;shortcuts.update(buttons,native);
        native.modal=true;buttons.hands[0].primary=1;buttons.hands[1].stickClick=1;
        const auto modalActions=shortcuts.update(buttons,native);
        require(!modalActions.menus && !modalActions.replies,"A native modal must block inventory, stats and pause shortcuts");
        native.modal=false;shortcuts.update(buttons,native);
        buttons.hands[0].primary=buttons.hands[1].stickClick=0;shortcuts.update(buttons,native);
        native.editor=true;buttons.hands[0].secondary=1;
        require(!shortcuts.update(buttons,native).menus,"Character editor must not receive global stats shortcuts");
        native.editor=false;buttons.hands[0].secondary=0;shortcuts.update(buttons,native);
        buttons.focused=0;shortcuts.update(buttons,native);buttons.focused=1;buttons.hands[0].secondary=1;
        require(!shortcuts.update(buttons,native).menus,"Focus recovery must require a new stats press after neutral");
        buttons.hands[0].secondary=0;shortcuts.update(buttons,native);
        native.loading=true;shortcuts.update(buttons,native);native.loading=false;buttons.hands[0].secondary=1;
        require(!shortcuts.update(buttons,native).menus,"Loading recovery must not replay a held menu shortcut");
        buttons.hands[0].secondary=0;shortcuts.update(buttons,native);shortcuts.reset();buttons.hands[0].primary=1;
        require(!shortcuts.update(buttons,native).menus,"Stale queue cancellation must disarm held shortcuts");
        std::cout<<"VR UI solved-wrist frame joins, reach/orientation correction, ray mapping, left/right drag, recovery, panel lifetime and scrolling passed\n";
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
