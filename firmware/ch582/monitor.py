"""Read the receiver's two USB1 snapshots. No writes or BLE connection requests."""
import argparse
from binascii import crc_hqx
from pathlib import Path
import struct
import sys
import time

PHASES = 'Boot Idle Scan Link Exchange BqRead Service Chars Desc Subscribe Send Await Closing'.split()


def find(path=None):
    try:
        import usb.core
    except ImportError:
        sys.path.insert(0, str(Path(__file__).resolve().parents[1] /
                              'build/loader-deps/pyusb'))
        import usb.core
    import usb.backend.libusb1
    dylib = '/opt/homebrew/lib/libusb-1.0.dylib'
    driver = usb.backend.libusb1.get_backend(find_library=lambda _: dylib) if Path(dylib).exists() else None
    devices = []
    for d in usb.core.find(find_all=True, backend=driver, idVendor=0x4348, idProduct=0x5537, bcdDevice=0x201):
        if path is not None and path != '.'.join(map(str, (d.bus, *d.port_numbers))):
            continue
        iface = d.get_active_configuration()[(0, 0)]
        if (iface.bInterfaceClass, iface.bInterfaceSubClass, iface.bInterfaceProtocol) == (255, 83, 66):
            devices.append(d)
    if len(devices) != 1:
        raise SystemExit(f'Expected one Solis BMS receiver, got {len(devices)}')
    return devices[0]


def read(d, index):
    data = bytes(d.ctrl_transfer(0xc0, 0x56, 0x4c53, index, 64, 1000))
    if len(data) != 64:
        raise ValueError('Short USB snapshot')
    return data


def iap_status(d):
    from iap.model import STATUS, checked
    data = bytes(d.ctrl_transfer(0xc0, 0x56, 0x4c53, 2, 48, 1000))
    if len(data) != 48 or data != checked(data[:44]) or data[:3] != b'SR\x01':
        raise ValueError('Invalid IAP status')
    _, _, mode, active, target, flags, _, _, version, uid, extra = STATUS.unpack(data[:44])
    error, running, abi, _ = struct.unpack('<4I', extra)
    if mode > 3 or active not in (0, 1, 255) or target > 1 or abi != 1:
        raise ValueError('Unsupported IAP status')
    print('IAP', abi, 'provisioned UID suffix', uid[-2:].hex('-').upper(),
          'mode', ('app', 'loader', 'receiving', 'trial')[mode],
          'confirmed', 'AB'[active] if active < 2 else '-', version,
          'running', running, 'ready', flags & 1, 'error', error)
    return data


def report(d):
    p = read(d, 0)
    if p[:4] != b'LSB1' or p[36] > 4:
        raise ValueError('Invalid receiver header')
    stats = struct.unpack_from('>12H', p, 8)
    print(PHASES[p[4]], 'PD', p[5], 'state/seq', p[6], p[7],
          'cmd/read/crcOK %d/%d/%d scans %d ads %d ext %d rsp %d names %d Nations %d matched %d links %d notify %d' % stats,
          'lastDrop', PHASES[p[32]], 'ATT', hex(p[33]), 'LABMS type/length', p[34], p[35])
    # The receiver keeps its previous list while connected.
    if p[57]:
        print(' target', int.from_bytes(p[58:61], 'big'))
    for i in range(p[36] if not p[57] else 0):
        pos = 37 + i*5
        print(' ', {1: 'BQ', 2: 'ANT', 3: 'LABMS'}.get(p[pos], '?'), int.from_bytes(p[pos+1:pos+4], 'big'),
              struct.unpack_from('b', p, pos+4)[0], 'dBm')
    if p[6] != 3:
        return
    r = read(d, 1)
    if r[:3] != b'LA\1' or crc_hqx(r[:47], 0) != int.from_bytes(r[47:49], 'big'):
        raise ValueError('Invalid report CRC or format')
    if r[3] != 3 or not 2 <= r[15] <= 6 or r[4] != p[57] or r[11:14] != p[58:61]:
        return
    mv, ma, left, full, temp = struct.unpack_from('>HiIHH', r, 17)
    cells = struct.unpack_from(f'>{r[15]}H', r, 31)
    print(' ', int.from_bytes(r[11:14], 'big'), 'seq', r[14], r[16], '%', mv, 'mV', ma, 'mA',
          left, '/', full*10, 'mAh', (temp-2731)/10, 'C', cells, 'mV', 'spread', max(cells)-min(cells), 'mV')
    if r[4] == 2:
        soh, state, mos, bal = struct.unpack_from('>BBbb', r, 43)
        print('  ANT SOH', soh if soh<=100 else '--', 'MOS', mos if mos!=-128 else '--',
              'balancer', bal if bal!=-128 else '--', 'mode', state>>4, 'charge/discharge', state&3, (state>>2)&3)
    if r[4] == 3:
        mos, t2 = struct.unpack_from('>HH', r, 43)
        print('  T2', (t2-2731)/10, 'C, MOS', (mos-2731)/10, 'C')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--seconds', type=int, choices=range(301), metavar='0..300', default=6)
    parser.add_argument('--path', help='USB bus.port[.port...] when several receivers are connected')
    parser.add_argument('--iap', action='store_true', help='Read the optional receiver IAP status')
    args = parser.parse_args()
    dev = find(args.path)
    if args.iap:
        iap_status(dev)
    for i in range(args.seconds+1):
        if i:
            time.sleep(1)
        report(dev)
