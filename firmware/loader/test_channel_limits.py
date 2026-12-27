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

def check(slot, startup=None):
    u,s=trace(slot)
    u.reg_write(UC_ARM_REG_SP,0x2005e000)
    u.mem_map(0xe0001000,4096)
    put(u,s['uxCriticalNesting'],0)
    def call(name,*args):
        for r,v in zip(REGS,args):u.reg_write(r,v)
        u.reg_write(UC_ARM_REG_LR,EXIT|1)
        if startup=='phone':
            u.emu_start(s[name]|1,EXIT,count=20000000)
            assert u.reg_read(UC_ARM_REG_PC)==EXIT,name
        else:execute(u,s[name])
        return u.reg_read(UC_ARM_REG_R0)
    # Model the SW1 repeated-START window. The MCU's prepared DMA path
    # accepts at most eight bytes. A completed transfer still needs both
    # counters to reach zero, even if all bytes in RAM happen to match.
    port,rx,h=0x40005800,0x40026458,0x2005d000
    stock,slow=0x80504c4e,0xf0302bef
    for base in (0x40005000,0x40020000,0x40026000):u.mem_map(base,4096)
    put(u,port,0xf01)
    put(u,port+16,stock)
    put(u,0x40020010,3)
    u.mem_write(h,struct.pack('<8I',port,0,0,5,1,0,rx-20,rx))
    history,partial,corrupt=[],[],[]
    fail=[]
    writes=[]
    samples=[]
    bus=[bytearray(256) for _ in range(3)]
    def mock(cpu,pc,size,op):
        a,b,c,n=[cpu.reg_read(r) for r in REGS]
        ret=0
        if op=='solis_sw6306_sample':
            samples.append(b)
        elif op=='flash_sector_erase':
            assert a==FLASH-68 and startup=='phone'
            cpu.mem_write(a,b'\xff'*2048)
        elif op=='flash_word_program':
            assert (FLASH-68 if startup=="phone" else FLASH)<=a<FLASH+24+32+44+44
            if startup=='phone':assert word(cpu,a)==0xffffffff
            if fail and fail[0]==a:
                fail.pop(0)
                ret=1
            else:put(cpu,a,b)
        elif isinstance(op,tuple):
            i,read=op
            assert a==0x78
            reg=bus[i]
            if read:
                cpu.mem_write(c,bytes(reg[b:b+n]))
                if i==1 and (startup=='phone' or (startup=='delayed' and b in (42,64,72))):
                    h2=h+128
                    cpu.mem_write(h2,struct.pack('<8I',port+0x400,c,n,5,1,0,rx,rx+20))
                    put(cpu,port+0x404,0x02000478 | n<<16)
                    cpu.reg_write(UC_ARM_REG_R0,h2)
                    cpu.reg_write(UC_ARM_REG_R1,5)
                    cpu.reg_write(UC_ARM_REG_PC,s['__wrap_i2c_wait_end']|1)
                    return
                if i==0:
                    history.append((b,n,word(cpu,port+16)))
                    if n>8 or history[-1][2]!=slow or (startup=='timeout' and b==8):
                        ret=18
                    else:
                        if n==8 and corrupt and corrupt[0]==b:
                            corrupt.pop(0)
                            cpu.mem_write(c+5,b'\x00')
                        remaining=int(bool(partial and partial[0]==b))
                        if remaining:partial.pop(0)
                        put(cpu,h+4,c)
                        put(cpu,h+8,n)
                        put(cpu,rx+4,remaining)
                        put(cpu,port+4,0x02000478 | n<<16)
                        cpu.reg_write(UC_ARM_REG_R0,h)
                        cpu.reg_write(UC_ARM_REG_R1,5)
                        cpu.reg_write(UC_ARM_REG_PC,s['__wrap_i2c_wait_end']|1)
                        return
            elif fail and fail[0]==b:
                fail.pop(0)
                ret=1
            else:
                if b==0x28 and startup=='phone':
                    reg[0x12]=cpu.mem_read(c,1)[0]&2
                writes.append(b)
                if not (startup in ('ignored','delayed') and b==8):
                    reg[b:b+n]=cpu.mem_read(c,n)
        cpu.reg_write(UC_ARM_REG_R0,ret)
        cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
    def hook(pc,op):
        u.hook_add(UC_HOOK_CODE,mock,op,begin=pc&~1,end=pc&~1)
    for name in ('flash_word_program','vTaskSuspendAll','xTaskResumeAll',
                 'DC_Dst_Trigger_Enable','DC_Dst_Trigger_Disable','xTaskGetTickCount'):
        hook(s[name],name)
    if startup=='phone':
        for name in ('flash_lock','flash_unlock','flash_sector_erase'):hook(s[name],name)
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
    def counters():
        return s['port_stats']+3*64 if slot is None else call('startup_page',18)
    def limit_report():
        return word(u,counters()+15*4)
    call('sw1_bind_limit_reads')
    call('limits_load')
    if startup=='phone':
        for base in (0x1ffff000,0xe0042000,0x40002000,0x40007000):
            u.mem_map(base,4096)
        from test_phone_settings import exercise
        return exercise(u,s,call,bus,writes,fail)
    if startup:
        # Empty simulated MCU system memory. Run the actual linked converter.
        for base in (0x1ffff000,0xe0042000,0x40002000,0x40007000):
            u.mem_map(base,4096)
        u.mem_write(s['g_sys_config']+4,bytes([0,0,4]))
        if startup=='retained':bus[0][8]=0x8c
        if startup=='partial':partial.append(8)
        if startup=='nack':fail.append(8)
        callbacks=bytes(u.mem_read(devices[0]+4,8))
        rc=call('sw1_start')
        assert history[0]==(8,1,slow) and word(u,port+16)==stock
        assert bytes(u.mem_read(devices[0]+4,8))==callbacks
        expected={'cold':0,'retained':0,'ignored':0,'delayed':0,'nack':1,'partial':19,'timeout':18}[startup]
        assert rc==expected,(startup,rc)
        assert (call('limits_state',0)==4)==bool(expected)
        if expected:
            assert writes[-1]==0xff and 0x40 not in writes and 0x28 not in writes
        else:
            assert 0x40 in writes and bus[0][0x45]==100
        changed=startup in ('cold','ignored','delayed')
        assert writes.count(8)==int(changed)
        assert sum(reg==8 for reg,_,_ in history)==1
        startup_reads=len(history)
        if changed:
            hook(s['solis_sw6306_sample'],'solis_sw6306_sample')
            hook(s['sleep_ctrl_get_state'],'sleep_ctrl_get_state')
            u.ctl_flush_tb()
            call('acquisition_init',0)
            clk=0x2005b200
            u.mem_write(clk,bytes(80))
            def poll(ms,state):
                put(u,clk,ms)
                put(u,s['xTickCount'],ms)
                bus[0][0x18]=state
                bus[0][0x1d]=0x42 if state else 0
                call('port_sample',clk,0,0)
            poll(450,0)
            poll(500,0x28)  # busy, do not switch banks
            assert sum(reg==8 for reg,_,_ in history)==1
            if startup=='delayed':
                assert bus[0][8]==0
                bus[0][8]=0x8c  # model the latch after the startup window
            poll(550,0)
            poll(600,0)
            assert sum(reg==8 for reg,_,_ in history)==2
            assert writes.count(8)==1
        if slot is not None:
            report=struct.unpack('<16I',u.mem_read(call('sw1_snapshot',0),64))
            assert report[0]==0x32385753 and report[15]==(256 if startup=="ignored" else expected)
            assert report[1]==report[5]==startup_reads
            if changed:
                assert (report[6]>>10)&511==0x18c
                assert (report[6]>>20)&511==(0x100 if startup=='ignored' else 0x18c)
            if startup in ('partial','timeout','nack'):
                assert report[3]==((2 if startup=='nack' else 1)<<24 | 0x080100 | expected)
        if slot is not None and startup=='delayed':
            def page(n):
                return struct.unpack('<16I',u.mem_read(call('sw1_snapshot',n),64))
            bus[0][0x2a:0x2d]=bytes([0,4,8])
            history.clear()
            poll(650,0x28)
            assert page(5)[0]==0
            poll(700,0x88)
            assert samples[-1]==7
            assert page(5)[:5]==(0x38305753,700,1,0x80400,0x420088)
            assert page(6)[:3]==(700,700,700) and page(6)[9:11]==(28,0)
            poll(750,0x88)
            poll(800,0)
            assert page(5)[2]==1
            assert [r for r,_,_ in history if r in (42,64,72)]==[42,64,72]
            partial.append(42)
            poll(850,0x88)
            assert page(5)[2]==2 and page(5)[3]>>24 and page(6)[15]==2
            if slot==1 and call('sw1_snapshot',8):
                # USB2 fault at startup, no USB1 or duplicate capture.
                orig=page(5)
                u.mem_write(clk,bytes(80))
                bus[1][0x18:0x1a]=bytes([0x40,0x84])
                bus[1][0x1d]=0x80
                bus[1][0x2a:0x2d]=bytes([8,0,0])
                for ms in (900,950):
                    put(u,clk,ms)
                    put(u,s['xTickCount'],ms)
                    call('port_sample',clk,1,0)
                assert page(8)[:5]==(0x38305753,900,1,8,0x808440),page(8)
                assert page(9)[10]==0 and page(9)[15]==1 and page(5)==orig
        print(slot, 'SW1 start', startup, 'OK')
        return
    usb1=bytes([45,100,0,0,90,90])
    state=save(0,usb1)
    assert state==2,(state,history)
    assert limit_report()==0x77a42d64
    assert history==[(0x40,1,slow),(0x40,8,slow),(0x48,8,slow)]
    assert bus[0][0x45]==45 and bus[0][0x4f]==100 and word(u,port+16)==stock
    call('limits_store')
    assert u.mem_read(FLASH+4,6)==usb1
    other=bytes([30,100,0,0,90,90])
    for fault in (partial,corrupt):
        fault.append(0x48 if fault is partial else 0x40)
        assert save(0,other)==3 and not fault
        assert bus[0][0x45]==45 and word(u,port+16)==stock
    partial.extend([0x48,0x48])
    assert save(0,other)==4 and not partial
    assert limit_report()==0x78481013
    assert word(u,counters()+4*4)==0  # not counted as a bad ADC
    call('limits_store')
    assert u.mem_read(FLASH+4,6)==usb1
    assert save(0,usb1)==2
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
    # Exercise the confirmed setpoint path, including a carry between REG41/42.
    def apply(mv,ma,live=1):
        assert call('limits_dc_apply',live,mv,ma)
        assert struct.unpack('<H',u.mem_read(s['g_dc_volt_mv'],2))[0]==mv
        call('dc_ctrl_poll')
        assert int.from_bytes(bus[2][0x41:0x43],'little')==mv//10
        assert bus[2][0x43]==ma//50
    apply(24010,2700)
    apply(12790,3000)
    apply(12800,3000)
    apply(12340,2550)
    apply(27300,2350)
    for mv,ma in [(4990,500),(27310,500),(12001,500),(12000,220),
                  (12000,150),(12000,3050),(24000,2750)]:
        assert not call('limits_dc_apply',1,mv,ma)
    assert not call('limits_dc_apply',0,5000,200)
    call('dc_ctrl_set_output',0)
    assert not call('limits_dc_apply',1,5000,200)
    assert not call('limits_dc_apply',0,5000,200)
    u.mem_write(s['g_dc_apply_req'],bytes(1)) # shutdown completed
    u.mem_write(s['g_dc_in_on'],bytes([1]))
    assert not call('limits_dc_apply',0,5000,200)
    u.mem_write(s['g_dc_in_on'],bytes(1))
    apply(5000,200,0)
    print('factory' if slot is None else 'AB'[slot],'limits: USB1 45 W, split RX, partial DMA, mismatch, diagnostics, three converters, rollback, bounds, auto, persistence, DC conflict and floor OK')

if __name__=='__main__':
    for slot in range(2):check(slot)
