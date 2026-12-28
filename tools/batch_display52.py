"""Synthetic probes only. Never promote an entry based on these results alone."""
import json, sys, zipfile, subprocess
from test_display52 import lab, package, run

def main():
    with zipfile.ZipFile(package) as z:
        games=json.loads(z.read('CameraFilters/Native82/catalog.json'))['games']
    report={}
    for name in sys.argv[1:]:
        game=games[name]
        exe=game['probe']
        if game['fused'] or not exe.lower().endswith('.exe') or any(c in exe for c in '/\\:'):
            raise ValueError(name)
        report[name]={'sha256':game['sha256'],'probe':exe}
        for api in ('dx11','dx12'):
            try:
                passed=run(name,exe,bridge='approved',dx12=api=='dx12')
                result='pass' if passed else 'failed'
            except (RuntimeError,subprocess.TimeoutExpired,OSError) as exc:
                result=type(exc).__name__
            report[name][api]=result
            print(name,api,result,flush=True)
            (lab/'batch52.json').write_text(json.dumps(report,indent=2))
if __name__=='__main__':
    main()
