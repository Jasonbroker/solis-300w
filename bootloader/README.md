# PD300 单 BL · U02

这里维护内部测试板的常驻引导程序。公开正式版 [v0.3.0+103](https://github.com/Jasonbroker/solis-300w/releases/tag/v0.3.0) 沿用原有引导和应用布局。Solis +105 起，**开发和发布共用一份 `slot-B.sdev`**。USB 直传和 U 盘使用相同字节。B 区包头从 `0x08200000` 开始，程序向量表从 `0x08200400` 开始。A 区继续保留已验收的回退应用。

适用于已完成 U02 迁移、具有匹配的首扇区、有效的设备授权、签名公钥、A 区和启动记录的 PD300。只在一台测试板上完成过迁移。原厂 BL、旧第二级、空白芯片及其他首扇区版本不能据此通刷。旧发布页的 `APP.BIN` 仅用于原布局。

## 日常更新应用

在仓库根目录操作。沿用 [OpenPt 工具链](../README.md) 和 Arm GNU 14.2.Rel1。安装 Python 依赖 `Pillow pyelftools cryptography pyusb` 和系统 libusb。将私钥放在仓库外，仅允许本人读取。`KEY` 指向 Ed25519 PEM，`PUB` 指向此前独立保存的 32 字节公钥，`CURRENT` 指向设备当前的签名包，`SERIAL` 是主板序列号。`OUT` 为新建的版本目录。

```sh
python3 -B firmware/build.py --key "$KEY" --out "$OUT"
python3 -B bootloader/update.py "$OUT" --serial "$SERIAL" --public-key "$PUB" --current "$CURRENT" --send
```

- 第一个命令只编译签名。默认、`--dev`、`--release` 均使用相同的服务、功率库、签名头和链接地址。每个版本构建一次，归档 `SHA256SUMS`、`slot-B.sdev` 和 `signer.pub`。没有私钥时可仅执行 `python3 -B firmware/build.py` 作离线编译，不能将裸 `app.bin` 复制到盘上。公用镜像拒绝注入单机配置 `SOLIS_LIAN_BINDING`。
- 第二个命令在应用中要求开启「USB 调试」并接好 USB3。把 `--send` 改成 `--check` 可单独只读预检。`--send` 内部先预检，再核对同一设备和运行镜像，仅传一次。工具核对签名、摘要、版本、序列号、公钥、U02 状态、选区和首帧回执。出现 Busy、身份变化或错误时停止，不重试、不进入其他升级通道。更新后保留本次签名包作为下次的 `CURRENT`。
- 已进入 KEY0 菜单时，同一命令可以自动选择「开发直传」。实体键锁定期间即使升级成功也会留在菜单。选「启动应用」后，重新长按 KEY0 约 1.5 秒，松开才会启动。
- U 盘路径在「设置 → 开发者选项 → 重启进入 BL」确认后约 6 秒自动开启。仅放一份 B 区签名包到 `SOLIS U02`，安全弹出后才解析、验签和更新。连接 Mac 的专用测试板沿用其原生磁盘工具。直传工具不会接管已挂载的盘。
- A/B 切换只写启动记录。普通更新固定写 B。A 的独立构建选项为 `--slot A`，不能把 B 包改名充当 A。U02 不提供写 A 或更新自身的日常 USB 指令。试运行确认和稳定版本验收是两件事。

![480 × 320 应用设置仿真](../docs/images/bl-settings-105.png)

## 维护引导程序

构建引导程序只需要验签公钥和这块板的序列号。后者仅写入 SCSI 设备识别页，不能替代设备授权。无需运行任何迁移脚本，不依赖原厂镜像、历史 BL、已签名 APP 或私钥。SDK 由 `SOLIS_SDK` 指定，字体为 `SOLIS_FONT`（思源宋体 SC 可变字体）和 `SOLIS_BL2_LATIN`（Arimo 可变字体）。沿用仓库校验过的 Power Core 与 Monocypher 4.0.3。输出目录必须是新目录。

```sh
python3 -B bootloader/build.py --serial "$SERIAL" --public-key "$PUB" --out build/bl-u02
python3 -B bootloader/build.py --serial "$SERIAL" --public-key "$PUB" --out build/bl-check \
  --compare build/bl-u02/Next-BL-U02-08001000.bin
```

输出 `Next-BL-U02-08001000.bin`，126,976 字节，从 `0x08001000` 开始，**不含受保护的首 4 KiB**。不能写到 Flash 起点，也不能作为应用包。已验收版本用同一序列号、公钥和字体复现时 SHA-256 为 `aa9825160bb52ab395d43475aa008669c1201fb0bbcea9d5f926294cb4217893`。改变公钥或字模会改变镜像。构建不接触硬件。初装、首扇区变更及救砖均不在此工具的操作范围内。

| 地址范围，右端不含 | 内容 |
|---|---|
| `0x08000000–0x08001000` | 受保护的原始向量和复位调用。该首扇区的 SHA-256 为 `f0b1481272ea0319aa96f5e9e4077b14e35d478ab1263ab690850259984239b9` |
| `0x08001000–0x08002000` | 同一个 ELF 的[固定入口](src/entry.S)，含 5 个异常停机点。`0x08001C34` 直达 `Reset_Handler` |
| `0x08002000–0x08010000` | [复位](src/reset.inc)、[供电保持和自检](src/reset.c)、[应用选择](src/boot.c)、[USB](src/usb.c) |
| `0x08010000–0x08012000` | 两段 SHA-256 摘要，后一个扇区留空 |
| `0x08012000–0x08020000` | 字库、只读常量和初始化数据 |
| `0x08020000–0x08040000` | 已清空的旧第二级，不参与启动 |
| `0x08040000–0x081DC000` | A，1 KiB 签名头后为 `0x08040400` |
| `0x08200000–0x0839C000` | B，1 KiB 签名头后为 `0x08200400` |

片外前 4 MiB 作为逻辑 FAT12 盘，前 176 KiB 在 RAM，其余按 4 KiB 擦写和 256 字节分页读回。参见[暂存](src/volume.c)、[USB 大容量存储](src/bot.c)、[FAT12](src/disk_source.c)和[文件检查](src/package.c)。片内 A/B 地址由 [loader.h](../firmware/loader/loader.h) 定义，[链接与打包](../firmware/loader/layout.py)共用。日志、验签接收、显示交接和传输协议复用 [firmware/loader](../firmware/loader)。旧 USB 标识与应用头仅为协议兼容保留。U02 的源码不包含旧选择器和迁移程序。

## 救援与验证

按住机身 KEY0 再确认「普通重启」，到恢复菜单后松开。短按循环选择升级盘、开发直传和启动应用，长按后松开确认。触摸和主机命令不能解除按键驻留。按键只能在 BL 正常工作的前提下救援应用。没有进行硬断电破坏试验或 J-Link 恢复试验。

在装好 Clang、Unicorn 2.1.4 和前述依赖的开发机上运行 `python3 -B bootloader/test.py`。测试使用临时密钥和独立构建目录，覆盖编译与签名一致性、旧地址不可访问时的跳转、A/B 回退、按键、触摸、USB 选区、FAT12、签名损坏、PH2 风扇和服务启动。Mac 另用系统的 `fsck_msdos` 检查模拟盘。`python3 -B firmware/sim.py --next B` 可运行界面仿真。

+105 起应用接手后自行配置 PH2。风扇在 SOC 初始化后试转 3 秒，再由温控接管。停留在 BL 菜单不会触发应用自检。旧应用不包含这项修复。`python3 -B firmware/loader/startup.py --serial "$SERIAL"` 可只读查询自检前、开启、关闭前和关闭后的 PH2 模式及电平。两线风扇没有转速反馈。
