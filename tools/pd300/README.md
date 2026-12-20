# PD300 原生刷机（macOS，实验版）

使用系统 Python 3、diskutil、IORegistry 和现有的 libusb 控制传输。无需挂载点复制、Docker 或虚拟机。仅适配已知的 V7 Solis 应用、LBDZ Storage 和 2047 × 2048 字节 FAT12 升级分区。

在本目录执行命令。依赖 Apple Command Line Tools 和 Apple Silicon Homebrew libusb（`brew install libusb`）。入口首次运行时自动构建 USB 工具，也可手动执行 `sh prepare.sh`。用 `build/usb_iap --status` 查看已连接的 Solis 序列号和就绪状态。运行 `/usr/bin/python3 test_flash.py` 只操作临时文件和模拟设备。

先核对指定版本的 BIN 和发布时保存的 SHA-256，确保已在「设置 → 开发者选项」开启 USB 调试（旧版在「高级」开启 USB IAP 并保存），屏幕亮起停留首页，无负载且供电稳定。用普通账户运行以下命令，替换三个参数。保留 --check 只检查固件与 USB 身份，移除后才会请求管理员权限并等待设备。

```sh
./pd300 /path/to/APP.BIN --serial SERIAL12HEX --sha256 SHA256HEX --check
```

普通模式 2E3C:5760 经 Solis 握手确认 Ready 后只请求一次重启。若已是 2E3C:5720 则直接检查升级盘。仅操作同序列号的唯一匹配设备。正常卸载分区，管理员打开块设备后降权，核对块大小、容量、FAT、Ready.TXT 和连续空闲簇。先建立空 APP.BIN，再写数据、FAT 链，最后提交目录项并同步。已在一块 V7 模块上刷入普通 Beta v0.3.0-beta.2+36，应用回连 Ready，用户核对屏幕版本正确。该型号的空白升级盘标记 FAT16，但按簇数解析为 FAT12。仅在引导参数、主表、全零副表、Ready 文件和卷标均符合实测特征时允许这种副本差异。其他硬件或 Bootloader 版本未验证。

保持连接直到模块完成。超时、Failed.TXT、SPI Flash Write 或 I/O 错误时停止，记录终端和屏幕状态，不自动重试。主机写完、屏幕提示接收、应用回连及版本确认分别记录。USB 不报告版本，需看屏幕。无常驻监听，退出后再次插拔不会触发。

## 开发版初装

普通升级命令不变。`--initial-bl2` 只用于另行核准的 V7 初装组合包，需先带 `--check` 预检。单独的 BL2、A/B 应用和 `.sdev` 都不能用作初装包。初装后的开发升级走 [BL2 独立工具](../../docs/dev-loader.md)，不使用本工具的磁盘写入路径。首个组合包实机重启黑屏，暂停使用。独立只读诊断包使用 --probe-bl2，必须从原厂升级界面安装。它不启动充电应用。详见 [P01 诊断记录](../../docs/dev-loader.md)。

独立 P02 使用 `--loader-bl2`，仅从已进入原厂升级界面的设备安装。此时仅写入引导程序。看到日出时长按唤醒键一秒进入刷机模式。首次安装 A 的 USB 工具、限制及分阶段预检见 [P02 独立引导](../../docs/dev-loader.md#p02-独立引导与首次安装-a)。P01、P02、组合包和普通应用的参数不能混用。
