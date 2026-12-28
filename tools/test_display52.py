"""Isolated synthetic hosts; no files are written to game folders."""
import sys,hashlib,shutil,subprocess as sp,zipfile,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
lab=root/'build_tmp/v52'
runtime=lab/'reshade/bin/x64/Release/ReShade64.dll'
package=root/'dist/CameraFilters-v5.1.0-win64.zip'
def run(game,exe,bench=False,bridge=None,dx12=False):
    with tempfile.TemporaryDirectory(dir=lab) as tmp:
        d=Path(tmp)
        (d/'swap.cube').write_text('LUT_3D_SIZE 17\n'+''.join(f'{b/16} {g/16} {r/16}\n' for b in range(17) for g in range(17) for r in range(17)))
        shutil.copyfile(lab/('swap12.exe' if dx12 else 'bridge.exe' if bridge else 'probe.exe'),d/exe)
        if game:
            packaged=bridge and bridge.startswith('package')
            with zipfile.ZipFile(root/'dist/CameraFilters-v5.2.0-rc.1-win64.zip' if packaged else package) as z:
                if packaged:z.extract('CameraFilters/Native82/runtime/ReShade-Addons.dll',d)
                for f in z.namelist():
                    if f=='CameraFilters.asi' or f.startswith(('CameraFilters/Native82/catalog.ini','CameraFilters/Native82/'+game+'/')):
                        z.extract(f,d)
            base=d/'CameraFilters/Native82'
            if not packaged:
                (base/'runtime').mkdir()
                shutil.copy2(runtime,base/'runtime/ReShade-Addons.dll')
                index=base/'catalog.ini'
                rows=index.read_text().splitlines()
                index.write_text(''.join(('_runtime='+hashlib.sha256(runtime.read_bytes()).hexdigest() if row.startswith('_runtime=') else row)+'\n' for row in rows))
                if bridge:
                    shutil.copyfile(lab/'instrumented/CameraFilters.asi',d/'CameraFilters.asi')
                    if bridge in ('approved','mismatch'):
                        digest=hashlib.sha256((base/game/(game+'.addon64')).read_bytes()).hexdigest()
                        with index.open('a') as file:file.write('\n[Display52]\n'+game+'='+(digest if bridge=='approved' else '0'*64)+'\n')
                    if game=='farcry5' and bridge=='approved' and not dx12:
                        import re,zlib
                        data=(lab/'display52ps.h').read_text().split('const BYTE cf52ps[] =')[1]
                        crc=zlib.crc32(bytes(map(int,re.findall(r'\d+',data))))
                        with index.open('a') as file:file.write(f'\n[Display52UI]\n{game}={crc:08X}\n')
                    if dx12 and bridge=='approved':
                        with index.open('a') as file:file.write('\n[Display52DX12]\n'+game+'='+digest+'\n')
            (base/game/'enable.flag').touch()
        result=sp.run([d/exe]+(['bench12' if bench and dx12 else bridge or 'native'] if game else ['bench'] if bench else []),cwd=d,timeout=35,capture_output=True)
        print(exe,result.returncode,result.stdout.decode(errors='replace'),result.stderr.decode(errors='replace'),flush=True)
        if game:
            logs=''.join(p.read_text(errors='ignore') for p in d.glob('CameraFilters*.log'))
            if 'exclusive state=2' not in logs or 'hooks-begin' in logs:
                raise RuntimeError('Expected exclusive native rendering: '+game)
        if result.returncode:
            for p in d.rglob('*.log'):print(p.read_text(errors='ignore')[-300:])
        return result.returncode==0
if __name__=='__main__':
    results=[run(g,e) for g,e in [('','standalone.exe'),('dmc5','DevilMayCry5.exe'),('tempopo','Tempopo.exe'),('endfield','Endfield.exe'),('seaofthieves','SoTGame.exe')]]
    if '--bench' in sys.argv:results.append(run('', 'timings.exe',True))
    if not all(results):raise SystemExit(1)
