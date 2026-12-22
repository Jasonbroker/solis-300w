"""Send a signed CH582 receiver package through the PD300 APP. No ISP or BL commands."""
import argparse
from dataclasses import dataclass
import hashlib
from pathlib import Path
import secrets
import struct
import sys
import time

from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey

sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'loader'))
import send as pd
import model as m

ARM, WAIT, ARMED, LOCKED = 8, 16, 32, 64
STOPS = ('none','USB','interlock','timeout','cancelled','receiver','UID',
         'not allowed','stale','sequence','I2C write')


@dataclass(frozen=True)
class Status:
    mode: int
    active: int
    target: int
    flags: int
    session: int
    next: int
    version: int
    uid: bytes
    running: int
    relay: int

    def reason(self):
        code=self.relay&255
        cause=STOPS[code] if code<len(STOPS) else 'unknown'
        return f'{cause} ({self.relay>>8})' + ('' if self.radio() else f', next={self.next}')

    def radio(self):
        if self.mode!=m.APP or self.session or not self.flags&0x8000:
            return None
        return dict(heartbeat=self.next&255, bms_seq=self.next>>8&255,
                    bms_live=bool(self.flags&1024), sharing=bool(self.flags&256),
                    role=(self.flags>>11)&7, adv_events=self.next>>16&255,
                    notify=bool(self.flags&512), tx4=bool(self.flags&16384),
                    last_disconnect=self.next>>24)

    @staticmethod
    def parse(raw):
        pd.require(len(raw)==48 and raw==m.checked(raw[:44]),'Bad receiver status CRC or length')
        tag,abi,mode,active,target,flags,session,index,version,uid,tail=m.STATUS.unpack(raw[:44])
        err,running,loader,relay=struct.unpack('<4I',tail)
        pd.require(tag==b'SR' and abi==loader==1 and mode<=3 and target in (0,1) and
                   active in (0,1,255) and active!=target,'Unknown receiver status')
        pd.require(not err and not flags&8, f'Receiver error {err}')
        return Status(mode,active,target,flags,session,index,version,uid,running,relay)


def verify(image,sha,pub,uid):
    pd.require(hashlib.sha256(image).hexdigest()==sha.lower(),'SHA-256 mismatch')
    pd.require(m.MANIFEST < len(image) <= m.MANIFEST+m.CAPACITY,'Package size')
    role,device,base,n,version,abi,digest=m.HEADER_BODY.unpack_from(image)
    pd.require(role==m.ROLE and device==uid and base in m.BASE and abi==1,'Role, UID, slot or ABI')
    pd.require(n%4==0 and n==len(image)-m.MANIFEST and version>0,'Length or version')
    Ed25519PublicKey.from_public_bytes(pub).verify(image[96:160],image[:96])
    pd.require(hashlib.sha512(image[160:]).digest()==digest,'Bad payload')
    return m.BASE.index(base),version


class Bridge:
    def __init__(self,dev,uid):
        self.dev,self.uid=dev,uid

    def write(self,packet):
        pd.require(self.dev.ctrl_transfer(0x40,0x59,0x4253,0,packet,1500)==48,'Short USB transfer')

    def wait(self,done,timeout=4,authorized=False,delay=0.003):
        until=time.monotonic()+timeout
        last=None
        while time.monotonic()<until:
            data=bytes(self.dev.ctrl_transfer(0xc0,0x58,0x4253,0,48,1500))
            if data!=bytes(48):
                last=s=Status.parse(data)
                pd.require(s.uid==self.uid,'Wrong receiver UID')
                if not s.flags&2:
                    if authorized:
                        pd.require(s.flags&ARMED and not s.flags&LOCKED,'Transfer stopped: '+s.reason())
                    if done(s):
                        return s
            time.sleep(delay)
        raise TimeoutError(f'No matching status, last={last}')

    def initial(self):
        # Discard the first cache value and wait through a full owner task interval.
        self.wait(lambda s:True)
        time.sleep(.16)
        return self.wait(lambda s:True)

    def arm(self,sid,version):
        self.write(m.frame(ARM,sid,version,self.uid))
        print('Starting receiver update. Confirm on screen if requested by older PD300 firmware.',flush=True)
        def accepted(s):
            pd.require(s.flags&(ARMED|WAIT) and not s.flags&LOCKED,'Authorization declined')
            return s.flags&ARMED
        self.wait(accepted,60,delay=.1)

    def update(self,image,target,version,action):
        old=self.initial()
        pd.require(not old.flags&(WAIT|ARMED|LOCKED) and not old.session,'Receiver busy or USB session unavailable')
        pd.require((old.mode==m.APP and old.flags&1 and old.running==old.version)
                   or old.mode==m.LOADER,'Receiver not ready')
        pd.require(target==old.target and version>old.version,'Wrong destination or non-increasing version')
        source='AB'[old.active] if old.active<2 else 'recovery'
        print('Checked receiver',self.uid[-2:].hex('-'),'from',source,old.version,
              'to','AB'[target],version,flush=True)
        if action=='check':
            return
        sid=secrets.randbelow(0xffffffff)+1
        self.arm(sid,version)
        if old.mode==m.APP:
            self.write(m.frame(m.ENTER,sid,payload=self.uid))
            self.wait(lambda s:s.mode==m.LOADER and not s.session,9,True,.04)
        self.write(m.frame(m.OPEN,sid,payload=self.uid))
        self.wait(lambda s:s.mode==m.LOADER and s.session==sid and not s.next,authorized=True)
        total=(len(image)-m.MANIFEST+31)//32
        for frame in m.packets(image,sid):
            op=frame[3]
            i=struct.unpack_from('<I',frame,8)[0]
            final_header=op==m.HEADER and i==4
            phase=m.LOADER if op==m.HEADER and not final_header else m.RECEIVING
            expected=0 if final_header else i+1
            self.write(frame)
            try:
                self.wait(lambda s:s.session==sid and s.mode==phase and s.next==expected,
                          8 if final_header else 3,True,delay=.0015)
            except TimeoutError as exc:
                name='HEADER' if op==m.HEADER else 'DATA'
                raise TimeoutError(f'Stopped after {name} {i}, no retry. {exc}') from None
            if final_header:
                print('Manifest accepted, target erased',flush=True)
            if op==m.DATA and (i%256==0 or expected==total):
                print(f'ACK {expected}/{total}',flush=True)
        self.write(m.frame(m.TRY,sid))
        self.wait(lambda s:s.mode==m.TRIAL and s.session==sid and s.running==version and
                  s.target==target and s.active==old.active and s.flags&1,12,True,.06)
        print('Trial responded and self-test passed',flush=True)
        if action=='trial':
            print('Withholding confirmation to test timeout rollback',flush=True)
            expected_slot,expected_version=old.active,old.version
        else:
            self.write(m.frame(m.CONFIRM,sid))
            expected_slot,expected_version=target,version
        def finished(s):
            return (s.mode==m.APP and s.flags&1 and not s.flags&(ARMED|WAIT) and
                    s.active==expected_slot and s.version==s.running==expected_version)
        self.wait(finished,35 if action=='trial' else 14,delay=.12)
        time.sleep(.3)
        self.wait(finished,2)
        print('Verified running and confirmed','AB'[expected_slot],expected_version)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--serial',required=True)
    p.add_argument('--uid',required=True)
    p.add_argument('--image',type=Path)
    p.add_argument('--sha256')
    p.add_argument('--public-key',type=Path)
    group=p.add_mutually_exclusive_group(required=True)
    for name in ('status','check','trial','send'):
        group.add_argument('--'+name,action='store_const',const=name,dest='action')
    args=p.parse_args()
    uid=bytes.fromhex(args.uid.replace('-',''))
    pd.require(len(uid)==8,'Expected full receiver UID')
    if args.action!='status':
        if not (args.image and args.sha256 and args.public_key):
            p.error('Specify --image, --sha256, --public-key')
        data=args.image.read_bytes()
        target,version=verify(data,args.sha256,args.public_key.read_bytes(),uid)
    dev=pd.find(args.serial,pd.APP)
    pd.require(dev is not None,'No matching PD300 APP')
    bridge=Bridge(dev,uid)
    if args.action=='status':
        status=bridge.initial()
        print(status)
        if status.radio():
            print('Receiver BLE:', status.radio())
        if status.relay:
            print('Last relay stop:',status.reason())
    else:
        bridge.update(data,target,version,args.action)


if __name__=='__main__':
    main()
