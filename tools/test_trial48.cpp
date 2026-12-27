#include "game_hdr.h"
#include <windows.h>
#include <cstdio>
#include <string>
#define CHECK(x) do{if(!(x)){printf("failed line %d\n",__LINE__);return 1;}}while(0)
int main(int argc,char** argv){
    using namespace cfx::gamehdr;
    CHECK(argc==2);
    std::string mode=argv[1];
    Startup(mode=="auto"?0:2);
    SetBackendApi(1);
    const auto status=TrialStatus();
    CHECK(status.pilot && status.level==3 && status.id=="seaofthieves");
    if(mode=="off" || mode=="auto" || mode=="enable" || mode=="recover"){
        CHECK(!ActiveProfile());
        CHECK(!status.running);
        if(mode=="off") CHECK(!status.enabled);
        if(mode=="auto") CHECK(status.enabled);
        if(mode=="enable") CHECK(SetTrialEnabled(true));
        if(mode=="recover"){
            CHECK(status.recovered && !status.enabled);
            CHECK(SetTrialEnabled(true));
        }
    } else {
        CHECK(status.running && ActiveProfile() && ActiveProfile()->Dx11Eligible());
        if(mode=="interrupt") TerminateProcess(GetCurrentProcess(),42);
        if(mode=="disable"){
            CHECK(SetTrialEnabled(false));
            CHECK(!ActiveProfile());
        }
        if(mode=="reject"){
            for(int i=0;i<119;i++) ReportRuntimeStats(0,0,1,nullptr);
            CHECK(ActiveProfile());
            ReportRuntimeStats(0,0,1,nullptr);
            CHECK(!ActiveProfile() && TrialStatus().failed);
        }
    }
    CHECK(ExportDiagnostics());
    FinishTrial();
    return 0;
}
