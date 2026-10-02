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
    const Pose raw{{-.3f,1.2f,-.4f},yaw(.7f)},mount{{0,.045f,.17f},{-.5f,.5f,.5f,.5f}};
    // The native wrist's bind calibration differs from the controller axes.
    // Equal target/actual wrist poses must preserve the existing grip mount.
    const Pose target=compose(raw,{{},{-.70710678f,0,0,.70710678f}});
    assign(input.hands[0].grip,raw);assign(game.handControllerWrist[0],target);assign(game.handTarget[0],target);assign(game.handActual[0],target);
    space.syncInteraction(game,input);
    require(!space.panels.at(17).surface.visible,"A new wrist panel must not accept interaction before any rendered publication");
    space.syncRender(game,input);
    require(space.panels.at(17).surface.visible,"A valid same-frame solved wrist must render even without handsReady");
    const auto rawMount=compose(raw,mount);
    requirePose(space.panels.at(17).surface.pose,rawMount,"A matching native wrist must not reinterpret the mount in bone axes or world units");

    const Vec3 clamp{.2f,-.1f,.12f};Pose actual=target;actual.position=actual.position+clamp;
    assign(game.handActual[0],actual);game.handReachClamp[0]=.25f;game.handsReady=0;
    space.syncRender(game,input);
    require(space.panels.at(17).surface.visible,"Reach-clamped publication must attach to the actual arm rather than hide by handsReady");
    requirePose(space.panels.at(17).surface.pose,{rawMount.position+clamp,rawMount.orientation},"Reach clamping must translate the calibrated wrist HUD onto the solved native arm");

    // A two-hand support target intentionally differs from the original
    // calibrated wrist. An exact solve (actual==target) must retain that shift.
    Pose supportTarget=target;supportTarget.position=supportTarget.position+Vec3{-.08f,.03f,.1f};
    const auto delta=yaw(1.5707963268f);supportTarget.orientation=multiply(delta,target.orientation);
    actual=supportTarget;game.supportGripReady=1;
    assign(game.handTarget[0],supportTarget);assign(game.handActual[0],actual);
    space.syncRender(game,input);
    const Pose supported{actual.position+rotate(delta,rawMount.position-target.position),multiply(delta,rawMount.orientation)};
    requirePose(space.panels.at(17).surface.pose,supported,"An exact support-grip solve must move and rotate the HUD onto the actual wrist using its original calibration");
    actual.position=actual.position+clamp;assign(game.handActual[0],actual);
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
    require(space.pointer.captured && input.uiTargetId==17 && space.pointer.x==640 && space.pointer.y==635
        && count(space.pointer,UiEventKind::Down,0)==1,"Fresh right aim must click the visible clamped HUD at its native crop center");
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
    for(unsigned source=0;source<4;++source) {
        game=validGame;input=validInput;
        OkvrPose& pose=source==0?game.handTarget[0]:source==1?game.handActual[0]:source==2?game.handControllerWrist[0]:input.hands[0].grip;
        pose.orientation[0]=pose.orientation[1]=pose.orientation[2]=pose.orientation[3]=0;
        hidden(game,input,"Missing final target, reference, solved wrist or raw grip must hide the current wrist overlay");
        game=validGame;input=validInput;
        OkvrPose& nonfinite=source==0?game.handTarget[0]:source==1?game.handActual[0]:source==2?game.handControllerWrist[0]:input.hands[0].grip;
        nonfinite.position[1]=std::numeric_limits<float>::quiet_NaN();
        hidden(game,input,"Nonfinite final target, reference, solved wrist or raw grip must hide the current wrist overlay");
        game=validGame;input=validInput;
        OkvrPose& malformed=source==0?game.handTarget[0]:source==1?game.handActual[0]:source==2?game.handControllerWrist[0]:input.hands[0].grip;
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
        input.hands[1].aimTracked=1;
        space.syncInteraction(game,input);publishRawWrist(space,game,input);
        assign(input.hands[1].aim,compose(space.panels.at(17).surface.pose,{{0,0,.35f},{}}));
        space.input(input,.011f);
        require(space.pointer.hover && space.pointerHand==1,"Inspection fixture must begin over the rendered wrist with a valid right ray");
    };
    setup();const auto mount=space.panels.at(17).surface.pose;
    input.hands[0].squeeze=1;space.input(input,.011f);
    require(!space.manipulating() && !count(space.pointer,UiEventKind::Down),"Wrist inspection must not grab a window or generate a native mouse press");
    space.syncInteraction(game,input);
    require(std::abs(space.panels.at(17).surface.widthMeters-.34f)<.0001f,"Inspection request must keep the previously rendered hit rectangle until render");
    publishRawWrist(space,game,input);
    require(std::abs(space.panels.at(17).surface.widthMeters-.8f)<.0001f && std::abs(space.panels.at(17).surface.heightMeters-.075f)<.0001f,
        "Inspection must enlarge the native 4K crop to 0.8m without distorting its aspect");
    requirePose(space.panels.at(17).surface.pose,mount,"Inspection must preserve the calibrated wrist mount and orientation");
    space.syncInteraction(game,input);
    require(std::abs(space.panels.at(17).surface.widthMeters-.8f)<.0001f,"Interaction must retain the submitted enlarged wrist extents");
    assign(input.hands[1].aim,compose(mount,{{.32f,0,.35f},{}}));space.input(input,.011f);
    input.hands[1].trigger=1;space.input(input,.011f);
    require(space.pointer.captured && count(space.pointer,UiEventKind::Down,0)==1 && std::abs(space.pointer.x-3456)<=1 && std::abs(space.pointer.y-1980)<=1,
        "Enlarged wrist controls must map the visible 90-percent crop position into native 4K pixels");
    input.hands[1].trigger=0;space.input(input,.011f);
    assign(input.hands[1].aim,{{20,20,20},{}});space.input(input,.011f);publishRawWrist(space,game,input);
    require(!space.pointer.hover && input.uiInteractionActive && std::abs(space.panels.at(17).surface.widthMeters-.8f)<.0001f,
        "Held inspection must reserve UI input and avoid size oscillation when the ray leaves its edge");
    input.hands[0].squeeze=0;space.input(input,.011f);space.syncInteraction(game,input);
    require(std::abs(space.panels.at(17).surface.widthMeters-.8f)<.0001f,"Inspection release must not shrink an invisible hit rectangle before its next render");
    publishRawWrist(space,game,input);
    require(std::abs(space.panels.at(17).surface.widthMeters-.34f)<.0001f,"Releasing left grip must restore forearm size on render");

    for(unsigned loss=0;loss<4;++loss) {
        setup();input.hands[0].squeeze=1;space.input(input,.011f);publishRawWrist(space,game,input);
        if(loss==0)input.focused=0;
        else if(loss==1)input.hands[0].tracked=0;
        else if(loss==2)input.hands[0].grip.position[0]=std::numeric_limits<float>::quiet_NaN();
        else input.hands[1].aimTracked=0;
        space.input(input,.011f);publishRawWrist(space,game,input);
        require(std::abs(space.panels.at(17).surface.widthMeters-.34f)<.0001f,"Focus or tracking loss must cancel inspection");
        input.focused=1;input.hands[0].tracked=1;assign(input.hands[0].grip,{{-.25f,1.4f,-.45f},yaw(.25f)});input.hands[1].aimTracked=1;
        publishRawWrist(space,game,input);space.input(input,.011f);publishRawWrist(space,game,input);
        require(std::abs(space.panels.at(17).surface.widthMeters-.34f)<.0001f,"Held squeeze on recovery must not reopen inspection");
        input.hands[0].squeeze=0;space.input(input,.011f);input.hands[0].squeeze=1;space.input(input,.011f);publishRawWrist(space,game,input);
        require(std::abs(space.panels.at(17).surface.widthMeters-.8f)<.0001f,"Neutral then fresh tracked squeeze must recover inspection");
    }
    setup();assign(input.hands[1].aim,compose(space.panels.at(18).surface.pose,{{0,0,.35f},{}}));
    space.input(input,.011f);input.hands[0].squeeze=1;space.input(input,.011f);publishRawWrist(space,game,input);
    require(std::abs(space.panels.at(17).surface.widthMeters-.34f)<.0001f,"Pointing at an independent native window must not enlarge the wrist");
    assign(input.hands[1].aim,compose(space.panels.at(17).surface.pose,{{0,0,.35f},{}}));space.input(input,.011f);publishRawWrist(space,game,input);
    require(std::abs(space.panels.at(17).surface.widthMeters-.34f)<.0001f,"Entering the HUD while left grip is already held must not start inspection");
    input.hands[0].squeeze=0;space.input(input,.011f);input.hands[1].trigger=1;space.input(input,.011f);
    require(space.pointer.captured,"Drag exclusion fixture must capture a native HUD control");
    input.hands[0].squeeze=1;space.input(input,.011f);publishRawWrist(space,game,input);
    require(std::abs(space.panels.at(17).surface.widthMeters-.34f)<.0001f,"An existing native widget drag must not change inspection scale");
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
    require(space.pointerHand==1 && !space.pointer.captured && !count(space.pointer,UiEventKind::Down) && std::abs(space.panels.at(17).surface.widthMeters-.8f)<.0001f,
        "Inspection takeover must not replay a right trigger already held before the ray entered the wrist");
}
}
int main() {
    try {
        wristRenderPublication();
        inactiveHandRecovery();
        wristInspection();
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
        const auto wrist=space.panels.at(17).surface.pose.position;
        require(space.panels.at(17).surface.visible,"Left arm HUD is available immediately in game");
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
