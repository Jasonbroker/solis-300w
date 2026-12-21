"""Run the linked timer setup, diagnostics and auxiliary-task schedule on Cortex-M4.
Virtual time advances on vTaskDelay. Peripherals are modeled, not timed.
"""
from contextlib import redirect_stdout
import io
import struct
import sys
from pathlib import Path
from unittest.mock import patch
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_PC
from unicorn.arm_const import UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP
import startup
import test_arm_start as arm
from test_panel import execute, put, word, EXIT

RTC, DWT, TMR2, SYSTICK = 0x40002800, 0xe0001000, 0x40000000, 0xe000e010


def test_fault(cpu, app, call, h, port, rx, control=False):
    # V7 +43 RX snapshot. Inject each raw IRQ flag prior to the SDK clear.
    put(cpu, h+8, 1)
    put(cpu, h+16, 0)
    put(cpu, port+4, 0x02010478)
    put(cpu, port+16, 0x80504c4e)
    put(cpu, 0x40020010, 1)
    for bit in range(8, 14):
        put(cpu, port+24, 0x8001 | 1 << bit)
        put(cpu, h+20, 0)
        call('__wrap_i2c_err_irq_handler', h)
        assert word(cpu, h+20) == 19
        assert word(cpu, port+28) == 1 << bit
    put(cpu, port+24, 0x8001)
    page = call('startup_page', 13)
    assert struct.unpack('<12I', cpu.mem_read(page, 48)) == (
        6, 0x8101, 0x02010478, 0x80504c4e, 0, 1, 1, 1, 1, 1, 1, 1)
    # Count the calls to the linked SDK. Three complete chunks plus one
    # final poll distinguish a real early return from a spent timeout.
    wait = app['i2c_wait_end'] & ~1
    cpu.ctl_flush_tb()  # SDK wait previously ran without the entry hook.
    calls = []
    hook = cpu.hook_add(UC_HOOK_CODE, lambda u,*_:calls.append(u.reg_read(UC_ARM_REG_R1)),
                        begin=wait, end=wait)
    def run(address=0x478, status=0x8001, error=19, remaining=0, dma=0, done=0):
        put(cpu, port+4, 0x02010000 | address)
        put(cpu, port+24, status)
        put(cpu, h+8, 1 | remaining << 16)
        put(cpu, h+16, done)
        put(cpu, h+20, error)
        put(cpu, rx+4, dma)
        calls.clear()
        cpu.reg_write(UC_ARM_REG_R0, h)
        cpu.reg_write(UC_ARM_REG_R1, 0xc000)
        cpu.reg_write(UC_ARM_REG_LR, EXIT | 1)
        cpu.emu_start(app['__wrap_i2c_wait_end']|1, EXIT, count=1000000)
        assert cpu.reg_read(UC_ARM_REG_PC) == EXIT
        assert cpu.reg_read(UC_ARM_REG_R0) == (error if done else 18)
        return sum(n+1 for n in calls)
    assert run() == (0xc001 if control else 0x8000), calls
    if control:
        assert calls == [0xc000], calls  # one full SDK wait
    for kw in [dict(error=0), dict(error=17), dict(status=0x8021), dict(status=0x8011),
               dict(remaining=1), dict(dma=1), dict(status=1), dict(address=0x416)]:
        assert run(**kw) == 0xc001, kw
    run(done=1, error=0)
    run(done=1, error=19)
    cpu.hook_del(hook)
    assert struct.unpack('<4I', cpu.mem_read(call('startup_page', 13)+48, 16)) == (1, 8, 1, int(not control))
    print('SW1 raw IRQ flags, ARLOST, NACK/partial/BQ wait and completed reads OK')


def test_sw1_probe(cpu, app, call, port):
    pa, pb = 0x40020000, 0x40020400
    stock, slow = 0x80504c4e, 0x80504cef
    def snapshot(index):
        return struct.unpack('<16I', cpu.mem_read(call('startup_page', index), 64))

    # test_fault left the SW1 timeout armed. Only PA1 output open drain
    # qualifies; an unrelated GPIO must still receive exactly its own write.
    put(cpu, pa, 4)
    put(cpu, pa+4, 2)
    put(cpu, pa+16, 1)
    writes = []
    def release(u, pc, size, data):
        writes.append((u.reg_read(UC_ARM_REG_R0),u.reg_read(UC_ARM_REG_R1)))
        put(u, DWT+4, (word(u, DWT+4)+200)&0xffffffff)
        put(u, pa+16, 3)
    addr = app['gpio_bits_set'] & ~1
    handler = cpu.hook_add(UC_HOOK_CODE, release, begin=addr, end=addr)
    for gpio, mask in ((pa, 2), (pb, 1)):
        cpu.reg_write(UC_ARM_REG_R1, mask)
        call('__wrap_gpio_bits_set', gpio)
        assert word(cpu, gpio+24) == mask
    cpu.hook_del(handler)
    assert writes == [(pa,2), (pb,1)]
    assert snapshot(16)[6:10] == (1,200,0,1), snapshot(16)
    # Stuck line, stopped DWT. The probe must have an independent loop limit.
    put(cpu, pa+16, 1)
    cpu.reg_write(UC_ARM_REG_R1, 1)
    call('sw1_probe_timeout',0)
    cpu.reg_write(UC_ARM_REG_R1, 2)
    call('__wrap_gpio_bits_set',pa)
    assert snapshot(16)[13] == 1

    put(cpu, pa+16, 3)
    put(cpu, port, 0xf01)
    put(cpu, port+16, stock)
    seen = []
    def read(u, pc, size, data):
        assert (u.reg_read(UC_ARM_REG_R0), u.reg_read(UC_ARM_REG_R1),
                u.reg_read(UC_ARM_REG_R3)) == (0x78, 0x1c, 2)
        assert word(u,port) == 0xf01
        seen.append(word(u,port+16))
        if result == 18:  # driver recovered the peripheral itself
            put(u, port+16, stock)
        u.reg_write(UC_ARM_REG_R0, result)
        u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))
    addr = app['I2C2_ReadBytes'] & ~1
    handler = cpu.hook_add(UC_HOOK_CODE, read, begin=addr, end=addr)
    for n in range(400):
        result = (0,18,17,0)[n%4]
        put(cpu,port+24,0x8000 if n==16 else 0)
        assert call('sw1_probe_port') == result
        expected = slow if n < 384 and (n//8)%6 in (2,3) and n!=16 else stock
        assert len(seen)==n+1 and seen[-1]==expected, (n,seen[-1])
        assert word(cpu,port+16)==stock and word(cpu,port)==0xf01
    cpu.hook_del(handler)
    assert snapshot(15) == (384,1,0,0) + (64,32,32,0)*2 + (63,32,32,1), snapshot(15)
    print('SW1 stock/control/long-low, busy skip, stop at 384, return codes and bounded SDA observations OK')


def test_sample(cpu, app, call, h, port, rx):
    # Exercise the actual SW6306 port callback. Only the physical read is
    # faked, including the wait that reports partial DMA or a complete frame.
    dev, pa, stock = app['SW6306_Dev1'], 0x40020010, 0x80504c4e
    original = word(cpu, dev+8)
    assert original == app['I2C2_ReadBytes'] | 1
    clocks = [0xf0302bef,0xf0302bff,0xf03027ef,0xf03035ef,0xf0352bef,0xf0c02bef]
    seen = []
    def read(u, *args):
        reg, ptr = u.reg_read(UC_ARM_REG_R1), u.reg_read(UC_ARM_REG_R2)
        seen.append((reg, word(u,port+16)))
        if reg==0x31 and u.reg_read(UC_ARM_REG_R0)==0x78 and not result:
            u.mem_write(ptr,struct.pack('<H',raw))
            put(u,h+4,ptr)
            put(u,h+8,2)
            put(u,rx+4,partial)
            put(u,h+16,1)
            put(u,h+20,0)
            put(u,port+4,0x02020478)
            u.reg_write(UC_ARM_REG_R0,h)
            u.reg_write(UC_ARM_REG_R1,5)
            u.reg_write(UC_ARM_REG_PC,app['__wrap_i2c_wait_end']|1)
            return
        if result==18:
            put(u,port+16,stock)  # driver recovery
        u.reg_write(UC_ARM_REG_R0,result)
        u.reg_write(UC_ARM_REG_PC,u.reg_read(UC_ARM_REG_LR))

    def page(i):
        return struct.unpack('<16I',cpu.mem_read(call('startup_page',i),64))

    def invoke(reg,expected,addr=0x78):
        cpu.reg_write(UC_ARM_REG_R1,reg)
        cpu.reg_write(UC_ARM_REG_R2,h+120)
        cpu.reg_write(UC_ARM_REG_R3,2)
        n=len(seen)
        if 'solis_sw6306_sample' in app:
            assert call('read_sw1',addr)==(19 if partial else result)
        else:
            assert call('sample_read',addr)==result
        assert seen[n:]==[(reg,expected)] and word(cpu,port+16)==stock

    pc=original & ~1
    handler=cpu.hook_add(UC_HOOK_CODE,read,begin=pc,end=pc)
    put(cpu,port,0xf01)
    put(cpu,port+16,stock)
    put(cpu,pa,3)
    if 'solis_sw6306_sample' in app:
        put(cpu,port+24,0)
        result,raw,partial=0,2100,0
        invoke(0x18,stock,0x16)  # BQ stays on the original clock
        invoke(0x1c,clocks[0])
        invoke(0x31,clocks[0])
        partial=1
        invoke(0x31,clocks[0])
        assert page(18)[4]==1
        partial=0
        result=18
        invoke(0x31,clocks[0])
        put(cpu,pa,1)
        invoke(0x1c,stock)
        cpu.hook_del(handler)
        print('Scheduled SW1 clock, BQ bypass, partial DMA rejection and recovery OK')
        return
    for n in range(386):
        result,raw,partial=0,2100,0
        put(cpu,port+24,0x8000 if n==8 else 0)
        call('sw_sample_begin')
        assert word(cpu,dev+8)==app['sample_read'] | 1
        k=(n//8)%12
        clk=clocks[min(k,11-k)] if n<384 else clocks[0]
        before=len(seen)
        assert call('sw6306_read_port_status',dev)==0
        assert seen[before:]==[(0x1c,stock if n==8 else clk)]
        assert word(cpu,port+16)==stock and word(cpu,port)==0xf01
        if n==0:
            invoke(0x18,stock,0x16)  # BQ
            invoke(0x48,stock)       # other register
            put(cpu,pa,1)
            invoke(0x18,stock)       # SDA held low
            put(cpu,pa,3)
        if n<5:
            for i in range(6):
                if i==4:
                    if n==1:partial=1
                    if n==2:result=18
                    if n==3:raw=0xffff
                invoke(0x31,clk)
                if result:break
                raw,partial=2100,0
        call('sw_sample_end')
        assert word(cpu,dev+8)==original
    cpu.hook_del(handler)
    assert page(15)[:6]==(384,0,0,386,5,2),page(15)
    assert [page(i)[1] for i in range(16,23)]==[64]*6+[2]
    assert [page(i)[2] for i in range(16,23)]==[1,1,0,0,0,0,0]
    assert page(16)[7:]==(5,2,0,0,0,0,2,0,3),page(16)
    # Channel 9 can update before the host sees the end of that round.
    for last, end, valid, expected in [(68137,68041,2,'本轮刚更新'),
                                       (0xfffffff0,12,2,'距更新 28 ms'),
                                       (0,10000,0,'尚无有效读数')]:
        progress=list(page(15))
        progress[5:8]=valid,last,end
        text=io.StringIO()
        with redirect_stdout(text):
            startup.sample_report(lambda i: progress if i==6 else page(i+9))
        assert expected in text.getvalue()
    print('SW1 telemetry clock, BQ bypass, busy/held lines, timeout, partial DMA, invalid IC and callback restore OK')


def test_gap(cpu, app, call, port):
    # Execute the wrapper and the real command write, including a DWT wrap.
    original_dwt=word(cpu,DWT+4)
    def tick(u,*args):
        put(u,DWT+4,(word(u,DWT+4)+288)&0xffffffff)
    hook=cpu.hook_add(UC_HOOK_MEM_READ,tick,begin=DWT+4,end=DWT+4)
    save=cpu.context_save()
    def transmit(base=port,addr=0x78,start=0x2400,tc=True):
        cpu.context_restore(save)
        put(cpu,base+24,0x8040 if tc else 0x8000)
        put(cpu,base+4,0)
        put(cpu,DWT+4,0xfffff000)
        sp=cpu.reg_read(UC_ARM_REG_SP)-8
        cpu.reg_write(UC_ARM_REG_SP,sp)
        put(cpu,sp,start)
        cpu.reg_write(UC_ARM_REG_R1,addr)
        cpu.reg_write(UC_ARM_REG_R2,2)
        cpu.reg_write(UC_ARM_REG_R3,0x02000000)
        call('__wrap_i2c_transmit_set',base)
        assert word(cpu,base+4)==(0x02020000 | addr | start)
        return (word(cpu,DWT+4)-0xfffff000)&0xffffffff
    assert transmit(addr=0x16)==0  # BQ
    assert transmit(start=0x2000)==0  # write
    assert transmit(base=0x40005c00)==0  # USB2
    assert transmit(tc=False)==0
    assert 240*288<=transmit()<=243*288
    cpu.hook_del(hook)
    cpu.context_restore(save)
    put(cpu,DWT+4,original_dwt)
    p=struct.unpack('<16I',cpu.mem_read(call('startup_page',15),64))
    assert p[9:13]==(0x38344753,1,0,1),p
    print('Repeated START gap on SW1 RX only, no change for BQ, TX or USB2')


def test_trace(cpu, app, call, h, port, rx, control=False):
    pa = 0x40020010
    clocks = (0x80504c4e,0x80504cef,0x8050ef4e,0x8050efef,0xf0302bef,0xf030efef)
    gap = '__wrap_i2c_transmit_set' in app
    if gap:
        test_gap(cpu, app, call, port)
        clocks=(clocks[0],)*3+(clocks[4],)*3
    def page(index):
        return struct.unpack('<16I', cpu.mem_read(call('startup_page',index),64))

    # Inject digital transitions during the actual linked wait. No IRQs
    # required: drive the SDK fields normally written by DMA/STOP/error.
    edges, seen = [], []
    def pin(u, kind, addr, size, value, data):
        if not edges:
            return
        level = edges.pop(0)
        put(u,pa,level)
        put(u,DWT+4,(word(u,DWT+4)+100)&0xffffffff)
        if len(edges)==3:
            put(u,h+8,2)
            put(u,rx+4,0)
        if not edges:
            put(u,h+16,0 if result else 1)
            put(u,h+20,19 if result else 0)

    def read(u, addr, size, data):
        assert (u.reg_read(UC_ARM_REG_R0),u.reg_read(UC_ARM_REG_R1),u.reg_read(UC_ARM_REG_R3))==(0x78,0x1c,2)
        seen.append(word(u,port+16))
        if n in (0,1):
            put(u,h+4,h+120)
            put(u,h+120,0xffff if n else 0)
            put(u,h+8,0x20002)
            put(u,rx+4,2)
            put(u,h+16,0)
            put(u,h+20,0)
            put(u,port+4,0x02020478)
            edges.extend([0,1]*10 + ([0,1] if result else [2,3,2,0,1,3]))
            u.reg_write(UC_ARM_REG_R0,h)
            u.reg_write(UC_ARM_REG_R1,5)
            u.reg_write(UC_ARM_REG_PC,app['__wrap_i2c_wait_end']|1)
        else:
            if result==18:
                put(u,port+16,clocks[0])
            u.reg_write(UC_ARM_REG_R0,result)
            u.reg_write(UC_ARM_REG_PC,u.reg_read(UC_ARM_REG_LR))
    pc=app['I2C2_ReadBytes']&~1
    handler=cpu.hook_add(UC_HOOK_CODE,read,begin=pc,end=pc)
    sampler=cpu.hook_add(UC_HOOK_MEM_READ,pin,begin=pa,end=pa)
    put(cpu,port,0xf01)
    put(cpu,port+16,clocks[0])
    for n in range(400):
        result=(0,18,17,0)[n%4]
        put(cpu,pa,3)
        put(cpu,port+24,0x8000 if n==8 else 0)
        assert call('sw_trace_port',0)==result and not edges
        k=(n//8)%12
        group=min(k,11-k) if not control and n<384 and n!=8 else 0
        assert (len(seen),seen[-1],word(cpu,port+16))==(n+1,clocks[group],clocks[0])
    cpu.hook_del(sampler)
    cpu.hook_del(handler)
    assert page(15)[:3]==(384,0,0)
    if control:
        assert page(16)+page(17)[:8]==(191,96,96,1)+(0,)*20
        assert page(15)[9:13]==(0x32323056,0,1,0)
    else:
        assert page(16)+page(17)[:8]==(32,16,16,0)+(31,16,16,1)+(32,16,16,0)*4
        if gap:
            assert page(15)[13:]==(0,1,0)
    for i, expected in enumerate([7,5]):
        p=page(18+i)
        assert p[0]>=12 and p[1]==100 and p[-1]&7==expected, p
        assert p[3]&255==(18 if i else 0)
    # Only a successful fifth two-byte ADC reception can refresh IC1.
    put(cpu,h+4,h+120)
    put(cpu,h+8,2)
    for sample, rc, count in [(2100,0,5),(2100,18,5),(0xffff,0,5),(2100,0,4)]:
        put(cpu,h+120,sample)
        call('sw_trace_adc',1)
        for i in range(count):
            cpu.reg_write(UC_ARM_REG_R1,rc if i==4 else 0)
            call('sw_trace_result',h)
        call('sw_trace_adc',0)
    assert page(15)[3:8]==(4,3,1,10000,10000), page(15)
    print('SW1', 'fixed timing' if control else 'six timing groups', 'busy skip, DMA+STOP/error tails and IC freshness OK')


def run(slot, loader):
    cpu, app = arm.trace(slot, loader)
    control = b'v0.2.2+47 Next BL-' in (arm.out/'AB'[slot]/'app.bin').read_bytes()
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
        assert pages in (9,13,15,18,19,23,29,32,44,45,48,49,50,51,52,53) and call('startup_page', pages) == 0
        assert word(cpu, app['uxCriticalNesting']) == 0
        assert startup.rtc(0x5a0000) is None and startup.rtc(256) is None

        if pages >= 13:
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
            if pages in (50,51,52,53):
                # Publish a complete GUI window over a DWT wrap. The whole
                # loop is 60 ms but only 20 ms is inside lv_timer_handler.
                put(cpu,DWT+4,0xffff0000)
                call('startup_gui_begin')
                call('gui_profile_render',1)
                call('task_profile_flush',4800)
                put(cpu,DWT+4,288000*20-65536)
                call('gui_profile_render',0)
                put(cpu,DWT+4,288000*60-65536)
                call('startup_gui_end')
                w=struct.unpack('<16I',cpu.mem_read(call('startup_page',49),64))
                assert w[1:3]==(10000,2) and w[4:7]==(60000,20000,20000),w
                assert w[8:14]==(1,1,4800,1,1,40000),w
                assert w[15]==2
                if pages>=52:
                    phases=struct.unpack('<16I',cpu.mem_read(call('startup_page',51),64))
                    assert phases[10:14]==(20000,0,40000,0),phases
                    call('gui_profile_render',1)
                    put(cpu,DWT+4,word(cpu,DWT+4)+288000*18)
                    assert not call('gui_slice_due') and call('gui_slice_due')
                if pages>=51:
                    for duration in (30000,30001):
                        cpu.reg_write(UC_ARM_REG_R1,int(duration>30000))
                        call('detail_profile',288*duration)
                    limits=struct.unpack('<16I',cpu.mem_read(call('startup_page',50),64))
                    assert limits[6:13]==(2,1,30001,1,1,20000,0),limits
                put(cpu, DWT+4, hz*6-124)
            if pages >= 15:
                test_fault(cpu, app, call, h, port, rx, control)
            if pages == 18:
                test_sw1_probe(cpu, app, call, port)
            if pages in (19,23,29,44,45,48,49,50,51,52,53):
                test_sample(cpu, app, call, h, port, rx)
            if pages == 32:
                test_trace(cpu, app, call, h, port, rx, control)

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
        if pages >= 13:
            if pages >= 15:
                assert 'BUSERR=1 ARLOST=1' in buf.getvalue()
                assert f'提前结束 {int(not control)}' in buf.getvalue()
                if control:
                    assert '原厂库对照' in buf.getvalue() and '其中 FF FF 1 次' in buf.getvalue()
                    assert '15/5 成功' not in buf.getvalue()
            if pages == 18:
                assert '384/384' in buf.getvalue() and '63/127' in buf.getvalue()
                assert '最快 0.69 µs' in buf.getvalue() and '未见高电平 1' in buf.getvalue()
            if pages in (19,29,44,45,48,49,50,51,52,53):
                assert 'USB3 50 ms 调度' in buf.getvalue() and 'ADC 未收齐' in buf.getvalue()
            if pages in (45,48,49,50,51,52,53):
                assert 'BQ 单笔限时 50 ms' in buf.getvalue()
            if pages in (50,51,52,53):
                assert 'GUI 窗口 0–10000 ms' in buf.getvalue()
                assert '显示 4800 像素/1 次提交' in buf.getvalue()
            if pages == 23:
                assert '持续 27/5' in buf.getvalue() and '有效正温度 2 次' in buf.getvalue()
            if pages == 32:
                assert '返回 18，SDK 错误 19' in buf.getvalue() and '正温度有效 1 次' in buf.getvalue()
            assert '等待 3  超时 2' in buf.getvalue()
            assert 'STS=00008004' in buf.getvalue() and 'DMA 剩余 1' in buf.getvalue()
            assert '循环内累计 1.0 ms' in buf.getvalue()
            if 'startup_ina_sample' in app:
                assert '最长间隔 3101 ms' in buf.getvalue() and '各 2 / 1 次' in buf.getvalue()
                assert '读取失败 1，超范围 0，显示沿用 1，显示过期 1' in buf.getvalue()
            print('I2C2 timeout, preserved first snapshot, 10 s limit and GUI elapsed OK')
        print('Timing record, first event, RTC rollover, DWT wrap, read-only USB decode OK')

    services = 'acquisition_init' in app
    if services:call('acquisition_init')
    scheduled = 'solis_sw6306_sample' in app
    masks = []
    # Execute the real task with a known time of first valid voltage. Zero
    # cost for sensor and GPIO calls, no preemption. This is a lower bound.
    def hook(u, pc, size, name):
        nonlocal now, first, published
        value = 0
        if name == 'vTaskDelay':
            now += u.reg_read(UC_ARM_REG_R0)
            if scheduled:
                put(u,app['xTickCount'],now)
        elif name == 'solis_sw6306_sample':
            steps.append((name,now))
            masks.append(u.reg_read(UC_ARM_REG_R1))
            value = 2 if now == 60 else 0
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
            value = 17 if now == (110 if scheduled else 160) else 0
        elif name in ('soc_update','bq40z80_poll','acquisition_gauge_tick'):
            u.emu_stop()
            return
        u.reg_write(UC_ARM_REG_R0, value)
        u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))

    for name in ['vTaskDelay','battery_monitor_init','battery_monitor_update',
                 'battery_get_total_voltage_mv','soc_init','Fan_Enable','Fan_Disable',
                 'soc_update','startup_mark','I2C2_Master_Init','vTaskSuspendAll',
                 'xTaskResumeAll','sw6306_init','bq40z80_detect','sw6306_read_port_status',
                 'sw6306_read_system_status','sw6306_read_adc','solis_sw6306_sample','sw6306_read_status_all',
                 'bq40z80_is_online','bq_config_df_busy','bq_config_poll','bq_config_get_status',
                 'bq_view_poll','bq40z80_poll','acquisition_gauge_tick']:
        if name in app:
            addr = app[name] & ~1
            cpu.hook_add(UC_HOOK_CODE, hook, name, begin=addr, end=addr)
    state = cpu.context_save()
    # bq_connected is byte 50 of the V7 68-byte configuration.
    cpu.mem_write(app['g_sys_config']+50, b'\x01')
    now, steps = 0, []
    cpu.emu_start(app['task_i2c_hw2_func']|1, EXIT, count=50000)
    if services:
        assert cpu.reg_read(UC_ARM_REG_PC)==app['acquisition_gauge_tick'] & ~1
        assert steps==[('bq40z80_detect',60),('solis_sw6306_sample',60)] and masks==[7], (steps,masks)
    else:
        assert cpu.reg_read(UC_ARM_REG_PC) == app['bq40z80_poll'] & ~1
        adc = 'solis_sw6306_sample' if scheduled else 'sw6306_read_adc'
        assert steps == [('bq40z80_detect',60)] + [(adc,t) for t in (60,110,160,210)], steps
        if scheduled:
            assert masks == [3,2,4,0], masks
        print('I2C2, zero-cost sensors: BQ detect at 60 ms, first poll at',now,'ms')
        if 'startup_page' in app:
            status = struct.unpack('<16I', cpu.mem_read(call('startup_page'), 64))
            expected = ((0,4,0xff020000,17<<24,0xff000000,0xffff0000,0) if scheduled
                        else (0,4,0,18<<16,17<<24,0,0))
            assert status[9:] == expected, status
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
