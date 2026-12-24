"""Build a signed Solis C3 release, never embedding the private key."""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import struct
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

root = Path(__file__).resolve().parent
public = root / 'main' / 'ota_public.h'
default_key = Path.home() / '.config/solis/c3-ota.key'


def header(key):
    octets = ','.join('0x%02x' % b for b in key.public_key().public_bytes_raw())
    return '#pragma once\nstatic const uint8_t ota_public[32] = {' + octets + '};\n'


def package(key, image):
    # esp_app_desc follows the image and first segment headers.
    if not (0 < len(image) <= 0xa0000 and image[:1] == b'\xe9' and
            image[12:14] == b'\x05\0' and image[32:36] == b'\x32\x54\xcd\xab' and
            image[80:112].split(b'\0')[0] == b'solis_c3' and image[-32:] == hashlib.sha256(image[:-32]).digest()):
        raise ValueError('expected an intact Solis C3 ESP-IDF application')
    if b'SC3OTA01' not in image or key.public_key().public_bytes_raw() not in image:
        raise ValueError('image lacks the deployed C3 updater or signing key')
    version = int(image[48:80].split(b'\0')[0])
    if version < 10:
        raise ValueError('not an OTA build')
    data = struct.pack('<8sII32s', b'SC3OTA01', version, len(image), hashlib.sha256(image).digest())
    return version, data + key.sign(data) + image


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--key', type=Path, default=default_key)
    p.add_argument('--init', action='store_true')
    p.add_argument('--image', type=Path)
    p.add_argument('--output', type=Path)
    p.add_argument('--wechat', action='store_true')
    p.add_argument('--notes')
    args = p.parse_args()
    if args.init:
        if public.exists():
            p.error('public key already provisioned')
        key = Ed25519PrivateKey.generate()
        args.key.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
        with open(os.open(args.key, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600), 'wb') as out:
            out.write(key.private_bytes_raw())
        public.write_text(header(key))
        return
    if not args.image or not args.output or (args.wechat and not args.notes):
        p.error('supply --image and --output. --wechat also requires --notes')
    key = Ed25519PrivateKey.from_private_bytes(args.key.read_bytes())
    if header(key) != public.read_text():
        p.error('wrong signing key')
    version, data = package(key, args.image.read_bytes())
    args.output.write_bytes(data)
    if args.wechat:
        target = root.parent.parent / 'wechat/miniprogram'
        meta = dict(version=version, size=len(data), notes=args.notes)
        (target / 'c3-release.js').write_text('module.exports = '+json.dumps(meta, ensure_ascii=False)+'\n')
        (target / 'c3-image.js').write_text("module.exports = '"+base64.b64encode(data).decode()+"'\n")
    print('C3', version, len(data), hashlib.sha256(data).hexdigest())


if __name__ == '__main__':
    main()
