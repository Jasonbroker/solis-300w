---
layout: bluetooth
title: 蓝牙 Beta 3 · 原厂 BL 安装指南
---

## 功能介绍
{: #features}

**充电器输入 100 W，电池实际充进多少？** 看下面这组仿真读数。右上角显示端口输入 100 W、输出 83 W，左上角显示电池正在充入 13.4 W。电池侧功率按电池电压和电流计算，输入与输出的差值还包含整机功耗和转换损耗。

<div class="styles">
  <figure><a href="bluetooth/classic-home.png"><img src="bluetooth/classic-home.png" alt="经典首页仿真，电池充入 13.4 W，端口输入 100 W、输出 83 W" width="480" height="320"></a><figcaption>经典 · 日光</figcaption></figure>
  <figure><a href="bluetooth/apple-light.png"><img src="bluetooth/apple-light.png" alt="苹果风格浅色首页仿真，显示相同的电池和端口数据" width="480" height="320"></a><figcaption>苹果风格 · 浅色</figcaption></figure>
</div>

*上图为 +78 经典与苹果风格的 480 × 320 LVGL 仿真。*

- **一块小板，两个连接。** PD300 可以连锂安 LABMS，手机同时连 PD300。继续用有线 BQ40Z80 时也能开手机查看。没有保护板时，仍可查看端口功率和 DC、MPPT 状态。
- **多块电池，按编号认。** 选中锂安并收到有效数据后，PD300 会记住这块板。下次进入蓝牙模式自动重连。点首页左上角电量，看整包电压、电流、容量、每节电压和最大压差。锂安目前只读。
- **两套布局，各自配色。** 「设置 → 界面样式」可选经典或苹果风格。底部四个通道按实物排列，空闲时显示接口名，工作时突出功率、方向和协议。MOS 和 IC 温度集中在风扇区。设置左右两栏能分别滑动。
- **功率设置有回读。** 改进 USB1 输入限额保存时的校验，覆盖空载设为 45 W 的场景。没有蓝牙小板也能使用新界面和功率设置。

> **适用范围**　v0.3.0-beta.3+78 要求 PD300 使用原厂 BL，应用起始地址为 `0x08020000`，无需安装 Next BL。已装 Next BL 的机器请勿刷本页 APP.BIN，会覆盖分区引导。其他版本主板请勿使用。

**已装机实测。** PD300 内置 CH582F Super Mini 后，可以搜索并按编号选择锂安 LABMS 4 串保护板。重启后能自动重连，首页显示电量和总电压，点左上角电量可查看各节电压。放电时，首页和详情页的读数都会更新。

**蓝牙共享实测。** PD300 连接锂安期间，电脑通过蓝牙连续收到电芯和端口数据，断开后可重新订阅。微信小程序目前提供只读开发预览。

**发布文件检查。** 本次发布的 `APP.BIN` 和 `CH582F-PD300-v5.bin` 已通过双端离线回放及小程序数据解码测试。主板固件另已通过应用向量表检查和模拟升级盘写入回读。

> 以上验证不涵盖满载、温控保护及 DC、MPPT 异常工况。请勿用于无人值守充放电。日常使用可选 [Solis 正式版](https://github.com/Jasonbroker/solis-300w/releases/latest)。

## 安装教程

### 1. 需要买 CH582F 吗？
{: #parts}

**普通使用无需购买 CH582F。** 只用本机屏幕、功率设置或有线 BQ40Z80，刷主板 `APP.BIN` 即可。

**畅玩版按需选购。** 想用手机查看 PD300，或通过蓝牙连接第三方保护板（目前支持锂安 LABMS），才需要买 **1 块 CH582F Super Mini**。两项功能可以同时使用。Beta 3 的手机端仅支持查看，暂不支持远程控制。

| 畅玩版蓝牙扩展用料 | 数量 | 选购要点 |
| --- | --- | --- |
| CH582F Super Mini 蓝牙开发板 | 1 块 | 搜「CH582F Super Mini Type-C」，选下图带 BOOT 和 RST 键的小板 |
| 细绝缘导线 | 4 根 | 一根取电，三根接 C/D/G，可配与主板匹配的三芯插头 |
| USB-C 数据线 | 1 根 | 首次刷小板用，需支持数据传输 |
| 绝缘材料 | 少量 | 固定小板，隔开焊点与外壳 |

只想用手机查看 PD300，无需另买蓝牙保护板。已有带蓝牙的锂安保护板，只在 PD300 里装小板即可。

<a href="bluetooth/super-mini-back.jpg"><img src="bluetooth/super-mini-back.jpg" alt="实物背面，USB-C 口朝上，下方印有 Super Mini 和三个可选型号" width="270"></a>

**实物背面**　同一块 PCB 印了 CH571F、CH573F、CH582F 三种型号。下单核对芯片选项，选 **CH582F**。机内空间有限，注意选 Super Mini 小尺寸版。

### 2. 下载并分别刷写
{: #install}

在 [Beta 3 发布页](https://github.com/Jasonbroker/solis-300w/releases/tag/v0.3.0-beta.3) 下载所需文件，用 [SHA256SUMS](https://github.com/Jasonbroker/solis-300w/releases/download/v0.3.0-beta.3/SHA256SUMS) 核对文件。不装蓝牙扩展时，只下载 `APP.BIN`，完成主板更新即可。

| 下载文件 | 写入位置 |
| --- | --- |
| [APP.BIN](https://github.com/Jasonbroker/solis-300w/releases/download/v0.3.0-beta.3/APP.BIN) | PD300 的原厂 BL 升级盘 |
| [CH582F-PD300-v5.bin](https://github.com/Jasonbroker/solis-300w/releases/download/v0.3.0-beta.3/CH582F-PD300-v5.bin) | 仅畅玩版蓝牙扩展需要，用小板自己的 USB-C 口 |

**先更新 PD300 主板**

1. 确认主板使用原厂 BL，记录原设置。保持供电稳定，端口空载，关闭 DC 和 MPPT，用数据线把 **USB3** 接到电脑。
2. 已有对应菜单的 Solis 用户，在「设置 → 开发者选项 → 重启进入原厂 BL」确认。使用原厂固件时按原厂升级说明进入升级盘模式。电脑出现 **LBDZ 300W** 且根目录有 **Ready.TXT** 后再继续。若看到 Next BL 或 A/B 分区选择，请停止。
3. 在 Windows 上把 **APP.BIN** 单独复制到升级盘根目录一次，保留原文件名。macOS 请按 [PD300 原生工具说明](https://github.com/Jasonbroker/solis-300w/blob/v0.3.0-beta.3/tools/pd300/README.md) 先预检，避免用 Finder 拖放。保持供电，等待设备完成接收并重启，核对「关于」显示 **v0.3.0-beta.3+78**。遇到 Failed.TXT、写入错误或超时，停止操作，保留屏幕提示。

**选装蓝牙扩展时，再刷 CH582F 小板**

1. 小板先不接 PD300。按住 **BOOT**，只用小板 USB-C 接电脑，约一秒后松开。下方正面照片中，靠近 A10 的是 BOOT。
2. 打开 [沁恒 WCHISPTool](https://www.wch.cn/downloads/WCHISPTool_Setup_exe.html)，选 CH582F 和 USB 下载，确认识别到目标板。选择 **CH582F-PD300-v5.bin** 作为程序文件，从地址 `0x00000000` 下载并校验。写入会覆盖小板原程序，已装分区引导的小板请勿混刷。
3. 校验通过后拔掉小板 USB，断开 PD300 电池和外部供电。本版小板后续仍用自己的 USB 更新，安装时给插头留出空间。

### 3. 接四根线
{: #wiring}

**从风扇接口取 5 V，其余三根接 PD300 的 C/D/G。**

<a href="bluetooth/super-mini-front.jpg"><img src="bluetooth/super-mini-front.jpg" alt="实物正面，天线在左，USB-C 在右，上排 B12、B13 相邻，右下角是 G 和 5V" width="620"></a>

**实物正面**　按照片方向摆放，天线朝左，USB-C 朝右。上排从左往右先是 B12，再是 B13。右下角最外侧是 5V，左边紧挨着 G。

| PD300 取线位置 | 小板丝印 | 用途 |
| --- | --- | --- |
| 风扇接口的 +5 V | **5V** | 供电 |
| C | **B13** | 时钟 SCL |
| D | **B12** | 数据 SDA |
| G | **G** | 共地 |

先核对本机风扇接口的正极，确认风扇停转时也有稳定的 5 V，再断电接线。不要接到小板 3V3，也不要用风扇调速线代替 G。装机供电时拔掉小板 USB。绝缘固定好小板，先试连，再合盖。

### 4. 在 PD300 上连接锂安
{: #pair}

1. 先让手机上的锂安小程序断开保护板。
2. 打开 **设置 → 保护板 → 蓝牙连接**，等附近设备出现。多块同品牌设备按编号区分，例如 `LABMS-46343G38065` 对应「锂安 38065」。
3. 点选后等待读数，返回首页，点**左上角电量**查看每节电压。核对串数和总压。保护板设置页只负责连接和设置。
4. 使用有线 BQ40Z80 时，在同一页改选「有线连接」。已记住的蓝牙保护板会保留。

![PD300 仿真界面，按编号选择锂安保护板](bluetooth/scan.png)

### 5. 用手机看 PD300（可选）
{: #phone}

1. 在 PD300 打开 **设置 → 高级 → 手机查看**。可在左栏上滑找到「高级」，再在右栏上滑找到「手机查看」。点「开启」并确认。看到「停止共享」表示已开启。
2. 按[微信小程序说明](https://github.com/Jasonbroker/solis-300w/blob/v0.3.0-beta.3/wechat/README.md)打开开发预览，点「搜索设备」，允许蓝牙访问，选择 **Solis-xxxx**。末四位来自小板芯片编号，手机无需再连接 LABMS。
3. 共享不限时，重启后保留。一次可接入一部手机，附近其他蓝牙设备也可能读取数据。只在可信环境开启，用完可点「停止共享」。

![PD300 仿真界面，手机查看已开启](bluetooth/phone.png)

### 遇到问题
{: #help}

| 屏幕现象 | 先查这里 |
| --- | --- |
| 等待蓝牙模块 | 检查小板供电和 G，再核对 C 接 B13、D 接 B12 |
| 正在搜索，列表为空 | 确认保护板有蓝牙、已唤醒，并断开其他手机与保护板的连接 |
| 已看到电芯，手机搜不到 | 检查「高级 → 手机查看」、小程序蓝牙权限和小板固件版本 |
| 想更新已装机的小板 | 本版通过小板自己的 USB 更新。断电并断开机内接线后，重复第 2 步的小板操作 |
