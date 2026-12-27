"""Offline, opt-in sharing of allowlisted feedback-v1 values only."""
import configparser,re,zipfile,sys
from pathlib import Path

NUMERIC=set("""runtime_capture window_hdr peak_nits fg_detected gpu_ms width height vram_bytes
recent_sample_mask indexed_crc backend_state reason win32 game_hdr pso ps matched format_reject
replaced redirected fallbacks upgraded target_format settings_only protected elapsed_ms dx11_calls
dx12_calls created_ps_dropped native_stream_bytes vendor driver_raw output_format output_space
presents unknown dropped rows""".split())

def sanitize(report):
    config=configparser.ConfigParser(interpolation=None)
    config.optionxform=str
    config.read(Path(__file__).with_name('native50.ini'),encoding='ascii')
    games={k.lower():(k,v) for k,v in config['Games'].items()}
    lines=report.splitlines()
    if not lines or not re.fullmatch(r'CameraFilters [0-9.]{3,20}(?:-dev)? feedback-v1',lines[0]):
        raise ValueError('Expected CameraFilters feedback-v1')
    exe=[line[4:] for line in lines if line.startswith('exe=')]
    if len(exe)!=1 or exe[0].lower() not in games:raise ValueError('Unknown or ambiguous game')
    name,game=games[exe[0].lower()]
    out=[lines[0],'exe='+name]
    for line in lines[1:]:
        if re.fullmatch(r'exe_version=[0-9.]{1,64}|created_ps [A-F0-9]{8} [0-9]{1,20}|[a-fA-F0-9]{1,8} (draw|indexed|dispatch) [A-F0-9]{8} ([0-9]{1,10} ){3}[0-9]{1,20}',line):
            out.append(line)
            continue
        parts=[]
        if line.startswith(('begin ','end ')):parts.append(line.split(' ')[0])
        if line.startswith('native_candidate='):
            value=line.split(' ')[0].split('=',1)[1]
            if value not in ('none',game):raise ValueError('Game mismatch')
            parts.append('native_candidate='+value)
        for field in line.split():
            key,sep,value=field.partition('=')
            if sep and key in NUMERIC and re.fullmatch(r'-?[0-9]{1,20}(?:\.[0-9]{1,12})?',value):
                parts.append(field)
        if parts:out.append(' '.join(parts))
    return '\n'.join(out)+'\n'

def share(source,dest):
    if source.stat().st_size>4194304:raise ValueError('Input too large')
    clean=sanitize(source.read_text(encoding='utf-8-sig'))
    with zipfile.ZipFile(dest,'x') as z:
        z.writestr(zipfile.ZipInfo('feedback.txt'),clean.encode(),compress_type=zipfile.ZIP_DEFLATED)

if __name__=='__main__':
    share(Path(sys.argv[1]),Path(sys.argv[2]))
