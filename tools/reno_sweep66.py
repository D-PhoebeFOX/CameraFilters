"""One command for a clean, repeatable offline sweep of a RenoDX checkout."""
from pathlib import Path
import shutil, sys
from reno_sync import sync, git
from reno_dx12_49 import build as audit
from reno_catalog66 import build, read


def run(source,dxc,work,baseline,dest):
    if work.exists() or dest.exists() or not baseline.is_file():
        raise ValueError("Use a new work directory and archive, and an existing audit baseline")
    sync(work,dxc,source,True)
    commit=read(work/"state.json")["commit"]
    scratch=work/"audit"
    audit(work,source,dxc,scratch)
    if git(source,"rev-parse","HEAD")!=commit or git(source,"status","--porcelain","--","src"):
        raise ValueError("Source changed during audit")
    for suffix in ("json","zh.md"):
        shutil.copyfile(scratch/("dx12."+suffix),work/("beta71-dx12."+suffix))
    build(work,scratch,baseline,dest)


if __name__=="__main__":
    run(*(Path(x).resolve() for x in sys.argv[1:]))
