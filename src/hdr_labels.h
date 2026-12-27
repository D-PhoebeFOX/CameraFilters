#pragma once
#include "hdr_metrics.h"
#include "filter.h"
#include "i18n.h"
#include <string>
#include <cstdio>
#include <cstring>
namespace cfx::hdrstats {
inline bool chinese(){return !std::strcmp(i18n::Tr3("en","zh","ja"),"zh");}
inline const char* translate(const std::string& key,const std::string& fallback){
    if(chinese()){
        static constexpr const char* names[][2]={
            {"ToneMapVideoNits","过场动画亮度（尼特）"},{"FxVideoNits","视频亮度（尼特）"},
            {"FxHDRVideosPeakNits","视频峰值亮度（尼特）"},{"FxHDRVideos","视频 HDR"},
            {"FxVideoITM","视频逆色调映射"},{"VideoAutoHDR","过场动画自动 HDR"},{"HDRVideos","视频 HDR"},
            {"fxBloom","泛光"},{"fxVignette","暗角"},{"FxGrainStrength","胶片颗粒强度"},
            {"AliasIsolationTAA","时域抗锯齿隔离"},{"fxChromaticAberration","色差"},
            {"fxSharpening","锐化"},{"fxFilmGrain","胶片颗粒"},{"fxMotionBlur","动态模糊"},
            {"fxLensFlare","镜头光晕"},{"fxDoF","景深"},{"fxSaturation","饱和度"}
        };
        for(auto& item:names) if(!_stricmp(key.c_str(),item[0])) return item[1];
    }
    return fallback.c_str();
}
inline const char* metrics(){
    thread_local char line[192];
    int n=std::snprintf(line,sizeof(line),chinese()?"DX11 额外重放 %u | 克隆资源 %.2f MiB":"DX11 replays %u | Clones %.2f MiB",
        lastExtras.load(),bytes.load()/1048576.0);
    if(filter::GpuTimingSupported() && n>0 && size_t(n)<sizeof(line))
        std::snprintf(line+n,sizeof(line)-n,chinese()?" | 滤镜 GPU %.3f ms":" | Filter GPU %.3f ms",filter::GpuTimingMs());
    return line;
}
}
