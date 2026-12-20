"""Offline Next BL comparison. Reproduce the 0.2.2 release before instrumenting it."""
import argparse
import hashlib
import io
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tarfile
import tempfile
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat, load_pem_private_key
from build_loader import ROOT, signed
from send import verify_image

REV = 'bc38b0f4c5197e498e58c9656932ee81e201b9e3'
STOCK = '302aa416c656d61c24622c169891bcbc62541f579d765da08c02d18a55ae43fe'
DEST = ROOT / 'build' / 'v022-control'


def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()


def check(out, stock, slot):
    # Verify that the complete, unmodified release library went into each slot.
    if (out/'power.a').read_bytes() != (stock/'power.a').read_bytes():
        raise ValueError('Different V7 archive')
    link = (out/'app.map').read_text()
    names = {row.split()[-1] for row in sp.check_output(
        ['arm-none-eabi-nm', out/'app.elf'], text=True).splitlines() if row.strip()}
    required = {'app_uid_verify_check', 'developer_confirm', 'developer_request',
                'startup_page', 'sw_trace_port', '__wrap_i2c_err_irq_handler',
                '__wrap_i2c_wait_end', '__wrap_SystemInit', '__wrap_wk_system_clock_config',
                '__wrap_LCD_Init', 'slot_panel_begin', 'slot_panel_first_frame'}
    if not required <= names or names & {'SystemInit','wk_system_clock_config','crm_reset',
            'wait_sw_rx','clock_set','slot_write','factory_bl_restart'}:
        raise ValueError(f'Check startup and control symbols: {required-names}')
    if 'power.a(' not in link or 'libsolis_power' in link or 'spc.o' in link:
        raise ValueError('Wrong power dependency')
    data = (out/'app.bin').read_bytes()
    if f'v0.2.2+47 Next BL-{slot}'.encode() not in data or bytes.fromhex('00e03908') in data:
        raise ValueError('Bad version or legacy IAP marker')
    return data


def build(key, public):
    DEST.mkdir(parents=True, exist_ok=True)
    if not shutil.which('arm-none-eabi-gcc'):
        tool = next((ROOT.parents[1]/'build').glob('arm-gnu-*/bin/arm-none-eabi-gcc'))
        os.environ['PATH'] = str(tool.parent)+os.pathsep+os.environ['PATH']
    # Keep all generated firmware, including stock SOLIS3.BIN, outside release outputs.
    with tempfile.TemporaryDirectory(dir=DEST) as tmp:
        tree = Path(tmp)
        source = sp.check_output(['git','archive',REV+':firmware'], cwd=ROOT.parent)
        with tarfile.open(fileobj=io.BytesIO(source)) as archive:
            archive.extractall(tree, filter='data')
        def run(*args):
            sp.run(args, cwd=tree, check=True)
        run(sys.executable,'build.py')
        stock = tree/'build/release'
        if digest(stock/'app.bin') != STOCK:
            raise ValueError('v0.2.2 release mismatch')
        print('Reproduced v0.2.2',STOCK,flush=True)
        run('patch','-s','-p1','-F','0','-i',ROOT/'loader/v022.patch')
        (tree/'loader').mkdir()
        for name in ('prepare.py','platform/verify.py','loader/state.c','loader/loader.h',
                     'loader/inherit_clock.c','loader/panel_handoff.c','loader/panel_handoff.h',
                     'src/usb_upgrade.c','src/usb_upgrade.h','src/xt30.h','src/startup_stats.c',
                     'src/startup_stats.h','src/sw1_trace.c'):
            shutil.copyfile(ROOT/name,tree/name)
        out = tree/'build/loader'
        for index, slot in enumerate('AB'):
            run(sys.executable,'build.py','--slot',slot)
            data = check(out/slot,stock,slot)
            image = signed(key,index,data)
            sha = hashlib.sha256(image).hexdigest()
            if verify_image(image,sha,public) != index:
                raise ValueError('Slot verification failed')
            (out/f'slot-{slot}.sdev').write_bytes(image)
        (out/'signer.pub').write_bytes(public)
        checks = ''.join(f'{digest(p)}  {p.name}\n' for p in sorted(out.glob('*.sdev')))
        (out/'SHA256SUMS').write_text(checks)
        for name in ('A','B','slot-A.sdev','slot-B.sdev','signer.pub','SHA256SUMS'):
            if name in ('A','B'):
                shutil.copytree(out/name,DEST/name,dirs_exist_ok=True)
            else:
                shutil.copyfile(out/name,DEST/name)
        print(checks,end='')


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--key',type=Path,required=True)
    ap.add_argument('--public-key',type=Path,required=True)
    args = ap.parse_args()
    if args.key.resolve().is_relative_to(ROOT.parent):
        ap.error('Keep the signing key outside this repository')
    key = load_pem_private_key(args.key.read_bytes(),None)
    public = args.public_key.read_bytes()
    if not isinstance(key,Ed25519PrivateKey) or key.public_key().public_bytes(Encoding.Raw,PublicFormat.Raw)!=public:
        ap.error('Expected the installed Next BL signer')
    build(key,public)
