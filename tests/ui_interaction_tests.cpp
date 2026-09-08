// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/ui_interaction.hpp"
#include "okvr/ui_space.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace okvr;
namespace {
void require(bool pass,const char* message) {if(!pass) throw std::runtime_error(message);}
int count(const UiPointerResult& r,UiEventKind kind,int value=-1) {int n=0;for(const auto& e:r.events) if(e.kind==kind && (value<0 || e.value==value)) ++n;return n;}
}
int main() {
    try {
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

        UiSpace space;OkvrGameState game{};OkvrFrameInput controls{};
        game.inGame=game.trackingOriginValid=1;game.worldScale=8.55f;game.absoluteTrackingOrigin.orientation[3]=1;
        game.absoluteTrackingOrigin.position[0]=1000;game.uiSurfaceCount=2;
        game.uiSurfaces[0]={17,OKVR_SURFACE_WRIST,0,550,1280,170,"HUD"};
        game.uiSurfaces[1]={18,OKVR_SURFACE_WINDOW,200,100,400,500,"Inventory"};
        controls.width=1280;controls.height=720;controls.active=controls.focused=1;
        controls.head.orientation[3]=1;controls.head.position[1]=1.7f;
        for(auto& h:controls.hands){h.grip.orientation[3]=h.aim.orientation[3]=1;h.tracked=h.aimTracked=1;}
        controls.hands[0].grip.position[0]=-.3f;controls.hands[0].grip.position[1]=1.2f;
        space.sync(game,controls);const auto anchor=space.panels.at(18).world;
        const auto wrist=space.panels.at(17).surface.pose.position;
        require(space.panels.at(17).surface.visible,"Left arm HUD is available immediately in game");
        game.absoluteTrackingOrigin.position[0]+=85.5f;
        const auto rotated=yaw(.8f);game.absoluteTrackingOrigin.orientation[1]=rotated.y;game.absoluteTrackingOrigin.orientation[3]=rotated.w;
        controls.head.position[0]+=.5f;controls.hands[0].grip.position[0]+=.2f;
        space.sync(game,controls);
        const auto recovered=compose(uiPose(game.absoluteTrackingOrigin),space.panels.at(18).surface.pose,game.worldScale);
        require(std::abs(recovered.position.x-anchor.position.x)<.001f && std::abs(recovered.position.z-anchor.position.z)<.001f,"Walking, snap turn and head motion must preserve absolute window anchor");
        require(std::abs(space.panels.at(17).surface.pose.position.x-wrist.x-.2f)<.0001f,"Wrist panel follows left controller without moving a floating window");
        controls.hands[1].grip.position[0]+=.4f;space.sync(game,controls);
        require(std::abs(space.panels.at(17).surface.pose.position.x-wrist.x-.2f)<.0001f,"Right hand movement cannot move the left-arm HUD");
        controls.hands[1].secondary=1;space.input(controls,.011f);space.sync(game,controls);
        require(space.panels.size()==2,"B must not close or hide persistent native windows");
        // Aim right controller at the floating window and grab it, then move
        // while held. Releasing must preserve its final world transform.
        auto pose=space.panels.at(18).surface.pose;
        auto assign=[](OkvrPose& out,Pose p){out.position[0]=p.position.x;out.position[1]=p.position.y;out.position[2]=p.position.z;out.orientation[0]=p.orientation.x;out.orientation[1]=p.orientation.y;out.orientation[2]=p.orientation.z;out.orientation[3]=p.orientation.w;};
        // Exercise the complete wrist route, including hit selection and native
        // events. A mount-only check missed contradictory hand ownership gates.
        UiSpace wristSpace;auto wristGame=game;auto wristControls=controls;
        wristGame.uiSurfaceCount=1;wristSpace.sync(wristGame,wristControls);
        const auto wristAim=compose(wristSpace.panels.at(17).surface.pose,{{0,0,.3f},{}});
        assign(wristControls.hands[1].aim,wristAim);
        wristControls.hands[0].aimTracked=0;
        wristSpace.input(wristControls,.011f);wristSpace.input(wristControls,.011f);
        require(wristSpace.pointerHand==1 && wristSpace.pointer.hover,"Right pointer must hover over the left forearm HUD");
        wristControls.hands[1].trigger=1;wristSpace.input(wristControls,.011f);
        require(wristSpace.pointer.captured && count(wristSpace.pointer,UiEventKind::Down,0)==1,"Right trigger must deliver a native wrist click");
        require(wristControls.uiInteractionActive && wristControls.uiTargetId==17,"Wrist click must reserve gameplay input and identify the native HUD");
        wristControls.hands[0].tracked=0;wristSpace.sync(wristGame,wristControls);wristSpace.input(wristControls,.011f);
        require(!wristSpace.pointer.captured && count(wristSpace.pointer,UiEventKind::Up,0)==1,"Losing the HUD arm must release its captured click");
        wristControls.hands[0].tracked=wristControls.hands[0].aimTracked=1;
        wristControls.hands[1].aimTracked=0;wristControls.hands[1].trigger=0;
        assign(wristControls.hands[0].aim,wristAim);wristControls.hands[0].trigger=1;
        wristSpace.sync(wristGame,wristControls);wristSpace.input(wristControls,.011f);wristSpace.input(wristControls,.011f);
        require(!wristSpace.pointer.hover && !wristSpace.pointer.captured,"The HUD arm cannot operate its own wrist display");
        assign(controls.hands[1].aim,compose(pose,{{0,0,.5f},{}}));
        assign(controls.hands[1].grip,uiPose(controls.hands[1].aim));
        space.input(controls,.011f);space.input(controls,.011f);controls.hands[1].squeeze=1;space.input(controls,.011f);
        require(space.manipulating(),"Grip at a window must begin spatial manipulation");
        controls.hands[1].grip.position[1]+=.3f;space.input(controls,.011f);controls.hands[1].squeeze=0;space.input(controls,.011f);
        const auto moved=space.panels.at(18).world;space.sync(game,controls);
        require(!space.manipulating() && std::abs(moved.position.y-anchor.position.y-2.565f)<.001f,"Grip moves a panel in 3D and release pins it in the world");
        game.uiSurfaceCount=3;game.uiSurfaces[2]={19,OKVR_SURFACE_ADORNMENT,280,180,40,40,"Drag item",18};
        space.sync(game,controls);
        require(std::abs(space.panels.at(19).surface.widthMeters-space.panels.at(18).surface.widthMeters*.1f)<.0001f,"Dragged item preview must use its owner's pixel scale");
        auto localPreview=relativePose(space.panels.at(18).surface.pose,space.panels.at(19).surface.pose);
        require(std::abs(localPreview.position.z-.004f)<.0001f,"Drag preview must remain attached just above its destination panel");
        game.uiSurfaces[2].kind=OKVR_SURFACE_DRAG;game.uiSurfaces[2].x=600;
        space.target=18;space.pointer.x=400;space.pointer.y=350;space.sync(game,controls);
        localPreview=relativePose(space.panels.at(18).surface.pose,space.panels.at(19).surface.pose);
        require(std::abs(localPreview.position.x)<.0001f && std::abs(localPreview.position.y)<.0001f,"Drag icon must follow VR hit pixels even when native icon position uses the desktop mouse");
        game.uiSurfaceCount=1;space.sync(game,controls);
        require(!space.panels.count(18) && !space.panels.count(19) && space.panels.count(17),"Native close destroys its panel and transient previews");
        std::cout<<"VR UI ray mapping, left/right drag, off-panel release, focus/tracking recovery, panel lifetime and scrolling passed\n";
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
