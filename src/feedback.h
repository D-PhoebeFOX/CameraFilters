#pragma once
#include "feedback_counts.h"
#include "feedback_zip.h"
#include "native81.h"
#include "version.h"
#ifdef CFX_DISPLAY52
#include "display52_bridge.h"
#endif
#include "game_hdr.h"
#include "perf_stats.h"
#include "display_info.h"
#include <filesystem>
#include <sstream>
#include <fstream>
#include <vector>
namespace cfx::feedback {
namespace fs=std::filesystem;
enum Status {Idle,Busy,Ready,Failed};
inline std::atomic<int> status{Idle};
inline std::atomic<ULONGLONG> deadline{0};
inline std::atomic<bool> stop{false};
inline std::wstring lastFile;
inline std::mutex pathLock;
inline std::wstring output(){
    std::lock_guard<std::mutex> l(pathLock);return lastFile;
}
inline void snapshot(std::ostringstream& out,const char* label){
    const auto d=gamehdr::Diagnostics();
    auto state=native81::state.load();
    const auto display=display_info::Get();
    const auto ps=perf::Get();
    out<<"window_hdr="<<(display.valid?int(display.hdrEnabled):-1)<<" peak_nits="<<display.maxLuminance
       <<" fg_detected="<<(ps.api?ps.frameGenActive:-1)<<" gpu_ms="<<(ps.timingAvailable?ps.gpuTotalMs:-1)
       <<" api="<<ps.api<<" width="<<ps.width<<" height="<<ps.height<<" vram_bytes="<<ps.vramBytes<<"\n";
    if(state==native81::Native&&native81::probe)out<<"recent_sample_mask="<<native81::probe(0,0,0)<<" indexed_crc="<<native81::rules<<"\n";
#ifdef CFX_DISPLAY52
    if(state==native81::Native){
        auto c=display52::values();
        out<<"display_filter_state="<<int(display52::status())<<" display_filter_enabled="<<int(c.enabled)
           <<" ui_protection="<<int(c.autoUi)<<" ui_recent_capture="<<int(display52::uiCaptured())<<"\n";
    }
#endif
    out<<label<<" backend_state="<<int(state)<<" reason="<<int(native81::reason.load())<<" win32="<<native81::lastError.load()<<" selected="<<d.requestedMode
       <<" active="<<d.activeMode<<" input="<<d.inputSpace<<" output="<<d.outputSpace
       <<" profile="<<(native81::available?native81::candidateName():std::string("unknown"))<<" game_hdr="<<d.gameHdrActive
       <<" conflict="<<d.conflictReShade<<","<<d.conflictOtherTool<<","<<d.conflictPqMismatch
       <<" pso="<<d.psoCaptured<<" ps="<<d.pixelShaders<<" matched="<<d.hashMatches
       <<" format_reject="<<d.formatRejected<<" replaced="<<d.psoReplaced
       <<" redirected="<<d.drawsRedirected<<" fallbacks="<<d.fallbacks<<" upgraded="<<d.resourcesUpgraded
       <<" target_format="<<d.detectedFormat<<" rules="<<d.shaderRulesUsable<<"/"<<d.shaderRulesTotal
       <<" settings_only="<<d.settingsOnlyFallback<<" protected="<<d.nativeHdrProtection;
    if(state==native81::Native){
        HMODULE module=nullptr;
        if(GetModuleHandleExW(0,native81::addon.c_str(),&module)){
            out<<" module=loaded";
            auto mask=reinterpret_cast<unsigned(*)()>(GetProcAddress(module,"CFDrawMask"));
            if(mask)out<<" observed_stage_mask="<<mask();
            FreeLibrary(module);
        }else out<<" module=missing";
    }
    out<<"\n";
}
inline std::string fileVersion(const wchar_t* path){
    struct Library { HMODULE h=LoadLibraryExW(L"version.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        ~Library(){if(h)FreeLibrary(h);} } lib;
    if(!lib.h)return "unknown";
    auto sizeFn=reinterpret_cast<decltype(&GetFileVersionInfoSizeW)>(GetProcAddress(lib.h,"GetFileVersionInfoSizeW"));
    auto readFn=reinterpret_cast<decltype(&GetFileVersionInfoW)>(GetProcAddress(lib.h,"GetFileVersionInfoW"));
    auto query=reinterpret_cast<decltype(&VerQueryValueW)>(GetProcAddress(lib.h,"VerQueryValueW"));
    if(!sizeFn||!readFn||!query)return "unknown";
    DWORD ignored=0,n=sizeFn(path,&ignored);
    if(!n||n>4194304)return "unknown";
    std::vector<BYTE> data(n);
    void* ptr=nullptr;UINT len=0;
    if(!readFn(path,0,n,data.data())||!query(data.data(),L"\\",&ptr,&len)||!ptr||len<sizeof(VS_FIXEDFILEINFO))return "unknown";
    auto v=static_cast<const VS_FIXEDFILEINFO*>(ptr);
    if(v->dwSignature!=0xfeef04bd)return "unknown";
    char buf[64];snprintf(buf,sizeof buf,"%u.%u.%u.%u",unsigned(HIWORD(v->dwFileVersionMS)),unsigned(LOWORD(v->dwFileVersionMS)),
        unsigned(HIWORD(v->dwFileVersionLS)),unsigned(LOWORD(v->dwFileVersionLS)));
    return buf;
}
inline DWORD WINAPI worker(void*){
    bool ok=false;
    try{
        const auto start=GetTickCount64();
        using Capture=unsigned(*)(char*,unsigned);
        auto capture=native81::state==native81::Native&&native81::runtimeHandle?
            reinterpret_cast<Capture>(GetProcAddress(native81::runtimeHandle,"CFReport50")):nullptr;
        wchar_t exe[32768]{};
        if(!GetModuleFileNameW(nullptr,exe,32768)){status=Failed;return 0;}
        std::ostringstream out;
        out<<"CameraFilters "<<CFX_VERSION<<" feedback-v1\nexe="<<(native81::available?fs::path(exe).filename().u8string():std::string("unknown"))<<"\nexe_version="<<fileVersion(exe)
           <<"\nnative_candidate="<<native81::candidateName()<<" runtime_capture="<<(capture?1:0)
           <<"\nstate 0=standard 1=starting 2=native 3=conflict 4=failed\n";
        out<<"reason 0=none 1=files 2=integrity 3=link 4=config 5=interrupted 6=conflict 7=load_error\n";
        snapshot(out,"begin");
        {std::lock_guard<std::mutex> l(lock);created.clear();dropped=0;dx11=dx12=0;}
        std::vector<char> data(capture?1048576:1);
        if(capture)capture(nullptr,0);
        recording=true;
        while(!stop&&GetTickCount64()<deadline.load())Sleep(100);
        recording=false;
        unsigned bytes=capture?capture(data.data(),unsigned(data.size())):0;
        snapshot(out,"end");
        out<<"elapsed_ms="<<GetTickCount64()-start<<" dx11_calls="<<dx11.load()<<" dx12_calls="<<dx12.load()<<"\n";
        out<<"created_ps_dropped="<<dropped.load()<<" native_stream_bytes="<<bytes<<"\n";
        if(bytes&&bytes<data.size())out.write(data.data(),bytes);
        else out<<"No native draw stream. Standard hook counters and newly created PS only. Zero does not establish incompatibility.\n";
        {std::lock_guard<std::mutex> l(lock);
         for(auto& r:created){char line[64];snprintf(line,sizeof line,"created_ps %08X %u\n",r.first,r.second);out<<line;}}
        auto text=out.str();
        // Omit driver-provided free text, retaining numeric device information.
        const auto gpu=text.find("\ngpu=");
        if(gpu!=std::string::npos){
            const auto end=text.find('\n',gpu+1);
            const auto vendor=text.find(" vendor=",gpu);
            text.erase(gpu+1,(vendor<end?vendor+1:end)-(gpu+1));
        }
        auto report=feedbackZip(text);
        wchar_t temp[32768]{};
        GetTempPathW(32768,temp);
        const auto name=L"CameraFilters-Feedback-"+std::to_wstring(start)+L".zip";
        for(const auto& dir:{fs::path(exe).parent_path(),fs::path(temp)}){
            if(dir.empty())continue;
            auto f=dir/name;
            HANDLE file=CreateFileW(f.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(file==INVALID_HANDLE_VALUE)continue;
            DWORD written=0;
            ok=WriteFile(file,report.data(),DWORD(report.size()),&written,nullptr)&&written==report.size();
            CloseHandle(file);
            if(ok){std::lock_guard<std::mutex> l(pathLock);lastFile=f.wstring();break;}
            DeleteFileW(f.c_str());
        }
    }catch(...){recording=false;}
    status=ok?Ready:Failed;
    return 0;
}
inline void start(unsigned duration=60000){
    int expected=status.load();
    if(expected==Busy||!status.compare_exchange_strong(expected,Busy))return;
    stop=false;deadline=GetTickCount64()+duration;
    HANDLE h=CreateThread(nullptr,0,worker,nullptr,0,nullptr);
    if(h)CloseHandle(h);else status=Failed;
}
}
