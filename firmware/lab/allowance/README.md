# PD300 App · 单次定量补电

[需求 #6](https://github.com/tokenpartyhub/solis-300w/issues/6) · 离线实验，真机未测

**到量只提醒，端口仍可能供电。需要结束充电时请手动断开。** 选择一个 USB 口，记录本次从这个口送出的 mAh 和 Wh。没有手机上报的电池百分比，无法判断是否充到了 80%。手机本身的耗电和充电转换损耗也会影响电池实际增量。如果手机支持充电上限，可在手机里设置 80%。

## 打开和体验

用浏览器直接打开构建生成的 `firmware/build/allowance/index.html`。这一份文件就能运行，不需要服务器、网络、设备或配对。首次打开默认未开始计量。

1. 点击模拟屏幕选择 USB1、USB2 或 USB3，选 300 mAh、500 mAh 或自定义。自定义支持 1–9999 mAh 和 1–99999 mWh，输入后确认。可使用数字键、退格、回车和 Esc。
2. 点「开始计量」。用右侧或下方的模拟条件改变电压、电流、倍速，观察已输出和剩余量。暂停只冻结回放时间。点「快进到量」可逐帧快进，也可在未开始时直接跑完所选目标。
3. 计量中可点「取消计量」或「模拟中断」。试试拔线、反向输入、采样超时、电流降至零、无效读数。USB3 还可模拟切换到 DC 或 MPPT。中断后读数冻结，重新设置后才能开始下一次。
4. 点「重启模拟」清空本次任务。页面不保存任务，刷新或重新打开后也不会恢复。语言和配色可在计量中切换。
5. 在「一键对照」点任意一组，可以直接回放 USB1、1 A 恒流输出。正在计量或编辑时，先结束计量或返回，避免覆盖当前任务。

| 目标 | 电压 | 模拟用时 | 端口输出能量 |
| --- | --- | --- | --- |
| 300 mAh | 5 V | 18 分钟 | 1.500 Wh |
| 500 mAh | 5 V | 30 分钟 | 2.500 Wh |
| 500 mAh | 9 V | 30 分钟 | 4.500 Wh |

变压也能复现。以 1 A 输出 300 mAh，前 9 分钟用 5 V，再切到 9 V。边界处相邻两帧跨 200 ms，按实际功率做梯形积分，最终为 2.099888… Wh，屏幕向下显示 2.099 Wh。可用下方浏览器测试的模拟时钟精确复现。

## 构建单文件

在仓库根目录操作。使用 Python 3.12、Pillow 13.0.0、Zig 0.13.0 和 [LVGL v8.3.10](https://github.com/lvgl/lvgl/tree/06e229cc7679c01119ca5d905a1f9dad96f475f0)。预先在虚拟环境中装好依赖，将 `LVGL` 设为含 `lvgl.h` 的本地源码目录。下例使用自带许可证文件的 Zig Python 包。

```sh
python3 -m pip install Pillow==13.0.0 ziglang==0.13.0
ZIG=$(python3 -c 'import ziglang, pathlib; print(pathlib.Path(ziglang.__file__).parent / "zig")')
python3 firmware/lab/allowance/build.py --zig "$ZIG" --lvgl "$LVGL"
```

[构建脚本](build.py)用[仓库字体生成器](../../fonts/panel.py)生成所需字形，编译 LVGL、[显示与采样适配](host.c)、[端口计量](../../service/port_allowance.c)和[原有能量服务](../../service/energy_log.c)。[机身触控页](../../src/ui/meter/allowance.inc)由两种模拟环境共用。网页通过 LVGL 按键事件操作，通过 RGB565 帧缓冲显示，JavaScript 只负责回放调度、显示与控制。所有源数据是模拟样本。页面内附字体、运行库与项目许可证。构建产物由 Git 忽略。

独立预览直接进入定量页，不含上级流水页。另有完整模拟器的可选入口。具备原厂 OpenPt 工程并按[主工程说明](../../../README.md#构建)配置后，可运行 `python3 firmware/sim.py --public-panel --port-allowance`。在「端口流水」点「定量补电」，或从无缺样、无关联告警的实时 USB 输出详情进入。未启用 `SOLIS_PORT_ALLOWANCE` 时不接入任务和页面。本实验没有修改机身发布构建或微信端。

## 计量边界

- 端口采样沿用 [energy_capture.inc](../../service/energy_capture.inc) 的 mV、mA 和方向。只积分所选 USB 口的有效输出。首个新样本建立基线，旧样本和同时间戳的重复帧不改变基线。其他通道不延长计量时限。
- 使用相邻电流及两端瞬时功率做梯形积分，保留小数余量。按未换算成显示数值的累计量判定到量，保留越过目标的完整采样区间。到量后本次读数冻结，原有流水仍可继续。
- 与现有采集判定一致，输出样本接受 1000–60000 mV 和 10–40000 mA。这是数据有效性检查。模拟负载只提供 5、9、12 V 和 0.5、1、2 A。
- 超过 2000 ms 没有新的本口样本时中断，包括启动后仍未收到首帧。明确无效、拔线、反向、未确认输出或共享通道改变时直接中断。空载或零电流无法证明物理断电。若两台设备在相邻样本之间无可观测断线地换接，现有数据无法识别设备身份。
- 任务只存于内存，不写设置或存档。[现有端口说明](../../../docs/sw6306.md)记录了空闲时的协议配置和重新协商，未提供本场景下单口独立停供、确认与恢复的实测证据。此功能没有写寄存器、修改限流、调整保护或发出停供命令。

## 离线回归

需带 ASan 和 UBSan 的 Clang、Node.js 以及可选的 Playwright 和对应浏览器。先构建单文件，再运行以下命令。

```sh
bash firmware/lab/allowance/test.sh
bash firmware/storage/test.sh
node firmware/lab/allowance/test_panel.cjs
BROWSER=chromium node firmware/lab/allowance/test_browser.cjs
BROWSER=webkit node firmware/lab/allowance/test_browser.cjs
```

浏览器测试可用 `PLAYWRIGHT_PATH` 指向已有的 Playwright 包，用 `BROWSER_PATH` 指向本地浏览器可执行文件。两个 Node 测试均支持把生成的 HTML 路径作为最后一个参数。

- [原生测试](test.sh)覆盖预设与自定义上下限、不等间隔、变压、跨阈值、分数余量、时钟回绕、掉线、重启、并发端口和普通流水。原有能量服务分别在开关关闭和开启时回归。
- [内嵌模块测试](test_panel.cjs)直接读取交付 HTML，检查零导入、三种语言、两套配色、标签宽度、按键范围和七种中断场景。
- [浏览器测试](test_browser.cjs)直接打开本地文件，检查无外部请求、桌面和触屏操作、320–1360 像素的八种宽度、快进、暂停变压、取消和重启。本轮在 Chrome 159 和 WebKit 26.5 通过。Firefox Nightly 在本机启动超时，未进入页面。
- 完整原厂 SDK 模拟器、实机触控、采样误差、设备换接、后台提醒，以及可靠单口停供和恢复均未验证。本次没有刷机、固件发布或硬件控制。
