"""Sample receiver radio counters via PD300 USB. Read-only, never starts an update."""
import argparse
import time
from send_receiver import ARMED, Bridge, pd
import model as m


def observe(bridge, seconds):
    deadline=time.monotonic()+seconds
    previous=None
    while True:
        status=bridge.initial()
        pd.require(status.mode==m.APP and not status.session and not status.flags&ARMED,
                   'Receiver is not in normal APP mode')
        radio=status.radio()
        pd.require(radio is not None, 'Radio diagnostics unavailable (requires a v7+ receiver)')
        result={**radio}
        if previous is not None:
            for key in ('heartbeat','bms_seq','adv_events'):
                result[key+'_delta']=(radio[key]-previous[key])&255
        print(f'{time.time():.3f}', ' '.join(f'{key}={int(value)}' for key,value in result.items()),flush=True)
        previous=radio
        if time.monotonic()>=deadline:
            break
        time.sleep(.36)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--serial',required=True)
    p.add_argument('--uid',required=True)
    p.add_argument('--seconds',type=int,choices=range(601),metavar='0..600',default=15)
    args=p.parse_args()
    uid=bytes.fromhex(args.uid.replace('-',''))
    pd.require(len(uid)==8,'Expected full receiver UID')
    device=pd.find(args.serial,pd.APP)
    pd.require(device is not None,'No matching PD300 APP')
    observe(Bridge(device,uid),args.seconds)
