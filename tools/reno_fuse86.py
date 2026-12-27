"""Fuse CameraFilters into reviewed upstream swapchain proxies, never a second Present."""
import os, re, shutil, subprocess as sp, json, hashlib
from pathlib import Path
import reno_native81 as n
BASE=n.ROOT/'build_tmp/b86'
PROXY='swap_chain_proxy_pixel_shader'
GAMES=['endfield','tempopo']
FIELDS={'color':'Desaturation','lut':'Warm LUT','sharp':'Sharpen','bloom':'Local bloom'}

def once(s,x,y):
    if s.count(x)!=1:raise ValueError(x)
    return s.replace(x,y)

def proxy_file(src):
    paths=[src/(PROXY+'.ps_'+target+'.hlsl') for target in ('5_x','5_0','4_0')]
    matches=[p for p in paths if p.is_file()]
    if len(matches)!=1:raise ValueError('Unsupported or ambiguous DX11 proxy')
    return matches[0]

def build(game):
    src=n.UP/'src/games'/game
    folder=BASE/'fused'/game
    folder.mkdir(parents=True,exist_ok=True)
    original=BASE/'batch'/game
    embed=folder/'embed'
    shutil.copytree(original/'embed',embed,dirs_exist_ok=True)
    header=(src/'shared.h').read_text(encoding='utf-8-sig')
    fields=''.join('  float cf86_'+k+';\n' for k in FIELDS)
    i=header.index('};',header.index('struct ShaderInjectData {'))
    header=header[:i]+fields+header[i:]
    header=header.replace('#include "../../','#include "'+(n.UP/'src').as_posix()+'/')
    (folder/'shared.h').write_text(header)
    path=proxy_file(src)
    proxy=path.read_text(encoding='utf-8-sig')
    draw=(n.UP/'src/shaders/draw.hlsl').read_text(encoding='utf-8-sig')
    i=draw.index('float3 SwapChainPass(float3 color, float2 position, Config config)')
    fn=draw[i:draw.index('\n}',i)+2].replace('SwapChainPass(', 'CF86Output(')
    fn=once(fn,'color = DecodeColor(color, config.swap_chain_decoding);',
        'color = CF86Filter(DecodeColor(color, config.swap_chain_decoding),position,config.swap_chain_decoding);')
    custom=(n.ROOT/'tools/native_filter86.hlsl').read_text()
    proxy=once(proxy,'float4 main','namespace renodx { namespace draw {\n'+custom+'\n'+fn+'\n}}\nfloat4 main')
    proxy=once(proxy,'return renodx::draw::SwapChainPass(t0.Sample(s0, uv));',
        'return float4(renodx::draw::CF86Output(t0.Sample(s0, uv).rgb,uv,renodx::draw::BuildConfig()),1);')
    (folder/'proxy.hlsl').write_text(proxy)
    dual=path.name.endswith('5_x.hlsl')
    for i in ([0,1] if dual else [0]):
        major='4' if path.name.endswith('4_0.hlsl') else '5'
        key=PROXY+('_dx1'+str(i+1) if dual else '')
        dest=embed/(key+'.cso')
        sp.run(['fxc','-T','ps_'+major+'_'+str(i),'-E','main','-O3','-Qstrip_reflect','-D__SHADER_TARGET_MAJOR='+major,'-D__SHADER_TARGET_MINOR='+str(i),'-DNDEBUG','-Fo',str(dest),'proxy.hlsl'],cwd=folder,check=True)
        data=dest.read_bytes()
        (embed/(key+'.h')).write_text('#pragma once\n#include <array>\ninline constexpr std::array<unsigned char,'+str(len(data))+'> __'+key+'={'+','.join(map(str,data))+'};\n')
    code=(original/'adapter.cpp').read_text(encoding='utf8')
    # Attach after the game's settings are constructed, before the upstream settings registry.
    insert='if(fdw_reason==DLL_PROCESS_ATTACH){\n'
    for key,label in FIELDS.items():
        insert+='settings.push_back(new renodx::utils::settings::Setting{.key="CF86_'+key+'",.binding=&shader_injection.cf86_'+key+',.default_value=0.f,.label="CameraFilters '+label+'",.min=0.f,.max=1.f,.format="%.2f"});\n'
    token='renodx::utils::settings::Use(fdw_reason, &settings'
    code=once(code,token,insert+'}\n  '+token)
    code=code.replace('#include "../../','#include "'+(n.UP/'src').as_posix()+'/')
    (folder/'adapter.cpp').write_text(code,encoding='utf8')
    dll=folder/(game+'.addon64')
    includes=[n.ROOT/'src',n.UP/'external/reshade',n.UP/'external/gtl/include',n.FROZEN,folder,src]
    sp.run(['cl','/nologo','/std:c++latest','/bigobj','/EHsc','/utf-8','/MT','/O2','/DNDEBUG','/DWIN32=1','/DNOMINMAX','/LD',*['/I'+str(x) for x in includes],'adapter.cpp','/link','/OUT:'+str(dll),'user32.lib','shell32.lib','version.lib','advapi32.lib','ole32.lib','dxgi.lib','d3d11.lib','d3d12.lib','dxguid.lib'],cwd=folder,check=True)
    return hashlib.sha256(dll.read_bytes()).hexdigest()
if __name__=='__main__':
    results={g:build(g) for g in GAMES}
    (BASE/'fused.json').write_text(json.dumps(results,indent=2))
    print(results)
