"""Offline feasibility check only. Relink the existing receiver without changing host.bin."""
import os
from pathlib import Path
import subprocess as sp
import tempfile

from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
import model as m

ROOT = Path(__file__).resolve().parents[1]


def main():
    prefix = os.getenv('CROSS_COMPILE', str(Path.home() /
                       '.platformio/packages/toolchain-riscv32-esp/bin/riscv32-esp-elf-'))
    sdk = ROOT / 'build/EVT/EXAM'
    link = (sdk / 'SRC/Ld/Link.ld').read_text()
    original = 'ORIGIN = 0x00000000, LENGTH = 448K'
    if link.count(original) != 1:
        raise ValueError('Unexpected SDK layout')
    obj = ROOT / 'build/obj'
    objects = [obj / name for name in (
        'startup_CH583.S.o', 'core_riscv.c.o', 'CH58x_adc.c.o', 'CH58x_clk.c.o',
        'CH58x_flash.c.o', 'CH58x_gpio.c.o', 'CH58x_i2c.c.o', 'CH58x_pwr.c.o',
        'CH58x_sys.c.o', 'MCU.c.o', 'RTC.c.o', 'SLEEP.c.o')]
    # Keep non-bootable placement probes out of the directory with flashable binaries.
    images = []
    key = Ed25519PrivateKey.generate()
    uid = b'TESTONLY'
    with tempfile.TemporaryDirectory() as tmp:
        for slot, base in zip('AB', m.BASE):
            script = Path(tmp) / 'probe.ld'
            script.write_text(link.replace(original, f'ORIGIN = {base:#x}, LENGTH = {m.CAPACITY}'))
            sp.run([prefix+'gcc', '-march=rv32imac_zicsr_zifencei', '-mabi=ilp32',
                    '-msmall-data-limit=0', '-nostartfiles', '-T', script, '-Wl,--gc-sections',
                    *objects, ROOT/'build/host.o', '-Wl,--start-group', sdk/'BLE/LIB/LIBCH58xBLE.a',
                    sdk/'SRC/StdPeriphDriver/libISP583.a', '-lc', '-lgcc', '-Wl,--end-group',
                    '-o', 'probe.elf'], cwd=tmp, check=True)
            syms = sp.check_output([prefix+'nm', 'probe.elf'], cwd=tmp, text=True)
            start, = [int(s.split()[0], 16) for s in syms.splitlines() if s.endswith(' T _start')]
            sp.run([prefix+'objcopy', '-O', 'binary', 'probe.elf', 'probe.bin'], cwd=tmp, check=True)
            data = (Path(tmp) / 'probe.bin').read_bytes()
            if start != base or not 0 < len(data) <= m.CAPACITY:
                raise ValueError('Invalid placement')
            print(f'{slot} entry={start:#07x} image={len(data)} free={m.CAPACITY-len(data)} bytes')
            images.append(m.package(key, uid, len(images), len(images)+1, data))
    rx = m.Receiver(key.public_key(), uid, images[0])
    sid = 1
    count = 0
    for op in (m.ENTER, m.OPEN):
        rx.accept(m.frame(op, sid, payload=uid))
    for packet in m.packets(images[1], sid):
        sr = rx.accept(packet)
        m.require(len(sr) == 48 and m.checked(sr[:-4]) == sr)
        count += 1
    rx.accept(m.frame(m.TRY, sid))
    m.require(rx.mode == m.TRIAL and rx.active == 0)
    rx.healthy = True  # model only, these objects have no trial start-up code
    rx.accept(m.frame(m.CONFIRM, sid))
    m.require(rx.active == 1 and rx.version == 2)
    print(f'Model A -> B: {count} header/data packets, simulated confirmation OK')


if __name__ == '__main__':
    main()
