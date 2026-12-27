"""Read the internal Next BL application's boot timing report. No OUT requests."""
import argparse
import re
import struct
import time

import send

# Four stamps per EP0 page, in startup_stats.h order. A missing event may be
# expected (e.g. the BQ switch is off, or the pack is empty or idle).
EVENTS = (
    '调度器启动前', 'GUI 开始', '首页创建完成', '首帧刷完标志',
    'SW1 初始化开始', 'SW1 初始化结束', 'BQ 探测阶段结束', 'SW1 首轮 ADC 开始',
    'SW1 首轮 ADC 返回', 'IC1 首次正温度', 'BQ 首轮轮询开始', 'BQ 首轮轮询返回',
    'BQ 轮询后满容量非零', 'SW2 初始化开始', 'SW2 初始化结束', 'INA 初始化开始',
    'INA 初始化结束', 'SW3 初始化开始', 'SW3 初始化结束', 'INA 首次有效电压',
    '辅助任务启动', '首次电池汇总返回', '汇总首次有效电压', '等待总压结束',
    'SOC 初始化完成', '风扇自检结束', '首轮辅助更新完成', '首页电芯',
    '首页总压', '首页剩余容量', '首页非零电量', '首页非零电流及有效总压',
)
STAMP_PAGES = 1+len(EVENTS)//4


def rtc(raw):
    second, fraction = divmod(raw, 65536)
    tens, units = divmod(second, 16)
    if tens > 5 or units > 9 or fraction > 255:
        return None
    return (tens*10+units)*256+255-fraction


def fan_samples(word):
    """Return only captured PH2 states. Old APPs leave this word zero."""
    if word >> 20 != 0xfa2:
        return []
    count = (word >> 16) & 15
    send.require(1 <= count <= 4, 'Invalid PH2 sample count')
    return [((word >> n) & 3, (word >> (n+2)) & 1, (word >> (n+3)) & 1)
            for n in range(0, count*4, 4)]


def report(header, rows):
    _, slot, clock, load, div, period, reference = header[:7]
    print(f'Next BL-{"AB"[slot]}  HCLK 配置 {clock/1e6:g} MHz  '
          f'SysTick LOAD {load}  TMR2 DIV {div} PR {period}')
    for label, (mode, latch, level) in zip(('接手', '开启', '关前', '关闭'), fan_samples(header[15])):
        print(f'风扇 PH2 {label}  模式 {mode}  输出 {latch}  引脚 {level}（无测速）')
    send.require(header[10] <= 4, 'Invalid SW1 pass count')
    if rows[5][3]:
        codes = ['/'.join(map(str, word.to_bytes(4, 'little'))) for word in header[11:11+header[10]]]
        print(f'SW1 初始化返回 {header[9]}，首轮端口/系统/ADC/状态返回码', *codes)
        if header[8] in (19,29,44,45,48,49,50,51,52,53):
            print('ADC 失败位 1 电气量、2 IC、4 NTC。ADC 和状态的 255 表示未到期。')
    first, lv_start, calendar, tick0 = rows[0]
    send.require(tick0, 'Missing scheduler timestamp')
    origin = rtc(calendar) if reference else None
    print('ERTC ms   RTOS ms   LVGL ticks   CPU Mcycles   事件')
    results = []
    for i, (cycles, lv, calendar, tick) in enumerate(rows):
        if not tick:
            continue
        ms = (tick-tick0) & 0xffffffff
        delta = (cycles-first) & 0xffffffff
        elapsed = rtc(calendar)
        # ERTC records seconds modulo a minute. Never infer wrap count for
        # late events (e.g. a pack attached after startup).
        wall = None
        if origin is not None and elapsed is not None and ms < 30000:
            wall = (elapsed-origin) % (60*256) * 1000/256
        # DWT wraps at 14.9 s at 288 MHz. Suppress ambiguous late samples.
        mc = delta/1e6 if ms < 14000 and wall is not None and wall < 14000 else None
        results.append((ms, i, wall, (lv-lv_start) & 0xffffffff, mc))
    frequency = None
    for ms, i, wall, lv, mc in sorted(results):
        real = '--' if wall is None else f'{wall:.1f}'
        cycles = '--' if mc is None else f'{mc:.2f}'
        print(f'{real:>7} {ms:>9} {lv:>12} {cycles:>13}   {EVENTS[i]}')
        if mc and 1500 <= wall <= 12000 and (frequency is None or wall > frequency[0]):
            frequency = (wall, mc*1000/wall)
    if frequency:
        print(f'DWT / LEXT ≈ {frequency[1]:.1f} MHz（前 {frequency[0]:.0f} ms，含调度暂停）')
    else:
        print('独立计时样本不足，无法从启动记录推算实频。')


def restart_status(word):
    states = ('采样未就绪', '空载', 'DC', 'MPPT', '关机中', 'USB1', 'USB2', 'USB3', 'XT30')
    index = word & 255
    state = states[index] if index < len(states) else '未知'
    reasons = ('端口条件或非首页', '息屏', '启动未确认', '未连接', '已发起', '已取消')
    flags = [reason for i, reason in enumerate(reasons) if word & (256 << i)]
    return f'{state} / ' + ('、'.join(flags) or '无拦截')


def read_page(dev, index):
    data = bytes(dev.ctrl_transfer(0xc0, 0x56, 0x3244, index, 64, 1500))
    send.require(len(data) == 64, 'Short timing report')
    return data


def header(dev):
    start = time.monotonic()
    values = struct.unpack('<16I', read_page(dev, 0))
    end = time.monotonic()
    send.require(values[0] == 0x31545353 and values[1] in (0, 1)
                 and values[2] and values[8] in (STAMP_PAGES, STAMP_PAGES+4, STAMP_PAGES+6, STAMP_PAGES+9, 19, 23, 29, 32, 44, 45, 48, 49, 50, 51, 52, 53),
                 'Unsupported timing report')
    return values, (start+end)/2, end-start


def bus_report(dev, hz, pages):
    def page(offset):
        return struct.unpack('<16I', read_page(dev, STAMP_PAGES+offset))

    def ms(cycles):
        return cycles * 1000 / hz

    print('前 10 秒内返回的 DMA 等待（含抢占和中断，跨任务不能相加）')
    for i, name in enumerate(('触屏', 'USB1 / BQ', 'USB2')):
        p = page(i)
        print(f'I2C{i+1} {name}  等待 {p[0]}  超时 {p[1]}  其他错误 {p[2]}'
              f'  累计 {ms(p[3]):.1f} ms  最长 {ms(p[4]):.1f} ms')
        if not p[5]:
            continue
        mode = {4:'TX', 5:'RX'}.get((p[9]>>8)&255, '?')
        flags = ('无', '已使能', '挂起', '已使能并挂起')
        irq = '/'.join(flags[(p[13]>>shift)&3] for shift in (0, 2, 4))
        print(f'  首次超时 RTOS {p[5]-1} ms  {mode}  等待 {ms(p[15]):.1f} ms'
              f'  软件剩余 {p[9]>>16}  DMA 剩余 {p[11]}  错误 {p[9]&255}')
        print(f'  STS={p[6]:08x} CTRL1={p[7]:08x} CTRL2={p[8]:08x}'
              f' DMA_CTRL={p[10]:08x} DMA_STS={p[12]:08x}')
        print(f'  STOP 标志/使能 {(p[6]>>5)&1}/{(p[7]>>5)&1}'
              f'  SCL/SDA {p[14]&1}/{(p[14]>>1)&1}  事件/错误/DMA 中断 {irq}'
              f'  PRIMASK={(p[13]>>8)&1} BASEPRI={p[13]>>16}')
    gui = page(3)
    count, total, peak, end = gui[:4]
    print(f'GUI 截至 {end} ms 完成 {count} 轮，循环内累计 {ms(total):.1f} ms，'
          f'最长 {ms(peak):.1f} ms（不含轮间主动延时）')
    if gui[15] == 0x31414e49:
        print(f'INA226 开机至今有效 {gui[5]} 次，最后一次在 {gui[6]} ms，最长间隔 {gui[7]} ms，'
              f'超过 500 ms / 3000 ms 各 {gui[8]} / {gui[13]} 次，'
              f'读取失败 {gui[9]}，超范围 {gui[10]}，显示沿用 {gui[11]}，显示过期 {gui[12]}')
    if gui[14]>>24 == 0x66:
        print('USB 状态（+76 起页面、负载和息屏仅供诊断）', restart_status(gui[14]))
    if pages >= STAMP_PAGES+6:
        for port in (1, 2):
            p = page(3+port)
            print(f'USB{port} SW6306 开机至今 RX 等待成功 {p[12]}，超时 {p[13]}'
                  f'（含提前结束 {p[15]}），其他错误 {p[14]}，错误中断 {p[0]}')
            if p[0]:
                names = ('BUSERR', 'ARLOST', 'OUF', 'PECERR', 'TMOUT', 'ALERTF')
                counts = ' '.join(f'{name}={p[6+i]}' for i, name in enumerate(names))
                print(f'  首次中断 STS={p[1]:08x} CTRL2={p[2]:08x} CLKCTRL={p[3]:08x}'
                      f' 软件/DMA 剩余 {p[4]>>16}/{p[4]&65535} SCL/SDA {p[5]&1}/{p[5]>>1}')
                print('  累计', counts)
    if pages>=51:
        p=page(50-STAMP_PAGES)
        if p[15]==0x36334c4d:
            for i in range(3):
                total,failed=p[2*i:2*i+2]
                if total:
                    print(f'USB{i+1} 到期字段成功 {total-failed}/{total} ({100*(total-failed)/total:.4f}%)')
            if p[6]:
                print(f'BQ 详情整笔 {p[6]} 次，失败 {p[7]}，最长 {p[8]} µs，超过 30 ms {p[9]} 次')
            else:
                print('BQ 详情尚未采样')
            print(f'LVGL 累计 {p[10]} 轮，最长 {p[11]} µs，超过 50 ms {p[12]} 次，'
                  f'GUI 执行/完成间隔超过 50 ms 各 {p[13]}/{p[14]} 次')
    if pages==53:
        p=page(52-STAMP_PAGES)
        print(f'USB1 预配置接收 DMA {p[12]} 次')
        if any(p[13:]):
            print(f'后台启动检查 峰值 {p[13]} µs，启动确认 {p[15]} 次，峰值 {p[14]} µs')
        for i in range(2):
            q=p[6*i:6*i+6]
            print(f'USB{i+1} ADC 0x31 重读间隔（µs，错误/总数） '
                  f'<150 {q[1]}/{q[0]} 150–299 {q[3]}/{q[2]} ≥300 {q[5]}/{q[4]}')
    if pages>=52:
        p=page(51-STAMP_PAGES)
        print(f'GUI 分段峰值 µs / 超过 50 ms 次数，跳过绘制 {p[14]} 轮，最长完成间隔 {p[15]} ms')
        for i,name in enumerate(('布局','绘制/传输','BQ 建页','BQ 清理','BQ 更新','LVGL 非绘制','GUI 其余逻辑')):
            print(f'  {name} {p[2*i]} / {p[2*i+1]}')
    if pages in (50,51,52,53):
        p=page(49-STAMP_PAGES)
        if p[2] and not p[15]&1:
            print(f'GUI 窗口 {p[0]}–{p[1]} ms，{p[2]} 轮，最长完成间隔 {p[7]} ms，'
                  f'间隔/执行 ≥50 ms 各 {p[8]}/{p[9]} 次')
            print(f'  LVGL {p[12]} 轮，累计 {p[5]/1000:.1f} ms，最长 {p[6]/1000:.1f} ms，'
                  f'其余逻辑单轮最长 {p[13]/1000:.1f} ms，显示 {p[10]} 像素/{p[11]} 次提交')
    if pages in (49,50,51,52,53):
        task_report(page)
    if pages == 32:
        trace_report(page, hz)
    if pages == 23:
        sample_report(page)
    if pages in (29,44,45,48,49,50,51,52,53):
        profile_report(page)
    if pages in (44,45,48,49,50,51,52,53):
        bq_report(page, pages in (48,49,50,51,52,53))
    if pages in (45,48,49,50,51,52,53):
        deadline_report(page, pages in (48,49,50,51,52,53), pages>=51)
    if pages in (19,29,44,45,48,49,50,51,52,53):
        clocks = page(9)
        for bus in range(3):
            p = page(6+bus)
            print(f'USB{bus+1} 50 ms 调度截至 {p[14]} ms，共 {p[0]} 轮，错过 {p[1]} 拍，'
                  f'端口/系统读取失败 {p[2]}/{p[3]} 次')
            print(f'  成功/尝试  电气量 {p[5]}/{p[4]}  IC {p[7]}/{p[6]}  '
                  f'NTC {p[11]}/{p[10]}  协议 {p[13]}/{p[12]}')
            if p[7]:
                age = (p[14]-p[8]) & 0xffffffff
                last = f'距更新 {age} ms' if age < 0x80000000 else '本轮刚更新'
                print(f'  IC 首次有效 {p[15]} ms，{last}，最长更新间隔 {p[9]} ms')
        print(f'USB1 暂停时序切换 {clocks[3]}，ADC 未收齐 {clocks[4]} 次')
        tag, reg, a, b = clocks[15].to_bytes(4, 'big')
        if tag == 0x77:
            print(f'USB1 最近限值回读 CTRL=0x{reg:02X} 输入 {a&127} W 输出 {b&127} W（可能为回滚值）')
        elif tag == 0x78:
            print(f'USB1 限值读取失败 寄存器 0x{reg:02X} 请求长度 {a} 返回码 {b}')
        elif tag == 0x79:
            print(f'USB1 限值只读到写前 CTRL=0x{b:02X}，未完成整组回读')
        if clocks[5] == 0x32354753:
            print(f'USB1 调度保护进入/退出 {clocks[6]}/{clocks[7]}，提前释放 {clocks[8]}，'
                  f'启动读取失败 {clocks[9]}，最长保护 {clocks[10]/288:.2f} µs')
        if clocks[11] == 0x33354353:
            print(f'USB1 等待前 STOP {clocks[12]} 次，其中 ADC 完整 {clocks[13]}，拒绝 {clocks[14]}')
    if pages == STAMP_PAGES+9:
        p = page(6)
        print(f'USB1 端口 0x1C 时序对照 {p[0]}/384，未纳入 {p[1]}，恢复前忙 {p[3]}')
        for i, name in enumerate(('原时序', '重启外设同速', '延长 SCL 低电平')):
            ok, timeout, other, skipped = p[4+4*i:8+4*i]
            total = ok+timeout+other
            rate = f'{100*ok/total:.1f}%' if total else '尚无样本'
            print(f'  {name}  成功 {ok}/{total} ({rate})  超时 {timeout}  其他 {other}  跳过 {skipped}')
        for port in (1, 2):
            p = page(6+port)
            print(f'USB{port} 提前结束时 SCL/SDA 00/10/01/11 各 {"/".join(map(str,p[:4]))} 次')
            best = f'{p[7]*1e6/hz:.2f} µs' if p[6] else '尚无样本'
            print(f'  恢复时 SDA 释放至数字高电平（含程序开销）最快 {best}，'
                  f'≤0.5/1/2/4/>4 µs 分桶 {"/".join(map(str,p[8:13]))}，'
                  f'未见高电平 {p[13]}，跳过 {p[4]}，计时异常 {p[5]}')


BQ_OPS = ('0D 电量', '0F 剩余容量', '10 满充容量', '17 循环', '12 放空时间', '13 充满时间',
          '0A 电流', '4F 健康度', '54 发状态命令', '54 读状态', '71 发单体命令', '71 读 C1–4',
          '7B 发单体命令', '7B 读 C5–6')


def gauge_ops(services):
    return BQ_OPS + (('09 总压','详情命令','详情读数') if services else ())


def deadline_report(page, services=False, detail=False):
    ops = gauge_ops(services)
    for _ in range(4):
        p = page(21+len(ops))
        if not p[0] & 1:
            break
    else:
        print('BQ 限时计数正在更新，本次未读')
        return
    causes = ('预算到期', 'NACK', '提前 STOP', '总线或中断错误', '循环耗尽')
    extra='（详情命令与应答共用 22 ms）' if detail else ''
    print(f'BQ 单笔限时 50 ms{extra}，已发起 {p[1]} 笔，超时后确认已完成 {p[7]} 笔')
    print('  ' + '，'.join(f'{name} {p[i]}' for i, name in enumerate(causes, 2)))
    if 2 <= p[12] <= 6 and p[8] < len(ops):
        phase = {0:'DMA', 2:'TDIS', 64:'TDC', 128:'TCRLD', 32768:'BUSY'}.get(p[9], '?')
        print(f'  最近异常 {p[15]} ms，{ops[p[8]]} 等 {phase}，{causes[p[12]-2]}，'
              f'已过 {p[11]/1000:.3f} ms，STS={p[10]:08x} CTRL2={p[13]:08x} '
              f'SCL/SDA={p[14]&1}/{(p[14]>>1)&1}')


def bq_report(page, services=False):
    ops = gauge_ops(services)
    # Only read the RAM snapshots. Never retry a bus operation or a write.
    for _ in range(4):
        s = page(20+len(ops))
        if s[0] & 1:
            continue
        rows = [page(20+i) for i in range(len(ops))]
        if page(20+len(ops))[0] == s[0]:
            break
    else:
        print('BQ 分项快照跨轮，已舍弃此次读数')
        return
    print(f'BQ 常规轮询 {s[1]} 轮，未计 {s[2]} 轮，累计溢出跳过 {s[8]} 笔。单位 ms。')
    if not s[1]:
        return
    print(f'  SDK 顶层返回 NACK {s[9]}，超时 {s[10]}，其他错误 {s[11]}。'
          f'驱动成功后短帧 {s[12]}，PEC 错 {s[13]}，帧头错 {s[14]}。')
    print('  操作  次数  I²C错误  帧异常  平均  平均在核  最长  最长时在核  ≥50/200 ms')
    for name, p in zip(ops, rows):
        if p[0]:
            print(f'  {name}  {p[0]}  {p[1]}  {p[2]}  {p[3]/p[0]/1000:.3f}  {p[4]/p[0]/1000:.3f}  '
                  f'{p[5]/1000:.3f}  {p[6]/1000:.3f}  {p[7]}/{p[15]}')
    print(f'BQ 最慢第 {s[3]} 轮，开始于 {s[7]} ms，总耗时 {s[4]/1000:.3f}，'
          f'在核 {s[5]/1000:.3f}，离核 {(s[4]-s[5])/1000:.3f}')
    print('  操作  整笔  在核  离核  发起/等待/收尾（各项括号内为在核）  结果')
    wall, run = s[4], s[5]
    for i, (name, p) in enumerate(zip(ops, rows)):
        if not s[6] & (1 << i):
            continue
        wall -= p[11]
        run -= p[14]
        parts = ' / '.join(f'{(p[j]-a)/1000:.3f}({(p[j+3]-b)/1000:.3f})'
                           for j, a, b in ((9,0,0), (10,p[9],p[12]), (11,p[10],p[13])))
        result = {0:'完成', 256:'短帧', 257:'PEC 错', 258:'帧头错'}.get(p[8], f'I²C 返回 {p[8]}')
        print(f'  {name}  {p[11]/1000:.3f}  {p[14]/1000:.3f}  {(p[11]-p[14])/1000:.3f}  {parts}  {result}')
    print(f'  传输外（含处理及计时取整） {wall/1000:.3f}，在核 {run/1000:.3f}')


def task_report(page):
    for _ in range(3):
        p=page(48-STAMP_PAGES)
        if not p[15]&1:
            break
    else:
        print('任务计数更新中，本次跳过')
        return
    n=p[0]
    print(f'USB3 任务归因 {n}/2048 轮，计数不一致跳过 {p[13]} 轮。中断计入被打断的任务。')
    if not n:
        return
    print(f'平均离核 {p[11]/n/1000:.3f} ms，每轮窗口内显示提交 {p[12]/n:.0f} 像素')
    for i,name in enumerate(('GUI','I2C2','I2C3','ADC/LED','其他')):
        print(f'  {name} 平均 {p[i+1]/n/1000:.3f} ms，单轮最长 {p[i+6]/1000:.3f} ms')


def profile_report(page):
    names = ('INA 初始化','SW3 初始化','USB3 整轮','INA226 测量','USB3 端口与系统',
             'USB3 ADC','USB3 协议','BQ SBS')
    print('任务在核运行时间含中断，整轮含各子项。单位 ms。')
    for i in range(4):
        data = page(10+i)
        for j in range(2):
            n,wall,run,peak,peak_run,slow,late,skipped = data[8*j:8*j+8]
            if n:
                print(f'{names[i*2+j]}  {n} 次，平均用时 {wall/n/1000:.3f}，'
                      f'在核 {run/n/1000:.3f}，离核 {(wall-run)/n/1000:.3f}，'
                      f'最长 {peak/1000:.3f}，最长在核 {peak_run/1000:.3f}，'
                      f'≥50/200 ms 各 {slow}/{late} 次，未计 {skipped}')
    for bus in range(2):
        p = page(14+bus)
        print(f'USB{bus+1} 读前任务切换（错误/总数）',
              ' '.join(f'{name} {p[2*k+1]}/{p[2*k]}' for k,name in enumerate(
                  ('未切出','仅写地址阶段','仅寄存器阶段','两段都切出','读阶段切出（含重叠）'))))
        print(f'  双字节 DMA 已满，FFFF 成功 {p[12]}/{p[10]}，错误 {p[13]}/{p[11]}。'
              f'端口成功 {p[14]}，错误 {p[15]}')
        q = page(16+bus)
        print('  写寄存器号至发起重读（µs，错误/总数）',
              ' '.join(f'{label} {q[k+1]}/{q[k]+q[k+1]}' for k,label in zip(range(0,16,2),
                       ('<150','150–299','300–319','320–349','350–399','400–499','500–999','≥1000')) if q[k] or q[k+1]))
        edges = page(18+bus)
        for j in range(2):
            n,gap,bits,raw,a,b,phase,rc = edges[8*j:8*j+8]
            if n:
                parts = [f'{(bits>>i)&511:09b}' for i in (18,9,0)]
                print(f'  端口返回 {rc}，{n} 个 SCL 上升沿，末 27 位', *parts,
                      f'DMA {raw:04X}，最大观察间隔 {gap/288:.2f} µs，'
                      f'写地址/寄存器 {a/288:.1f}/{b/288:.1f} µs，切换位 {phase}')


def sample_report(page):
    p = page(6)
    if not p[9]:
        print('USB1 尚未开始采样')
        return
    send.require(p[9] == 0x39344153, 'Unknown SW1 acquisition report')
    print(f'USB1 时序对照 {p[0]}/384，累计 {p[3]} 轮，恢复前忙 {p[2]}，未参与 {p[10]}')
    # A fresh channel 9 result can precede the end of the current round.
    # The previous round's timestamp would then give a negative age.
    freshness = '尚无有效读数'
    if p[5]:
        delta = (p[7]-p[6]) & 0xffffffff
        age = f'上轮结束时距更新 {delta} ms' if delta < 0x80000000 else '本轮刚更新'
        freshness = f'首次 {p[11]} ms，{age}，最长间隔 {p[8]} ms'
    print(f'USB1 IC 尝试 {p[4]} 次，有效正温度 {p[5]} 次，上轮结束 {p[7]} ms，{freshness}')
    labels = ('27/5', '延长低电平', '缩短高电平', '延长高电平', '增加数据保持时间', '增加数据建立时间', '持续 27/5')
    for i, name in enumerate(labels):
        s = page(7+i)
        if not s[1]:
            continue
        print(f'  {name} CLKCTRL={s[0]:08x} 共 {s[1]} 轮，原时序旁路 {s[2]} 笔，'
              f'端口/系统/状态成功 {s[3]}/{s[4]}/{s[5]}，ADC 完整 {s[15]} 轮，IC 有效/尝试 {s[8]}/{s[7]}')
        print(f'    ADC 读取完整 {s[6]} 笔，通道 0/1/2/3/9/10 失败或缺字节 ' + '/'.join(map(str,s[9:15])))


def trace_report(page, hz):
    stats = page(6)
    control = stats[9] == 0x32323056
    gap = stats[9] == 0x38344753
    if gap:
        print(f'SW1 重复 START 共 {stats[10]} 次，加入等待 {stats[12]} 次，计时超出窗口 {stats[11]} 次')
        print(f'USB1 端口 DMA 完成后读失败 {stats[13]+stats[14]} 次，其中 FF FF {stats[14]} 次，成功且 FF FF {stats[15]} 次')
    if control:
        print('v0.2.2 原厂库对照，保留原时序和完整 SDK 等待')
        for i in range(2):
            other, ones, good_ones = stats[10+3*i:13+3*i]
            print(f'USB{i+1} 端口 DMA 完成后读失败 {other+ones} 次，其中 FF FF {ones} 次，成功且 FF FF {good_ones} 次')
    print(f'USB1/2 端口时序 {stats[0]}/{stats[1]}，各 384 轮，恢复前忙 {stats[2]}')
    age = f'{(stats[7]-stats[6]) & 0xffffffff} ms' if stats[5] else '尚无有效读数'
    print(f'USB1 ADC 共 {stats[3]} 轮，IC 接收等待 {stats[4]} 次，正温度有效 {stats[5]} 次，'
          f'截至 {stats[7]} ms 距上次更新 {age}，已完成的最长间隔 {stats[8]} ms')
    groups = page(7) + page(8)
    print('0x1C 端口读，名义 SCL 低/高时长（µs），边沿为数字采样，* 表示 DMA 剩余已为零')
    names = ('5/5', '15/5', '5/15', '15/15', '27/5', '27/27', 'USB2 5/5')
    if gap:
        names = tuple(f'{low}/5 等待 {delay} µs' for low in (5,27) for delay in (0,50,240)) + ('USB2 5/5',)
        print('各组进入读相位的次数',[(groups[28+i//2] >> (16*(i%2))) & 65535 for i in range(6)])
    for i, name in enumerate(names):
        if control and i not in (0, 6):
            continue
        ok, timeout, other, skipped = groups[i*4:i*4+4]
        print(f'  {name} 成功 {ok}/{ok+timeout+other}，超时 {timeout}，其他 {other}，跳过 {skipped}')
        for result in range(2):
            p = page(9+2*i+result)
            if not p[0]:
                continue
            # The first stored edge need not be the start of a clock pulse.
            edges = ' '.join(f'{((n>>3)-(p[4]>>3))*1e6/hz:.2f}:{n&1}{(n>>1)&1}{"*" if n&4 else ""}'
                             for n in p[4:])
            print(f'    返回 {p[3]&255}，SDK 错误 {(p[3]>>8)&255}，'
                  f'尾段最大采样间隔 {p[1]*1e6/hz:.2f} µs，SCL/SDA {edges}')


def read_report(dev):
    info, begin, overhead = header(dev)
    rows = []
    for page in range(1, STAMP_PAGES):
        rows.extend(struct.iter_unpack('<4I', read_page(dev, page)))
    report(info, rows)
    if info[8] > STAMP_PAGES:
        bus_report(dev, info[2], info[8])
    # Estimate the running frequency independently of both firmware timers.
    time.sleep(1)
    again, end, delay = header(dev)
    send.require(again[:7] == info[:7] and read_page(dev, 1)[:16] == struct.pack('<4I', *rows[0]),
                 'Application changed during read')
    delta = (again[7]-info[7]) & 0xffffffff
    if delta and end-begin < 4 and overhead+delay < 0.02:
        print(f'DWT / 电脑单调时钟 ≈ {delta/(end-begin)/1e6:.1f} MHz（当前运行）')
    else:
        print('USB 计时不可靠，跳过运行频率估计。')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', required=True)
    args = parser.parse_args()
    try:
        send.require(re.fullmatch('[0-9A-F]{12}', args.serial), 'Expected device serial')
        device = send.find(args.serial, send.APP)
        send.require(device is not None, 'Next BL app with USB debugging not connected')
        read_report(device)
    except (ValueError, OSError) as exc:
        parser.exit(1, f'Startup report: {exc}\n')
