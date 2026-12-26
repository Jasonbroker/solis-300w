#!/usr/bin/env python3
"""Cycle Solis C3 radio states for an external USB power meter."""
import argparse
import re
import time

import serial
from serial.tools.list_ports import comports


def show(*parts):
    print(time.strftime("%H:%M:%S"), *parts, flush=True)


def request(port, command="status"):
    # USB Serial/JTAG can drop a line during connection setup. Never replay
    # a mode change, only poll status again.
    for attempt in range(3):
        if attempt:
            command = "status"
        time.sleep(0.15)
        line = exchange(port, command)
        if line:
            return line
    raise RuntimeError("未收到 Solis C3 状态，请核对固件和 USB 连接。")


def exchange(port, command):
    port.reset_input_buffer()
    port.write((command + "\n").encode("ascii"))
    end = time.monotonic() + 2
    while time.monotonic() < end:
        line = port.readline().decode("ascii", errors="replace").strip()
        if "PD300 active" in line or re.match(r"C3 Solis-[0-9A-F]{4} PD300 ", line):
            raise RuntimeError("PD300 已接管，请用主板控制。")
        if line.startswith("scan first"):
            raise RuntimeError("未找到唯一匹配的蓝牙保护板。")
        if re.match(r"C3 Solis-[0-9A-F]{4} (IDLE|TEST) ", line):
            return line
    return None


def measure(port, seconds, bms):
    def stage(label, *markers):
        current = request(port)
        if not all(m in current for m in markers):
            raise RuntimeError("状态未就绪 " + current)
        show(label, f"测量 {seconds} 秒", current)
        time.sleep(seconds)
        after = request(port)
        if not all(m in after for m in markers):
            raise RuntimeError("状态已变化 " + after)
        if "live=1" in markers:
            def seq(line):
                return re.search(r" seq=(\d+)", line)[1]
            if seq(current) == seq(after) and seconds < 180:
                raise RuntimeError("电芯数据没有更新。")
        show("结束", after)

    def switch(cmd, condition):
        request(port, cmd)
        for _ in range(15):
            time.sleep(0.65)
            if condition in request(port):
                return
        raise RuntimeError("未就绪 " + cmd + "，请检查保护板是否空闲、在附近。")

    show(request(port))
    try:
        switch("off", "phase=0")
        stage("空闲", "IDLE", "adv=0", "phone=0")
        switch("scan", "phase=1")
        stage("搜索保护板", "TEST", "live=0", "adv=0")
        if bms:
            switch("link " + bms, "live=1")
            stage("连接保护板 " + bms, "live=1", "adv=0", "phone=0")
            switch("dual " + bms, "live=1")
            stage("双角色，可连接手机", "TEST", "live=1")
        switch("phone", "live=0")
        stage("仅手机查看", "TEST", "live=0")
    finally:
        request(port, "off")
        time.sleep(1)
        show("已请求退出测试", request(port))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", help="ESP32-C3 原生 USB 串口")
    parser.add_argument("--bms", help="可选，空闲蓝牙保护板的五位尾号")
    parser.add_argument("--seconds", type=int, default=45, help="每个阶段秒数，5 至 300")
    args = parser.parse_args()
    if args.bms is not None and not re.fullmatch("[0-9]{5}", args.bms):
        parser.error("--bms 需要五位数字")
    if not 5 <= args.seconds <= 300:
        parser.error("--seconds 允许 5 至 300")
    ports = [p.device for p in comports() if (p.vid, p.pid) == (0x303A, 0x1001)
             and (not args.port or args.port == p.device)]
    if len(ports) != 1:
        parser.error("请接入一块 ESP32-C3，或用 --port 指定原生 USB 串口。")
    with serial.Serial(port=None, baudrate=115200, timeout=0.4, write_timeout=1) as port:
        port.dtr = port.rts = False
        port.port = ports[0]
        if not port.is_open:
            port.open()
        time.sleep(1)
        measure(port, args.seconds, args.bms)


if __name__ == "__main__":
    try:
        main()
    except (RuntimeError, serial.SerialException) as exc:
        raise SystemExit(str(exc))
    except KeyboardInterrupt:
        raise SystemExit(130)
