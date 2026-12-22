"""Request non-secret read-only LiAn pages through the signed development app."""
import argparse
from binascii import crc_hqx
from pathlib import Path
import struct
import time
import send

PAGES = {0:'system',1:'limits',2:'temperature',3:'model',4:'product',5:'version',
         6:'capacity',9:'trim',10:'time1',11:'time2',12:'time3',13:'event1',
         14:'event2',15:'event3',16:'state',17:'activation'}


def read(dev,page):
    end=time.monotonic()+5
    while time.monotonic()<end:
        r=bytes(dev.ctrl_transfer(0xc0,0x5a,0x3244,page,36,1500))
        if r!=bytes(36):
            send.require(len(r)==36 and r[0]==page+1 and crc_hqx(r[1:34],0)==int.from_bytes(r[34:],'big'),'Invalid LiAn page')
            send.require(r[1]==2,'LiAn read failed: '+str(r[1]))
            return r[2:34]
        time.sleep(.12)
    raise TimeoutError(PAGES[page])


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--serial',required=True)
    p.add_argument('--image',required=True,type=Path)
    args=p.parse_args()
    dev=send.find(args.serial,send.APP)
    send.require(dev and send.read(dev,0x55,32)==args.image.read_bytes()[:32],'Wrong running image')
    for i,key in PAGES.items():
        raw=read(dev,i)
        if i==3:
            # Exclude the battery serial. No credentials available through EP0.
            value=raw[12:28].replace(b'\0',b' ').decode('ascii','replace')
        elif i in (4,5):
            value=raw.rstrip(b'\0').decode('ascii','replace')
        elif i==9:
            value=round(struct.unpack_from('>f',raw)[0],3)
        elif 10<=i<=15:
            value=sum(x!=0 for x in struct.unpack('>8I',raw))
        else:
            value=struct.unpack('>16h' if i==2 else '>16H',raw)
        print(key,value,flush=True)
