"""Run the host tool through the signed PD300 ARM USB and I2C2 code into a simulated receiver."""
from pathlib import Path
import hashlib
import struct
import sys
from unittest.mock import patch
from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP, UC_ARM_REG_R0
from test_bms_link import REGS, DATA
from test_arm_start import trace
from test_panel import execute, put, EXIT

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'ch582/iap'))
import send_receiver as host
import model as m

UID=b'TESTONLY'
DEV=DATA+512


class Cable:
    def __init__(self,slot,rx):
        u,s=trace(slot)
        self.cpu,self.sym,self.rx=u,s,rx
        self.writes=[]
        self.now=0
        self.idle=True
        self.answer=0
        self.reboots=0
        self.trial=None
        u.mem_map(0x40026000,4096)
        u.mem_map(0xe0001000,4096)
        u.reg_write(UC_ARM_REG_SP,0x2005e000)
        put(u,s['uxCriticalNesting'],0)
        # V7 reserved_bri, USB connection state and EP0 RX cursor are SDK ABI offsets.
        u.mem_write(s['g_sys_config']+19,b'\xc0')
        u.mem_write(s['solis_dev_ready'],b'\1')
        u.mem_write(DEV+740,b'\3')
        for name in ['usbd_ctrl_recv','usbd_ctrl_send','usbd_ctrl_unsupport','usb_connect',
                     'sleep_ctrl_on_activity','sleep_ctrl_get_state','boot_storage_busy',
                     'usb_disconnect','sys_config_flush_now','usbd_ctrl_send_status',
                     'receiver_dialog','I2C2_WriteBytes','I2C2_ReadBytes','firmware_upgrade_trigger']:
            pc=s[name]&~1
            u.hook_add(UC_HOOK_CODE,self.handler,name,begin=pc,end=pc)
        u.ctl_flush_tb()
        self.call('bt_set_mode',1)
        self.step(.1)

    def call(self,name,*args):
        for reg,val in zip(REGS,args):
            self.cpu.reg_write(reg,val)
        self.cpu.reg_write(UC_ARM_REG_LR,EXIT|1)
        execute(self.cpu,self.sym[name])
        return self.cpu.reg_read(UC_ARM_REG_R0)

    def step(self,seconds):
        self.now+=round(seconds*1000)
        if self.trial and self.rx.mode==m.TRIAL and self.now-self.trial>20000:
            self.rx.reset()
        put(self.cpu,self.sym['xTickCount'],self.now)
        self.call('solis_usb_poll',int(self.idle),int(self.idle))
        self.call('receiver_service')

    def handler(self,cpu,pc,n,name):
        a,b,c,d=[cpu.reg_read(r) for r in REGS]
        result=0
        if name=='firmware_upgrade_trigger':
            self.reboots+=1
        if name=='sleep_ctrl_get_state':result=int(not self.idle)
        if name=='usbd_ctrl_send':
            self.response=bytes(cpu.mem_read(b,c))
        if name=='usbd_ctrl_recv':
            assert c==48 and b==self.sym['rx_input']
            self.receiving=True
        if name=='usbd_ctrl_unsupport':
            self.rejected=True
        if name=='receiver_dialog' and a==2:
            result=self.answer&0xffffffff
        if name.startswith('I2C2'):
            assert a==0x58 and d==48
            if name=='I2C2_WriteBytes':
                assert b==0xa4
                msg=bytes(cpu.mem_read(c,d))
                self.writes.append(msg[3])
                self.rx.accept(msg)
                if msg[3]==m.TRY:self.trial=self.now
            else:
                assert b==0xa5
                phase=self.rx.mode
                self.rx.healthy=phase in (m.TRIAL,m.APP)
                running=self.rx.version if phase==m.APP else 0
                if phase==m.TRIAL:
                    running=struct.unpack_from('<I',self.rx.header,24)[0]
                sr=self.rx.status()[:28]+struct.pack('<4I',0,running,1,0)
                cpu.mem_write(c,m.checked(sr))
        cpu.reg_write(UC_ARM_REG_R0,result)
        cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))

    def ctrl_transfer(self,kind,op,value,index,data,timeout=0):
        self.step(.002)
        self.response=None
        self.rejected=self.receiving=False
        length=data if isinstance(data,int) else len(data)
        self.cpu.mem_write(DATA,struct.pack('<BBHHH',kind,op,value,index,length))
        self.call('usb_setup',DEV,DATA)
        if self.rejected:raise ValueError('USB stalled')
        if self.receiving:
            addr=self.sym['rx_input']
            self.cpu.mem_write(addr,data)
            put(self.cpu,DEV+384,addr+length)
            self.call('rx_received',DEV)
            return length
        return self.response


def test(slot):
    key=Ed25519PrivateKey.generate()
    pub=key.public_key().public_bytes(Encoding.Raw,PublicFormat.Raw)
    factory=m.package(key,UID,0,2,b'A'*444)
    image=m.package(key,UID,1,3,b'B'*1668)
    sha=hashlib.sha256(image).hexdigest()
    assert host.verify(image,sha,pub,UID)==(1,3)
    for data,digest,uid in ((image,'0'*64,UID),(image,sha,b'OTHERUID'),
                             (image[:-1]+b'!',None,UID),(image[:96]+bytes(64)+image[160:],None,UID)):
        try:
            host.verify(data,digest or hashlib.sha256(data).hexdigest(),pub,uid)
        except (ValueError,InvalidSignature):
            pass
        else:
            raise AssertionError('Bad receiver package accepted')
    rx=m.Receiver(key.public_key(),UID,factory)
    cable=Cable(slot,rx)
    bridge=host.Bridge(cable,UID)
    with patch.object(host.time,'sleep',cable.step),patch.object(host.time,'monotonic',lambda:cable.now/1000):
        bridge.update(image,1,3,'check')
        for target,version in ((0,3),(1,2)):
            try:
                bridge.update(image,target,version,'send')
            except ValueError as ex:
                assert 'destination' in str(ex)
            else:
                raise AssertionError('Active slot or old version accepted')
        assert not cable.writes
        cable.idle=False
        cable.call('bt_set_mode',0)
        assert not bridge.initial().flags&host.LOCKED
        bridge.initial()
        for packet in (m.frame(m.ENTER,1,payload=UID),m.frame(host.ARM,1,3,b'OTHERUID')):
            bridge.write(packet)
            assert not bridge.initial().flags&(host.ARMED|host.WAIT)
        bridge.write(m.frame(host.ARM,1,3,UID))
        assert bridge.initial().flags&host.ARMED
        assert not cable.ctrl_transfer(0xc0,0x51,0x534c,0,12)[7]
        cable.answer=-1
        cancelled=bridge.initial()
        assert not cancelled.flags&host.ARMED and cancelled.relay==4
        cable.answer=0
        bridge.write(m.frame(host.ARM,2,3,UID))
        assert bridge.initial().flags&host.ARMED
        bridge.write(m.frame(m.ENTER,2,payload=UID))
        cable.call('usb_clear',DEV)
        disconnected=bridge.initial()
        assert not disconnected.flags&host.ARMED and disconnected.relay==1
        assert not cable.writes
        bridge.write(m.frame(host.ARM,3,3,UID))
        assert bridge.initial().flags&host.ARMED
        # An expired session must release USB for another transfer.
        cable.step(11)
        expired=bridge.initial()
        assert expired.relay==3 and not expired.flags&(host.ARMED|host.WAIT)
        assert not cable.writes
        bridge.update(image,1,3,'trial')
        assert rx.active==0
        bridge.update(image,1,3,'send')
        assert rx.active==1 and cable.writes.count(m.CONFIRM)==1
        assert cable.reboots==0
        # Not home, screen off, ports busy, wired BQ. No countdown or UI approval.
        assert not cable.idle
        reply=cable.ctrl_transfer(0xc0,0x51,0x534c,0,12)
        assert reply[7]
        token=int.from_bytes(reply[8:10],'little')
        cable.ctrl_transfer(0x40,0x54,0x3244,token,0)
        cable.step(.05)
        assert cable.reboots==0
        cable.step(.05)
        assert cable.reboots==1
        print('PD300','AB'[slot],'USB authorization, disconnect, timeout rollback and confirmation OK')


if __name__=='__main__':
    test(1)
    test(0)
