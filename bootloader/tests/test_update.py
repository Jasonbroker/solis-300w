"""USB doubles for the public one-command updater. No PyUSB lookup."""
import contextlib
import hashlib
import io
import struct
from unittest.mock import patch
from cryptography.exceptions import InvalidSignature
import update as u


class Device:
    def __init__(self,public,before,mode):
        self.public,self.running,self.bcdDevice = public,before,mode
        self.out = []
        self.frame,self.page = 0,0 if mode==u.MENU else 2
        self.token,self.selected,self.accepted,self.done = 123,False,True,False

    def ctrl_transfer(self,kind,cmd,value,index,data,timeout):
        if kind==0x40:
            self.out.append((cmd,index))
            if cmd==0x54:
                assert self.bcdDevice==u.send.APP and index==self.token and self.token
                return 0
            if cmd==0x68:
                assert self.bcdDevice==u.MENU and index==0x4b02 and value==17
                self.page=2
                return 0
            if cmd==0x65:
                assert self.page==2 and index==0x5301 and not self.selected
                self.selected=self.accepted
                return 0
            assert cmd==0x61 and self.selected and self.frame==index and len(data)==1024
            assert data==self.running[index*1024:index*1024+1024].ljust(1024,b'\xff')
            self.frame+=1
            self.done=self.frame*1024>=len(self.running)
            return len(data)
        assert kind==0xc0
        if cmd==0x51:
            return b'SOLIS3\x03\x01'+struct.pack('<I',self.token)
        if cmd==0x55:
            return self.running[:32]
        if cmd==0x62:
            return self.public
        if cmd==0x67:
            menu=self.bcdDevice==u.MENU
            return struct.pack('<4sH10BII',b'SMU2',17,self.page,menu,
                               3 if self.page==2 else 1,1 if self.page==2 else 255,
                               2 if self.done else 0,1 if self.selected else 255,
                               2 if self.done else 0,int(menu),255,3 if menu else 1,self.frame,500)
        assert cmd==0x60
        state=2 if self.done else int(bool(self.frame))
        return b'SLB2\1'+bytes([self.selected,state,0])+struct.pack('<HBB',self.frame,0,0xa0|self.selected<<6)


def stopped(fn):
    try:
        fn()
    except (ValueError, InvalidSignature):
        return
    raise AssertionError('Expected update to stop')


def check(folder,public):
    path=folder/'slot-B.sdev'
    raw=path.read_bytes()
    sha=hashlib.sha256(raw).hexdigest()
    (folder/'SHA256SUMS').write_text(sha+'  slot-B.sdev\n')
    target=u.load(folder,public)
    current=u.load(path,public,current=True)
    stopped(lambda:u.load(folder/'slot-A.sdev',public,hashlib.sha256((folder/'slot-A.sdev').read_bytes()).hexdigest()))
    stopped(lambda:u.load(path,public,'0'*64))
    stopped(lambda:u.load(path,bytes(32)))
    serial='000000000001'
    def attempt(write=True):
        u.update(serial,public,target,current,write)
    with contextlib.redirect_stdout(io.StringIO()):
        app=Device(public,raw,u.send.APP)
        boot=Device(public,raw,u.send.BOOT)
        with patch.object(u,'find',return_value=app), patch.object(u.send,'wait_for',side_effect=[boot,app]):
            app.token=0
            stopped(attempt)
            app.token=123
            app.running=bytes(32)
            stopped(attempt)
            app.running=raw
            attempt(False)
            assert not app.out and not boot.out
            attempt()
            assert app.out==[(0x54,123)]
            frames=[(0x61,i) for i in range((len(raw)+1023)//1024)]
            assert boot.out==[(0x65,0x5301),*frames]
        menu=Device(public,raw,u.MENU)
        with patch.object(u,'find',return_value=menu), patch.object(u.send,'wait_for',side_effect=AssertionError):
            attempt(False)
            assert not menu.out
            attempt()
            assert menu.out==[(0x68,0x4b02),(0x65,0x5301),*frames]
        reject=Device(public,raw,u.send.BOOT)
        reject.accepted=False
        with patch.object(u,'find',return_value=reject):
            stopped(attempt)
            assert reject.out==[(0x65,0x5301)]
        with patch.object(u,'find',side_effect=[app,boot]):
            stopped(attempt)
            assert app.out==[(0x54,123)]
    print('USB preflight, Busy, SHA, current ID, key, B receipt, frame sequence and KEY0 lock OK')
