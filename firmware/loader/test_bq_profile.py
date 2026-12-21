"""Exercise the +54 ARM callbacks, linked gauge poll and USB snapshot decoder."""
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import struct
import sys

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
                               UC_ARM_REG_R1, UC_ARM_REG_R3, UC_ARM_REG_SP)
import startup
from test_arm_start import out, trace
from test_panel import execute, put, word, EXIT


def word_frame(reg, value=60):
    lo, hi = struct.pack('<H', value & 0xffff)
    crc = 0
    for b in (0x16, reg, 0x17, lo, hi):
        crc ^= b
        for _ in range(8):
            crc = ((crc << 1) ^ (7 if crc & 0x80 else 0)) & 255
    return bytes((lo, hi, crc))


def check(slot, loader):
    u, app = trace(slot, loader)
    dwt = 0xe0001004
    u.mem_map(0xe0001000, 4096)
    u.mem_map(0x1ffff000, 4096)  # Empty simulated system memory
    u.mem_map(0xe0042000, 4096)  # Device registers
    u.mem_map(0x40002000, 4096)  # ERTC
    u.mem_map(0x40007000, 4096)  # PWC
    u.reg_write(UC_ARM_REG_SP, 0x2005e000)
    put(u, app['task_i2c_hw2_handle'], 2)
    put(u, app['task_i2c_hw3_handle'], 3)

    def call(name, a=0, b=0):
        u.reg_write(UC_ARM_REG_R0, a)
        u.reg_write(UC_ARM_REG_R1, b)
        u.reg_write(UC_ARM_REG_LR, EXIT | 1)
        execute(u, app[name])
        return u.reg_read(UC_ARM_REG_R0)

    def at(us):
        put(u, dwt, (0xffff0000 + 288*us) & 0xffffffff)
        put(u, app['xTickCount'], (0xfffffffe + us//1000) & 0xffffffff)

    def page(i):
        return struct.unpack('<16I', u.mem_read(call('startup_page', i), 64))

    def event(us, kind, value=0):
        at(us)
        call('solis_bq_trace', kind, value)

    at(0)
    call('bus_switch', 2)
    event(0, 1, 0x10)  # A request outside the SBS scope
    call('bus_begin', 7)
    event(500, 1, 0x0d)
    event(600, 3)
    at(1000)
    call('bus_switch', 3)
    event(1100, 1, 0x10)  # Another task cannot pollute the active row
    at(3001000)
    call('bus_switch', 2)
    event(4000500, 4, 18)
    event(4001500, 5, 18)
    event(4001501, 6)  # A transport error is not a second short frame
    event(4002000, 1, 0x0f)
    event(4002500, 3, 17)  # Setup failed, no DMA wait
    event(4003000, 5, 17)
    at(4004000)
    call('bus_end', 7)
    assert page(43)[:7] == (2,1,0,1,4004000,1004000,3), page(43)
    assert page(29) == (1,1,0,4001000,1001000,4001000,1001000,1,18,
                        100,4000000,4001000,100,1000000,1001000,1), page(29)
    assert page(30)[8:15] == (17,500,500,1000,500,500,1000)
    assert not any(page(31))

    # Real Power Core routines from bq40z80_poll to I2C2_Read/WriteBytes.
    # Model only the SDK transfer and completion. Keep the original wire order.
    ops = []
    now = 4100000
    faulty = False

    def sdk(cpu, pc, size, name):
        nonlocal now
        if name == '__wrap_i2c_wait_end':
            now += 200
        else:
            reg = cpu.reg_read(UC_ARM_REG_R3)
            sp = cpu.reg_read(UC_ARM_REG_SP)
            buf, length = word(cpu, sp), word(cpu, sp+4)
            if name == 'i2c_memory_write_dma':
                assert reg == 0 and length == 2
                ops.append(cpu.mem_read(buf, 1)[0])
            else:
                ops.append(reg)
                if reg != 0x44:
                    data = word_frame(reg)
                    if faulty and reg == 0x4f:
                        data = data[:2]+bytes([data[2]^1])
                else:
                    data = bytes((length-1, ops[-2], int(faulty))) + bytes(length-3)
                assert len(data) == length
                cpu.mem_write(buf, data)
            now += 100
        at(now)
        cpu.reg_write(UC_ARM_REG_R0, 0)
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    for name in ('__wrap_i2c_memory_read_dma', 'i2c_memory_write_dma', '__wrap_i2c_wait_end'):
        addr = app[name] & ~1
        u.hook_add(UC_HOOK_CODE, sdk, begin=addr, end=addr, user_data=name)
    u.mem_write(app['g_bq40z80_online'], b'\1')
    paced = 'solis_bq_operation' in app
    for faulty in (False, True):
        ops.clear()
        at(now)
        if not faulty:
            call('bq40z80_request_cells')
        elif paced:
            # Advance to a poll on which the five-minute fields are due.
            now += 301000000
            at(now)
        call('bus_begin', 7)
        call('bq40z80_poll')
        call('bus_end', 7)
        expected = [13,15,16,23,18,19,10,79,84,68]
        if paced:
            expected = [10,13,15,16,23,18,19,79,84,68]
        assert ops == expected + ([] if faulty else [113,68,123,68]), ops
    assert page(43)[:7] == (6,3,0,1,4004000,1004000,3), page(43)
    assert page(43)[9:15] == (1,1,0,0,1,1), page(43)
    for i in range(14):
        assert page(29+i)[:3] == (3 if i<2 else 2 if i<10 else 1, int(i<2), int(i in (7,9))), page(29+i)
    # Force a snapshot boundary between USB reads. No mixed output.
    reads = 0

    def snapshot(k):
        nonlocal reads
        reads += 1
        return (4,)*16 if reads == 1 else page(k+9)

    report = StringIO()
    with redirect_stdout(report):
        startup.bq_report(snapshot)
        startup.bq_report(lambda _: (1,)*16)
    output = report.getvalue()
    assert reads == 32 and '离核 3000.000' in output and 'I²C 返回 18' in output, output
    assert '传输外（含处理及计时取整） 2.000' in output and '已舍弃' in output
    # Never report a plausible but wrapped interval for a stalled bus.
    call('bus_begin', 7)
    at(now+16000000)
    call('bus_end', 7)
    assert page(43)[:3] == (8,3,1)
    assert page(22)[8] == 3 and page(22)[15] == 1
    print('AB'[slot], 'BQ 10/14 transfers, PEC/header, 4 s stall, error cleanup, wrap and snapshot OK')


if __name__ == '__main__':
    for slot in range(2):
        check(slot, Path(sys.argv[1]) if len(sys.argv)>1 else out)
