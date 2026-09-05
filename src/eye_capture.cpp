// SPDX-License-Identifier: GPL-3.0-or-later
#include <windows.h>
#include <wrl/client.h>
#include <cstdio>
#include <string>
#include <vector>
#include "okvr/eye_capture.hpp"
#include "okvr/log.hpp"
namespace okvr {
void captureEyeImages(ID3D11DeviceContext* context,ID3D11Texture2D* eyes,
                      uint64_t frame,uint64_t submitted,bool inGame,unsigned hands,bool weapon) {
    if(submitted<3)return;
    static ULONGLONG nextPoll=0;
    const auto now=GetTickCount64();if(now<nextPoll)return;nextPoll=now+200;
    wchar_t directory[32768];const auto n=GetEnvironmentVariableW(L"OKVR_CAPTURE_DIR",directory,32768);
    if(!n || n>=32768 || !eyes)return;
    const std::wstring root=directory,request=root+L"\\capture-request.txt";
    if(GetFileAttributesW(request.c_str())==INVALID_FILE_ATTRIBUTES)return;
    if(!DeleteFileW(request.c_str()))return;
    D3D11_TEXTURE2D_DESC desc{};eyes->GetDesc(&desc);
    const bool rgba=desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM || desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    const bool bgra=desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM || desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    if((!rgba&&!bgra) || desc.ArraySize!=2 || desc.SampleDesc.Count!=1 || desc.Width>8192 || desc.Height>8192) {
        log("Eye capture rejected unsupported texture format/extent");return;
    }
    Microsoft::WRL::ComPtr<ID3D11Device> device;context->GetDevice(&device);
    auto stagingDesc=desc;stagingDesc.MipLevels=1;stagingDesc.ArraySize=1;
    stagingDesc.Usage=D3D11_USAGE_STAGING;stagingDesc.BindFlags=0;stagingDesc.MiscFlags=0;stagingDesc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
    if(FAILED(device->CreateTexture2D(&stagingDesc,nullptr,&staging))) {log("Eye capture staging allocation failed");return;}
    bool complete=true;
    for(unsigned eye=0;eye<2;++eye) {
        context->CopySubresourceRegion(staging.Get(),0,0,0,0,eyes,D3D11CalcSubresource(0,eye,desc.MipLevels),nullptr);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if(FAILED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped))){complete=false;break;}
        const auto path=root+L"\\pid-"+std::to_wstring(GetCurrentProcessId())+L"-frame-"+std::to_wstring(frame)+(eye?L"-right.bmp":L"-left.bmp");
        FILE* file=nullptr;_wfopen_s(&file,path.c_str(),L"wb");
        if(file) {
            BITMAPFILEHEADER header{};header.bfType=0x4d42;header.bfOffBits=sizeof(header)+sizeof(BITMAPINFOHEADER);header.bfSize=header.bfOffBits+desc.Width*desc.Height*4;
            BITMAPINFOHEADER info{};info.biSize=sizeof(info);info.biWidth=desc.Width;info.biHeight=-LONG(desc.Height);info.biPlanes=1;info.biBitCount=32;info.biCompression=BI_RGB;
            complete=complete && fwrite(&header,sizeof(header),1,file)==1 && fwrite(&info,sizeof(info),1,file)==1;
            std::vector<unsigned char> row(desc.Width*4);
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
        const auto temporary=root+L"\\latest.tmp",latest=root+L"\\latest.json";
        FILE* file=nullptr;_wfopen_s(&file,temporary.c_str(),L"wb");
        if(file){fprintf(file,"{\"pid\":%lu,\"frame\":%llu,\"submitted\":%llu,\"width\":%u,\"height\":%u,\"in_game\":%s,\"hands\":%u,\"weapon\":%s,\"left\":\"pid-%lu-frame-%llu-left.bmp\",\"right\":\"pid-%lu-frame-%llu-right.bmp\"}\n",GetCurrentProcessId(),frame,submitted,desc.Width,desc.Height,inGame?"true":"false",hands,weapon?"true":"false",GetCurrentProcessId(),frame,GetCurrentProcessId(),frame);fclose(file);}
        if(file && MoveFileExW(temporary.c_str(),latest.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))log("Captured both final eyes: frame=%llu submitted=%llu in-game=%u hands=%u weapon=%u",frame,submitted,unsigned(inGame),hands,unsigned(weapon));
        else log("Eye images written but capture metadata publication failed: %lu",GetLastError());
    } else log("Eye capture failed while reading or writing pixels");
}
}
