# Solis 300W

基于狼兵电子 DIY PD 300W 模块的非官方 LVGL 应用。面向 480 × 320 RGB565 屏幕，专注于充电、电池与散热监控。

**[v0.3.0-beta.4+85 · 蓝牙预发布版](https://github.com/Jasonbroker/solis-300w/releases/tag/v0.3.0-beta.4)**　主板通过原厂 BL 升级盘安装 `APP.BIN`，无需 Next BL。已装 Next BL 的设备请勿用这两个文件覆盖原有引导。日常使用请下载 [最新正式版](https://github.com/Jasonbroker/solis-300w/releases/latest)。

**普通使用无需购买 CH582F。** 只用本机屏幕、功率设置或有线 BQ40Z80，刷主板 `APP.BIN` 即可。

**畅玩版按需选购。** 想用手机查看 PD300，或通过蓝牙连接第三方保护板（目前支持锂安 LABMS），才需要买 **1 块 CH582F Super Mini**。两项功能可以同时使用。Beta 4 的手机端仅支持查看，暂不支持远程控制。

**新功能 · 锂安参数设置**　更新主板 +85 和接收端 v8 后，可以在 PD300 直接读取 37 项参数，查看设备信息、回路状态和最近 24 个保护记录槽位。支持 LA-103 / B103-30A 的单项修改，手机查看仍为只读。

![锂安设置模拟界面](docs/bluetooth/lian-menu.png)

**[功能介绍与安装教程](https://jasonbroker.github.io/solis-300w/bluetooth.html)**　[四线接法](https://jasonbroker.github.io/solis-300w/bluetooth.html#wiring) · [仓库图文版](docs/bluetooth.md) · [微信开发预览](wechat/README.md)

PD300 能按编号记住锂安 LABMS，点电量查看电芯。手机查看在「设置 → 高级」独立开启，也支持有线 BQ40Z80 和无保护板场景。手机查看保持只读。新版区分电池和端口功率，提供经典与苹果两套布局、分栏滚动设置和 USB1 功率限额回读。

**已装机实测。** PD300 内置 CH582F Super Mini 后，可以搜索并按编号选择锂安 LABMS 4 串保护板。重启后能自动重连，首页显示电量和总电压，点左上角电量可查看各节电压。放电时，首页和详情页的读数都会更新。

**蓝牙共享实测。** PD300 连接锂安期间，电脑通过蓝牙连续收到电芯和端口数据，断开后可重新订阅。微信小程序目前提供只读开发预览。

**发布文件检查。** 本次发布的 `APP.BIN` 和 `CH582F-PD300-v8.bin` 已通过双端离线回放及小程序数据解码测试。主板固件另已通过应用向量表检查和模拟升级盘写入回读。

分区接收端的 [USB 转发更新](docs/ch582-iap.md) 仅限配套的 Next BL 开发设备。

### 已知限制与历史模拟风险

- 原厂库版和 Beta 在模拟中均按上轮状态判断共享端口是否占用。状态读取失败时，可能推迟或遗漏关断请求，端子状态待台架核实。
- 模拟任务切换时，原厂库版和 Beta 都出现过 DC 输出关闭请求被覆盖的情况。DC IN 和 MPPT 也可能在取消后仍发出使能命令。端子状态待台架核实。
- 模拟中，原厂库版和 Beta 在读取六路温度期间更新采样，都可能漏掉最高温并短暂请求关风扇。下一轮判断恢复，未验证风扇是否实际停转。
- 模拟中，连续 16 个零参考样本可使六路温度读数降为 0°C，风扇任务随即请求关闭。温度读数和开关状态均需实机核实。
- 异常电流或电压可能被计入总数。存档中断时可能读到未写完整的记录，循环数等字段可能异常。
- 启动与取消同轮到期时可能先发使能再关断，通信出错也可能继续下一阶段。屏幕开关只表示请求，不能确认端子状态。

### 界面样式与配色

「设置 → 界面样式」选择经典或苹果风格。「设置 → 配色」只显示当前样式可用的颜色，切换样式时保留各自的选择。旧版配置默认进入经典。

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

每组最多 512 点，录满自动停止。运行期间可切换四组记录，重启后仅恢复最近一次已保存的那组。单体均压由整包电压和串数换算，查看各节实测值请点首页电池卡。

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

模拟器会测试两个模式。打开本地的 `preview.html` 和 `preview/swatches.html` 查看开发版交互示意与配色。正式版测试帧在 `build/host/release/preview/`。

将 arm-none-eabi-gcc 所在目录加到 PATH。在 firmware 目录下按需执行以下命令。

| 命令 | 宏 | 本地输出 | 配色页 |
| --- | --- | --- | --- |
| `python3 build.py` | `SOLIS_DEV_MODE=0` | `SOLIS3.BIN` | 经典八套，苹果风格两套 |
| `python3 build.py --dev` | `SOLIS_DEV_MODE=1` | `SOLIS3-DEV.BIN` | 额外开放校色、白卡和实拍色卡 |
| `python3 build.py --power beta --services` | `SOLIS_SERVICES=1` | `build/beta-services-release/publish/APP.BIN` | 蓝牙 Beta 4 +85（原厂 BL） |
| `python3 build.py --power beta` | `SOLIS_DEV_MODE=0` | `SOLIS3-BETA.BIN` | 经典八套，苹果风格两套 |
| `python3 build.py --power beta --dev` | `SOLIS_DEV_MODE=1` | `SOLIS3-BETA-DEV.BIN` | 额外开放校色、白卡和实拍色卡 |

默认编译 v0.2.2 原厂库版。公开蓝牙版使用 `python3 build.py --power beta --services`。仅加 `--power beta` 仍为旧版 +44。两者均使用随附的混淆静态库，无需访问私有仓库。Beta 仍使用 OpenPt 工程的启动文件、驱动和头文件。可用 `--core-dist <目录>` 指定独立构建的依赖包。构建脚本校验包内文件、公开接口和实际链接的库，校验失败即停止。

**公开主板固件是适配原厂 BL的普通 `APP.BIN`，无需安装 Next BL。** 上述构建的起始地址为 `0x08020000`。`--dev` 只开校色工具，默认关闭，定义见 [solis.h](firmware/src/solis.h)。[Next BL 和 A/B 分区应用](docs/dev-loader.md) 仅用于内部开发测试，通过独立入口构建。构建脚本只生成和校验本地文件，不写设备。构建前请核对[版本和已知限制](docs/engineering.md)。

在 `firmware` 下执行 `bash ch582/build.sh` 生成 `ch582/build/host-phone.bin`，发布时命名为 `CH582F-PD300-v8.bin`。两端都构建后，安装 Unicorn、pyelftools、cryptography 和 Node.js，执行 `python3 loader/test_factory.py` 做离线联调。见[小板构建说明](firmware/ch582/README.md)。

## 文档与许可

[产品与交互](docs/product.md) · [色彩与校色](docs/color.md) · [USB 升级](docs/usb.md)

仓库内应用源码采用 [MIT](LICENSE) 许可，不涵盖 `firmware/deps/power-core/` 中的二进制依赖。该库所用字模见 [OFL](firmware/deps/power-core/OFL.txt)。FreeRTOS 移植文件保留各自的 MIT 版权声明。原厂 SDK、闭源电源库、原厂固件、字库及工具链由使用者另行提供，不包含在本仓库的授权范围内。
