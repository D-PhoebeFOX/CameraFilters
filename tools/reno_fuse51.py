"""Build additional proxy candidates without promoting unverified modules."""
import json
from reno_fuse86 import build, BASE, PROXY, proxy_file, n, GAMES
from reno_release50 import read_games
def candidates():
    for g in read_games():
        src=n.UP/'src/games'/g
        try:p=proxy_file(src)
        except ValueError:continue
        if g in GAMES or not p.exists() or not (src/'shared.h').exists():continue
        if 'return renodx::draw::SwapChainPass(t0.Sample(s0, uv));' not in p.read_text(encoding='utf8'):continue
        if 'struct ShaderInjectData {' not in (src/'shared.h').read_text(encoding='utf8'):continue
        yield g
if __name__=='__main__':
    result={}
    for game in candidates():
        try:result[game]={'sha256':build(game)}
        except Exception as e:result[game]={'error':type(e).__name__}
        print(game,result[game],flush=True)
        (BASE/'experimental51.json').write_text(json.dumps(result,indent=2))
