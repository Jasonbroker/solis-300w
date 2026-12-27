# Solis 300W

> **当前源码 v0.3.1-beta.1+105**　[常驻单 BL U02、构建和升级](bootloader/README.md)。开发和发布共用一份 B 区签名包 `slot-B.sdev`，USB 直传和 U 盘均使用该文件。下列 +104 等已发布文件仍保留各自的原布局要求。

基于狼兵电子 DIY PD 300W 模块的非官方 LVGL 应用，适用于 480 × 320 RGB565 屏幕。

[PD300W 产品介绍](https://jasonbroker.github.io/LBDZ-300w/) · **[使用指南](docs/README.md)** · [模块安装与接线](docs/bluetooth.md#wiring) · [微信小程序与升级](wechat/README.md)

**[Solis v0.3.1-beta.1+104 · 测试版](https://github.com/Jasonbroker/solis-300w/releases/tag/v0.3.1-beta.1)**　[下载主板 APP.BIN](https://github.com/Jasonbroker/solis-300w/releases/download/v0.3.1-beta.1/APP.BIN) · [安装步骤](https://jasonbroker.github.io/LBDZ-300w/bluetooth.html#install) · [试用仪表盘](https://jasonbroker.github.io/LBDZ-300w/feature/) · [选版本](https://jasonbroker.github.io/LBDZ-300w/firmware.html#download)

日常使用推荐 [Solis v0.3.0 正式版](https://github.com/Jasonbroker/solis-300w/releases/tag/v0.3.0)。本次主板功能与正式版相同，开发分支 `v0.3.0-beta` 已合入微信 1.4.2 体验版的双列端口与 CH582 分区接收端升级。小程序与主板独立更新。独立版 v14 仍用 USB 刷写。[复现发布版本请选对应标签](https://github.com/Jasonbroker/solis-300w/tags)。

> 主板 `APP.BIN` 仅适用于原厂 BL。已装 Next BL 请勿刷入。已有 CH582F 独立版 v14 或 ESP32-C3 v16 的用户只需更新主板。仪表盘、用电记录和端口诊断无需蓝牙模块。

[![仪表盘首页，点击体验 480 × 320 LVGL 仿真](docs/feature/frames/meter-home.png)](https://jasonbroker.github.io/LBDZ-300w/feature/)

- **看充放电**　左上显示电池功率和预计时间。点「流向」查看输入电力去了哪里，点端口或电池进一步核对流水和整包统计。
- **排查停充**　点首页告警查看受影响的接口、建议和现场快照。点「日志 → 异常」回看最近事件。没有保护证据时只报告功率变化。
- **管理端口**　从端口详情设置输入与输出、恢复双向自动限流、试算功率或检查协商状态。协议编辑只在端口空闲时进行。
- **记录用电**　按接口查看充放电时段、峰值和累计 mAh / Wh。容量学习提供放电区间估算。历史与手动曲线只写兼容的片外 SPI Flash。

[更新说明](docs/releases/v0.3.1-beta.1.md) · [仪表盘与用电记录](docs/dashboard.md) · [SW6306 功能清单](docs/sw6306.md) · [面板设计与测试](docs/panel-review.md) · [离线演示入口](docs/feature/index.html)

**微信端口设置**　使用 Solis 小程序 1.4.0 或兼容版本，配合本版主板，以及 CH582F 独立版 v14 或 ESP32-C3 v16。旧模块可继续监测。绑定后才能控制端口。[绑定与设置教程](https://jasonbroker.github.io/LBDZ-300w/bluetooth.html#control)

- 三路 USB 分别设置输入、输出功率，支持协议自动或手动 IBUS 限流、单路 IBAT 充放电限流、小电流模式。
- USB1、USB2 可切换 PD、PPS、UFCS、SCP-L、SCP-H。USB3 与 DC 共用通道。首次绑定在机身核对配对码，修改时在微信确认，写入后核对回读。

<img src="docs/bluetooth/usb-settings.png" width="280" alt="Solis 1.4.0 参数设置编译模拟">

**有线 BQ40Z80**　点首页电池卡片，再点充放电开关状态卡片进入「保护与记录」，可查看本次连接最近一次捕获的保护原因。本次连接的临时信息在重启、断开或重新探测后清空。本版的「用电记录 → 异常」单独保存已捕获的事件。短时事件可能漏记。[双口停充排查](docs/dual-input.md)

**推荐有线 BQ40Z80 2–6S。** 仅用机身屏幕和有线保护板无需蓝牙模块。要用微信查看或连接开放生态的蓝牙保护板，选一块即可。两款都已装机验证。

| 可选模块 | PD300 的 C / D | 首刷与更新 |
| --- | --- | --- |
| [CH582F Super Mini v14](https://jasonbroker.github.io/LBDZ-300w/bluetooth.html#ch582) | B13 / B12 | 独立版使用 USB |
| [ESP32-C3 4 MB v16](https://jasonbroker.github.io/LBDZ-300w/bluetooth.html#c3) | GPIO7 / GPIO6 | USB 首刷，可用配套小程序蓝牙升级 |

- [蚂蚁 BLE 2–6S](docs/ant-ble.md) 只读支持。两款模块均可在「设置 → 保护板 → 蓝牙连接」切换蚂蚁与锂安，无需按品牌重刷。
- 在机身查看锂安 LABMS 的电芯、回路、均衡状态与保护记录。支持 LA-103 / B103-30A 的 37 项参数读取、逐项设置与核实，核实成功后可记住本板授权。
- 在「设置 → 高级」独立开启手机查看。微信连接后自动校时。手机不修改保护板参数。
- XT30 设为内置电源时可分别累计充入、放出和净值。原厂 BL 版的旧独立计数只保留本次上电。本版的端口流水和电池统计另存到外置 SPI Flash，两种引导布局都支持。

[图文教程](https://jasonbroker.github.io/LBDZ-300w/bluetooth.html) · [四线接法](https://jasonbroker.github.io/LBDZ-300w/bluetooth.html#wiring) · [仓库图文版](docs/bluetooth.md) · [微信开发预览](wechat/README.md) · [C3 构建](firmware/esp32c3/README.md)

![PD300 日光配色仿真，蚂蚁 6S 电池详情](docs/bluetooth/ant-6s.png)

v0.3.1-beta.1+104 已通过模拟回放，尚未实机验证。蚂蚁 6S 数据已通过离线回放，实物兼容性待验证。C3 v16 已核对整片镜像和小程序内置签名包。分区接收端的 [USB 转发更新](docs/ch582-iap.md) 仅限配套的 Next BL 开发设备。

### 已知限制与历史模拟风险

- 原厂库版和 Power Core 版在模拟中均按上轮状态判断共享端口是否占用。状态读取失败时，可能推迟或遗漏关断请求，端子状态待台架核实。
- 模拟任务切换时，原厂库版和 Power Core 版都出现过 DC 输出关闭请求被覆盖的情况。DC IN 和 MPPT 也可能在取消后仍发出使能命令。端子状态待台架核实。
- 模拟中，原厂库版和 Power Core 版在读取六路温度期间更新采样，都可能漏掉最高温并短暂请求关风扇。下一轮判断恢复，未验证风扇是否实际停转。
- 模拟中，连续 16 个零参考样本可使六路温度读数降为 0°C，风扇任务随即请求关闭。温度读数和开关状态均需实机核实。
- 异常电流或电压可能被计入总数。存档中断时可能读到未写完整的记录，循环数等字段可能异常。
- 启动与取消同轮到期时可能先发使能再关断，通信出错也可能继续下一阶段。屏幕开关只表示请求，不能确认端子状态。

### 界面样式与配色

全新配置默认使用仪表盘，升级已有配置时保留原样式。在「设置 → 界面样式」可选仪表盘、经典或苹果风格。切换后可选择该样式的颜色。下方图片保留经典和苹果风格的示例。

设置页左右两栏可分别上下滑动。左栏每屏五项，右栏编辑时「取消」「保存」固定在底部。[通用设置](docs/images/apple-settings.png) · [滑到下方](docs/images/apple-scrolled.png)

| 经典 · 日光 | 苹果风格 · 浅色 | 苹果风格 · 深色 |
| --- | --- | --- |
| ![经典首页](docs/images/classic-home.png) | ![浅色首页](docs/images/apple-light.png) | ![深色首页](docs/images/apple-dark.png) |

以上为 Next BL 服务版 +78 的 480 × 320 LVGL 仿真，使用同一组模拟数据。[样式选择页](docs/images/ui-styles.png) · [页面布局与共用组件](firmware/src/ui/README.md)

- 左上角的电量图形内显示百分比。右侧用大字显示电池功率，下方显示剩余容量（mAh）。服务版在图形和功率下方并排显示电压、电流。电池功率取电池侧电压与电流的乘积，方向由 IN / OUT 标识。上图电池充电功率约 13.4 W，右上角的 100 W 和 83 W 分别为端口输入与输出合计。
- 底部从左到右对应 USB1、USB2、USB3 和 XT30。空闲时显示接口名和 IDLE。工作时以 24 号字显示通道功率，保留电压、电流、方向和协议。点通道看详情。[经典空闲画面](docs/images/classic-idle.png) · [苹果风格空闲画面](docs/images/apple-idle.png)
- 风扇区按 Q1、Q2、Q3 显示各路 MOS 较高温度和 IC 温度。点风扇区查看每路 MOS A、MOS B 和主控 MCU 的温度。
- 经典提供四套日间配色、四套夜间配色。日光的柔白预设经过实机调色。苹果风格提供专属浅色和深色。
- [v0.1.0](https://github.com/Jasonbroker/solis-300w/tree/v0.1.0) 记录了实机验收的首页。后续版本的编译、模拟与实机状态见[工程记录](docs/engineering.md)。

## 充放电记录

点首页右上角的功率卡，设置 1 至 10 分钟的采样间隔，点「开始」。返回首页后仍会记录。第一段间隔结束后出现第一个点，点「明细」可以滚动查看每次采样。下图为正式版 LVGL 模拟数据。

![日光配色的单体均压曲线](docs/recording.png)
![深灰配色的采样明细](docs/samples.png)

每组最多 512 点，录满自动停止。旧版 v0.2.2 重启后仅恢复最近一次已保存的那组。本版 在受支持的片外 SPI 存储上分开保存四组，未保存时请看记录页状态。单体均压由整包电压和串数换算，查看各节实测值请点首页电池卡。

## 构建

已在 macOS、Python 3.12、Clang、Arm GNU Toolchain 14.2.Rel1 上测试。需要匹配的原厂 OpenPt 工程和思源宋体简体中文版可变字体。SDK 目录下应有 LBDZ_APP_300W、libraries 和 middlewares。示例路径可改成自己的绝对路径。

```sh
python3 -m venv .venv
source .venv/bin/activate
python3 -m pip install Pillow pyelftools
export SOLIS_SDK="$HOME/Downloads/LBDZ_300W_APP_OpenPt"
export SOLIS_FONT="$HOME/Library/Fonts/SourceHanSerifSC-VF.ttf"
cd firmware
python3 sim.py
python3 convert.py
python3 gallery.py
python3 swatches.py
```

以上命令检查经典界面。要复现发布版的 238 个仪表盘与设置画面，安装 Node.js 后在 `firmware` 运行 `python3 sim.py --public-panel` 和 `python3 ../docs/feature/capture.py`。打开本地的 `preview.html` 和 `preview/swatches.html` 查看开发版交互示意与配色。经典界面测试帧在 `build/host/release/preview/`。

将 arm-none-eabi-gcc 所在目录加到 PATH。以下命令在 `firmware` 目录执行。使用签名功能还需安装 `cryptography`，使用 USB 直传还需 `pyusb` 和系统 libusb。

| 命令 | 用途 | 输出 |
| --- | --- | --- |
| `python3 build.py` | 编译当前服务版，默认 B | `build/loader/B/app.bin`，无签名，仅供验证 |
| `python3 build.py --key "$KEY" --out "$OUT"` | 统一开发与发布，`--dev` 和 `--release` 等价 | `$OUT/slot-B.sdev`、公钥及 SHA-256 清单 |
| `python3 build.py --slot A` | 离线检查稳定区布局 | `build/loader/A/app.bin` |
| `python3 ../bootloader/build.py --serial "$SERIAL" --public-key "$PUB" --out "$BL_OUT"` | 单独构建 U02 | `$BL_OUT/Next-BL-U02-08001000.bin` |
| `python3 build.py --legacy-factory --services` | 明确为未迁移的原厂 BL 设备构建兼容包 | `build/beta-services-release/publish/APP.BIN` |

默认 B 区签名头在 `0x08200000`，向量表在 `0x08200400`。A 区保留稳定回退。不要向 U02 设备发送旧布局 `APP.BIN` 或把 BL 文件用作应用。设置只显示「重启进入 BL」。[单 BL 说明](bootloader/README.md)包含一条命令自动刷 B、KEY0 驻留和离线回归测试。构建命令不连接硬件。

复现历史公开版 **v0.3.1-beta.1+104** 请在对应的 `v0.3.1-beta.1` 标签运行当时的 `python3 build.py --power beta --services`。当前源码的旧版原厂库和校色功能用 `--legacy-factory` 和 `--legacy-factory --dev` 显式选择。构建依赖 OpenPt SDK，`--core-dist` 可指向独立校验的 Power Core 包。参见[版本和已知限制](docs/engineering.md)。

在 `firmware` 下执行 `bash ch582/build.sh` 生成 `ch582/build/host-phone.bin`，发布时命名为 `CH582F-PD300-v14.bin`。两端都构建后，安装 Unicorn、pyelftools、cryptography 和 Node.js，执行 `python3 loader/test_factory.py` 做离线联调。见[小板构建说明](firmware/ch582/README.md)。

## 文档与许可

[产品与交互](docs/product.md) · [色彩与校色](docs/color.md) · [USB 升级](docs/usb.md)

仓库内应用源码采用 [MIT](LICENSE) 许可，不涵盖 `firmware/deps/power-core/` 中的二进制依赖。该库所用字模见 [OFL](firmware/deps/power-core/OFL.txt)。FreeRTOS 移植文件保留各自的 MIT 版权声明。原厂 SDK、闭源电源库、原厂固件、字库及工具链由使用者另行提供，不包含在本仓库的授权范围内。
