"""Package checksummed modules, with no implicit activation for unverified titles."""
import hashlib, json, shutil, subprocess as sp, sys, tempfile, zipfile, configparser
from pathlib import Path
from reno_fuse86 import BASE, GAMES, n
from reno_package82 import test, RS, FROZEN, mapping
from reno_headless83 import DLL

ROOT=n.ROOT
import re
VERSION=re.search(r'#define CFX_VERSION "([0-9.]+(?:-dev)?)"',(ROOT/'src/version.h').read_text()).group(1)
ARCHIVE=ROOT/f'dist/CameraFilters-v{VERSION}-win64.zip'
INDEX=ROOT/'tools/native50.ini'

def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def stage_index(game, folder):
    # Filenames are hints, not proof that HDR or a resource upgrade worked.
    bits={}
    for p in (folder/'embed').glob('0x*.cso'):
        m=re.match(r'0x([0-9a-fA-F]{8})',p.name)
        if m:bits[m[1].upper()]=1
    source=n.UP/'src/games'/game
    for p in source.rglob('*.hlsl'):
        m=re.search(r'0x([0-9a-fA-F]{8})',p.name)
        if not m or m[1].upper() not in bits:continue
        name=p.relative_to(source).as_posix().lower()
        stage=2 if re.search('tonemap|tone_map|uberpost|output|present|finalpass|swap_chain',name) else 4 if re.search(r'(^|[/_.-])(ui|hud|subtitle)',name) else 8 if 'lut' in name else 16 if 'post' in name else 1
        bits[m[1].upper()]=stage
    return ''.join(k+' '+str(v)+'\n' for k,v in sorted(bits.items()))

def read_games():
    ini=configparser.ConfigParser(interpolation=None)
    ini.optionxform=str
    ini.read(INDEX,encoding='ascii')
    if len(set(k.lower() for k in ini['Games']))!=len(ini['Games']):raise ValueError('duplicate')
    return {g:e for e,g in ini['Games'].items()}

def reviewed_proxies():
    fused=json.loads((BASE/'fused.json').read_text())
    hashes={g:fused[g] for g in GAMES}
    if VERSION.startswith("5.1.") and (BASE/'checks51.json').exists():
        for game, row in json.loads((BASE/'checks51.json').read_text()).items():
            if game not in hashes and row.get('neutral') is True and row.get('four_filters') is True:
                hashes[game]=row['sha256']
    return hashes

def stage(initial=False):
    games=read_games()
    batch=json.loads((BASE/'batch.json').read_text())
    folders={}
    reviewed=reviewed_proxies()
    for g in games:
        if g in reviewed:
            folder=BASE/'fused'/g
            if digest(folder/(g+'.addon64'))!=reviewed[g]:
                raise ValueError('fused module '+g)
        elif g in batch:
            folder=BASE/'batch'/g
            if batch[g].get('sha256')!=digest(folder/(g+'.addon64')):raise ValueError(g)
        elif initial and g in mapping():
            folder=ROOT/'build_tmp/b82/modules'/g
        else:raise ValueError('pending '+g)
        folders[g]=folder
    return folders

def pack(initial=False):
    folders=stage(initial)
    games=read_games()
    with tempfile.TemporaryDirectory(dir=BASE) as t:
        base=Path(t)/'base.zip'
        sp.run([sys.executable,'tools/reno_runtime.py',base,'--grades','build_tmp/dx76/grades.json'],cwd=ROOT,check=True)
        prefix='CameraFilters/Native82/'
        index=INDEX.read_text().rstrip()+'\n[SHA256]\n_runtime='+digest(DLL)+'\n'
        info={}
        with zipfile.ZipFile(base,'a',zipfile.ZIP_DEFLATED) as z:
            z.write(DLL,prefix+'runtime/ReShade-Addons.dll')
            for g,d in folders.items():
                mod=d/(g+'.addon64')
                sha=digest(mod)
                index+=g+'='+sha+'\n'
                info[g]=dict(probe=games[g],sha256=sha,verified=False,fused=d.parent==BASE/"fused")
                z.writestr(prefix+g+"/stages.txt",stage_index(g,d))
                z.write(mod,prefix+g+'/'+mod.name)
            z.writestr(prefix+'catalog.ini',index)
            z.writestr(prefix+'catalog.json',json.dumps(dict(abi=86,commit=n.PIN,games=info),indent=2))
            for name,f in [('RenoDX',n.UP/'LICENSE'),('ReShade',RS/'LICENSE.md'),('Frozen',FROZEN.parent/'LICENSE'),('GTL',n.UP/'external/gtl/LICENSE')]:
                z.write(f,prefix+'licenses/'+name+'.txt')
            for f in list((RS/'deps').glob('*/LICENSE*'))+list((n.UP/'external/gtl/licenses').glob('*')):
                if f.is_file():z.write(f,prefix+'licenses/'+f.parent.name+'/'+f.name)
            z.writestr('CameraFilters/Games.txt','Candidate executable names only. Not validated in-game.\n'+INDEX.read_text())
            if VERSION.startswith('5.1.'):
                for name in ('docs/RELEASE_51.md','docs/MODULES_51.zh.md','tools/upgrade51.py','tools/share_feedback51.py','tools/native50.ini','tools/delta51.ps1','tools/analyze_feedback50.py','tools/share_preset51.py'):
                    z.write(ROOT/name,'CameraFilters/'+name)
            if VERSION.endswith('-dev'):
                z.writestr('CameraFilters/DEV.txt','CameraFilters '+VERSION+' | Local test only. Unsigned. No in-game verification.\n仅供本地测试，未签名，未实机验证。仅限非商业使用，须保留署名及完整许可。\nExperimental display filters / 实验性显示滤镜：'+', '.join(k for k,v in info.items() if v['fused']))
            for doc in ('README.md','README.zh-CN.md','CHANGELOG.md','docs/GAMES_5.0.0.md'):
                z.write(ROOT/doc,'CameraFilters/'+doc)
            z.write(ROOT/'docs/GAME_HDR_5.0.0.md','CameraFilters/GAME_HDR_5.0.0.md')
        with zipfile.ZipFile(base) as z:
            if z.testzip():raise ValueError('zip')
        pending=ARCHIVE.with_suffix('.pending')
        shutil.copy2(base,pending)
        test(ARCHIVE,ROOT/'build_tmp/b82/modules',games,ROOT/'build_tmp/v51',True,BASE/'warp/reshade/bin/x64/Release/ReShade64.dll',True)
        if not initial:pending.replace(ARCHIVE)

if __name__=='__main__':pack('--preview' in sys.argv)
