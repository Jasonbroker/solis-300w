"""Run the linked timer setup, diagnostics and auxiliary-task schedule on Cortex-M4.
Virtual time advances on vTaskDelay. Peripherals are modeled, not timed.
"""
from contextlib import redirect_stdout
import io
import struct
import sys
from pathlib import Path
from unittest.mock import patch
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_PC
import startup
import test_arm_start as arm
from test_panel import execute, put, word, EXIT

RTC, DWT, TMR2, SYSTICK = 0x40002800, 0xe0001000, 0x40000000, 0xe000e010


def run(slot, loader):
    cpu, app = arm.trace(slot, loader)
    for base in (DWT, RTC & ~4095, TMR2):
        cpu.mem_map(base, 4096)

    def call(name, arg=0):
        cpu.reg_write(UC_ARM_REG_R0, arg)
        cpu.reg_write(UC_ARM_REG_LR, EXIT | 1)
        execute(cpu, app[name])
        return cpu.reg_read(UC_ARM_REG_R0)

    assert call('TMR2_TIMX_init', 1) == 0
    call('vPortSetupTimerInterrupt')
    hz = word(cpu, app['system_core_clock'])
    pclk = word(cpu, app['crm_clocks_freq_struct']+12)
    assert word(cpu, SYSTICK) & 7 == 7
    assert hz == (word(cpu, SYSTICK+4)+1)*1000 == 288000000
    tmr = pclk*(1 if pclk == hz else 2)
    tmr //= (word(cpu, TMR2+0x28)+1)*(word(cpu, TMR2+0x2c)+1)
    print('HCLK', hz, 'APB1', pclk, 'RTOS 1000 Hz, TMR2', tmr, 'Hz')
    assert pclk == 144000000 and tmr in (1000, 2000)

    if 'startup_begin' in app:
        # Simulated timer rollover at the minute boundary and DWT wrap.
        put(cpu, 0x40023870, 0x8103)
        put(cpu, RTC+0x10, 0x7f00ff)
        put(cpu, DWT+4, 0xffffffff-123)
        put(cpu, RTC, 0x59)
        put(cpu, RTC+0x28, 255)
        call('startup_begin')
        assert word(cpu, DWT) & 1
        put(cpu, app['uxCriticalNesting'], 0)
        put(cpu, RTC, 0x05)
        put(cpu, app['sys_time'], tmr*6)
        put(cpu, app['xTickCount'], 6000)
        put(cpu, DWT+4, hz*6-124)
        call('startup_mark', 29)
        put(cpu, app['xTickCount'], 6010)
        call('startup_mark', 29)  # preserve the first event
        pages = word(cpu, call('startup_page')+32)
        assert pages in (9,13) and call('startup_page', pages) == 0
        assert word(cpu, app['uxCriticalNesting']) == 0
        assert startup.rtc(0x5a0000) is None and startup.rtc(256) is None

        if pages == 13:
            # Run the actual wait with no completion IRQ and one byte left.
            # It must return 18 and preserve the registers for normal recovery.
            cpu.mem_map(0x40005000, 4096)
            cpu.mem_map(0x40020000, 8192)
            cpu.mem_map(0x40026000, 4096)
            put(cpu, app['xTickCount'], 6100)
            h, port, rx = 0x2005d000, 0x40005800, 0x40026458
            cpu.mem_write(h, struct.pack('<8I', port,0,0x10002,5,0,0,rx-20,rx))
            put(cpu, port+24, 0x8004)
            put(cpu, rx+4, 1)
            put(cpu, 0x40020010, 3)
            cpu.reg_write(UC_ARM_REG_R1, 5)
            assert call('__wrap_i2c_wait_end', h) == 18
            assert word(cpu, port+24) == 0x8004 and word(cpu, rx+4) == 1
            put(cpu, port+24, 0)
            put(cpu, rx+4, 0)
            cpu.reg_write(UC_ARM_REG_R1, 5)
            assert call('__wrap_i2c_wait_end', h) == 18
            put(cpu, h+16, 1)
            assert call('__wrap_i2c_wait_end', h) == 0
            assert word(cpu, call('startup_page', 9)) == 0
            assert word(cpu, call('startup_page', 11)) == 0
            call('startup_gui_begin')
            put(cpu, DWT+4, hz*6+288000)
            call('startup_gui_end')
            if 'startup_ina_sample' in app:
                for stamp in (0xfffffff0, 484, 2900, 6001):
                    cpu.reg_write(UC_ARM_REG_R1, 1)
                    call('startup_ina_sample', stamp)
                call('startup_ina_error')
                call('startup_ina_display', 1)
                call('startup_ina_display', 0)
            put(cpu, DWT+4, hz*6-124)
            put(cpu, app['xTickCount'], 10000)
            assert call('__wrap_i2c_wait_end', h) == 0
            assert word(cpu, call('startup_page', 10)) == 3

        class USB:
            def ctrl_transfer(self, typ, cmd, value, index, size, timeout):
                assert (typ, cmd, value, size) == (0xc0, 0x56, 0x3244, 64)
                if index == 8:
                    put(cpu, DWT+4, hz*7-124)
                return bytes(cpu.mem_read(call('startup_page', index), size))

        buf = io.StringIO()
        with patch('startup.time.sleep'), patch('startup.time.monotonic', side_effect=[0,0,1,1]), redirect_stdout(buf):
            startup.read_report(USB())
        assert buf.getvalue().count('288.0 MHz') == 2, buf.getvalue()
        assert '首页剩余容量' in buf.getvalue() and '6010' not in buf.getvalue()
        assert '6000.0' in buf.getvalue() and '首页总压' not in buf.getvalue()
        if pages == 13:
            assert '等待 3  超时 2' in buf.getvalue()
            assert 'STS=00008004' in buf.getvalue() and 'DMA 剩余 1' in buf.getvalue()
            assert '循环内累计 1.0 ms' in buf.getvalue()
            if 'startup_ina_sample' in app:
                assert '最长间隔 3101 ms' in buf.getvalue() and '各 2 / 1 次' in buf.getvalue()
                assert '读取失败 1，超范围 0，显示沿用 1，显示过期 1' in buf.getvalue()
            print('I2C2 timeout, preserved first snapshot, 10 s limit and GUI elapsed OK')
        print('Timing record, first event, RTC rollover, DWT wrap, read-only USB decode OK')

    # Execute the real task with a known time of first valid voltage. Zero
    # cost for sensor and GPIO calls, no preemption. This is a lower bound.
    def hook(u, pc, size, name):
        nonlocal now, first, published
        value = 0
        if name == 'vTaskDelay':
            now += u.reg_read(UC_ARM_REG_R0)
        elif name == 'battery_monitor_update' and now >= arrival:
            if first is None:
                first = now
            published = 11600
        elif name == 'battery_get_total_voltage_mv':
            value = published
        elif name == 'bq40z80_is_online':
            value = 1
        elif name in ('bq40z80_detect', 'sw6306_read_adc'):
            steps.append((name, now))
            if name == 'sw6306_read_adc' and now == 110:
                value = 18  # one ADC timeout does not change scheduling
        elif name == 'sw6306_read_status_all':
            value = 17 if now == 160 else 0
        elif name in ('soc_update','bq40z80_poll'):
            u.emu_stop()
            return
        u.reg_write(UC_ARM_REG_R0, value)
        u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))

    for name in ['vTaskDelay','battery_monitor_init','battery_monitor_update',
                 'battery_get_total_voltage_mv','soc_init','Fan_Enable','Fan_Disable',
                 'soc_update','startup_mark','I2C2_Master_Init','vTaskSuspendAll',
                 'xTaskResumeAll','sw6306_init','bq40z80_detect','sw6306_read_port_status',
                 'sw6306_read_system_status','sw6306_read_adc','sw6306_read_status_all',
                 'bq40z80_is_online','bq_config_df_busy','bq_config_poll','bq_config_get_status',
                 'bq_view_poll','bq40z80_poll']:
        if name in app:
            addr = app[name] & ~1
            cpu.hook_add(UC_HOOK_CODE, hook, name, begin=addr, end=addr)
    state = cpu.context_save()
    # bq_connected is byte 50 of the V7 68-byte configuration.
    cpu.mem_write(app['g_sys_config']+50, b'\x01')
    now, steps = 0, []
    cpu.emu_start(app['task_i2c_hw2_func']|1, EXIT, count=50000)
    assert cpu.reg_read(UC_ARM_REG_PC) == app['bq40z80_poll'] & ~1
    assert steps == [('bq40z80_detect',60)] + [('sw6306_read_adc', t) for t in (60,110,160,210)]
    print('I2C2, zero-cost sensors: BQ detect at 60 ms, 4 ADC passes, first poll at',now,'ms')
    if 'startup_page' in app:
        status = struct.unpack('<16I', cpu.mem_read(call('startup_page'), 64))
        assert status[9:] == (0, 4, 0, 18 << 16, 17 << 24, 0, 0), status
    for arrival, expected in [(700, (700,3700)), (2600, (2600,5600)),
                              (3100, (3100,6100)), (3101, (6100,6100))]:
        cpu.context_restore(state)
        now = published = 0
        first = None
        cpu.emu_start(app['task_system_aux_func']|1, EXIT, count=50000)
        assert cpu.reg_read(UC_ARM_REG_PC) == app['soc_update'] & ~1
        assert (first,now) == expected, (arrival,first,now)
        print('Injected INA',arrival,'ms -> monitor',first,'ms -> soc_update',now,'ms')


if __name__ == '__main__':
    if len(sys.argv) > 1:
        arm.out = Path(sys.argv[1])
    for slot in (0,1):
        run(slot, Path(sys.argv[2]) if len(sys.argv)>2 else arm.out)
