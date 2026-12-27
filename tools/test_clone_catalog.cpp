#include "resource_upgrade.h"
#include <cstdio>
#include <filesystem>
using namespace cfx::resource_upgrade;
int wmain(int argc,wchar_t** argv){
    int checked=0;
    for(int i=1;i<argc;i++){
        cfx::profile::Profile profile;
        if(!cfx::profile::LoadProfileDir(std::filesystem::path(argv[i]).u8string(),&profile)) return 2;
        for(auto& r:profile.resourceRules){
            if(!r.clone2d) continue;
            RuleSet rules;
            rules.enabled=true;
            rules.rules.push_back(r);
            SetActiveRules(rules);
            D3D12_RESOURCE_DESC d{};
            d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            d.Format=FormatFromName(r.oldFormat);
            d.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            d.DepthOrArraySize=d.SampleDesc.Count=d.MipLevels=1;
            auto match=[&](){
                bool paired=false;
                D3D12_RESOURCE_DESC out{};
                return TransformCreate(&d,nullptr,&out,nullptr,nullptr,&paired) && paired &&
                       out.Format==DXGI_FORMAT_R16G16B16A16_FLOAT;
            };
            ObserveOutput(&rules,1920,1080);
            d.Width=r.width?r.width:1920;
            d.Height=r.height?r.height:1080;
            if(!match()) return 3;
            d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE3D;
            if(match()) return 4;
            d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            d.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
            if(match()) return 5;
            d.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            d.Width=640; d.Height=640;
            if(match()) return 6;
            ResizeOutput(&rules,3840,2160);
            d.Width=2880; d.Height=1620;
            if(match()!=(r.sizeMode=="aspect")) return 7;
            ForgetOutput(&rules);
            if(match()) return 8;
            printf("%s %s PASS\n",profile.id.c_str(),r.sizeMode.c_str());
            checked++;
        }
    }
    return checked?0:1;
}
