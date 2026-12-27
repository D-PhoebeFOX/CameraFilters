// Native reference backend. Selected once, before CameraFilters installs any graphics hooks.
#pragma once
#include <windows.h>
#include <atomic>
#include <string>
#include <tlhelp32.h>
#include "native_integrity86.h"
namespace cfx::native81 {
enum State { Standard, Starting, Native, Conflict, Failed };
inline std::atomic<State> state{Standard};
inline std::wstring addon;
inline HMODULE runtimeHandle=nullptr;
inline std::wstring candidate;
inline std::atomic<bool> available{false};
inline std::string candidateName(){
    if(!available.load())return "none";
    auto name=candidate.substr(candidate.find_last_of(L"\\",candidate.size()-2)+1);
    return std::string(name.begin(),name.end()-1);
}
inline bool enableNext(){
    if(!available)return false;
    auto flag=candidate+L"enable.flag";
    HANDLE f=CreateFileW(flag.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f!=INVALID_HANDLE_VALUE)CloseHandle(f);
    else if(GetLastError()!=ERROR_FILE_EXISTS)return false;
    return DeleteFileW((candidate+L"disable.flag").c_str())||GetLastError()==ERROR_FILE_NOT_FOUND;
}
inline bool requestStandardOnRestart(){
    if(addon.empty())return false;
    auto flag=addon.substr(0,addon.find_last_of(L'\\')+1)+L"disable.flag";
    HANDLE h=CreateFileW(flag.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE)return GetLastError()==ERROR_FILE_EXISTS;
    CloseHandle(h);
    return true;
}
using Access=int(*)(unsigned,float*,int);
inline bool otherRuntime(){
    HANDLE list=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE,GetCurrentProcessId());
    if(list==INVALID_HANDLE_VALUE)return true;
    MODULEENTRY32W e{};e.dwSize=sizeof(e);
    bool found=true;
    if(Module32FirstW(list,&e)){
        found=false;
        do {
            if(GetProcAddress(e.hModule,"ReShadeVersion")){found=true;break;}
        }while(Module32NextW(list,&e));
    }
    CloseHandle(list);
    return found;
}
inline bool start(HMODULE own){
    wchar_t path[32768]{};
    DWORD n=GetModuleFileNameW(nullptr,path,32768);
    if(!n||n>=32768)return false;
    auto leaf=wcsrchr(path,L'\\');
    if(!leaf)return false;
    const std::wstring exe(leaf+1);
    const std::wstring processDir(path,leaf-path);
    n=GetModuleFileNameW(own,path,32768);
    if(!n||n>=32768)return false;
    std::wstring base(path,n);
    base.resize(base.find_last_of(L'\\')+1);
    base+=L"CameraFilters\\Native82\\";
    wchar_t game[96]{};
    const auto index=base+L"catalog.ini";
    if(GetPrivateProfileIntW(L"Runtime",L"ABI",0,index.c_str())!=86)return false;
    auto len=GetPrivateProfileStringW(L"Games",exe.c_str(),L"",game,96,index.c_str());
    if(!len||len>=95||wcsspn(game,L"abcdefghijklmnopqrstuvwxyz0123456789_-")!=len)return false;
    wchar_t marker[256]{};
    auto size=GetPrivateProfileStringW(L"Markers",game,L"",marker,256,index.c_str());
    if(!_wcsicmp(exe.c_str(),L"Client-Win64-Shipping.exe")&&!size)return false;
    if(size){
        if(size>=255||wcspbrk(marker,L"\\/:*?")||!wcscmp(marker,L".."))return false;
        auto path=processDir+L"\\..\\..\\..\\"+marker;
        DWORD attr=GetFileAttributesW(path.c_str());
        if(attr==INVALID_FILE_ATTRIBUTES||(attr&FILE_ATTRIBUTE_DIRECTORY))return false;
    }
    auto shared=base+L"runtime\\ReShade-Addons.dll";
    base+=std::wstring(game)+L"\\";
    candidate=base;
    available=GetFileAttributesW((base+game+L".addon64").c_str())!=INVALID_FILE_ATTRIBUTES;
    if(GetFileAttributesW((base+L"enable.flag").c_str())==INVALID_FILE_ATTRIBUTES ||
       GetFileAttributesW((base+L"disable.flag").c_str())!=INVALID_FILE_ATTRIBUTES)return false;
    addon=base+game+L".addon64";
    if(GetFileAttributesW(shared.c_str())==INVALID_FILE_ATTRIBUTES ||
       GetFileAttributesW(addon.c_str())==INVALID_FILE_ATTRIBUTES)return false;
    if(!onlySelectedAddon(base,addon)||!digestMatches(addon,game,index)||!digestMatches(shared,L"_runtime",index)){
        OutputDebugStringW(L"CameraFilters: native files rejected, using standard path");
        return false;
    }
    state=Starting;
    std::wstring gameIni;
    wchar_t process[32768]{},overridePath[512]{};
    GetModuleFileNameW(nullptr,process,32768);
    gameIni=process;
    gameIni.resize(gameIni.find_last_of(L'\\')+1);
    gameIni+=L"ReShade.ini";
    if(otherRuntime() || GetEnvironmentVariableW(L"RESHADE_BASE_PATH_OVERRIDE",overridePath,512) ||
       GetPrivateProfileStringW(L"INSTALL",L"BasePath",L"",overridePath,512,gameIni.c_str())){
        state=Conflict;
        return true;
    }
    const auto runtime=base+L"ReShade.asi";
    // Keep the ReShade base directory private to this game without duplicating its bytes.
    if(GetFileAttributesW(runtime.c_str())==INVALID_FILE_ATTRIBUTES &&
       !CreateHardLinkW(runtime.c_str(),shared.c_str(),nullptr)){
        state=Failed;return true;
    }
    auto identity=[](const std::wstring& path,BY_HANDLE_FILE_INFORMATION& id){
        HANDLE h=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(h==INVALID_HANDLE_VALUE)return false;
        bool ok=GetFileInformationByHandle(h,&id)&&!(id.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT);
        CloseHandle(h);return ok;
    };
    BY_HANDLE_FILE_INFORMATION a{},b{};
    if(!identity(shared,a)||!identity(runtime,b)||a.dwVolumeSerialNumber!=b.dwVolumeSerialNumber ||
       a.nFileIndexHigh!=b.nFileIndexHigh||a.nFileIndexLow!=b.nFileIndexLow){state=Failed;return true;}
    const auto config=base+L"ReShade.ini";
    HANDLE cfg=CreateFileW(config.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(cfg!=INVALID_HANDLE_VALUE){
        constexpr char defaults[]="[GENERAL]\r\nPerformanceMode=1\r\n";
        DWORD bytes=0;
        bool ok=WriteFile(cfg,defaults,sizeof(defaults)-1,&bytes,nullptr)&&bytes==sizeof(defaults)-1;
        CloseHandle(cfg);
        if(!ok){state=Failed;return true;}
    }
    for(const auto& file:{runtime,addon,config}){
        if(GetFileAttributesW(file.c_str())==INVALID_FILE_ATTRIBUTES){
            state=Failed;
            return true;
        }
    }
    auto h=LoadLibraryExW(runtime.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    runtimeHandle=h;
    state=h&&GetProcAddress(h,"ReShadeVersion")?Native:Failed;
    return true;
}
}
