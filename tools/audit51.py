"""Audit the exact packaged modules against pinned source and isolated results."""
import hashlib,json,sys,zipfile,re
from pathlib import Path
from reno_fuse86 import BASE,PROXY,n
def audit(package):
    results=n.ROOT/'build_tmp/v51'
    controls=json.loads((results/'controls.json').read_text())
    routes=json.loads((results/'route.json').read_text())
    rows=[]
    with zipfile.ZipFile(package) as z:
        prefix='CameraFilters/Native82/'
        catalog=json.loads(z.read(prefix+'catalog.json'))
        if catalog['commit']!=n.PIN or set(controls)!=set(catalog['games']) or set(routes)!=set(controls):
            raise ValueError('source or test inventory mismatch')
        for g,v in sorted(catalog['games'].items()):
            if hashlib.sha256(z.read(f'{prefix}{g}/{g}.addon64')).hexdigest()!=v['sha256']:
                raise ValueError(g)
            folder=n.UP/'src/games'/g
            src='\n'.join(p.read_text(encoding='utf-8-sig') for p in folder.glob('*.cpp'))
            if not src:raise ValueError(g+' missing source')
            code=re.sub(r'/\*.*?\*/|//[^\n]*','',src,flags=re.S)
            p=folder/(PROXY+'.ps_5_x.hlsl')
            proxy=p.read_text(encoding='utf-8-sig') if p.exists() else ''
            if v['fused']:fusion='四项融合'
            elif not list(folder.glob('*proxy*.hlsl')):fusion='无独立代理源码'
            elif re.search(r'on_init_pipeline_layout\s*=.*?return [^;]*==\s*reshade::api::device_api::d3d12\s*;',code,re.S):fusion='需 DX12 布局验证'
            elif not proxy:fusion='其他代理入口'
            else:fusion='需核对代理采样和参数布局'
            if controls[g]:param=str(controls[g])
            elif 'settings::Use(' not in code:param='未见设置注册'
            elif 'ENABLE_SHADER_TOGGLE' in code:param='条件开关，无可调返回'
            elif 'SettingValueType::BUTTON' in code and '.key' not in code:param='按钮，无数值键'
            else:param='需复核'
            r=routes[g]
            ok=not r['exit'] and all(r[k] for k in ('registered','exclusive','readback'))
            rows.append(f"| {g} | {v['probe']} | {param} | {fusion} | {'通过' if ok else '失败'} |")
    return '\n'.join(['# 5.1 原生模块检查','',f"上游 {n.PIN}。合成回读不能证明实机生效。参数列为测试进程返回的数量或源码线索。",'','| 模块 | 候选进程 | 参数 | 融合 | 隔离回读 |','|---|---|---|---|---|',*rows,''])
if __name__=='__main__':
    Path(sys.argv[2]).write_text(audit(sys.argv[1]),encoding='utf8')
