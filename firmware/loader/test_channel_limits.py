"""Run linked ARM limit code. Mock bus transfers and flash, never access USB."""
import struct
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP,
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
from test_arm_start import trace
from test_panel import execute, put, word, EXIT

REGS=(UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3)
DATA=0x2005b000
FLASH=0x0839c044

def check(slot):
    u,s=trace(slot)
    u.reg_write(UC_ARM_REG_SP,0x2005e000)
    u.mem_map(0xe0001000,4096)
    put(u,s['uxCriticalNesting'],0)
    def call(name,*args):
        for r,v in zip(REGS,args):u.reg_write(r,v)
        u.reg_write(UC_ARM_REG_LR,EXIT|1)
        execute(u,s[name])
        return u.reg_read(UC_ARM_REG_R0)
    fail=[]
    bus=[bytearray(256) for _ in range(3)]
    def mock(cpu,pc,size,op):
        a,b,c,n=[cpu.reg_read(r) for r in REGS]
        ret=0
        if op=='flash_word_program':
            assert FLASH<=a<FLASH+24
            put(cpu,a,b)
        elif isinstance(op,tuple):
            i,read=op
            assert a==0x78
            reg=bus[i]
            if read:
                cpu.mem_write(c,bytes(reg[b:b+n]))
            elif fail and fail[0]==b:
                fail.pop(0)
                ret=1
            else:
                reg[b:b+n]=cpu.mem_read(c,n)
        cpu.reg_write(UC_ARM_REG_R0,ret)
        cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
    def hook(pc,op):
        u.hook_add(UC_HOOK_CODE,mock,op,begin=pc&~1,end=pc&~1)
    for name in ('flash_word_program','vTaskSuspendAll','xTaskResumeAll',
                 'DC_Dst_Trigger_Enable','DC_Dst_Trigger_Disable','xTaskGetTickCount'):
        hook(s[name],name)
    devices=[s['SW6306_Dev'+n] for n in '123']
    for i,d in enumerate(devices):
        for j in range(2):hook(word(u,d+4+j*4),(i,j))
        bus[i][0x40]=0xa4
    u.ctl_flush_tb()
    def save(i,raw):
        a,b=struct.unpack('<IH',raw)
        call('limits_request',i,a,b)
        call('limits_poll',i)
        return call('limits_state',i)
    call('limits_load')
    raw=bytes([45,65,51,60,40,70])
    for i,reg in enumerate(bus):
        assert save(i,raw)==2
        assert reg[0x40]==0xe4 and list(reg[0x43:0x46])==[60,70,45]
        assert list(reg[0x49:0x4b])==[51,40] and reg[0x4f]==65
        assert not any(reg[0x46:0x49])
        before=reg[:]
        fail.append(0x49)
        assert save(i,bytes([20,50,40,55,20,30]))==3 and reg==before
        for bad in ([0,1,0,0,5,5],[50,50,0,4,5,5],[50,50,4,4,91,50]):
            u.mem_write(DATA,bytes(bad))
            assert call('power_limits',i,1,DATA)!=0 and reg==before
    call('limits_store')
    assert u.mem_read(FLASH+4,18)==raw*3
    assert save(0,bytes([100,100,0,0,90,90]))==2
    assert bus[0][0x40]==0xa4 and bus[0][0x4f]==100 and bus[0][0x44]==90
    call('limits_load')
    call('limits_get',DATA,0)
    assert u.mem_read(DATA,6)==raw
    # Only IBUS goes back to automatic. Keep the manual power and branch
    # settings through register readback and a full flash save/load cycle.
    auto=bytes([45,65,0,0,40,70])
    for i,reg in enumerate(bus):
        assert save(i,auto)==2
        assert reg[0x40]==0xa4 and reg[0x45]==45 and reg[0x4f]==65
        assert reg[0x44]==70 and reg[0x4a]==40
    call('limits_store')
    assert u.mem_read(FLASH+4,18)==auto*3
    for i in range(3):
        assert save(i,raw)==2
    call('limits_load')
    for i in range(3):
        call('limits_get',DATA,i)
        assert u.mem_read(DATA,6)==auto
        assert save(i,raw)==2
    u.mem_write(s['g_dc_output_on'],b'\1')
    assert save(2,raw)==5
    def dc(mv):
        u.mem_write(s['g_dc_volt_mv'],struct.pack('<H',mv))
        u.mem_write(s['g_dc_curr_ma'],struct.pack('<H',5000))
        u.mem_write(s['g_dc_apply_req'],b'\1')
        call('dc_ctrl_poll')
    dc(12000)
    assert bus[2][0x43]==60 and bus[2][0x40]==0xe5
    dc(24000)
    assert bus[2][0x43]==54
    print('AB'[slot],'limits: three converters, rollback, bounds, auto, persistence, DC conflict and floor OK')

if __name__=='__main__':
    for slot in range(2):check(slot)
