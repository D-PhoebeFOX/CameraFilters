"""Beta 81 offline experiment. Only execute reviewed entry points at the pinned revision."""
from pathlib import Path
import subprocess as sp, re, json, hashlib, shutil, tempfile
ROOT=Path(__file__).resolve().parents[1]
UP=ROOT/'build_tmp/reno28'
PIN='b3ed369424f77005afe8e43825506f4f8ace7cf9'
GAMES=['unchartedlotc','dmc5','seaofthieves']
def run(args,**kw):
    return sp.run(args,check=True,capture_output=True,timeout=90,**kw).stdout
def main():
    if run(['git','rev-parse','HEAD'],cwd=UP).decode().strip()!=PIN: raise ValueError('review upstream before executing')
    out=ROOT/'build_tmp/b81'
    out.mkdir(exist_ok=True)
    sdk=UP/'external/reshade'
    report={}
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        work=Path(tmp)
        for game in GAMES:
            src=UP/'src/games'/game/'addon.cpp'
            orig=run(['git','show',PIN+':src/games/'+game+'/addon.cpp'],cwd=UP)
            if src.read_bytes().replace(b'\r\n',b'\n')!=orig: raise ValueError(game)
            root=work/game
            local=root/'src/games'/game/'addon.cpp'
            local.parent.mkdir(parents=True)
            shutil.copy(src,local)
            for h in ['src/mods/shader.hpp','src/mods/swapchain.hpp','src/utils/settings.hpp','include/reshade.hpp','deps/imgui/imgui.h']:
                f=root/h
                f.parent.mkdir(parents=True,exist_ok=True)
                f.write_text('#include <bridge81.hpp>\n')
            shutil.copy(UP/'src/utils/date.hpp',root/'src/utils')
            embed=root/'embed'
            embed.mkdir()
            folder=ROOT/'build_tmp/dx76'/game if game!='unchartedlotc' else ROOT/'build_tmp/all28b/Profiles/unchartedlotc/shaders'
            blobs={}
            for f in sorted(folder.glob('*.cso')):
                key=re.search('0x[0-9a-fA-F]{8}',f.name)[0]
                data=f.read_bytes()
                blobs[key]=data
                (embed/(key+'.h')).write_text('inline constexpr unsigned char __'+key+'[]={'+','.join(map(str,data))+'};')
            (embed/'shaders.h').write_text(''.join('#include "'+k+'.h"\n' for k in blobs)+'#define __ALL_CUSTOM_SHADERS '+','.join('CustomShaderEntry('+k+')' for k in blobs)+'\n')
            ref=['g++','-std=c++23','-DWIN32=1','-DNOMINMAX','-fms-extensions','-include','windows.h','-I'+str(UP/'external/frozen/include'),'-I'+str(out/'sdk/frozen-61dce5ae18ca59931e27675c468e64118aba8744/include'),'-fsyntax-only','-fmax-errors=3','-I'+str(sdk),'-I'+str(UP/'external/gtl/include'),'-I'+str(root),str(src)]
            # Only generated embed includes are shared with the real SDK.
            shared=root/'reference'
            shared.mkdir()
            shutil.copytree(embed,shared/'embed')
            ref[-2]='-I'+str(shared)
            pre=sp.run([*ref,'-E','-o',str(root/'original.ii')],capture_output=True,timeout=90)
            # Count references in preprocessed RenoDX lines, excluding SDK declarations.
            events=set()
            inside=False
            if pre.returncode==0:
                with (root/'original.ii').open(errors='replace') as lines:
                    for line in lines:
                        if line.startswith('# '):
                            inside='/src/' in line.replace('\\','/') and '/external/' not in line.replace('\\','/')
                        elif inside:
                            events.update(re.findall(r'\b(?:register_event|RegisterEvent)\s*<\s*(?:reshade::)?addon_event::(\w+)',line))
            r=sp.run(ref,capture_output=True,timeout=90)
            (out/(game+'.log')).write_bytes(r.stderr)
            exe=root/'probe.exe'
            sp.run(['g++','-std=c++20','-I'+str(root),'-I'+str(ROOT/'tools'),str(local),'-o',str(exe)],check=True,timeout=90)
            result=run([exe],cwd=root).decode().splitlines()
            if sorted(result[1:])!=sorted(k[2:]+'.cso' for k in blobs):raise ValueError(result)
            for k,b in blobs.items():
                if (root/(k[2:]+'.cso')).read_bytes()!=b:raise ValueError(k)
            report[game]=dict(entry=result,registration_sites=sorted(events),preprocess=pre.returncode==0,reference_syntax=r.returncode==0,sha256={k:hashlib.sha256(v).hexdigest() for k,v in blobs.items()})
            print(game,len(events),result,pre.returncode,r.returncode,flush=True)
        exe=work/'gray.exe'
        sp.run(['g++','-std=c++17','-I'+str(ROOT/'src'),str(ROOT/'tools/test_dx11_gray.cpp'),'-o',str(exe),'-ld3d11','-ld3dcompiler','-ldxguid'],check=True)
        def gray(a,b):return run([exe,a,b]).decode()
        before=gray(ROOT/'build_tmp/dx76/dmc5/ConvertRec2020PS_0x6AB2B106.cso',ROOT/'build_tmp/dx76/seaofthieves/final_0x84B99833.cso')
        after=gray(work/'dmc5/6AB2B106.cso',work/'seaofthieves/84B99833.cso')
        if before!=after:raise ValueError(after)
        print(after)
        report['warp']=after.splitlines()
    (out/'probe.json').write_text(json.dumps(report,indent=2))
if __name__=='__main__':main()
