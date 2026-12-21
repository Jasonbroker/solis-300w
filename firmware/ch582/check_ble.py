"""Read only the tagged CH582 bridge. No settings, authentication or MOS commands."""
import argparse
import asyncio
import struct
from uuid import UUID

from bleak import BleakClient, BleakScanner

NAME = "LBDZ-BQ40Z80"
IO = "0000ffe1-0000-1000-8000-00805f9b34fb"


def crc(data):
    x = 65535
    for b in data:
        x ^= b
        for _ in range(8):
            x = (x >> 1) ^ (0xA001 if x & 1 else 0)
    return struct.pack("<H", x)


def frame(cmd, addr, size, value=b""):
    body = struct.pack("<BBHB", 161, cmd, addr, size) + value
    return b"\x7e" + body + crc(body) + b"\xaa\x55"


SERVICE = "0000ffe0-0000-1000-8000-00805f9b34fb"
TAG = bytes.fromhex("53 42 01 62 b9 3a 71")
DATA = str(UUID(bytes=bytes.fromhex("1292f8323af845a29145f7cd40301550")[::-1]))


def parse(p):
    if len(p) != 76 or p[:2] != b"S\x01" or p[70:74] != TAG[-4:] or crc(p[:74]) != p[74:]:
        raise ValueError("Invalid bridge frame")
    seq, count, scale, mv, raw = struct.unpack_from("<HBBHh", p, 2)
    if not 2 <= count <= 6 or not 1 <= scale <= 100:
        raise ValueError("Invalid pack profile")
    cells = struct.unpack_from("<" + "H" * count, p, 30)
    if abs(sum(cells) - mv) > 300 or not all(0 < x <= 5500 for x in cells):
        raise ValueError("Inconsistent cells")
    return seq, cells, mv, raw * scale


async def check(scan_only):
    devices = await BleakScanner.discover(timeout=5, return_adv=True)
    hits = [d for d, a in devices.values() if a.local_name == NAME and a.service_data.get(SERVICE) == TAG]
    if len(hits) != 1:
        raise SystemExit(f"匹配的 CH582 电池端有 {len(hits)} 台，未连接。")
    print("发现唯一匹配的电池端", NAME)
    if scan_only:
        return
    async with BleakClient(hits[0], timeout=10) as client:
        if not client.services.get_characteristic(DATA):
            raise ValueError("Missing bridge characteristic")
        q = asyncio.Queue()
        await client.start_notify(IO, lambda _, data: q.put_nowait(data))
        await asyncio.sleep(1.2)
        last = None
        for _ in range(4):
            seq, cells, mv, ma = parse(await client.read_gatt_char(DATA))
            if seq == last:
                raise ValueError("Frozen sequence")
            last = seq
            await client.write_gatt_char(IO, frame(1, 0, 245), response=True)
            reply = bytearray()
            while len(reply) < 10 or len(reply) < 10 + reply[5]:
                reply.extend(await asyncio.wait_for(q.get(), 3))
            if reply != frame(17, 0, reply[5], reply[6:-4]) or reply[9] != len(cells):
                raise ValueError("ANT response mismatch")
            ant_cells = struct.unpack_from("<" + "H" * len(cells), reply, 34)
            print(f"#{seq} {mv} mV {ma:+} mA, PD {cells}, ANT {ant_cells}")
            await asyncio.sleep(1)


if __name__ == "__main__":
    args = argparse.ArgumentParser()
    args.add_argument("--scan-only", action="store_true")
    asyncio.run(check(args.parse_args().scan_only))
