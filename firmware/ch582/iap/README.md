# CH582F 接收端 I²C 引导 v1 · 台架版

仅用于接收端。固件分为固定引导、两个不同地址的 APP 和两块确认记录。分区和帧格式见[协议说明](../../../docs/ch582-iap.md)。PD300 +72 可通过 0xA1–0xA3 读取遥测。+73 增加了[专用 USB 转发工具](send_receiver.py)。保留可触达的小板 BOOT 和 USB，直到双向升级、冷启动恢复和实物断电回滚均已验证。

## 构建

在 `firmware/ch582` 下使用[原交叉编译环境](../README.md)及 Python cryptography。构建复用 PD300 构建脚本固定摘要的 Monocypher 4.0.3 源码。仅用独立保管的接收端 Ed25519 PEM 私钥。首次安装和后续升级必须用相同的密钥，不要把私钥或含私钥的目录提交到仓库。

```sh
python3 iap/build.py --key "$RX_KEY" --uid "$ISP_UID" --version 2
python3 iap/test_model.py -v
python3 iap/test_boot.py
python3 iap/test_transfer.py
python3 iap/test_bus.py
```

后三项需 Unicorn 2.1.4 和 pyelftools。第一项 RV32 回放执行实际镜像的验签、摘要校验、选区、交接与 APP 初始化，略过厂商 CSR 和真实外设。第二项在模拟内存里用临时测试公钥和重新签名的两个 APP 运行真实分包处理指令，模拟 Flash 驱动。第三项用模拟寄存器执行引导和两个 APP 的 I²C 中断收发，未模拟电气时序。均不连接硬件。

输出在 `build/iap/` 下。首次安装专用的 `install.bin` 含引导、A 区 APP 和确认记录。必须用 ISP 实读硬件 UID 和型号与构建输入逐字节比对，确认目标板和镜像 SHA-256 后再写。首次安装会覆盖原程序。引导使用首次安装时写入的 UID 标签，不能靠此标签证明硬件身份。USB 诊断与 I²C 的身份字段均来自该标签。引导没有更新自身或修改选项字的指令。

后续升级时版本必须递增，使用目标区对应的 `host-A.s582` 或 `host-B.s582`。每份包包含 160 字节签名清单和按目标区链接的正文。不要直接写入 .raw 或 .s582 文件，也不要用传统的 `build/host.bin` 做分区升级。传统整片 USB ISP 刷写会替换本引导。

## 诊断与时序

- 在小板 APP 正常运行时，`python3 monitor.py --iap --seconds 6` 可读出确认区、版本和应用自检标记。多板同时接入时可用 `--path 总线.端口.子端口` 指定 USB 路径。旧版接收端不支持 `--iap`。
- 小板从引导跳转前把状态及 CRC 放入两份链接脚本均保留的 RAM 顶部 128 字节。APP 收到匹配标签的 ENTER 后软复位。引导正常上电监听约 1.5 秒，ENTER 或有效会话空闲约 20 秒后回原版。没有有效 APP 时持续等待 OPEN。时间使用 SDK 延时，需实测。
- 48 字节应答中偏移 28、32、36 分别是错误码、运行版本和引导 ABI，均为小端 u32。自检位表示 BLE 初始化完成且任务已调度至少 1.2 秒，不能证明保护板在线。错误码 1–11 依次表示帧、目标区、OPEN、会话、清单、擦除、尾部填充、写页、整包校验、写清单和命令状态异常。
- 写第 5 个清单帧、每页最后一帧或 TRY 后，Flash 操作期间从机可能短暂 NACK。主机须等待并读取状态，禁止只凭总线 ACK 推进。试运行带看门狗，约 20 秒内须收到同会话 CONFIRM 才能软复位，由引导重新验签并提交。失联或取消回原版。需实测共享总线延时、芯片复位原因和保持寄存器、Flash 操作时序及 USB 回连。


## 2026-12-22 台架记录

首版普通启动设置通过 ISP 校验，重启后没有应用 USB 回连。版本 2 采用 SDK 的 BackupUpgrade_IAP 和 BackupUpgrade_OTA 的启动配置，在两次入口都设置 mstatus 的 MPP，同时调整跳转及 USB 交接。引导阶段 USB 设备版本 0202，应用阶段为 0201，切换时会短暂断开。应用区版本号与 IAP 协议版本号各自独立。

Super Mini 4F-29 实机版本 2 已校验写入，USB 观察到引导选中 A、APP 版本 2、自检完成，能扫描两台 LABMS。这是初装记录，后续联调见下文。

## +73 / +74 转发联调

初版在最后一帧清单后失去 I²C 应答。引导在 Flash 操作后先恢复 PE，再单独打开 ACK，参见[CH583/582 数据手册第 12 章](https://cdn.hackaday.io/files/1881838051221472/CH583DS1.PDF#page=82)。恢复通信后实机报告错误 6。按[WCH 蓝牙应用 FAQ](https://www.cnblogs.com/risc5-ble/p/18871865)，Code Flash 擦除后直接读取为重复的四字节值，不能按打包文件的 FF 填充来判断。用刚擦除的备用确认块的首字作为参照，检查每个擦除块全部字，保留 SDK 返回码检查、逐页写入回读和整包校验。转发工具不能更换小板引导。

`test_transfer.py` 只替换 SDK 底层 FLASH_EEPROM_CMD，在 RV32 执行引导内的实际擦写和校验代码，模拟空白字、擦除错误、块末尾漏擦和写入内容错误。

+74 实机通过 PD300 USB → I²C 将 Super Mini 4F-29 的 A v2 升到 B v3。B v3 使用 B v2 相同的正文，更新签名清单版本。首次故意不提交，试运行后超时回到 A v2。再次独立预检并提交，重启后确认并运行 B v3，自检通过。两轮均收到 4874 帧正文。详见[使用说明及验证范围](../../../docs/ch582-iap.md)。

## USB 直连台架

只用于独立供电的备用开发板，断开 C/D/G 与机内供电。首次安装需通过 ISP，在构建时为固定引导和应用同时指定 `--usb-iap`。已安装的机内引导保持原样。默认构建没有直连写入口，可用 `python3 iap/test_usb.py --disabled` 回放确认。

在 `firmware/ch582` 下，每次核对完整 UID、公钥、当前分区、版本和目标包摘要。新应用也必须带直连支持。自定义模拟器仅在此模式下可用 `--source` 指定，须实现同一套升级交接及自检。台架 USB 只连一块接收端。

```sh
python3 iap/build.py --key "$KEY" --uid "$RX_UID" --version "$VERSION" --usb-iap
python3 iap/test_usb.py
python3 iap/send_usb.py --uid "$RX_UID" --status
python3 iap/send_usb.py --uid "$RX_UID" --image "$PKG" --public-key "$RX_PUB" --sha256 "$SHA" --check
```

预检通过后把最后一条的 `--check` 换为 `--send` 执行一次。工具等待引导和试运行应用分别重新枚举，确认后再单独查询状态。异常时停止，未确认版本会回退。首装完成后，正常更新无需再按 BOOT。直连模式的试运行、回退和双向更新已在备用板验证。
