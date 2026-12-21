"""Exercise the linked FreeRTOS, SDK and SW6306 scheduling hooks with modeled MMIO."""
from pathlib import Path
import struct
import sys
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_WRITE, UC_HOOK_MEM_READ
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2,
    UC_ARM_REG_R3, UC_ARM_REG_LR, UC_ARM_REG_SP, UC_ARM_REG_PC, UC_ARM_REG_PRIMASK,
    UC_ARM_REG_BASEPRI)
from test_arm_start import out, trace
from test_panel import EXIT, put, word

I2C2, I2C3, DWT = 0x40005800, 0x40005c00, 0xe0001004
SLOW, STOCK = 0xf0302bef, 0x80504c4e
H, BUF, RX, REPORT = 0x2005b000, 0x2005b100, 0x2005b200, 0x2005b300


def check(slot,loader):
    u,app=trace(slot,loader)
    for base in (0x40005000,0xe0001000):
        u.mem_map(base,4096)
    sp=0x2005e000
    u.reg_write(UC_ARM_REG_SP,sp)
    # trace() stops at main, before the scheduler enables interrupts.
    u.reg_write(UC_ARM_REG_PRIMASK,0)
    u.reg_write(UC_ARM_REG_BASEPRI,0)
    put(u,app["uxCriticalNesting"],0)
    suspended=app['uxSchedulerSuspended']
    put(u,app['task_i2c_hw2_handle'],2)
    put(u,app['task_i2c_hw3_handle'],3)

    def call(name,*args):
        for reg,arg in zip((UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3),args):
            u.reg_write(reg,arg)
        for i,arg in enumerate(args[4:]):
            put(u,sp+4*i,arg)
        u.reg_write(UC_ARM_REG_LR,EXIT|1)
        u.emu_start(app[name]|1,EXIT,count=2500000)
        assert u.reg_read(UC_ARM_REG_PC)==EXIT,name
        return u.reg_read(UC_ARM_REG_R0)

    def stats():
        call('sw1_guard_report',REPORT)
        magic,*values=struct.unpack('<6I',u.mem_read(REPORT,24))
        assert magic==0x32354753
        return values

    early='detail_profile' in app
    staged='solis_sw1_prepare_dma' in app
    dual='read_sw2' in app
    def run(case,port=I2C2,addr=0x78,clock=SLOW,owner=2,length=2,reg_addr=0x1c):
        # Sentinel transfer count distinguishes setup before TDC from the SDK path.
        u.mem_write(RX,struct.pack('<4I',0,99,0,0))
        at_tdc=[]
        def waiting(cpu,*_):
            if cpu.reg_read(UC_ARM_REG_R2)==0x40:
                at_tdc.append((word(cpu,RX)&3,word(cpu,port)&0x8000,word(cpu,RX+4)))

        call('bus_switch',owner)
        before=stats()
        put(u,DWT,0xffff0000)
        u.mem_write(H,struct.pack('<8I',port,BUF,length<<16,5,0,0,RX-20,RX))
        put(u,port,1)
        put(u,port+4,0)
        put(u,port+16,clock)
        put(u,port+24,{'busy':0x8000,'nack':0x10,'timeout':2,
                       'late':2,'frozen':2}.get(case,0x42))
        events=[]
        def record(cpu,which):
            events.append((which,word(cpu,suspended)))
            assert not cpu.reg_read(UC_ARM_REG_PRIMASK) and not cpu.reg_read(UC_ARM_REG_BASEPRI),(case,events,cpu.reg_read(UC_ARM_REG_PRIMASK),cpu.reg_read(UC_ARM_REG_BASEPRI))

        def tx(cpu,*_):
            record(cpu,'register')
            elapsed={'late':785 if early else 455,'frozen':0}.get(case,296)
            put(cpu,DWT,(0xffff0000+288*elapsed)&0xffffffff)

        def resume(cpu,*_):
            record(cpu,'resume')
            if case=='ok':
                assert word(cpu,port)&0x8090==0x8090  # DMA and error IRQ enabled
            if case=='late':
                put(cpu,port+24,0x42)  # still inside the SDK poll, allow it to finish

        def start(cpu,access,address,size,value,_):
            if value&0x2000:record(cpu,'read' if value&0x400 else 'write')

        pc=app['xTaskResumeAll']&~1
        hooks=[u.hook_add(UC_HOOK_MEM_WRITE,tx,begin=port+40,end=port+40),
               u.hook_add(UC_HOOK_MEM_WRITE,start,begin=port+4,end=port+4),
               u.hook_add(UC_HOOK_CODE,resume,begin=pc,end=pc)]
        # Count actual Thumb instructions from the last TDC status read to
        # the repeated START register write. This is not a cycle estimate.
        trace_cost = case=='ok' and port==I2C2 and addr==0x78 and clock==SLOW and owner==2 and length==2
        span=[]
        if trace_cost:
            def count(cpu,*_):
                if len(span)==1:
                    span[0]+=1
            def tdc(cpu,*_):
                if events and events[-1][0]=='register':
                    span[:]=[0]
            def restart(cpu,access,address,size,value,_):
                if value&0x2400==0x2400:
                    span.append(0)
            hooks.extend([u.hook_add(UC_HOOK_CODE,count),
                          u.hook_add(UC_HOOK_MEM_READ,tdc,begin=port+24,end=port+24),
                          u.hook_add(UC_HOOK_MEM_WRITE,restart,begin=port+4,end=port+4)])
            u.ctl_flush_tb()
        if staged:
            w=app['solis_bq_wait_flag']&~1
            hooks.append(u.hook_add(UC_HOOK_CODE,waiting,begin=w,end=w))
        result=call('__wrap_i2c_memory_read_dma',H,1,addr,reg_addr,BUF,length,17000 if case=='frozen' else 10)
        for hook in hooks:u.hook_del(hook)
        if trace_cost:
            assert len(span)==2 and span[0]>0,span
            print('USB1 TDC to repeated START instructions', span[0])
            u.ctl_flush_tb()
        expected={'busy':1,'nack':2,'timeout':4,'frozen':4}.get(case,0)
        assert result==expected and word(u,suspended)==0,(case,result,events)
        counts=stats()
        delta=[n-m for n,m in zip(counts,before)]
        active=port==I2C2 and addr==0x78 and clock==SLOW and owner==2
        second=dual and port==I2C3 and owner==3 and addr==0x78 and reg_addr==0x31 and length==2 and clock==SLOW
        active=active or second
        armed=int(active and case!='busy' and (early or case!='nack'))
        if port==I2C3:
            assert not any(delta), (case,delta)
        else:
            assert delta[:4]==[armed,armed,int(case in ('late','frozen')),int(active and result!=0)],(case,delta,events)
        expected_events=[]
        if case!='busy':expected_events.append(('write',armed if early else 0))
        if case not in ('busy','nack'):expected_events.append(('register',armed))
        if armed and case!='ok':expected_events.append(('resume',1))
        if not result:expected_events.append(('read',armed if case=='ok' else 0))
        if armed and case=='ok':expected_events.append(('resume',1))
        assert events==expected_events,(case,events,expected_events)
        if not result:
            assert word(u,RX+4)==length and word(u,port+4)==0x02002400|(length<<16)|addr
        if staged:
            if case in ('nack','busy'):
                assert not at_tdc
            else:
                assert at_tdc==[(0,0,length if active and length<=8 else 99)],(case,at_tdc)
            if result:
                assert not (word(u,RX)&3 or word(u,port)&0x8000)
            else:
                assert word(u,RX)&3==3 and word(u,port)&0x8000
                assert word(u,RX+8)==port+0x24 and word(u,RX+12)==BUF

    for case in ('ok','busy','nack','timeout','late','frozen','ok'):
        run(case)
    run('ok',addr=0x16)
    run('ok',port=I2C3,owner=3)
    if dual:
        for case in ('ok','busy','nack','timeout','late','frozen','ok'):
            run(case,port=I2C3,owner=3,reg_addr=0x31)
        for override in (dict(owner=2),dict(addr=0x16),dict(length=1),dict(clock=STOCK)):
            run('ok',port=I2C3,reg_addr=0x31,**({'owner':3}|override))
    run('ok',owner=3)
    run('ok',clock=STOCK)
    assert stats()==([6,6,2,4,785*288] if early else [5,5,2,4,455*288]),stats()
    print('Guard', 'AB'[slot], 'SDK ACK, DMA enabled before release, error exits, DWT wrap, late/frozen, BQ, USB2, wrong task, stock OK')
    if staged:
        for length in (1,2,8,9):
            run('ok',length=length)
        page=call('startup_page',52)
        assert word(u,page+48)==8,word(u,page+48)
        print('Disabled channel before TDC, error exits, owner and length isolation OK')
    # Start at the actual ADC callback, then interrupt the calling task
    # after the SDK armed DMA but before its first call to wait_end.
    u.mem_map(0x40020000,4096)
    put(u,0x40020010,3)
    put(u,app['xTickCount'],11000)
    call('bus_switch',2)
    def until(start,stop):
        u.ctl_flush_tb()
        u.emu_start(start|1,stop&~1,count=50000)
        assert u.reg_read(UC_ARM_REG_PC)==stop&~1,hex(u.reg_read(UC_ARM_REG_PC))

    def early_stop(remaining, *, port=I2C2, software=None, wrong_buffer=False, wrong_length=False,
                   other_address=False, interleave=False, slow=True):
        buf,channel=(BUF,RX) if port==I2C2 else (BUF+0x400,RX+0x400)
        call('bus_switch',2 if port==I2C2 else 3)
        put(u,port,1)
        put(u,port+16,STOCK)
        put(u,port+24,0x42)
        u.reg_write(UC_ARM_REG_R0,0x78)
        u.reg_write(UC_ARM_REG_R1,0x31)
        u.reg_write(UC_ARM_REG_R2,buf)
        u.reg_write(UC_ARM_REG_R3,2)
        u.reg_write(UC_ARM_REG_LR,EXIT|1)
        until(app['read_sw1' if port==I2C2 else 'read_sw2'],app['__wrap_i2c_memory_read_dma'])
        handle=u.reg_read(UC_ARM_REG_R0)
        u.mem_write(handle,struct.pack('<8I',port,buf,2,5,0,0,channel-20,channel))
        until(app['__wrap_i2c_memory_read_dma'],app['__wrap_i2c_wait_end'])
        assert word(u,port+16)==(SLOW if slow else STOCK)
        assert word(u,port+4)==0x02022478 and word(u,handle+4)==buf
        assert word(u,suspended)==0 and word(u,channel+4)==2
        ctx=u.context_save()
        if interleave:
            # While USB2 is waiting, run a full USB1 transfer on another stack.
            # Its short DMA result must not overwrite USB2's buffer identity.
            u.reg_write(UC_ARM_REG_SP,sp-0x1000)
            assert early_stop(1,port=I2C2)==19
            call('bus_switch',3)
            assert word(u,port+16)==SLOW and word(u,channel+4)==2
            u.context_restore(ctx)
        # Model DMA's counters, but let the linked SDK handle STOP itself.
        put(u,buf,2100)
        put(u,channel+4,remaining)
        put(u,handle+8,2|((remaining if software is None else software)<<16))
        put(u,port+24,0x21)
        call('i2c_evt_irq_handler',handle)
        assert word(u,handle+16)==1 and word(u,port+4)&0x3ff==0
        if wrong_buffer:put(u,handle+4,buf+4)
        if wrong_length:put(u,handle+8,1)
        if other_address:put(u,port+4,0x16)
        put(u,port+24,1)
        u.context_restore(ctx)
        until(app['__wrap_i2c_wait_end'],EXIT)
        assert word(u,port+16)==STOCK
        return u.reg_read(UC_ARM_REG_R0)

    if dual:
        put(u,0x40020410,(1<<13)|(1<<4))
        assert early_stop(0,port=I2C3)==0
        assert early_stop(1,port=I2C3)==19
        for bad in ('wrong_buffer','wrong_length','other_address'):
            assert early_stop(0,port=I2C3,**{bad:True})==19
        print('USB2 ADC guard, disabled DMA, STOP identity and stock timing restore OK')
    full,partial=early_stop(0),early_stop(1)
    print('STOP before wait', 'AB'[slot], 'full / partial result',full,partial)
    legacy=b'v0.3.0-beta.2+52 Next BL-' in (out/'AB'[slot]/'app.bin').read_bytes()
    assert full==(19 if legacy else 0) and partial==19
    assert early_stop(0,software=1)==19 and early_stop(1,software=0)==19
    for bad in ('wrong_buffer','wrong_length','other_address'):
        assert early_stop(0,**{bad:True})==19
    if not legacy:
        snapshot=struct.unpack('<16I',u.mem_read(call('startup_page',18),64))
        assert snapshot[11:15]==(0x33354353,4,1,3) and snapshot[4]==6,snapshot
        print('Completion identity, independent DMA/SDK counters, address and buffer checks OK')
    if dual:
        assert early_stop(0,port=I2C3,interleave=True)==0
        assert early_stop(1,port=I2C3,interleave=True)==19
        for pin in (4,13):
            put(u,0x40020410,1<<pin)
            assert early_stop(0,port=I2C3,slow=False)==0
        print('Interleaved USB1/2 reads isolated; stock clock retained on low SDA or SCL')


if __name__=='__main__':
    for slot in range(2):
        check(slot,Path(sys.argv[1]) if len(sys.argv)>1 else out)
