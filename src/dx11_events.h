#pragma once
#include <dxgi1_6.h>
#include <cstdint>

namespace cfx::events11 {
inline int encoding(DXGI_COLOR_SPACE_TYPE space){
    if(space==DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ||
       space==DXGI_COLOR_SPACE_RGB_STUDIO_G2084_NONE_P2020) return 1;
    if(space==DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709) return 0;
    return -1;
}
inline float sample(uint32_t frame,uint32_t channel){
    uint32_t seed=frame+0x9e3779b9u*(channel+1);
    seed^=seed>>16;seed*=0x7feb352du;
    seed^=seed>>15;seed*=0x846ca68bu;
    seed^=seed>>16;
    return float(seed>>8)*(1.f/16777216.f);
}
template<class Params>
inline void fill(Params& params,uint32_t frame,uint64_t ms,int color,bool dynamic){
    params.frame=float(frame);
    params.reserved0=float(ms);
    if(dynamic){
        for(unsigned i=0;i<3;++i) params.reserved[40+i]=sample(frame,i+1);
        if(color>=0) params.reserved[43]=float(color);
    }
}
}
