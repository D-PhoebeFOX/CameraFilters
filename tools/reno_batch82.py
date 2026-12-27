"""Offline, pinned build. Never execute unreviewed products."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import hashlib
import json
import os
import subprocess
import sys

import reno_native81 as n


def reusable(folder, game, record):
    dll = folder / game / (game + '.addon64')
    return (dll.is_file() and 'error' not in record
            and hashlib.sha256(dll.read_bytes()).hexdigest() == record.get('sha256'))


def batch():
    if subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=n.UP, text=True).strip() != n.PIN:
        raise ValueError('snapshot')
    os.environ['CFX_CATALOG82']='1'
    os.environ.pop('CFX_BRIDGE81', None)
    n.OUT = n.ROOT / 'build_tmp/b86/batch'
    n.OUT.mkdir(exist_ok=True, parents=True)
    games = sorted(p.parent.name for p in (n.UP / 'src/games').glob('*/addon.cpp'))

    def build(g):
        try:
            return n.compile_game(g)
        except Exception as e:
            return dict(error=str(e))

    dest = n.OUT.parent / 'batch.json'
    stamp = dest.with_suffix('.revision')
    revision = n.PIN + ':' + hashlib.sha256(Path(n.__file__).read_bytes() + Path('tools/native_controls82.hpp').read_bytes() + Path('src/native_controls.h').read_bytes()).hexdigest()
    result = {}
    if '--retry' in sys.argv and dest.exists() and stamp.exists() and stamp.read_text() == revision:
        prior = json.loads(dest.read_text())
        result = {g: prior[g] for g in games if reusable(n.OUT, g, prior.get(g, {}))}
    games.sort(key=lambda g:(g not in ("endfield","wutheringwaves","mhworld","windblown","rdr1","cp2077"),g))
    todo = [g for g in games if g not in result]
    print('reuse', len(result), 'build', len(todo), flush=True)
    if '--plan' in sys.argv:
        return
    dest.write_text(json.dumps(result, indent=2))
    stamp.write_text(revision)
    with ThreadPoolExecutor(2) as pool:
        for g, v in zip(todo, pool.map(build, todo)):
            result[g] = v
            temp = dest.with_suffix('.tmp')
            temp.write_text(json.dumps(result, indent=2))
            temp.replace(dest)
            print(len(result), g, v.get('error', 'OK'), flush=True)


if __name__ == '__main__':
    batch()
