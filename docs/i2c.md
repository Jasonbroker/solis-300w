# 狼兵电子 PD 300W · I²C 采样与功率方向

适用于 OpenPt V7 工程和 Solis v0.2.1-rc2。引脚按原厂库的初始化、收发与总线恢复代码核对，尚未在板上用逻辑分析仪复测。

## 总线和入口

原厂声明见 SDK 的 `LBDZ_APP_300W/api/i2c.h`。下面两列地址分别用于逻辑分析仪和 SDK 函数。SDK 接收左移一位的地址，读写位由底层处理。

| 总线 | SCL / SDA | 设备 | 7 位 | SDK | 读 / 写 |
| --- | --- | --- | --- | --- | --- |
| I²C1 硬件 | PB6 / PB7 | FT6236 触屏 | 0x38 | 0x70 | `I2C1_ReadBytes` / `I2C1_WriteBytes` |
| I²C2 硬件 | PA0 / PA1 | SW6306 #1 | 0x3C | 0x78 | `I2C2_ReadBytes` / `I2C2_WriteBytes` |
| I²C2 硬件 | PA0 / PA1 | BQ40Z80 | 0x0B | 0x16 | 同上，SBS 读取走原厂 BQ 驱动并校验 PEC |
| I²C3 硬件 | PB13 / PB4 | SW6306 #2 | 0x3C | 0x78 | `I2C3_ReadBytes` / `I2C3_WriteBytes` |
| I²C4 模拟 | PB0 / PB1 | SW6306 #3，USB3 和 DC 共用 | 0x3C | 0x78 | `I2C4_SW_ReadBytes` / `I2C4_SW_WriteBytes` |
| I²C4 模拟 | PB0 / PB1 | INA226 | 0x40 | 0x80 | `I2C4_SW_ReadBytes` / `I2C4_SW_WriteBytesWithAck` |

PB2 是 KEY2，PB4 是 I²C3 数据线。GPIO 位掩码 0x01、0x02、0x04 对应引脚编号 0、1、2。模拟 I²C 初始化、起停、读写、ACK 和总线恢复必须使用相同的两根线。

## 采样路径

每颗 SW6306 由所在总线的任务轮询。[poll_converter](../firmware/src/main.c) 依次调用下列 API。UI 不额外读取寄存器。

| 原厂 API | 寄存器 | 用途 |
| --- | --- | --- |
| `sw6306_read_port_status` | 0x1C–1D | 0x1D 变化时清除旧端口缓存。单靠空口电压或在线位无法判定电流方向 |
| `sw6306_read_system_status` | 0x18–19 | 0x18 的 bit 5 / 4 指示充电 / 放电，bit 7 / 6 指示异常。0x19 的高两位表示 C1 角色，1 为受电，2 为供电 |
| `sw6306_read_adc` | 0x30–32 | 0x30 选择通道，依次读低字节和高 4 位。通道 0、1、2、3 分别对应 VBUS、IBUS、VBAT、IBAT，步进为 8 mV、4 mA、7 mV、5 mA |
| `sw6306_read_status_all` | 0x0E–15 | 协议和模式。0x12 的 bit 0 指示 MPPT 充电 |

依据为智融《SW6306 寄存器手册》V1.0.0 第 3、5、7、15 页。原厂模拟 I²C 普通写函数忽略从机应答。第三路仅在写单字节 ADC 通道选择器时改用 `I2C4_SW_WriteBytesWithAck`，不重试其他控制命令。没有增加周期性寄存器读取。

触屏从 [FT6236 的 0x02、0x03 起始寄存器](https://focuslcds.com/wp-content/uploads/Drivers/FT6236.pdf#page=27)取得触点数量和坐标。电池侧电流使用 [BQ40Z80 Current() 0x0A](https://www.ti.com/lit/ug/sluubt5c/sluubt5c.pdf#page=152)。[INA226 的 0x02、0x03、0x04](https://www.ti.com/lit/ds/symlink/ina226.pdf#page=22)分别读总线电压、功率和有符号电流。本板 XT30 的正电流表示输出。

## 如何排查功率不一致

- 顶部 IN / OUT 汇总各端口的功率。第三路开关互斥，电流绝对值超过 50 mA 时，DC IN 和 MPPT 归输入，DC OUT 归输出。开关全关后由 USB3 状态决定。缺少充放电位时，仅在 C1 通路打开且 A1 通路关闭的情况下用 C1 角色补判。
- [方向判断](../firmware/src/power_flow.c)遇到状态矛盾、异常或无法确认方向时，有电流的端口显示 LIVE，暂不计入两侧。模式切换、采样返回错误或样本超过 500 ms 时丢弃该路数据。顶部读数跟随端口刷新，曲线每 500 ms 取点。
- 电池图标旁的功率等于整包电压乘 BQ 瞬时电流，包含其他端口同时充放电的影响。BQ 离线时 EST 和充放电记录按带方向的各路 IBAT 与 XT30 电流估算。整包状态 `battery_get_state()` 不能确定单个端口方向。
- 复测时保持负载稳定，分别记录 DC IN、DC OUT、MPPT、开关全关用 USB3 四种状态。比对第三路 VBUS × IBUS、外接表和顶部总功率，再比对各路 IBAT、XT30 和 BQ 电流。切换瞬间各芯片的采样时间不同。只凭一张截图不能确定 BQ 的缩放因子。

[模拟测试](../firmware/sim/test_flow.c)使用 20.9 V、4.95 A 复现第三路缺少充放电位的情形。得到的 103.455 W 是由照片中的已舍入数值相乘得到的模拟值，无法验证传感器精度。
