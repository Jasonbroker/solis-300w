"""Prepare GNU linker inputs from the local OpenPt SDK. The SDK stays read-only."""
import hashlib
import io
import re
import subprocess
from elftools.elf.elffile import ELFFile


def linker_script(source, target, *, origin=0x08020000, length=3568*1024):
    text = source.read_text()
    # Use the V7 application slot and include both ARMCC and GCC section names.
    for old, new in [
        ('_estack = 0x20060000;', '_estack = 0x2005FFF8;'),
        ('_Min_Stack_Size = 0x400;', '_Min_Stack_Size = 0x800;'),
        ('0x08000000, LENGTH = 4032K', f'0x{origin:08x}, LENGTH = {length//1024}K'),
        ('*(.text)', 'KEEP(*(.text.Reset_Handler))\n    *(.text)'),
        ('*(.text*)', '*(.text*)\n    *(i.* .rev16_text .revsh_text .rrx_text)'),
        ('*(.rodata*)', '*(.rodata*)\n    KEEP(*(.solis_id))\n    *(.constdata)'),
    ]:
        if text.count(old) != 1:
            raise ValueError(f'Unexpected SDK linker script at {old}')
        text = text.replace(old, new)
    # Initializer tables are read directly from flash. GCC marks the
    # inputs writable by default, which would make the code segment RWX.
    for section in ('.preinit_array', '.init_array', '.fini_array'):
        text, count = re.subn(r'(?m)^([ \t]*' + re.escape(section) + r')[ \t]*:',
                              r'\1 (READONLY) :', text)
        if count != 1:
            raise ValueError(f'Unexpected SDK array section {section}')
    start = text.index('/* Remove information from the standard libraries */')
    end = text.index('.ARM.attributes 0', start)
    target.write_text(text[:start] + text[end:])


def power_archive(source, out, ar):
    data = source.read_bytes()
    if hashlib.sha256(data).hexdigest() != '54cee10b4c4cbe791ce1559d99c7c3cbf6e3f957f154b285ca12d248a4882e60':
        raise ValueError('Unknown power_mgr.lib; use the supported OpenPt SDK')
    objects = []
    offset = 8
    while offset < len(data):
        size = int(data[offset+48:offset+58])
        obj = bytearray(data[offset+60:offset+60+size])
        offset += 60 + size + size % 2
        if not obj.startswith(b'\x7fELF'):
            continue
        # GNU ld rejects ARMCC's local BuildAttributes after the local symbol
        # boundary. Change only those absolute metadata symbols to weak binding.
        symbols = ELFFile(io.BytesIO(obj)).get_section_by_name('.symtab')
        for j, symbol in enumerate(symbols.iter_symbols()):
            if j >= symbols['sh_info'] and symbol['st_info']['bind'] == 'STB_LOCAL':
                if not (symbol.name.startswith('BuildAttributes$$') and
                        symbol['st_shndx'] == 'SHN_ABS' and symbol['st_value'] == 0):
                    raise ValueError('Unexpected local symbol')
                obj[symbols['sh_offset'] + j * symbols['sh_entsize'] + 12] |= 0x20
        path = out / f'{offset}.o'
        path.write_bytes(obj)
        objects.append(path)
    target = out / 'power.a'
    target.unlink(missing_ok=True)
    subprocess.run([ar, 'rcs', target, *objects], check=True)
