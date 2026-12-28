"""Create a solid 7z mirror only after verifying every decompressed file."""
import hashlib, subprocess, tempfile, zipfile, sys
from pathlib import Path
from package_display52 import dest,lab
from check_release import check_zip

def manifest(folder):
    return {p.relative_to(folder).as_posix():hashlib.sha256(p.read_bytes()).digest()
            for p in folder.rglob('*') if p.is_file()}

def mirror(tool):
    check_zip(dest,'5.2.0-rc.1')
    final=dest.with_suffix('.7z')
    with tempfile.TemporaryDirectory(dir=lab) as tmp:
        work=Path(tmp)
        src=work/'src'
        with zipfile.ZipFile(dest) as archive:
            archive.extractall(src)
        out=work/'pack.7z'
        subprocess.run([tool,'a','-t7z','-mx=9','-m0=lzma2:d=128m','-mmt=2','-ms=on',out,'.'],cwd=src,check=True)
        subprocess.run([tool,'x',out,'-o'+str(work/'check')],check=True)
        contents=manifest(src)
        if contents!=manifest(work/'check'):
            raise ValueError('Decompressed file mismatch')
        out.replace(final)
        print(len(contents),'files verified',dest.stat().st_size,final.stat().st_size)
    (lab/'SHA256SUMS.txt').write_text(''.join(hashlib.sha256(p.read_bytes()).hexdigest()+'  '+p.name+'\n' for p in (dest,final)),encoding='ascii')
if __name__=='__main__':
    mirror(str(Path(sys.argv[1]).resolve(strict=True)))
