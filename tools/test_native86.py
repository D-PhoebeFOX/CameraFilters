"""Never package these synthetic shader bindings. Exercise native events on WARP only."""
import zlib, shutil, subprocess as sp, hashlib, tempfile
from reno_fuse86 import n, BASE, GAMES, PROXY
from pathlib import Path

TRIAL=BASE/'synthetic'
def compile_fixture(g):
    d=TRIAL/g
    src=BASE/'fused'/g
    d.mkdir(parents=True,exist_ok=True)
    (d/'original.hlsl').write_text('float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target{return float4(0.13,0.26,0.39,1);}')
    sp.run(['fxc','-T','ps_5_0','-E','main','-Fo','original.cso','original.hlsl'],cwd=d,check=True)
    key=zlib.crc32((d/'original.cso').read_bytes())
    s=(src/'adapter.cpp').read_text(encoding='utf8')
    token='renodx::mods::shader::Use(fdw_reason, custom_shaders, &shader_injection);'
    # Only the isolated fixture needs a mutable table to append the test shader.
    s=s.replace('const renodx::mods::shader::CustomShaders custom_shaders =', 'renodx::mods::shader::CustomShaders custom_shaders =')
    assert s.count(token)==1
    s=s.replace(token,'''if(fdw_reason==DLL_PROCESS_ATTACH){
        custom_shaders.emplace(0x%08xu,renodx::mods::shader::CreateCustomShader(0x%08xu,__swap_chain_proxy_pixel_shader_dx11));
    }
    '''%(key,key)+token)
    if not (BASE/'batch'/g/'embed'/(PROXY+'_dx11.cso')).exists():
        s=s.replace('__swap_chain_proxy_pixel_shader_dx11','__swap_chain_proxy_pixel_shader')
    (d/'probe.cpp').write_text(s,encoding='utf8')
    inc=[n.ROOT/'src',n.UP/'external/reshade',n.UP/'external/gtl/include',n.FROZEN,src,n.UP/'src/games'/g]
    sp.run(['cl','/nologo','/std:c++latest','/bigobj','/EHsc','/utf-8','/MT','/O2','/DNDEBUG','/DWIN32=1','/DNOMINMAX','/LD',*['/I'+str(x) for x in inc],'probe.cpp','/link','/OUT:'+g+'.addon64','user32.lib','shell32.lib','version.lib','advapi32.lib','ole32.lib','dxgi.lib','d3d11.lib','d3d12.lib','dxguid.lib'],cwd=d,check=True)


def run(g,variant):
    base=TRIAL/g
    d=base/variant
    d.mkdir(exist_ok=True)
    shutil.copy(base/'original.cso',d)
    folder=d/'CameraFilters/Native82'/g
    folder.mkdir(exist_ok=True,parents=True)
    rt=folder.parent/'runtime'
    rt.mkdir(exist_ok=True)
    dll=rt/'ReShade-Addons.dll'
    runtime=BASE/('reference' if variant=='reference' else 'warp')/'reshade/bin/x64/Release/ReShade64.dll'
    shutil.copy(runtime,dll)
    mod=folder/(g+'.addon64')
    shutil.copy(base/mod.name,mod)
    shutil.copy(n.ROOT/'CameraFilters.asi',d)
    digest=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
    (folder.parent/'catalog.ini').write_text('[Runtime]\nABI=86\n[Games]\nprobe.exe='+g+'\n[SHA256]\n_runtime='+digest(dll)+'\n'+g+'='+digest(mod)+'\n')
    (folder/'enable.flag').touch()
    s=(BASE/'fused'/g/'pixels.cpp').read_text()
    s=s.replace('#include "shared.h"','#include "native_controls.h"')
    s=s.replace('    ID3D11Device* d=nullptr;',r'''    REQUIRE(LoadLibraryW(L".\\CameraFilters.asi"));
    for(int i=0;i<400&&!GetModuleHandleW(L"ReShade.asi");i++)Sleep(10);
    REQUIRE(GetModuleHandleW(L"ReShade.asi"));Sleep(900);
    ID3D11Device* d=nullptr;''')
    s=s[:s.index('    struct Params')] + s[s.index('    auto draw='):]
    s=s.replace('c->UpdateSubresource(cb,0,nullptr,&params,0,0);','')
    s=s[:s.index('    for(int mode=')]+r'''
    auto mod=GetModuleHandleA("GAME.addon64");
    REQUIRE(mod);
    auto fn=(CFControls82)GetProcAddress(mod,"CFControls");
    REQUIRE(fn);
    auto ref=draw(0);
    printf("native reference %.6f %.6f %.6f\n",ref[0],ref[1],ref[2]);
    REQUIRE(std::abs(ref[0]-.13f)>.001f);
    int count=0;
    for(unsigned k=0;k<512;k++){
        CFControl82 row{};
        auto r=fn(k,&row,0);
        if(!r)break;
        if(r<0||strncmp(row.key,"CF86_",5))continue;
        row.value=1;
        REQUIRE(fn(k,&row,1)==1);
        auto delta=diff(ref,draw(0));
        printf("%s %.7f\n",row.key,delta);
        REQUIRE(fn(k,&row,2)==1);
        REQUIRE(diff(ref,draw(0))<.0001f);
        if(delta>.00001f)++count;
    }
    REQUIRE(count==4);
    puts("Synthetic native injection + four filters PASS");
}
'''.replace('GAME',g)
    if variant=='reference':
        shutil.copy(dll,folder/'ReShade.asi')
        s=s.replace(r'.\\CameraFilters.asi',r'.\\CameraFilters\\Native82\\'+g+r'\\ReShade.asi')
    (d/'probehost.cpp').write_text(s)
    sp.run(['g++','-O2','-static','-std=c++17','-I'+str(n.ROOT/'src'),'probehost.cpp','-o','probe.exe','-ld3d11','-ld3dcompiler','-ldxguid'],cwd=d,check=True)
    proc=sp.run([d/'probe.exe','original.cso','original.cso'],cwd=d,timeout=45,capture_output=True,text=True)
    print(g,variant,proc.stdout,proc.stderr,flush=True)
    proc.check_returncode()
    return proc.stdout

if __name__=='__main__':
    import sys
    for g in GAMES:
        if '--reuse' not in sys.argv:compile_fixture(g)
        a=run(g,'reference')
        b=run(g,'integrated')
        if a!=b:raise ValueError('output differs: '+g)
        print(g,'reference vs integrated PASS')
