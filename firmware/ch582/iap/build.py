"""Offline CH582 installation image and signed receiver packages. No device access."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess as sp
import sys
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat, load_pem_private_key
import model as m

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT.parent/'loader'))
from build_loader import crypto


def build(key, uid, version, usb=False, source="host.cpp", ota=False):
    os.chdir(ROOT)
    sp.run(['./build.sh'], check=True)
    out = Path('build/iap')
    out.mkdir(exist_ok=True)
    os.chdir(ROOT.parent)
    mono = crypto().resolve()
    os.chdir(ROOT)
    pub = key.public_key().public_bytes(Encoding.Raw, PublicFormat.Raw)
    (out/'signer.pub').write_bytes(pub)
    def arr(name, data):
        return 'constexpr uint8_t '+name+'[]={'+','.join(map(str,data))+'};\n'
    (out/'identity.h').write_text(arr('uid', uid)+arr('signer', pub))
    prefix = os.getenv('CROSS_COMPILE', str(Path.home() /
                       '.platformio/packages/toolchain-riscv32-esp/bin/riscv32-esp-elf-'))
    sdk = Path('build/EVT/EXAM')
    driver = sdk/'SRC/StdPeriphDriver'
    ble = sdk/'BLE'
    link = (sdk/'SRC/Ld/Link.ld').read_text()
    flash = 'ORIGIN = 0x00000000, LENGTH = 448K'
    ram = 'ORIGIN = 0x20000000, LENGTH = 32K'
    if link.count(flash)!=1 or link.count(ram)!=1:
        raise ValueError('Unknown SDK')
    link = link.replace(ram, 'ORIGIN = 0x20000000, LENGTH = 32640')
    flags = ('-march=rv32imac_zicsr_zifencei -mabi=ilp32 -Os -ffunction-sections -fdata-sections '
             '-fno-strict-aliasing -msmall-data-limit=0 -DINT_SOFT -DBLE_SNV=0 -DCLK_OSC32K=0 '
             '-DBLE_BUFF_MAX_LEN=104 -DBLE_MEMHEAP_SIZE=10240 -DPERIPHERAL_MAX_CONNECTION=2 '
             '-DCENTRAL_MAX_CONNECTION=1').split()
    flags += ['-I'+str(path) for path in (out, mono, driver/'inc', sdk/'SRC/RVMSIS',
                                        ble/'HAL/include', ble/'LIB')]
    if usb:
        flags.append('-DSOLIS_USB_IAP')
    cpp = '-std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -Wall -Wextra -Werror'.split()
    def run(tool,*args):
        sp.run([prefix+tool,*args],check=True)
    objs = [Path('build/obj')/name for name in (
        'startup_CH583.S.o','core_riscv.c.o','CH58x_adc.c.o','CH58x_clk.c.o',
        'CH58x_flash.c.o','CH58x_gpio.c.o','CH58x_i2c.c.o','CH58x_pwr.c.o','CH58x_sys.c.o')]
    libs = [driver/'libISP583.a','-lc','-lgcc']
    def binary(name, start, size, objects):
        script = out/(name+'.ld')
        script.write_text(link.replace(flash, f'ORIGIN = {start:#x}, LENGTH = {size}'))
        elf = out/(name+'.elf')
        run('gcc',*flags,'-nostartfiles','-T',script,'-Wl,--gc-sections',*objs,*objects,
            '-Wl,--start-group',*libs,'-Wl,--end-group','-o',elf)
        run('size',elf)
        symbols = sp.check_output([prefix+'nm',elf],text=True).splitlines()
        addr = {s.split()[2]:int(s.split()[0],16) for s in symbols if len(s.split())==3}
        if addr['_start']!=start or addr['_ebss']>0x20007f80-8192:
            raise ValueError('bad entry or insufficient stack')
        path = out/(name+'.raw')
        run('objcopy','-O','binary',elf,path)
        data = path.read_bytes()
        if not 0 < len(data) <= size:
            raise ValueError('bad length')
        return data
    # WCH BackupUpgrade_IAP and BackupUpgrade_OTA set MPP on both entries.
    # The normal reset-only startup assumes the reset value and sets only 0x88.
    startup=(sdk/'SRC/Startup/startup_CH583.S').read_bytes()
    if startup.count(b'li t0, 0x88')!=1:
        raise ValueError('Unexpected startup')
    (out/'entry.S').write_bytes(startup.replace(b'li t0, 0x88',b'li t0, 0x1888'))
    objs[0]=out/'entry.o'
    run('gcc',*flags,'-c',out/'entry.S','-o',objs[0])
    extra = []
    for unit in [mono/'monocypher.c', mono/'optional/monocypher-ed25519.c']:
        obj = out/(unit.name+'.o')
        run('gcc',*flags,'-c',unit,'-o',obj)
        extra.append(obj)
    run('g++',*flags,*cpp,'-c','iap/boot.cpp','-o',out/'boot.o')
    boot = binary('boot',0,m.BASE[0],[out/'boot.o',*extra])
    if ota:
        if usb or source!="host.cpp":
            raise ValueError('BLE OTA requires the in-device receiver')
        # The verifier lives in the installed fixed loader. Bind this APP to
        # its exact bytes, and obtain the two flash entry points from its ELF.
        syms=sp.check_output([prefix+'nm',out/'boot.elf'],text=True).splitlines()
        symbols={s.split()[2]:int(s.split()[0],16) for s in syms if len(s.split())==3}
        trusted=symbols['_ZN6update7trustedERKNS_8ManifestEjm']
        matches=symbols['_ZN6update7matchesERKNS_8ManifestE']
        if not (0<trusted<len(boot) and 0<matches<len(boot)):
            raise ValueError('Verifier must reside in loader flash')
        digest=hashlib.blake2b(boot,digest_size=32).digest()
        profile=int.from_bytes(digest[:4],'little')
        (out/'ble_boot.h').write_text(arr('bootHash',digest)+
            f'constexpr uint32_t bootLength={len(boot)},bootTrusted={trusted},'
            f'bootMatches={matches},bootProfile={profile}u;\n')
        flags.append('-DSOLIS_BLE_OTA')
    run('g++',*flags,*cpp,'-msave-restore','-DSOLIS_RX_APP','-c',source,'-o',out/'host.o')
    # Keep the installed bootloader build identical. Use the library's small
    # BLAKE2 implementation in the application to stay inside each 196 KiB slot.
    run('gcc',*flags,'-DBLAKE2_NO_UNROLLING','-c',mono/'monocypher.c','-o',out/'app-mono.o')
    extra = [out/'host.o',out/'app-mono.o',*[Path('build/obj')/(x+'.c.o') for x in ('MCU','RTC','SLEEP')],
             ble/'LIB/LIBCH58xBLE.a']
    for slot in range(2):
        name = 'host-'+'AB'[slot]
        data = binary(name,m.BASE[slot],m.CAPACITY,extra)
        package = m.package(key,uid,slot,version,data)
        key.public_key().verify(package[96:160],package[:96])
        (out/(name+'.s582')).write_bytes(package)
        if slot==0:
            rx=m.Receiver(key.public_key(),uid,package)
            m.require(rx.active==0)
            # Only through the first confirmation record. Inactive B has no manifest.
            install=boot.ljust(m.BASE[0],m.PAD)+rx.slots[0]+rx.slots[1]+rx.records[0][:80]
            m.require(len(install)==0x6e050 and install[0x14:0x18]==bytes.fromhex('a9bdf9f5'))
            (out/'install.bin').write_bytes(install)
    if ota:
        (out/'ota.json').write_text(json.dumps(dict(profile=profile,version=version,
            boot=hashlib.sha256(boot).hexdigest())))
    elif (out/'ota.json').exists():
        (out/'ota.json').unlink()
    for path in ('install.bin','host-A.s582','host-B.s582','signer.pub'):
        print(hashlib.sha256((out/path).read_bytes()).hexdigest(),path)


if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__)
    a.add_argument('--key',type=Path,required=True)
    a.add_argument('--uid',required=True)
    a.add_argument('--version',type=int,required=True)
    a.add_argument('--ble-ota',action='store_true',help='Signed A/B upgrade over the phone service')
    a.add_argument('--usb-iap',action='store_true',help='Enable direct USB updates on a USB-only test board')
    a.add_argument('--source',type=Path,help='USB fixture with iap/app.h handoff')
    args=a.parse_args()
    if args.source and not args.usb_iap:
        a.error('Custom fixtures require USB IAP')
    key=load_pem_private_key(args.key.read_bytes(), None)
    if not isinstance(key,Ed25519PrivateKey):
        a.error('Ed25519 key required')
    build(key, bytes.fromhex(args.uid.replace('-','')), args.version,args.usb_iap,str(args.source.resolve()) if args.source else "host.cpp",args.ble_ota)
