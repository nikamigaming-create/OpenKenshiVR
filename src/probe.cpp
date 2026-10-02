// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/xr_host.hpp"
#include "okvr/test_scene.hpp"
#include "okvr/log.hpp"
#include <iostream>
#include <fstream>
#include <chrono>
#include <charconv>
#include <cstdlib>
#include <string>
int main(int argc,char** argv) {
    using namespace okvr;
    try {
        unsigned frames=120;
        bool exerciseHaptics=false,hapticAccepted=false;
        std::filesystem::path output="local/probe";
        for(int i=1;i<argc;++i) {
            if(std::string(argv[i])=="--frames" && i+1<argc) {
                const std::string value=argv[++i];
                const auto parsed=std::from_chars(value.data(),value.data()+value.size(),frames);
                if(parsed.ec!=std::errc{} || parsed.ptr!=value.data()+value.size())
                    throw std::runtime_error("Frame count must be an integer in 1..10000");
            }
            else if(std::string(argv[i])=="--out" && i+1<argc) output=argv[++i];
            else if(std::string(argv[i])=="--exercise-haptics") exerciseHaptics=true;
            else throw std::runtime_error("Usage: okvr_probe [--frames N] [--out DIRECTORY] [--exercise-haptics]");
        }
        if(frames<1 || frames>10000) throw std::runtime_error("Frame count must be 1..10000");
        std::filesystem::create_directories(output);
        ComPtr<ID3D11Device> device;
        D3D_FEATURE_LEVEL level=D3D_FEATURE_LEVEL_11_0;
        HRESULT result=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,&level,1,D3D11_SDK_VERSION,&device,nullptr,nullptr);
        if(FAILED(result)) throw std::runtime_error("D3D11 device creation failed");
        XrHost xr; xr.initialize(device.Get(),1280,720,DXGI_FORMAT_R8G8B8A8_UNORM);
        TestScene scene(device.Get(),1280,720);
        std::ofstream trace;
        trace.exceptions(std::ios::failbit|std::ios::badbit);
        trace.open(output/"frames.csv");
        trace<<"frame,predicted_time,head_x,head_y,head_z,left_x,right_x,left_tracked,right_tracked,left_select,right_select,left_stick_x,left_stick_y,right_stick_x,right_stick_y,focused,right_aim_tracked,right_trigger,right_squeeze,right_primary,right_secondary,right_stick_click,right_menu,haptic_accepted\n";
        const auto start=std::chrono::steady_clock::now();
        while(xr.submittedFrames()<frames && !xr.exiting()) {
            if(std::chrono::steady_clock::now()-start>std::chrono::seconds(45)) throw std::runtime_error("Timed out waiting for simulator frames");
            if(!xr.begin()) { Sleep(5); continue; }
            auto* target=xr.acquireStereoTarget();
            scene.renderStereo(target,xr.eye(0),xr.eye(1),xr.hand(0),xr.hand(1));
            if(xr.submittedFrames()==frames-1) {
                scene.save(target,0,output/"left.bmp"); scene.save(target,1,output/"right.bmp");
            }
            xr.releaseStereoTarget();
            const auto head=xr.head(); const auto& l=xr.hand(0); const auto& r=xr.hand(1);
            if(exerciseHaptics && !hapticAccepted && xr.focused()) {
                if(xr.haptic(2,.1f,.01f) || xr.haptic(1,.1f,0)) throw std::runtime_error("Invalid haptic request was accepted");
                hapticAccepted=xr.haptic(1,.1f,.01f);
            }
            trace<<xr.submittedFrames()<<','<<xr.predictedTime()<<','<<head.position.x<<','<<head.position.y<<','<<head.position.z<<','<<xr.eye(0).pose.position.x<<','<<xr.eye(1).pose.position.x<<','<<l.tracked<<','<<r.tracked<<','<<l.select<<','<<r.select<<','<<l.stickX<<','<<l.stickY<<','<<r.stickX<<','<<r.stickY<<','<<xr.focused()<<','<<r.aimTracked<<','<<r.trigger<<','<<r.squeeze<<','<<r.primary<<','<<r.secondary<<','<<r.stickClick<<','<<r.menu<<','<<hapticAccepted<<'\n';
            xr.end();
        }
        if(xr.submittedFrames()!=frames) throw std::runtime_error("Runtime exited before completing requested frames");
        if(exerciseHaptics && !hapticAccepted) throw std::runtime_error("Runtime did not accept haptic action");
        trace.close();
        scene.writeMetrics(output/"metrics.json");
        std::cout<<"Submitted "<<xr.submittedFrames()<<" single-pass stereo frames (one draw, two GPU instances, zero eye copies). Captures: "<<output.string()<<'\n';
        log("Probe passed: %llu stereo frames",xr.submittedFrames());
        return 0;
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; log("Probe failed: %s",e.what()); return 1; }
}
