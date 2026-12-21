# 硬件数据采集 · Next BL +62

`--services` 启用这一版。Power Core 管芯片读写与字段默认周期。APP 在现有 FreeRTOS 任务里合并订阅、调度总线、维护快照，在 LVGL 线程交付通知。电池汇总、曲线、风扇控制和首页都消费采集结果。触摸仍走独立的 I²C1。

```mermaid
flowchart TB
  HOME[首页常驻] --> R[每设备订阅表]
  PAGE[BQ 详情] --> R
  CTRL[控制和记录] --> R
  POL[Power Core · power_strategy] --> R
  R --> D[合并字段和周期 · 选择已到期项]
  ONCE[历史与配置 · 一次性请求] --> T
  D --> T[各总线原有任务]
  T --> PC[Power Core · power_read / power_detail_read / power_execute]
  PC --> A[I²C2 · USB1 和 BQ40Z80]
  PC --> B[I²C3 · USB2]
  PC --> C[软件 I²C · USB3 和 INA226]
  PC --> ADC[板载 ADC]
  PC --> V[按成功位更新快照与时间]
  V --> N[LVGL 线程合并通知]
  N --> HOME
  N --> PAGE
  V --> CTRL
  V --> TEMP[板载温控服务]
  TEMP -->|500 ms · 辅助任务| FAN[风扇]
  TEMP -->|2 秒 · GUI 任务| DISPLAY[首页与温度详情]
```

## 接入页面

在 [acquisition.h](../firmware/service/acquisition.h) 中，`request_open(device, fields, period_ms, callback, ctx, initial)` 返回本设备的独立句柄，0 表示失败。每个设备有 8 个订阅槽。字段用按位或组合，周期写 0 采用各字段默认值。可选的 initial 立即取得已有快照。

```c
acq_snapshot first;
acq_handle h = request_open(GAUGE, BQ_VOLTS | BQ_AMPS | BQ_SOH,
                            0, on_battery, page, &first);
// 退出时在 GUI 任务释放本页句柄，然后销毁 page。
request_close(GAUGE, h);
```

- 同字段按最短要求周期采集。首次无缓存会在下一次可用调度机会进入队列。常规端口任务每 50 ms 检查一次，任务阻塞和错过节拍会延后执行，不追补积压的轮次。
- `callback(device, changed, ctx)` 在界面线程执行。changed 包括成功、失败和失效通知，可用 `acquisition_copy` 取快照。关闭订阅清掉该句柄未交付的通知，代次防止旧句柄误删新订阅。首页常驻，离开详情后重算周期。
- `valid` 表示曾成功读取，`failed` 表示最近一次尝试失败，`last_ms` 只在成功时更新。失败按原周期与 1 秒中较短者重试。端口换插立即清空电气量和协议，BQ 离线清掉该包缓存。
- `request_once` 可以合并常规字段的一次性读取。详情页静态块另用页面代次队列，离开后丢弃迟到的结果。配置请求与遥测共用总线执行者，解锁、写入和数据闪存操作期间暂停 BQ 遥测。
- 首页端口显示允许电气量沿用最多 3 秒。重启判断要求方向、电气量及电表在 500 ms 内有效。电池卡按通知最快 200 ms 更新，1 秒兜底。界面刷新不触发硬件读取。

## 温控订阅

[温控服务](../firmware/service/thermal.h) 只消费板载 ADC 的滤波结果。六路 MOS 与 MCU 共用一次采集。每个任务用 `thermal_subscribe` 建立自己的订阅，在本任务调用 `thermal_dispatch`。首次有效样本直接交付，此后用 FreeRTOS 时钟分别限频。只交付最新样本，暂停后不补发。回调在读取快照后执行，参数仅在本次调用内有效。

- 辅助任务每轮约 500 ms 取一次六路 MOS 的最高温，MCU 温度不参与风扇决策。保留开机自检、启用开关、原阈值和 5°C 回差。GUI 暂停不影响风扇。
- 首页和温度详情共用 2 秒显示快照。电流、电压刷新不再读取板载 ADC。SW6306 的 IC 与外接 NTC 继续走各端口的采集策略。

+61 中板载 ADC 连续 3 秒没有新样本时，两条订阅在各自任务下一次检查时失效。温度显示为 NA，风扇不再依据过期温度执行切换，维持上一次输出，手动禁用仍生效。这样不会把缺样当作降温。风扇此前关闭时不会因 ADC 失联强制开启。该策略需要板上验证。

## 充放电记录

+60 起记录层在采集发布时更新积分。BQ 在线取电池电流，未连接时内置 XT30 使用 INA226 电流，外接模式按 INA226 发布节奏合并端口电池侧电流。失败、来源切换和超过 2 秒的采样间隔会断开积分。只有连续有效端点之间的时长会累计，采用前一笔电流的绝对值。500 ms 的记录任务只取快照，存盘周期与 Flash 布局不变。覆盖时长和缺测时长只保存在内存。

## +62 性能与稳定性

服务版依赖清单新增 `i2c4_cycle_delay:1`。USB3 和 INA226 共享软件 I²C4，在 288 MHz 下各相位按硬件周期计数。保留原轮询周期、分组与失败处理。波纹绘制改为每层一次掩码混合，增加静态缓冲 1148 字节。模拟器 8 个主题、4 档电量、每档 60 帧，电量球区域与 +61 相比约 0.10% 的像素不同，集中在抗锯齿边缘。屏幕提交量没有减少。

`loader/startup.py` 读取最后一个完整的 10 秒 GUI 窗口（第 49 页，页号从 0 开始）。窗口内 LVGL 次数为 0 表示没有调用渲染处理，可用于区分息屏。完成间隔含主动延时，执行时间含抢占和中断。LVGL 计时覆盖整个 `lv_timer_handler`，含事件回调和等待，不能直接折算成绘制成本或触摸延迟。第一窗还包含首帧。跨窗比较时同时看像素数、提交次数和其他任务。

### V7 单板空载实测

- 以调度器启动为零点。+61 和 +62 首次 USB1 正温度均为 129 ms，首页电芯和总压从 527 变为 559 ms，首帧完成标志从 754 变为 777 ms。前十秒 GUI 循环内累计耗时从 4.87 变为 3.25 秒。两处改动同时生效，不能把改善都归给波纹。
- 开机约 10–12 秒对比，SW3 初始化暂停调度约 304 → 53 ms，INA226 每次测量在核时间约 62.74 → 10.89 ms。USB3 错过的调度时隙从 145/165 降到 11/210。分母是已执行加跳过的时隙数，跳过不代表一次通信失败。
- +62 运行 288 秒含息屏，USB3 端口和方向 5639 轮无失败，电气量 1431/1431，INA226 有效 1380 次、最长间隔 419 ms，无失败。亮屏 160–180 秒两个窗口内 GUI 完成间隔最长 39 ms。120–130 秒窗口有一次 LVGL 耗时 238 ms，非 LVGL 部分单轮最长 4.2 ms。未记录具体页面及事件，下一次需把切页回调、布局、绘制和 DMA 等待分开计时。
- USB1 和 USB2 接收阶段仍分别记录 155/17950 和 35/18185 次 ARLOST，IC 温度均读取成功。USB1 从发寄存器号到重复 START 间隔 150–299 µs 时失败 66/17695，≥300 µs 时失败 88/254。USB2 失败都落在 <150 µs 档。优先排查 USB1 重复 START 的延迟和两路错误时的 SDA/SCL，保留故障判定，避免把全 FF 的错误帧当作新读数。
- BQ 4388 笔中有一笔详情读数等待 TDC 超过 50 ms。最长详情读数耗时 53.3 ms，在核仅 0.33 ms，先核对抢占与总线等待的占比。另有一笔到期后确认完成。保留单笔限时，未验证带载、DC/MPPT 和不同板卡。

## 默认策略

| 硬件 | 字段 | 目标周期与例外 |
|---|---|---|
| BQ40Z80 | 连接探测 | 开启时探测，离线约 5 秒重试 |
| BQ40Z80 | 电流 | 200 ms |
| BQ40Z80 | 总压、单体 1–6 电压 | 500 ms，总压读 0x09，两个单体块都完整才替换数组 |
| BQ40Z80 | 电量、剩余容量 | 5 秒 |
| BQ40Z80 | 运行及均衡状态 | 首页 5 秒，详情 500 ms |
| BQ40Z80 | 预计充满、预计放空 | 各 10 秒 |
| BQ40Z80 | 满充容量、循环次数、健康度 | 各 5 分钟，沿用 +56 策略 |
| BQ 详情 | 安全状态、永久故障、充电状态 | 详情打开期间 1 秒 |
| BQ 详情 | 安全告警、永久故障告警 | 当前和保护页 1 秒 |
| BQ 详情 | 温度、单体均衡时长 | 当前和历史页温度 5 秒，电芯页均衡时长 30 秒 |
| BQ 详情 | 制造状态、设计容量、误差、历史极值、事件计数 | 按页进入时读取一次，历史块受制造状态约束 |
| SW6306 × 3 | 连接、方向 | 50 ms |
| SW6306 × 3 | 电压、电流、电池侧电流 | 200 ms，插拔提前读。DC 输入、输出或 MPPT 工作时 USB3 每拍读，维持原控制逻辑 |
| SW6306 × 3 | 功率 | 同一组有效的端口电压 × 电流，无额外总线请求 |
| SW6306 × 3 | IC、外接 NTC | 2 秒，IC 失败下一拍额外重试一次 |
| SW6306 × 3 | 协议、异常、库仑计 | 协议 1 秒及插拔时，异常 1 秒、库仑计 5 秒仅按需 |
| INA226 | 总线电压、XT30 支路电流、功率 | 200 ms 成组读取 |
| 板载 ADC | 六路 NTC、MCU 温度 | 10 ms 检查转换完成，风扇约 500 ms、界面 2 秒独立交付 |

BQ 每轮在到期的电流、总压、单体及运行状态之外，最多读一个慢速字和一个详情块。I²C2 同时承担 USB1。总线事务仍有耗时，表内数字是目标周期。BQ 在线时优先采用 BQ 电压和电流。未连接时使用原 INA226 总线电压路径，XT30 内置电源模式使用支路电流，外部端口模式沿用电池侧估算。软件不能据此判定接在前板还是背板。

## Power Core 接口与构建

[power_api.h](../firmware/service/power_api.h) 定义共享契约。库导出 `power_strategy`、`power_read`、`power_detail_read`、`power_execute` 和 `power_config_write`。读结果分成功、失败两组位掩码，两组都未置位表示未执行。配置写入为异步请求。原 V7 ABI 仍提供控制、配置状态和兼容缓存。公开依赖仅包含混淆库、摘要清单及字体许可。

在 firmware 目录使用已有签名环境执行，禁止将私钥加入项目。

```sh
python3 loader/build_loader.py --services --key "$SOLIS_SIGNING_KEY"
python3 loader/test_services.py
python3 loader/test_startup.py
python3 loader/test_bq_deadline.py
python3 loader/test_sw1_guard.py
python3 loader/test_loader.py
python3 loader/test_panel.py
cc -std=c11 -Wall -Wextra -Werror service/subscriptions.c service/test_subscriptions.c -o /tmp/solis-subscriptions
/tmp/solis-subscriptions
cc -std=c11 -Wall -Wextra -Werror service/test_thermal.c -o /tmp/solis-thermal
/tmp/solis-thermal
```

ARM 仿真验证实际链接后的两区固件，外设用模拟响应。另用 `python3 sim.py --next A` 和 B 检查 LVGL 页面。板上用 `loader/startup.py` 读取 50 页计时和总线诊断，区分采集失败、刷新等待和实际显示。
