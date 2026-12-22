"""USB dual-bench only. Polling leases the read-only LABMS link."""
import argparse
from binascii import crc_hqx
import struct
import time
from monitor import PHASES, find, read


def status(p, suffix):
    if (len(p) != 64 or p[:3] != b'LA\x01' or p[49:52] != b'DB1'
            or any(crc_hqx(p[:i], 0) != int.from_bytes(p[i:i+2], 'big') for i in (47, 62))):
        raise ValueError('Invalid dual-bench report')
    phase, active, share, advertising, link, notify, role, heartbeat, links = struct.unpack_from('>4BH4B', p, 52)
    result = (f'{time.time():.3f} {PHASES[phase]} active={active} live={p[3]==3} seq={p[14]} links={links} '
              f'share={share} adv={advertising} link={link:04x} notify={notify} role={role} beat={heartbeat}')
    if p[3] == 3:
        if p[4] != 3 or int.from_bytes(p[11:14], 'big') != suffix or not 2 <= p[15] <= 6:
            raise ValueError('Unexpected battery')
        cells = struct.unpack_from(f'>{p[15]}H', p, 31)
        result += f' LABMS-{suffix:05d} {p[16]}% {int.from_bytes(p[17:19], "big")}mV {cells}'
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=['status', 'bms', 'share'])
    parser.add_argument('--seconds', type=int, default=30, choices=range(1, 601), metavar='1..600')
    parser.add_argument('--path')
    parser.add_argument('--suffix', type=int, required=True)
    args = parser.parse_args()
    device = find(args.path)
    print(status(read(device, 1), args.suffix), flush=True)
    if args.mode != 'status':
        page = 4 if args.mode == 'share' else 3
        end = time.monotonic()+args.seconds
        last = ''
        while time.monotonic() < end:
            row = status(read(device, page), args.suffix)
            state = row.split(' ', 1)[1]
            if state != last:
                print(row, flush=True)
                last = state
            time.sleep(.1)
