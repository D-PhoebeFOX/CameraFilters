"""Build pinned, unmodified RenoDX game entries with Windows SDK compilers."""
import subprocess as sp,sys,re,os,hashlib,json
from pathlib import Path
from reno_bridge81 import ROOT,UP,PIN
from concurrent.futures import ThreadPoolExecutor
OUT=ROOT/'build_tmp/b81/native'
FROZEN=OUT.parent/'sdk/frozen-61dce5ae18ca59931e27675c468e64118aba8744/include'
def compile_game(game):
    src=UP/'src/games'/game
    target=OUT/game
    embed=target/'embed'
    embed.mkdir(parents=True,exist_ok=True)
    tasks=[]
    for f in sorted(src.rglob('*.hlsl')):
        m=re.fullmatch(r'(.+)\.([pcv]s)_(\d)_(\d|x)\.hlsl',f.name)
        if not m:continue
        name,stage,major,minor=m.groups()
        name=re.sub(r'^.*?(0x[0-9a-fA-F]{8})$',r'\1',name)
        for i in ('0','1') if minor=='x' else (minor,):
            key=name+('_dx1'+str(int(i)+1) if minor=='x' else '')
            tasks.append((key,f,stage,major,i))
    if len({t[0] for t in tasks})!=len(tasks) or not tasks:raise ValueError('ambiguous shader set')
    def compile_one(task):
        k,f,stage,major,minor=task
        dest=embed/(k+'.cso')
        args=['fxc' if major!='6' else 'dxc','-T',stage+'_'+major+'_'+minor,'-E','main','-O3','-Qstrip_reflect','-D__SHADER_TARGET_MAJOR='+major,'-D__SHADER_TARGET_MINOR='+minor,'-DNDEBUG','-Fo',str(dest),str(f)]
        if major=='6' and int(minor)>=2:args.insert(1,'-enable-16bit-types')
        r=sp.run(args,capture_output=True)
        if r.returncode and major=='3' and b'X3025' in r.stderr+r.stdout:
            r=sp.run([args[0],'-Gec',*args[1:]],capture_output=True)
        if r.returncode:
            (embed/(k+'.log')).write_bytes(r.stdout+r.stderr)
            raise RuntimeError(k)
        data=dest.read_bytes()
        (embed/(k+'.h')).write_text('#pragma once\n#include <array>\ninline constexpr std::array<unsigned char,'+str(len(data))+'> __'+k+'={'+','.join(map(str,data))+'};\n')
        return k
    with ThreadPoolExecutor(int(os.getenv('CF_SHADER_JOBS','5'))) as pool:keys=list(pool.map(compile_one,tasks))
    (embed/'shaders.h').write_text(''.join('#include "'+k+'.h"\n' for k in keys)+'#define __ALL_CUSTOM_SHADERS '+','.join(('CustomDirectXShaders('+k[:-5]+')' if k.endswith('_dx11') else 'CustomShaderEntry('+k+')') for k in keys if k.startswith('0x') and not k.endswith('_dx12'))+'\n')
    includes=[ROOT/'src',UP/'external/reshade',UP/'external/gtl/include',FROZEN,target]
    dll=target/(game+'.addon64')
    entry=src/'addon.cpp'
    if os.environ.get('CFX_CATALOG82') and 'utils/settings.hpp' in entry.read_text(encoding='utf8',errors='ignore'):
        entry=target/'adapter.cpp'
        includes.append(src)
        code=(src/'addon.cpp').read_text(encoding='utf-8-sig')
        if game in ('endfield','wutheringwaves'):
            token="renodx::mods::shader::Use(fdw_reason"
            assert code.count(token)==1
            preamble='#include <atomic>\nstatic std::atomic<unsigned> cfMask{};\nextern "C" __declspec(dllexport) unsigned CFDrawMask(){return cfMask.load();}\n'
            wrap='if(fdw_reason==DLL_PROCESS_ATTACH){for(auto& [crc,shader]:custom_shaders){unsigned bit=1;switch(crc){'
            groups=[('uberpost',2),('ui',4)] if game=='endfield' else [('3_2/lutbuilder',8),('3_4/output',2),('3_5/output',2),('3_4/ui',4),('3_5/ui',4)]
            for group,bit in groups:
                for f in sorted((src/group).glob('*.hlsl')):
                    wrap+='case '+re.search('0x[0-9a-fA-F]{8}',f.name)[0]+':bit='+str(bit)+';break;'
            wrap+='} auto prev=shader.on_drawn;shader.on_drawn=[prev,bit](reshade::api::command_list* c){if(prev)prev(c);if(!(cfMask.load()&bit) && !(cfMask.fetch_or(bit)&bit))reshade::log::message(reshade::log::level::info,bit==2?"CF82 Post draw":bit==4?"CF82 UI draw":bit==8?"CF82 LUT draw":"CF82 Other draw");};}}\n'
            code=preamble+code.replace(token,wrap+token)
        entry.write_text(code+'\n#include "'+(ROOT/'tools/native_controls82.hpp').as_posix()+'"\n',encoding='utf8')
    elif game=='endfield' and os.environ.get('CFX_BRIDGE81')=='1':
        entry=target/'adapter.cpp'
        entry.write_text('#include "'+(src/'addon.cpp').as_posix()+'"\n#include "'+(ROOT/'tools/native_settings81.hpp').as_posix()+'"\n')
    args=['cl','/nologo','/std:c++latest','/bigobj','/EHsc','/utf-8','/MT','/O2','/DNDEBUG','/DWIN32=1','/DNOMINMAX','/LD',*['/I'+str(x) for x in includes],str(entry),'/link','/OUT:'+str(dll),'user32.lib','shell32.lib','version.lib','advapi32.lib','ole32.lib','dxgi.lib','d3d11.lib','d3d12.lib','dxguid.lib']
    r=sp.run(args,cwd=target,capture_output=True)
    (target/'build.log').write_bytes(r.stdout+r.stderr)
    if r.returncode:raise RuntimeError('compiler')
    return dict(programs=len(keys),sha256=hashlib.sha256(dll.read_bytes()).hexdigest())
if __name__=='__main__':
    if sp.check_output(['git','rev-parse','HEAD'],cwd=UP,text=True).strip()!=PIN:raise ValueError('snapshot')
    report={}
    for g in sys.argv[1:]:
        if not re.fullmatch('[a-z0-9_-]+',g):raise ValueError(g)
        try:report[g]=compile_game(g)
        except Exception as e:report[g]=dict(error=str(e))
        print(g,report[g],flush=True)
    (OUT/('results-'+sys.argv[1]+'.json')).write_text(json.dumps(report,indent=2))
    sys.exit(int(any('error' in v for v in report.values())))
