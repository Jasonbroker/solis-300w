"""Exercise the V7 per-publication recorder on both built ARM images, without USB."""
import struct

from unicorn.arm_const import (UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_R0,
                               UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
from test_arm_start import trace, out
from test_panel import put, word, EXIT, execute


def check(slot):
    cpu, app = trace(slot, out)
    cpu.mem_map(0xe0001000, 4096)
    sp, buf, result = 0x2005e000, 0x2005b200, 0x2005b300
    cpu.reg_write(UC_ARM_REG_SP, sp)
    put(cpu, app['uxCriticalNesting'], 0)

    def call(name, *args):
        for reg, arg in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args):
            cpu.reg_write(reg, arg)
        if len(args) == 5:
            put(cpu, sp, args[4])
        cpu.reg_write(UC_ARM_REG_LR, EXIT | 1)
        execute(cpu, app[name])
        return cpu.reg_read(UC_ARM_REG_R0)

    def tick(t):
        put(cpu, app['xTickCount'], t & 0xffffffff)

    def publish(t, device, fields, payload=b''):
        tick(t)
        cpu.mem_write(buf, payload.ljust(84, b'\0'))
        call('acquisition_publish', device, buf if payload else 0,
             fields if payload else 0, 0 if payload else fields, t & 0xffffffff)

    def meter(t, ua=1000000, uv=12000000):
        publish(t, 4, 1, struct.pack('<iii', uv, ua, 0))

    def totals(stop=False):
        call('acquisition_record_snapshot', result, int(stop), result+64)
        return struct.unpack('<QQQ', cpu.mem_read(result, 24))

    # V7 layout: four groups of 4100 bytes. Stop before the first flash write.
    vc = app['g_vc_state'] + 4*4100
    xt = app['g_sys_config'] + 65
    online = app['g_bq40z80_online']
    cpu.mem_write(xt, b'X0')
    # xt30_internal is inline. Check source selection via the recorded
    # charge with only the XT30 meter publishing, even in optimized builds.
    assert not call('bq40z80_is_online')
    tick(0)
    call('acquisition_record_start')
    meter(0)
    meter(200)
    assert totals(True) == (200000000, 200, 0)
    cpu.mem_write(app['g_interval_min'], b'\x0a')
    cpu.mem_write(vc+2, b'\x01')
    for period, phase in [(200,0),(500,0),(761,0),(761,120),(761,350),(850,0),(1000,0),(1000,100)]:
        tick(0)
        call('acquisition_invalidate', 4, 1)
        call('acquisition_record_start')
        times = range(phase, 60001, period)
        for t in sorted(set(times) | set(range(500,60001,500))):
            tick(t)
            if t in times:
                meter(t)
            if t and t % 500 == 0:
                call('voltage_chart_task')
        # Compare only the time actually covered by valid endpoints.
        elapsed = times[-1] - phase
        assert totals() == (elapsed*1000000, elapsed, phase)
        observed = word(cpu, vc+4)
        assert observed == elapsed*1000000//3600000
        # Give every series a final endpoint and verify exact fractional carry.
        meter(60000)
        call('voltage_chart_task')
        assert word(cpu, vc+4) == (60000-phase)*1000000//3600000
        print(period, phase, 'ms, at 60 s', observed, 'uAh, last sample at', times[-1])

    # Reversal, failure, invalid voltage, long gap, stop, restart and tick wrap.
    tick(60000)
    call('acquisition_record_start')
    meter(60500, -2000000)
    meter(61000)
    publish(61200, 4, 1)
    meter(61600)
    meter(62000, uv=0)
    meter(62500)
    meter(65000)
    meter(65500)
    assert totals(True) == (2000000000, 1500, 4000), totals()
    meter(66500)
    assert totals() == (2000000000, 1500, 4000)
    tick(0xffffff00)
    call('acquisition_record_start')
    meter(0xffffff00, -120000)
    meter(244)
    assert totals() == (60000000, 500, 0)

    # Never bridge battery sources. A voltage-only refresh must not integrate twice.
    cpu.mem_write(online, b'\x01')
    both = (1 << 15) | (1 << 16)
    publish(500, 3, both, struct.pack('<Hh', 12000, -500))
    publish(650, 3, 1 << 16, struct.pack('<Hh', 12100, -500))
    meter(700)
    publish(900, 3, both, struct.pack('<Hh', 12100, -500))
    assert totals() == (260000000, 900, 256)
    cpu.mem_write(online, b'\0')
    cpu.mem_write(xt, b'\0\0')
    for i in range(3):
        publish(1000, i, 6, struct.pack('<8fBB', 5,1,5,0.5,0,0,0,0,0,i))
    meter(1100, 750000)
    meter(1500)
    assert totals() == (560000000, 1300, 456)
    publish(1600, 2, 4)
    meter(1900)
    assert totals() == (560000000, 1300, 856)
    # Current() with a stored scale. Reject impossible factors without
    # integrating them. Verify independent display and recorder consumers.
    cpu.mem_write(online, b'\1')
    for factor,raw,ma in [(0,-1250,-1250),(4,1250,5000),(4,-25000,-100000),
                          (100,3000,300000),(100,-32768,None),(101,500,None)]:
        cpu.mem_write(app['g_sys_config']+37,bytes([factor]))
        publish(3000,3,both,struct.pack('<Hh',12100,raw))
        call('acquisition_record_start')
        publish(3200,3,both,struct.pack('<Hh',12100,raw))
        have=call('acquisition_pack',result+72,result+76,1)
        assert bool(have)==(ma is not None)
        assert struct.unpack('<i',cpu.mem_read(result+72,4))[0]==(ma or 0)
        assert totals(True)==((abs(ma)*200000,200,0) if have else (0,0,200))
    print('AB'[slot], 'recording coverage, gaps, fractional charge and source changes OK')


if __name__=='__main__':
    for slot in range(2):
        check(slot)
