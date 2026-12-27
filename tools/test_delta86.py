from reno_delta86 import *
from reno_package86 import ARCHIVE, BASE
import sys

def test(path):
    with tempfile.TemporaryDirectory(dir=BASE) as t:
        root=Path(t)
        plugins=root/'plugins'
        prior=root/'prior.zip'
        patch=root/'delta.zip'
        target='tempopo/tempopo.addon64'
        fake=b'prior synthetic version'
        with zipfile.ZipFile(path) as src,zipfile.ZipFile(prior,'w') as dst:
            original=src.read(PREFIX+target)
            for name in src.namelist():
                data=src.read(name)
                if name==PREFIX+'catalog.ini':
                    data=data.replace(sha(original).encode(),sha(fake).encode())
                if name==PREFIX+target:data=fake
                dst.writestr(name,data)
        with zipfile.ZipFile(prior) as z:z.extractall(plugins)
        live=plugins/PREFIX
        cfg=live/'tempopo/ReShade.ini'
        cfg.write_bytes(b'[preset]\nexposure=0.75')
        flag=cfg.parent/'disable.flag'
        flag.touch()
        link=cfg.parent/'ReShade.asi'
        os.link(live/RUNTIME,link)
        h=delta(prior,path,patch)
        with zipfile.ZipFile(patch) as z:
            assert [k for k in z.namelist() if k.endswith('.addon64')]==[target]
        def expect_error(reason,fn):
            try:fn()
            except (ValueError,OSError) as e:
                assert reason in str(e),e
            else:raise AssertionError(reason)
        expect_error('untrusted',lambda:apply(plugins,patch,'0'*64))
        expect_error('rollback test',lambda:apply(plugins,patch,h,True))
        assert (live/target).read_bytes()==fake and link.samefile(live/RUNTIME)
        apply(plugins,patch,h)
        assert (live/target).read_bytes()==original and not link.exists()
        assert cfg.read_bytes()==b'[preset]\nexposure=0.75' and flag.exists()
        expect_error('base catalog',lambda:apply(plugins,patch,h))
        print('PASS: single module delta, bad digest, simulated rollback, settings, disabled flag, replay rejection',patch.stat().st_size)
if __name__=='__main__':
    test(ARCHIVE.with_suffix('.pending') if '--preview' in sys.argv else ARCHIVE)
