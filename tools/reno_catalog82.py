"""Build reviewed catalogue independently of bulk candidates."""
import os, json, subprocess, re
import reno_native81 as n
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
def games():
    return dict(line.split('=') for line in (n.ROOT/'tools/native82.ini').read_text().splitlines() if '.exe=' in line)
def main():
    assert subprocess.check_output(['git','rev-parse','HEAD'],cwd=n.UP,text=True).strip()==n.PIN
    n.OUT=n.ROOT/'build_tmp/b82/modules'
    os.environ['CFX_CATALOG82']='1'
    def build(g):
        try:return n.compile_game(g)
        except Exception as e:return dict(error=str(e))
    ids=sorted(set(games().values()),key=lambda g:g!='endfield')
    with ThreadPoolExecutor(3) as pool:
        results={}
        for g,r in zip(ids,pool.map(build,ids)):
            results[g]=r
            print(g,r.get('error','OK'),flush=True)
    (n.OUT.parent/'modules.json').write_text(json.dumps(results,indent=2))
if __name__=='__main__':main()
