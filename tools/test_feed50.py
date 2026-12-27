import subprocess,sys,tempfile
from pathlib import Path
from reno_feed49 import openssl,read

with tempfile.TemporaryDirectory() as tmp:
    private,public,sig,index=[Path(tmp)/x for x in ("key","public","signature","index")]
    index.write_bytes(Path(sys.argv[1]).read_bytes())
    openssl("genpkey","-algorithm","RSA","-quiet","-out",private)
    openssl("pkey","-in",private,"-pubout","-out",public)
    openssl("dgst","-sha256","-sign",private,"-out",sig,index)
    assert read(str(index),public,sig)==read(str(index))
    index.write_bytes(index.read_bytes()+b" ")
    try:
        read(str(index),public,sig)
    except subprocess.CalledProcessError:
        print("Modified index rejected PASS")
    else:
        raise AssertionError("accepted modified index")
    try:
        read("https://example.invalid")
    except ValueError:
        print("Unsigned remote rejected PASS")
    else:
        raise AssertionError("unsigned remote accepted")
