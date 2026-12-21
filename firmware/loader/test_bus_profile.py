"""Replay known intervals, preemption and serial samples against +51 ARM code."""
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import struct
import sys
from unicorn import UC_HOOK_MEM_READ
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP
import startup
from test_arm_start import trace, out
from test_panel import put, word, execute, EXIT


def check(slot,loader):
    u,app = trace(slot,loader)
    dwt,port,pa = 0xe0001004,0x40005800,0x40020010
    for base in (0xe0001000,0x40005000,0x40020000):
        u.mem_map(base,4096)
    regs = (UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3)
    u.reg_write(UC_ARM_REG_SP,0x2005e000)

    def call(name,*args):
        for reg,value in zip(regs,args):
            u.reg_write(reg,value)
        if len(args)==5:
            put(u,u.reg_read(UC_ARM_REG_SP),args[4])
        u.reg_write(UC_ARM_REG_LR,EXIT|1)
        execute(u,app[name])
        return u.reg_read(UC_ARM_REG_R0)

    def page(k):
        return struct.unpack('<16I',u.mem_read(call('startup_page',k),64))

    def at(us):
        put(u,dwt,(0xffff0000+288*us)&0xffffffff)

    def switch(who,us):
        at(us)
        call('bus_switch',who)

    put(u,app['task_i2c_sw_handle'],1)
    put(u,app['task_i2c_hw2_handle'],2)
    put(u,app['task_i2c_hw3_handle'],3)
    switch(1,0)
    call('bus_begin',2)
    switch(1,100)
    switch(2,500)
    switch(1,180500)
    at(225000)
    call('bus_end',2)
    assert page(20)[:8]==(1,225000,45000,225000,45000,1,1,0),page(20)
    h,buf,rx=0x2005c000,0x2005c100,0x2005c200
    u.mem_write(h,struct.pack('<8I',port,buf,2,5,0,0,rx-20,rx))
    switch(2,225100)
    for rc in (0,18):
        offset=230000+rc*1000
        at(offset)
        call('__wrap_i2c_transmit_set',port,0x78,1,0,0x2000)
        assert word(u,port+4)==0x12078
        at(offset+290)
        call('__wrap_i2c_data_send',port,0x1c)
        if rc:
            switch(1,offset+300)
            switch(2,offset+1500)
        at(offset+(1510 if rc else 600))
        call('__wrap_i2c_transmit_set',port,0x78,2,0x02000000,0x2400)
        assert word(u,port+4)==0x02022478
        bits='011110010'+('111111110111111110' if rc else '000000010000000101')
        signals=[int(b)*2+scl for b in bits for scl in (0,1)]
        u.mem_write(buf,b'\xff\xff' if rc else b'\1\2')
        put(u,h+16,0)
        def pins(cpu,*_):
            if not signals:
                put(cpu,h+16,1)
            else:
                put(cpu,pa,signals.pop(0))
            put(cpu,dwt,word(cpu,dwt)+288)
        hook=u.hook_add(UC_HOOK_MEM_READ,pins,begin=pa,end=pa)
        call('bus_capture',h)
        u.hook_del(hook)
        call('bus_received',h,rc)
        j=8 if rc else 0
        assert page(27)[j:j+4]==(27,288,int(bits,2),0xffff if rc else 0x102),page(27)
    assert page(23)==(1,0,0,0,1,1,0,0,0,0,1,1,0,1,1,1),page(23)
    assert page(25)[4:6]==(1,0) and page(25)[14:]==(0,1),(page(25),page(27))
    call('__wrap_i2c_transmit_set',port,0x16,1,0,0x2000)
    call('__wrap_i2c_data_send',port,0x1c)
    call('__wrap_i2c_transmit_set',port,0x16,2,0x02000000,0x2400)
    call('bus_received',h,0)
    assert page(23)[0]==1
    text=StringIO()
    with redirect_stdout(text):
        startup.profile_report(lambda k:page(9+k))
    assert '离核 180.000' in text.getvalue() and 'DMA FFFF' in text.getvalue()
    assert '300–319 0/1' in text.getvalue() and '≥1000 1/1' in text.getvalue()
    if 'solis_sw1_prepare_dma' in app:
        assert not any(page(52))
        for i,controller in enumerate((port,0x40005c00)):
            put(u,h,controller)
            for n,gap in enumerate((149,150,299,300)):
                at(0)
                call('__wrap_i2c_transmit_set',controller,0x78,1,0,0x2000)
                call('__wrap_i2c_data_send',controller,0x31)
                at(gap)
                call('__wrap_i2c_transmit_set',controller,0x78,2,0x02000000,0x2400)
                call('bus_received',h,18 if n==i*3 else 0)
        assert page(52)[:12]==(1,1,2,0,1,0,1,0,2,0,1,1),page(52)
        print('ADC-only restart buckets at 149/150/299/300 us and independent USB1/2 counts OK')
    if 'boot_cost' in app:
        for scan,cycles in ((1,288001),(1,288),(0,288*66502)):
            call('boot_cost',scan,cycles)
        assert page(52)[13:]==(1001,66502,1)
        call('startup_restart_status',8,0)
        assert page(12)[14]==0x66000008
        assert startup.restart_status(page(12)[14])=='XT30 / 无拦截'
        call('startup_restart_status',6,3)
        assert startup.restart_status(page(12)[14])=='USB2 / 端口条件或非首页、息屏'
    if 'task_profile_flush' in app:
        assert page(48)[:13]==(1,0,180000,0,0,0,0,180000,0,0,0,180000,0)
        put(u,app['task_lvgl_gui_handle'],4)
        put(u,app['task_breath_led_handle'],5)
        switch(1,300000)
        call('bus_begin',2)
        switch(4,301000)
        call('task_profile_flush',480*40)
        switch(4,301500)
        switch(5,304000)
        switch(2,309000)
        switch(3,311000)
        switch(6,315000)
        switch(1,321000)
        at(322000)
        call('bus_end',2)
        assert page(48)==(2,3000,182000,4000,5000,6000,3000,180000,4000,5000,6000,200000,19200,0,0,4),page(48)
        text=StringIO()
        with redirect_stdout(text):
            startup.task_report(lambda k:page(k+9))
        assert 'GUI 平均 1.500' in text.getvalue() and '9600 像素' in text.getvalue()
        print('USB3 task attribution, grouped tasks, per-round peaks and flush counts OK')
    print('CPU switch/wrap, same task, two RX outcomes, 27 pin samples, BQ exclusion, USB report OK')


if __name__=='__main__':
    for slot in (0,1):
        check(slot,Path(sys.argv[1]) if len(sys.argv)>1 else out)
