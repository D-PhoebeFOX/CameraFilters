"""WARP comparison of the actual original and fused PS bytecode at the declared DX11 constant buffer slot."""
from reno_fuse86 import BASE, GAMES, PROXY, n
import re
import subprocess as sp
from pathlib import Path

def test(game):
    root=BASE/'fused'/game
    src=(n.ROOT/'tools/test_dx11_gray.cpp').read_text()
    src=src[:src.index('    auto check=')]
    src=src.replace('float sample[]={0.5f,0.5f,0.5f,1.f};', '''td.Width=td.Height=4;
    float sample[64];
    for(int i=0;i<16;i++){
        sample[4*i]=i==6?2.7f:.82f;
        sample[4*i+1]=i==6?2.5f:.25f;
        sample[4*i+2]=i==6?2.f:.1f;
        sample[4*i+3]=1;
    }''').replace('{sample,16,16}','{sample,64,256}').replace('a=0.5;b=1;', 'a=b=float4(.375,.375,0,0);')
    shared=(root/'shared.h').read_text(encoding='utf-8-sig')
    slots=set(re.findall(r'register\(b(\d+)\s*\)',shared))
    if len(slots)!=1:raise ValueError('Ambiguous DX11 cbuffer slot')
    src=src.replace('PSSetConstantBuffers(0','PSSetConstantBuffers('+slots.pop())
    src='#include "shared.h"\n#include <vector>\n#include <cstring>\n'+src
    src+=r"""
    ID3D11PixelShader *ps[2]{};
    for(int i=0;i<2;i++){
        std::ifstream file(argv[i+1],std::ios::binary);
        std::vector<char> b((std::istreambuf_iterator<char>(file)),{});
        OK(d->CreatePixelShader(b.data(),b.size(),nullptr,&ps[i]));
    }
    struct Params{ ShaderInjectData v; char tail[512-sizeof(ShaderInjectData)]; } params{};
    auto& p=params.v;
    p.peak_white_nits=1000;p.diffuse_white_nits=203;p.graphics_white_nits=203;
    p.tone_map_type=1;p.tone_map_exposure=1;
    auto draw=[&](unsigned i){
        c->UpdateSubresource(cb,0,nullptr,&params,0,0);
        c->PSSetShader(ps[i],nullptr,0);c->Draw(3,0);
        c->CopyResource(read,output);
        D3D11_MAPPED_SUBRESOURCE m{};
        OK(c->Map(read,0,D3D11_MAP_READ,0,&m));
        std::vector<float> rgb((float*)m.pData,(float*)m.pData+3);
        c->Unmap(read,0);
        for(float v:rgb) REQUIRE(std::isfinite(v));
        return rgb;
    };
    auto diff=[](auto a,auto b){
        float delta=0;
        for(int k=0;k<3;k++)delta+=std::abs(a[k]-b[k]);
        return delta;
    };
    for(int mode=0;mode<MODES;mode++){
        SET_MODE
        auto ref=draw(0);
        printf("mode=%d reference=%.6f %.6f %.6f neutral_diff=%.7f\n",mode,ref[0],ref[1],ref[2],diff(ref,draw(1)));
        REQUIRE(diff(ref,draw(1))<.0001f);
        float* fields[]={&p.cf86_color,&p.cf86_lut,&p.cf86_sharp,&p.cf86_bloom};
        for(auto field:fields){
            *field=1;
            auto effect=draw(1);
            printf(" delta=%.6f\n",diff(ref,effect));
            REQUIRE(diff(ref,effect)>.00001f);
            *field=0;
            REQUIRE(diff(ref,draw(1))<.0001f);
        }
    }
    puts("WARP proxy PASS");
}
"""
    custom=game=='endfield'
    src=src.replace('MODES','2' if custom else '1').replace('SET_MODE','''p.swap_chain_encoding=mode?5:4;
        p.swap_chain_encoding_color_space=mode?0:1;
        p.swap_chain_clamp_color_space=-1;
        p.swap_chain_decoding=0;''' if custom else '')
    if 'float toneMapPeakNits;' in shared:
        for key,field in zip(('peak_white_nits','diffuse_white_nits','graphics_white_nits','tone_map_type','tone_map_exposure'),
                             ('toneMapPeakNits','toneMapGameNits','toneMapUINits','toneMapType','colorGradeExposure')):
            src=src.replace('p.'+key,'p.'+field)
    (root/'pixels.cpp').write_text(src)
    sp.run(['g++','-O2','-static','-std=c++17','-I'+str(n.ROOT/'src'),'pixels.cpp','-o','pixels.exe','-ld3d11','-ld3dcompiler','-ldxguid'],cwd=root,check=True)
    shader=Path('embed')/(PROXY+'_dx11.cso')
    if not (BASE/'batch'/game/shader).exists():shader=Path('embed')/(PROXY+'.cso')
    sp.run([root/'pixels.exe',BASE/'batch'/game/shader,root/shader],cwd=root,check=True)
if __name__=='__main__':
    for g in GAMES:
        print(g,flush=True)
        test(g)
