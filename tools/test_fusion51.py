"""Run isolated synthetic native tests. Never ship fixture add-ons."""
import json, time, sys
from reno_fuse51 import candidates, BASE
import test_native86 as native
from test_pixels86 import test
from pathlib import Path
import hashlib

def verify(g, info):
    module=BASE/'fused'/g/(g+'.addon64')
    if 'sha256' not in info or hashlib.sha256(module.read_bytes()).hexdigest()!=info['sha256']:
        return {'error':'build or hash'}
    status={'sha256':info['sha256']}
    try:
        test(g)
        status['neutral']=True
    except Exception as exc:
        status['neutral']=False
        print('pixel comparison failed',g,exc,flush=True)
    try:
        native.compile_fixture(g)
        a=native.run(g,'reference')
        b=native.run(g,'integrated')
        status['four_filters']=a==b and 'four filters PASS' in a
    except Exception as exc:
        print('event test failed',g,exc,flush=True)
        status['four_filters']=False
    return status

if __name__=='__main__':
    result={}
    for game in candidates():
        for attempt in range(100 if '--wait' in sys.argv else 1):
            try:info=json.loads((BASE/'experimental51.json').read_text())[game];break
            except (KeyError,FileNotFoundError,json.JSONDecodeError):time.sleep(1)
        else:continue
        result[game]=verify(game,info)
        print('SUMMARY',game,result[game],flush=True)
        (BASE/'checks51.json').write_text(json.dumps(result,indent=2))
