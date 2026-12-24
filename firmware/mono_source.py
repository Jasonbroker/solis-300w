"""Pinned Monocypher source used by both firmware builds."""
from pathlib import Path
import hashlib, tarfile, urllib.request
DEPS=Path(__file__).resolve().parent/'build/loader-deps'
VERSION='monocypher-4.0.3'
DIGEST='8cc9bc341a66249016db9bd70e9142d8d0aef9945973744b1ac05dbc55d8ee66'
def crypto():
    archive=DEPS/'mono.tgz'
    DEPS.mkdir(parents=True,exist_ok=True)
    if not archive.exists():
        with urllib.request.urlopen('https://monocypher.org/download/'+VERSION+'.tar.gz',timeout=20) as r:
            data=r.read()
        if hashlib.sha256(data).hexdigest()!=DIGEST: raise ValueError('Monocypher download')
        archive.write_bytes(data)
    if hashlib.sha256(archive.read_bytes()).hexdigest()!=DIGEST: raise ValueError('Monocypher digest')
    base=DEPS/VERSION/'src'
    with tarfile.open(archive,'r:gz') as t:
        for f in ['monocypher.c','monocypher.h','optional/monocypher-ed25519.c','optional/monocypher-ed25519.h']:
            path=base/f
            path.parent.mkdir(parents=True,exist_ok=True)
            data=t.extractfile(VERSION+'/src/'+f).read()
            if not path.exists() or path.read_bytes()!=data:path.write_bytes(data)
    return base

if __name__=="__main__":print(crypto())
