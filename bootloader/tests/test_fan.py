"""Replay the linked PD300 fan init and auxiliary task. Simulate only the external pin, clock and sensors."""
from pathlib import Path
import sys
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_WRITE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_PC, UC_ARM_REG_LR, UC_ARM_REG_SP

sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'firmware/loader'))
from test_arm_start import trace
from test_panel import execute, word, put, EXIT
from startup import fan_samples

H = 0x40021c00

def check(slot):
    cpu, app = trace(slot)
    cpu.mem_map(0x40021000, 4096)
    now, edges, stuck = 0, [], False
    def write(u, kind, addr, size, value, _):
        if addr not in (H+0x18, H+0x28):
            return
        assert value == 4 and size == 4
        on = addr == H+0x18
        for offset in (0x14, 0x10):
            high = on and not (offset == 0x10 and stuck)
            put(u, H+offset, (word(u,H+offset) & ~4) | (4 if high else 0))
        edges.append((now, on))
    cpu.hook_add(UC_HOOK_MEM_WRITE, write, begin=H, end=H+0x28)
    def call(u, pc, size, name):
        nonlocal now
        if name == 'vTaskDelay':
            delay = u.reg_read(UC_ARM_REG_R0)
            if delay == 3000:
                assert u.mem_read(app['fan_state'],1) == b'\1'
            now += delay
        u.reg_write(UC_ARM_REG_R0, 12000 if name == 'battery_get_total_voltage_mv' else 0)
        u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))
    for name in ('vTaskDelay','startup_mark','battery_monitor_init','battery_monitor_update',
                 'battery_get_total_voltage_mv','soc_init'):
        pc = app[name] & ~1
        cpu.hook_add(UC_HOOK_CODE, call, name, begin=pc, end=pc)
    for inherited, stuck in ((0,False), (1,False), (3,True)):
        now = 0
        edges.clear()
        # Include a live PH0 output and unrelated neighbouring bits.
        put(cpu, H, 0x55555545 & ~0x30 | (inherited<<4))
        put(cpu, H+4, 0xaaaa)
        put(cpu, H+8, 0xaaaaaaaa)
        put(cpu, H+12, 0xaaaaaaaa)
        put(cpu, H+0x14, 1)
        put(cpu, H+0x10, 1)
        put(cpu, app['fan_trace'], 0)
        cpu.reg_write(UC_ARM_REG_SP, 0x2005e000)
        cpu.reg_write(UC_ARM_REG_LR, EXIT|1)
        execute(cpu, app['fan_pin_init'])
        assert word(cpu,H) == 0x55555555 and word(cpu,H+4) == 0xaaaa
        assert word(cpu,H+8) == 0xaaaaaa9a and word(cpu,H+12) == 0xaaaaaa8a
        assert edges == [(0,False)]
        cpu.emu_start(app['task_system_aux_func']|1, app['thermal_dispatch']&~1, count=25000)
        assert cpu.reg_read(UC_ARM_REG_PC) == app['thermal_dispatch'] & ~1
        assert edges == [(0,False),(200,True),(3200,False)]
        assert word(cpu,H+0x14) == 1 and cpu.mem_read(app['fan_state'],1) == b'\0'
        high = (1,1,int(not stuck))
        assert fan_samples(word(cpu,app['fan_trace'])) == [(inherited,0,0),high,high,(1,0,0)]
    print('AB'[slot], 'PH2 only, PH0 preserved, 3 s self-test, pin readback and stuck-low indication OK')

if __name__ == '__main__':
    assert fan_samples(0) == []
    for slot in range(2):
        check(slot)
