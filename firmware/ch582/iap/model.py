"""Offline CH582 receiver update model. No USB, serial, or physical flash access."""
import hashlib
import struct
from zlib import crc32

BASE = (0x0c000, 0x3d000)
PAGE = 256
SLOT = 196 * 1024
CAPACITY = SLOT - PAGE


# Every USB OUT or I2C 0xA4 uses the same 48 bytes. No raw flash addresses.
ENTER, OPEN, HEADER, DATA, TRY, CONFIRM, CANCEL = range(1, 8)
APP, LOADER, RECEIVING, TRIAL = range(4)
PACKET = struct.Struct('<2sBBII32s')
STATUS = struct.Struct('<2sBBBBHIII8s16s')
HEADER_BODY = struct.Struct('<8s8sIIII64s')
RECORD = struct.Struct('<4sII64s')
ROLE = b'S582RX01'
PAD = b'\xff'
MANIFEST = HEADER_BODY.size + 64
BLOCK = 4096


def checked(raw):
    return raw + struct.pack('<I', crc32(raw))


def frame(op, session, index=0, payload=b''):
    if len(payload) > 32:
        raise ValueError('payload')
    return checked(PACKET.pack(b'SU', 1, op, session, index, payload))


def package(key, uid, slot, version, data):
    if len(uid) != 8 or slot not in (0, 1) or not 0 < version <= 0xffffffff:
        raise ValueError('invalid target or version')
    if not 0 < len(data) <= CAPACITY or len(data) % 4:
        raise ValueError('size')
    body = HEADER_BODY.pack(ROLE, uid, BASE[slot], len(data), version, 1,
                            hashlib.sha512(data).digest())
    return body + key.sign(body) + data


def packets(image, session):
    for i in range(0, MANIFEST, 32):
        yield frame(HEADER, session, i//32, image[i:i+32])
    for i in range(0, len(image)-MANIFEST, 32):
        yield frame(DATA, session, i//32, image[MANIFEST+i:MANIFEST+i+32].ljust(32, PAD))


def require(ok):
    if not ok:
        raise ValueError('invalid state, identity or data')


class Receiver:
    """Flash and two independent commit blocks survive reset. The rest is volatile."""
    def __init__(self, public, uid, factory):
        self.public, self.uid = public, uid
        self.slots = [bytearray(PAD * SLOT) for _ in BASE]
        self.records = [PAD * BLOCK, PAD * BLOCK]
        self.slots[0][:len(factory)-MANIFEST] = factory[MANIFEST:]
        self.slots[0][CAPACITY:CAPACITY+MANIFEST] = factory[:MANIFEST]
        self.records[0] = self.record(0)
        self.reset()

    def inspect(self, header, slot):
        from cryptography.exceptions import InvalidSignature
        body = header[:HEADER_BODY.size]
        try:
            self.public.verify(header[HEADER_BODY.size:], body)
        except InvalidSignature as exc:
            raise ValueError('signature') from exc
        role, uid, base, n, version, abi, digest = HEADER_BODY.unpack(body)
        require((role, uid, base, abi) == (ROLE, self.uid, BASE[slot], 1))
        require(0 < n <= CAPACITY and n % 4 == 0 and version > 0)
        return n, version, digest

    def record(self, slot):
        data = self.slots[slot]
        header = data[CAPACITY:CAPACITY+MANIFEST]
        n, version, digest = self.inspect(bytes(header), slot)
        require(hashlib.sha512(data[:n]).digest() == digest)
        return checked(RECORD.pack(b'OK01', slot, version, digest)).ljust(BLOCK, PAD)

    def reset(self, loader=False):
        valid = []
        for slot in (0, 1):
            try:
                if self.records[slot] == self.record(slot):
                    valid.append((RECORD.unpack_from(self.records[slot])[2], slot))
            except ValueError:
                pass
        self.version, self.active = max(valid, default=(0, 255))
        self.target = 1 if self.active == 0 else 0
        self.mode = LOADER if loader or not valid else APP
        self.session = self.next = 0
        self.header, self.page = bytearray(), bytearray()
        self.last = None
        self.healthy = False

    def status(self):
        # Idle, no in-flight operations or hardware errors in this synchronous model.
        return checked(STATUS.pack(b'SR', 1, self.mode, self.active, self.target,
                                   int(self.healthy), self.session, self.next, self.version,
                                   self.uid, bytes(16)))

    def accept(self, msg):
        require(len(msg) == 48 and checked(msg[:-4]) == msg)
        magic, protocol, op, sid, i, data = PACKET.unpack_from(msg)
        require(magic == b'SU' and protocol == 1 and sid)
        if msg == self.last:
            return self.status()
        if op in (ENTER, OPEN):
            require(not i and data == self.uid.ljust(32, b'\0') and not self.session)
            if op == ENTER:
                require(self.mode == APP)
                self.reset(loader=True)
            else:
                require(self.mode == LOADER)
                self.session = sid
        else:
            require(sid == self.session)
            slot = self.target
            dest = self.slots[slot]
            if op == HEADER:
                require(self.mode == LOADER and i == self.next)
                header = bytes(self.header) + data
                if len(header) == MANIFEST:
                    n, version, _ = self.inspect(header, slot)
                    require(version > self.version)
                    # Erase only the inactive bank, only after signature and bounds validation.
                    # Invalidate an old confirmation before rebuilding a previously corrupt image.
                    self.records[slot] = PAD * BLOCK
                    dest[:] = PAD * SLOT
                    self.mode, self.next, self.size = RECEIVING, 0, n
                else:
                    self.next += 1
                self.header.extend(data)
            elif op == DATA:
                require(self.mode == RECEIVING and i == self.next and 32*i < self.size)
                used = min(32, self.size - 32*i)
                require(data[used:] == PAD * (32-used))
                self.page.extend(data)
                self.next += 1
                if len(self.page) == PAGE or self.next*32 >= self.size:
                    start = self.next*32 - len(self.page)
                    require(start % PAGE == 0 and start+PAGE <= CAPACITY)
                    dest[start:start+PAGE] = self.page.ljust(PAGE, PAD)
                    self.page.clear()
            else:
                require(not i and data == bytes(32))
                if op == TRY:
                    require(self.mode == RECEIVING and 32*self.next >= self.size)
                    require(hashlib.sha512(dest[:self.size]).digest() == self.header[32:96])
                    dest[CAPACITY:CAPACITY+MANIFEST] = self.header
                    self.record(slot)  # verify flash again before jumping
                    self.mode = TRIAL
                elif op == CONFIRM:
                    require(self.mode == TRIAL and self.healthy)
                    self.records[slot] = self.record(slot)
                    self.reset()
                elif op == CANCEL:
                    self.reset()
                else:
                    raise ValueError('unknown opcode')
        self.last = msg
        return self.status()
