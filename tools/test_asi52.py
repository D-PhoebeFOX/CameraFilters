from test_display52 import root, package, run
import sys, json, zipfile

with zipfile.ZipFile(package) as z:
    catalog=json.loads(z.read('CameraFilters/Native82/catalog.json'))['games']
candidates=json.loads((root/'tools/display52_candidates.json').read_text())
cases=[(g,catalog[g]['probe'],'approved') for g in candidates]
cases+=[('endfield','Endfield.exe','fused'),('tempopo','Tempopo.exe','fused'),('dmc5','DevilMayCry5.exe','mismatch')]
if "--package" in sys.argv:
    cases=[(g,e,"package-on" if b=="approved" else "package-off") for g,e,b in cases if b!="mismatch"]
if not all([run(g,e,bridge=b) for g,e,b in cases]):raise SystemExit(1)
if "--dx12" in sys.argv:
    if "--package" in sys.argv:
        raise SystemExit("DX12 readback needs the instrumented build")
    approved=json.loads((root/'tools/display52_dx12.json').read_text())
    hosts={g:e for g,e,b in cases if b=='approved'}
    if not all(run(g,hosts[g],bridge='approved',dx12=True) for g in approved):
        raise SystemExit(1)
