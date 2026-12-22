"""Exercise the signed PD300 app against CH582 scan and telemetry fixtures."""
import argparse
import binascii
from pathlib import Path
import struct
import subprocess
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP,
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
from test_arm_start import trace
from test_panel import execute, put, EXIT

REGS = UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3
DATA = 0x2005b000
# Measured LABMS packets converted by test_lian.cpp using a synthetic BLE address.
REPORT = bytes.fromhex('4c410103030102030405060094b10504613dc6000000000000259503e80be1'
                       '0f6e0f6d0f7e0f6d000000000be00bdd002f')
ID = REPORT[4:14]


def packet(data):
    return data + struct.pack('>H', binascii.crc_hqx(data, 0))


def check(slot, report=REPORT):
    u, s = trace(slot)
    u.reg_write(UC_ARM_REG_SP, 0x2005e000)
    u.mem_map(0x40026000, 4096)
    u.mem_map(0xe0001000, 4096)
    put(u, s['uxCriticalNesting'], 0)
    requested = []
    jobs = []
    replies = []
    scan = packet((b'LS\1\1' + ID + bytes([200])).ljust(48, b'\0'))

    def bus(cpu, pc, length, write):
        addr, reg, buf, n = [cpu.reg_read(r) for r in REGS]
        assert addr == 0x58
        if write:
            data = bytes(cpu.mem_read(buf, n))
            if reg == 0xa7:
                assert n == 30 and packet(data[:28]) == data
                assert data[:10] == ID
                if data[15]==255:
                    assert data[14]==1 and data[16:28]==bytes(8)+bytes([255])*4
                else:
                    assert data[14:28]==struct.pack('>BBII4B',0,6,5,6,1,2,3,4)
                jobs.append(data)
                values=bytes(range(32)) if data[15]==255 else bytes(13)+bytes([6])+bytes(18)
                reply = packet(data[:15]+bytes([2])+values)
                replies.extend([packet(bytes(15)+reply[15:48]), reply[:47]+bytes(3), reply])
            else:
                assert reg == 0xa3 and n == 12 and packet(data[:10]) == data
                requested.append(data[:10])
        elif reg == 0xa8:
            assert n == 50
            cpu.mem_write(buf, replies.pop(0))
        else:
            response = scan if not any(requested[-1]) else report
            assert (reg, n) == ((0xa2, 50) if response is scan else (0xa1, 49))
            cpu.mem_write(buf, response)
            # I2C completion is later than the tick at bt_poll entry.
            tick = int.from_bytes(cpu.mem_read(s['xTickCount'],4), 'little')
            put(cpu,s['xTickCount'],tick+2)
        cpu.reg_write(UC_ARM_REG_R0, 0)
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    for write, name in enumerate(('I2C2_ReadBytes', 'I2C2_WriteBytes')):
        pc = s[name] & ~1
        u.hook_add(UC_HOOK_CODE, bus, write, begin=pc, end=pc)
    u.ctl_flush_tb()

    def call(name, *args):
        for reg, val in zip(REGS, args):
            u.reg_write(reg, val)
        u.reg_write(UC_ARM_REG_LR, EXIT | 1)
        execute(u, s['bt_' + name])

    # Deliberately disagree with the 4S telemetry. A discovered / saved
    # radio must never be able to silently change a converter profile.
    settings=s['g_sys_config']+4
    profile=bytes([0,0,3])
    u.mem_write(settings,profile)
    call('set_mode', 1)
    call('poll')
    call('copy', DATA)
    assert requested == [bytes(10)] and u.mem_read(DATA+10, 2) == bytes([5, 1])
    call('select', *struct.unpack('<3I', ID + bytes(2)))
    call('poll')
    call('copy', DATA)
    assert requested[-1] == ID and u.mem_read(DATA, 15) == ID + bytes([3, 0, 5, 4, 97])
    # bms_info has four 11-byte scan entries after the first 15 bytes, then alignment.
    assert struct.unpack('<11H2xIi', u.mem_read(DATA+60, 32)) == (
        15814, 3950, 3949, 3966, 3949, 0, 0, 3041, 1000, 3040, 3037, 9621, 0)
    call('remember')
    assert u.mem_read(settings,3)==profile and not u.mem_read(s['g_sw6306_config_dirty'],1)[0]
    call('saved', DATA)
    assert u.mem_read(DATA, 10) == ID
    if slot is not None:
        def debug():
            call('la_debug',1)
            return bytes(u.mem_read(u.reg_read(UC_ARM_REG_R0),36))
        assert debug()==bytes(36)
        for _ in range(3):
            call('poll')
            assert debug()==bytes(36)
        call('poll')
        assert len(jobs)==1 and not replies
        assert debug()==bytes([2])+packet(bytes([2])+bytes(range(32)))
    # Exercise the GUI command ABI on the actual ARM image. The bus hook
    # supplies the replies and counts sends, including cancelled drafts.
    u.mem_write(DATA,ID)
    u.mem_write(DATA+12,bytes([1,2,3,4]))
    sp=u.reg_read(UC_ARM_REG_SP)
    u.mem_write(sp,struct.pack('<II',6,DATA+12))
    call('la_start',DATA,0,0,4)
    assert not u.reg_read(UC_ARM_REG_R0)  # profile disagrees with live cells
    before=len(jobs)
    call('la_start',DATA,0,6,5)
    assert u.reg_read(UC_ARM_REG_R0)
    call('la_cancel')
    call('poll')
    assert len(jobs)==before
    call('la_start',DATA,0,6,5)
    assert u.reg_read(UC_ARM_REG_R0)
    for expected in (1,1,1,2):
        call('poll')
        call('la_result',DATA+32)
        assert u.reg_read(UC_ARM_REG_R0)==expected
    assert u.mem_read(DATA+44,2)==bytes([0,6])
    assert len(jobs)==before+1 and not replies
    for tick in (1000, 2000, 2400):
        put(u, s['xTickCount'], tick)
        call('poll')
    call('copy', DATA)
    assert not any(u.mem_read(DATA, 15))  # repeated seq never makes data fresh
    call('set_mode', 0)
    count = len(requested)
    call('poll')
    assert len(requested) == count
    call('set_mode', 1)
    call('poll')
    assert requested[-1] == ID and len(requested) == count+1
    assert u.mem_read(settings,3)==profile and not u.mem_read(s['g_sw6306_config_dirty'],1)[0]
    print('factory' if slot is None else 'AB'[slot], 'scan, CRC, selection, 49-byte telemetry, stale expiry, wired stop and resume OK')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ch582', action='store_true', help='Generate the report with the receiver codec')
    args = parser.parse_args()
    report = REPORT
    if args.ch582:
        bridge = Path(__file__).resolve().parents[1] / 'ch582'
        subprocess.run([str(bridge / 'test.sh')], check=True)
        report = (bridge / 'build/lian-frame.bin').read_bytes()
        assert report == REPORT, 'CH582 report differs from the +72 fixture'
    check(1, report)
