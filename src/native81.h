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
enum Reason { None, Missing, Integrity, Link, Config, Interrupted, RuntimeConflict, LoadError };
inline std::atomic<Reason> reason{None};
inline std::atomic<DWORD> lastError{0};
inline bool fallback(Reason why,DWORD error=0){
    lastError=error;
    reason=why;
    state=Standard;
    return false;
}
inline std::wstring addon;
inline HMODULE runtimeHandle=nullptr;
using StatusFn=unsigned(*)(unsigned,unsigned,unsigned);
inline StatusFn probe=nullptr;
inline unsigned rules=0;
inline HANDLE session=INVALID_HANDLE_VALUE;
inline void cleanExit(){
    if(session!=INVALID_HANDLE_VALUE){
        DWORD written=0; BYTE clean=0;
        WriteFile(session,&clean,1,&written,nullptr);
        CloseHandle(session);
        session=INVALID_HANDLE_VALUE;
    }
}
inline bool beginSession(const std::wstring& base){
    auto path=base+L"session51.dat";
    session=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(session==INVALID_HANDLE_VALUE)return fallback(Config,GetLastError());
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(session,&info)||info.nNumberOfLinks!=1||
       (info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||info.nFileSizeHigh||info.nFileSizeLow>1){
        CloseHandle(session);session=INVALID_HANDLE_VALUE;return fallback(Config);
    }
    BYTE count=0;DWORD got=0;
    bool ok=ReadFile(session,&count,1,&got,nullptr)&&SetFilePointer(session,0,nullptr,FILE_BEGIN)==0;
    if(ok&&count>=2){CloseHandle(session);session=INVALID_HANDLE_VALUE;return fallback(Interrupted);}
    ++count;
    if(!ok||!WriteFile(session,&count,1,&got,nullptr)||got!=1||SetFilePointer(session,0,nullptr,FILE_BEGIN)!=0){
        CloseHandle(session);session=INVALID_HANDLE_VALUE;return fallback(Config);
    }
    return true;
}
inline std::wstring candidate;
inline std::atomic<bool> available{false};
inline std::string candidateName(){
    if(!available.load())return "none";
    auto name=candidate.substr(candidate.find_last_of(L"\\",candidate.size()-2)+1);
    return std::string(name.begin(),name.end()-1);
}
inline bool enableNext(){
    if(!available)return false;
    if(state==Standard&&!DeleteFileW((candidate+L"session51.dat").c_str())&&GetLastError()!=ERROR_FILE_NOT_FOUND)return false;
    if(!DeleteFileW((candidate+L"loading.flag").c_str())&&GetLastError()!=ERROR_FILE_NOT_FOUND)return false;
    auto flag=candidate+L"enable.flag";
    HANDLE f=CreateFileW(flag.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f!=INVALID_HANDLE_VALUE)CloseHandle(f);
    else if(GetLastError()!=ERROR_FILE_EXISTS)return false;
    return DeleteFileW((candidate+L"disable.flag").c_str())||GetLastError()==ERROR_FILE_NOT_FOUND;
}
inline bool requestStandardOnRestart(){
    if(!available)return false;
    auto flag=candidate+L"disable.flag";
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
    available=true;
    if(GetFileAttributesW((base+game+L".addon64").c_str())==INVALID_FILE_ATTRIBUTES ||
       GetFileAttributesW(shared.c_str())==INVALID_FILE_ATTRIBUTES)return fallback(Missing,GetLastError());
    if(GetFileAttributesW((base+L"enable.flag").c_str())==INVALID_FILE_ATTRIBUTES ||
       GetFileAttributesW((base+L"disable.flag").c_str())!=INVALID_FILE_ATTRIBUTES)return false;
    addon=base+game+L".addon64";
    const auto markerPath=base+L"loading.flag";
    if(GetFileAttributesW(markerPath.c_str())!=INVALID_FILE_ATTRIBUTES)return fallback(Interrupted);
    if(!onlySelectedAddon(base,addon)||!digestMatches(addon,game,index)||!digestMatches(shared,L"_runtime",index)){
        OutputDebugStringW(L"CameraFilters: native files rejected, using standard path");
        return fallback(Integrity);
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
        reason=RuntimeConflict;state=Conflict;
        return true;
    }
    const auto runtime=base+L"ReShade.asi";
    // Keep the ReShade base directory private to this game without duplicating its bytes.
    if(GetFileAttributesW(runtime.c_str())==INVALID_FILE_ATTRIBUTES &&
       !CreateHardLinkW(runtime.c_str(),shared.c_str(),nullptr)){
        return fallback(Link,GetLastError());
    }
    auto identity=[](const std::wstring& path,BY_HANDLE_FILE_INFORMATION& id){
        HANDLE h=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(h==INVALID_HANDLE_VALUE)return false;
        bool ok=GetFileInformationByHandle(h,&id)&&!(id.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT);
        CloseHandle(h);return ok;
    };
    BY_HANDLE_FILE_INFORMATION a{},b{};
    if(!identity(shared,a)||!identity(runtime,b)||a.dwVolumeSerialNumber!=b.dwVolumeSerialNumber ||
       a.nFileIndexHigh!=b.nFileIndexHigh||a.nFileIndexLow!=b.nFileIndexLow){return fallback(Link);}
    const auto config=base+L"ReShade.ini";
    HANDLE cfg=CreateFileW(config.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(cfg!=INVALID_HANDLE_VALUE){
        constexpr char defaults[]="[GENERAL]\r\nPerformanceMode=1\r\n";
        DWORD bytes=0;
        bool ok=WriteFile(cfg,defaults,sizeof(defaults)-1,&bytes,nullptr)&&bytes==sizeof(defaults)-1;
        CloseHandle(cfg);
        if(!ok){DeleteFileW(config.c_str());return fallback(Config);}
    }
    for(const auto& file:{runtime,addon,config}){
        DWORD attrs=GetFileAttributesW(file.c_str());
        if(attrs==INVALID_FILE_ATTRIBUTES||(attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))){
            return fallback(Config);
        }
    }
    // An interrupted DLL initialization leaves the next launch in standard mode.
    if(!beginSession(base))return false;
    HANDLE loadGuard=CreateFileW(markerPath.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(loadGuard==INVALID_HANDLE_VALUE)return fallback(Config,GetLastError());
    auto h=LoadLibraryExW(runtime.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto error=h?ERROR_PROC_NOT_FOUND:GetLastError();
    CloseHandle(loadGuard);
    runtimeHandle=h;
    if(h&&GetProcAddress(h,"ReShadeVersion")){
        DeleteFileW(markerPath.c_str());
        probe=reinterpret_cast<StatusFn>(GetProcAddress(h,"CFStatus51"));
        if(probe){
            FILE* f=_wfopen((base+L"stages.txt").c_str(),L"rb");
            if(f){
                unsigned crc=0,mask=0;
                for(unsigned i=0;i<8192&&fscanf(f,"%8x %2u",&crc,&mask)==2;++i)
                    if(mask&&mask<=16)rules=probe(1,crc,mask);
                fclose(f);
                if(rules)probe(2,0,0);
            }
        }
        state=Native;
    }else{
        lastError=error;reason=LoadError;state=Failed;
    }
    return true;
}
}
