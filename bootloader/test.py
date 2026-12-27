"""Offline regression. Build temporary images only, never use a production key or USB."""
from pathlib import Path
import hashlib
import os
import shutil
import subprocess as sp
import sys
import tempfile

if not __debug__:
    raise RuntimeError('Tests require assertions')

import build as bl
from build import FW, HERE, SRC
sys.path[:0] = [str(FW/'loader'), str(HERE/'tests')]
from build_loader import Ed25519PrivateKey, Encoding, PublicFormat, signed
import build_loader as legacy
import layout
from package_app import publish
import test_drive
import test_update
import send


def run(*cmd, **kw):
    sp.run(cmd, check=True, **kw)


def app(fw, *args):
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE='1')
    env.pop('SOLIS_LIAN_BINDING', None)
    if not shutil.which('arm-none-eabi-gcc'):
        tool = next((HERE.parents[1]/'build').glob('arm-gnu-*/bin/arm-none-eabi-gcc'), None)
        if tool:
            env['PATH'] = str(tool.parent)+os.pathsep+env['PATH']
    result = sp.run([sys.executable, '-B', 'build.py', *args], cwd=fw, env=env,
                    stdout=sp.PIPE, stderr=sp.STDOUT, text=True)
    if result.returncode:
        raise RuntimeError(result.stdout[-2800:])


def regression(work):
    # Copy sources to an isolated tree because the original MCU tests expect
    # fixed names below firmware/build/loader. Leave all existing builds alone.
    skip = shutil.ignore_patterns('build', '__pycache__', '*.pyc', 'preview', '*.BIN', '*.sdev', '.DS_Store')
    fw = work/'firmware'
    shutil.copytree(FW, fw, ignore=skip)
    shutil.copytree(HERE, work/'bootloader', ignore=skip)
    shutil.copytree(FW.parent/'tools/pd300', work/'tools/pd300', ignore=skip)
    cache = fw/'build/loader-deps'
    cache.mkdir(parents=True)
    mono = bl.crypto()
    shutil.copyfile(FW/'build/loader-deps/mono.tgz', cache/'mono.tgz')
    key = Ed25519PrivateKey.generate()
    public = key.public_key().public_bytes(Encoding.Raw, PublicFormat.Raw)
    out = fw/'build/loader'
    image = bl.build(out, public, '000000000001')
    for pos in (0, 0xc34, 4096, 0x9000, 0xf000, 0x10000, 0x11000, len(image)-1):
        changed = bytearray(image)
        changed[pos] ^= 1
        try:
            bl.validate(changed, public)
        except AssertionError:
            continue
        raise AssertionError(f'Accepted change at {pos:#x}')
    print('Entry, vectors, seal, blank sector and data corruption rejected')
    run('clang', '-O2', '-std=c11', '-Wall', '-Werror', '-I'+str(SRC),
        HERE/'tests/input.c', SRC/'input.c', SRC/'recovery.c', '-o', work/'input')
    run(work/'input')
    for slot in 'AB':
        args = ('--slot', 'A') if slot=='A' else ('--dev',)
        app(fw, *args)
        raw = (out/slot/'app.bin').read_bytes()
        index = int(slot=='B')
        data = signed(key, index, raw)
        assert send.verify_image(data, hashlib.sha256(data).hexdigest(), public) == index
        (out/f'slot-{slot}.sdev').write_bytes(data)
    assert layout.BASES==send.BASES and layout.HEADER==send.FRAME
    a, b = [(out/f'slot-{s}.sdev').read_bytes() for s in 'AB']
    shutil.rmtree(out/'B')
    app(fw, '--release')
    published = work/'publish'
    publish(key,'B',(out/'B/app.bin').read_bytes(),published)
    assert (published/'slot-B.sdev').read_bytes()==b and (published/'signer.pub').read_bytes()==public
    assert not (fw/'build/beta-services-release/publish/APP.BIN').exists()
    print('Independent --dev and --release B images are byte-identical')
    # Only the NOR emulator exercises historic first-install records.
    legacy.OUT = out
    legacy.first_manifest(a)
    test_drive.check(work, out, mono, a, b)
    test_update.check(out, public)
    for name in ('loader','arm_start','panel','startup','services','thermal_delivery','port_policy'):
        run(sys.executable, '-B', fw/'loader'/f'test_{name}.py', cwd=fw)
    run(sys.executable, '-B', work/'bootloader/tests/test_fan.py', cwd=fw)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='solis-resident-') as tmp:
        regression(Path(tmp))
    print('Resident BL and slot regression passed')
