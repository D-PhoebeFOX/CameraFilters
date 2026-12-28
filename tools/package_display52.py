"""Package the opt-in RC only. Never overwrite the stable archive."""
from test_display52 import lab, package, runtime, root
from hashlib import sha256
import json
import zipfile

dest = root/'dist/CameraFilters-v5.2.0-rc.1-win64.zip'
base = 'CameraFilters/Native82/'
dll = base+'runtime/ReShade-Addons.dll'
ini = base+'catalog.ini'

def check(ok):
    if not ok:
        raise ValueError("Incompatible lab inputs")

def build():
    check(sha256(package.read_bytes()).hexdigest() == '6a99923f69ae23305c3b828bae2c37d3bd79ba265bafa2baafec65b865ac151f')
    asi = (lab/'lab/CameraFilters.asi').read_bytes()
    rt = runtime.read_bytes()
    check(b'CF52TestObserve' not in asi and b'5.2.0-rc.1' in asi and b'CF52SetPass' in asi and b'CF52SetPass' in rt)
    check(b'CF52TestSample' not in asi and b'CF52SetDX12' in rt and b'CF52SetDX12' in asi)
    check(b'CF52SetReset' in rt and b'CF52Ui' in rt)
    candidates = json.loads((root/'tools/display52_candidates.json').read_text())
    temp = dest.with_suffix('.tmp')
    with zipfile.ZipFile(package) as src:
        games = json.loads(src.read(base+'catalog.json'))['games']
        rows = src.read(ini).decode().splitlines()
        check(sum(r.startswith('_runtime=') for r in rows)==1)
        rows = ['_runtime='+sha256(rt).hexdigest() if r.startswith('_runtime=') else r for r in rows]
        rows.append('[Display52]')
        for game, digest in candidates.items():
            check(games[game]['fused'] is False and digest == games[game]['sha256'])
            check(sha256(src.read(base+game+'/'+game+'.addon64')).hexdigest()==digest)
            rows.append(game+'='+digest)
        rows.append('[Display52DX12]')
        for game, digest in json.loads((root/'tools/display52_dx12.json').read_text()).items():
            check(candidates.get(game)==digest)
            rows.append(game+'='+digest)
        rows.append('[Display52UI]')
        for game, hashes in json.loads((root/'tools/display52_ui.json').read_text()).items():
            check(game in candidates and all(len(h)==8 and int(h,16)>0 for h in hashes))
            rows.append(game+'='+','.join(hashes))
        replace = {'CameraFilters.asi':asi, dll:rt, ini:('\n'.join(rows)+'\n').encode()}
        check(replace.keys() <= set(src.namelist()))
        for doc in ('README.md','README.zh-CN.md','CHANGELOG.md'):
            replace['CameraFilters/'+doc]=(root/doc).read_bytes()
        with zipfile.ZipFile(temp,'w',zipfile.ZIP_DEFLATED,compresslevel=9) as out:
            out.write(root/'RELEASE_NOTES.md','CameraFilters/RELEASE_NOTES.md')
            out.write(root/'compat.json','compat.json')
            for name in src.namelist():
                check(not name.lower().endswith('enable.flag'))
                out.writestr(name, replace[name] if name in replace else src.read(name))
            out.write(root/'docs/DISPLAY_52.zh.md','CameraFilters/docs/DISPLAY_52.zh.md')
    with zipfile.ZipFile(temp) as out:
        check(out.testzip() is None)
    from check_release import check_zip
    check_zip(temp,'5.2.0-rc.1')
    temp.replace(dest)
    print(dest,sha256(dest.read_bytes()).hexdigest())

if __name__ == '__main__':
    build()
