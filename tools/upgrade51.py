"""Optional Windows upgrade helper. Run from a fresh extraction with the game closed."""
from pathlib import Path
from uuid import uuid4
import sys,shutil,hashlib,configparser

def install(source,plugins):
    plugins=plugins.resolve(strict=True)
    source=source.resolve(strict=True)
    if plugins.name.lower()!='plugins' or plugins.parent.name.lower()!='optiscaler':
        raise ValueError('Select the OptiScaler/plugins directory')
    if source==plugins or source in plugins.parents or plugins in source.parents:
        raise ValueError('Extract to a separate directory before installation')
    names=('CameraFilters','CameraFilters.asi')
    backup=plugins.parent/('CameraFilters-backup-'+uuid4().hex)
    stage=backup/'staging'
    stage.mkdir(parents=True)
    moves=[]
    try:
        shutil.copytree(source/names[0],stage/names[0])
        shutil.copy2(source/names[1],stage/names[1])
        native=stage/names[0]/'Native82'
        if any(native.rglob('*.flag')) or (stage/names[0]/'Profiles').exists():
            raise ValueError('Use a clean release extraction')
        ini=configparser.ConfigParser(interpolation=None)
        ini.read(native/'catalog.ini',encoding='utf8')
        for game,sha in ini['SHA256'].items():
            path=native/('runtime/ReShade-Addons.dll' if game=='_runtime' else game+'/'+game+'.addon64')
            if hashlib.sha256(path.read_bytes()).hexdigest()!=sha:raise ValueError(game)
        for old in (plugins/names[0]/'Native82').glob('*/*.ini'):
            if old.name.lower()=='reshade.ini' or old.is_symlink():continue
            dest=native/old.parent.name/old.name
            if dest.parent.is_dir() and not dest.exists():shutil.copy2(old,dest)
        for name in reversed(names):
            old=plugins/name
            if old.exists():
                old.rename(backup/name)
                moves.append((backup/name,old))
        for name in names:
            (stage/name).rename(plugins/name)
            moves.append((plugins/name,stage/name))
    except Exception:
        for src,dst in reversed(moves):src.rename(dst)
        raise
    return backup

if __name__=='__main__':
    print('Backup:',install(Path(__file__).resolve().parents[2],Path(sys.argv[1])))
