"""Build one resident PD300 BL offline. Requires only the APP verification public key."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess as sp
import sys
import xml.etree.ElementTree as ET

from elftools.elf.elffile import ELFFile

HERE = Path(__file__).resolve().parent
SRC = HERE/'src'
FW = HERE.parent/'firmware'
sys.path.insert(0, str(FW))
from mono_source import crypto
from power_dependency import beta_library
from prepare import linker_script
from src.glyphs import generate

IMAGE = 'Next-BL-U02-08001000.bin'
START, VECTOR, END = 0x08001000, 0x08002000, 0x08020000
PAGE = 4096
ERASED = b'\xff'*PAGE
CPU = ['-mcpu=cortex-m4', '-mthumb', '-mfloat-abi=hard', '-mfpu=fpv4-sp-d16']
if not __debug__:
    raise RuntimeError('Build verification requires Python assertions')


def once(data, a, b):
    if data.count(a) != 1:
        raise ValueError(f'Unexpected SDK input at {a!r}')
    return data.replace(a, b)


def startup(directory, system, out):
    # Only SysTick and OTGFS1 are live interrupts. All other handlers park.
    code = (directory/'startup_at32f435_437.s').read_bytes()
    def irq(match):
        if match[2] in (b'Reset_Handler', b'SysTick_Handler', b'OTGFS1_IRQHandler'):
            return match[0]
        return match[1]+b'BL2_Default'
    code = re.sub(rb'(?m)^([ \t]*\.word[ \t]+)(\w+Handler)\b', irq, code)
    anchor = b'Reset_Handler:'
    code = once(code, anchor, anchor+b'\n'+(SRC/'reset.inc').read_bytes())
    (out/'vectors.s').write_bytes(code+b'\n.thumb_set BL2_Default,Default_Handler\n')
    raw, count = re.subn(rb'(#define VECT_TAB_OFFSET[ \t]+)0x0\b',
                         lambda m: m[1]+b'0x2000', system.read_bytes())
    assert count == 1
    (out/'startup.c').write_bytes(raw)
    script = out/'boot.ld'
    linker_script(directory/'linker/AT32F435xM_FLASH.ld', script, origin=VECTOR, length=END-VECTOR)
    ld = once(script.read_text(), 'FLASH (rx)', 'FIXED (rx) : ORIGIN = 0x08001000, LENGTH = 4K\nFLASH (rx)')
    ld = once(ld, '  .isr_vector :', '  .compat : { KEEP(*(.compat)) } >FIXED\n  .isr_vector :')
    ld = once(ld, 'KEEP(*(.isr_vector))', 'KEEP(*(.isr_vector))\n    . = ALIGN(8);')
    ld = once(ld, '  .rodata :', '  .rodata 0x08012000 :')
    script.write_text(ld+'\nASSERT(_etext <= 0x08010000, "U02 text exceeds sector 15")\n'
                      'ASSERT((Reset_Handler & ~1) == 0x08002210, "U02 entry moved")\n')


def digest_words(block):
    assert len(block) == 0xe000
    return struct.pack('<8I', *struct.unpack('>8I', hashlib.sha256(block).digest()))


def validate(image, public):
    # These six sites constitute the ABI of the retained, write-protected S0.
    fixed = bytearray(ERASED)
    for offset in (0xbe8, 0xbec, 0xbf0, 0xc00, 0xcec):
        fixed[offset:offset+2] = b'\xfe\xe7'
    fixed[0xc34:0xc38] = bytes.fromhex('00f0ecba')  # b.w 0x08002210
    assert len(image) == END-START and image[:PAGE] == fixed
    text, constants = image[PAGE:0xf000], image[0x11000:]
    seals = digest_words(text)+digest_words(constants)
    assert image[0xf000:0x11000] == seals.ljust(2*PAGE, b'\xff')
    vectors = struct.unpack_from('<131I', text)
    assert vectors[:2] == (0x2005fff8, 0x08002211)
    assert all(not v or (v & 1 and VECTOR+524 <= v < 0x08010000) for v in vectors[1:])
    assert {i for i, v in enumerate(vectors) if v and v != vectors[2]} == {0, 1, 15, 83}
    assert len(public) == 32 and public in constants
    assert b'SMU2' in image and b'SOLIS U02' in image and 'Next BL U02'.encode('utf-16le') in image
    assert not any(x in image for x in (b'SMU1', b'UD01', b'SOLIS U01', b'SOLIS-BL2-P02-V7',
                                       struct.pack('<I', 0x0839e000)))


def seal(elf, raw, public):
    with elf.open('rb') as stream:
        obj = ELFFile(stream)
        names = {s.name:s['st_value'] for s in obj.get_section_by_name('.symtab').iter_symbols() if s.name}
        for seg in obj.iter_segments():
            if seg['p_type'] == 'PT_LOAD' and seg['p_filesz']:
                off = seg['p_paddr']-START
                assert 0 <= off and raw[off:off+seg['p_filesz']] == seg.data()
    assert names['ed90_call'] == 0x08001c35 and names['Reset_Handler'] == 0x08002211
    assert names['g_pfnVectors'] == VECTOR and names['_ebss'] < 0x20050000
    assert {'u02_early', 'stop_integrity', 'cold_hold', 'u_capture', 'u_handoff', 'app_uid_verify_check',
            'menu_run', 'board_draw', 'touch_read', 'bot_out', 'u_check', 'msc_disk_read', 'msc_disk_write',
            'receive_frame', 'image_valid', 'slot_write', 'start'} <= names.keys()
    assert not names.keys() & {'first_available', 'first_storage_empty', 'developer_request', 'decision',
                               'choose_once', 'stock_next', 'guard_check', 'guard_handoff', 'ed_poll',
                               'vTaskStartScheduler', 'spi_flash_chip_erase', 'flash_user_system_data_erase',
                               'flash_access_protection_enable'}
    assert len(raw) <= END-START and raw[0xf000:0x11000] == 2*ERASED
    image = raw.ljust(END-START, b'\xff')
    seals = digest_words(image[PAGE:0xf000])+digest_words(image[0x11000:])
    image = image[:0xf000]+seals+image[0xf040:]
    validate(image, public)
    return image


def build(out, public, serial):
    if not re.fullmatch('[0-9A-F]{12}',serial):
        raise ValueError('Expected the board’s 12-digit USB serial for the SCSI inquiry page')
    if len(public) != 32 or public == bytes(32):
        raise ValueError('Expected a raw 32-byte Ed25519 public key')
    out = out.resolve()
    out.mkdir(parents=True, exist_ok=False)
    sdk = Path(os.getenv('SOLIS_SDK', Path.home()/'Downloads/LBDZ_300W_APP_OpenPt')).expanduser().resolve()
    mdk = sdk/'LBDZ_APP_300W/mdk_v5'
    project, = mdk.glob('*.uvprojx')
    xml = ET.parse(project)
    def path(value):
        return (mdk/value.replace('\\', '/')).resolve()
    cc = shutil.which('arm-none-eabi-gcc') or str(next(
        (HERE.parents[1]/'build').glob('arm-gnu-*/bin/arm-none-eabi-gcc'), ''))
    if not cc:
        raise ValueError('Add Arm GNU Toolchain 14.2.Rel1 to PATH')
    mono = crypto()
    library = beta_library(FW/'deps/power-core-services', mdk.parent/'api', cc[:-3], True, True, True, True)
    inc = [path(s) for s in max((e.text or '' for e in xml.iter('IncludePath')), key=len).split(';')]
    msc, = [d for d in inc if d.parts[-2:] == ('usbd_class', 'msc')]
    definitions = xml.find('.//Define').text.split(',')
    assert set(definitions) == {'AT32F435ZMT7','USE_STDPERIPH_DRIVER','AT_START_F435_V1'}
    flags = ['-I'+str(d) for d in [*inc, FW/'loader', mono, mono/'optional', out, SRC]]
    flags += ['-D'+s for s in definitions]
    flags += ['-Os', '-ffunction-sections', '-fdata-sections', '-fshort-enums', '-fshort-wchar',
              '-fno-strict-aliasing', '-fcommon', '-Werror=implicit-function-declaration']
    vendor = [path(v.text) for v in xml.iter('FilePath') if v.text.lower().endswith('.c')]
    system, = [p for p in vendor if p.name == 'system_at32f435_437.c']
    startup(sdk/'libraries/cmsis/cm4/device_support/startup/gcc', system, out)
    generate(out)
    (out/'board_serial.h').write_text(f'#define BL_SCSI_SERIAL "{serial}"\n')
    (out/'signer.h').write_text('static const unsigned char signer[32] __attribute__((aligned(4)))={'+
                                 ','.join(map(str,public))+'};\n')
    sources = [p for p in vendor if (p.name.startswith('at32f435_437_') and not p.name.endswith('_int.c'))
               or p.name in ('usb_core.c','usbd_core.c','usbd_int.c','usbd_sdr.c','cdc_msc_desc.c')]
    sources += [out/'vectors.s', out/'startup.c', SRC/'screen.c', SRC/'boot.c', SRC/'usb.c']
    sources += [FW/'loader'/(unit+'.c') for unit in ('state','receiver','panel','monitor','splash')]
    sources += [SRC/(unit+'.c') for unit in ('cold_key','recovery','input','session','touch','volume')]
    sources += [mono/'monocypher.c', mono/'optional/monocypher-ed25519.c', msc/'msc_desc.c',
                SRC/'bot.c', SRC/'disk_source.c', SRC/'package.c', SRC/'entry.S', SRC/'reset.c']
    assert len(sources) == len({p.name for p in sources})
    def run(*args):
        r = sp.run([cc, *CPU, *args], capture_output=True, text=True)
        if r.returncode:
            raise RuntimeError(r.stderr[-2800:])
        return r.stderr
    def compile_unit(source):
        obj = out/(source.name+'.o')
        return obj, run(*flags, '-c', source, '-o', obj)
    with ThreadPoolExecutor(6) as pool:
        objects, diagnostics = zip(*pool.map(compile_unit, sources))
    elf = out/'boot.elf'
    log = run('-T'+str(out/'boot.ld'), '-Wl,--gc-sections,-Map='+str(out/'boot.map'),
              '--specs=nosys.specs', *objects, library, '-lm', '-o', elf)
    (out/'compiler.log').write_text(''.join(diagnostics)+log)
    raw = out/'unsealed.raw'
    sp.run([cc[:-3]+'objcopy', '-O', 'binary', '--gap-fill=0xff', elf, raw], check=True)
    image = seal(elf, raw.read_bytes(), public)
    raw.unlink()
    (out/IMAGE).write_bytes(image)
    (out/'signer.pub').write_bytes(public)
    (out/'SHA256SUMS').write_text(''.join(
        f'{hashlib.sha256((out/name).read_bytes()).hexdigest()}  {name}\n' for name in (IMAGE, 'signer.pub')))
    print(IMAGE, len(image), hashlib.sha256(image).hexdigest())
    return image


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', required=True, help='12 uppercase hex digits, for SCSI INQUIRY only')
    parser.add_argument('--public-key', type=Path, required=True, help='32-byte raw signer.pub')
    parser.add_argument('--out', type=Path, required=True, help='New build directory')
    parser.add_argument('--compare', type=Path, help='Require byte equality with an archived BL')
    args = parser.parse_args()
    data = build(args.out, args.public_key.read_bytes(), args.serial)
    if args.compare:
        if data != args.compare.read_bytes():
            raise SystemExit('BL differs from reference')
        print('Reference matches byte for byte')
