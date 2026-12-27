"""Build a private opt-in validation bundle. No production admission changes."""
from pathlib import Path
import re,zipfile,hashlib,json,sys,subprocess as sp,tempfile,shutil
from reno_native81 import ROOT,UP,OUT,FROZEN,PIN
from reno_catalog82 import games as index82
OUT=ROOT/'build_tmp/b82/modules'
RS=UP/'external/reshade'
ARCHIVE=ROOT/'dist/CameraFilters-beta.83-native-lab.zip'
def mapping():
    return {v:k for k,v in index82().items()}
def pack():
    games=mapping()
    if not games:raise ValueError(games)
    with tempfile.TemporaryDirectory(dir=OUT) as t:
        base=Path(t)/'base.zip'
        sp.run([sys.executable,'tools/reno_runtime.py',base,'--grades','build_tmp/dx76/grades.json'],cwd=ROOT,check=True)
        with zipfile.ZipFile(base,'a',compression=zipfile.ZIP_DEFLATED) as z:
            info={}
            z.write(ROOT/'tools/native82.ini','CameraFilters/Native82/catalog.ini')
            z.write(ROOT/'build_tmp/b83/reshade/bin/x64/Release/ReShade64.dll','CameraFilters/Native82/runtime/ReShade-Addons.dll')
            approved=json.loads((OUT.parent/'modules.json').read_text())
            for game,exe in games.items():
                folder=OUT/game
                path='CameraFilters/Native82/'+game+'/'
                dll=folder/(game+'.addon64')
                if approved[game]['sha256']!=hashlib.sha256(dll.read_bytes()).hexdigest():raise ValueError(game)
                z.write(dll,path+dll.name)
                info[game]=dict(probe=exe,sha256=hashlib.sha256(dll.read_bytes()).hexdigest(),verified=False)
            z.writestr('CameraFilters/Native82/catalog.json',json.dumps(dict(commit=PIN,games=info),indent=2))
            for name,f in [('RenoDX',UP/'LICENSE'),('ReShade',RS/'LICENSE.md'),('Frozen',FROZEN.parent/'LICENSE'),('GTL',UP/'external/gtl/LICENSE')]:
                z.write(f,'CameraFilters/Native82/licenses/'+name+'.txt')
            for f in list((RS/'deps').glob('*/LICENSE*'))+list((UP/'external/gtl/licenses').glob('*')):
                if f.is_file():z.write(f,'CameraFilters/Native82/licenses/'+f.parent.name+'/'+f.name)
            z.write(ROOT/'docs/NATIVE83.zh.md','CameraFilters/NATIVE83.zh.md')
        with zipfile.ZipFile(base) as z:
            if z.testzip():raise ValueError('zip')
        shutil.copy2(base,ARCHIVE.with_suffix('.pending'))
def test(archive=ARCHIVE,out=OUT,games=None,report=ROOT/"build_tmp/b83",software=False,warp_runtime=None,feedback=False):
    results={}
    controls={}
    with tempfile.TemporaryDirectory(dir=out) as t:
        root=Path(t)
        cwd=root/"Client/Binaries/Win64"
        cwd.mkdir(parents=True)
        with zipfile.ZipFile(archive.with_suffix(".pending")) as z:z.extractall(cwd)
        if warp_runtime:
            isolated=cwd/'CameraFilters/Native82'
            shared=isolated/'runtime/ReShade-Addons.dll'
            catalog=isolated/'catalog.ini'
            before=hashlib.sha256(shared.read_bytes()).hexdigest()
            shutil.copyfile(warp_runtime,shared)
            catalog.write_text(catalog.read_text().replace(before,hashlib.sha256(shared.read_bytes()).hexdigest()))
        source=(ROOT/'tools/test_dx11_gray.cpp').read_text()
        source=source.replace('argc==3 ||','argc==4 ||').replace('ID3D11Device* d=nullptr;',r'''REQUIRE(LoadLibraryW(L".\\CameraFilters.asi"));
    if(argc>3&&!strcmp(argv[3],"skip")){
        Sleep(1100);
        REQUIRE(!GetModuleHandleW(L"ReShade.asi"));
        return 0;
    }
    for(int i=0;i<250 && !GetModuleHandleW(L"ReShade.asi");++i)Sleep(10);
    REQUIRE(GetModuleHandleW(L"ReShade.asi"));
    Sleep(650);
    ID3D11Device* d=nullptr;''').replace('D3D_DRIVER_TYPE_WARP','D3D_DRIVER_TYPE_WARP' if software else 'D3D_DRIVER_TYPE_HARDWARE')
        if software:
            source=source.replace('Sleep(650);','Sleep(1100);')
        probe=r"""
    REQUIRE(argc==4);
    auto mod=GetModuleHandleA(argv[3]); argc=3;
    REQUIRE(mod);
    auto fn=(CFControls82)GetProcAddress(mod,"CFControls");
    if(fn){
        unsigned total=0,filters=0;
        for(unsigned k=0;k<512;k++){
            CFControl82 row{};
            int state=fn(k,&row,0);
            if(!state)break;
            if(state<0)continue;
            REQUIRE(row.hi>row.lo && std::isfinite(row.value) && row.count<=24);
            if(row.enabled)total++;
            if(row.enabled && !strncmp(row.key,"CF86_",5)){
                REQUIRE(row.reset && row.value==0 && row.lo==0 && row.hi==1);
                row.value=.65f;
                REQUIRE(fn(k,&row,1)==1 && fn(k,&row,0)==1 && std::abs(row.value-.65f)<.001f);
                REQUIRE(fn(k,&row,2)==1 && fn(k,&row,0)==1 && row.value==0);
                filters++;
            }
        }
        printf("CFControls %u\n",total);printf("filters %u\n",filters);
    }
"""
        if feedback:
            probe+=r"""
    auto capture=reinterpret_cast<unsigned(*)(char*,unsigned)>(GetProcAddress(GetModuleHandleW(L"ReShade.asi"),"CFReport50"));
    REQUIRE(capture&&capture(nullptr,0));
    auto status51=reinterpret_cast<unsigned(*)(unsigned,unsigned,unsigned)>(GetProcAddress(GetModuleHandleW(L"ReShade.asi"),"CFStatus51"));
    REQUIRE(status51&&status51(1,0,0)>0);
"""
            i=source.rindex("    return 0;")
            source=source[:i]+r"""
    static char report[1048576];
    unsigned size=capture(report,sizeof(report));
    REQUIRE(size>0&&size<sizeof(report));
    report[size]=0;
    printf("%s",report);
    REQUIRE(strstr(report," draw ")!=nullptr);
""" +source[i:]
        (cwd/'host.cpp').write_text('#include "native_controls.h"\n'+source.replace('    auto* vsCode',probe+'    auto* vsCode'))
        host=cwd/'host.exe'
        sp.run(['g++','-O2','-static','-std=c++17','-I'+str(ROOT/'src'),str(cwd/'host.cpp'),'-o',str(host),'-ld3d11','-ld3dcompiler','-ldxguid'],check=True)
        for g,name in (games or mapping()).items():
            exe=cwd/name
            shutil.copy(host,exe)
            folder=cwd/'CameraFilters/Native82'/g
            def expect_skip():
                sp.run([exe,'-','-','skip'],cwd=cwd,timeout=15,check=True)
            if g=='endfield':expect_skip()
            (folder/'enable.flag').touch()
            if g=='endfield':
                (folder/'disable.flag').touch()
                expect_skip()
                (folder/'disable.flag').unlink()
                if software:
                    extra=folder/'extra.addon64'
                    extra.touch()
                    expect_skip()
                    extra.unlink()
                    mod=folder/(g+'.addon64')
                    original=mod.read_bytes()
                    mod.write_bytes(original+b'bad')
                    expect_skip()
                    mod.write_bytes(original)
                    if feedback:
                        guard=folder/'session51.dat'
                        guard.write_bytes(bytes([2]))
                        expect_skip()
                        if 'hooks-begin' not in (cwd/('CameraFilters.'+name+'.log')).read_text(errors='replace'):
                            raise ValueError('crash loop fallback')
                        guard.unlink()
                        for filename in ('loading.flag','ReShade.asi'):
                            stale=folder/filename
                            # A prior fallback can already have linked this name to the shared DLL.
                            stale.unlink(missing_ok=True)
                            stale.write_bytes(b'stale')
                            expect_skip()
                            trace=(cwd/('CameraFilters.'+name+'.log')).read_text(errors='replace')
                            if 'hooks-begin' not in trace:
                                raise ValueError('standard hooks missing after '+filename)
                            stale.unlink()
            if g=='wutheringwaves':expect_skip()
            if g=='wutheringwaves':
                (root/'Wuthering Waves.exe').touch()
            # ReShade ASI uses its own module directory for the default config.
            try:
                r=sp.run([exe,out/'dmc5/embed/0x6AB2B106.cso',out/'seaofthieves/embed/0x84B99833.cso',g+'.addon64'],cwd=cwd,capture_output=True,timeout=25)
                if feedback and (folder/'session51.dat').read_bytes()!=bytes([0]):
                    raise ValueError('clean exit marker')
                if software and feedback and json.loads((isolated/'catalog.json').read_text())['games'][g]['fused'] and b'filters 4' not in r.stdout:
                    raise ValueError('missing integrated controls '+g)
                if software and g in ('tempopo','endfield') and b'filters 4' not in r.stdout:
                    raise ValueError('filter bridge failed '+repr(r.stderr[:180]))
                if feedback:
                    (report/'samples').mkdir(exist_ok=True)
                    (report/'samples'/(g+'.txt')).write_bytes(r.stdout+r.stderr)
                match=re.search(rb'CFControls (\d+)',r.stdout)
                controls[g]=int(match[1]) if match else None
                if r.returncode:print(r.stderr[:200])
                (report/'controls.json').write_text(json.dumps(controls,indent=2))
                log=(folder/'ReShade.log').read_text(errors='replace')
                trace=(cwd/('CameraFilters.'+name+'.log')).read_text(errors='replace')
                results[g]=dict(exit=r.returncode,registered='Registered add-on "RenoDX' in log,exclusive='exclusive state=2' in trace and 'hooks-begin' not in trace,readback=b'transparent UI discard PASS' in r.stdout)
            except Exception as err:results[g]=dict(error=str(err))
            print(g,results[g],flush=True)
            (report/'route.json').write_text(json.dumps(results,indent=2))
    if not all(x==dict(exit=0,registered=True,exclusive=True,readback=True) for x in results.values()):raise ValueError('route')
if __name__=='__main__':
    pack()
    test()
    ARCHIVE.with_suffix(".pending").replace(ARCHIVE)
