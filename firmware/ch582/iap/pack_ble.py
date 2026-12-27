"""Export a matched pair of signed CH582 applications to a local WeChat project."""
import argparse
import base64
import hashlib
import json
from pathlib import Path

from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey
import model as m


def pack(src, dest):
    meta=json.loads((src/'ota.json').read_text())
    boot=(src/'boot.raw').read_bytes()
    signer=Ed25519PublicKey.from_public_bytes((src/'signer.pub').read_bytes())
    profile=int.from_bytes(hashlib.blake2b(boot,digest_size=32).digest()[:4],'little')
    if profile!=meta['profile'] or hashlib.sha256(boot).hexdigest()!=meta['boot']:
        raise ValueError('boot profile mismatch')
    images=[]
    uid=None
    for i,slot in enumerate('AB'):
        data=(src/f'host-{slot}.s582').read_bytes()
        signer.verify(data[96:160],data[:96])
        tag,label,start,n,v,abi,digest=m.HEADER_BODY.unpack(data[:96])
        raw=data[160:]
        if (tag!=m.ROLE or start!=m.BASE[i] or n!=len(raw) or not 0<n<=m.CAPACITY or n%4 or
                v!=meta['version'] or abi!=1 or digest!=hashlib.sha512(raw).digest() or
                (uid is not None and uid!=label) or raw!=(src/f'host-{slot}.raw').read_bytes()):
            raise ValueError('wrong slot, image or manifest')
        uid=label
        # The receiver restores its own label before signature verification.
        if uid in raw:raise ValueError('device label in payload')
        images.append(base64.b64encode(data[:8]+bytes(8)+data[16:]).decode())
    release=dict(profile=profile,version=v,notes='新增试启动回退提示，每次开启手机查看仅允许一次验签通过的升级。')
    for name,obj in [('ch582-release',release),('ch582-images',images)]:
        (dest/(name+'.js')).write_text('module.exports = '+json.dumps(obj,ensure_ascii=False)+'\n')
    print('CH582',v,'profile',profile,'both signed slots verified')


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('dest',type=Path)
    p.add_argument('--src',type=Path,default=Path('build/iap'))
    args=p.parse_args()
    pack(args.src,args.dest)
