"""Summarize offline builds and sanitized, group-level game observations separately."""
from reno_native81 import ROOT,UP,PIN
from reno_package82 import ARCHIVE,mapping
from pathlib import Path
import hashlib,json,re,zipfile
work=ROOT/'build_tmp/b82'
def read(key):
    return json.loads((work/(key+'.json')).read_text())
def observe(game,folder):
    text=(work/folder/game/'ReShade.log').read_text(errors='replace')
    hits=set(re.findall(r'BuildReplacementPipeline\(Replacing (0x[0-9a-fA-F]+)',text))
    src=UP/'src/games'/game
    files=[f.relative_to(src).as_posix() for f in src.rglob('*.hlsl') if any(h.lower() in f.name.lower() for h in hits)]
    return dict(hdr10='colorspace: hdr10_st2084' in text,draws=sorted(set(re.findall(r'CF82 (\w+) draw',text))),pipelines=sorted(files))
def main():
    route,controls,batch=map(read,['route','controls','batch'])
    if set(route)!=set(mapping()) or not all(r==dict(exit=0,registered=True,exclusive=True,readback=True) for r in route.values()):raise ValueError('route')
    if any(not controls.get(g) for g in ('endfield','wutheringwaves')):
        raise ValueError('missing bridged controls')
    if 'PASS: 90   FAIL: 0' not in (work/'repeat.log').read_text(errors='replace'):
        raise ValueError('regression')
    with zipfile.ZipFile(ARCHIVE) as z:
        assert z.read('CameraFilters.asi')==(ROOT/'CameraFilters.asi').read_bytes()
        assert not any(f.endswith('enable.flag') for f in z.namelist())
        assert z.testzip() is None
        catalogue=json.loads(z.read('CameraFilters/Native82/catalog.json'))
        for g in route:
            assert hashlib.sha256(z.read(f'CameraFilters/Native82/{g}/{g}.addon64')).hexdigest()==catalogue['games'][g]['sha256']
    observations={'endfield':observe('endfield','real82'),'wutheringwaves':observe('wutheringwaves','wreal82')}
    report=ROOT/'dist/CameraFilters-beta.82-evidence.zip'
    digest=hashlib.sha256(ARCHIVE.read_bytes()).hexdigest()
    rows=['# beta.82 实验数据','',PIN,'',f'包 SHA-256 {digest}', '', '实机观察使用最后一次菜单文案调整前的 ASI。两款游戏的原生组合均未通过验收。', '']
    for g,obs in observations.items():
        rows.extend([g+' / '+str(obs),''])
    rows.extend(['以下为本地编译和测试宿主结果。数字是测试时可调项数，空白表示没有通用参数接口或未测试。未对照游戏实机的项目不得认定为支持。','','|入口|构建|DX11 宿主|可调项|','|---|---|---|---|'])
    for g,r in sorted(batch.items()):
        issue=r.get('error','成功')
        if issue=='ambiguous shader set':issue='无可识别程序或命名重复'
        elif issue=='compiler':issue='C++ 编译或链接失败'
        elif issue.startswith('0x'):issue='着色器失败 '+issue
        rows.append(f"|{g}|{issue}|{'通过' if g in route else ''}|{controls[g] if controls.get(g) is not None else ''}|")
    with zipfile.ZipFile(report,'w',zipfile.ZIP_DEFLATED) as z:
        z.writestr('report.md','\n'.join(rows))
        z.writestr('observations.json',json.dumps(observations,indent=2))
        for name in ['repeat.log','route.json','controls.json','batch.json','modules.json','finaltests.log','finalgrades.log','finalowner.log','finalpackage.log']:
            z.write(work/name,name)
    print(digest,len(batch),sum('error' not in r for r in batch.values()),len(route),sum(bool(v) for v in controls.values()),observations)
if __name__=='__main__':main()
