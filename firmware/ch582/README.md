# Solis 蓝牙保护板 · CH582F

[查看 Super Mini 实物图、选购与接线教程](../../docs/bluetooth.md)

**畅玩版按需选购。** 想用手机查看 PD300，或通过蓝牙连接第三方保护板（目前支持锂安 LABMS），才需要买 **1 块 CH582F Super Mini**。两项功能可以同时使用。Beta 3 的手机端仅支持查看，暂不支持远程控制。

**多品牌接收端有整片版和分区版。** 这块 CH582F 是蓝牙主机，同时是 PD300 的 I²C 从机。锂安 LABMS 自带蓝牙，只需一块 CH582F。蓝牙 Beta 3（原厂 BL）和 [Next BL 服务版](../../docs/dev-loader.md) 共用[保护板菜单](../src/bms_menu.inc)和[数据接收代码](../src/bms_link.c)。两个芯片分别构建、分别更新。

| 构建产物 | 用途 | 验证范围 |
|---|---|---|
| [host-phone.bin](host.cpp) | 公开版 CH582F-PD300-v5.bin，整片 USB 安装，兼顾锂安和手机查看 | 已装机验证锂安 4S 连接及读数更新。发布文件已与 Beta 3（原厂 BL）和微信解码器离线联调 |
| [host.bin](host.cpp) | 接 PD300 的 C/D/G，搜索锂安和带 Solis 标识的 BQ 电池端 | 锂安 4S 已实机验证搜索、选板、显示及放电时读数变化 |
| [battery.bin](battery.cpp) | 预研的 BQ40Z80 电池端，提供 Solis 数据和蚂蚁只读协议子集 | 编译和回放通过，实板及小程序兼容性待验证 |
| [receiver.bin](receiver.cpp) | 旧版双板实验，模拟地址 0x0B 的 BQ 电量计 | 仅用于旧方案，不能搜索锂安 |

蓝牙读数仅供显示，保护参数设置暂不支持。广播标识与 CRC 用于筛选和检错，无法认证设备身份。BQ 电池端的化学特性等扩展协议留待后续开发。

整片版 `host.bin` 和 `host-phone.bin` 都仅支持小板 USB ISP。要[通过 PD300 USB 和 I²C 升级小板](../../docs/ch582-iap.md)，先安装[分区版固定引导](iap/README.md)，再使用 PD300 Next BL 服务版 +74 和对应的签名包。台架阶段仍需保留小板 USB。

## 手机查看

分区接收端 v5 配合 PD300 +76 的「设置 → 高级 → 手机查看」提供持续只读共享。该开关独立于保护板连接方式，重启后保留。使用 WCH SDK CentPeri 的双角色初始化顺序。Beta 3（原厂 BL）配套的整片 `host-phone.bin` 也支持此功能，直接读取芯片编号生成广播名。旧 `host.bin` 和固定引导保留原有行为。见[微信小程序及数据格式](../../wechat/README.md)。

## 使用接收端

沿用已验证的 WeAct CH582F 接线，PD300 的 C 接 PB13（SCL），D 接 PB12（SDA），G 接通信地。CDG 不供电，开发板独立供电。断电接线，先确认两端通信参考地与 3.3 V 上拉，避免 USB 共地绕过保护开关或分流器。

断开手机与目标板的蓝牙连接。在 PD300 打开「设置 → 保护板 → 蓝牙连接」，按品牌和编号选择设备。收到首组有效数据后保存品牌、地址和编号。下次进入蓝牙模式时沿用上次选择，地址变化需重新搜索。有线模式保留蓝牙记录。点首页左上角电量查看电芯和温度等详情。

## 构建与测试

在仓库根目录运行以下命令。两个脚本只操作本地文件，输出到 `firmware/ch582/build/`。

```sh
./firmware/ch582/test.sh
./firmware/ch582/build.sh
```

- 回放需要 Bash、Clang++（C++17）、ASan 和 UBSan，无需芯片或 WCH SDK。测试覆盖锂安广播、分包、CRC、单体校验，以及 BQ 只读协议、倍率和失联处理。
- 交叉编译另需 Python 3、`shasum`、[WeAct CH583EVT.ZIP](https://github.com/WeActStudio/WeActStudio.WCH-BLE-Core/tree/master/SDK)（BLE V1.5）和 RISC-V GCC/G++。用 `CH583_EVT` 指定 ZIP 文件，用 `CROSS_COMPILE` 指定含末尾连字符的工具链前缀。默认路径见 [build.sh](build.sh)。SDK 和工具链不随仓库分发。
- 构建脚本校验 SDK 的 SHA-256，输出 ELF、BIN、HEX 和 SHA256SUMS。用 PlatformIO 的 riscv32-esp-elf GCC 12.2 默认配置复现的 +72 配套 `host.bin` SHA-256 为 `f99cb341ff0eb188863440d2865fb65d09d3191448427bb90891ddcde5c444b2`。WCH SDK 的 CH58x_i2c.c 清空地址寄存器时有一条 16 位转换告警。
- 已构建 PD300 的 Next BL 服务版 B 区应用并安装 Unicorn 2.1.4 和 pyelftools 后，运行 `python3 firmware/loader/test_bms_link.py --ch582`。它用 [锂安样本](test_lian.cpp)生成 49 字节帧，与 +72 样本逐字节比较，再交给 PD300 的 ARM 代码回放。无需连接实物。

## 同步与诊断

[接收端](host.cpp)使用 7 位地址 `0x2C`，PD300 驱动传入左移后的 `0x58`。帧尾为大端 CRC16/XMODEM。修改 [协议](lian.h) 时同步检查 [PD300 解析](../src/bms_link.c)。

| 命令 | 方向及长度（含 CRC） | 内容 |
|---|---|---|
| 0xA3 | PD300 写 12 字节 | 品牌、6 字节控制器序地址、3 字节大端编号。全零搜索，1 为 BQ，3 为锂安 |
| 0xA2 | PD300 读 50 字节 | 最多四个候选设备和信号强度 |
| 0xA1 | PD300 读 49 字节 | 状态、目标、序号、串数、SOC、总压、电流、容量、温度、单体电压 |

锂安仅查询总览和单体，两帧都通过校验后序号加一，255 后回到 0。PD300 读取同一序号不会延长样本有效期。接收端超过 2.4 秒未收到有效选择指令会释放蓝牙连接。锂安解析参考 [LiAn BLE](https://github.com/aurelius1688/esphome-labms/blob/b49e541/components/lian_bms_ble/lian_bms_ble.cpp)。

用 USB 数据线连接正常运行的接收端，安装 PyUSB 和 libusb，运行 `python3 firmware/ch582/monitor.py --seconds 10`。工具只查询 Solis BMS 诊断接口。未连接 PD300 时查询会临时启动扫描，不会主动选板。最后一次查询约 10 秒后结束临时扫描。

- `PD` 表示 PD300 的选择或搜索指令是否有效。`cmd/read/crcOK` 分别统计完整选择帧、I²C 读寻址和通过校验的选择帧。读寻址次数不能证明 PD300 已收到有效数据。
- `notify` 统计蓝牙通知，`state` 为 1 表示搜索，2 表示已连接待数据，3 表示有效。静置时相邻读数可能相同，观察 `seq` 能判断接收端是否持续取得完整样本。
- [check_ble.py](check_ble.py) 仅检查实验性 BQ 电池端，依赖 Bleak。使用 `--scan-only` 只核对广播。
