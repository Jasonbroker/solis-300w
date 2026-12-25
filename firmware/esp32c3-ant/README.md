# PD300 蓝牙接收端 · ESP32-C3（ANT BMS 版）

用 ESP32-C3 SuperMini 替代 CH582F / 官方 C3 接收端，接到 PD300 的 C/D/G 接口，蓝牙主机连接 **蚂蚁 BMS（ANT BMS）**，并沿用官方 C3 v14 的 I²C 从机协议与 Solis 手机服务。

PD300 主板只接受品牌 1（BQ）和品牌 3（锂安）的帧，所以本固件把蚂蚁 BMS 的采样按 **品牌 3（锂安兼容格式）** 上报，主板可正常显示电压、电流、SOC、剩余容量、单体电压、温度等。

## 接线

| PD300 | ESP32-C3 SuperMini |
| --- | --- |
| C 时钟 | GPIO7 / SCL |
| D 数据 | GPIO6 / SDA |
| G 通信地 | GND |
| 风扇 5 V | 5V（开发板支持 5 V 输入的引脚） |

I²C 7 位从地址 `0x2C`。装机时拔掉 C3 的 USB，避免调试串口干扰。

## 已实现

### 蚂蚁 BMS 侧（BLE 主机）

- 扫描匹配：广播名称包含 `ANT`，或广播服务 UUID `0xFFE0`。
- 连接 `FFE0` 服务，订阅 `FFE1` 通知。
- 每秒发送状态请求：`7E A1 01 00 00 BE 18 55 AA 55`（功能码 `0x01`，地址 `0x0000`，参数 `0xBE`，CRC16-Modbus）。
- 解析 `0x11` 状态帧，见 [include/ant_bms.h](include/ant_bms.h)：CRC16-Modbus、帧同步与长度校验、单体电压、温度、MOS/均衡温度、总压、电流、SOC/SOH、满充/剩余容量、循环容量、功率、保护/告警位。
- 映射到 32 字节锂安兼容采样（`makeSample`）：串数、SOC、总压 mV、电流 mA（大端 int32）、剩余容量 mAh、满充容量 0.01 Ah、温度 deciKelvin、单体 mV、MOS 温度、均衡温度。

### PD300 侧（I²C 从机）

- 沿用官方 C3 v14 的原始 I²C 从机中断实现（[src/pd300_bus.c](src/pd300_bus.c)）：中断内排空 RX FIFO、填 TX FIFO、开启 SCL 时钟拉伸，处理 repeated START。Arduino `Wire` 从机任务回调赶不上 PD300 的时序，会导致一直“等待蓝牙模块”。
- `A1`：49 字节实时帧（`'L','A',1,state,id[10],seq,sample[32],CRC16`），`state` 1=等待、2=已连接无有效采样、3=实时采样。
- `A2`：50 字节扫描列表帧（`'L','S',1,count,{id[10],rssi}×count,CRC16`），最多 4 个设备。蚂蚁设备 ID 合成为 `brand=3 + BLE MAC(6) + 3 字节编号(取自 MAC 末三字节)`，PD300 显示为“锂安 xxxxx”。
- `A3`：12 字节选板/租约（`brand 0` 浏览、`brand 3` 选中，CRC16-CCITT）。选中后保持连接，不因 PD300 暂停轮询而断开。
- `A6`：40/76 字节 SP1 面板/手机共享帧（转发给微信小程序用）。
- `A7/A8`：锂安参数读写，当前回 `LA_UNSUPPORTED (7)`（蚂蚁协议没有对应的锂安寄存器块）。
- `A9`：12 字节手机时间/日历寄存器，初始返回全 0，与官方未校时状态一致。
- I²C 消息队列 64 格，避免 C3 启动前 2 秒 PD300 突发写入丢帧（选板/手机帧）。

### 附加功能（本独立工程自带）

- Solis 手机通知服务 `50153041-...` / `50153042-...`：80 字节 SP1 数据、5×16 字节分片、20 字节通知。
- BLE OTA 服务 `50153043-...`（`.bin` 原始镜像，约 1.45 MB 本机 Bleak 实测成功）。
- BLE 配网服务 `50153050/51/52` 与 WiFi/HTTP 云端上报（需要小程序/服务器配置，未做真机云端验证）。
- 台架模式 `esp32c3-bench`：不接 PD300，自动搜索并连接蚂蚁 BMS，通过 USB 串口打印读数。

## 构建

PlatformIO（Arduino framework，`board = esp32-c3-devkitm-1`）：

```sh
pio run -e esp32c3                     # 生产静默固件（不输出串口日志）
pio run -e esp32c3-debug               # 调试固件（[I2C]/[STAT]/[ANT]/[DIAG]/A1FRAME 日志）
pio run -e esp32c3-bench               # 台架固件（无 PD300 也能连 ANT 读数）
pio run -e esp32c3 -t upload --upload-port COMx
```

分区表 [partitions.csv](partitions.csv)：4 MB Flash，双 OTA 分区（app0/app1 各 0x1D0000，otadata 0xE000）。

整片镜像（0x0 起）：

```sh
esptool.py --chip esp32c3 merge_bin -o merged.bin --flash_mode dio --flash_freq 80m --flash_size 4MB \
  0x0 bootloader.bin 0x8000 partitions.bin 0xE000 boot_app0.bin 0x10000 firmware.bin
```

## 实测

- PD300 + 蚂蚁 6 串 BMS：总压 20160 mV、SOC 100%、6 节单体约 3360 mV、温度约 12 ℃；PD300 面板正常显示数据。
- 串口日志确认 PD300 持续读取 A1 实时帧（约 3 次/秒），`state=3`、`conn=1`，I²C 无丢包、无重启。
- 扫描列表、选中、浏览切换、手机共享帧（A6）均正常。

## 与官方 ESP-IDF C3 工程的关系

官方 `firmware/esp32c3`（v0.3.0-beta.5，ESP-IDF 5.1.4 + NimBLE）与本目录是两套独立实现：本目录为 Arduino/PlatformIO，便于直接编译烧录和实验。若要整合进官方主线，可参考：

- `include/ant_bms.h`：蚂蚁协议解析（与平台无关，可直接复用）。
- `src/pd300_bus.c`：与官方 `bus.c` 基本一致，多了 `0xA9` 12 字节日历和 64 格消息队列。
- `src/main.cpp` 的 ANT 中央连接与 `makeSample`：扫描匹配、`FFE0/FFE1` 订阅、状态请求、采样映射（官方 `central::advertiseReport` / `notification` / `bqRead` 对应位置可接入）。
