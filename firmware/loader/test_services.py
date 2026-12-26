"""Run +57 on both Cortex-M4 images. Mock the wire and RTOS ticks only."""
from collections import Counter
from pathlib import Path
import struct
import sys

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
                               UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP)
from test_arm_start import out, trace
from test_bq_profile import word_frame
from test_panel import execute, put, word, EXIT


def check(slot, loader):
    u, app = trace(slot, loader)
    for base in (0xe0001000,0x1ffff000,0xe0042000,0x40002000,0x40007000,0x40005000,0x40020000):
        u.mem_map(base,4096)
    u.reg_write(UC_ARM_REG_SP,0x2005e000)
    put(u,app['task_i2c_hw2_handle'],2)
    put(u,app['uxCriticalNesting'],0)
    assert 'bq40z80_poll' not in app and 'bq40z80_request_cells' not in app

    def call(name,*args):
        for reg,arg in zip((UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3),args):
            u.reg_write(reg,arg)
        u.reg_write(UC_ARM_REG_LR,EXIT|1)
        execute(u,app[name])
        return u.reg_read(UC_ARM_REG_R0)

    values={9:11400,10:1200,12:2,13:55,15:5500,16:10000,23:73,18:201,19:123,79:94,24:11000}
    safety=0
    dma=0x2005b800
    ops=[]
    bad=set()
    busy=False
    def transfer(cpu,pc,size,name):
        result=0
        if name=='bq_config_df_busy':
            result=int(busy)
        elif name!='__wrap_i2c_wait_end':
            reg=cpu.reg_read(UC_ARM_REG_R3)
            sp=cpu.reg_read(UC_ARM_REG_SP)
            buf,n=word(cpu,sp),word(cpu,sp+4)
            put(cpu,cpu.reg_read(UC_ARM_REG_R0)+28,dma)
            put(cpu,dma+4,0)
            if name=='i2c_memory_write_dma':
                assert reg==0 and n==2
                ops.append(cpu.mem_read(buf,1)[0])
            else:
                ops.append(reg)
                if reg==0x44:
                    cmd=ops[-2]
                    data=bytearray((n-1,cmd,0))+bytearray(n-3)
                    if cmd==0x71:
                        struct.pack_into('<4H',data,3,3799,3800,3801,0)
                    if cmd==0x54:data[6]=0x10
                    if cmd==0x51:struct.pack_into("<I",data,3,safety)
                    if cmd==0x57:data[3]=32
                    if cmd in bad:put(cpu,dma+4,n-4)
                else:
                    data=bytearray(word_frame(reg,values[reg]))
                    if reg in bad:data[2]^=1
                cpu.mem_write(buf,bytes(data))
        cpu.reg_write(UC_ARM_REG_R0,result)
        cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))

    def hook(name,callback):
        pc=app[name]&~1
        u.hook_add(UC_HOOK_CODE,callback,begin=pc,end=pc,user_data=name)
    for name in ('__wrap_i2c_memory_read_dma','i2c_memory_write_dma','__wrap_i2c_wait_end','bq_config_df_busy'):
        hook(name,transfer)

    priority=3
    def scheduler(cpu,pc,size,name):
        nonlocal priority
        if name=='uxTaskPriorityGet':
            cpu.reg_write(UC_ARM_REG_R0,priority)
        else:
            priority=cpu.reg_read(UC_ARM_REG_R1)
        cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
    if 'detail_profile' in app:
        hook('uxTaskPriorityGet',scheduler)
        hook('vTaskPrioritySet',scheduler)

    def tick(ms):
        put(u,app['xTickCount'],(0xfffff800+ms)&0xffffffff)
    def run(ms):
        ops.clear()
        tick(ms)
        call('acquisition_gauge_tick')
        call('bq_view_poll',1,1)
        assert priority==3
        call('acquisition_dispatch')
        return ops.copy()

    call('bus_switch',2)
    call('acquisition_init',0)
    u.mem_write(app['g_bq40z80_online'],b'\1')
    counts=Counter()
    for ms in range(0,20000,50):
        calls=run(ms)
        counts.update(calls)
        assert calls.count(10)==int(ms%200==0)
        assert calls.count(9)==calls.count(0x71)==calls.count(0x7b)==int(ms%500==0)
        assert calls.count(0x54)==int(ms%5000==0)
    assert counts[13]==counts[15]==4 and counts[18]==counts[19]==2,counts
    assert counts[16]==counts[23]==counts[79]==1
    assert struct.unpack('<BBHHH',u.mem_read(app['g_soc'],8))==(55,94,73,5500,10000)
    assert struct.unpack('<6h',u.mem_read(app['g_bq_cell_mv'],12))==(3799,3800,3801,-1,-1,-1)
    ma,mv=0x2005b100,0x2005b104
    assert call('acquisition_pack',ma,mv,0) and word(u,ma)==1200 and word(u,mv)==11400
    bad.update((9,0x7b))
    values[9]=15555
    run(20000)
    assert call('acquisition_pack',ma,mv,1) and word(u,mv)==11400
    tick(20600)
    assert not call('acquisition_pack',ma,mv,0)
    bad.clear()
    busy=True
    call('bq_view_select',3)
    assert not run(20600)
    busy=False
    history=Counter()
    for ms in range(20650,22650,50):history.update(run(ms))
    assert all(history[x]==1 for x in (24,12,0x57,0x61,0x72)),history
    assert history[0x51]==2 and history[0x54]==4,history
    assert call('acquisition_pack',ma,mv,0) and word(u,mv)==15555
    call('bq_view_select',2)
    call('bq_view_select',4)
    call('bq_view_select',0)
    assert not set(run(23000))&{0x51,0x57,0x60,0x63,0x64,0x76}
    assert 10 in run(23200)
    call('bq_view_select',3)
    again=Counter()
    for ms in range(23250,24000,50):again.update(run(ms))
    assert again[24]==again[0x61]==1,again
    call('bq_view_select',0)
    call('acquisition_invalidate',3,0xffffffff)
    assert not call('acquisition_pack',ma,mv,1)
    assert {10,9,13,0x71,0x7b,0x54}<=set(run(24000))
    # Event-triggered data must never enter the periodic field mask.
    assert not counts[0x51] and not counts[0x14]
    safety=1<<23
    values[0x14]=5700
    values[10]=0
    assert 0x51 in run(24200)
    assert 0x14 in run(24250)
    assert 0x14 not in run(24300)
    assert not call("incident_due",word(u,app["xTickCount"]))
    safety=1<<25
    values[10]=3200
    run(25800)
    values[10]=0
    assert 0x51 in run(26000)
    bad.add(0x14)
    assert 0x14 in run(26050)
    assert 0x14 not in run(26100)
    bad.clear()
    print('AB'[slot],'BQ periods, wrap, stale data, DF exclusion, one-shot refresh and rapid close OK')

    # Run actual owner scheduling for all ports. Keep each protocol and V/I group coherent.
    stamps=[]
    protocol_reads=[]
    def wire(cpu,pc,size,name):
        result=0
        if name=='solis_sw6306_sample':
            mask=cpu.reg_read(UC_ARM_REG_R1)
            stamps.append((ms,mask))
            if ms==0 and bus==0:result=2
        elif cpu.reg_read(UC_ARM_REG_R1)==0x0e:
            assert cpu.reg_read(UC_ARM_REG_R3)==8
            protocol_reads.append(ms)
            # Include reserved bits that the normal SDK decoding discards.
            cpu.mem_write(cpu.reg_read(UC_ARM_REG_R2),bytes((0xcf,0xf6+bus,2,3,4,5,6,7)))
            result=int(ms==4000)
        else:
            cpu.mem_write(cpu.reg_read(UC_ARM_REG_R2),bytes(cpu.reg_read(UC_ARM_REG_R3)))
        cpu.reg_write(UC_ARM_REG_R0,result)
        cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
    for name in ('solis_sw6306_sample','I2C2_ReadBytes','I2C3_ReadBytes','I2C4_SW_ReadBytes'):
        hook(name,wire)
    sleep=0
    def power_state(cpu,*args):
        cpu.reg_write(UC_ARM_REG_R0,sleep)
        cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
    hook('sleep_ctrl_get_state',power_state)
    clock=0x2005b200
    for bus in range(3):
        stamps.clear()
        protocol_reads.clear()
        u.mem_write(clock,bytes(80))
        for ms in range(0,4100,50):
            tick(ms)
            put(u,clock,word(u,app['xTickCount']))
            call('port_sample',clock,bus,0)
            if ms in (3000,4000):
                row=struct.unpack('<16I',u.mem_read(call('sw1_snapshot',11+bus),64))
                assert row[:3]==(0x31525053,ms//1000+1,word(u,clock)) and row[9]==bus,row
                assert bool(row[3]&32)==(ms==3000)
                assert row[5:7]==((0x0302f6cf+bus*256,0x07060504) if ms==3000 else (0,0))
        assert protocol_reads==[0,1000,2000,3000,4000],protocol_reads
        assert not call('sw1_snapshot',14)
        assert len(stamps)==82,stamps
        assert [t for t,m in stamps if m&1]==list(range(0,4100,200))
        assert [t for t,m in stamps if m&2]==([0,50,2050,4050] if bus==0 else [0,2000,4000])
        assert [t for t,m in stamps if m&4]==[0,2000,4000]
        stamps.clear()
        for ms,sleep,control in [(6100,1,0),(8100,2,0),(8150,0,0),(10150,2,1)]:
            tick(ms)
            put(u,clock,word(u,app['xTickCount']))
            call('port_sample',clock,bus,control)
        sleep=0
        assert [t for t,m in stamps if m&2]==[6100,8150,10150],stamps
        assert stamps[1][1]&5==5,stamps  # V/I and NTC stay scheduled
    print('AB'[slot],'three ports, grouped V/I, 2s IC and NTC, immediate IC retry OK')

if __name__=='__main__':
    for slot in range(2):
        check(slot,Path(sys.argv[1]) if len(sys.argv)>1 else out)
