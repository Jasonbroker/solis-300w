"""Check the actual ARM display handoff. MMIO is simulated, not optical output."""
import struct
import sys
from pathlib import Path
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1
from test_arm_start import out, trace

PA, PB, PWM = 0x40020000, 0x40020400, 0x40010000
EXIT = 0x08000100
PERIOD = 28799


def word(cpu, address):
    return struct.unpack('<I', cpu.mem_read(address, 4))[0]


def put(cpu, address, value):
    cpu.mem_write(address, struct.pack('<I', value))


def execute(cpu, start, end=EXIT):
    cpu.emu_start(start | 1, end & ~1, count=50000)
    assert cpu.reg_read(UC_ARM_REG_PC) == end & ~1, hex(cpu.reg_read(UC_ARM_REG_PC))


def check(slot, loader, old=False, cold=False):
    target = (22, 94)[slot]
    def release(cpu, boot):
        for base, size in ((PWM, 0x4000), (PA, 0x3000), (0x40003000, 0x2000),
                           (0x40026000, 0x2000)):
            cpu.mem_map(base, size)
        # End of the synchronous splash flush, reset deasserted and CS high.
        put(cpu, PA, (1 << 30) | (2 << 16))
        put(cpu, PA + 0x14, 1 << 15)
        put(cpu, PA + 0x24, 0x11)
        put(cpu, PB, 1 << 16)
        put(cpu, PB + 0x14, 0 if cold else 1 << 8)
        put(cpu, PWM, 1)
        put(cpu, PWM + 0x2c, PERIOD)
        put(cpu, PWM + 0x34, PERIOD * 65 // 100)
        cpu.reg_write(UC_ARM_REG_LR, EXIT | 1)
        execute(cpu, boot['panel_release'])
        assert word(cpu, PWM + 0x34) == (0 if old else PERIOD * 65 // 100)
        if old:
            cpu.mem_write(PWM, bytes(0x100))

    cpu, app = trace(slot, loader, release)
    # The reset flag clear bit auto-clears on the MCU.
    cpu.hook_add(UC_HOOK_MEM_READ, lambda u,t,a,s,v,d: put(u,a,0),
                 begin=0x40023874, end=0x40023874)
    execute(cpu, app['crm_flag_clear'], app['sys_config_load'])
    assert word(cpu, PWM + 0x34) == (0 if cold else PERIOD * 65 // 100)
    events = []
    def track(u, access, address, size, value, data):
        if address == PB + 0x28 and value & 0x100:
            events.append('reset')
        if address == PWM + 0x34 and value == 0:
            events.append('dark')
    cpu.hook_add(UC_HOOK_MEM_WRITE, track)
    for name in ('LCD_GPIO_Init', 'LCD_Init', 'vTaskDelay'):
        pc = app[name] & ~1
        cpu.hook_add(UC_HOOK_CODE, lambda u,a,s,n: events.append(n), name, begin=pc, end=pc)
    # Execute the actual LVGL port call site, stopping just before buffer setup.
    if cold:
        execute(cpu, app['lv_port_disp_init'], app['LCD_Init'])
    else:
        execute(cpu, app['lv_port_disp_init'], app['lv_disp_draw_buf_init'])
        assert events == ['LCD_GPIO_Init'], events
    for ms in (0, 80, 160):
        cpu.reg_write(UC_ARM_REG_R0, (0xffffffc0 + ms) & 0xffffffff)
        cpu.reg_write(UC_ARM_REG_R1, target)
        cpu.reg_write(UC_ARM_REG_LR, EXIT | 1)
        execute(cpu, app['slot_panel_first_frame'])
        duty = target if cold else (65 * (160 - ms) + target * ms) // 160
        assert word(cpu, PWM + 0x34) == PERIOD * duty // 100
        assert cpu.reg_read(UC_ARM_REG_R0) == (cold or ms == 160)
        if cold:
            break
    print('Panel', 'AB'[slot], 'cold fallback' if cold else 'retained', 'OK')


if __name__ == '__main__':
    for slot in range(2):
        check(slot, out)
        if len(sys.argv) > 1:
            check(slot, Path(sys.argv[1]), old=True)
    check(0, out, cold=True)
