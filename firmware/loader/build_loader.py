"""Build BL2 and slot images offline. Does not enumerate USB or access a disk device."""
from pathlib import Path
import re, argparse, hashlib, json, os, struct, subprocess as sp, sys, tarfile, urllib.request
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat, load_pem_private_key

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT))
from prepare import linker_script
import glyphs

OUT=Path('build/loader')
DEPS=Path('build/loader-deps')
VERSION='monocypher-4.0.3'
DIGEST='8cc9bc341a66249016db9bd70e9142d8d0aef9945973744b1ac05dbc55d8ee66'
BASES=(0x08040000,0x08200000)
BL2=0x08020000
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
            path.write_bytes(t.extractfile(VERSION+'/src/'+f).read())
    return base

def signed(key,slot,data):
    n=1024+len(data)
    if n>0x19c000 or n%4: raise ValueError('Slot length')
    body=struct.pack('<8sII',b'SLV7BL2\1',BASES[slot],n).ljust(960,b'\0')+data
    return key.sign(body)+body

def run(*cmd): sp.run(cmd,check=True)

def build(key,install=False):
    mono=crypto()
    glyphs.generate(OUT)
    public=key.public_key().public_bytes(Encoding.Raw,PublicFormat.Raw)
    (OUT/'signer.h').write_text('static const unsigned char signer[32] __attribute__((aligned(4)))={'+','.join(map(str,public))+'};\n')
    (OUT/'signer.pub').write_bytes(public)
    inputs=json.loads((OUT/'A/inputs.json').read_text())
    cc=inputs['cc']
    opts=[cc,*inputs['cpu']]
    flags=[*inputs['flags'],'-I'+str(mono),'-I'+str(mono/'optional'),'-I'+str(OUT),
           '-Os','-ffunction-sections','-fdata-sections','-fshort-enums','-fshort-wchar',
           '-fno-strict-aliasing','-fcommon','-Werror=implicit-function-declaration']
    sysfile=OUT/'startup.c'
    system=(OUT/'A/system_at32f435_437.c').read_bytes()
    if system.count(b'0x40400')!=1: raise ValueError('Unexpected startup code')
    sysfile.write_bytes(system.replace(b'0x40400',b'0x20000'))
    # Only startup, device peripheral drivers and USB stack objects are shared.
    objects=[Path(o) for o in inputs['objects'] if
             (Path(o).name.startswith('at32f435_437_') and not o.endswith('_int.c.o')) or
             Path(o).name in ('usb_core.c.o','usbd_core.c.o','usbd_int.c.o','usbd_sdr.c.o',
                              'cdc_msc_desc.c.o')]
    # The SDK startup pulls every IRQ implementation from the single-object
    # power library, including LCD DMA and RTOS handlers. BL2 enables only USB
    # and SysTick. Keep the vendor vector positions, reserved zeros and CRT.
    startup=OUT/'vectors.s'
    template=Path(inputs['template']).parent.parent/'startup_at32f435_437.s'
    def handler(match):
        name=match.group(2)
        if name in (b'Reset_Handler',b'SysTick_Handler',b'OTGFS1_IRQHandler'):
            return match.group()
        return match.group(1)+b'BL2_Default'
    code=re.sub(rb'(?m)^([ \t]*\.word[ \t]+)(\w+Handler)\b',handler,template.read_bytes())
    startup.write_bytes(code+b'\n.thumb_set BL2_Default,Default_Handler\n')
    for src in [startup,sysfile,*[Path('loader')/(name+'.c') for name in ('state','receiver','usb','boot','screen','panel','monitor')],
                mono/'monocypher.c',mono/'optional/monocypher-ed25519.c']:
        dest=OUT/(src.name+'.o')
        run(*opts,*flags,'-c',src,'-o',dest)
        objects.append(dest)
    script=OUT/'boot.ld'
    linker_script(Path(inputs['template']),script,origin=BL2,length=BASES[0]-BL2)
    elf=OUT/'boot.elf'
    run(*opts,'-T'+str(script),'-Wl,--gc-sections,-Map='+str(OUT/'boot.map'),
        '--specs=nosys.specs',*objects,inputs['library'],'-lm','-o',elf)
    run(cc[:-3]+'size',elf)
    run(cc[:-3]+'objcopy','-O','binary',elf,OUT/'boot.bin')
    bl=(OUT/'boot.bin').read_bytes()
    words=struct.unpack_from('<131I',bl)
    if (not 524<len(bl)<=BASES[0]-BL2 or words[0]!=0x2005fff8 or not words[1] or
        len(set((words[1],words[2],words[15],words[83])))!=4 or
        not all(v==0 or (BL2<=v<BL2+len(bl) and v%2) for v in words[1:]) or
        public not in bl or struct.pack('<I',0x0839e000) in bl):
        raise ValueError('BL2 vector, public key or legacy marker check')
    outputs=[]
    for i,name in enumerate('AB'):
        data=(OUT/name/'app.bin').read_bytes()
        image=signed(key,i,data)
        key.public_key().verify(image[:64],image[64:])
        target=OUT/('slot-'+name+'.sdev')
        target.write_bytes(image)
        outputs.append(target)
    if install:
        initial=OUT/'initial-v7.bl2'
        initial.write_bytes(bl.ljust(BASES[0]-BL2,b'\xff')+outputs[0].read_bytes())
        outputs.append(initial)
    checks=''.join(hashlib.sha256(p.read_bytes()).hexdigest()+'  '+p.name+'\n' for p in outputs)
    (OUT/'SHA256SUMS').write_text(checks)
    print(checks,end='')

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--key',type=Path,help='External Ed25519 PEM file, never stored in the project')
    parser.add_argument('--initial',action='store_true',help='Explicitly package BL2+A for a first install')
    args=parser.parse_args()
    if args.initial and not args.key:parser.error('An initial install requires a persistent external key')
    if args.key:
        if args.key.resolve().is_relative_to(ROOT.parent):parser.error('Keep the key outside this repository')
        key=load_pem_private_key(args.key.read_bytes(),None)
        if not isinstance(key,Ed25519PrivateKey):parser.error('Expected Ed25519')
    else:
        key=Ed25519PrivateKey.generate()
        print('Ephemeral test key. No initial installation package.',flush=True)
    os.chdir(ROOT)
    for slot in 'AB':
        run(sys.executable,'build.py','--power','beta','--dev-slot',slot)
    build(key,args.initial)
