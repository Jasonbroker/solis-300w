"""Direct bench USB only. Verify the signed image and exact UID before ENTER."""
import argparse
import time
from pathlib import Path
import usb.core
import usb.backend.libusb1
import usb.util
from send_receiver import Bridge, Status, verify, pd, m


class Direct(Bridge):
    expecting = None

    def arm(self, sid, version):
        # Physical USB access. Device enforces UID, signer and monotonic version.
        pd.require(self.initial().mode == m.APP, 'Application required')

    def find(self):
        driver = usb.backend.libusb1.get_backend(find_library=lambda _: '/opt/homebrew/lib/libusb-1.0.dylib') if Path('/opt/homebrew/lib/libusb-1.0.dylib').exists() else None
        items = [d for d in usb.core.find(find_all=True, backend=driver,
                 idVendor=0x4348, idProduct=0x5537) if d.bcdDevice in (0x201, 0x202)]
        pd.require(len(items)<=1,'Multiple receivers')
        if items:
            dev = items[0]
            if self.expecting and dev.bcdDevice!=self.expecting:
                return
            iface = dev.get_active_configuration()[(0, 0)]
            pd.require((iface.bInterfaceClass, iface.bInterfaceSubClass,
                        iface.bInterfaceProtocol)==(255,83,66),'Wrong interface')
            self.dev = dev
            self.expecting = None

    def wait(self, done, timeout=4, authorized=False, delay=.003):
        end=time.monotonic()+timeout
        while time.monotonic()<end:
            if self.dev is None:
                self.find()
            if self.dev is not None:
                raw=bytes(self.dev.ctrl_transfer(0xc0,0x56,0x4c53,2,48,1500))
                if raw!=bytes(48):
                    s=Status.parse(raw)
                    pd.require(s.uid==self.uid,'Wrong USB receiver')
                    if not s.flags&2 and done(s):
                        return s
            time.sleep(delay)
        raise TimeoutError('USB receiver not ready')

    def write(self, packet):
        pd.require(self.dev.ctrl_transfer(0x40,0x57,0x4c53,2,packet,1500)==48,'Short USB transfer')
        if packet[3] in (m.ENTER,m.TRY,m.CONFIRM,m.CANCEL):
            usb.util.dispose_resources(self.dev)
            self.dev=None
            # TRY verifies the full image before the USB loader disappears.
            # CONFIRM reboots through the loader, then enumerates the app.
            self.expecting=0x202 if packet[3]==m.ENTER else 0x201
            time.sleep(3 if packet[3]==m.CONFIRM else 1.2)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--uid',required=True)
    parser.add_argument('--image',type=Path)
    parser.add_argument('--public-key',type=Path)
    parser.add_argument('--sha256')
    g=parser.add_mutually_exclusive_group(required=True)
    for action in ('status','check','send'):
        g.add_argument('--'+action,dest='action',action='store_const',const=action)
    args=parser.parse_args()
    uid=bytes.fromhex(args.uid.replace('-',''))
    pd.require(len(uid)==8,'Full UID required')
    link=Direct(None,uid)
    if args.action=='status':
        print(link.initial())
    else:
        if not (args.image and args.public_key and args.sha256):
            parser.error('Image, public key and SHA-256 required')
        data=args.image.read_bytes()
        slot,version=verify(data,args.sha256,args.public_key.read_bytes(),uid)
        link.update(data,slot,version,args.action)
