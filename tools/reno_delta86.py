"""Create and apply offline, same-ABI module deltas. Run with games closed."""
from pathlib import Path
import argparse, configparser, hashlib, json, os, re, shutil, tempfile, zipfile

PREFIX='CameraFilters/Native82/'
RUNTIME='runtime/ReShade-Addons.dll'

def sha(data):
    return hashlib.sha256(data).hexdigest()

def check(test,reason):
    if not test: raise ValueError(reason)

def index(raw):
    ini=configparser.ConfigParser(interpolation=None)
    ini.read_string(raw.decode('ascii'))
    check(ini['Runtime']['ABI']=='86','ABI')
    ids=set(ini['Games'].values())
    check(all(re.fullmatch('[a-z0-9][a-z0-9_-]{0,80}',x) for x in ids),'id')
    check(set(ini['SHA256'])==ids|{'_runtime'},'hash set')
    check(all(re.fullmatch('[a-f0-9]{64}',v) for v in ini['SHA256'].values()),'digest')
    return {g+'/'+g+'.addon64':ini['SHA256'][g] for g in ids},ini['SHA256']['_runtime']

def delta(old,new,out):
    with zipfile.ZipFile(old) as a,zipfile.ZipFile(new) as b:
        old_ini=a.read(PREFIX+'catalog.ini')
        new_ini=b.read(PREFIX+'catalog.ini')
        before,r=index(old_ini)
        after,r2=index(new_ini)
        check(r==r2 and a.read('CameraFilters.asi')==b.read('CameraFilters.asi'),'full update required')
        with zipfile.ZipFile(out,'w',zipfile.ZIP_DEFLATED) as z:
            z.writestr('base.json',json.dumps(dict(asi=sha(a.read('CameraFilters.asi')),catalog=sha(old_ini))))
            z.writestr('catalog.ini',new_ini)
            z.writestr('catalog.json',b.read(PREFIX+'catalog.json'))
            for k,v in sorted(after.items()):
                if before.get(k)!=v:
                    data=b.read(PREFIX+k)
                    check(sha(data)==v,k)
                    z.writestr(k,data)
    return sha(Path(out).read_bytes())

def apply(plugins,patch,trusted_digest,simulate_failure=False):
    """trusted_digest must come from an independent, trusted channel."""
    plugins=Path(plugins).resolve(strict=True)
    live=plugins/'CameraFilters'/'Native82'
    check(live.resolve()==live,'redirected directory')
    raw=Path(patch).read_bytes()
    check(sha(raw)==trusted_digest.lower(),'untrusted delta')
    import io
    with zipfile.ZipFile(io.BytesIO(raw)) as z:
        base=json.loads(z.read('base.json'))
        check(sha((plugins/'CameraFilters.asi').read_bytes())==base['asi'],'ASI')
        old=(live/'catalog.ini').read_bytes()
        check(sha(old)==base['catalog'],'base catalog')
        before,r=index(old)
        after,r2=index(z.read('catalog.ini'))
        check(r==r2==sha((live/RUNTIME).read_bytes()),'runtime')
        changed={k for k,v in after.items() if before.get(k)!=v}
        expected=changed|{'base.json','catalog.ini','catalog.json'}
        check(set(z.namelist())==expected and len(z.namelist())==len(expected),'contents')
        for f in live.rglob('*'):
            check(not f.is_symlink() and not getattr(f,'is_junction',lambda:False)(),'redirected file')
        # Keep user INIs and per-game flags. Never copy runtime hard links as ordinary files.
        with tempfile.TemporaryDirectory(dir=live.parent,prefix='.native86-') as t:
            stage=Path(t)/'new'
            for link in live.glob('*/ReShade.asi'):
                check(link.samefile(live/RUNTIME),'foreign link')
            shutil.copytree(live,stage,ignore=lambda folder,names:
                ['ReShade.asi'] if Path(folder).parent==live and 'ReShade.asi' in names else [])
            for k in changed|{'catalog.ini','catalog.json'}:
                f=stage/k
                f.parent.mkdir(parents=True,exist_ok=True)
                f.write_bytes(z.read(k))
            for k,v in after.items():
                check(sha((stage/k).read_bytes())==v,'damaged module '+k)
            # The backup stays outside TemporaryDirectory until the swap succeeds.
            backup=live.parent/'.native86-previous'
            check(not backup.exists(),'previous recovery pending')
            live.rename(backup)
            try:
                if simulate_failure: raise OSError('rollback test')
                stage.rename(live)
            except BaseException:
                backup.rename(live)
                raise
            backup.rename(Path(t)/'completed')

if __name__=='__main__':
    p=argparse.ArgumentParser()
    p.add_argument('command',choices=['make','apply'])
    p.add_argument('arguments',nargs=3)
    a=p.parse_args()
    if a.command=='make':print(delta(*a.arguments))
    else:apply(*a.arguments)
