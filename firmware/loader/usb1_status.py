"""Read existing startup and normal-poll snapshots only. No I2C commands."""
import argparse, send, struct
from pathlib import Path
from datetime import datetime

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--serial', required=True)
parser.add_argument('--image', type=Path, required=True)
parser.add_argument('--usb2',action='store_true',help='Include USB2 fault and ADC pages on +87 or newer')
args=parser.parse_args()
dev=send.find(args.serial,send.APP)
if dev is None: raise SystemExit('APP not connected')
if send.read(dev,0x55,32)!=args.image.read_bytes()[:32]:
    raise SystemExit('Running image mismatch')
print(datetime.now().isoformat(),dev.serial_number,'AB'[send.app_state(dev)[0]])
def snap(page):
    return struct.unpack('<16I',bytes(dev.ctrl_transfer(0xc0,0x57,0x3244,page,64,2000)))
h=snap(0)
if h[0]!=0x32385753: raise SystemExit('Missing +82 diagnostic header')
print('reads writes failures guarded core_rc',h[1],h[2],h[4],h[5],h[15]&255,'verify_rc',h[15]>>8,'check_ms',snap(5)[15])
e=h[3]
if e:
    print('first', 'read' if e>>24==1 else 'write',hex(e>>16&255),'bytes',e>>8&255,'rc',e&255)
print('read08 / acknowledged writes', ' '.join(f'{reg}={hex(v&255) if v&256 else "-"}' for reg,v in zip(['08','32','28','40','45','4F','33'],h[6:12]+h[14:15])))
def field(v):
    return f'0x{v&255:02x}' if v&256 else '-'
print('REG08 initial/write/verified',*(field(h[6]>>n) for n in (0,10,20)))
live=snap(7)
def profile(x):
    return f'{x&255}S type={(x>>8)&255} mode={(x>>16)&255}'
print('Boot',profile(live[10]),'BLE',live[10]>>24)
if live[15]:
    print('At live BMS',live[12],'ms',profile(live[11]),'BMS',live[11]>>24,'cells',live[13],'mV')
    if live[14]>>8:
        print('BMS check read/exit failed',(live[14]>>8)&255,live[14]>>16)
    else:
        print('REG08 after BMS',hex(live[14]&255))
else:
    print('No idle BMS check yet')
for bus,count in enumerate(h[12:14]):
    p=snap(1+bus*2)+snap(2+bus*2)
    print('USB',bus+1,'transition count',count)
    for n in range(max(0,count-16),count):
        t,w=p[(n%16)*2:(n%16)*2+2]
        assert w>>24==n&255
        link,cc,sys=w>>16&255,w>>8&255,w&255
        print(f'{n:5d} {t:9d}ms  1D={link:02x} 19={cc:02x} 18={sys:02x}',*[s for b,s in [(32,'IN'),(16,'OUT'),(128,'charge_err'),(64,'discharge_err')] if sys&b])
if snap(0)[12:14]!=h[12:14]:
    print('Changed during snapshot')
def samples(label,row):
    floats=struct.unpack('<6f',struct.pack('<6I',*row[3:9]))
    print(label,'ms',row[:3], 'ok',hex(row[9]), 'busV busA batV batA IC NTC',
          *[round(v,3) if row[9] & (4 if i<4 else 8 if i==4 else 16) else '-' for i,v in enumerate(floats)])
def fault(base,live):
    a=snap(base)
    b=snap(base+1)
    if a[0]==0x38305753:
        assert a==snap(base) and a[2]==b[15]
        print('fault ms/count/state',a[1],a[2],hex(a[4]))
        if a[3]>>24: print('fault register read FAILED rc',a[3]>>24)
        else:
            raw=struct.pack('<I',a[3])[:3]
            print('2A-2C',raw.hex(' '))
            causes=[
                ['OUT_FAST_OVP','OUT_SLOW_OVP','OUT_SHORT','OUT_OVERLOAD','OUT_NTC_HIGH','OUT_IC_HIGH','OUT_BAT_OVP'],
                ['VBUS_FAST_OVP','VBUS_SLOW_OVP','NTC_HIGH','IC_HIGH','BAT_OVP','FULL','TIMEOUT','BAT_LOW'],
                ['CC_OVP','DPDM_OVP','62368_HIGH','62368_LOW','DISCHARGE_LOW_TEMP'],
            ]
            flags=[key for val,keys in zip(raw,causes) for bit,key in enumerate(keys) if val&(1<<bit)]
            print('fault bits',', '.join(flags) or 'none in 2A-2C (UVLO event at 15h not sampled)')
            if raw[2]>>6:
                print('last key event',('none','short','double','long')[raw[2]>>6])
        samples('before',a[5:])
        samples('after',b)
        if b[10]:print('config read failed',hex(b[10]))
        else:
            cfg=struct.pack('<4I',*b[11:15])
            print('40-4f',cfg.hex(' '),'in W',cfg[5],'civ code',int.from_bytes(cfg[6:8],'little'),'out W',cfg[15])
    else:
        print('No completed fault snapshot')
    samples('latest',live)
print('USB1')
fault(5,live)
if args.usb2:
    print('USB2')
    fault(8,snap(10))
