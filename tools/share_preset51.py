"""Share one standard CameraFilters preset at a time. Close games before importing."""
import argparse
import math
import os
from pathlib import Path
import shutil
import tempfile
import time

LIMITS = dict(Exposure=(-3,3), Temperature=(-1,1), Tint=(-1,1), Brightness=(-1,1),
              Contrast=(0,2), Saturation=(0,2), Gamma=(.5,2), Sharpen=(0,5),
              Vignette=(0,1), Grain=(0,.5), Highlights=(-1,1), Shadows=(-1,1),
              MidtoneContrast=(.5,1.5), HueShift=(-1,1))


def presets(data):
    if len(data)>1024*1024:
        raise ValueError("Oversized preset data")
    rows=[]
    for line in data.decode("utf-8-sig").splitlines():
        line=line.strip()
        if not line or line.startswith((';','#')):
            continue
        if line.lower()=='[preset]':
            rows.append({})
            continue
        key,sep,value=line.partition('=')
        key,value=key.strip(),value.strip()
        if not rows or not sep or key in rows[-1]:
            raise ValueError("Invalid or duplicate setting")
        if key=='Name':
            if not value or len(value.encode())>95 or not value.isprintable():
                raise ValueError("Invalid name")
        else:
            if key not in LIMITS:
                raise ValueError("Unknown setting")
            lo,hi=LIMITS[key]
            value=float(value)
            if not math.isfinite(value) or not lo<=value<=hi:
                raise ValueError("Invalid value: "+key)
        rows[-1][key]=value
    if any('Name' not in r or len(r)<2 for r in rows):
        raise ValueError("Incomplete preset")
    return rows


def encode(row):
    return ('[Preset]\n'+''.join(f'{k}={v}\n' for k,v in row.items())).encode()


def share(store, action, file, name=None):
    original=store.read_bytes() if store.exists() else b''
    rows=presets(original)
    if action=='export':
        matches=[r for r in rows if r['Name'].casefold()==(name or '').casefold()]
        if len(matches)!=1:
            raise ValueError("Specify a unique preset using --name")
        with file.open('xb') as out:
            out.write(encode(matches[0]))
        return
    if file.stat().st_size>65536:
        raise ValueError("File too large")
    row,=presets(file.read_bytes())
    if name:
        row['Name']=name
    if not row['Name'].isprintable() or row['Name']!=row['Name'].strip():
        raise ValueError("Invalid name")
    payload=original+b'\n'+encode(row)
    presets(payload)
    if any(r['Name'].casefold()==row['Name'].casefold() for r in rows):
        raise ValueError("Name already in use. Choose --name")
    store.parent.mkdir(parents=True,exist_ok=True)
    if store.exists():
        shutil.copy2(store,store.with_suffix(f'.{time.time_ns()}.bak'))
    with tempfile.NamedTemporaryFile(dir=store.parent,delete=False) as tmp:
        tmp.write(payload)
    try:
        if (store.read_bytes() if store.exists() else b'')!=original:
            raise ValueError("Library changed. Retry with game closed.")
        os.replace(tmp.name,store)
    finally:
        Path(tmp.name).unlink(missing_ok=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action',choices=['import','export'])
    parser.add_argument('file',type=Path)
    parser.add_argument('--name')
    a=parser.parse_args()
    try:
        share(Path(os.environ['LOCALAPPDATA'])/'CameraFilters/presets.ini',a.action,a.file,a.name)
    except (ValueError,OSError) as exc:
        parser.error(str(exc))
