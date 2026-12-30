# PD300W 超级充电器 · TokenParty AI 硬件

**[产品主页](https://tokenpartyhub.github.io/solis-300w/?lang=zh) · [English overview](https://tokenpartyhub.github.io/solis-300w/?lang=en) · [点按仪表盘](https://tokenpartyhub.github.io/solis-300w/feature/) · [AI 桌充原型](https://jasonbroker.github.io/tokenhubnow/?lang=zh#pd300w-desk) · [需求池](https://github.com/tokenpartyhub/solis-300w/issues/2)**

**PD300W Super Charger** brings the LBDZ hardware guides, Solis firmware and interactive demos together under TokenParty. [Try the power flow screen](https://tokenpartyhub.github.io/solis-300w/feature/?view=use-live-en) to compare USB and battery readings. The [AI desk prototype](https://jasonbroker.github.io/tokenhubnow/?lang=en#pd300w-desk) uses simulated data. It runs separately from the released firmware.

一边给充电器补电，一边接着笔记本和手机。屏幕显示输入 100 W，电池到底充进了多少？

在[流向演示](https://tokenpartyhub.github.io/solis-300w/feature/?view=use-live)里，C2 输入 100 W，C1 和 C3 分别输出 65 W 和 18 W，电池端读到的充电功率是 13.4 W。Solis 把端口与电池的读数分开，点进每一路就能查记录。这里的数字来自 LVGL 仿真。

[<img src="docs/photos/pd300-studio.webp" alt="橙白 PD300W 在工作台上，正面可以看到触屏和三个 USB 端口" width="640">](https://tokenpartyhub.github.io/solis-300w/)

- **硬件**由狼兵电子（LBDZ）提供。PD300W 快充模块有三路 USB、XT30 和 DC 输入输出。[购买与联系](https://tokenpartyhub.github.io/solis-300w/#module) · [BQ40Z80 有线保护板](https://tokenpartyhub.github.io/solis-300w/#bq40z80) · [外壳打印](https://tokenpartyhub.github.io/solis-300w/#case)
- **Solis** 是 TokenParty 为这块模块开发的非官方开源触屏固件。480 × 320 RGB565 界面展示电量、端口流向、散热和停充记录。[固件与下载](https://tokenpartyhub.github.io/solis-300w/firmware.html) · [安装与接线](https://tokenpartyhub.github.io/solis-300w/bluetooth.html)
- **AI 桌充**还在试验交互。能否把「刚才怎么充慢了」还原成一组有时间、有端口的线索？网页用预设数据演示，不连接设备。当前选配的 ESP32-C3 用于蓝牙通信，已发布固件未接入联网 AI 分析。[参与讨论](https://github.com/tokenpartyhub/solis-300w/issues/4)

### 这些数从哪儿来？

```mermaid
flowchart LR
    A["PD300W 端口读数"] --> C["Solis · 分开记录功率与方向"]
    B["电池端读数 / 可选保护板"] --> C
    C --> D["LVGL 触屏 · 实时流向"]
    C --> E["端口记录与停充现场"]
    E --> F["回看每次用电"]
```

[组件图与消息时序](https://jasonbroker.github.io/tokenhubnow/?lang=zh#solis-architecture) · [Trace the readings in English](https://jasonbroker.github.io/tokenhubnow/?lang=en#solis-trace-flow) · [桌充模式说明](https://tokenpartyhub.github.io/solis-300w/firmware.html#pack)

### 找源码与版本

本仓库合并了 LBDZ-300w 产品站和 Solis 固件的提交历史。`main` 维护[产品站和使用手册](docs/)、经典工程与模拟器。当前开发在 [v0.3.0-beta 分支](https://github.com/tokenpartyhub/solis-300w/tree/v0.3.0-beta)，复现发布版请使用对应标签。

## [Solis v0.3.0+103 正式版 · 仪表盘、停充排查与用电记录](https://github.com/tokenpartyhub/solis-300w/releases/tag/v0.3.0)

[![点击体验仪表盘，480 × 320 LVGL 模拟画面](docs/feature/frames/meter-home.png)](https://tokenpartyhub.github.io/solis-300w/feature/)

- 点[流向](https://tokenpartyhub.github.io/solis-300w/feature/?view=use-live)，看三路 USB、XT30 与电池谁在供电。点[停充提示](https://tokenpartyhub.github.io/solis-300w/feature/?view=meter-trip)，核对保护原因、现场读数和建议。
- [用电记录](https://tokenpartyhub.github.io/solis-300w/feature/?view=use-flows)按端口记起止时间、方向、峰值和能量。整包单独累计充入与放出，符合条件时可估算参考容量。历史与手动曲线使用兼容的片外 SPI Flash。
- 从端口页设功率和限流、恢复自动、试算或检查快充协议。USB3 和 DC、MPPT 共用第三路。选装 CH582F 独立版 v14 或 ESP32-C3 v16 后，还可以使用微信和蓝牙保护板。

**公开 APP.BIN 仅适用于原厂 BL，已安装 Next BL 的主板请勿刷入。** 正式版沿用 Beta 9 +103 的主板功能，已使用该版无需重复升级。两版均做了离线回归，本次未做上板及满载验证。请查看[已知限制](https://github.com/tokenpartyhub/solis-300w/blob/v0.3.0/README.md#已知限制与历史模拟风险)。

[下载与选型](https://tokenpartyhub.github.io/solis-300w/firmware.html#download) · [功能指南](https://tokenpartyhub.github.io/solis-300w/firmware.html#features) · [点按演示](https://tokenpartyhub.github.io/solis-300w/feature/) · [安装与接线](https://tokenpartyhub.github.io/solis-300w/bluetooth.html#install) · [正式版源码](https://github.com/tokenpartyhub/solis-300w/tree/v0.3.0)

**[测试版 v0.3.1-beta.1+104](https://github.com/tokenpartyhub/solis-300w/releases/tag/v0.3.1-beta.1)**　主板功能与正式版一致。开发分支已合入微信 1.4.2 体验版双列监测和 CH582 分区升级。小程序和模块独立更新。[测试版源码](https://github.com/tokenpartyhub/solis-300w/tree/v0.3.1-beta.1)

### 微信小程序与蓝牙模块

[小程序截图](https://tokenpartyhub.github.io/solis-300w/firmware.html#wechat) · [绑定与设置 USB](https://tokenpartyhub.github.io/solis-300w/bluetooth.html#control) · [按模块选择升级方式](https://tokenpartyhub.github.io/solis-300w/bluetooth.html#ota)

Solis 小程序 1.4.2 体验版将端口状态排成两列，并支持匹配的 CH582 分区接收端升级。CH582F 独立版 v14 仍使用小板 USB。查看[小程序说明与源码](https://github.com/tokenpartyhub/solis-300w/tree/v0.3.0-beta/wechat)。

[开发分支](https://github.com/tokenpartyhub/solis-300w/tree/v0.3.0-beta)持续更新，[版本标签](https://github.com/tokenpartyhub/solis-300w/tags)对应各次发布。[购买指南](https://tokenpartyhub.github.io/solis-300w/#module)与[打印说明](https://tokenpartyhub.github.io/solis-300w/#case)随产品页一同更新。

## 经典界面与旧版 v0.2.2

[旧版操作手册](https://tokenpartyhub.github.io/solis-300w/manual.html) · [历史图文指南](docs/product.md)。下文保留经典界面的演示与构建记录。

[![点图进入 LVGL 在线演示，日光柔白首页](docs/home.png)](https://tokenpartyhub.github.io/solis-300w/manual.html)

> 配色已针对模块的 RGB565 屏幕调校，电脑预览可能有色差，请以实机为准。

点上图进入在线演示。可以操作端口、拖动设置、切换主题和试录曲线。演示在浏览器内运行，使用模拟数据，录制时钟加速 60 倍。

- 电量球、整包电压、健康度和充放电估计。BQ 在线时显示电芯电压与压差。
- 三路 USB 和 XT30 依照面板位置排列。XT30 下方标注主控 MCU 温度。点击端口、功率或温度区域查看详情。
- 设置采用左右分栏。左侧切换分类，右侧滚动配置，点「主题」更换配色。
- 四套日间主题，四套夜间主题。日光的柔白预设经过实机调色。
- [v0.1.0](https://github.com/tokenpartyhub/solis-300w/tree/v0.1.0) 记录了实机验收的首页。后续版本的编译、模拟与实机状态见[工程记录](docs/engineering.md)。

## 充放电记录

点首页右上角的功率卡，设置 1 至 10 分钟的采样间隔，点「开始」。返回首页后仍会记录。第一段间隔结束后出现第一个点，点「明细」可以滚动查看每次采样。

[体验经典记录页](https://tokenpartyhub.github.io/solis-300w/manual.html?view=log)。横轴显示从开始记录算起的时长。拖动曲线可查看当时的单体均压和累计电量，点明细中的行可跳回对应位置。下图为模拟器截图。在线演示和 v0.2.1 使用时长，修复功率跳变的 [旧版 v0.2.2](https://github.com/tokenpartyhub/solis-300w/releases/tag/v0.2.2) 沿用 v0.2.0 的采样序号。

![日光主题的单体均压曲线](docs/recording.png)
![深灰主题的采样明细](docs/samples.png)

每组最多 512 点，录满自动停止。运行期间可切换四组记录，重启后仅恢复最近一次已保存的那组。单体均压由整包电压和串数换算，查看各节实测值请点首页电池卡。

## 复现发布版

主分支保留经典工程和历史手册。编译当前正式版或 Beta 时，请检出 [`v0.3.0`](https://github.com/tokenpartyhub/solis-300w/tree/v0.3.0) 或 [`v0.3.1-beta.1`](https://github.com/tokenpartyhub/solis-300w/tree/v0.3.1-beta.1)，按对应 README 配好工具链，在 `firmware` 运行 `python3 build.py --power beta --services`。两个版本都选择 Power Core，产物位于 `build/beta-services-release/publish/APP.BIN`。

## 经典工程构建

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

模拟器会测试两个模式。打开本地的 `preview.html` 和 `preview/swatches.html` 查看开发版交互示意与主题。经典版测试帧在 `build/host/release/preview/`。

将 arm-none-eabi-gcc 所在目录加到 PATH。在 firmware 目录下按需执行以下命令。

| 命令 | 宏 | 本地输出 | 主题页 |
| --- | --- | --- | --- |
| `python3 build.py` | `SOLIS_DEV_MODE=0` | `SOLIS3.BIN` | 八套主题 |
| `python3 build.py --dev` | `SOLIS_DEV_MODE=1` | `SOLIS3-DEV.BIN` | 额外开放校色、白卡和实拍色卡 |

默认关闭开发模式，开关定义见 [solis.h](firmware/src/solis.h)。仅支持验证过的原厂 BL 应用布局，起始地址 `0x08020000`。脚本只生成和校验本地文件，不写设备。构建前请核对[版本和已知限制](docs/engineering.md)。

### 在线演示的本地构建

在完成上面的 SDK 和字体配置后，将 Zig 0.13.0 和 Node.js 加到 PATH，在 `firmware` 下执行以下命令。

```sh
python3 web/build.py
node web/test.mjs build/web/solis.wasm
cp build/web/solis.wasm ../docs/solis.wasm
```

GitHub Pages 从本仓库 `main` 分支的 [docs](docs/) 发布。[产品页](docs/index.html)、[固件指南](docs/firmware.html)、[仪表盘演示](docs/feature/)、[安装说明](docs/bluetooth.md)和[经典手册](docs/manual.html)共用这一份文档。手册直接运行 LVGL 界面，浏览器模拟层位于 [firmware/web](firmware/web)，使用内存代替硬件和持久存储，不链接原厂电源库。模拟屏幕滚出视口或切换到其他标签页时，演示暂停。LVGL 的许可见 [lvgl-license.txt](docs/lvgl-license.txt)。

## 文档与许可

[产品与交互图解](docs/product.md) · [色彩与校色](docs/color.md) · [USB 升级](docs/usb.md)

仓库内应用源码采用 [MIT](LICENSE) 许可。FreeRTOS 移植文件保留各自的 MIT 版权声明。原厂 SDK、闭源电源库、原厂固件、字库及工具链由使用者另行提供，不包含在本仓库的授权范围内。
