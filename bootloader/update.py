"""Single-command U02 signed B update. Never write A, flash a BL or fall back to MSC."""
import argparse
from dataclasses import dataclass
import fcntl
import hashlib
import os
from pathlib import Path
import re
import struct
import sys
import time
from cryptography.exceptions import InvalidSignature

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'firmware/loader'))
import send
from send import require

MENU, DISK = 0x0312, 0x0313
B = 1


def version(data, slot):
    items = re.findall(rb'Solis v([a-zA-Z0-9.+-]+) (?:Next BL|BL2)-([AB]) / V[0-9.]+',data)
    require(len(items)==1 and items[0][1]==(b'A',b'B')[slot], 'Invalid app ID or slot')
    return items[0][0].decode('ascii')


def load(path, public, expected=None, *, current=False):
    if path.is_dir() and not current:
        path = path/'slot-B.sdev'
    require(path.suffix=='.sdev' and path.is_file() and 1548<=path.stat().st_size<=0x19c000,
            'Expected a signed slot file')
    data = path.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    if not current and not expected:
        rows = path.with_name('SHA256SUMS').read_text().splitlines()
        matches = [m[1] for row in rows if (m:=re.fullmatch(r'([0-9a-fA-F]{64}) [ *](.+)',row))
                   and m[2]==path.name]
        require(len(matches)==1,'Expected one SHA256SUMS entry')
        expected = matches[0]
    slot = send.verify_image(data,digest if current else expected,public)
    name = version(data,slot)
    require(not re.search(r'\.[RU]\d+$',name) and
            not data.endswith((b'SOLIS-B-PROBE-01',b'SOLIS-B-PROBE-02')),
            'Installer or diagnostic image is not a daily APP')
    require(current or slot==B,'Only B may be updated')
    return data,slot,name


def find(serial):
    import usb.core
    devices = [d for d in usb.core.find(find_all=True,idVendor=0x2e3c,backend=send.backend())
               if d.idProduct in (0x5720,0x5760)]
    require(len(devices)==1,'Expected exactly one PD300')
    d, = devices
    require(d.serial_number==serial and d.idProduct==0x5760,'Wrong serial or PID')
    require(d.bcdDevice!=DISK,'Safely eject the mounted drive first')
    modes = {send.APP:('Solis 3 USB',2), send.BOOT:('Solis BL2',3), MENU:('Next BL U02',11)}
    require(d.bcdDevice in modes, 'Unsupported USB mode')
    config = d.get_active_configuration()
    it = config[(0,0)]
    require((d.product,it.bInterfaceProtocol)==modes[d.bcdDevice] and config.bNumInterfaces==1
            and (it.bNumEndpoints,it.bInterfaceClass,it.bInterfaceSubClass)==(0,255,0x53),
            'Unexpected USB interface')
    return d


@dataclass(frozen=True)
class Mode:
    ticket:int
    page:int
    scope:int
    flags:int
    current:int
    state:int
    target:int
    result:int
    reason:int
    pending:int
    entry:int
    frames:int
    elapsed:int

    def ready(self):
        return (self.flags==3 and self.current in (0,1) and not self.state and self.target==255
                and not self.result and self.pending==255 and not self.frames)


def mode(d, public):
    require(send.read(d,0x62,32)==public,'BL public key mismatch')
    row = send.read(d,0x67,24)
    require(row[:4]==b'SMU2','Expected resident U02')
    t = Mode(*struct.unpack('<H10BII',row[4:]))
    require(t.ticket and t.entry in (1,3) and
            ((d.bcdDevice==send.BOOT and (t.scope,t.page,t.reason,t.entry)==(0,2,0,1)) or
             (d.bcdDevice==MENU and t.scope==1 and t.page in (0,2) and 1<=t.reason<=7 and
              (t.entry==3 or t.reason>=6))), 'Invalid resident route')
    return t


def inspect(d, public, current):
    if d.bcdDevice==send.APP:
        require(current,'Supply --current with the signed file now running')
        data, slot, name = current
        active, token = send.app_state(d)
        require(token and active==slot, 'Busy, unconfirmed or wrong current slot')
        require(send.read(d,0x55,32)==data[:32], 'Running image mismatch')
        print('APP','AB'[slot],name,'Ready',flush=True)
        return (d.bcdDevice,slot,data[:32]),token
    t = mode(d,public)
    require(t.ready() or (t.page==0 and t.flags==1 and t.current==255 and not t.state
            and t.target==255 and t.pending==255 and not t.result and not t.frames),
            'Busy, held key or transfer in progress')
    if t.page==2:
        send.select_target(d,B,public,True)
    return (d.bcdDevice,t.entry,t.page,t.reason,t.current,t.ticket),t


def open_link(serial, d, snapshot, value, public):
    if d.bcdDevice==send.APP:
        d = send.request_loader(serial,d,value)
        t = mode(d,public)
        require(t.ready() and t.current==snapshot[1], 'Slot changed or BL not ready')
    elif value.page==0:
        require(d.ctrl_transfer(0x40,0x68,value.ticket,0x4b02,None,2500)==0, 'Menu request failed')
        end = time.monotonic()+8
        while True:
            t = mode(d,public)
            require(t.entry==value.entry and t.reason==value.reason and not t.frames and not t.state
                    and not t.result and t.pending in (2,255) and not t.flags&0x8c,
                    'Menu lock changed or unexpected transfer')
            if t.page==2 and t.ready():
                break
            require(time.monotonic()<end,'No development page acknowledgement')
            time.sleep(.05)
    return d


def update(serial, public, target, current, write):
    data, slot, new = target
    require(slot==B, 'Expected B')
    print(serial,'target B',new,len(data),hashlib.sha256(data).hexdigest(),flush=True)
    d = find(serial)
    snapshot,_ = inspect(d,public,current)
    print('Read-only preflight passed',flush=True)
    if not write:
        return
    d = find(serial)
    again,value = inspect(d,public,current)
    require(snapshot==again,'Device state changed since preflight')
    d = open_link(serial,d,snapshot,value,public)
    require(mode(d,public).ready(),'BL no longer ready')
    send.select_target(d,B,public,False)
    send.transfer(d,data,B,public)
    if d.bcdDevice==MENU:
        end = time.monotonic()+3
        t = mode(d,public)
        while t.state==2 and not t.result and time.monotonic()<end:
            time.sleep(.05)
            t = mode(d,public)
        require(t.result==2 and t.state==2 and t.frames==(len(data)+1023)//1024,
                'Missing signed B acknowledgement')
        if t.entry==3:
            print('B verified. KEY0 recovery remains locked until a physical long press.')
            return
    d = send.wait_for(serial,send.APP)
    end = time.monotonic()+20
    while True:
        active,token = send.app_state(d)
        require(active==B,'Previous image booted')
        if token:
            break
        require(time.monotonic()<end,'No trial confirmation. Do not resend.')
        time.sleep(.25)
    require(send.read(d,0x55,32)==data[:32],'Running B mismatch')
    print(serial,'B',new,'Ready',hashlib.sha256(data).hexdigest())


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('image',type=Path)
    p.add_argument('--serial',required=True)
    p.add_argument('--public-key',type=Path,required=True,help='Trusted, independently archived signer.pub')
    p.add_argument('--current',type=Path,help='Current signed .sdev, required from the APP')
    p.add_argument('--sha256',help='Expected target hash (default: SHA256SUMS next to the file)')
    op = p.add_mutually_exclusive_group(required=True)
    op.add_argument('--check',action='store_true')
    op.add_argument('--send',action='store_true',help='Preflight, then send once')
    args = p.parse_args()
    try:
        require(os.geteuid()!=0 and re.fullmatch('[0-9A-F]{12}',args.serial),'Use a normal user and the known serial')
        public = args.public_key.read_bytes()
        require(len(public)==32, 'Expected raw 32-byte public key')
        target = load(args.image,public,args.sha256)
        current = load(args.current,public,current=True) if args.current else None
        lock = ROOT/'build'/f'usb-{args.serial}.lock'
        lock.parent.mkdir(exist_ok=True)
        with lock.open('a') as f:
            fcntl.flock(f,fcntl.LOCK_EX|fcntl.LOCK_NB)
            update(args.serial,public,target,current,args.send)
    except (ValueError, OSError, InvalidSignature, TimeoutError) as err:
        raise SystemExit('Stopped without retry. '+(str(err) or 'Invalid signature'))


if __name__=='__main__':
    main()
