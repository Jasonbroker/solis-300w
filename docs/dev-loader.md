# V7 开发升级 BL2

**普通用户无需安装 BL2。** 同一份应用源码可以构建相同版本的普通固件和分区固件。原厂 BL 的 V7 板使用普通 `APP.BIN`，已装 BL2 的开发板使用目标区对应的 `.sdev`。两个流程的文件不能互换或直接改名。

P02 已在一块空载 V7 上完成修正版 +38 的 A → B → A 升级和按键进出验证。早期 +38 组合包及会重复配置时钟的旧分区应用曾出现黑屏，停止使用。BL2 仍处于实验阶段。

## 两种路径

| 构建 | 从设置或 USB 请求升级 | 电脑端 |
| --- | --- | --- |
| 普通版，包括校色构建 `--dev` | 原逻辑擦除片内 `0x0839E000` 所在扇区后复位，原厂 BL 留在升级界面 | [PD300 原生工具](../tools/pd300/README.md) |
| 开发版 `SOLIS_DEV_SLOT=0/1` | 只在外置 SPI Flash 写升级请求并回读，复位后由原厂 BL 按正常启动路径进入 BL2 | [send.py](../firmware/loader/send.py) 使用 USB 厂商控制传输，不挂载盘、不打开块设备、不调用 sudo |

普通模式保留原厂 BL、原有配置和升级工具。开发模式下两处入口都调用 [firmware_upgrade_trigger](../firmware/src/bg_selector.c)，不编译旧标记擦除分支。禁止写入时继续运行应用，不回退到原厂标记。旧工具的 `--enter` 也会拒绝开发版。USB 临时亮屏和只读状态查询仍可使用。

在 `firmware` 下运行 `python3 build.py --power beta` 得到普通 Beta 的 `SOLIS3-BETA.BIN`，对外发布时命名为 `APP.BIN`。它从 `0x08020000` 启动并自行配置时钟。开发版在该位置安装 BL2，应用另有 1 KiB 签名头，按 A、B 不同地址链接，并继承 BL2 时钟。原厂升级通道写入普通应用会覆盖该位置的 BL2。

## 存储范围

按 [AT32F435/437 参考手册第 5 章](https://www.arterychip.com/file/download/2058#page=96) 和 OpenPt V7 的链接布局划分。下表右端地址不包含在区域内。擦除步长按 SDK 的设备 ID 字段读取，未知型号停止写入。

| 范围 | 用途 |
| --- | --- |
| `0x08000000 – 0x08020000` | 原厂 BL，保留 |
| `0x08020000 – 0x08040000` | BL2，占用原应用入口，最多 128 KiB |
| `0x08040000 – 0x081DC000` | A 区，向量表在 `0x08040400` |
| `0x08200000 – 0x0839C000` | B 区，向量表在 `0x08200400` |
| `0x0839C000` 起 | 配置、SOC、IAP 标记、记录和授权等原有区域，BL2 更新器不得写入 |

片外 Flash 的前 4 MiB 按 SDK 的 `api/spi_flash.h` 和 `src/msc_diskio.h` 留给原厂升级，后部原本是应用虚拟盘。开发版仅支持识别通过的 8 或 16 MiB W25Q 系列。首次使用前分段检查整个虚拟盘是否全为擦除态。若已有 FAT、文件或无法识别的记录，拒绝初始化，不格式化。通过后才在末尾两个 4 KiB 扇区轮换写入状态，记录包含序号、已确认区、阶段、CRC 和最后写入的提交字。后续系统不能再把这两个扇区当成普通盘空间。

## 传输和恢复

1. 原厂 BL 始终跳到原应用位置。BL2 保留硬件授权校验，启动前核对镜像目标、长度、向量表和 Ed25519 签名。使用 [Monocypher 的 Ed25519 验签接口](https://monocypher.org/manual/ed25519)，签名覆盖区号对应地址、长度、格式和固件正文。CRC 只用于检查状态记录。
2. 开发应用的 USB IAP 入口沿用空载、亮屏、首页、短时令牌和 3 秒取消窗口。只连接可信电脑，关闭 DC 和 MPPT。原厂升级命令 `0x52` 在开发版无效，开发请求使用 `0x54`。应用和 BL2 的 bcdDevice 分别为 `0301` 和 `0302`。
3. 常规 A/B 更新时，BL2 把 `REQUEST` 改为 `TRANSFER` 后才接收。主机校验设备序列号、目标区和公钥。每帧 1024 字节，帧序号必须连续。BL2 只擦写备用区，逐帧回读，整包验签通过才写 `PENDING`。中断后下次启动保留之前的版本，应用发起的请求 30 秒未收到数据则退出，不自动重传。
4. 试启动前先持久化 `TRIAL` 和上一版区号，再启用看门狗并跳转。应用在运行至少 5 秒、GUI 和 I²C2 心跳正常、授权通过后写 `STABLE` 清除升级请求。试启动阶段复位时优先恢复上一版。若 GUI 仍在运行但 15 秒内未确认，主动复位。主机核对同序列号、启动区及运行镜像的签名前 32 字节。
5. 外置状态不可读时只尝试已验签的 A 区。若 A 区也无效则停机，不能保证通过软件恢复。首次写入尚无有效旧记录时断电可能导致开发升级被禁用。签名不提供版本防回退，也不验证主机身份。

## 升级屏幕

P02 启动即点亮 480 × 320 屏幕，正常启动显示日出图标和应用区号，收包时显示 USB 和刷机进度。原厂安装组合包的进度仍由原厂 BL 显示。BL2 复用 Power Core 的 LCD 同步 DMA 接口，只刷新变化的区域。连接提示基于 USB 配置、挂起、断开和恢复事件。进度按目标区已经写入并回读的有效字节数计算，最后一帧不计填充，速率为从首帧起的平均值。百分比达到 100 后仍要完成整包校验和状态写入。校验通过仅代表可以试启动。

传输开始后连续 2 秒无新帧时显示传输暂停，30 秒超时后结束本次传输。出错可区分包、镜像、写入、验签和状态存储。P02 独立初装出错时停留错误页，需排查后再操作。

## 离线复现

在 `firmware` 目录，沿用普通 Beta 的 SDK、工具链和字体依赖。升级界面使用 Pillow、原有思源宋体和 Arimo 可变字重字体（可通过 SOLIS_BL2_LATIN 指定本地路径）。运行 python3 loader/preview.py 可用同一套 C 代码渲染 12 种模拟状态。增加 Python 的 `cryptography`、测试所用的 clang。首次构建获取 [Monocypher 4.0.3](https://monocypher.org/download/monocypher-4.0.3.tar.gz) 并校验固定 SHA-256，只在忽略的 build 目录解包。

```sh
python3 loader/build_loader.py
python3 loader/test_loader.py
(cd build/loader && shasum -a 256 -c SHA256SUMS)
(cd ../tools/pd300 && /usr/bin/python3 test_flash.py)
```

默认使用一次性签名密钥，私钥不落盘。产物在 `build/loader/`，包括 `boot.bin`、`slot-A.sdev`、`slot-B.sdev` 和 `signer.pub`。这些用于离线验证，不能直接当作 V7 的 APP.BIN。正式开发设备需要独立保管的 Ed25519 密钥，`--key` 读取仓库外的 PEM 文件。只有显式指定 `--initial` 和持久密钥才会生成 BL2 加 A 区的初装组合包，初装仍需原厂升级一次，仍可能需要管理员授权。初装工具还需显式指定 `--initial-bl2`。

已安装并验收的开发设备使用 PyUSB 和 libusb 1.0。用 `tools/pd300/build/usb_iap --status` 核对序列号和当前区。以下是当前在 A 区时的只读预检，使用同一签名密钥构建的 B 区固件。确认升级时将 `--check` 替换成 `--send`，异常时停止。

```sh
python3 loader/send.py build/loader/slot-B.sdev --check \
  --serial "$SERIAL" --sha256 "$SHA256" --public-key build/loader/signer.pub
```

## P01 独立启动诊断

2026-12-20 在一块 V7 上，原厂 BL 写入 BL2 + A 组合包后重启黑屏。硬件 RESET 能回原厂升级。随后单独装入 63,032 字节的 P01，同一设备从原厂入口启动并回报授权通过、EF4017（8 MiB）、启动记录空白、A 区验签通过。该 A 区来自先前的组合包。空白日志不能证明整个虚拟盘空闲，也不能证明 A 应用可运行。尚未确认黑屏根因。

P01 停在只读诊断页，不执行应用、不开启充电任务、不接受固件传输。退出依赖硬件进入原厂 BL。只在空载实验板上使用。P01 需要上次签名所用的公钥文件，不能用新生成的临时公钥判断旧 A 区。先保存原始组合包、应用和公钥。编译时检查链接结果，不允许包含升级写入和跳转函数。

```sh
python3 loader/build_loader.py --probe /path/to/previous/signer.pub
(cd build/loader/probe && shasum -a 256 -c SHA256SUMS)
../tools/pd300/pd300 build/loader/probe/probe-v7.bin --probe-bl2 --serial "$SERIAL" --sha256 "$SHA256" --check
```

仅在确认设备已进入原厂升级并核对预检结果后去掉 --check 执行一次。异常时停止。启动后用 tools/pd300/build/usb_iap --status 读取 P01，实际顺序为 2 屏幕初始化、1 授权检查、3 读取片外芯片、4 读取日志、5 验证已有 A、6 停留诊断页。结果 0 表示待检查，1 通过，2 异常，3 未发现固件头，4 空白日志，5 和 6 对应已记录的 A 和 B。P01 不能参与 A/B 传输。

可选的 `python3 loader/test_arm_start.py` 需要 Unicorn 2.1.4 和 pyelftools。使用编译好的 BL2 与两个签名应用，从模拟的稳定记录开始执行 ARM 指令，检查选区、验签、向量表、堆栈，模拟 P02 已稳定的时钟寄存器，并执行到应用 main 中的时钟检查完成。测试不模拟原厂启动、板级授权或真实 PLL 锁定过程。

## P02 独立引导与首次安装 A

开机看到日出时，按住屏幕唤醒键 KEY0（应用代码的 KEY1，PA10 低有效）满 1 秒，进入 USB 刷机等待。约 1.65 秒的动画内开始按就有效。松手后再按一次并松开，板子会重启进入可用应用。空闲时一直等待，接收首帧后锁定按键退出。短按、抖动和未松开长按都不会充当第二次按键。应用自行请求升级时仍有 30 秒超时。

P01 没有接收程序。用原厂升级盘只装入 P02，无需在这一步拼接应用。仅在空载、关闭 DC 和 MPPT、仅连接 USB3 的 V7 实验板上操作。先保存密钥、公钥及各构建产物，核对序列号和两份文件的 SHA-256。以下命令均在 firmware 下运行，两个预检分属不同启动阶段。

```sh
python3 loader/build_loader.py --standalone --key "$KEY"
(cd build/loader && shasum -a 256 -c SHA256SUMS)
# 硬件 RESET 进入原厂升级界面。预检通过后去掉 --check 执行一次。
../tools/pd300/pd300 build/loader/bl2-p02.bin --loader-bl2 --serial "$SERIAL" --sha256 "$P02_SHA" --check
# 看到日出立即长按，进入“首次安装至 A”后松开。预检通过后改用 --send 执行一次。
python3 loader/send.py build/loader/slot-A.sdev --first-a --serial "$SERIAL" --sha256 "$A_SHA" --public-key build/loader/signer.pub --check
```

- 首次安装没有已确认的回退区。物理长按、空白状态记录、A 头部为空或与预期签名前缀一致、整个虚拟盘为空时才允许操作。外置 Flash 前 4 MiB 和 B 区不参与初装。若出现异常，停止操作，保留屏幕和日志，勿自动重试。
- P02 固定初装 A 的签名前 32 字节和每 16 KiB 一项的 SHA-512 表。USB 状态 0x60 的第 10、11 字节（从 0 开始）分别指示首次安装和手动进入。预检核对公钥、目标、初装标志及 0x64 返回的签名前缀。每帧仍为 1 KiB，RAM 内整组校验通过后才擦写并回读。尾组只填充到 1 KiB 边界。屏幕进度不含暂存帧。
- 全新设备初装时必须使用同一次 `--standalone` 构建出的 P02 和 A 包。初装绑定只在首次安装路径生效。已有正常状态记录的设备可以用原密钥签名的新分区包继续升级，无需重装 P02。
- 整包映像校验、Ed25519 验签及片外空白复核通过后，才建立首条 A 区 STABLE 记录。该记录只代表初装完成。还要核对应用回连、运行镜像标识及实机首页。此后长按走备用区升级，不能再用 --first-a 覆盖当前区。
- `python3 loader/preview.py` 运行与固件相同的 RGB565 绘制代码，在 build/loader 下生成 key0.gif 和各步骤 PNG。仿真只展示画面，不验证屏幕时序。

## 独立的 B 区诊断包

仅用于已安装 P02、当前 A 且目标 B 的空载开发板。三种诊断包分别用于独立测试，不能连续自动写入。正常应用、BL2 及本地密钥均单独保留。下方构建命令需要提供安装 P02 时归档的公钥和匹配的仓库外密钥。

```sh
python3 loader/build_diagnostic.py trace --key "$KEY" --public-key "$PUBLIC_KEY"
python3 loader/build_diagnostic.py entry --key "$KEY" --public-key "$PUBLIC_KEY"
python3 loader/build_diagnostic.py clock --key "$KEY" --public-key "$PUBLIC_KEY"
```

- `trace-B/slot-B.sdev` 在 B 区 +38 应用增加 B01 至 B16 阶段提示，使用普通备用区预检。B01 需要数据段、PWM、SPI 和屏幕都可用，未看到 B01 不能断定未跳转。若应用初始化正常，会按原有健康检查确认 B。追踪代码会改变初始化时序。
- `entry-B/slot-B.sdev` 是 PB1 独立只读探针。入口处仅改变 PA8 背光，三次亮起后进入独立诊断程序。使用 USB 0304、接口协议 5，0x63 返回 16 字节，以 SPB1 开头，第 14 字节指示向量表位置正确与否。没有充电任务或写入路径，不确认 B。诊断页会保持运行直至手动重启，下一次启动按 TRIAL 回退。此时 A 仍可能无法运行。
- `clock-B/slot-B.sdev` 是 PB2。在 PB1 的基础上继承 P02 的时钟，USB 回报 SPB2 和时钟检查结果。两种探针都不确认 B。生成后可运行 `python3 loader/test_entry.py` 模拟背光脉冲和入口初始化。
- 三种产物均在 `build/loader/` 中。PB1 和 PB2 用 `loader/send.py` 加 `--entry-b`，须先核对独立目录里的 SHA256SUMS、公钥和序列号，执行 `--check`。确认本次实验后仅执行一次 `--send`。传输完成、BL2 确认、设备回连及 APP 可用是四种不同的结果。

## V7 实机验证与限制

2026-12-20，一块带 8 MiB 片外 Flash 的 V7 经原厂 BL 安装 P02。旧分区应用验签后黑屏，PB1 的三次背光脉冲说明 CPU 已跳到 B 入口。PB2 沿用 P02 的时钟后能回报 USB 诊断状态。故障范围缩小到应用重新初始化时钟的路径，未确定具体阻塞的寄存器。仅凭黑屏无法判断其他组合包是否有同一原因。

修正版分区应用用 [inherit_clock.c](../firmware/loader/inherit_clock.c) 设置 FPU 和向量表，核对 PLL、288 MHz HCLK 和两路 144 MHz APB，不再次复位 CRM。时钟不符时停止初始化，试启动由看门狗处理。普通应用保持原有启动方式。`--trace-boot` 特意保留旧启动路径，仅用于复现。

修正版 +38 先写 B、再写 A，每次均回读 971 帧、完成整包校验，并核对应用 USB 回连、区号、运行签名前缀及首页。实测长按 KEY0 可进入等待，松手后短按可返回 A 首页。主机用 `0x55` 核对已确认镜像，用 `0x51` 判断能否发起下一次更新。后者返回 Busy 时仍可确认本次启动，但不能请求下一次重启。

空载结果不覆盖写入时真实掉电、不同原厂 BL 版本、其他 Flash 容量及带载运行。首次部署或更换 BL2 前仍需核对原厂恢复入口、虚拟盘数据和残留分区状态。
