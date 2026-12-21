"""Read-only cumulative checks for the +63 or later service image. No refresh or bus writes."""
import argparse
import struct
import time
import send
import startup


def port_checks(page, previous=None):
    p = page(50)
    send.require(p[15] == 0x36334c4d, 'No complete GUI sample yet')
    def delta(index, start, end):
        values = page(index)[start:end]
        if previous is None:
            return values
        diff = [b-a for a,b in zip(previous(index)[start:end], values)]
        send.require(min(diff) >= 0, 'Counter reset or wrapped')
        return diff
    for i in range(3):
        total, failed = delta(50,2*i,2*i+2)
        yield from success(f'USB{i+1} 到期字段', total, failed)
        attempts, good = delta(15+i,4,6)
        yield from success(f'USB{i+1} 电压电流组', attempts, attempts-good)
        if i < 2:
            rx = delta(13+i,12,15)
            yield from success(f'USB{i+1} SW6306 RX', sum(rx), sum(rx[1:]))


def checks(page):
    p = page(50)
    yield from port_checks(page)
    yield ('LVGL 处理', p[11] <= 50000 and not p[12] if p[10] else None,
           f'{p[10]} 轮，最长 {p[11]} µs，超过 50 ms {p[12]} 次')
    yield ('GUI 执行与完成间隔', not (p[13] or p[14]) if p[10] else None,
           f'超过 50 ms 各 {p[13]}/{p[14]} 次')
    yield ('BQ 详情整笔', p[8] <= 30000 and not (p[7] or p[9]) if p[6] else None,
           f'{p[6]} 笔，失败 {p[7]}，最长 {p[8]} µs，超过 30 ms {p[9]} 次')


def success(label, total, failed):
    send.require(0 <= failed <= total, 'Inconsistent counts')
    if not total:
        yield label, None, '无请求'
    else:
        yield label, failed * 200 <= total, f'{total-failed}/{total}，{100*(total-failed)/total:.4f}%'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', required=True)
    parser.add_argument('--seconds', type=int, default=0, help='also check USB counts over this interval')
    args = parser.parse_args()
    if not 0 <= args.seconds <= 3600:
        parser.error('--seconds must be between 0 and 3600')
    dev = send.find(args.serial, send.APP)
    send.require(dev is not None, 'No matching application')
    info, _, _ = startup.header(dev)
    send.require(info[8] in (51,52,53), 'Requires +63 diagnostic pages')
    def sample():
        return {i:struct.unpack('<16I', startup.read_page(dev, i)) for i in (50,13,14,15,16,17)}

    def report(rows):
        passed = True
        for label, ok, note in rows:
            print({True:'达标',False:'未达标',None:'缺样'}[ok], label, note)
            passed = passed and ok is True
        return passed

    current = sample()
    passed = True
    if args.seconds:
        previous = current
        time.sleep(args.seconds)
        current = sample()
        elapsed = current[15][14] - previous[15][14]
        send.require(elapsed > 0, 'No advancing USB1 timestamp or device restarted')
        print(f'USB 采样窗口约 {elapsed} ms')
        passed = report(port_checks(current.get,previous.get))
    print(f'启动以来 · {args.serial} · {"AB"[info[1]]} 区')
    passed = report(checks(current.get)) and passed
    return 0 if passed else 1


if __name__ == '__main__':
    raise SystemExit(main())
