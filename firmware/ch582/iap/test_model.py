"""In-memory protocol and fault injection. Never connects to a device."""
import unittest
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
import model as m

UID = b'TESTONLY'
SID = 0x12345678


def opened(rx):
    if rx.mode == m.APP:
        rx.accept(m.frame(m.ENTER, SID, payload=UID))
    rx.accept(m.frame(m.OPEN, SID, payload=UID))


def trial(rx, image):
    opened(rx)
    for packet in m.packets(image, SID):
        rx.accept(packet)
    rx.accept(m.frame(m.TRY, SID))


def confirmed(rx):
    rx.healthy = True  # simulated BLE and I2C liveness checks
    rx.accept(m.frame(m.CONFIRM, SID))


class Protocol(unittest.TestCase):
    def setUp(self):
        self.key = Ed25519PrivateKey.generate()
        factory = m.package(self.key, UID, 0, 1, b'A'*512)
        self.rx = m.Receiver(self.key.public_key(), UID, factory)
        self.image = m.package(self.key, UID, 1, 2, b'B'*516)

    def test_round_trip(self):
        rx = self.rx
        self.assertEqual(len(rx.status()), 48)
        trial(rx, self.image)
        self.assertEqual((rx.active, rx.mode), (0, m.TRIAL))
        with self.assertRaises(ValueError):
            rx.accept(m.frame(m.CONFIRM, SID))
        confirmed(rx)
        self.assertEqual((rx.active, rx.version), (1, 2))
        trial(rx, m.package(self.key, UID, 0, 3, b'C'*m.CAPACITY))
        confirmed(rx)
        self.assertEqual((rx.active, rx.version), (0, 3))

    def test_power_loss(self):
        rx = self.rx
        old = bytes(rx.slots[0])
        flow = list(m.packets(self.image, SID)) + [m.frame(m.TRY, SID)]
        for stop in range(len(flow)+1):
            opened(rx)
            for packet in flow[:stop]:
                rx.accept(packet)
            rx.reset()
            self.assertEqual((rx.active, rx.version, rx.slots[0]), (0, 1, old))
        trial(rx, self.image)
        complete = rx.record(1)
        for cut in range(m.RECORD.size + 4):
            rx.records[1] = complete[:cut].ljust(m.BLOCK, m.PAD)
            rx.reset()
            self.assertEqual(rx.active, int(rx.records[1] == complete))

    def test_target_and_signature(self):
        rx = self.rx
        rx.slots[1][:4] = b'KEEP'
        for key, uid, slot, version in (
                (self.key, UID, 0, 2), (self.key, b'OTHERUID', 1, 2),
                (self.key, UID, 1, 1), (Ed25519PrivateKey.generate(), UID, 1, 2)):
            rx.reset()
            with self.assertRaises(ValueError):
                trial(rx, m.package(key, uid, slot, version, b'BAD!'))
            self.assertEqual(rx.slots[1][:4], b'KEEP')
        with self.assertRaises(ValueError):
            m.package(self.key, UID, 1, 2, b'B'*(m.CAPACITY+4))

    def test_transport(self):
        rx = self.rx
        with self.assertRaises(ValueError):
            rx.accept(m.frame(m.ENTER, SID, payload=b'OTHERUID'))
        opened(rx)
        flow = list(m.packets(self.image, SID))
        for bad in (flow[0][:-1], flow[1], m.frame(m.HEADER, SID+1),
                    bytes([flow[0][0]^1])+flow[0][1:]):
            with self.assertRaises(ValueError):
                rx.accept(bad)
        for packet in flow:
            self.assertEqual(rx.accept(packet), rx.accept(packet))
        with self.assertRaises(ValueError):
            rx.accept(m.frame(m.DATA, SID, rx.next))
        rx.slots[1][0] ^= 1
        with self.assertRaises(ValueError):
            rx.accept(m.frame(m.TRY, SID))
        rx.accept(m.frame(m.CANCEL, SID))
        self.assertEqual(rx.active, 0)

    def test_reinstall_corrupt_image_requires_fresh_confirmation(self):
        rx = self.rx
        trial(rx, self.image)
        confirmed(rx)
        rx.slots[1][0] ^= 1
        rx.reset()
        self.assertEqual(rx.active, 0)
        trial(rx, self.image)
        rx.reset()  # exact same image, but its old confirmation must not count
        self.assertEqual((rx.active, rx.version), (0, 1))

    def test_recovery(self):
        rx = self.rx
        trial(rx, self.image)
        confirmed(rx)
        rx.slots[1][0] ^= 1
        rx.reset()
        self.assertEqual(rx.active, 0)
        rx.slots[0][0] ^= 1
        rx.reset()
        self.assertEqual((rx.active, rx.mode), (255, m.LOADER))
        trial(rx, m.package(self.key, UID, 0, 3, b'FIX!'))
        confirmed(rx)
        self.assertEqual((rx.active, rx.version), (0, 3))


if __name__ == '__main__':
    unittest.main()
