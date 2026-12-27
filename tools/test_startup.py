import subprocess,tempfile,shutil,re
from pathlib import Path
root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(dir=root/"build_tmp") as tmp:
    d=Path(tmp)
    shutil.copy(root/"CameraFilters.asi",d)
    (d/"host.cpp").write_text(r"""
#include <windows.h>
using Init=void(*)();
Init init;
DWORD WINAPI run(void*){init();return 0;}
int main(){
    auto dll=LoadLibraryW(L"CameraFilters.asi");
    if(!dll)return 1;
    init=(Init)GetProcAddress(dll,"InitializeASI");
    if(!init)return 2;
    HANDLE threads[12];
    for(auto& t:threads)t=CreateThread(nullptr,0,run,nullptr,0,nullptr);
    if(WaitForMultipleObjects(12,threads,TRUE,15000)!=WAIT_OBJECT_0)return 3;
    Sleep(500);
}
""")
    subprocess.run(["g++","host.cpp","-static","-o","host.exe"],cwd=d,check=True)
    def launch(name):
        if not (d/name).exists():shutil.copy(d/"host.exe",d/name)
        return subprocess.Popen([d/name],cwd=d)
    for name in ("NR_PRESENT_PROBE.exe","CrashReportClient.exe","ShaderCompileWorker.exe","UnrealCEFSubProcess.exe"):
        assert launch(name).wait(timeout=20)==0
    assert not list(d.glob("*.log"))
    print("auxiliary PASS")
    def check(p):
        assert p.wait(timeout=20)==0
        logs=[x for x in d.glob("*.log") if f"PID={p.pid}]" in x.read_text(errors="replace")]
        assert len(logs)==1,logs
        body=logs[0].read_bytes()
        assert body.count(b"startup hooks-begin")==body.count(b"startup hooks-end")==1,body[-500:]
        return body
    a,b=launch("host.exe"),launch("other.exe")
    saved=check(a)
    check(b)
    check(launch("host.exe"))
    assert (d/"CameraFilters.host.exe.previous.log").read_bytes()==saved
    a,b=launch("host.exe"),launch("host.exe")
    check(a)
    check(b)
    print("concurrency, isolation and recovery PASS")
