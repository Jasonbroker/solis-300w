"""Execute +56 Power Core and shared status callbacks. Only model SDK I/O."""
from collections import Counter
from pathlib import Path
import struct
import sys

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
                               UC_ARM_REG_R1, UC_ARM_REG_R3, UC_ARM_REG_SP)
from test_arm_start import out, trace
from test_bq_profile import word_frame
from test_panel import execute, put, word, EXIT

WORDS = [10,13,15,16,23,18,19,79]
STATUS = [0x54,0x44]
CELLS = [0x71,0x44,0x7b,0x44]


def check(slot, loader):
    u, app = trace(slot, loader)
    for base in (0xe0001000,0x1ffff000,0xe0042000,0x40002000,0x40007000):
        u.mem_map(base,4096)
    u.reg_write(UC_ARM_REG_SP,0x2005e000)
    put(u, app['task_i2c_hw2_handle'], 2)
    put(u, app['uxCriticalNesting'], 0)

    def call(name, a=0, b=0):
        u.reg_write(UC_ARM_REG_R0,a)
        u.reg_write(UC_ARM_REG_R1,b)
        u.reg_write(UC_ARM_REG_LR,EXIT|1)
        execute(u,app[name])
        return u.reg_read(UC_ARM_REG_R0)

    values = {10:1200,13:55,15:5500,16:10000,23:73,18:201,19:123,79:94,24:11000}
    bad = set()
    ops = []
    balance = True
    short = False
    dma = 0x2005b800

    def transfer(cpu, pc, size, name):
        if name!='__wrap_i2c_wait_end':
            reg = cpu.reg_read(UC_ARM_REG_R3)
            sp = cpu.reg_read(UC_ARM_REG_SP)
            buf, n = word(cpu,sp), word(cpu,sp+4)
            # DMA RX channel in the V7 handle. Leave two status bytes pending.
            put(cpu,cpu.reg_read(UC_ARM_REG_R0)+28,dma)
            put(cpu,dma+4,2 if short and reg==0x44 and n==7 else 0)
            if name=='i2c_memory_write_dma':
                assert reg==0 and n==2
                ops.append(cpu.mem_read(buf,1)[0])
            else:
                ops.append(reg)
                if reg==0x44:
                    data = bytearray((n-1,ops[-2],int(0x44 in bad)))+bytearray(n-3)
                    if ops[-2]==0x54 and balance:
                        data[6]=0x10
                else:
                    data = bytearray(word_frame(reg,values[reg]))
                    if reg in bad:
                        data[2] ^= 1
                assert len(data)==n
                cpu.mem_write(buf,bytes(data))
        cpu.reg_write(UC_ARM_REG_R0,0)
        cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))

    for name in ('__wrap_i2c_memory_read_dma','i2c_memory_write_dma','__wrap_i2c_wait_end'):
        pc = app[name] & ~1
        u.hook_add(UC_HOOK_CODE,transfer,begin=pc,end=pc,user_data=name)

    def run(ms,expected,cells=False):
        ops.clear()
        put(u,app['xTickCount'],(0xfffff800+ms)&0xffffffff)
        if cells:
            call('bq40z80_request_cells')
            call('bq40z80_request_cells')  # coalesce duplicate UI requests
        call('bus_begin',7)
        call('bq40z80_poll')
        call('bus_end',7)
        assert ops==expected,(ms,ops,expected)
        return ops

    def soc():
        return struct.unpack('<BBHHH',u.mem_read(app['g_soc'],8))

    call('bus_switch',2)
    u.mem_write(app['g_bq40z80_online'],b'\1')
    counts = Counter()
    # Five ideal minutes after connection. Include the first population.
    for ms in range(0,300000,200):
        cells = ms%1000 in (0,600)
        expected = [10]
        if ms%5000==0:
            expected += [13,15]
        if ms==0:
            expected += [16,23]
        if ms%30000==0:
            expected += [18,19]
        if ms==0:
            expected += [79]
        if ms%5000==0:
            expected += STATUS
        if cells:
            expected += CELLS
        counts.update(run(ms,expected,cells))
        assert soc()==(55,94,73,5500,10000)
        if ms==0:
            u.mem_write(app['g_soc'],bytes(8))  # late SOC init must not erase the gauge sample
        assert call('soc_get_remain_charge_min')==123
    assert sum(counts.values())==4163, counts
    assert u.mem_read(app['g_bq_cb_active'],1)[0]==1
    # Slow failures do not reset the rest of the schedule or publish bad data.
    bad.update((16,79,0x44))
    balance=False
    values.update({10:-1250,16:9000,23:74,79:91})
    run(300000,WORDS+STATUS)
    assert soc()==(55,94,74,5500,10000)
    assert call('soc_get_remain_charge_min')==0 and call('soc_get_remain_discharge_min')==201
    assert u.mem_read(app['g_bq_cb_active'],1)[0]==1
    bad.clear()
    run(300800,[10])
    run(301000,[10,16,79]+STATUS)
    assert soc()==(55,91,74,5500,9000)
    assert u.mem_read(app['g_bq_cb_active'],1)[0]==0
    call('bq_view_select',1)
    run(301400,[10])
    short=True
    balance=True
    run(301600,[10]+STATUS)
    assert u.mem_read(app['g_bq_cb_active'],1)[0]==0
    short=False
    run(302600,[10]+STATUS)
    assert u.mem_read(app['g_bq_cb_active'],1)[0]==1
    call('bq_view_select',0)
    run(302800,[10])
    # A disconnected pack cannot supply a full capacity for the next pack.
    call('bq40z80_set_offline')
    run(302900,[])
    put(u,app['xTickCount'],(0xfffff800+303000)&0xffffffff)
    call('bq40z80_detect')
    assert ops==[13,13,13,24]+STATUS+CELLS,ops
    values.update({13:72,15:3600,16:5000,23:2,79:98})
    bad.add(16)
    run(303200,WORDS)  # detect already obtained status
    run(303400,[10])
    bad.clear()
    run(304200,[10,16])
    assert soc()==(72,98,2,3600,5000)
    bad.update(WORDS)
    for i in range(40):
        ops.clear()
        put(u,app['xTickCount'],(0xfffff800+304400+200*i)&0xffffffff)
        call('bq40z80_poll')
        assert bool(call('bq40z80_is_online'))==(i<39)
    print('AB'[slot], '300 s simulated home:', sum(counts.values()), 'transactions', sorted(counts.items()))
    print('5 s, 30 s, 5 min, wrap, coalescing, late SOC init, PEC, direction, OP, retry, detail and reconnect OK')


if __name__=='__main__':
    for slot in range(2):
        check(slot,Path(sys.argv[1]) if len(sys.argv)>1 else out)
