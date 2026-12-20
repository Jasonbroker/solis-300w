"""One-shot macOS PD300 updater. Only the open step needs administrator access."""
import argparse
import datetime
import hashlib
import fcntl
import os
from pathlib import Path
import plistlib
import re
import stat
import struct
import subprocess as sp
import sys
import time

HERE = Path(__file__).resolve().parent
BLOCK, COUNT = 2048, 2047
APP, BOOT = 0x5760, 0x5720
DISK = '/usr/sbin/diskutil'
USB = HERE / 'build/usb_iap'


def require(ok, message):
    if not ok:
        raise ValueError(message)


def firmware(path, digest, initial_bl2=False, probe_bl2=False, loader_bl2=False):
    data = Path(path).read_bytes()
    require(hashlib.sha256(data).hexdigest() == digest.lower(), '固件 SHA-256 不匹配')
    require(524 <= len(data) < 0x37c000, '固件长度异常')
    vectors = struct.unpack_from('<131I', data)
    require(0x20000000 < vectors[0] <= 0x20060000 and vectors[0] % 8 == 0
            and vectors[1] and all(not x or (x & 1 and 0x8020000 <= x < 0x8020000 + len(data))
                                   for x in vectors[1:]), '不符合 V7 应用向量表')
    if probe_bl2 or loader_bl2:
        variant = b'P02' if loader_bl2 else b'P01'
        require(not (probe_bl2 and loader_bl2) and not initial_bl2 and 572 < len(data) <= 0x20000 and len(data)%4==0 and
                data[-48:-32]==b'SOLIS-BL2-'+variant+b'-V7' and
                hashlib.sha256(data[:-32]).digest()==data[-32:] and
                all(not v or v < 0x08020000+len(data)-48 for v in vectors[1:]),
                '独立 BL2 文件类型或校验不符')
        print('Solis BL2',variant.decode(),'/ V7',len(data),'bytes',digest,flush=True)
        return data
    require(data[-48:-32] not in (b'SOLIS-BL2-P01-V7',b'SOLIS-BL2-P02-V7'), '独立 BL2 需指定安装类型')
    if initial_bl2:
        # The first install is an explicit, separate operation. Neither
        # a raw slot nor a signed update alone is a V7 application.
        require(0x20000 + 1548 <= len(data) <= 0x20000 + 0x19c000 and
                all(not v or v < 0x08040000 for v in vectors[1:]), 'BL2 初装区不符')
        magic, base, length = struct.unpack_from('<8sII', data, 0x20000 + 64)
        require(magic == b'SLV7BL2\1' and base == 0x08040000 and
                length + 0x20000 == len(data) and length % 4 == 0, 'BL2 初装包缺少 A 区')
        app = struct.unpack_from('<131I', data, 0x20400)
        require(0x20000000 < app[0] <= 0x20060000 and app[0] % 8 == 0 and app[1] and
                all(not v or (v & 1 and base + 1548 <= v < base + length) for v in app[1:]),
                'BL2 初装应用向量表不符')
        version = re.search(rb'Solis v[0-9a-zA-Z.+-]+ (?:BL2|Next BL)-A / V[0-9.]+', data[0x20400:])
    else:
        require(data[0x20040:0x20048] != b'SLV7BL2\1', 'BL2 初装必须单独指定')
        version = re.search(rb'Solis v[0-9a-zA-Z.+-]+ / V[0-9.]+', data)
    require(version, '找不到 Solis 版本')
    print(version.group().partition(b' / ')[0].decode(), len(data), 'bytes', digest, flush=True)
    return data


def read_blocks(fd, start, count):
    require(0 <= start < start + count <= COUNT, '读取越界')
    data = os.pread(fd, BLOCK * count, BLOCK * start)
    require(len(data) == BLOCK * count, '升级盘短读')
    return bytearray(data)


def plan(fd, data):
    """Build all FAT12 changes in memory before issuing the first write."""
    boot = read_blocks(fd, 0, 1)
    size, sectors, reserved, copies, entries, total, media, fatsz = struct.unpack_from(
        '<HBHBHHBH', boot, 11)
    total = total or struct.unpack_from('<I', boot, 32)[0]
    require(boot[510:512] == b'\x55\xaa' and size == BLOCK and total == COUNT
            and reserved and copies in (1, 2) and entries and fatsz
            and sectors and not sectors & (sectors - 1), '未知 FAT 引导扇区')
    root = reserved + copies * fatsz
    first = root + (entries * 32 + BLOCK - 1) // BLOCK
    clusters = (COUNT - first) // sectors
    require(0 < clusters < 4085 and (clusters + 2) * 3 <= fatsz * BLOCK * 2,
            'FAT12 布局异常')
    fat = read_blocks(fd, reserved, fatsz)
    require(fat[:3] == bytes([media, 255, 255]), 'FAT 保留项异常')
    for n in range(1, copies):
        mirror = read_blocks(fd, reserved + n * fatsz, fatsz)
        if mirror != fat:
            # V7 advertises FAT16 but its cluster count selects FAT12 in vfat.
            # Preserve the primary's occupied cluster 2 and allocate from 3.
            require((sectors, reserved, copies, entries, fatsz, media) == (4, 6, 2, 512, 1, 248)
                    and boot[54:62] == b'FAT16   '
                    and fat == b'\xf8\xff\xff\xff' + bytes(BLOCK - 4)
                    and not any(mirror), 'FAT 副本不一致')
            raw = read_blocks(fd, root, first - root)
            require(raw[:12] == b'Ready   TXT ' and not any(raw[26:32])
                    and raw[32:44] == b'LBDZ 300W  \x08' and not any(raw[64:]),
                    '非空白 LBDZ 升级盘')
    directory = read_blocks(fd, root, first - root)
    ready = False
    slot = None
    protected = None
    for pos in range(0, entries * 32, 32):
        entry = directory[pos:pos + 32]
        if entry[0] == 0:
            slot = pos
            break
        if entry[0] == 229 or entry[11] == 15 or entry[11] & 8:
            continue
        require(not ready and entry[:11].upper() == b'READY   TXT'
                and not entry[11] & 0x18, '根目录异常或设备已报错 ' + repr(entry[:11]))
        ready = True
        protected = struct.unpack_from('<H', entry, 26)[0]
    require(ready and slot is not None, '缺少 Ready.TXT 或无空目录项')
    needed = (len(data) + BLOCK * sectors - 1) // (BLOCK * sectors)
    run = 0
    for c in range(2, clusters + 2):
        off = c * 3 // 2
        value = (struct.unpack_from('<H', fat, off)[0] >> (4 * (c % 2))) & 4095
        run = run + 1 if value == 0 and c != protected else 0
        if run == needed:
            break
    require(run == needed, '连续空闲空间不足')
    start = c - needed + 1
    original = bytes(fat)
    for k in range(start, c + 1):
        off, shift = k * 3 // 2, (k % 2) * 4
        old = struct.unpack_from('<H', fat, off)[0]
        link = k + 1 if k < c else 0xfff
        struct.pack_into('<H', fat, off, (old & ~(4095 << shift)) | (link << shift))
    index, pos = divmod(slot, BLOCK)
    page = directory[index * BLOCK:(index + 1) * BLOCK]
    now = datetime.datetime.now()
    stamp = (now.hour << 11) | (now.minute << 5) | (now.second // 2)
    date = ((now.year - 1980) << 9) | (now.month << 5) | now.day
    page[pos:pos + 32] = struct.pack('<11sBBB7HI', b'APP     BIN', 32, 0, 0,
                                     stamp, date, date, 0, stamp, date, 0, 0)
    writes = [(root + index, bytes(page))]
    payload = data + bytes(-len(data) % BLOCK)
    for offset in range(0, len(payload), 16 * BLOCK):
        writes.append((first + (start - 2) * sectors + offset // BLOCK,
                       payload[offset:offset + 16 * BLOCK]))
    for n in range(copies):
        for i in range(fatsz):
            span = slice(i * BLOCK, (i + 1) * BLOCK)
            if original[span] != fat[span]:
                writes.append((reserved + n * fatsz + i, bytes(fat[span])))
    struct.pack_into('<HI', page, pos + 26, start, len(data))
    writes.append((root + index, bytes(page)))
    require(all(s >= reserved and len(buf) % BLOCK == 0 and s + len(buf) // BLOCK <= COUNT
                for s, buf in writes), '写入越界')
    print('FAT12', '每簇扇区', sectors, 'FAT 副本', copies, '根目录', root,
          '起始簇', start, '写请求', len(writes), flush=True)
    return writes


def transfer(fd, writes):
    for sector, data in writes:
        try:
            require(os.pwrite(fd, data, sector * BLOCK) == len(data), '短写')
        except OSError as error:
            raise OSError(f'分区扇区 {sector} 写入失败 {error}') from error
    os.fsync(fd)


def plist(*args):
    return plistlib.loads(sp.check_output(args, timeout=10))


def descendants(node):
    yield node
    for child in node.get('IORegistryEntryChildren', []):
        yield from descendants(child)


def detect(serial, *, probe=False, loader=False):
    devices = plist('/usr/sbin/ioreg', '-arc', 'IOUSBHostDevice', '-l', '-w0')
    matches = [d for root in devices for d in descendants(root)
               if d.get('IOObjectClass') == 'IOUSBHostDevice' and d.get('idVendor') == 0x2e3c and
               d.get('idProduct') in (APP, BOOT)]
    require(len(matches) <= 1, '发现多个候选设备')
    if not matches:
        return None, None
    dev = matches[0]
    mode = dev['idProduct']
    if loader and mode==APP:
        # After replacing P02, an existing slot can boot without pausing
        # at the first-install screen. This is only a post-write check.
        identity=(dev.get('USB Product Name'),dev.get('bcdDevice'))
        require(dev.get('USB Serial Number')==serial and
                identity in (('Solis BL2',0x0302),('Solis 3 USB',0x0301)),
                '未匹配 Next BL 或分区应用')
        return APP,None
    if probe and mode==APP:
        require(dev.get('USB Serial Number')==serial and dev.get('USB Product Name')=='Solis BL2'
                and dev.get('bcdDevice')==0x0303, '未匹配 BL2 P01 诊断设备')
        return APP,None
    require(dev.get('USB Serial Number') == serial and
            dev.get('USB Product Name') == ('Solis 3 USB' if mode == APP else 'LBDZ Storage'),
            'USB 产品名或序列号不匹配')
    if mode == APP:
        return APP, None
    parts = [n['BSD Name'] for n in descendants(dev)
             if re.fullmatch(r'disk[0-9]+s[0-9]+', n.get('BSD Name', ''))]
    require(len(parts) <= 1, '分区不唯一')
    return BOOT, parts[0] if parts else None


def check(serial, disk):
    require(detect(serial) == (BOOT, disk) and re.fullmatch(r'disk[0-9]+s1', disk),
            '升级盘已改变')
    info = plist(DISK, 'info', '-plist', disk)
    require(info['DeviceIdentifier'] == disk and info['ParentWholeDisk'] == disk[:-2]
            and not info['Internal'] and info['WritableMedia'] and info['BusProtocol'] == 'USB'
            and info['VolumeName'] == 'LBDZ 300W' and info['DeviceBlockSize'] == BLOCK
            and info['Size'] == COUNT * BLOCK, '分区身份或容量异常')
    return info.get('MountPoint')


def write_device(args):
    require(os.geteuid() == 0 and int(os.environ['SUDO_UID']) > 0, '请从普通用户入口启动')
    disk = args.write
    require(not check(args.serial, disk), '升级盘仍挂载')
    path = '/dev/' + disk
    fd = os.open(path, os.O_RDWR | os.O_NOFOLLOW)
    try:
        os.setgroups([])
        os.setgid(int(os.environ['SUDO_GID']))
        os.setuid(int(os.environ['SUDO_UID']))
        require(os.geteuid() != 0, '降权失败')
        # Darwin DKIOCGETBLOCKSIZE and DKIOCGETBLOCKCOUNT on the opened fd.
        size = struct.unpack('<I', fcntl.ioctl(fd, 0x40046418, bytes(4)))[0]
        count = struct.unpack('<Q', fcntl.ioctl(fd, 0x40086419, bytes(8)))[0]
        require((size, count) == (BLOCK, COUNT), '打开的分区块大小或容量不符')
        data = firmware(args.bin, args.sha256, args.initial_bl2, args.probe_bl2, args.loader_bl2)
        writes = plan(fd, data)
        require(not check(args.serial, disk) and stat.S_ISBLK(os.fstat(fd).st_mode)
                and os.fstat(fd).st_rdev == os.stat(path).st_rdev, '分区变化或重新挂载')
        print('开始写入 APP.BIN，请保持供电和 USB 连接', flush=True)
        transfer(fd, writes)
    finally:
        os.close(fd)
    print('主机已写完并同步，接收结果请看模块屏幕', flush=True)


def update(args):
    require(os.geteuid() != 0, '请勿用 sudo 运行主程序')
    firmware(args.bin, args.sha256, args.initial_bl2, args.probe_bl2, args.loader_bl2)
    if args.probe_bl2 or args.loader_bl2:
        mode,disk=detect(args.serial)
        require(mode==BOOT and disk and re.fullmatch(r'disk[0-9]+s1',disk),'独立 BL2 仅从已确认的原厂升级分区安装')
        check(args.serial,disk)
    if args.check:
        print('只读检查', detect(args.serial))
        return
    with (HERE / 'build/session.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        run_session(args)


def run_session(args):
    probe=getattr(args,'probe_bl2',False)
    loader=getattr(args,'loader_bl2',False)
    print('请授权访问升级分区。若设备仍在应用中，请在开发者选项开启 USB 调试（旧版为 USB IAP），回到首页并断开负载。', flush=True)
    sp.run(['/usr/bin/sudo', '-v'], check=True)
    print('等待 PD300 接入，Ctrl+C 可在写入前取消', flush=True)
    deadline = time.monotonic() + 120
    sent = False
    while time.monotonic() < deadline:
        mode, disk = detect(args.serial)
        require(not (probe or loader) or mode==BOOT, '独立 BL2 仅可手动进入原厂 BL 后安装')
        if mode == APP and not sent:
            sp.run([USB, '--enter', args.serial], check=True, timeout=8)
            sent = True
            deadline = time.monotonic() + 45
            print('重启请求已确认，等待升级盘', flush=True)
        if mode == BOOT and disk:
            time.sleep(1)
            if check(args.serial, disk):
                sp.run([DISK, 'unmount', disk], check=True, timeout=20)
            require(not check(args.serial, disk), '卸载失败')
            sp.run(['/usr/bin/sudo', '/usr/bin/python3', '-I', HERE / 'flash.py',
                    args.bin, '--serial', args.serial, '--sha256', args.sha256,
                    *(['--initial-bl2'] if args.initial_bl2 else []),
                    *(['--probe-bl2'] if probe else []),
                    *(['--loader-bl2'] if loader else []), '--write', disk], check=True)
            break
        time.sleep(0.5)
    else:
        raise ValueError('等候设备超时')
    deadline = time.monotonic() + 60
    while time.monotonic() < deadline:
        time.sleep(1)
        if detect(args.serial,probe=probe,loader=loader)[0] == APP:
            if loader:
                print('同一设备已通过 Next BL 或分区应用回连，本次未发送应用包。',flush=True)
                return
            status = sp.run([USB, '--status'], capture_output=True, text=True, timeout=8)
            if probe:
                if args.serial in status.stdout and 'BL2 P01' in status.stdout and status.returncode==0:
                    print(status.stdout.strip(),flush=True)
                    return
                continue
            if args.initial_bl2 and not any(s in status.stdout.splitlines()
                                            for s in ('BL2 slot A', 'Next BL slot A')):
                continue
            if args.serial in status.stdout and ('Ready' in status.stdout or 'Busy.' in status.stderr):
                print('同一设备已回连并响应。请在屏幕核对版本，USB 不报告版本。')
                return
    raise ValueError('未确认应用回连，请检查屏幕，勿自动重刷')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('bin', type=Path)
    parser.add_argument('--serial', required=True)
    variant = parser.add_mutually_exclusive_group()
    variant.add_argument('--loader-bl2', action='store_true', help='仅用于原厂升级分区安装独立 P02')
    variant.add_argument('--probe-bl2', action='store_true', help='仅用于原厂升级分区安装 P01 只读诊断包')
    variant.add_argument('--initial-bl2', action='store_true', help='仅用于首次安装经过验证的 V7 BL2+A 组合包')
    parser.add_argument('--sha256', required=True)
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--check', action='store_true')
    group.add_argument('--write', help=argparse.SUPPRESS)
    args = parser.parse_args()
    try:
        require(re.fullmatch('[0-9A-F]{12}', args.serial), '序列号格式错误')
        (write_device if args.write else update)(args)
    except KeyboardInterrupt:
        sys.exit('已中断，若已开始传输请检查模块屏幕')
    except (ValueError, KeyError, OSError, sp.SubprocessError) as error:
        sys.exit(f'已停止，不自动重试。{error}')
