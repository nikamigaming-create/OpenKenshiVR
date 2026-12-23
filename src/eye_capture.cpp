// SPDX-License-Identifier: GPL-3.0-or-later
#include <windows.h>
#include <wrl/client.h>
#include <cstdio>
#include <string>
#include <vector>
#include <sstream>
#include <iomanip>
#include <locale>
#include <algorithm>
#include <cmath>
#include <exception>
#include <iterator>
#include "okvr/eye_capture.hpp"
#include "okvr/ui_interaction.hpp"
#include "okvr/log.hpp"
namespace okvr {
namespace {
void poseJson(std::ostream& out,const OkvrPose& p) {
    out<<"{\"position\":["<<p.position[0]<<','<<p.position[1]<<','<<p.position[2]<<"],\"orientation_xyzw\":["<<p.orientation[0]<<','<<p.orientation[1]<<','<<p.orientation[2]<<','<<p.orientation[3]<<"]}";
}
void surfaceJson(std::ostream& out,const UiSurface& surface) {
    const auto& p=surface.pose;
    out<<"{\"id\":"<<surface.id<<",\"shape\":"<<unsigned(surface.shape)<<",\"capture_id\":"<<surface.captureId<<",\"interaction_group\":"<<surface.interactionGroup
       <<",\"pose_xr_local\":{\"position\":["<<p.position.x<<','<<p.position.y<<','<<p.position.z
       <<"],\"orientation_xyzw\":["<<p.orientation.x<<','<<p.orientation.y<<','<<p.orientation.z<<','<<p.orientation.w<<"]}"
       <<",\"radial_scale\":["<<surface.taper.center.x<<','<<surface.taper.center.y<<','<<surface.taper.center.z
       <<','<<surface.taper.slope.x<<','<<surface.taper.slope.y<<','<<surface.taper.slope.z<<"]"
       <<",\"size_meters\":["<<surface.widthMeters<<','<<surface.heightMeters<<"],\"pixel_extent\":["<<surface.widthPixels<<','<<surface.heightPixels
       <<"],\"crop_pixels\":["<<surface.cropX<<','<<surface.cropY<<','<<uiWidth(surface)<<','<<uiHeight(surface)<<"]";
    if(surface.mesh)out<<",\"mesh_vertices\":"<<surface.mesh->size();
    const auto& r=surface.preview;
    if(surface.contactHand)out<<",\"pack_contact_hand\":"<<surface.contactHand;
    if(surface.turningFlap)out<<",\"turning_flap\":true";
    else if(r.mode)out<<",\"footprint\":["<<r.left<<','<<r.top<<','<<r.right<<','<<r.bottom<<','<<r.mode<<']';
    out<<'}';
}
void textJson(std::ostream& out,const char* value,size_t capacity) {
    out<<'"';for(const unsigned char* p=reinterpret_cast<const unsigned char*>(value);capacity && *p;++p,--capacity) {
        if(*p=='"' || *p=='\\')out<<'\\'<<char(*p);
        else if(*p<32){char escaped[7];snprintf(escaped,sizeof(escaped),"\\u%04x",unsigned(*p));out<<escaped;}
        else out<<char(*p);
    }out<<'"';
}
bool finitePose(const OkvrPose& value) {
    return std::all_of(std::begin(value.position),std::end(value.position),[](float v){return std::isfinite(v);}) &&
           std::all_of(std::begin(value.orientation),std::end(value.orientation),[](float v){return std::isfinite(v);});
}
bool finiteMetadata(const OkvrFrameInput& input,const OkvrGameState& game) {
    if(!finitePose(input.head) || !finitePose(game.trackingOrigin) || !finitePose(game.absoluteTrackingOrigin) ||
       !finitePose(game.heldWeaponWorld) || !std::isfinite(game.worldScale))return false;
    for(unsigned i=0;i<2;++i) {
        if(!finitePose(input.hands[i].grip) || !finitePose(input.hands[i].aim) || !finitePose(input.eyePose[i]) ||
           !finitePose(game.handTarget[i]) || !finitePose(game.elbowActual[i]) || !finitePose(game.handActual[i]) || !finitePose(game.handControllerWrist[i]) ||
           !std::isfinite(input.hands[i].trigger) || !std::isfinite(input.hands[i].squeeze) ||
           !std::isfinite(game.handReachClamp[i]) || !std::isfinite(game.handSolveError[i]) ||
           !std::all_of(std::begin(input.eyeProjection[i]),std::end(input.eyeProjection[i]),[](float v){return std::isfinite(v);}))return false;
    }
    return true;
}
void keyJson(std::ostream& out,const OkvrObjectKey& key) {
    out<<'['<<key.type<<','<<key.container<<','<<key.containerSerial<<','<<key.index<<','<<key.serial<<']';
}
bool writeText(const std::wstring& path,const std::string& value) {
    FILE* file=nullptr;_wfopen_s(&file,path.c_str(),L"wb");if(!file)return false;
    const bool written=fwrite(value.data(),1,value.size(),file)==value.size();return fclose(file)==0 && written;
}
bool publishLatest(const std::wstring& temporary,const std::wstring& latest) {
    // A diagnostic reader can briefly hold latest.json without delete
    // sharing. Keep the per-frame record independent and bound the retry.
    for(unsigned attempt=0;;++attempt) {
        if(MoveFileExW(temporary.c_str(),latest.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return true;
        const DWORD error=GetLastError();
        if(attempt>=2 || (error!=ERROR_SHARING_VIOLATION && error!=ERROR_ACCESS_DENIED)) {
            DeleteFileW(temporary.c_str());
            SetLastError(error);
            return false;
        }
        Sleep(1);
    }
}
}
void captureEyeImages(ID3D11DeviceContext* context,ID3D11Texture2D* eyes,
                      uint64_t frame,uint64_t submitted,const OkvrFrameInput& input,const OkvrGameState& game,
                      const UiSurface* renderedSurfaces,unsigned renderedSurfaceCount,bool gearDepth) noexcept {
    try {
    if(submitted<3 || !context || !eyes)return;
    static ULONGLONG nextPoll=0;
    const auto now=GetTickCount64();if(now<nextPoll)return;nextPoll=now+200;
    wchar_t directory[32768];const auto n=GetEnvironmentVariableW(L"OKVR_CAPTURE_DIR",directory,32768);
    if(!n || n>=32768)return;
    const std::wstring root=directory,request=root+L"\\capture-request.txt";
    if(GetFileAttributesW(request.c_str())==INVALID_FILE_ATTRIBUTES)return;
    if(input.frameId!=frame || game.frameId!=frame || input.abi!=OKVR_GAME_ABI || game.abi!=OKVR_GAME_ABI ||
       input.size!=sizeof(input) || game.size!=sizeof(game)) {
        log("Eye capture rejected an unmatched input/game/image frame");return;
    }
    if(!finiteMetadata(input,game)) {log("Eye capture rejected non-finite pose or metadata values");return;}
    if(renderedSurfaceCount>OKVR_MAX_UI_SURFACES || (renderedSurfaceCount && !renderedSurfaces)) {
        log("Eye capture rejected invalid rendered UI surface array");return;
    }
    for(unsigned i=0;i<renderedSurfaceCount;++i) {
        const auto& s=renderedSurfaces[i];
        const auto& r=s.preview;
        if(!uiSurfaceValid(s) || !std::isfinite(r.left) || !std::isfinite(r.top) ||
           !std::isfinite(r.right) || !std::isfinite(r.bottom) || !std::isfinite(r.mode) || s.contactHand>2) {
            log("Eye capture rejected invalid rendered UI surface metadata");return;
        }
    }
    D3D11_TEXTURE2D_DESC desc{};eyes->GetDesc(&desc);
    const bool rgba=desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM || desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    const bool bgra=desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM || desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    if((!rgba&&!bgra) || desc.ArraySize!=2 || desc.SampleDesc.Count!=1 || !desc.Width || !desc.Height ||
       desc.Width>8192 || desc.Height>8192 || (!game.uiWidth && (input.width!=desc.Width || input.height!=desc.Height))) {
        log("Eye capture rejected unsupported texture format/extent");return;
    }
    Microsoft::WRL::ComPtr<ID3D11Device> device;context->GetDevice(&device);
    auto stagingDesc=desc;stagingDesc.MipLevels=1;stagingDesc.ArraySize=1;
    stagingDesc.Usage=D3D11_USAGE_STAGING;stagingDesc.BindFlags=0;stagingDesc.MiscFlags=0;stagingDesc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
    if(FAILED(device->CreateTexture2D(&stagingDesc,nullptr,&staging))) {log("Eye capture staging allocation failed");return;}
    std::vector<unsigned char> row(desc.Width*4);
    if(!DeleteFileW(request.c_str()))return;
    bool complete=true;
    for(unsigned eye=0;eye<2;++eye) {
        const auto path=root+L"\\pid-"+std::to_wstring(GetCurrentProcessId())+L"-frame-"+std::to_wstring(frame)+(eye?L"-right.bmp":L"-left.bmp");
        context->CopySubresourceRegion(staging.Get(),0,0,0,0,eyes,D3D11CalcSubresource(0,eye,desc.MipLevels),nullptr);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if(FAILED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped))){complete=false;break;}
        FILE* file=nullptr;_wfopen_s(&file,path.c_str(),L"wb");
        if(file) {
            BITMAPFILEHEADER header{};header.bfType=0x4d42;header.bfOffBits=sizeof(header)+sizeof(BITMAPINFOHEADER);header.bfSize=header.bfOffBits+desc.Width*desc.Height*4;
            BITMAPINFOHEADER info{};info.biSize=sizeof(info);info.biWidth=desc.Width;info.biHeight=-LONG(desc.Height);info.biPlanes=1;info.biBitCount=32;info.biCompression=BI_RGB;
            complete=complete && fwrite(&header,sizeof(header),1,file)==1 && fwrite(&info,sizeof(info),1,file)==1;
            for(UINT y=0;y<desc.Height;++y) {
                const auto source=static_cast<const unsigned char*>(mapped.pData)+size_t(y)*mapped.RowPitch;
                for(UINT x=0;x<desc.Width;++x) {
                    row[x*4]=source[x*4+(rgba?2:0)];row[x*4+1]=source[x*4+1];row[x*4+2]=source[x*4+(rgba?0:2)];row[x*4+3]=255;
                }
                if(fwrite(row.data(),1,row.size(),file)!=row.size())complete=false;
            }
            if(fclose(file)!=0)complete=false;
        } else complete=false;
        context->Unmap(staging.Get(),0);
    }
    if(complete) {
        const auto temporary=root+L"\\latest-pid-"+std::to_wstring(GetCurrentProcessId())+L"-frame-"+std::to_wstring(frame)+L".tmp",latest=root+L"\\latest.json";
        std::ostringstream out;out.imbue(std::locale::classic());out<<std::setprecision(9);
        out<<"{\"schema\":2,\"abi\":"<<OKVR_GAME_ABI<<",\"pid\":"<<GetCurrentProcessId()<<",\"frame\":"<<frame<<",\"submitted\":"<<submitted
           <<",\"source_input_frame\":"<<input.frameId<<",\"source_game_frame\":"<<game.frameId<<",\"capture_tick_ms\":"<<GetTickCount64()
           <<",\"predicted_display_time\":"<<input.predictedTime<<",\"predicted_time_clock\":\"OpenXR XrTime nanoseconds\",\"width\":"<<desc.Width<<",\"height\":"<<desc.Height
           <<",\"in_game\":"<<(game.inGame?"true":"false")<<",\"loading\":"<<(game.loading?"true":"false")<<",\"paused\":"<<(game.gamePaused?"true":"false")
           <<",\"focused\":"<<(input.focused?"true":"false")<<",\"hands\":"<<game.handsReady<<",\"weapon\":"<<(game.heldWeaponReady?"true":"false")
           <<",\"weapon_present\":"<<(game.weaponPresent?"true":"false")<<",\"weapon_name\":";textJson(out,game.weaponName,sizeof(game.weaponName));
        out<<",\"character_key\":";keyJson(out,game.characterKey);out<<",\"weapon_key\":";keyJson(out,game.weaponKey);
        const char* modes[]={"tracked","stock","camera","palette","arms"};out<<",\"rig_mode\":";textJson(out,game.rigMode<5?modes[game.rigMode]:"unknown",8);
        out<<",\"head_xr_local\":";poseJson(out,input.head);out<<",\"hand_samples\":[";
        for(unsigned hand=0;hand<2;++hand) {
            if(hand)out<<',';const auto& sample=input.hands[hand];
            out<<"{\"grip_tracked\":"<<(sample.tracked?"true":"false")<<",\"aim_tracked\":"<<(sample.aimTracked?"true":"false")<<",\"grip_xr_local\":";poseJson(out,sample.grip);
            out<<",\"aim_xr_local\":";poseJson(out,sample.aim);out<<",\"controller_wrist_reference_xr_local\":";poseJson(out,game.handControllerWrist[hand]);
            out<<",\"solver_target_xr_local\":";poseJson(out,game.handTarget[hand]);
            out<<",\"native_wrist_xr_local\":";poseJson(out,game.handActual[hand]);
            out<<",\"elbow_xr_local\":";poseJson(out,game.elbowActual[hand]);out<<",\"reach_clamp_m\":"<<game.handReachClamp[hand]<<",\"solve_error_m\":"<<game.handSolveError[hand]
               <<",\"trigger\":"<<sample.trigger<<",\"squeeze\":"<<sample.squeeze<<",\"primary\":"<<sample.primary<<",\"secondary\":"<<sample.secondary<<'}';
        }
        out<<"],\"eyes\":[";for(unsigned eye=0;eye<2;++eye) {
            if(eye)out<<',';out<<"{\"pose_xr_local\":";poseJson(out,input.eyePose[eye]);out<<",\"projection_row_major\":[";
            for(unsigned i=0;i<16;++i){if(i)out<<',';out<<input.eyeProjection[eye][i];}out<<"]}";
        }
        out<<"],\"tracking_origin_valid\":"<<(game.trackingOriginValid?"true":"false")<<",\"units_per_meter\":"<<game.worldScale<<",\"tracking_origin_scene_relative\":";poseJson(out,game.trackingOrigin);
        out<<",\"tracking_origin_absolute\":";poseJson(out,game.absoluteTrackingOrigin);out<<",\"held_weapon_absolute\":";poseJson(out,game.heldWeaponWorld);
        if(game.pack && game.pack->sectionCount && game.pack->sectionCount<=OKVR_PACK_SECTIONS && game.pack->itemCount<=OKVR_PACK_ITEMS) {
            const auto& pack=*game.pack;
            out<<",\"inventory\":{\"revision\":"<<pack.revision<<",\"sections\":[";
            for(unsigned i=0;i<pack.sectionCount;++i) {
                const auto& s=pack.sections[i];if(i)out<<',';
                out<<"{\"section\":";textJson(out,s.name,sizeof(s.name));
                out<<",\"cells\":["<<s.width<<','<<s.height<<"],\"bag\":"<<s.bag<<'}';
            }
            out<<"],\"items\":[";
            for(unsigned i=0;i<pack.itemCount;++i) {
                const auto& it=pack.items[i];if(i)out<<',';
                out<<"{\"id\":"<<it.key.index<<",\"serial\":"<<it.key.serial<<",\"section\":"<<it.section
                   <<",\"rect\":["<<it.x<<','<<it.y<<','<<it.width<<','<<it.height<<"],\"quantity\":"<<it.quantity<<'}';
            }
            out<<"]}";
        }
        out<<",\"gear_scene_depth\":"<<(gearDepth?"true":"false")
           <<",\"ui_surface_count\":"<<game.uiSurfaceCount<<",\"ui_target_id\":"<<input.uiTargetId<<",\"ui_interaction\":"<<(input.uiInteractionActive?"true":"false")
           <<",\"ui_rendered_surfaces\":[";
        for(unsigned i=0;i<renderedSurfaceCount;++i){if(i)out<<',';surfaceJson(out,renderedSurfaces[i]);}
        out<<"],\"left\":\"pid-"<<GetCurrentProcessId()<<"-frame-"<<frame<<"-left.bmp\",\"right\":\"pid-"<<GetCurrentProcessId()<<"-frame-"<<frame<<"-right.bmp\"}\n";
        const auto record=root+L"\\pid-"+std::to_wstring(GetCurrentProcessId())+L"-frame-"+std::to_wstring(frame)+L".json";
        const auto json=out.str();
        if(writeText(record,json) && writeText(temporary,json) && publishLatest(temporary,latest))
            log("Captured both final eyes: frame=%llu submitted=%llu in-game=%u hands=%u weapon=%u",frame,submitted,game.inGame,game.handsReady,game.heldWeaponReady);
        else log("Eye images written but capture metadata publication failed: %lu",GetLastError());
    } else log("Eye capture failed while reading or writing pixels");
    } catch(const std::exception& error) {
        try { log("Eye capture failed: %s",error.what()); } catch(...) {}
    } catch(...) { OutputDebugStringA("OpenKenshiVR eye capture failed unexpectedly\n"); }
}
}
