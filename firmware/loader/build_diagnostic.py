"""Create a signed B-only diagnostic application. No USB or disk access."""
import argparse, hashlib, os, sys
from pathlib import Path
from cryptography.hazmat.primitives.serialization import load_pem_private_key, Encoding, PublicFormat
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from build_loader import ROOT,OUT,build,run,signed
from send import verify_image

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--key',type=Path,required=True)
    parser.add_argument('--public-key',type=Path,required=True)
    parser.add_argument('variant',choices=['entry','trace','clock'])
    args=parser.parse_args()
    if args.key.resolve().is_relative_to(ROOT.parent):parser.error('Use an external signing key')
    key=load_pem_private_key(args.key.read_bytes(),None)
    public=args.public_key.read_bytes()
    if not isinstance(key,Ed25519PrivateKey) or key.public_key().public_bytes(Encoding.Raw,PublicFormat.Raw)!=public:
        parser.error('Key does not match installed BL2')
    os.chdir(ROOT)
    out=OUT/(args.variant+'-B')
    if args.variant in ('entry','clock'):
        if not (OUT/'A/inputs.json').exists():run(sys.executable,'build.py','--power','beta','--dev-slot','A')
        clock=args.variant=='clock'
        raw=build(None,probe_pub=public,entry=True,inherit=clock)
        raw+=b'SOLIS-B-PROBE-02' if clock else b'SOLIS-B-PROBE-01'
    else:
        run(sys.executable,'build.py','--power','beta','--dev-slot','B','--trace-boot')
        raw=(out/'app.bin').read_bytes()
    data=signed(key,1,raw)
    digest=hashlib.sha256(data).hexdigest()
    if verify_image(data,digest,public)!=1:raise ValueError('Wrong diagnostic slot')
    target=out/'slot-B.sdev'
    target.write_bytes(data)
    (out/'signer.pub').write_bytes(public)
    (out/'SHA256SUMS').write_text(digest+'  '+target.name+'\n')
    print(args.variant,target,len(data),digest)

if __name__=='__main__':main()
