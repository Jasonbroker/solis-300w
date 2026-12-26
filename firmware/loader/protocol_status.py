"""Read only normal SW6306 status snapshots from a +96 Next BL application."""
import argparse
from pathlib import Path
import struct
import time
import send


def decode(data, bus):
    w = struct.unpack('<16I', data)
    if not w[0]:  # No data yet or USB interrupted publication.
        return None
    if w[0] != 0x31525053 or w[9] != bus:
        raise ValueError('Unexpected snapshot format or port')
    ok = w[3]
    row = [f'USB{bus+1}', f'{w[2]}ms', f'#{w[1]}']
    if ok & 1:
        row.append(f'1D={w[4] >> 16 & 255:02X}')
    if ok & 2:
        row.append(f'18/19={data[16:18].hex(" ")}')
    if ok & 4:
        volts, amps = struct.unpack_from('<ff', data, 28)
        row.append(f'{volts:.3f}V {amps:.3f}A')
    if ok & 32:
        # REG0E is a coarse charging bucket, not a PD RDO or PDO index.
        v, fc = data[20:22]
        row += [f'0E-15={data[20:28].hex(" ")}', f'fc={fc&15:X}',
                f'fast={(fc>>4)&1}', f'req_code={v&7}' if v&8 else 'req_code=-']
    else:
        row.append('protocol unavailable')
    return w[1], ' '.join(row)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--serial', required=True)
    p.add_argument('--image', required=True, type=Path)
    p.add_argument('--seconds', type=int, default=0)
    args = p.parse_args()
    dev = send.find(args.serial, send.APP)
    if dev is None or send.read(dev, 0x55, 32) != args.image.read_bytes()[:32]:
        raise SystemExit('Missing APP or running image mismatch')
    deadline = time.monotonic() + args.seconds
    prev = [None]*3
    while True:
        for bus in range(3):
            raw = bytes(dev.ctrl_transfer(0xc0, 0x57, 0x3244, 11+bus, 64, 2000))
            result = decode(raw, bus)
            if result and prev[bus] != result[0]:
                prev[bus] = result[0]
                print(result[1], flush=True)
        if time.monotonic() >= deadline:
            break
        time.sleep(0.35)


if __name__ == '__main__':
    main()
