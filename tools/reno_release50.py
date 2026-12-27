"""Package checksummed modules, with no implicit activation for unverified titles."""
import hashlib, json, shutil, subprocess as sp, sys, tempfile, zipfile, configparser
from pathlib import Path
from reno_fuse86 import BASE, GAMES, n
from reno_package82 import test, RS, FROZEN, mapping
from reno_headless83 import DLL

ROOT=n.ROOT
import re
VERSION=re.search(r'#define CFX_VERSION "([0-9.]+)"',(ROOT/'src/version.h').read_text()).group(1)
ARCHIVE=ROOT/f'dist/CameraFilters-v{VERSION}-win64.zip'
INDEX=ROOT/'tools/native50.ini'

def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def read_games():
    ini=configparser.ConfigParser(interpolation=None)
    ini.optionxform=str
    ini.read(INDEX,encoding='ascii')
    if len(set(k.lower() for k in ini['Games']))!=len(ini['Games']):raise ValueError('duplicate')
    return {g:e for e,g in ini['Games'].items()}

def stage(initial=False):
    games=read_games()
    batch=json.loads((BASE/'batch.json').read_text())
    folders={}
    for g in games:
        if g in GAMES:
            folder=BASE/'fused'/g
            if digest(folder/(g+'.addon64'))!=json.loads((BASE/'fused.json').read_text())[g]:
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
                info[g]=dict(probe=games[g],sha256=sha,verified=False,fused=g in GAMES)
                z.write(mod,prefix+g+'/'+mod.name)
            z.writestr(prefix+'catalog.ini',index)
            z.writestr(prefix+'catalog.json',json.dumps(dict(abi=86,commit=n.PIN,games=info),indent=2))
            for name,f in [('RenoDX',n.UP/'LICENSE'),('ReShade',RS/'LICENSE.md'),('Frozen',FROZEN.parent/'LICENSE'),('GTL',n.UP/'external/gtl/LICENSE')]:
                z.write(f,prefix+'licenses/'+name+'.txt')
            for f in list((RS/'deps').glob('*/LICENSE*'))+list((n.UP/'external/gtl/licenses').glob('*')):
                if f.is_file():z.write(f,prefix+'licenses/'+f.parent.name+'/'+f.name)
            z.writestr('CameraFilters/Games.txt','Candidate executable names only. Not validated in-game.\n'+INDEX.read_text())
            z.write(ROOT/'docs/GAME_HDR_5.0.0.md','CameraFilters/GAME_HDR_5.0.0.md')
        with zipfile.ZipFile(base) as z:
            if z.testzip():raise ValueError('zip')
        pending=ARCHIVE.with_suffix('.pending')
        shutil.copy2(base,pending)
        test(ARCHIVE,ROOT/'build_tmp/b82/modules',games,ROOT/'build_tmp/v50',True,BASE/'warp/reshade/bin/x64/Release/ReShade64.dll',True)
        if not initial:pending.replace(ARCHIVE)

if __name__=='__main__':pack('--preview' in sys.argv)
