"""Solis BL2 updater for an already provisioned board. No disk/MSC fallback."""
import argparse
from functools import lru_cache
import hashlib
from pathlib import Path
import re
import struct
import time

APP, BOOT, ENTRY = 0x0301, 0x0302, 0x0304
FRAME = 1024
BASES = (0x08040000, 0x08200000)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def verify_image(data, sha, pub):
    from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey
    require(hashlib.sha256(data).hexdigest() == sha.lower(), 'SHA-256 mismatch')
    require(1548 <= len(data) <= 0x19c000 and len(data) % 4 == 0, 'Size')
    magic, base, length = struct.unpack_from('<8sII', data, 64)
    require(magic == b'SLV7BL2\1' and base in BASES and length == len(data), 'BL2 header')
    Ed25519PublicKey.from_public_bytes(pub).verify(data[:64], data[64:])
    v = struct.unpack_from('<131I', data, FRAME)
    require(0x20000000 < v[0] <= 0x20060000 and v[0] % 8 == 0 and v[1] and
            all(x == 0 or (x & 1 and base+1548 <= x < base+length) for x in v[1:]), 'Vectors')
    return BASES.index(base)


@lru_cache(maxsize=1)
def backend():
    import usb.backend.libusb1 as libusb
    # A macOS Python environment can omit Homebrew from its search path.
    for path in ('/opt/homebrew/lib/libusb-1.0.dylib', '/usr/local/lib/libusb-1.0.dylib'):
        if Path(path).is_file():
            driver = libusb.get_backend(find_library=lambda _: path)
            if driver is not None:
                return driver
    driver = libusb.get_backend()
    require(driver is not None, 'libusb-1.0 unavailable')
    return driver


def find(serial, mode):
    import usb.core
    matches = []
    for d in usb.core.find(find_all=True, backend=backend(), idVendor=0x2e3c, idProduct=0x5760, bcdDevice=mode):
        if d.serial_number != serial:
            continue
        cfg = d.get_active_configuration()
        it = cfg[(0, 0)]
        require(cfg.bNumInterfaces == 1 and it.bNumEndpoints == 0 and
                it.bInterfaceClass == 255 and it.bInterfaceSubClass == 0x53 and
                it.bInterfaceProtocol == {APP:2, BOOT:3, ENTRY:5}[mode] and
                d.product == ('Solis 3 USB' if mode == APP else 'Solis BL2'), 'Unexpected interface')
        matches.append(d)
    require(len(matches) <= 1, 'Ambiguous serial')
    return matches[0] if matches else None


def read(d, cmd, length=12):
    buf = bytes(d.ctrl_transfer(0xc0, cmd, 0x534c if cmd == 0x51 else 0x3244, 0, length, 5000))
    require(len(buf) == length, 'Short reply')
    return buf


def app_state(d):
    buf = read(d, 0x51)
    require(buf[:6] == b'SOLIS3' and buf[6] in (2, 3), 'Not a BL2 application')
    return buf[6]-2, int.from_bytes(buf[8:10], 'little') if buf[7] == 1 else 0


def boot_state(d, slot, first=False):
    buf = read(d, 0x60)
    require(buf[:5] == b'SLB2\1' and buf[5] == slot, 'Wrong target slot')
    require(buf[10] == int(first) and (not first or (slot == 0 and buf[11] == 1)),
            'Unexpected first-install mode or physical key not held at startup')
    require(buf[6] in (0, 1, 2), 'Device rejected frame or signature')
    return buf[6], buf[7], int.from_bytes(buf[8:10], 'little')


def wait_for(serial, mode):
    deadline = time.monotonic()+35
    while time.monotonic() < deadline:
        dev = find(serial, mode)
        if dev is not None:
            return dev
        time.sleep(0.25)
    raise TimeoutError('No matching device after reset')


def request_loader(serial, app, token):
    require(token, 'Busy, unconfirmed or unavailable')
    require(app.ctrl_transfer(0x40, 0x54, 0x3244, token, None, 2500) == 0, 'Request failed')
    return wait_for(serial, BOOT)


def transfer(d, data, slot, pub, first=False, frame_gap_ms=0):
    require(boot_state(d, slot, first) == (0, 0, 0), 'Session already in progress')
    require(read(d, 0x62, 32) == pub, 'Bootloader signing key mismatch')
    if first:
        require(read(d, 0x64, 32) == data[:32], 'Wrong first A image')
    for index, offset in enumerate(range(0, len(data), FRAME)):
        if index and frame_gap_ms:
            time.sleep(frame_gap_ms/1000)
        frame = data[offset:offset+FRAME].ljust(FRAME, b'\xff')
        sent = d.ctrl_transfer(0x40, 0x61, 0x3244, index, frame, 5000)
        require(sent == FRAME, 'Short write')
        deadline = time.monotonic()+(40 if first and offset+FRAME >= len(data) else 10)
        while True:
            status, busy, count = boot_state(d, slot, first)
            if not busy:
                require(count == index+1, 'Unexpected acknowledgement')
                require(status == (2 if offset+FRAME >= len(data) else 1), 'Unexpected phase')
                break
            if time.monotonic() > deadline:
                raise TimeoutError('Frame timeout')
            time.sleep(0.003)
        if count % 128 == 0 or status == 2:
            print(f'BL2 readback: {count}/{(len(data)+FRAME-1)//FRAME} frames',flush=True)


def select_target(boot, slot, pub, check):
    """0x60 advertises direct selection. Never send 0x65 to a legacy loader."""
    status = read(boot, 0x60)
    flags = status[11]
    require(flags & 0x80 and not flags & 0x40, 'USB selection unavailable or already used')
    current = (flags >> 5) & 1
    require(boot_state(boot, current ^ 1) == (0, 0, 0), 'Expected a fresh session')
    require(read(boot, 0x62, 32) == pub, 'Bootloader signing key mismatch')
    print('Next BL current', 'AB'[current], 'requested', 'AB'[slot], flush=True)
    if check:
        return
    require(boot.ctrl_transfer(0x40, 0x65, 0x3244, 0x5300 | slot, None, 2500) == 0,
            'Target selection failed')
    require(read(boot, 0x60)[11] == (flags | 0x40) and
            boot_state(boot, slot) == (0, 0, 0), 'Target selection not acknowledged')
    print('USB selected', 'AB'[slot], 'frame 0', flush=True)


def update(serial, data, slot, check, pub, first=False, entry=False, verified_stable=False, target=None, frame_gap_ms=0):
    if target is not None:
        require(not first and not entry and target == 'AB'[slot],
                'Explicit target must match a normal signed slot image')
    if not first:
        require(slot == (0 if verified_stable else 1),
                'A is reserved for verified stable builds. Beta belongs in B.'
                if not verified_stable else '--verified-stable only accepts slot A')
    else:
        require(not verified_stable, 'First installation is separate from stable updates')
    require(entry == data.endswith((b'SOLIS-B-PROBE-01',b'SOLIS-B-PROBE-02')), 'Entry probe requires --entry-b')
    app = find(serial, APP)
    boot = find(serial, BOOT)
    require((app is None) != (boot is None), 'Expected one provisioned BL2 device')
    require(not entry or (slot == 1 and boot is not None and not first), 'Entry probe requires BL2 target B')
    require(not first or (slot == 0 and boot is not None), 'First A requires physical BL2 mode')
    if app is not None:
        current, token = app_state(app)
        require(current != slot or target is not None, 'Updating the active slot requires explicit --target')
        require(token, 'Busy, unconfirmed or unavailable')
    elif target is not None:
        if check:
            select_target(boot, slot, pub, True)
    else:
        require(boot_state(boot, slot, first) == (0, 0, 0), 'Bootloader not ready')
        require(read(boot, 0x62, 32) == pub, 'Bootloader signing key mismatch')
        if first:
            require(read(boot, 0x64, 32) == data[:32], 'Wrong first A image')
    print('Checked', serial, 'target', 'AB'[slot], 'first A' if first else 'USB selection' if target else 'inactive',
          hashlib.sha256(data).hexdigest(), flush=True)
    if check:
        return
    if app is not None:
        boot = request_loader(serial, app, token)
    if target is not None:
        select_target(boot, slot, pub, False)
    transfer(boot, data, slot, pub, first, frame_gap_ms)
    if entry:
        version='PB'+chr(data[-1])
        print(version,'verified. Waiting for diagnostic USB only.',flush=True)
        probe=wait_for(serial, ENTRY)
        deadline=time.monotonic()+15
        while True:
            packet=read(probe,0x63,16)
            require(packet[:4]==b'S'+version.encode(),'Unexpected probe reply')
            print(serial,version,'stage/auth/spi/journal/A/MiB',list(packet[4:10]),'VTOR ok',packet[14],flush=True)
            if packet[4]==6:
                require(packet[5]==1 and packet[14]==1,'Diagnostic check failed')
                require(version!='PB2' or packet[15]==1,'Clock check failed')
                return
            if time.monotonic()>deadline: raise TimeoutError('Probe stopped before completing checks')
            time.sleep(0.5)
    print('First A verified by BL2. Waiting for APP.' if first else 'Target image checked by BL2. Waiting for trial confirmation.', flush=True)
    app = wait_for(serial, APP)
    deadline = time.monotonic()+20
    while True:
        current, token = app_state(app)
        require(current == slot, 'Previous image booted')
        # The token authorises the NEXT update. A healthy running app may
        # deny it (idle interlock). 0x55 independently requires dev_ready.
        if token or time.monotonic() > deadline:
            break
        time.sleep(0.25)
    require(read(app, 0x55, 32) == data[:32], 'Running image mismatch')
    print('Confirmed', serial, 'slot', 'AB'[slot], hashlib.sha256(data).hexdigest(),
          'next update: ready' if token else 'next update: busy')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path)
    parser.add_argument('--serial', required=True)
    parser.add_argument('--frame-gap-ms', type=int, default=0, choices=range(11),
                        help='Wait after each ACK before sending the next frame. No retries.')
    parser.add_argument('--sha256', required=True)
    parser.add_argument('--public-key', required=True, type=Path)
    parser.add_argument('--target', choices=('A', 'B'),
                        help='Select the USB destination explicitly, even for a same-slot update')
    parser.add_argument('--entry-b',action='store_true',help='Non-confirming B boot diagnostic only')
    parser.add_argument('--verified-stable', action='store_true',
                        help='Explicitly update A with an already tested stable build. Default: B only')
    parser.add_argument('--first-a', action='store_true', help='Only for a standalone physical BL2 session with no journal')
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument('--check', action='store_true')
    action.add_argument('--send', action='store_true')
    args = parser.parse_args()
    require(re.fullmatch('[0-9A-F]{12}', args.serial), 'Expected device serial')
    binary = args.image.read_bytes()
    pub = args.public_key.read_bytes()
    target = verify_image(binary, args.sha256, pub)
    update(args.serial, binary, target, args.check, pub, args.first_a, args.entry_b, args.verified_stable, args.target, args.frame_gap_ms)
