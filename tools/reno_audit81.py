"""Conservative lexical inventory, not proof that a callback is active."""
from pathlib import Path
from functools import cache
import collections,json,re,subprocess
from reno_bridge81 import ROOT,UP,PIN

@cache
def source(path):
    s=path.read_text(encoding='utf-8-sig',errors='replace')
    return re.sub(r'("(?:\\.|[^"\\])*")|//[^\n]*|/\*.*?\*/',lambda m:m[1] or ' ',s,flags=re.S)

def inspect(p):
    seen=set()
    unresolved=set()
    def visit(f):
        if f in seen:return
        seen.add(f)
        for name in re.findall(r'^\s*#\s*include\s*"([^"]+)"',source(f),re.M):
            sub=(f.parent/name).resolve()
            if sub.suffix.lower() in ('.hlsl','.hlsli','.fx'):continue
            if sub.is_relative_to(UP/'src') and sub.is_file():visit(sub)
            elif name not in ('dxgiformat.h','embed/shaders.h') and not (sub.is_relative_to(UP/'external') and sub.is_file()):unresolved.add(name)
    visit(p)
    def features(txt):
        return dict(events=sorted(set(re.findall(r'addon_event::(\w+)',txt))),
                    modules=sorted(set(re.findall(r'renodx::([\w:]+)::Use\s*\(',txt))),
                    direct_register='reshade::register_event' in txt,imgui='ImGui::' in txt)
    return dict(entry=features(source(p)),closure=features('\n'.join(source(f) for f in sorted(seen))),
                headers=sorted(f.relative_to(UP).as_posix() for f in seen-{p}),unresolved=sorted(unresolved))

if __name__=='__main__':
    if subprocess.check_output(['git','rev-parse','HEAD'],cwd=UP,text=True).strip()!=PIN:raise ValueError('snapshot mismatch')
    rows={p.parent.name:inspect(p) for p in sorted((UP/'src/games').glob('*/addon.cpp'))}
    if len(rows)!=246:raise ValueError('incomplete checkout')
    result=dict(commit=PIN,profiles=rows)
    for k in ('entry','closure'):
        events=collections.Counter(event for r in rows.values() for event in r[k]['events'])
        counts=collections.Counter(m for r in rows.values() for m in r[k]['modules'])
        result[k]=dict(events=events,modules=counts)
        print(k,len(events),events.most_common(5),counts.most_common(3))
    print('missing',sum(bool(r['unresolved']) for r in rows.values()))
    for name in ('dmc5','unchartedlotc','seaofthieves','endfield'):
        r=rows[name]
        print(name,len(r['headers']),len(r['entry']['events']),len(r['closure']['events']),r['unresolved'][:3])
    dest=ROOT/'build_tmp/b81'
    dest.mkdir(exist_ok=True)
    (dest/'audit.json').write_text(json.dumps(result,indent=2))
