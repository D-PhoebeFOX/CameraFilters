"""Record separate build, host and readback evidence. Never infer real-game support."""
from reno_package86 import BASE, ROOT, n, ARCHIVE, DLL, digest, read_games
import json, zipfile, re, collections
from pathlib import Path

def read(name):
    return json.loads((BASE/name).read_text())

def require(ok,why):
    if not ok:raise ValueError(why)

def main():
    records=read('batch.json')
    if (BASE/'retry/retry.json').exists():
        for g,r in read('retry/retry.json').items():
            if records[g].get('error')=='0x23614FA0':
                require(digest(BASE/'retry'/g/(g+'.addon64'))==r['sha256'],g)
                records[g]=dict(r,compat=True)
    games=read_games()
    control=read('controls.json')
    route=read('route.json')
    require(set(route)==set(games)==set(control),'host list')
    require(all(v==dict(exit=0,registered=True,exclusive=True,readback=True) for v in route.values()),'route')
    with zipfile.ZipFile(ARCHIVE) as z:
        prefix='CameraFilters/Native82/'
        require(z.testzip() is None,'archive')
        require(z.read('CameraFilters.asi')==(ROOT/'CameraFilters.asi').read_bytes(),'ASI')
        require(z.read(prefix+'runtime/ReShade-Addons.dll')==DLL.read_bytes(),'production runtime')
        require(not any(k.endswith(('enable.flag','probe.addon64')) for k in z.namelist()),'unexpected member')
        require(len([x for x in z.namelist() if x.endswith('.addon64')])==len(route),'module count')
        for g in route:
            f=g+'.addon64'
            path=BASE/('fused' if g in ('endfield','tempopo') else 'batch')/g/f
            require(z.read(prefix+g+'/'+f)==path.read_bytes(),g)
    require((BASE/'finalcompare.log').read_text(errors='replace').count('reference vs integrated PASS')==2,'compare')
    require((BASE/'finalpixels.log').read_text().count('WARP proxy PASS')==2,'pixels')
    require('PASS:' in (BASE/'delta.log').read_text(),'rollback')
    require(len(records)==len(list((n.UP/'src/games').glob('*/addon.cpp'))),'incomplete batch')
    counts=collections.Counter()
    for g,r in records.items():
        directory=BASE/'batch'/g
        if 'error' not in r:
            if not r.get('compat'):require(digest(directory/(g+'.addon64'))==r['sha256'],g)
            status='编译成功'
        elif r['error']=='compiler':
            s=(directory/'build.log').read_bytes().decode('latin1')
            found=re.search(r'[a-zA-Z0-9_]+\.h(?=.{1,12}No such file)',s)
            status='缺少 '+found[0] if found else '编译或链接失败'
        elif r['error']=='ambiguous shader set':
            status='需要 Slang 编译链' if any((n.UP/'src/games'/g).rglob('*.slang')) else '无唯一可用 HLSL 集合'
        else:status='着色器编译失败'
        r.update(status=status,host=g in games,controls=control.get(g),game_verified=False)
        counts[status]+=1
    data={'revision':n.PIN,'sha256':digest(ARCHIVE),'counts':counts,'games':records}
    rows=['# 原生模块构建与离屏测试','',n.PIN,'',digest(ARCHIVE),'',str(dict(counts)),'',
          '宿主列表示测试版软件渲染运行时注册与参考回读。参数列是当时可见的数值项数量。没有新增实机验收。','','|项目|构建|宿主|参数|','|---|---|---|---|']
    for g,r in sorted(records.items()):
        rows.append(f"|{g}|{r['status']}|{'通过' if r['host'] else ''}|{r['controls'] if r['controls'] is not None else ''}|")
    (BASE/'report.md').write_text('\n'.join(rows),encoding='utf8')
    (BASE/'report.json').write_text(json.dumps(data,ensure_ascii=False,indent=2),encoding='utf8')
    with zipfile.ZipFile(ROOT/'dist/CameraFilters-beta.86-evidence.zip','w',zipfile.ZIP_DEFLATED) as z:
        z.write(ROOT/'docs/BETA86_REPORT.zh.md','BETA86_REPORT.zh.md')
        for file in ('report.md','report.json','route.json','controls.json','finalpixels.log','delta.log','admit.log','grades.log','upstream.txt'):
            z.write(BASE/file,file)
        text=(BASE/'finalcompare.log').read_text(errors='replace')
        z.writestr('comparison.txt','\n'.join(x for x in text.splitlines() if x.startswith(('tempopo ','endfield ','CF86_','Synthetic native'))))
    print(len(records),dict(counts),len(route),sum(bool(v) for v in control.values()),digest(ARCHIVE))
if __name__=='__main__':main()
