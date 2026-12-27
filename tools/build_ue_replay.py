"""Compile a profile-selected 16/32/64-cube UE LUT with root/wcs constant arrays."""
from pathlib import Path
import argparse,json,re,subprocess,tempfile
base=Path(__file__).absolute().parents[1]
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('reno',type=Path)
parser.add_argument('dxc')
parser.add_argument('--profile',type=Path,default=base/'profiles/Profiles/silverpalace')
parser.add_argument('--source',type=Path)
parser.add_argument('--variant', help='Build a second enabled PS with the primary capture layout')
parser.add_argument('--out',type=Path)
args=parser.parse_args()
ue=args.reno.absolute()/'src/games/unrealengine'
profile=json.loads((args.profile/'profile.json').read_text(encoding='utf-8-sig'))
cap=profile['capabilities']
crc=args.variant or cap.get('replay_crc32','')
if not cap.get('gpu_lut_replay') or not re.fullmatch('[0-9a-fA-F]{8}',crc) or int(crc,16)==0:
    parser.error('Expected enabled replay and eight hexadecimal CRC digits')
if not any(r.get('enabled',True) and r.get('stage')=='ps' and r.get('status')=='converted'
           and r.get('hash','').lower()=='crc32:'+crc.lower() and r.get('ue_version')
           and (cap['ue_version']+'.').startswith(r['ue_version']+'.') for r in profile['shaders']):
    parser.error('Missing enabled PS rule with compatible UE version')
edge=cap.get('replay_size',32)
if type(edge) is not int or edge not in (16,32,64):
    parser.error('Expected replay_size of 16, 32 or 64')
suffix='' if edge==32 else f'_{edge}'
out=args.out or args.profile/'shaders'
source=(args.source or base/'tools/ue_extended_local'/f'lutbuilder_0x{crc}.ps_6_6.hlsl').read_text(encoding='utf8')
# DXC decompilers may spell constant buffer fields as explicit packoffsets.
# Normalize only the two known UE registers and static scalar/vector accesses.
if 'packoffset' in source:
    blocks=re.findall(r'cbuffer\s+\w+\s*:\s*register\(b(\d+)\)\s*\{([^}]+)\}',source)
    if [b for b,_ in blocks]!=['0','1'] or '  float4 SV_Target;' not in source:
        parser.error('Unsupported packed buffer signature')
    body=source[source.index('  float4 SV_Target;'):]
    header=''
    for (reg,fields),array in zip(blocks,('root','wcs')):
        size=0
        for field in fields.split(';'):
            if not field.strip(): continue
            m=re.fullmatch(r'\s*(float4|float|int|uint)\s+(\w+)(?:\[(\d+)\])?\s*:\s*packoffset\(c(\d+)\.([xyzw])\)\s*',field)
            if not m: parser.error('Unsupported packed field '+field)
            kind,name,length,index,channel=m.groups()
            offset=int(index)
            size=max(size,offset+int(length or 1))
            if kind=='float4' and channel=='x' and length:
                for i in range(int(length)):
                    body=re.sub(r'\b'+name+r'\['+str(i)+r'\]',f'{array}[{offset+i}]',body)
            elif kind!='float4' and not length:
                value=f'{array}[{offset}].{channel}'
                if kind!='float': value=f'as{kind}({value})'
                body=re.sub(r'\b'+name+r'\b',value,body)
            if re.search(r'\b'+name+r'\b',body): parser.error('Unresolved field '+name)
        header+=f'cbuffer C{reg} : register(b{reg}) {{ float4 {array}[{size}]; }};\n'
    source=header+source[source.index('float4 main('):source.index('  float4 SV_Target;')]+body
marker='  float4 SV_Target;' if '  float4 SV_Target;' in source else '  float out0'
counts={k:int(n) for k,n in re.findall(r'float4\s+(root|wcs)\[(\d+)\]',source)}
if set(counts)!={'root','wcs'} or min(counts.values())<1 or sum(counts.values())>edge*edge:
    parser.error('Unsupported capture layout')
nr,nw=counts['root'],counts['wcs']
for key,limit in counts.items():
    for index in re.findall(r'\b'+key+r'\s*\[([^]]+)\]', source[source.index(marker):]):
        if not index.isdecimal() or int(index)>=limit:
            parser.error(f'Unsupported {key} index {index}')
capture=source[source.index('cbuffer'):source.index(marker)].replace('float4 main','uint4 main')+f"""
  uint2 xy = uint2(SV_Position.xy);
  uint i = xy.y * {edge} + xy.x;
  if (SV_RenderTargetArrayIndex == 0 && i < {nr}) return asuint(root[min(i,{nr-1}u)]);
  if (SV_RenderTargetArrayIndex == 0 && i < {nr+nw}) return asuint(wcs[min(i-{nr},{nw-1}u)]);
  return uint4(asuint(TEXCOORD),0,0);
}}
"""
compute="""
#include "common.hlsl"
Texture3D<uint4> captured : register(t0);
RWTexture3D<float4> result : register(u0);
float4 loadValue(uint i) { return asfloat(captured.Load(int4(i%32,i/32,0,0))); }
float4 build(float2 TEXCOORD, uint SV_RenderTargetArrayIndex) {
"""+source[source.index(marker):]+"""
[RootSignature("RootConstants(num32BitConstants=24,b13,space=50), DescriptorTable(SRV(t0), UAV(u0))")]
[numthreads(4,4,4)]
void main(uint3 id : SV_DispatchThreadID) {
    float2 uv = asfloat(captured.Load(int4(id.xy,1,0)).xy);
    float4 v = build(uv, id.z);
    result[id] = all(isfinite(v)) ? clamp(v,-65504.f,65504.f) : float4(0,0,0,1);
}
"""
compute=compute.replace('i%32,i/32',f'i%{edge},i/{edge}')
compute=re.sub(r'(root|wcs)\[(\d+)\]',lambda m:f'loadValue({int(m[2])+(nr if m[1]=="wcs" else 0)})',compute)
with tempfile.TemporaryDirectory() as tmp:
 for kind,code in [('ps',capture),('cs',compute)]:
  f=Path(tmp)/'replay.hlsl'
  f.write_text(code)
  r=subprocess.run([args.dxc,'-T',kind+'_6_6','-E','main','-HV','2018','-O3','-enable-16bit-types','-I',str(ue),'-Fo',str(Path(tmp)/f'replay_{crc}{suffix}_{kind}.cso'),str(f)],capture_output=True);print((r.stdout+r.stderr).decode(errors="replace")[:1200]);r.check_returncode()

 if args.variant:
  primary=cap['replay_crc32']
  if not re.fullmatch('[0-9a-fA-F]{8}',primary): parser.error('Invalid primary CRC')
  capture_name=f'replay_{crc}{suffix}_ps.cso'
  if (Path(tmp)/capture_name).read_bytes()!=(out/f'replay_{primary}{suffix}_ps.cso').read_bytes():
   parser.error('Capture layout differs from primary')
 out.mkdir(parents=True,exist_ok=True)
 for stage in ('ps','cs'):
  name=f'replay_{crc}{suffix}_{stage}.cso'
  (out/name).write_bytes((Path(tmp)/name).read_bytes())
