"""Read a USB-only phone-bench fixture. Polling enables simulated BLE for 5 s."""
import argparse
from binascii import crc_hqx
from struct import unpack_from
import time

from monitor import find, read


def status(data):
    if len(data) != 64 or data[:4] != b'SIM1' or crc_hqx(data[:62], 0) != int.from_bytes(data[62:], 'big'):
        raise ValueError('Expected a phone-bench USB snapshot')
    ready, share, adv, seq, link, part, notify, role, enabled, seconds = unpack_from('>4BH4BH', data, 4)
    return (f't={seconds} seq={seq} ready={ready} share={share} adv={adv} '
            f'link={link:04x} part={part} notify={notify} role={role} enabled={enabled}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--seconds', type=int, default=30, choices=range(1, 601), metavar='1..600')
    parser.add_argument('--path', help='USB bus.port[.port...] if several boards are present')
    args = parser.parse_args()
    device = find(args.path)
    deadline = time.monotonic() + args.seconds
    last = ''
    while time.monotonic() < deadline:
        row = status(read(device, 0))
        if row != last:
            print(row, flush=True)
            last = row
        time.sleep(0.1)
