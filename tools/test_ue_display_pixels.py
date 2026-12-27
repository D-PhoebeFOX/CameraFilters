import os,subprocess,shutil,tempfile,json,re
from pathlib import Path
base=Path(__file__).resolve().parents[1]
os.chdir(base)
for name,game,exe in [('silverpalace','SilverPalace/Client','SilverPalaceClient-Win64-Shipping.exe'),('ue_waves','Wuthering Waves/Client','Client-Win64-Shipping.exe'),('ue_nte','WindowsNoEditor/HT','HTGame.exe')]:
 with tempfile.TemporaryDirectory(dir='build_tmp') as temp:
  root=Path(temp).resolve()
  binary=root/game/'Binaries/Win64'
  binary.mkdir(parents=True)
  (root/game/'Content/Paks').mkdir(parents=True)
  if os.environ.get('CFX_DATABASE_TEST'):
   from reno_database import build
   build(binary/'CameraFilters/GameHDR.cfpak')
   d=binary/'CameraFilters/Settings'/name
   d.mkdir(parents=True)
  else:
   d=root/'Profiles'/name
   shutil.copytree(base/'profiles/Profiles'/name,d)
  shutil.copyfile(base/'build_tmp/testrun/test_d3d12_pixels.exe',binary/exe)
  shutil.copyfile(base/'CameraFilters.asi',binary/'CameraFilters.asi')
  samples=[]
  for exposure,contrast in [(1,1),(.5,1),(1,1.5),(1,1)]:
   (d/'settings.json').write_text(json.dumps({'values':{'colorGradeExposure':exposure,'colorGradeContrast':contrast}}))
   r=subprocess.run([binary/exe,'hdr-sdr-reno'],cwd=binary,env=dict(os.environ,CFX_PROFILE_ROOT=str(root/'Profiles')),capture_output=True,timeout=30)
   # The generic pixel harness returns 44 on purpose when the tuned output
   # differs from its fixed neutral reference. Check the actual PQ response.
   if r.returncode not in (0,44): raise RuntimeError(r.stdout)
   m=re.search(rb'PQ centre = \(([0-9.]+),',r.stdout)
   if not m: raise ValueError(r.stdout)
   samples.append(float(m.group(1)))
   if name=="silverpalace": break
  log=(binary/('CameraFilters.'+exe+'.log')).read_text(errors='ignore')
  # Silver Palace grades via the LUT builder. This fullscreen host does
  # not issue its game draws, so only assert activation and neutral output.
  if name=="silverpalace":
   if not all(x in log for x in ("profile=silverpalace","usable_shaders=95/95","proxy=1 replay=1 upgrade=1")) or not .50<samples[0]<.52:
    raise RuntimeError((name,samples))
   print(name,samples,"proxy initialization PASS")
   continue
  if 'profile='+name not in log or 'proxy=0' not in log: raise RuntimeError((name,samples,[line for line in log.splitlines() if 'profile=' in line or 'proxy=' in line][-3:]))
  probes=[line for line in log.splitlines() if "UE library probe" in line]
  if name=="ue_waves":
   if not probes or not all("loader=1" in line for line in probes): raise RuntimeError(probes)
  elif probes: raise RuntimeError("Unexpected library probe")
  a,b,c,d=samples
  if not (.42<a<.44 and b<a-.01 and abs(c-a)>.005 and abs(a-d)<.002): raise ValueError(samples)
  print(name, samples, "PASS")
