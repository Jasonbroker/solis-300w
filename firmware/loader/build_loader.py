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

def first_manifest(image):
    # Bind standalone provisioning to exactly the signed A built alongside BL2.
    # Authenticate each padded USB block before erasing/programming the MCU.
    block_size=16*1024
    padded=image.ljust((len(image)+1023)//1024*1024,b'\xff')
    blocks=[hashlib.sha512(padded[i:i+block_size]).digest()
            for i in range(0,len(padded),block_size)]
    def array(name,data):
        return 'static const uint8_t '+name+'[] __attribute__((aligned(4)))={'+','.join(map(str,data))+'};\n'
    (OUT/'first_a.h').write_text(f'#define FIRST_A_LENGTH {len(image)}u\n#define FIRST_BLOCK {block_size}u\n'+
        array('first_prefix',image[:32])+array('first_hashes',b''.join(blocks)))

def build(key,install=False,probe_pub=None,standalone=False,entry=False,inherit=False):
    probe=probe_pub is not None
    if entry and not probe:raise ValueError('PB1 requires a probe public key')
    base=BASES[1]+1024 if entry else BL2
    if inherit and not entry:raise ValueError('Clock probe requires B')
    out=OUT/'clock-B' if inherit else OUT/'entry-B' if entry else OUT/'probe' if probe else OUT
    out.mkdir(exist_ok=True)
    if probe and (install or key or len(probe_pub)!=32):
        raise ValueError('Probe only needs the previously used 32-byte public key')
    mono=crypto()
    glyphs.generate(out)
    public=probe_pub if probe else key.public_key().public_bytes(Encoding.Raw,PublicFormat.Raw)
    (out/'signer.h').write_text('static const unsigned char signer[32] __attribute__((aligned(4)))={'+','.join(map(str,public))+'};\n')
    (out/'signer.pub').write_bytes(public)
    inputs=json.loads((OUT/'A/inputs.json').read_text())
    cc=inputs['cc']
    opts=[cc,*inputs['cpu']]
    flags=[*inputs['flags'],'-I'+str(mono),'-I'+str(mono/'optional'),'-I'+str(out),
           '-Os','-ffunction-sections','-fdata-sections','-fshort-enums','-fshort-wchar',
           '-fno-strict-aliasing','-fcommon','-Werror=implicit-function-declaration']
    if probe:flags.append('-DBL2_PROBE')
    if entry:flags.append('-DBL2_ENTRY_B')
    if inherit:flags.append('-DBL2_CLOCK_B')
    if not probe:
        first_manifest(signed(key,0,(OUT/'A/app.bin').read_bytes()))
    if standalone:flags.append('-DBL2_FIRST_A')
    sysfile=out/'startup.c'
    system=(OUT/'A/system_at32f435_437.c').read_bytes()
    if system.count(b'0x40400')!=1: raise ValueError('Unexpected startup code')
    sysfile.write_bytes(system.replace(b'0x40400',hex(base-0x08000000).encode()))
    # Only startup, device peripheral drivers and USB stack objects are shared.
    objects=[Path(o) for o in inputs['objects'] if
             (Path(o).name.startswith('at32f435_437_') and not o.endswith('_int.c.o')) or
             Path(o).name in ('usb_core.c.o','usbd_core.c.o','usbd_int.c.o','usbd_sdr.c.o',
                              'cdc_msc_desc.c.o')]
    # The SDK startup pulls every IRQ implementation from the single-object
    # power library, including LCD DMA and RTOS handlers. BL2 enables only USB
    # and SysTick. Keep the vendor vector positions, reserved zeros and CRT.
    startup=out/'vectors.s'
    template=Path(inputs['template']).parent.parent/'startup_at32f435_437.s'
    def handler(match):
        name=match.group(2)
        if name in (b'Reset_Handler',b'SysTick_Handler',b'OTGFS1_IRQHandler'):
            return match.group()
        return match.group(1)+b'BL2_Default'
    code=re.sub(rb'(?m)^([ \t]*\.word[ \t]+)(\w+Handler)\b',handler,template.read_bytes())
    if entry:
        if code.count(b'Reset_Handler:')!=1:raise ValueError('SDK reset handler')
        code=code.replace(b'Reset_Handler:',b'Reset_Handler:\n'+Path('loader/entry_b.inc').read_bytes())
    startup.write_bytes(code+b'\n.thumb_set BL2_Default,Default_Handler\n')
    modules=['state','receiver','usb','boot','screen','panel','probe' if probe else 'monitor']
    if not probe:modules.append('splash')
    if inherit:modules.append('inherit_clock')
    for src in [startup,sysfile,*[Path('loader')/(name+'.c') for name in modules],
                mono/'monocypher.c',mono/'optional/monocypher-ed25519.c']:
        dest=out/(src.name+'.o')
        run(*opts,*flags,'-c',src,'-o',dest)
        objects.append(dest)
    script=out/'boot.ld'
    linker_script(Path(inputs['template']),script,origin=base,length=BASES[0]-BL2)
    elf=out/'boot.elf'
    wrap=['-Wl,--wrap=SystemInit,--wrap=wk_system_clock_config'] if inherit else []
    run(*opts,*wrap,'-T'+str(script),'-Wl,--gc-sections,-Map='+str(out/'boot.map'),
        '--specs=nosys.specs',*objects,inputs['library'],'-lm','-o',elf)
    run(cc[:-3]+'size',elf)
    run(cc[:-3]+'objcopy','-O','binary',elf,out/'boot.bin')
    bl=(out/'boot.bin').read_bytes()
    words=struct.unpack_from('<131I',bl)
    if (not 524<len(bl)<=BASES[0]-BL2 or words[0]!=0x2005fff8 or not words[1] or
        len(set((words[1],words[2],words[15],words[83])))!=4 or
        not all(v==0 or (base<=v<base+len(bl) and v%2) for v in words[1:]) or
        public not in bl or struct.pack('<I',0x0839e000) in bl):
        raise ValueError('BL2 vector, public key or legacy marker check')
    if probe:
        # GC must remove *all* mutating APIs from this executable.
        names={line.split()[-1] for line in sp.check_output([cc[:-3]+'nm',elf],text=True).splitlines() if line.split()}
        forbidden={'slot_write','state_save','receive_frame','choose_image','start','flash_unlock',
                   'flash_sector_erase','flash_word_program','spi_flash_write','spi_flash_sector_erase',
                   'spi_flash_write_enable','usb_receive'}
        if forbidden & names or not {'probe_run','probe_display','app_uid_verify_check','image_valid'}<=names:
            raise ValueError(f'Probe access check: {sorted(forbidden & names)}')
        if entry:
            if names & {'developer_confirm','vTaskStartScheduler','developer_request'}:raise ValueError('PB1 not isolated')
            if inherit and (names & {'wk_system_clock_config','SystemInit','crm_reset'} or
                            not {'__wrap_SystemInit','__wrap_wk_system_clock_config'}<=names):
                raise ValueError('Unexpected clock reset in PB2')
            return bl
        data=bl+b'SOLIS-BL2-P01-V7'
        target=out/'probe-v7.bin'
        target.write_bytes(data+hashlib.sha256(data).digest())
        if target.stat().st_size>BASES[0]-BL2:raise ValueError('Probe crosses into slot A')
        digest=hashlib.sha256(target.read_bytes()).hexdigest()
        (out/'SHA256SUMS').write_text(f'{digest}  {target.name}\n')
        print('BL2 P01 read-only',target,target.stat().st_size,digest)
        return
    outputs=[]
    for i,name in enumerate('AB'):
        data=(OUT/name/'app.bin').read_bytes()
        image=signed(key,i,data)
        key.public_key().verify(image[:64],image[64:])
        target=OUT/('slot-'+name+'.sdev')
        target.write_bytes(image)
        outputs.append(target)
    if standalone:
        target=OUT/'bl2-p02.bin'
        data=bl+b'SOLIS-BL2-P02-V7'
        if len(data)+32>BASES[0]-BL2 or len(data)%4:raise ValueError('P02 bounds')
        target.write_bytes(data+hashlib.sha256(data).digest())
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
    sw = parser.add_mutually_exclusive_group()
    sw.add_argument('--sw1-probe',action='store_true',help='Instrument SW1 only in the signed A/B applications')
    sw.add_argument('--sw1-trace',action='store_true',help='Instrument port read timing and IC freshness in A/B applications')
    sw.add_argument('--sw1-gap',action='store_true',help='Compare SW1 repeated START setup in A/B applications')
    sw.add_argument('--bus-profile',action='store_true',help='Next BL +51 timing observations')
    sw.add_argument('--sw1-guard',action='store_true',help='Next BL +52 bounded SW1 repeated START scheduling experiment')
    sw.add_argument('--sw1-completion',action='store_true',help='Next BL +53 SW1 early STOP handling')
    sw.add_argument('--services',action='store_true',help='Next BL +61, sample-based recording, task profiling and thermal subscriptions')
    sw.add_argument('--bq-paced',action='store_true',help='Next BL +56, independent BQ field intervals')
    sw.add_argument('--bq-deadline',action='store_true',help='Next BL +55 bounded BQ telemetry waits')
    sw.add_argument('--bq-profile',action='store_true',help='Next BL +54 BQ transfer timing')
    sw.add_argument('--scheduled',action='store_true',help='Beta +50 with independent sampling deadlines')
    sw.add_argument('--sw1-sample',action='store_true',help='Compare USB1 telemetry and ADC timing in A/B applications')
    parser.add_argument('--initial',action='store_true',help='Explicitly package BL2+A for a first install')
    parser.add_argument('--standalone',action='store_true',help='P02 bootloader only, pin first A to the accompanying signed image')
    parser.add_argument('--probe',type=Path,metavar='SIGNER.PUB',help='Standalone read-only P01 boot, no APP or private key')
    args=parser.parse_args()
    diagnostic=['--'+k.replace('_','-') for k,v in vars(args).items() if (k.startswith('sw1_') or k in ('scheduled','bus_profile','bq_profile','bq_deadline','bq_paced','services')) and v]
    if diagnostic and (args.probe or args.initial or args.standalone):
        parser.error('SW1 diagnostics are for existing Next BL installations only')
    if args.standalone and (args.probe or args.initial or not args.key):parser.error("P02 requires --key and no other mode")
    if args.probe:
        if args.initial or args.key:parser.error('Probe and signing options are mutually exclusive')
        public=args.probe.read_bytes()
        os.chdir(ROOT)
        if not (OUT/'A/inputs.json').exists():run(sys.executable,'build.py','--power','beta','--dev-slot','A')
        build(None,probe_pub=public)
        sys.exit(0)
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
        run(sys.executable,'build.py','--power','beta','--dev-slot',slot,*diagnostic)
    build(key,args.initial,standalone=args.standalone)
