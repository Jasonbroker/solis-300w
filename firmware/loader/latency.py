"""Read-only cumulative checks for the +63 or later service image. No refresh or bus writes."""
import argparse
import struct
import send
import startup


def checks(page):
    p = page(50)
    send.require(p[15] == 0x36334c4d, 'No complete GUI sample yet')
    for i in range(3):
        total, failed = p[2*i:2*i+2]
        yield from success(f'USB{i+1} 到期字段', total, failed)
        if i < 2:
            rx = page(13+i)
            yield from success(f'USB{i+1} SW6306 RX', sum(rx[12:15]), sum(rx[13:15]))
    yield ('LVGL 处理', p[11] <= 50000 and not p[12] if p[10] else None,
           f'{p[10]} 轮，最长 {p[11]} µs，超过 50 ms {p[12]} 次')
    yield ('GUI 执行与完成间隔', not (p[13] or p[14]) if p[10] else None,
           f'超过 50 ms 各 {p[13]}/{p[14]} 次')
    yield ('BQ 详情整笔', p[8] <= 30000 and not (p[7] or p[9]) if p[6] else None,
           f'{p[6]} 笔，失败 {p[7]}，最长 {p[8]} µs，超过 30 ms {p[9]} 次')


def success(label, total, failed):
    if not total:
        yield label, None, '无请求'
    else:
        send.require(0 <= failed <= total, 'Inconsistent counts')
        yield label, failed * 200 <= total, f'{total-failed}/{total}，{100*(total-failed)/total:.4f}%'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', required=True)
    args = parser.parse_args()
    dev = send.find(args.serial, send.APP)
    send.require(dev is not None, 'No matching application')
    info, _, _ = startup.header(dev)
    send.require(info[8] in (51,52), 'Requires +63 diagnostic pages')
    print(f'启动以来 · {args.serial} · {"AB"[info[1]]} 区')
    passed = True
    for label, ok, note in checks(lambda i: struct.unpack('<16I', startup.read_page(dev, i))):
        print({True:'达标',False:'未达标',None:'缺样'}[ok], label, note)
        passed = passed and ok is True
    return 0 if passed else 1


if __name__ == '__main__':
    raise SystemExit(main())
