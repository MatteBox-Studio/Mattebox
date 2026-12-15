#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <algorithm>
#include <vector>
using Microsoft::WRL::ComPtr;
static void check(HRESULT value){if(FAILED(value))throw std::runtime_error("DXGI failure: "+std::to_string(unsigned(value)));}
struct Target {DWORD pid;HWND hwnd=nullptr;};
static BOOL CALLBACK findWindow(HWND hwnd,LPARAM data){
    auto &target=*reinterpret_cast<Target *>(data);DWORD pid=0;GetWindowThreadProcessId(hwnd,&pid);
    wchar_t title[256]={};GetWindowTextW(hwnd,title,256);RECT rect={};GetWindowRect(hwnd,&rect);
    if(pid==target.pid&&IsWindowVisible(hwnd)&&std::wstring(title)==L"CRoundedFrame"&&rect.right-rect.left>400)target.hwnd=hwnd;
    return TRUE;
}
static void bitmap(const std::filesystem::path &path,const D3D11_MAPPED_SUBRESOURCE &data,UINT width,UINT height){
    BITMAPFILEHEADER file={};file.bfType=0x4d42;file.bfOffBits=sizeof(file)+sizeof(BITMAPINFOHEADER);
    file.bfSize=file.bfOffBits+width*height*4;
    BITMAPINFOHEADER info={};info.biSize=sizeof(info);info.biWidth=width;info.biHeight=-LONG(height);info.biPlanes=1;info.biBitCount=32;
    std::ofstream stream(path,std::ios::binary);stream.write(reinterpret_cast<const char *>(&file),sizeof(file));
    stream.write(reinterpret_cast<const char *>(&info),sizeof(info));
    for(UINT y=0;y<height;++y)stream.write(static_cast<const char *>(data.pData)+y*data.RowPitch,width*4);
}
static int shadowFrames(ID3D11Device *device,ID3D11DeviceContext *context,
    IDXGIOutputDuplication *duplication,const DXGI_OUTPUT_DESC &screenInfo,
    HWND target,double seconds,const std::filesystem::path &output,RECT area){
    const UINT width=area.right-area.left,height=area.bottom-area.top;
    if(width<400||height<300||area.left<screenInfo.DesktopCoordinates.left
        ||area.top<screenInfo.DesktopCoordinates.top||area.right>screenInfo.DesktopCoordinates.right
        ||area.bottom>screenInfo.DesktopCoordinates.bottom)throw std::runtime_error("Invalid owned matte bounds");
    D3D11_TEXTURE2D_DESC desc={};desc.Width=width;desc.Height=height;desc.MipLevels=1;
    desc.ArraySize=1;desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.SampleDesc.Count=1;
    desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> horizontal,vertical;
    auto strip=desc;strip.Height=1;check(device->CreateTexture2D(&strip,nullptr,&horizontal));
    strip=desc;strip.Width=1;check(device->CreateTexture2D(&strip,nullptr,&vertical));
    struct Saved {ComPtr<ID3D11Texture2D> texture;std::string name;};std::vector<Saved> savedFrames;
    std::ofstream frames(output/"frames.jsonl");
    const auto begin=std::chrono::steady_clock::now();
    unsigned seen=0,bad=0,dropped=0,saved=0,undersized=0;int reference[4]={};bool calibrated=false;
    LARGE_INTEGER frequency={};QueryPerformanceFrequency(&frequency);LONGLONG last=0,maxGap=0;
    while(std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count()<seconds){
        DXGI_OUTDUPL_FRAME_INFO info={};ComPtr<IDXGIResource> resource;
        auto result=duplication->AcquireNextFrame(50,&info,&resource);
        if(result==DXGI_ERROR_WAIT_TIMEOUT)continue;check(result);
        if(!info.LastPresentTime.QuadPart){check(duplication->ReleaseFrame());continue;}
        ComPtr<ID3D11Texture2D> texture;check(resource.As(&texture));
        const UINT x=area.left-screenInfo.DesktopCoordinates.left,y=area.top-screenInfo.DesktopCoordinates.top;
        RECT native={};GetWindowRect(target,&native);
        const int cx=std::clamp(int((native.left+native.right)/2-area.left),0,int(width)-1);
        const int cy=std::clamp(int((native.top+native.bottom)/2-area.top),0,int(height)-1);
        D3D11_BOX row={x,y+UINT(cy),0,x+width,y+UINT(cy)+1,1};
        D3D11_BOX column={x+UINT(cx),y,0,x+UINT(cx)+1,y+height,1};
        context->CopySubresourceRegion(horizontal.Get(),0,0,0,0,texture.Get(),0,&row);
        context->CopySubresourceRegion(vertical.Get(),0,0,0,0,texture.Get(),0,&column);
        D3D11_MAPPED_SUBRESOURCE h={},v={};
        check(context->Map(horizontal.Get(),0,D3D11_MAP_READ,0,&h));
        check(context->Map(vertical.Get(),0,D3D11_MAP_READ,0,&v));
        const auto light=[&](int px,int py){
            const UINT value=py==cy?static_cast<const UINT *>(h.pData)[px]
                :*reinterpret_cast<const UINT *>(static_cast<const char *>(v.pData)+py*v.RowPitch);
            return int(((value&255)+((value>>8)&255)+((value>>16)&255))/3);
        };
        int body[4]={int(width),int(height),-1,-1},shadow[4]={int(width),int(height),-1,-1};
        for(int px=0;px<int(width);++px){
            const int value=light(px,cy);
            if(value<70){body[0]=std::min(body[0],px);body[2]=px;}
            if(value<250){shadow[0]=std::min(shadow[0],px);shadow[2]=px;}
        }
        for(int py=0;py<int(height);++py){
            const int value=light(cx,py);
            if(value<70){body[1]=std::min(body[1],py);body[3]=py;}
            if(value<250){shadow[1]=std::min(shadow[1],py);shadow[3]=py;}
        }
        const bool matte=light(2,cy)>252&&light(width-3,cy)>252
            &&light(cx,2)>252&&light(cx,height-3)>252;
        bool valid=matte&&body[2]>body[0]+400&&body[3]>body[1]+250;
        int margins[4]={body[0]-shadow[0],body[1]-shadow[1],shadow[2]-body[2],shadow[3]-body[3]};
        const auto save=[&](const std::string &name,bool immediate){
            Saved frame;frame.name=name;check(device->CreateTexture2D(&desc,nullptr,&frame.texture));
            D3D11_BOX box={x,y,0,x+width,y+height,1};
            context->CopySubresourceRegion(frame.texture.Get(),0,0,0,0,texture.Get(),0,&box);
            if(immediate){D3D11_MAPPED_SUBRESOURCE pixels={};check(context->Map(frame.texture.Get(),0,D3D11_MAP_READ,0,&pixels));
                bitmap(output/name,pixels,width,height);context->Unmap(frame.texture.Get(),0);}
            else savedFrames.push_back(std::move(frame));
        };
        if(!calibrated&&valid){
            for(int i=0;i<4;++i)reference[i]=margins[i];
            calibrated=true;
            save("initial.bmp",true);
            std::cout<<"READY"<<std::endl;
        }
        int error=0,deficit=0;
        if(calibrated)for(int i=0;i<4;++i){error=std::max(error,margins[i]-reference[i]);deficit=std::max(deficit,reference[i]-margins[i]);}
        if(deficit>2)++undersized;
        const bool wrong=!valid||error>2;
        if(wrong){++bad;if(saved<4)save("failure-"+std::to_string(++saved)+".bmp",false);}
        else if(seen%120==0&&seen>0&&seen<=480)save("sample-"+std::to_string(seen)+".bmp",false);
        context->Unmap(horizontal.Get(),0);context->Unmap(vertical.Get(),0);
        if(seen>1&&info.AccumulatedFrames>1)dropped+=info.AccumulatedFrames-1;
        if(last)maxGap=std::max(maxGap,info.LastPresentTime.QuadPart-last);last=info.LastPresentTime.QuadPart;
        frames<<"{\"present_qpc\":"<<last<<",\"accumulated_frames\":"<<info.AccumulatedFrames
            <<",\"matte_valid\":"<<(matte?"true":"false")<<",\"margin_error_px\":"<<error
            <<",\"growth_shadow_deficit_px\":"<<deficit
            <<",\"body\":["<<body[0]<<","<<body[1]<<","<<body[2]<<","<<body[3]<<"]"
            <<",\"shadow\":["<<shadow[0]<<","<<shadow[1]<<","<<shadow[2]<<","<<shadow[3]<<"]}\n";
        ++seen;check(duplication->ReleaseFrame());
    }
    for(auto &frame:savedFrames){D3D11_MAPPED_SUBRESOURCE pixels={};
        check(context->Map(frame.texture.Get(),0,D3D11_MAP_READ,0,&pixels));
        bitmap(output/frame.name,pixels,width,height);context->Unmap(frame.texture.Get(),0);}
    std::ofstream report(output/"result.json");
    report<<"{\"scope\":\"DXGI-presented-shadow-scanlines-not-physical-mouse\",\"frames\":"<<seen
        <<",\"bad_frames\":"<<bad<<",\"dropped_frames\":"<<dropped
        <<",\"growth_shadow_deficit_frames\":"<<undersized
        <<",\"max_present_gap_ms\":"<<double(maxGap)*1000/frequency.QuadPart<<"}\n";
    return !calibrated||bad||dropped?1:0;
}
int main(int argc,char **argv){
    try{
        const bool shadowMode=argc==9&&std::string(argv[4])=="--shadow";
        if(argc!=4&&!shadowMode)throw std::runtime_error("Usage: FrameCapture PID seconds output-directory [--shadow left top width height]");
        SetProcessDPIAware();Target target{DWORD(std::stoul(argv[1]))};EnumWindows(findWindow,reinterpret_cast<LPARAM>(&target));
        if(!target.hwnd)throw std::runtime_error("No target window");
        const auto output=std::filesystem::path(argv[3]);std::filesystem::create_directories(output);
        ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;
        check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context));
        ComPtr<IDXGIDevice> dxgi;check(device.As(&dxgi));ComPtr<IDXGIAdapter> adapter;check(dxgi->GetAdapter(&adapter));
        ComPtr<IDXGIOutput> screen;DXGI_OUTPUT_DESC screenInfo={};
        const HMONITOR monitor=MonitorFromWindow(target.hwnd,MONITOR_DEFAULTTONEAREST);
        for(UINT i=0;;++i){
            check(adapter->EnumOutputs(i,&screen));check(screen->GetDesc(&screenInfo));
            if(screenInfo.Monitor==monitor)break;screen.Reset();
        }
        ComPtr<IDXGIOutput1> screen1;check(screen.As(&screen1));
        ComPtr<IDXGIOutputDuplication> duplication;check(screen1->DuplicateOutput(device.Get(),&duplication));
        if(shadowMode){
            RECT area={std::stol(argv[5]),std::stol(argv[6]),0,0};
            area.right=area.left+std::stol(argv[7]);area.bottom=area.top+std::stol(argv[8]);
            return shadowFrames(device.Get(),context.Get(),duplication.Get(),screenInfo,target.hwnd,
                std::stod(argv[2]),output,area);
        }
        ComPtr<ID3D11Texture2D> staging,fullStaging;D3D11_TEXTURE2D_DESC desc={};
        std::ofstream frames(output/"frames.jsonl");
        const auto begin=std::chrono::steady_clock::now();const double seconds=std::stod(argv[2]);
        unsigned seen=0,badFrames=0,dropped=0;UINT background=0,surface=0;LONGLONG last=0,maxGap=0;
        LARGE_INTEGER frequency={};QueryPerformanceFrequency(&frequency);
        while(std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count()<seconds){
            DXGI_OUTDUPL_FRAME_INFO info={};ComPtr<IDXGIResource> resource;
            const HRESULT result=duplication->AcquireNextFrame(50,&info,&resource);
            if(result==DXGI_ERROR_WAIT_TIMEOUT)continue;check(result);
            if(!info.LastPresentTime.QuadPart){duplication->ReleaseFrame();continue;}
            LARGE_INTEGER acquired={};QueryPerformanceCounter(&acquired);
            RECT before={};GetWindowRect(target.hwnd,&before);
            ComPtr<ID3D11Texture2D> texture;check(resource.As(&texture));
            if(!staging){texture->GetDesc(&desc);desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;
                desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.MiscFlags=0;
                auto probe=desc;probe.Width=256;check(device->CreateTexture2D(&probe,nullptr,&staging));}
            const auto saveFrame=[&](const std::filesystem::path &path){
                if(!fullStaging)check(device->CreateTexture2D(&desc,nullptr,&fullStaging));
                context->CopyResource(fullStaging.Get(),texture.Get());D3D11_MAPPED_SUBRESOURCE data={};
                check(context->Map(fullStaging.Get(),0,D3D11_MAP_READ,0,&data));
                bitmap(path,data,desc.Width,desc.Height);context->Unmap(fullStaging.Get(),0);
            };
            const int sampleHeight=before.bottom-before.top-330;
            const auto copy=[&](int sx,int sy,UINT width,UINT height,UINT dx){
                sx-=screenInfo.DesktopCoordinates.left;sy-=screenInfo.DesktopCoordinates.top;
                if(sx<0||sy<0||sx+int(width)>int(desc.Width)||sy+int(height)>int(desc.Height))
                    throw std::runtime_error("Window capture probes left the active monitor");
                D3D11_BOX box={UINT(sx),UINT(sy),0,UINT(sx)+width,UINT(sy)+height,1};
                context->CopySubresourceRegion(staging.Get(),0,dx,0,0,texture.Get(),0,&box);
            };
            if(sampleHeight<=0)throw std::runtime_error("Window too short for the background workload");
            copy(before.left+8,before.top+250,1,UINT(sampleHeight),0);
            // The table gutter is narrower than eight physical pixels at
            // fractional DPI. Sample inside the outer outline, not the table.
            // Native/presented geometry races remain failures, never skipped.
            copy(before.right-3,before.top+250,1,UINT(sampleHeight),1);
            copy((before.left+before.right)/2-100,before.bottom-65,200,30,4);
            D3D11_MAPPED_SUBRESOURCE mapped={};
            check(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped));
            RECT after={};GetWindowRect(target.hwnd,&after);
            auto color=[&](int x,int y){
                return reinterpret_cast<const UINT *>(static_cast<const char *>(mapped.pData)+y*mapped.RowPitch)[x]&0xffffff;};
            if(!seen){background=color(0,sampleHeight/2);surface=color(104,15);}
            unsigned wrong=0,total=0,panelWrong=0,panelTotal=0,edgeWrong[2]={};
            for(int x:{0,1})for(int y=0;y<sampleHeight;y+=2){
                ++total;const bool mismatch=color(x,y)!=background;
                wrong+=mismatch;edgeWrong[x]+=mismatch;
            }
            for(int y=0;y<30;y+=4)for(int x=4;x<204;x+=8){++panelTotal;panelWrong+=color(x,y)!=surface;}
            const bool bad=(total&&wrong*10>total)||(panelTotal&&panelWrong*10>panelTotal);
            context->Unmap(staging.Get(),0);
            if(!seen){saveFrame(output/"initial.bmp");std::cout<<"READY"<<std::endl;}
            if(bad){++badFrames;if(badFrames<=4)saveFrame(output/("failure-"+std::to_string(badFrames)+".bmp"));}
            ++seen;if(seen>2)dropped+=info.AccumulatedFrames>1?info.AccumulatedFrames-1:0;
            if(last)maxGap=std::max(maxGap,info.LastPresentTime.QuadPart-last);last=info.LastPresentTime.QuadPart;
            frames<<"{\"present_qpc\":"<<last<<",\"accumulated_frames\":"<<info.AccumulatedFrames
                <<",\"acquired_qpc\":"<<acquired.QuadPart
                <<",\"present_age_ms\":"<<double(acquired.QuadPart-last)*1000/frequency.QuadPart
                <<",\"bounds_before\":["<<before.left<<","<<before.top<<","<<before.right<<","<<before.bottom<<"]"
                <<",\"bounds_after\":["<<after.left<<","<<after.top<<","<<after.right<<","<<after.bottom<<"]"
                <<",\"bad_left_pixels\":"<<edgeWrong[0]<<",\"bad_right_pixels\":"<<edgeWrong[1]
                <<",\"bad_background_pixels\":"<<wrong<<",\"background_samples\":"<<total
                <<",\"bad_panel_pixels\":"<<panelWrong<<",\"panel_samples\":"<<panelTotal<<"}\n";
            check(duplication->ReleaseFrame());
        }
        std::ofstream report(output/"result.json");
        report<<"{\"frames\":"<<seen<<",\"bad_frames\":"<<badFrames<<",\"dropped_frames\":"<<dropped
            <<",\"max_present_gap_ms\":"<<double(maxGap)*1000/frequency.QuadPart<<"}\n";
        std::cout<<"frames="<<seen<<" bad="<<badFrames<<" dropped="<<dropped<<std::endl;
        return badFrames||!seen?1:0;
    }catch(const std::exception &error){std::cerr<<error.what()<<std::endl;return 2;}
}
