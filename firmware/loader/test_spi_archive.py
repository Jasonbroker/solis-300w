"""Log through the linked ARM app with read-only internal flash and a mock SPI
NOR. Run after the ordinary --services and Next BL --services builds."""
import struct
from unicorn import UC_HOOK_CODE, UC_PROT_READ, UC_PROT_EXEC
from unicorn.arm_const import (UC_ARM_REG_PC, UC_ARM_REG_SP, UC_ARM_REG_LR,
                               UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
from test_arm_start import trace
from test_panel import put, word, EXIT

REGS = UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3
SIZE = 8 << 20
SP = 0x2005f000
BUF = 0x2005b200


def check(slot):
    cpu, app = trace(slot)
    cpu.mem_map(0xe0001000, 4096)
    cpu.mem_protect(0x08000000, 0x400000, UC_PROT_READ | UC_PROT_EXEC)
    initial = bytes(cpu.mem_read(0x20000000, 0x60000))
    disk = bytearray(b'\xff') * SIZE
    writes = []

    def mock(u, pc, n, name):
        a, b, c = [u.reg_read(r) for r in REGS[:3]]
        result = 0
        if name == 'spi_flash_read':
            assert a >= 4 << 20 and 0 < c <= 4096 and a+c <= SIZE
            u.mem_write(b, bytes(disk[a:a+c]))
        elif name in ('spi_flash_sector_erase', 'spi_flash_write'):
            if name == 'spi_flash_sector_erase':
                assert not a % 4096
                data = b'\xff'*4096
            else:
                assert 0 < c <= 256 and a % 256+c <= 256
                assert disk[a:a+c] == b'\xff'*c
                data = u.mem_read(b, c)
            assert SIZE - 30*4096 <= a and a+len(data) <= SIZE - 4*4096
            writes.append(a)
            disk[a:a+len(data)] = data
        elif name == 'spi_flash_read_id':
            result = 0xef4017
        else:
            assert name == 'spi_flash_wait_busy', 'MCU flash touched by logging: '+name
        u.reg_write(UC_ARM_REG_R0, result)
        u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))

    for name in ('spi_flash_read', 'spi_flash_write', 'spi_flash_sector_erase',
                 'spi_flash_read_id', 'spi_flash_wait_busy', 'flash_unlock',
                 'flash_sector_erase', 'flash_word_program'):
        addr = app[name] & ~1
        cpu.hook_add(UC_HOOK_CODE, mock, name, begin=addr, end=addr)
    cpu.ctl_flush_tb()

    def call(name, *args):
        for reg, arg in zip(REGS, args):
            cpu.reg_write(reg, arg)
        for j, v in enumerate(args[4:]):
            put(cpu, SP+4*j, v & 0xffffffff)
        cpu.reg_write(UC_ARM_REG_LR, EXIT | 1)
        cpu.emu_start(app[name] | 1, EXIT, count=2000000)
        assert cpu.reg_read(UC_ARM_REG_PC) == EXIT, (name, hex(cpu.reg_read(UC_ARM_REG_PC)))
        assert cpu.reg_read(UC_ARM_REG_SP) == SP
        return cpu.reg_read(UC_ARM_REG_R0)

    def boot(expected=1):
        cpu.mem_write(0x20000000, initial)
        cpu.reg_write(UC_ARM_REG_SP, SP)
        put(cpu, app['uxCriticalNesting'], 0)
        put(cpu, app['g_spi_flash_size'], SIZE)
        cpu.mem_write(app['g_spi_flash_ready'], b'\1')
        call('voltage_chart_init')
        for t in range(0, 10000, 10):
            call('log_worker', t)
            if call('log_device_state'):
                break
        assert call('log_device_state') == expected
        assert not call('log_device_busy')

    boot()
    assert not writes
    cpu.mem_write(app['g_sys_config']+65, b'X0')
    chart = app['g_vc_state']
    cpu.mem_write(app['g_interval_min'], b'\1')
    cpu.mem_write(chart+4*4100+2, b'\1')
    put(cpu, app['xTickCount'], 59000)
    call('acquisition_record_start')
    for t in range(59000, 61001, 200):
        put(cpu, app['xTickCount'], t)
        call('energy_clock', t, 852000000+t//1000)
        call('energy_port_sample', 0, 0, 2, 1, 9000, 1500, t)
        cpu.mem_write(BUF, struct.pack('<iii', 12000000, 1000000, 0).ljust(128, b'\0'))
        call('acquisition_publish', 4, BUF, 1, 0, t)
        if t == 60000:
            call('voltage_chart_task')
            assert word(cpu, app['chart_pending']) == 2
        call('log_worker', t)
    assert word(cpu, app['chart_pending']) == 0
    assert word(cpu, chart) >> 16 == 1
    call('incident_restore', 0, 3, 61000)
    call('log_checkpoint')
    for t in range(61000, 62000, 100):
        call('log_worker', t)
    assert all(call('journal_latest', s) for s in (1, 2, 3))
    boot()
    assert word(cpu, chart) >> 16 == 1
    assert call('energy_events', 0, BUF, 1) == 1
    assert struct.unpack_from('<QQ', cpu.mem_read(BUF, 16)) == (3000000, 27000000)
    assert call('incident_count') == 1 and call('energy_pack_at', 1, 0, BUF)
    saved = len(writes)
    disk[SIZE-13*4096:SIZE-13*4096+4] = b'user'
    boot(2)
    call('log_checkpoint')
    call('log_worker', 21000)
    assert len(writes) == saved
    print('ordinary' if slot is None else 'AB'[slot],
          'SPI only: curve, alert, live ports, pack, reboot, foreign data. MCU flash read-only OK')


if __name__ == '__main__':
    for target in (0, 1, None):
        check(target)
