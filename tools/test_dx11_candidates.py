"""Validate all generated PS programs on a software D3D11 device."""
import ctypes as c
import json, sys
from pathlib import Path


def method(obj, index, result, *args):
    vt=c.cast(obj,c.POINTER(c.POINTER(c.c_void_p))).contents
    return c.WINFUNCTYPE(result,c.c_void_p,*args)(vt[index])


def verify(root):
    ptr=c.c_void_p
    device=ptr()
    hr=c.windll.d3d11.D3D11CreateDevice(None,5,None,0,None,0,7,c.byref(device),None,None)
    if hr<0:
        raise OSError(hr)
    create=method(device,15,c.c_long,ptr,c.c_size_t,ptr,c.POINTER(ptr))
    rows=json.loads((root/"audit.json").read_bytes())
    failures=[]
    count=0
    try:
        for r in rows:
            if not r["ok"]:
                continue
            path=(root/r["game"]/(r["id"]+".cso")).resolve()
            if root.resolve() not in path.parents:
                raise ValueError("Invalid path")
            code=path.read_bytes()
            shader=ptr()
            hr=create(device,code,len(code),None,c.byref(shader))
            if hr<0 or not shader:
                failures.append((path.name,hr))
            else:
                method(shader,2,c.c_ulong)(shader)
            count+=1
    finally:
        method(device,2,c.c_ulong)(device)
    print("WARP created",count-len(failures),"of",count)
    if failures or not count:
        raise RuntimeError(failures[:10])


if __name__=="__main__":
    verify(Path(sys.argv[1]))
