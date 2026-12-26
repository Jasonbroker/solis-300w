# 蓝牙 Beta 7 · 原厂 BL 安装指南

<a id="features"></a>

## 功能介绍

- **有线 BQ40Z80 上次保护记录**　点首页电量卡片，再点充放电开关状态所在的卡片，进入「保护与记录」。当前保护优先显示，解除后可查看本次连接最近一次读到的保护原因。重启、断开保护板或重新探测后清空。短时事件可能漏记，记录不会修改保护参数。
- **手机查看**　[微信小程序](https://jasonbroker.github.io/LBDZ-300w/firmware.html#wechat)实时显示电池、各路功率、电压和电流。连接后自动校时，充放电记录可看到开始日期。手机不能改充放电和保护板参数。
- **开放生态**　支持[蚂蚁 BLE 2–6S](#ant) 只读连接，保留锂安 LABMS。两款模块均可按品牌和编号选板，换品牌无需重刷。使用有线 BQ40Z80 时，手机查看仍可独立开启。
- **锂安设置**　LA-103 / B103-30A 支持在机身读取 37 项参数、逐项修改并回读，还能看设备信息和最近 24 个保护记录槽位。
- **XT30 容量积分**　选为内置电源后可开启，分别累计充入、放出和净值。原厂 BL 版只记录本次上电，重启清零。

![有线 BQ 上次保护记录，模拟界面](bluetooth/bq-last-trip.png)

*上图为模拟器示例。OCC1 表示曾读到一级充电过流。遇到多口停充，请先[核对电池与支路限流](https://github.com/Jasonbroker/solis-300w/blob/v0.3.0-beta.7/docs/dual-input.md)。*

**充电器输入 100 W，电池实际充进多少？** 看下面这组仿真读数。右上角显示端口输入 100 W、输出 83 W，左上角显示电池正在充入 13.4 W。电池侧功率按电池电压和电流计算，输入与输出的差值还包含整机功耗和转换损耗。

<div class="styles">
  <figure><a href="bluetooth/classic-home.png"><img src="bluetooth/classic-home.png" alt="经典首页仿真，电池充入 13.4 W，端口输入 100 W、输出 83 W" width="480" height="320"></a><figcaption>经典 · 日光</figcaption></figure>
  <figure><a href="bluetooth/apple-light.png"><img src="bluetooth/apple-light.png" alt="苹果风格浅色首页仿真，显示相同的电池和端口数据" width="480" height="320"></a><figcaption>苹果风格 · 浅色</figcaption></figure>
</div>

*上图为 +78 经典与苹果风格的 480 × 320 LVGL 仿真。*

- **一块小板，两个连接。** PD300 可以连蚂蚁或锂安 LABMS，手机同时连 PD300。继续用有线 BQ40Z80 时也能开手机查看。没有保护板时，仍可查看端口功率和 DC、MPPT 状态。
- **多块电池，按编号认。** 选中保护板并收到有效数据后，PD300 会记住这块板。下次进入蓝牙模式自动重连。点首页左上角电量，看整包电压、电流、容量、每节电压和最大压差。锂安另有独立设置页。
- **两套布局，各自配色。** 「设置 → 界面样式」可选经典或苹果风格。底部四个通道按实物排列，空闲时显示接口名，工作时突出功率、方向和协议。MOS 和 IC 温度集中在风扇区。设置左右两栏能分别滑动。
- **功率设置有回读。** 改进 USB1 输入限额保存时的校验，覆盖空载设为 45 W 的场景。没有蓝牙小板也能使用新界面和功率设置。

> **适用范围**　v0.3.0-beta.7+95 仅适用于使用原厂 BL 的 PD300。已装 Next BL 的机器请勿刷本页 APP.BIN，会覆盖分区引导。其他版本主板请勿使用。

两种模块均有装机验证记录。+95 已通过模拟回放，尚未实机验证，蚂蚁数据已通过离线回放，尚待实板验证。未覆盖满载、温控保护及 DC、MPPT 异常工况。请勿用于无人值守充放电。[下载正式版](https://github.com/Jasonbroker/solis-300w/releases/latest)

## 安装教程

<a id="parts"></a>

### 1. 蓝牙模块怎么选？

**优先推荐狼兵电子 BQ40Z80 2–6S 有线保护板。** 只用机身屏幕和有线保护板，无需买蓝牙模块。想用手机查看或接入蓝牙保护板，选下面任意一块即可。

| 选购 | CH582F Super Mini | ESP32-C3 Super Mini |
| --- | --- | --- |
| 核对型号 | CH582F，带 BOOT 和 RST | 4 MB Flash，原生 USB，引出 GPIO6、GPIO7 和 5V |
| 首次安装 | [WCHISPTool](#ch582) | [esptool](#c3) |
| 后续更新 | 小板 USB，给插头留空间 | [微信蓝牙升级](#ota)，适合内置 |
| 共同功能 | 双连接、校时 | 双连接、校时 |

另备 **4 根细绝缘线、USB-C 数据线、绝缘固定材料**。两款模块的 I²C 地址相同，不可并接。用 USB 单独刷小板时断开它与 PD300 的全部连线。

<a id="install"></a>

### 2. 先更新 PD300 主板

**从 Beta 6 升级，已使用 CH582F v13 或 ESP32-C3 v15 时只需更新主板。** 更早的模块请在升级主板后更新到对应版本。已装 Solis C3 v10 或更新版本的用户可直接用 [Solis 1.3.0 体验版升级](#ota)，保留机内接线。只用有线保护板且不需要手机查看，更新主板即可。

在 [Beta 7 发布页](https://github.com/Jasonbroker/solis-300w/releases/tag/v0.3.0-beta.7) 下载 [APP.BIN](https://github.com/Jasonbroker/solis-300w/releases/download/v0.3.0-beta.7/APP.BIN)，用 [SHA256SUMS](https://github.com/Jasonbroker/solis-300w/releases/download/v0.3.0-beta.7/SHA256SUMS) 核对文件。所有小板文件都不能复制到主板升级盘。

1. 确认主板使用原厂 BL，记录原设置。保持供电稳定，端口空载，关闭 DC 和 MPPT，用数据线把 **USB3** 接到电脑。
2. 已有对应菜单的 Solis 用户，在「设置 → 开发者选项 → 重启进入原厂 BL」确认。使用原厂固件时按原厂升级说明进入升级盘模式。电脑出现 **LBDZ 300W** 且根目录有 **Ready.TXT** 后再继续。若看到 Next BL 或 A/B 分区选择，请停止。
3. 在 Windows 上把 **APP.BIN** 单独复制到升级盘根目录一次，保留原文件名。macOS 请按 [PD300 原生工具说明](https://github.com/Jasonbroker/solis-300w/blob/v0.3.0-beta.7/tools/pd300/README.md) 先预检，避免用 Finder 拖放。保持供电，等待设备完成接收并重启，核对「关于」显示 **v0.3.0-beta.7+95**。遇到 Failed.TXT、写入错误或超时，停止操作，保留屏幕提示。


**只用主板到此完成。加装蓝牙请按型号二选一。**

<a id="ch582"></a>

### 方案 A · CH582F 首刷

下载 [CH582F-PD300-v13.bin](https://github.com/Jasonbroker/solis-300w/releases/download/v0.3.0-beta.7/CH582F-PD300-v13.bin)。这是独立 USB 版，已装分区引导的小板请勿混刷。

1. 小板先不接 PD300。按住 **BOOT**，只用小板 USB-C 接电脑，约一秒后松开。下方正面照片中，靠近 A10 的是 BOOT。
2. 打开 [沁恒 WCHISPTool](https://www.wch.cn/downloads/WCHISPTool_Setup_exe.html)，选 CH582F 和 USB 下载，确认识别到目标板。选择 **CH582F-PD300-v13.bin** 作为程序文件，从地址 `0x00000000` 下载并校验。写入会覆盖小板原程序，已装分区引导的小板请勿混刷。
3. 校验通过后拔掉小板 USB，断开 PD300 电池和外部供电。本版小板后续仍用自己的 USB 更新，安装时给插头留出空间。


<a href="bluetooth/super-mini-back.jpg"><img src="bluetooth/super-mini-back.jpg" alt="CH582F Super Mini 背面实拍，三个型号共用 PCB" width="270"></a>

背面印有 CH571F、CH573F、CH582F 三个型号，购买时核对芯片为 **CH582F**。刷好后直接跳到[四线接法](#wiring)。

<a id="c3"></a>

### 方案 B · ESP32-C3 首刷

下载 [ESP32-C3-PD300-v15-factory.bin](https://github.com/Jasonbroker/solis-300w/releases/download/v0.3.0-beta.7/ESP32-C3-PD300-v15-factory.bin)。这是 **4 MB 整片镜像**，会覆盖原程序和配置。仅用于未启用安全启动和 Flash 加密的匹配开发板。原板有数据请先备份。

**① 进入下载模式**　只接 C3 自己的 USB。按住 BOOT，点按一次 RST / EN，再松开 BOOT。没有复位键时，按住 BOOT 插入 USB 后松开。

**② 识别芯片**　在下载目录打开终端。以下以 Windows 的 `COM5` 为例，换成设备管理器实际显示的串口。macOS 用 `python3` 和实际的 `/dev/cu.usbmodem…` 端口。先运行前两行。

```
python -m pip install esptool==4.8.1
python -m esptool --chip esp32c3 --port COM5 flash_id
```

**③ 写入并校验**　确认芯片为 ESP32-C3 且 Flash 为 4 MB。再次进入下载模式，复核串口，执行下面一条命令。若型号不符或工具报保护错误，停止操作。

```
python -m esptool --chip esp32c3 --port COM5 write_flash 0x0 ESP32-C3-PD300-v15-factory.bin
```

看到 `Hash of data verified` 后拔掉小板 USB，再按下表接线。若串口未出现，先换数据线，关闭占用串口的软件，参照[乐鑫下载模式说明](https://docs.espressif.com/projects/esptool/en/release-v4/esp32c3/advanced-topics/boot-mode-selection.html)和[烧录命令](https://docs.espressif.com/projects/esptool/en/release-v4/esp32c3/esptool/basic-commands.html)排查。

<a id="wiring"></a>

### 3. 接四根线

**从风扇接口取 5 V，其余三根接 PD300 的 C/D/G。** 只看自己模块对应的那一列。

| PD300 | CH582F | ESP32-C3 |
| --- | --- | --- |
| C · 时钟 | B13 | GPIO7 |
| D · 数据 | B12 | GPIO6 |
| G · 地 | G | GND |
| 风扇 +5 V | 5V | 5V 输入 |

**断电再接线。** 先核对风扇停转时仍有稳定的 5 V、总线上拉为 3.3 V。小板必须有明确支持 5 V 的输入端，不能接 3V3、GPIO 或风扇调速线。机内供电时拔掉小板 USB。

**ESP32-C3**　部分板子把 GPIO7、GPIO6 标成 IO7、IO6 或 7、6。按引脚标识确认位置，不要照搬下图 CH582F 的焊点。天线端尽量避开金属遮挡。固定绝缘后先试连，再合盖。

<a href="bluetooth/super-mini-front.jpg"><img src="bluetooth/super-mini-front.jpg" alt="CH582F 正面实拍，天线在左，USB-C 在右，上排 B12、B13 相邻，右下角是 G 和 5V" width="620"></a>

**CH582F 正面实拍**　按照片方向摆放，天线朝左，USB-C 朝右。上排从左往右先是 B12，再是 B13。右下角最外侧是 5V，左边紧挨着 G。

<a id="pair"></a>

### 4. 在 PD300 上选择蓝牙保护板

1. 先让手机上的原厂 App 或小程序断开目标保护板。
2. 打开 **设置 → 保护板 → 蓝牙连接**，等附近设备出现。按品牌和编号点选，切换时只需重新选择，例如 `LABMS-46343G38065` 对应「锂安 38065」。
3. 点选后等待读数，返回首页，点**左上角电量**查看每节电压。核对串数和总压。保护板设置页只负责连接和设置。
4. 使用有线 BQ40Z80 时，在同一页改选「有线连接」。已记住的蓝牙保护板会保留。

![PD300 日光配色仿真，锂安、蚂蚁和 BQ40Z80 同屏选板](bluetooth/multi-scan.png)

<a id="ant"></a>

### 蚂蚁 BLE · 只读

支持 2–6 串、使用 FFE0 / FFE1 和 `7E A1` 状态帧的蚂蚁蓝牙保护板。设备名以 ANT、AntBMS 或蚂蚁等受支持的前缀开头时列为候选，收到有效状态帧后才记住。五位编号由蓝牙地址生成，和板上序列号可能不同。

点首页左上角电量，查看单节电压、压差、健康度（SOH）、充放电回路、均衡模式和温度。均衡「自动」只代表工作模式，不能据此判断此刻有均衡电流。未知值显示横线。蚂蚁暂不支持改参数或切换回路。

![蚂蚁 6S 电池详情，Beta 6 日光配色仿真](bluetooth/ant-6s.png)

以上为 480 × 320 仿真，数值来自模拟帧。[兼容协议与验证范围](https://github.com/Jasonbroker/solis-300w/blob/v0.3.0-beta.7/docs/ant-ble.md)

<a id="lian"></a>

### 在机身修改锂安参数

1. 进入「设置 → 保护板 → 蓝牙连接」，核对设备尾号，点「锂安设置」。先选快速设置、电压、温度、电流、均衡或系统参数。页面每次打开都会向保护板请求数据。
2. 建议断开充电器和负载。点带箭头的一项，按屏幕单位输入新值，点「下一步」。核对原值、新值和设备尾号，首次在机身输入该保护板的四位密码，点「确认写入」。不知道密码时请联系供应商，读取无需密码。
3. 核实成功后会记住本板授权，可点「忘记密码」清除。只有重新读取一致才显示「已保存并核实」。若显示未核实，请先重新读取。容量涉及满充和物理容量两项，中断时需分别检查两项。不要连续重试。

![参数确认，模拟界面](bluetooth/lian-confirm.png)

只在 LA-103 / B103-30A 上开放编辑。电池类型可识别磷酸铁锂、三元锂、钛酸锂和钠离子。仅可匹配主板已有的三元锂 4.2 V 或磷酸铁锂配置，串数须与主板和实测电芯数量相符。更改类型可能重置保护参数，请逐项重新核对。主板充电配置不会跟着改。

保护阈值只允许在限定方向和范围内调整。没有电芯和保护板厂家数据时请勿修改。回路仅查看，未开放强启、禁用温控、关机等控制。手机不提供写入口。仅在可信环境操作，蓝牙设备名和 CRC 无法证明设备身份。

图为 +85 的 480 × 320 模拟界面，数值仅演示操作。实物保护板验证读取。写入和回读通过隔离模拟板验证，未在真实电池上修改参数。

<a id="phone"></a>

### 5. 用手机看 PD300（可选）

1. 在 PD300 打开 **设置 → 高级 → 手机查看**。可在左栏上滑找到「高级」，再在右栏上滑找到「手机查看」。点「开启」并确认。看到「停止共享」表示已开启。
2. 使用 Solis 1.3.0 体验版，或按[微信小程序说明](https://github.com/Jasonbroker/solis-300w/blob/v0.3.0-beta.7/wechat/README.md)打开开发预览，点「搜索设备」，允许蓝牙访问，选择 **Solis-xxxx**。核对小板尾号，手机无需直连保护板。收到数据后会自动同步手机时间。
3. 共享不限时，重启后保留。一次可接入一部手机，附近其他蓝牙设备也可能读取数据。只在可信环境开启，用完可点「停止共享」。

![PD300 仿真界面，手机查看已开启](bluetooth/phone.png)

<a id="ota"></a>

### 6. ESP32-C3 后续蓝牙升级

1. 适用于已安装 Solis C3 v10 及以上版本的小板。打开「手机查看」后 **3 分钟内** 发起升级。若已超时，停止共享，等 5 秒再开启。平时查看不限时。
2. 在配套小程序底部第二个标签「设备 → 蓝牙固件」核对版本。1.3.0 内置 v15，若当前为 v14，页面会显示 v14 → v15。仅在内置包较新时点「升级蓝牙固件」。保持供电，手机靠近，微信留在前台。
3. 完成后等约 15 秒，重新连接原设备，核对版本和自检状态。若传输中断，重新连接并从头传输。未通过启动确认的固件会回退。

小程序使用随版本内置的签名包，不自动从 GitHub 下载。发布页的 [Solis-C3-v15.sota](https://github.com/Jasonbroker/solis-300w/releases/download/v0.3.0-beta.7/Solis-C3-v15.sota) 供配套升级工具使用，不能用作 USB 首刷，也无需在微信手动导入。[查看设备页截图](https://jasonbroker.github.io/LBDZ-300w/firmware.html#device)

<a id="help"></a>

### 遇到问题

| 屏幕现象 | 先查这里 |
| --- | --- |
| 等待蓝牙模块 | 检查供电和共地，[对照接线](#wiring)核对 C、D 是否接反 |
| 正在搜索，列表为空 | 确认保护板有蓝牙、已唤醒，并断开其他手机与保护板的连接 |
| 找不到蚂蚁或没有读数 | 核对主板 +95 和模块版本、广播名称及协议。仅有 FFE0 或已改成自定义名称的设备可能无法识别 |
| 已看到电芯，手机搜不到 | 检查「高级 → 手机查看」、小程序蓝牙权限和小板固件版本 |
| 想更新已装机的小板 | [CH582F 用小板 USB](#ch582)，[C3 用微信升级](#ota) |
