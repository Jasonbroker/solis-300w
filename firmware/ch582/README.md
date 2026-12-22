# Solis 蓝牙保护板 · CH582F

[查看 Super Mini 实物图、选购与接线教程](../../docs/bluetooth.md)

**畅玩版按需选购。** 想用手机查看 PD300，或通过蓝牙连接第三方保护板（目前支持锂安 LABMS），才需要买 **1 块 CH582F Super Mini**。两项功能可以同时使用。Beta 4 的手机端仅支持查看，暂不支持远程控制。

**多品牌接收端有整片版和分区版。** 这块 CH582F 是蓝牙主机，同时是 PD300 的 I²C 从机。锂安 LABMS 自带蓝牙，只需一块 CH582F。蓝牙 Beta 4（原厂 BL）和 [Next BL 服务版](../../docs/dev-loader.md) 共用[保护板菜单](../src/bms_menu.inc)和[数据接收代码](../src/bms_link.c)。两个芯片分别构建、分别更新。

| 构建产物 | 用途 | 验证范围 |
|---|---|---|
| [host-phone.bin](host.cpp) | 公开版 CH582F-PD300-v8.bin，整片 USB 安装，兼顾锂安和手机查看 | 已装机验证锂安 4S 连接及读数更新。发布文件已与 Beta 4（原厂 BL）和微信解码器离线联调 |
| [host.bin](host.cpp) | 接 PD300 的 C/D/G，搜索锂安和带 Solis 标识的 BQ 电池端 | 锂安 4S 已实机验证搜索、选板、显示及放电时读数变化 |
| [battery.bin](battery.cpp) | 预研的 BQ40Z80 电池端，提供 Solis 数据和蚂蚁只读协议子集 | 编译和回放通过，实板及小程序兼容性待验证 |
| [receiver.bin](receiver.cpp) | 旧版双板实验，模拟地址 0x0B 的 BQ 电量计 | 仅用于旧方案，不能搜索锂安 |

锂安支持[本机参数设置](../../docs/bluetooth.md#在机身修改锂安参数)，手机和 BQ 蓝牙连接维持只读。广播标识与 CRC 用于筛选和检错，无法认证设备身份。BQ 电池端的化学特性等扩展协议留待后续开发。

整片版 `host.bin` 和 `host-phone.bin` 都仅支持小板 USB ISP。要[通过 PD300 USB 和 I²C 升级小板](../../docs/ch582-iap.md)，先安装[分区版固定引导](iap/README.md)，再使用 PD300 Next BL 服务版 +74 和对应的签名包。台架阶段仍需保留小板 USB。

## 手机查看

分区接收端 v5 配合 PD300 +76 的「设置 → 高级 → 手机查看」提供持续只读共享。该开关独立于保护板连接方式，重启后保留。使用 WCH SDK CentPeri 的双角色初始化顺序。Beta 4（原厂 BL）配套的整片 `host-phone.bin` 也支持此功能，直接读取芯片编号生成广播名。旧 `host.bin` 和固定引导保留原有行为。见[微信小程序及数据格式](../../wechat/README.md)。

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
| 0xA7 | PD300 写 30 字节 | 目标 10、序号 4、页和字偏移各 1、原值与新值各 4、临时校验输入 4、CRC 2 |
| 0xA8 | PD300 读 50 字节 | 目标 10、序号 4、页 1、结果 1、数据 32、CRC 2 |

+85 / v8 在两轮遥测之间处理一笔请求。[页表和约束](lian_pages.h)固定允许范围，偏移 255 只读。其他偏移仅允许匹配机型、原值和本机授权后写单项，[接收端](lian_settings.h)检查应答及新查询结果。设置命令不重发。若连接中断或容量仅写完一项，重新读回再处理。PIN 不落盘，禁止把总线原始数据用于日志或手机共享。不要把机内总线视为加密信道。

锂安常规轮询查询总览和单体，两帧都通过校验后序号加一，255 后回到 0。PD300 读取同一序号不会延长样本有效期。接收端超过 2.4 秒未收到有效选择指令会释放蓝牙连接。锂安解析参考 [LiAn BLE](https://github.com/aurelius1688/esphome-labms/blob/b49e541/components/lian_bms_ble/lian_bms_ble.cpp)。

用 USB 数据线连接正常运行的接收端，安装 PyUSB 和 libusb，运行 `python3 firmware/ch582/monitor.py --seconds 10`。工具只查询 Solis BMS 诊断接口。未连接 PD300 时查询会临时启动扫描，不会主动选板。最后一次查询约 10 秒后结束临时扫描。

- `PD` 表示 PD300 的选择或搜索指令是否有效。`cmd/read/crcOK` 分别统计完整选择帧、I²C 读寻址和通过校验的选择帧。读寻址次数不能证明 PD300 已收到有效数据。
- `notify` 统计蓝牙通知，`state` 为 1 表示搜索，2 表示已连接待数据，3 表示有效。静置时相邻读数可能相同，观察 `seq` 能判断接收端是否持续取得完整样本。
- [check_ble.py](check_ble.py) 仅检查实验性 BQ 电池端，依赖 Bleak。使用 `--scan-only` 只核对广播。

## 备用板 USB 独立测试

仅在备用 CH582F 上使用 [phone-bench.cpp](phone-bench.cpp)，只接 USB，断开 C/D/G。它复用整片版的手机服务，模拟主板 +83、USB1 输入及锂安 00000 的 4 串数据。不会启用 I²C、搜索或连接真实保护板。它不能验证双连接并发或实际传感器读数。

1. 在仓库根目录运行 `bash firmware/ch582/build.sh phone-bench`。这个目标单独生成 `build/phone-bench.bin` 和 `build/phone-bench.sha256`，默认发布构建不包含它。只对已核对 UID 的备用板使用此整片镜像。
2. 运行 `python3 firmware/ch582/monitor_bench.py --seconds 60`。USB 轮询期间广播 `Bench-XXXX`。名称取自运行时芯片标识，可能与 ISP 的 UID 尾号不同。确认连接测试板，勿把模拟读数当作真机数据。
3. 检查序号每秒递增、订阅后 `notify=1`、断开后 `link=ffff` 且 `role=2`，再从客户端重新扫描订阅。最后一次 USB 读取约 5 秒后自动停止共享。重启读取工具可再次测试。运行期间只传模拟数据。

## 备用板同时连接锂安和手机

`bash firmware/ch582/build.sh dual-bench` 单独构建 `build/dual-bench.bin`。仅用于 USB 台架，不能装到 PD300。测试时只接备用板 USB，确保目标锂安空闲。构建前将环境变量 `SOLIS_BENCH_NAME` 设为测试板完整广播名，监视时用 `--suffix` 指定末五位。镜像只匹配指定设备，沿用正式接收端的只读查询。它不接入 I²C，模拟主板 +83 的共享心跳，四个端口都标为无数据。电池读数来自实物。只在可信环境开启共享。

在仓库根目录使用 [monitor_dual.py](monitor_dual.py)。`status` 只读取快照，`bms` 维持锂安连接并关闭共享，`share` 同时维持锂安连接和手机共享。停止轮询后约 3 秒释放连接。测试指令只编进 dual-bench，不包含在发布固件中。

```sh
python3 firmware/ch582/monitor_dual.py bms --seconds 15 &&
python3 firmware/ch582/monitor_dual.py share --seconds 60
```

等 `live=True` 且 `seq` 持续增加后，从手机或电脑扫描 `Bench-XXXX`。订阅前应看到 `role=2`，订阅后 `notify=1`。断开手机后应恢复广播，整个过程中锂安的连接次数 `links` 应保持不变。读数和时间戳可与微信解析器对照。测试只覆盖正常断开及客户端中断，不能代表实际无线超时。
