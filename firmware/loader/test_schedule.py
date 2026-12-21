"""Exercise +50 ARM bus tasks. Model peripheral completions and elapsed RTOS ticks."""
from collections import defaultdict
from pathlib import Path
import struct
import sys
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2
from test_arm_start import out, trace
from test_panel import execute, put, EXIT


def run(slot, loader, bus, case, count):
    cpu, app = trace(slot, loader)
    if 'bus_switch' in app:
        cpu.mem_map(0xe0001000,4096)
    cpu.mem_map(0x40005000, 4096)
    cpu.mem_map(0x40020000, 8192)
    base = (60, 60, 600)[bus]  # Initial delays in each task.
    now = 0
    calls = defaultdict(list)
    online = case not in ('disabled', 'reconnect')
    cpu.mem_write(app['g_sys_config']+50, bytes([case != 'disabled']))
    cpu.mem_write(app['g_bq40z80_online'], bytes([online]))
    if case == 'control':
        cpu.mem_write(app['g_dc_in_on'], b'\1')

    def tick(u):
        # Cross the RTOS tick wrap after the first two slots.
        put(u, app['xTickCount'], (now-base-75) & 0xffffffff)

    def hook(u, pc, size, name):
        nonlocal now, online
        t = now-base
        r0, r1 = u.reg_read(UC_ARM_REG_R0), u.reg_read(UC_ARM_REG_R1)
        result = 0
        if name == 'vTaskDelay':
            now += r0
            if case == 'late' and t == 150:
                now += 110  # Ready but preempted across two whole slots.
            tick(u)
            if now-base >= count*50:
                u.emu_stop()
                return
        elif name.endswith('ReadBytes') and r0 == 0x78:
            calls[r1].append(t)
            if r1 == 0x1c and case == 'first_fail' and not t:
                result = 18
            if r1 == 0x1c and case == 'plug':
                if t == 100:
                    result = 18  # Failed port read is not an edge.
                elif t >= 150:
                    u.mem_write(u.reg_read(UC_ARM_REG_R2)+1, b'\1')
        elif name == 'solis_sw6306_sample':
            assert r0 == app['SW6306_Dev'+str(bus+1)]
            calls['ticks'].append(t)
            for bit in (1,2,4):
                if r1 & bit:
                    calls[bit].append(t)
            if case == 'retry' and t <= 50:
                result = r1 & 2
            if case == 'late' and t == 0:
                now += 132
            elif case == 'regular' and r1:
                now += 12  # Cost must not add to the period.
            tick(u)
        elif name == 'bq40z80_is_online':
            result = int(online)
        elif name == 'bq_config_df_busy':
            result = int(case == 'busy' and 150 <= t < 600)
        elif name == 'bq40z80_detect':
            calls['detect'].append(t)
            if t >= 5000:
                online = True
                u.mem_write(app['g_bq40z80_online'], b'\1')
        elif name == 'bq40z80_poll':
            calls['sbs'].append(t)
            if case == 'drop' and t == 150:
                online = False
                u.mem_write(app['g_bq40z80_online'], b'\0')
        elif name == 'I2C2_WriteBytes':
            calls['balance'].append(t)
            result = 1
        elif name == 'INA226_Init':
            u.mem_write(app['ina226_dev'], b'\1')
        elif name == 'INA226_MeasureAll':
            calls['ina'].append(t)
            result = 1
        elif name in ('input_ctrl_poll', 'dc_ctrl_poll'):
            calls[name].append(t)
        u.reg_write(UC_ARM_REG_R0, result)
        u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))

    for name in ('vTaskDelay', 'startup_mark', 'vTaskSuspendAll', 'xTaskResumeAll',
                 'sw6306_init', 'I2C2_Master_Init', 'I2C3_Master_Init', 'lv_tick_get',
                 'solis_sw6306_sample', 'I2C2_ReadBytes', 'I2C3_ReadBytes', 'I2C4_SW_ReadBytes',
                 'bq40z80_is_online', 'bq40z80_detect', 'bq40z80_poll', 'bq_config_df_busy',
                 'bq_config_poll', 'bq_config_get_status', 'bq_view_poll', 'I2C2_WriteBytes',
                 'dc_ctrl_poll', 'input_ctrl_poll', 'INA226_Init', 'INA226_MeasureAll'):
        pc = app[name] & ~1
        cpu.hook_add(UC_HOOK_CODE, hook, name, begin=pc, end=pc)
    task = ('task_i2c_hw2_func','task_i2c_hw3_func','task_i2c_sw_func')[bus]
    cpu.emu_start(app[task] | 1, EXIT, count=count*1800+50000)
    assert now-base == count*50, (case,now,calls['ticks'][:10])
    cpu.reg_write(UC_ARM_REG_LR, EXIT|1)
    cpu.reg_write(UC_ARM_REG_R0, 15+bus)
    execute(cpu,app['startup_page'])
    stats = struct.unpack('<16I',cpu.mem_read(cpu.reg_read(UC_ARM_REG_R0),64))
    ticks = list(range(0,count*50,50)) if case != 'late' else [0,150,310,350,400,450]
    assert calls['ticks'] == calls[0x1c] == calls[0x18] == ticks, (case,calls['ticks'][:10])
    assert stats[:2] == (len(ticks), count-len(ticks))
    if case == 'late':
        assert calls[1] == [0,310] and calls[4] == [150] and calls[0x0e] == [150]
    elif case == 'first_fail':
        assert calls[1] == [0,50,250] and calls[0x0e] == [50] and stats[2] == 1
    elif case == 'plug':
        assert calls[1] == [0,150,350] and calls[0x0e] == [50,150] and stats[2] == 1
    elif case == 'control':
        assert calls[1] == ticks
    elif case == 'retry':
        assert calls[2] == [0,50,5050] and stats[6:8] == (3,1)
    elif case == 'disabled':
        assert not calls['detect'] and not calls['sbs'] and not calls['balance']
    elif case == 'busy':
        assert calls['sbs'] == [600,800] and not calls['balance']
    elif case == 'drop':
        assert calls['detect'] == [0,5150] and calls['sbs'] == [150,5200]
    elif case == 'reconnect':
        assert calls['detect'] == [0,5000] and calls['sbs'] == [5050,5250]
    elif case == 'regular':
        assert calls[1] == ticks[::4] and calls[2] == ticks[::100] and calls[4] == ticks[2::100]
        assert calls[0x0e] == ticks[1::20]
        assert stats[4:8] == (50,50,2,2) and stats[9:14] == (5000,2,2,10,10)
        if bus == 0:
            # +56 shares the status response from the (mocked) BQ poller.
            standalone = 0 if 'solis_bq_operation' in app else 19
            assert calls['sbs'] == ticks[3::4] and len(calls['balance']) == standalone
        if bus == 2:
            assert calls['ina'] == ticks[::4]
    if bus == 2:
        assert calls['dc_ctrl_poll'] == calls['input_ctrl_poll'] == ticks
    print('AB'[slot], 'USB'+str(bus+1), case, 'OK')


if __name__ == '__main__':
    loader = Path(sys.argv[1]) if len(sys.argv)>1 else out
    for slot in (0,1):
        for bus in range(3):
            run(slot,loader,bus,'regular',200)
        for name,count in [('plug',8), ('first_fail',8), ('late',10), ('retry',104), ('disabled',110),
                           ('busy',20), ('drop',107), ('reconnect',107), ('control',12)]:
            run(slot,loader,2 if name == 'control' else 0,name,count)
