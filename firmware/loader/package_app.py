"""Write one verified .sdev and its checks. No access to USB or a bootloader build."""
import hashlib, os, stat, struct, tempfile
from pathlib import Path
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat, load_pem_private_key

if __package__:
    from . import layout, send
else:
    import layout, send

def load_key(path):
    path=path.expanduser().resolve(strict=True)
    if path.is_relative_to(Path(__file__).resolve().parents[2]):
        raise ValueError('The signing key must live outside the project')
    info=path.stat()
    if not stat.S_ISREG(info.st_mode) or info.st_mode & 0o077 or info.st_uid!=os.getuid():
        raise ValueError('Use a private signing file owned by the current user')
    key=load_pem_private_key(path.read_bytes(),None)
    if not isinstance(key,Ed25519PrivateKey):
        raise ValueError('Expected Ed25519')
    return key

def signed(key,slot,data):
    n=layout.HEADER+len(data)
    if slot not in (0,1) or n>layout.SLOT_LEN or n%4:
        raise ValueError('Slot or length')
    body=struct.pack('<8sII',b'SLV7BL2\1',layout.BASES[slot],n).ljust(layout.HEADER-64,b'\0')+data
    return key.sign(body)+body

def sha(data):
    return hashlib.sha256(data).hexdigest()

def publish(key,slot,data,out):
    index='AB'.index(slot)
    name=f'slot-{slot}.sdev'
    public=key.public_key().public_bytes(Encoding.Raw,PublicFormat.Raw)
    image=signed(key,index,data)
    if send.verify_image(image,sha(image),public)!=index:
        raise ValueError('Signed slot changed')
    out.parent.mkdir(parents=True,exist_ok=True)
    if out.exists():
        raise FileExistsError(out)
    with tempfile.TemporaryDirectory(dir=out.parent) as work:
        folder=Path(work)
        (folder/name).write_bytes(image)
        (folder/'signer.pub').write_bytes(public)
        (folder/'SHA256SUMS').write_text(f'{sha(image)}  {name}\n{sha(public)}  signer.pub\n')
        folder.rename(out)
    print(out/name,len(image),sha(image))
