"""Offline PD300 ARM -> CH582 RV32 peripheral -> WeChat JS, with mock sensors and radio."""
import binascii
from pathlib import Path
import re
import struct
import subprocess
import sys
from unicorn import Uc, UC_ARCH_RISCV, UC_MODE_RISCV32, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP, UC_ARM_REG_R0
from unicorn.riscv_const import (UC_RISCV_REG_RA, UC_RISCV_REG_PC, UC_RISCV_REG_A0,
                                 UC_RISCV_REG_A1, UC_RISCV_REG_A2, UC_RISCV_REG_A3,
                                 UC_RISCV_REG_A4, UC_RISCV_REG_A5)
from test_arm_start import trace
from test_bms_link import REGS, REPORT
from test_panel import execute, put, EXIT

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'ch582/iap'))
from test_boot import prepare, symbols, out, run, ram, stop
import model as m


def clock_packet(sequence):
    return subprocess.check_output(['node','-e',"""
        const p = require('./protocol')
        process.stdout.write(Buffer.from(p.localTime(Number(process.argv[1]),new Date(2026,11,22,21,37,0))))
    """,str(sequence)],cwd=ROOT.parent/'wechat/miniprogram')


def board(slot=1,scale=0):
    cpu, sym = trace(slot)
    cpu.mem_map(0x40026000,4096)
    cpu.reg_write(UC_ARM_REG_SP, 0x2005e000)
    put(cpu, sym['uxCriticalNesting'], 0)
    packets = []
    flash=0x0839c000
    config=sym['g_sys_config']
    def hook(u, pc, size, what):
        a,b,c,d = (u.reg_read(r) for r in REGS)
        if what=='flash_sector_erase':
            assert a==flash
            u.mem_write(a,bytes([255])*(92+32+44))
        elif what=='flash_word_program':
            assert flash<=a<flash+92+32+44
            put(u,a,b)
        elif what in ('flash_lock','flash_unlock'):
            pass
        elif what=='I2C2_ReadBytes' and b==0xaa:
            assert a==0x58 and d==76
            u.mem_write(c,bytes(76))
        elif what=='I2C2_ReadBytes':
            assert (a,b,d)==(0x58,0xa9,12)
            u.mem_write(c,clock_packet(packets[0][3]) if len(packets)==1 else b'\xff'*12)
        elif what == 'acquisition_copy':
            # ARM acq_snapshot ABI. Source timestamps advance with the test clock.
            value_size = 84  # power_acquisition v2, aligned sizeof(power_value)
            buf = bytearray(value_size + 8 + 25*4)
            if a==3:
                struct.pack_into('<Hh6hHHH',buf,0,15800,-1250,3940,3950,3950,3960,-1,-1,81,8100,10000)
            elif a==4:
                struct.pack_into('<iii',buf,0,15814000,-900000,-14232600)
            else:
                struct.pack_into('<fff',buf,0,20.04,2.13,42.69)
                buf[33:35] = bytes([0,6])
            struct.pack_into('<II6I',buf,value_size,39,0,*([now]*6))
            if a==3:
                struct.pack_into('<II25I',buf,value_size,0x1f8000,0,*([gauge_time]*25))
            u.mem_write(b,bytes(buf))
        else:
            assert (a,b)==(0x58,0xa6) and d in (40,76)
            packet=bytes(u.mem_read(c,d))
            assert binascii.crc_hqx(packet[:-2],0)==int.from_bytes(packet[-2:],'big')
            packets.append(packet)
        u.reg_write(UC_ARM_REG_R0,0)
        u.reg_write(UC_ARM_REG_PC,u.reg_read(UC_ARM_REG_LR))
    for name in ['acquisition_copy','I2C2_WriteBytes','I2C2_ReadBytes','flash_lock','flash_unlock',
                 'flash_sector_erase','flash_word_program']:
        addr=sym[name]&~1
        cpu.hook_add(UC_HOOK_CODE,hook,name,begin=addr,end=addr)
    cpu.ctl_flush_tb()
    def call(name,arg=0):
        put(cpu,sym['xTickCount'],now)
        cpu.reg_write(UC_ARM_REG_R0,arg)
        cpu.reg_write(UC_ARM_REG_LR,EXIT|1)
        execute(cpu,sym[name])
    def persist(enabled):
        call('sys_config_save')
        call('sys_config_flush_now')
        cpu.mem_write(config,bytes(68))
        call('sys_config_load')
        assert bytes(cpu.mem_read(config+10,2))==b'U\x01'
        call('bt_sharing')
        assert cpu.reg_read(UC_ARM_REG_R0)==enabled
    now=1000
    put(cpu,config,0xcafd0004)
    cpu.mem_write(config+10,b'U\x01')  # UI style survives phone and BMS saves
    cpu.mem_write(config+13,bytes([255])*3)
    persist(False)
    call('bt_set_mode',1)
    call('phone_poll')
    assert not packets
    call('bt_share',1)
    persist(True)
    call('phone_poll')
    now+=999
    call('phone_poll')
    assert len(packets)==1
    now+=1
    call('phone_poll')
    assert len(packets)==2 and packets[1][5]==15
    # The ARM reader accepts the same local calendar packet as the RV32 test.
    if packets[0][4]&64:
        from datetime import datetime
        stamp = (datetime(2026,12,22,21,37) - datetime(2000,1,1)).total_seconds()
        assert struct.unpack('<II',cpu.mem_read(sym['inbox'],8))==(stamp,now)
    now=901001
    call('bt_set_mode',0)
    cpu.mem_write(sym['g_bq40z80_online'],b'\1')
    cpu.mem_write(config+37,bytes([scale]))
    gauge_time=now
    call('phone_poll')
    assert len(packets)==3 and len(packets[-1])==76 and packets[-1][38]==1
    assert int.from_bytes(packets[-1][46:50],"big",signed=True)==-1250*(scale or 1)
    now+=4000
    call('phone_poll')
    assert not packets[-1][38] and packets[-1][4]&1
    now+=1000
    cpu.mem_write(sym['g_bq40z80_online'],b'\0')
    gauge_time=now
    call('phone_poll')
    assert len(packets)==5 and not packets[-1][38]
    call('bt_share',0)
    persist(False)
    call('phone_poll')
    assert len(packets)==6 and not packets[-1][4]
    return packets


def receiver_version(slot):
    manifest=(out/('host-'+'AB'[slot]+'.s582')).read_bytes()
    role,_,base,size,version,abi,_=m.HEADER_BODY.unpack_from(manifest)
    assert role==m.ROLE and base==m.BASE[slot] and abi==1
    assert size==len(manifest)-m.MANIFEST and version>0
    assert manifest[m.MANIFEST:]==(out/('host-'+'AB'[slot]+'.raw')).read_bytes()
    return version


def receiver(slot, packets):
    if slot is None:
        from test_arm_start import symbols as elf_symbols
        name='host-phone'
        sym=elf_symbols(ROOT/'ch582/build/host-phone.elf')
        assert '_ZN6updateL3appE' not in sym
    else:
        name='host-'+'AB'[slot]
        sym=symbols(name)
    u=Uc(UC_ARCH_RISCV,UC_MODE_RISCV32)
    u.mem_map(0,0x80000)
    u.mem_map(ram,32768)
    u.mem_map(0x40004000,4096)
    u.mem_map(0xe0000000,0x10000)
    if slot is None:
        image=(ROOT/'ch582/build/host-phone.bin').read_bytes()
        assert sym['_start']==0 and len(image)<=448*1024
        assert image[0x14:0x18]==bytes.fromhex('a9bdf9f5')
        u.mem_write(0,image)
    else:
        u.mem_write(m.BASE[slot],(out/(name+'.raw')).read_bytes())
    prepare(u,sym)
    u.mem_write(sym['_data_vma'],bytes(u.mem_read(sym['_data_lma'],sym['_edata']-sym['_data_vma'])))
    def field(n):
        return sym['_ZN5phoneL'+str(len(n))+n+'E']
    u.mem_write(field('started'),b'\1')
    if slot is not None:
        u.mem_write(sym['_ZN6updateL3appE']+32,struct.pack('<I',receiver_version(slot)))
    frame=sym['_ZN12_GLOBAL__N_15frameE']
    u.mem_write(frame,REPORT)
    adv,notices,closed=[],[],[]
    def hook(cpu,pc,size,what):
        a,b,c=(cpu.reg_read(r) for r in (UC_RISCV_REG_A0,UC_RISCV_REG_A1,UC_RISCV_REG_A2))
        result=0
        if what=='GAPRole_SetParameter':
            assert a==0x305 and b==1
            adv.append(cpu.mem_read(c,1)[0])
        elif what=='GAPRole_TerminateLink':
            closed.append(a)
        elif what=='GATTServApp_ReadCharCfg':
            result=1
        elif what=='GATT_bm_alloc':
            assert c==20
            result=ram+0x6000
        elif what=='GATT_Notification':
            _,n,p=struct.unpack('<HHI',cpu.mem_read(b,8))
            assert a==7 and n==20
            notices.append(bytes(cpu.mem_read(p,n)))
        cpu.reg_write(UC_RISCV_REG_A0,result)
        cpu.reg_write(UC_RISCV_REG_PC,cpu.reg_read(UC_RISCV_REG_RA))
    for fn in ('GAPRole_SetParameter','GAPRole_TerminateLink','GATTServApp_ReadCharCfg',
               'GATT_bm_alloc','GATT_Notification'):
        u.hook_add(UC_HOOK_CODE,hook,fn,begin=sym[fn],end=sym[fn])
    u.ctl_flush_tb()
    handler=sym['I2C_IRQHandler']
    end=handler+bytes(u.mem_read(handler,768)).index(bytes.fromhex('73002030'))
    def irq(f,v=0):
        u.mem_write(0x40004810,bytes([v,0]))
        u.mem_write(0x40004814,bytes([f,0]))
        run(u,handler,end)
    def write(data):
        irq(2)
        for v in b'\xa6'+data:
            irq(64,v)
        irq(16)
    tick_name=next(k for k in sym if k.startswith('_ZN5phoneL4tickE'))
    def tick(t):
        u.reg_write(UC_RISCV_REG_A0,t)
        # GCC specializes the constant frame pointer out of the call.
        u.reg_write(UC_RISCV_REG_A1,0xbf if '.constprop.' in tick_name else frame)
        u.reg_write(UC_RISCV_REG_A2,0xbf)
        run(u,sym[tick_name],stop)
    write(packets[0][:-1])
    tick(1)
    write(packets[0][:39]+bytes([packets[0][-1]^1]))
    tick(2)
    assert not adv
    write(packets[0])
    tick(10)
    assert adv==[1]
    u.mem_write(field('link'),b'\7\0')
    for i in range(6):
        tick(40+i*30)
    assert len(notices)==5 and adv==[1,0]
    if slot is None or receiver_version(slot)>=12:
        callback=next(v for k,v in sym.items() if k.startswith('_ZN5phoneL5writeE'))
        sample=clock_packet(packets[0][3])
        def clock_write(data,conn=7,attr=5):
            u.mem_write(ram+0x6000,data)
            for reg,value in zip((UC_RISCV_REG_A0,UC_RISCV_REG_A1,UC_RISCV_REG_A2,
                                  UC_RISCV_REG_A3,UC_RISCV_REG_A4,UC_RISCV_REG_A5),
                                 (conn,field('attrs')+attr*16,ram+0x6000,len(data),0,0)):
                u.reg_write(reg,value)
            run(u,callback,stop)
            return u.reg_read(UC_RISCV_REG_A0)
        assert clock_write(sample,8) and clock_write(sample[:-1])
        assert clock_write(sample[:-1]+bytes([sample[-1]^1]))
        assert not clock_write(sample) and clock_write(sample)
        irq(2);irq(64,0xa9)
        u.mem_write(0x40004818,b'\4\0')
        irq(2)
        assert bytes(u.mem_read(sym['_ZN12_GLOBAL__N_12txE'],12))==sample
        u.mem_write(0x40004818,b'\0\0')
        print(name,'WeChat local date, subscription, connection, CRC, single write and A9 mailbox OK')
    if slot is None:
        # Exercise ATT, CDG request and response, then notification on 3042.
        if 'TMOS_GetSystemClock' in sym:
            tm=sym['TMOS_GetSystemClock']
            u.hook_add(UC_HOOK_CODE,hook,'clock',begin=tm,end=tm)
            u.ctl_flush_tb()
        body=bytes([1,76,2])+bytes(71)
        body+=binascii.crc_hqx(body,0).to_bytes(2,'big')
        for j in range(4):
            assert not clock_write(bytes([j])+body[j*19:j*19+19],attr=7)
        irq(2);irq(64,0xaa)
        u.mem_write(0x40004818,bytes([4,0]))
        irq(2)
        assert bytes(u.mem_read(sym['_ZN12_GLOBAL__N_12txE'],76))==body
        u.mem_write(0x40004818,bytes(2))
        reply=b'SC'+bytes([76,128])+bytes(14)
        reply+=binascii.crc_hqx(reply,0).to_bytes(2,'big')
        irq(2)
        for v in bytes([0xab])+reply:irq(64,v)
        irq(16)
        tick(300)
        assert notices.pop()==reply
        print(name,'Control 3045 / AA / AB / 3042 OK')
    write(packets[0])
    tick(2600)
    assert not closed
    tick(2611)
    assert closed==[7] and len(notices)==5
    write(packets[1])
    tick(3000)
    assert len(notices)==6  # First fragment of the interrupted second snapshot.
    notices.pop()
    # A wired frame must override the old live LABMS record, even if blank.
    for i,p in enumerate(packets[2:5]):
        write(p)
        for j in range(5):tick(3100+300*i+30*j)
    assert len(notices)==20
    write(packets[5])
    tick(4500)
    assert closed==[7,7]
    if slot is not None and receiver_version(slot)>=7:
        from send_receiver import Status
        app=sym['_ZN6updateL3appE']
        output=sym['_ZN6updateL6outputE']
        version=receiver_version(slot)
        tail=struct.pack('<4I',0,version,1,0)
        saved=m.checked(m.STATUS.pack(b'SR',1,m.APP,slot,1-slot,1,0,0,version,b'TESTONLY',tail))
        u.mem_write(app,saved)
        u.mem_write(field('sharing'),b'\1')
        db=[1]
        def stack(cpu,pc,size,fn):
            if fn=='GAPRole_GetParameter':
                cpu.mem_write(cpu.reg_read(UC_RISCV_REG_A1),b'\3')
            cpu.reg_write(UC_RISCV_REG_A0,db[0] if fn=='linkDB_State' else 0)
            cpu.reg_write(UC_RISCV_REG_PC,cpu.reg_read(UC_RISCV_REG_RA))
        for fn in ('GAPRole_GetParameter','LL_SetTxPowerLevel','linkDB_State','GATTServApp_InitCharCfg'):
            u.hook_add(UC_HOOK_CODE,stack,fn,begin=sym[fn],end=sym[fn])
        u.ctl_flush_tb()
        def diag(t):
            u.reg_write(UC_RISCV_REG_A0,t)
            u.reg_write(UC_RISCV_REG_A1,frame)
            run(u,next(v for k,v in sym.items() if k.startswith('_ZN5phoneL8diagnoseE')),stop)
            assert bytes(u.mem_read(app,48))==saved
            return Status.parse(bytes(u.mem_read(output,48))).radio()
        run(u,sym['_ZN5phoneL12onAdvertisedEm'],stop)
        r=diag(4800)
        assert r['role']==3 and r['adv_events']==1 and r['tx4'] and r['notify']
        db[0]=0
        assert diag(5100)['notify'] and diag(5400)['notify']
        r=diag(5700)
        assert not r['notify'] and r['last_disconnect']==254
        u.mem_write(app+3,bytes([m.TRIAL]))
        before=bytes(u.mem_read(output,48))
        u.reg_write(UC_RISCV_REG_A0,6000)
        run(u,next(v for k,v in sym.items() if k.startswith('_ZN5phoneL8diagnoseE')),stop)
        assert bytes(u.mem_read(output,48))==before
        print(name,'radio status, live link retention, stale link cleanup and trial isolation OK')
    print(name,'malformed packet rejected, notify, duplicate timeout and stop OK')
    return b''.join(notices)


def decode(a,rx_version=14):
    build, = re.findall(r'^#define SOLIS_BUILD_NUMBER (\d+)$',
                        (ROOT/'src/solis.h').read_text(),re.MULTILINE)
    subprocess.run(['node','-e',"""
      const assert = require('node:assert/strict')
      const read = require('./protocol').assembler()
      const bytes = Buffer.from(process.argv[1],'hex')
      let packet
      for(let i=0;i<100;i+=20) packet=read(bytes.subarray(i,i+20))
      assert.equal(packet.pack.number,38065)
      assert.equal(packet.pack.mv,15814)
      assert.equal(packet.ports[0].protocol,'PD FIX')
      assert.equal(packet.ports[3].mv,15814)
      assert.equal(packet.rx,Number(process.argv[2]))
      assert.equal(packet.fw,Number(process.argv[3]))
      const view = require('./view').display(packet)
      assert.equal(view.ports[0].watts,'42.7')
      assert.equal(view.pack.span,17)
      assert.equal(view.pack.lian.charge,'开启')
      assert.equal(view.pack.lian.dischargePath,'开启')
      assert.equal(view.pack.lian.balance,'关闭')
      for(let k=1;k<4;k++){
        for(let i=k*100;i<(k+1)*100;i+=20) packet=read(bytes.subarray(i,i+20))
        if(k===1){
          assert.equal(packet.pack.ma,-1250)
          assert.equal(packet.pack.left,8100)
          assert.equal(packet.pack.full,10000)
          assert.equal(packet.pack.mv,15800)
          assert.equal(require('./view').display(packet).pack.name,'有线 BQ40Z80')
        }else assert.equal(packet.pack,null)
        assert.equal(packet.ports[3].mv,15814)
      }
      console.log('ARM and RV32 telemetry decoded by WeChat JS',packet.fw,packet.rx)
    """,a.hex(),str(rx_version),build],cwd=ROOT.parent/'wechat/miniprogram',check=True)


if __name__=='__main__':
    board(0,4)
    packets=board()
    a=receiver(0,packets)
    assert a==receiver(1,packets)
    decode(a,receiver_version(1))
