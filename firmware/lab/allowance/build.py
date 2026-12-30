"""Build a single offline HTML file from the Solis meter and its LVGL panel.

Requires Python 3.12 with Pillow, LVGL v8.3.10 and Zig 0.13.0.
The compiler and LVGL tree are local inputs. No SDK, board or network needed.
"""
import argparse
import base64
from concurrent.futures import ThreadPoolExecutor
import hashlib
from html import escape
import json
import os
from pathlib import Path
import re
import subprocess as sp
import sys

lab = Path(__file__).resolve().parent
fw = lab.parents[1]
src = fw / 'src' / 'ui' / 'meter'
sys.path.insert(0, str(fw / 'fonts'))
import panel


def make_headers(dest):
    # Use the firmware font builder, with only this screen's strings. No stock
    # icon fonts are needed here. A missing glyph should fail the build.
    ui = (src / 'allowance.inc').read_text(encoding='utf-8')
    latin = set(map(chr, range(32, 127))) | {'·'}
    chars = sorted(latin | {c for c in ui if ord(c) > 255})
    digits = sorted(set(' 0123456789.-%WAaVhms:°+/→'))
    parts = [panel.character_map('lab', chars)]
    parts.extend(panel.face(size, chars, 'lab') for size in (14, 16, 20))
    parts.extend([panel.character_map('values', digits), panel.face(24, digits, 'values')])
    font = ''.join(parts).replace('.fallback=&lv_font_montserrat_16', '.fallback=NULL')
    (dest / 'lab_font.h').write_text(font, encoding='utf-8')
    # Read the original palette roles without pulling in board headers.
    solis = (fw / 'src' / 'solis.h').read_text(encoding='utf-8')
    roles = re.search(r'enum \{ PAPER,.*?COUNT \};', solis)
    if not roles:
        raise ValueError('The Solis palette has changed')
    (dest / 'roles.h').write_text(roles[0] + '\n', encoding='utf-8')


def compile_panel(zig, lib, out):
    opts = [zig, 'cc', '-target', 'wasm32-wasi', '-Oz', '-std=c11',
            '-DLV_CONF_INCLUDE_SIMPLE', '-DSOLIS_PORT_ALLOWANCE', '-DENERGY_TEST', '-DNDEBUG',
            *['-I' + str(d) for d in (lab, lib, src, fw / 'service', out)]]
    dirs = ('core', 'draw', 'draw/sw', 'font', 'hal', 'misc', 'widgets', 'extra')
    files = [p for part in dirs for p in sorted((lib / 'src' / part).glob('*.c'))
             if part != 'font' or p.name in ('lv_font.c', 'lv_font_fmt_txt.c')]
    if len({p.stem for p in files}) != len(files):
        raise ValueError('LVGL object filename collision')
    # Only reuse LVGL objects when the flags, configuration and headers match.
    digest = hashlib.sha256(repr(opts).encode())
    for path in [lab / 'lv_conf.h', lib / 'lvgl.h', *sorted((lib / 'src').rglob('*.h'))]:
        digest.update(path.read_bytes())
    cache = out / 'objects'
    cache.mkdir(exist_ok=True)
    stamp = cache / 'config'
    fresh = stamp.is_file() and stamp.read_text() == digest.hexdigest()

    def compile_lv(path):
        obj = cache / (path.stem + '.o')
        if not fresh or not obj.exists() or obj.stat().st_mtime_ns < path.stat().st_mtime_ns:
            sp.run([*opts, '-c', path, '-o', obj], check=True)
        return obj

    if not fresh:
        stamp.unlink(missing_ok=True)
    with ThreadPoolExecutor(min(6, os.cpu_count() or 1)) as pool:
        objects = list(pool.map(compile_lv, files))
    stamp.write_text(digest.hexdigest())
    for path in [lab / 'host.c', fw / 'service' / 'energy_log.c', fw / 'service' / 'port_allowance.c']:
        obj = cache / (path.stem + '.o')
        sp.run([*opts, '-Wall', '-Wextra', '-Werror', '-c', path, '-o', obj], check=True)
        objects.append(obj)
    wasm = out / 'allowance.wasm'
    sp.run([zig, 'cc', '-target', 'wasm32-wasi', '-Oz', '-mexec-model=reactor',
            '-Wl,--strip-all', '-Wl,--gc-sections', '-Wl,-z,stack-size=131072',
            *objects, '-o', wasm], check=True)
    code = wasm.read_bytes()
    if b'wasi_snapshot_preview1' in code:
        raise ValueError('Unexpected WASI imports. Check the Zig version and link options.')
    return code


def notices(lib, zig_dir):
    wasi = zig_dir / 'libc' / 'wasi'
    files = {
        'Solis 300W': fw.parent / 'LICENSE',
        'LVGL v8.3.10': lib / 'LICENCE.txt',
        'SolisCJK · Noto': fw / 'fonts' / 'Noto-OFL.txt',
        'SolisDigits · Inter': fw / 'fonts' / 'Inter-OFL.txt',
        'Zig': zig_dir.parent / 'LICENSE',
        'wasi-libc': wasi / 'LICENSE',
        'wasi-libc · MIT': wasi / 'LICENSE-MIT',
        'musl': wasi / 'libc-top-half' / 'musl' / 'COPYRIGHT',
        'CloudABI': wasi / 'libc-bottom-half' / 'cloudlibc' / 'LICENSE',
    }
    parts = [name + '\n' + path.read_text(encoding='utf-8') for name, path in files.items()]
    misc = lib / 'src' / 'misc'
    tlsf = (misc / 'lv_tlsf.h').read_text(encoding='utf-8')
    parts.append(tlsf[tlsf.index('/*'):tlsf.index('*/') + 2])
    parts.append((misc / 'lv_printf.c').read_text(encoding='utf-8').split('// \\brief')[0])
    return '\n\n'.join(parts)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--lvgl', type=Path, required=True)
    parser.add_argument('--zig', default='zig')
    parser.add_argument('--out', type=Path, default=fw / 'build' / 'allowance')
    args = parser.parse_args()
    lib = args.lvgl.resolve()
    header = lib / 'lvgl.h'
    if not header.is_file():
        parser.error('Point --lvgl at an LVGL v8.3.10 checkout')
    version = [re.search(r'#define\s+LVGL_VERSION_' + part + r'\s+(\d+)', header.read_text())
               for part in ('MAJOR', 'MINOR', 'PATCH')]
    if not all(version) or [int(match[1]) for match in version] != [8, 3, 10]:
        parser.error('Use LVGL v8.3.10')
    if sp.check_output([args.zig, 'version'], text=True).strip() != '0.13.0':
        parser.error('Use Zig 0.13.0')
    zig_dir = Path(json.loads(sp.check_output([args.zig, 'env']))['lib_dir'])
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    make_headers(out)
    code = compile_panel(args.zig, lib, out)
    template = (lab / 'lab.html').read_text(encoding='utf-8')
    if template.count('@@WASM@@') != 1 or template.count('@@LICENSES@@') != 1:
        raise ValueError('Unexpected HTML template')
    html = template.replace('@@WASM@@', base64.b64encode(code).decode('ascii'))
    html = html.replace('@@LICENSES@@', escape(notices(lib, zig_dir)))
    dest = out / 'index.html'
    dest.write_bytes(html.encode('utf-8'))
    print(dest, dest.stat().st_size, 'bytes')


if __name__ == '__main__':
    main()
