// Offline extractor only. No callbacks are loaded into a game.
#pragma once
#include <windows.h>
#include <cstdio>
#include <string>
#include <vector>
#include <span>
#include <map>
#include <cstdlib>
namespace reshade {
inline HMODULE owner{};
inline bool register_addon(HMODULE m){if(!m||owner)return false;owner=m;return true;}
inline void unregister_addon(HMODULE m){if(m!=owner)std::abort();owner=nullptr;}
}
namespace renodx::mods::shader {
using CustomShaders=std::map<unsigned,std::span<const unsigned char>>;
inline CustomShaders active;
inline void Use(DWORD reason,const CustomShaders& entries){
    if(reason==DLL_PROCESS_ATTACH && reshade::owner) active=entries;
    else if(reason==DLL_PROCESS_DETACH) active.clear();
    else std::abort();
}
}
#define CustomShaderEntry(key) {key,__##key}
namespace renodx::utils::platform {
inline void LaunchURL(const char*,const char*){std::abort();}
}
namespace renodx::utils::settings {
enum class SettingValueType {BUTTON,TEXT};
struct Setting {
    SettingValueType value_type;
    std::string label,section,group;
    unsigned tint{};
    void (*on_change)()=nullptr;
};
using Settings=std::vector<Setting*>;
inline bool use_presets=true;
inline size_t rows=0;
inline void Use(DWORD reason,Settings* s){
    rows=reason==DLL_PROCESS_ATTACH?s->size():0;
}
}
extern "C" BOOL APIENTRY DllMain(HMODULE,DWORD,LPVOID);
int main(){
    using namespace renodx::mods::shader;
    auto m=GetModuleHandleW(nullptr);
    if(!DllMain(m,DLL_PROCESS_ATTACH,nullptr)||active.empty()||reshade::owner!=m)return 1;
    if(DllMain(m,DLL_PROCESS_ATTACH,nullptr))return 2;
    printf("settings=%zu\n",renodx::utils::settings::rows);
    for(auto [hash,bytes]:active){
        char name[40];snprintf(name,sizeof name,"%08X.cso",hash);
        FILE* f=fopen(name,"wb");
        if(!f||fwrite(bytes.data(),1,bytes.size(),f)!=bytes.size()||fclose(f))return 3;
        puts(name);
    }
    if(!DllMain(m,DLL_PROCESS_DETACH,nullptr)||!active.empty()||reshade::owner||renodx::utils::settings::rows)return 4;
}
