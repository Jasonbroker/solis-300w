"""Run the +55 SDK paths on both linked ARM images with synthetic MMIO."""
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import struct
import sys

from unicorn import UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1,
                               UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP)

import startup
from test_arm_start import out, trace
from test_panel import EXIT, put, word
from test_sw1_guard import BUF, DWT, H, I2C2, RX, STOCK


def check(slot, loader):
    u, app = trace(slot, loader)
    for base in (0x40005000, 0xe0001000, 0x40020000):
        u.mem_map(base, 4096)
    sp = 0x2005e000
    u.reg_write(UC_ARM_REG_SP, sp)
    put(u, app['task_i2c_hw2_handle'], 2)
    put(u, app['task_i2c_hw3_handle'], 3)
    put(u, app['xTickCount'], 11000)

    def call(name, *args):
        for reg, arg in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args):
            u.reg_write(reg, arg)
        for i, arg in enumerate(args[4:]):
            put(u, sp+4*i, arg)
        u.reg_write(UC_ARM_REG_LR, EXIT | 1)
        u.emu_start(app[name] | 1, EXIT, count=100000)
        assert u.reg_read(UC_ARM_REG_PC) == EXIT, name
        return u.reg_read(UC_ARM_REG_R0)

    services="acquisition_init" in app
    def page(i=35):
        if services and i==35:i=38
        return struct.unpack('<16I', u.mem_read(call('startup_page', i+9), 64))

    def at(us):
        put(u, DWT, (0xffff0000 + 288*us) & 0xffffffff)  # include wrap

    def run(flags, expect, *, t=350, pre=2, begin=0, budget=0xfffff, write=False,
            dma=None, cause=0, scope=True, address=0x16, owner=2, detail=False, mac=False):
        before = page()
        reply=mac and not write
        at(begin if reply else 0)
        call('bus_switch', 2)
        reg = 0 if write else 0x44 if reply else 0x18 if detail else 0x12
        if scope:
            if not reply:call('bus_begin', 7)
            if write:
                call('solis_bq_trace', 9, 0x51 if mac else 0x54)
            call('solis_bq_trace', 2 if write else 1, reg)
        call('bus_switch', owner)
        u.mem_write(H, struct.pack('<8I', I2C2, BUF, 3, 5, 0, 0, RX-20, RX))
        put(u, I2C2, 1)
        put(u, I2C2+4, 0)
        put(u, I2C2+16, STOCK)
        put(u, I2C2+24, pre)
        starts = []
        polls = []
        sent = False

        def start(cpu, access, addr, size, value, data):
            if value & 0x2000:
                starts.append('read' if value & 0x400 else 'write')

        def tx(cpu, access, addr, size, value, data):
            nonlocal sent
            assert value == reg
            sent = True
            at(t)
            put(cpu, I2C2+24, flags)

        def poll(*_):
            if sent:
                polls.append(1)

        hooks = [u.hook_add(UC_HOOK_MEM_WRITE, start, begin=I2C2+4, end=I2C2+4),
                 u.hook_add(UC_HOOK_MEM_WRITE, tx, begin=I2C2+40, end=I2C2+40),
                 u.hook_add(UC_HOOK_MEM_READ, poll, begin=I2C2+24, end=I2C2+24)]
        at(begin)
        setup = 'i2c_memory_write_dma' if write else '__wrap_i2c_memory_read_dma'
        rc = call(setup, H, 1, address, reg, BUF, 2 if write else 3, budget)
        for hook in hooks:
            u.hook_del(hook)
        assert rc == expect, (hex(flags), rc, expect)
        if expect:
            assert 'read' not in starts
        elif not write:
            assert starts == ['write','read']
        if scope:
            call('solis_bq_trace', 3, rc)
        if dma:
            elapsed, status, error, sts, result = dma
            at(elapsed)
            put(u, H+16, status)
            put(u, H+20, error)
            put(u, I2C2+24, sts)
            rc = call('__wrap_i2c_wait_end', H, budget)
            assert rc == result, (dma, rc)
            if scope:
                call('solis_bq_trace', 4, rc)
        assert word(u, app['uxSchedulerSuspended']) == 0
        if scope:
            call('bus_switch', 2)
            call('solis_bq_trace', 5, rc)
            if not (mac and write and not rc):call('bus_end', 7)
        after = page()
        if not scope or owner != 2 or address != 0x16:
            assert after == before and len(polls) == budget+1
        else:
            assert after[0] % 2 == 0 and after[1] == before[1]+1
            assert [after[i]-before[i] for i in range(2,8)] == [int(i==cause) for i in range(2,8)], after
            if 2 <= cause <= 6:
                assert after[12] == cause and after[8] == (15 if mac and write else 8 if write else 16 if detail or reply else 4)
                assert after[9] == (0 if dma else {1:32768, 2:2, 4:128 if write else 64}[expect])
                if sent and not dma:
                    assert len(polls) == (budget+1 if cause==6 else 1)
        return after

    if 'detail_profile' in app:
        run(0x8040, 4, t=22000, cause=2, detail=True)
        run(0x8040, 0, t=21999, detail=True)
        # A SafetyStatus MAC write and its 0x44 reply share a deadline.
        # Spend 18 ms on the first leg. A fresh per-leg budget would let
        # the reply run for 22 ms more, exceeding the complete-call goal.
        for us in (21999,22000):
            run(0x8080,0,write=True,mac=True,dma=(18000,1,0,0x20,0))
            late=us==22000
            run(0x8040,0,mac=True,begin=18000,t=19000,cause=2 if late else 0,
                dma=(us,0 if late else 1,0,0,18 if late else 0))
        print('BQ MAC write + reply share 22 ms including DMA and counter wrap')
    for extra in (dict(scope=False), dict(owner=3), dict(address=0x78)):
        run(0x30, 4, budget=7, **extra)  # unmodified SDK path consumes all checks
    run(0, 1, pre=0x8000, begin=50000, cause=2)
    run(0, 2, pre=0x10, cause=3)
    for sts, reason in ((0x30,3),(0x20,4),(0x200,5),(0x100,5),(0x1000,5)):
        run(sts, 4, cause=reason)
    run(0x8000, 4, budget=9, cause=6)
    run(0x8040, 4, t=50000, cause=2)  # too late to launch the repeated START
    run(0x30, 4, write=True, cause=3)
    run(0x8080, 0, write=True, dma=(900,1,0,0x20,0))
    run(0x8040, 0, t=49999, dma=(50000,0,0,0x20,18), cause=2)  # STOP alone is not END
    run(0x8040, 0, dma=(1000,1,19,0,19), cause=5)
    run(0x8040, 0, dma=(1000,0,0,0x200,19), cause=5)
    run(0x8040, 0, dma=(1000,1,17,0,17), cause=3)
    run(0x8040, 0, dma=(60000,1,0,0,0), cause=7)  # resumed after IRQ already completed
    run(0x8040, 0, dma=(900,1,0,0,0))
    p = run(0x8000, 4, t=50000, cause=2)
    assert p[10:13] == (0x8000,50000,2)
    buf = StringIO()
    with redirect_stdout(buf):
        startup.deadline_report(page)
        startup.deadline_report(lambda _: [1])
    assert '12 放空时间 等 TDC' in buf.getvalue() and '本次未读' in buf.getvalue()
    print('AB'[slot], 'BQ SDK setup, DMA, wrap, late IRQ, fault exits, fallback, scope and USB counters OK')


if __name__ == '__main__':
    for slot in range(2):
        check(slot, Path(sys.argv[1]) if len(sys.argv)>1 else out)
