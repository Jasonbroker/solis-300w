"""Replay ADC delivery through the linked Next BL service and app callbacks."""
import struct

from unicorn.arm_const import (UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_R0,
                               UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
from test_arm_start import trace, out
from test_panel import put, word, EXIT, execute


def check(slot):
    cpu, app = trace(slot, out)
    sp, board, fan, gui = 0x2005e000, 0x2005b000, 0x2005b100, 0x2005b200
    cpu.reg_write(UC_ARM_REG_SP, sp)
    put(cpu, app['uxCriticalNesting'], 0)

    def call(name, *args):
        for reg, arg in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args):
            cpu.reg_write(reg, arg)
        cpu.reg_write(UC_ARM_REG_LR, EXIT | 1)
        execute(cpu, app[name])

    for ref, interval, callback in ((fan, 500, 'fan_temperature_changed'),
                                    (gui, 2000, 'display_temperature_changed')):
        cpu.mem_write(ref, struct.pack('<5I', interval, 0, 0, 0, app[callback] | 1))

    start = 0xfffff890
    for elapsed in range(0, 10000, 10):
        now = (start + elapsed) & 0xffffffff
        put(cpu, app['xTickCount'], now)
        put(cpu, sp, now)
        # MCU hotter than all six MOS sensors. Fan must exclude it.
        values = [300] * 6
        values[(elapsed//500)%6] = 400 + elapsed//10
        cpu.mem_write(board, struct.pack('<7h', *values, 500+elapsed//10))
        call('acquisition_publish', 5, board, 1, 0)
        if elapsed % 500 == 0:
            call('thermal_dispatch', fan, now)
        call('thermal_dispatch', gui, now)
        assert word(cpu, app['temperature_dirty']) & 255 == int(elapsed % 2000 == 0)
        cpu.mem_write(app['temperature_dirty'], b'\0')
        assert word(cpu, app['fan_peak']) & 65535 == 400 + elapsed//500*50
        assert word(cpu, app['display_temperature']+12) & 65535 == 500 + elapsed//2000*200
    for ref in (gui, fan):
        call('thermal_dispatch', ref, (start+13000) & 0xffffffff)
        assert cpu.mem_read(ref+13, 1) == b'\0'
    print('factory' if slot is None else 'AB'[slot], '1000 ADC samples, 20 fan deliveries, 5 display deliveries, expiry OK')


if __name__ == '__main__':
    for slot in range(2):
        check(slot)
