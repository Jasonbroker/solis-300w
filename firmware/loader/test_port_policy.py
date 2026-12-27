"""Exercise the linked app, including the new archive and the I2C DMA guards.

Use after loader/build_loader.py --services. Does not touch real hardware.
"""
import struct
import zlib
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP, UC_ARM_REG_R0
from test_arm_start import trace
from test_panel import execute, put, word, EXIT
from test_channel_limits import REGS

PHONE=0x0839c000 + 68 + 24 + 32
STORE=PHONE+44
BUF=0x2005a000
SP=0x2005e000
READ,APPLY,PD,UFCS,PROFILE=0,1,2,3,6
OK,BUSY,IO,UNKNOWN,INVALID,AUTO,WRONG,NO_UFCS=range(8)

def test_slot(slot):
    cpu,names=trace(slot)
    for page in (0xe0001000,0x40005000,0x40020000,0x40026000):
        cpu.mem_map(page,4096)
    cpu.reg_write(UC_ARM_REG_SP,SP)
    put(cpu,names['uxCriticalNesting'],0)
    put(cpu,0x40020010,3)
    put(cpu,0x40020410,(1<<13)|(1<<4))
    cpu.mem_write(PHONE,b'\xff'*88)
    low=[bytearray(256) for i in range(3)]
    high=[bytearray(256) for i in range(3)]
    bank=[False]*3
    writes,partial,flash,traffic,fail=[],[],[],[],[]
    devices=[names['SW6306_Dev'+str(i)] for i in range(1,4)]
    for i in range(2):
        port=0x40005800+i*0x400
        put(cpu,port,0xf01)
        put(cpu,port+16,0x80504c4e)
    def call(name,*args):
        for r,v in zip(REGS,args):cpu.reg_write(r,v)
        for i,v in enumerate(args[4:]):put(cpu,SP+4*i,v)
        cpu.reg_write(UC_ARM_REG_LR,EXIT|1)
        execute(cpu,names[name])
        assert cpu.reg_read(UC_ARM_REG_SP)==SP
        return cpu.reg_read(UC_ARM_REG_R0)
    def mock(u,pc,size,op):
        a,b,c,n=[u.reg_read(r) for r in REGS]
        ret=0
        if op=='flash_word_program':
            assert STORE<=a<STORE+44 and a%4==0
            flash.append(a)
            put(u,a,b)
        elif isinstance(op,tuple):
            i,read=op
            assert a==0x78 and 0<n<=7
            data=(high if bank[i] else low)[i]
            traffic.append((i,read,b,n))
            if read:
                u.mem_write(c,bytes(data[b:b+n]))
                if i<2:
                    rx=0x40026458+i*40
                    dev=0x40005800+i*0x400
                    assert word(u,dev+16)==0xf0302bef
                    h=0x2005c000+i*128
                    remaining=int(bool(partial and partial[0]==(i,b)))
                    if remaining:partial.pop()
                    u.mem_write(h,struct.pack('<8I',dev,c,n,5,1,0,rx-20,rx))
                    put(u,rx+4,remaining)
                    put(u,dev+4,0x02000478 | n<<16)
                    u.reg_write(REGS[0],h)
                    u.reg_write(REGS[1],5)
                    u.reg_write(UC_ARM_REG_PC,names['__wrap_i2c_wait_end']|1)
                    return
            else:
                v=u.mem_read(c,n)[0]
                assert n==1
                if b==0xff and not v:bank[i]=False
                elif not bank[i] and b in (0x23,0x24):
                    if (b,v)==(0x24,0x81):bank[i]=True
                else:
                    data[b]=v
                    writes.append((i,bank[i],b,v))
                    if fail and fail[0]==(i,b):
                        fail.pop(0)
                        ret=1
        u.reg_write(UC_ARM_REG_R0,ret)
        u.reg_write(UC_ARM_REG_PC,u.reg_read(UC_ARM_REG_LR))
    def hook(pc,op):
        cpu.hook_add(UC_HOOK_CODE,mock,op,begin=pc&~1,end=pc&~1)
    for name in ('flash_word_program','xTaskGetTickCount','vTaskSuspendAll','xTaskResumeAll'):
        hook(names[name],name)
    for i,d in enumerate(devices):
        for j in range(2):hook(word(cpu,d+4+j*4),(i,j))
    cpu.ctl_flush_tb()
    def submit(i,op,mask=0,on=0,v=0):
        assert call('protocols_request',i,op,mask,on,v)==1
        assert call('protocols_request',i,READ,0,0,0)==0
        call('protocols_view',BUF,i)
        assert cpu.mem_read(BUF+15,1)==bytes([32])
        call('protocols_poll',i)
        assert not any(bank)
        for n in range(2):assert word(cpu,0x40005810+0x400*n)==0x80504c4e
        call('protocols_view',BUF,i)
        assert cpu.mem_read(BUF+14,1)==bytes([op])
        return cpu.mem_read(BUF+15,1)[0]
    call('sw1_bind_limit_reads')
    call('limits_load')
    call('protocols_store')
    assert not traffic and not flash
    for i in range(3):
        assert submit(i,READ)==OK
        assert not writes and word(cpu,BUF)&(15<<24)==0
        assert submit(i,APPLY,1<<24)==AUTO
        assert submit(i,APPLY,7<<28)==NO_UFCS
        assert not writes
        low[i][0x1d]=2
        assert submit(i,APPLY,1)==BUSY
        low[i][0x1d]=0
        if i<2:
            partial.append((i,0x1f))
            assert submit(i,READ)==IO and not partial
        high[i][8]=0x8e
        assert submit(i,PROFILE)==OK and call('protocols_profiles',i,BUF)
        assert cpu.mem_read(BUF+38,2)==bytes([0,6])
        # The diagnostics page must transfer every named group through the
        # same DMA owner, including 0x117 and a split eight-byte window.
        low[i][0x40:0x48]=bytes(range(8))
        high[i][0x17]=0xcb
        for g in range(19):
            assert submit(i,PROFILE+1+g)==OK
            assert call('protocols_group',i,g,BUF)
            assert not call('protocols_group',i,(g+1)%19,BUF)
            if g==3:assert bytes(cpu.mem_read(BUF,8))==bytes(range(8))
            if g==11:assert cpu.mem_read(BUF,1)[0]==0xcb
        assert not call('protocols_request',i,PROFILE+1+19,0,0,0)
        if i<2:
            partial.append((i,0x17))
            assert submit(i,PROFILE+1+11)==IO and not partial
            assert not call('protocols_group',i,11,BUF)
        assert not writes
        assert submit(i,APPLY,5,0,12)==OK
        assert high[i][0x1f]==8 and high[i][0x20]==2
        assert not call('protocols_profiles',i,BUF)
        writes.clear()
        fail.append((i,0x1f))
        assert submit(i,APPLY,1,1)==IO and high[i][0x1f]==8 and not fail
        writes.clear()
        low[i][0x1d]=0x82
        low[i][0x18:0x1a]=b'\x18\x88'
        low[i][0xf]=0x17
        assert submit(i,UFCS)==WRONG and not writes
        assert submit(i,PD)==OK and writes==[(i,False,0x2e,1)]
        writes.clear()
    for flag in ('g_dc_output_on','g_dc_in_on','g_mppt_in_on','g_input_apply_req','g_dc_apply_req'):
        cpu.mem_write(names[flag],b'\1')
        touched=len(traffic)
        assert submit(2,READ)==34 and submit(2,APPLY,1)==34 and submit(2,PROFILE)==34
        assert submit(2,PROFILE+1)==34
        assert len(traffic)==touched
        cpu.mem_write(names[flag],b'\0')
    call('protocols_store')
    record=bytes(cpu.mem_read(STORE,44))
    assert flash==[STORE+i for i in range(0,44,4)]
    assert word(cpu,STORE)==0x31505253 and zlib.crc32(record[:-4])==word(cpu,STORE+40)
    assert record[4:-4]==struct.pack('<III',5,0,12)*3
    assert cpu.mem_read(PHONE,44)==b'\xff'*44
    # An intact preview record may be imported only into a blank new slot.
    cpu.mem_write(PHONE,record)
    cpu.mem_write(STORE,b'\xff'*44)
    flash.clear()
    call('limits_load')
    assert not call('phone_bound') and not flash
    call('phone_store',BUF)
    assert not any(cpu.mem_read(BUF,44))
    call('protocols_store')
    assert flash==[STORE+i for i in range(0,44,4)]
    assert cpu.mem_read(PHONE,88)==record*2
    for idx in range(44):
        bad=bytearray(record)
        bad[idx]^=1
        cpu.mem_write(STORE,bytes(bad))
        flash.clear()
        call('protocols_load')
        call('protocols_store')
        assert not flash
        cpu.mem_write(STORE,b'\xff'*44)
        cpu.mem_write(PHONE,bytes(bad))
        call('protocols_load')
        call('protocols_store')
        assert not flash
        cpu.mem_write(PHONE,record)
    # If two records exist the new one wins, even when the older one is valid.
    alternate=record[:4]+struct.pack('<III',1,1,0)*3
    alternate+=struct.pack('<I',zlib.crc32(alternate))
    cpu.mem_write(PHONE,alternate)
    cpu.mem_write(STORE,record)
    call('protocols_load')
    cpu.mem_write(STORE,b'\xff'*44)
    call('protocols_store')
    assert record==bytes(cpu.mem_read(STORE,44))
    assert cpu.mem_read(PHONE,44)==alternate
    print('AB'[slot],'SW profiles, 19 groups, DMA, rollback, replay, migration and independent 44-byte records OK')

if __name__=='__main__':
    for i in range(2):test_slot(i)
