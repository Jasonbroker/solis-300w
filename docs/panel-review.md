# 仪表盘设计复查 · 从 +101 到 +102

2026 年 12 月 27 日。第一轮把实时流向和用电记录带到了首页。复看 Pinterest 和 Dribbble 上的交互案例后，+102 把用户最常问的三个问题放在一屏内回答。电池还要充多久，哪几个口在工作，突然停充了该看哪里。文中所有 Solis 画面均由项目的 LVGL 模拟器绘制。

Beta 9 +103 沿用 +102 的仪表盘设计与行为。本文链接的演示已更新为 v0.3.1-beta.1+104，包含公开版开发者菜单、关于和 XT30 计数。下载仓库后打开 [可点击演示](feature/index.html)。首页、停充、USB1、电池和容量学习等场景能点「对照 +101」在同一位置切换两版。演示只重放模拟器场景，不能控制硬件。LCD 的颜色还会受 RGB565 量化和面板校色影响。

![仪表盘首页，模拟器 480 × 320](feature/frames/meter-home.png)

## 哪些参考真正改变了界面

首次查看时，部分 Pinterest 作品只看到了公开图片。随后登录回访了明暗主题和 Shop Dashboard 两件作品，并在 Pinterest 补看了储能监控视频和车载电源面板。静态图只用于核对布局，动态变化以作品页视频为准。两者都不能证明成品的触控响应速度。

| 实际查看的作品 | 画面中的具体处理 | 在小屏上怎么用 |
| --- | --- | --- |
| Pinterest · [Manikanth Acharya](https://www.pinterest.com/pin/289989663525083958/) · [作品页标注的来源](https://www.behance.net/gallery/70041107/DASHBOARD-DESIGN) | 同一组图表上下排列，分别展示暗色和亮色方案。主图、环形指标和下方卡片的位置能一一对照 | 两种主题共用布局和触摸坐标。特别检查浅色模式下的方向、箭头、低电量和告警对比 |
| Pinterest · [Shop Dashboard](https://www.pinterest.com/pin/624170829580362698/) · [Eryk Piecuch 的 Dribbble 原稿](https://dribbble.com/shots/4101298-Shop-Dashboard) | 顶部三张卡片把趋势放在左边，最新值右对齐。下方大图单独展示具体时刻的读数 | 首页两条趋势保持同尺度。点功率图进入可读点的曲线，方向标签和准确读数不随曲线移动 |
| Pinterest · [Abhishek Gupta](https://www.pinterest.com/pin/31947478603262716/) · [公开原图](https://i.pinimg.com/736x/db/2d/24/db2d2412d5f9d469dddd1a69cfc1d2fd.jpg) | 摘要卡按同一基线排列，时间选择独立成组，表格整行显示选中状态 | 底部端口顺序固定。流水按整行点选，筛选栏留在原处，当前选项用实色区分 |
| Pinterest · [Anna Sazonova](https://www.pinterest.com/pin/308215168231094037/) | 时间、车型筛选留在所解释的数据上方 | 从流向点某口时直接选中该口的过滤条件。第三路标作 USB3 / DC，具体记录仍区分 USB3、DC、MPPT |
| Pinterest · [Natalia Mikichura](https://www.pinterest.com/pin/9499849195375802/) | 以单个大数字建立读数顺序，其他图表重复使用规则尺寸 | 容量学习先给参考容量，旁边明列实测净放出，避免把推算量误读为已经放出的电量 |
| Dribbble · [Solora · Phenomenon Studio](https://dribbble.com/shots/27210300-Energy-Monitoring-Dashboard-Design-Solora) | 动画中周期选择保留在上方，同一个时间点对齐上下两组曲线。附图用四个节点显示电池、光伏、住宅与电网 | 实时页使用一条公共母线连接电池和各端口，箭头只说明测得的方向。容量页统一使用 0–100% 刻度 |
| Dribbble · [KEEL · Kate Zhurenko](https://dribbble.com/shots/27876078-KEEL-Home-Power-Station-Dashboard) | 动画里左边的续航一直占据视觉中心，右边展开消耗项或天气信息。空闲卡片明显弱化 | 在同一处显示充电状态和剩余时间。端口空闲时保留位置，只收起无效读数。发生异常时替换操作条，功率和曲线都留在原位 |
| Dribbble · [Smart Home · NICKELFOX](https://dribbble.com/shots/27816149-Smart-Home-App-Energy-Dashboard-UI-Animation) | 动画从总用量切到选中日期、读点和设备明细，设备行有数值和进入提示 | 点电池看整包统计，点端口看该口的流水。点开一条，返回先回到筛选列表，再回流向 |
| Dribbble · [Shubo 车机充电界面](https://dribbble.com/shots/19742927-HMI-Smart-Car-Charging-UI) | 主视图明确展示剩余时间和充电记录入口 | 日志从设置移到首页可直接点到的位置，同时保留曲线、设置中的入口。端口详情增加「本口日志」 |

还对照了 [Electra 的车身电量图](https://dribbble.com/shots/26624578-EV-Charging-Dashboard-UI)、[Home Energy 的单柱强调](https://dribbble.com/shots/27780856-Home-Energy-Management-Dashboard)和 [Pinterest 上的多套深色大屏](https://www.pinterest.com/pin/841891724128261429/)。设备的首要任务是判断电流方向和异常。在 480 × 320 像素里，装饰性背景、复杂 3D 物体和持续运动的光点会占用文字空间和重绘预算。保留可读的数字、短箭头和局部高亮。

## 从真实使用场景改首页

**负载变了，哪一路在补电？** [STREAM 监控视频](https://www.pinterest.com/pin/965740713884275297/)约第 2 秒，光伏 29 W，电池放电 747 W，住宅用电 776 W。约第 7 秒，光伏仍为 29 W，电池放电降至 740 W，住宅用电降至 769 W。数据变了，位置和放电标记都没动。对照 Solis 的[实时流向](feature/frames/use-live.png)时，先看电池方向，再核对每个口。视频中数字刚好相加，不能据此要求不同测量点的读数永远相等。

**插上了，为什么没在充？** REACH 的[总览图](https://www.pinterest.com/pin/376191375150762873/)把电量、剩余能量、负载和预计时间放在一起，底部用整块颜色突出已开启的设备。[太阳能页](https://www.pinterest.com/pin/376191375150762872/)把 29 W 和时段信息放在一起。两张图能看出信息分层，不能验证滑动手势。Solis 更要区分端口已连接和电池正在充电。[双口停充画面](feature/frames/meter-trip.png)保留两口的 IN 和 20 V，同时显示 0 A、0 W 和保护信息。仅有协议和电压不能证明电池有电流。

**时长是多久充满，还是还能用多久？** [Delta 2 面板截图](https://www.pinterest.com/pin/4598175296617173056/)将充满所需的时间和电量放在一起。[+101](feature/previous/meter-home.png) 需要在左右两张卡之间来回找电流方向和时长。[+102](feature/frames/meter-home.png) 把「1h08m 充满」放回电量旁边，放电时换成[「可用」](feature/frames/meter-discharge.png)，时钟单独留在右侧。电池方向来自电池侧的读数，USB 有输入时电池仍有可能在放电。

**空闲口为什么和工作口一样抢眼？** [KEEL](https://dribbble.com/shots/27876078-KEEL-Home-Power-Station-Dashboard) 用亮度分出当前工作区。Solis 给有功率的端口保留醒目的读数，空闲口降低底色对比，保留接口轮廓。参考 [Shop Dashboard](https://dribbble.com/shots/4101298-Shop-Dashboard) 的短趋势图，输入、输出各自对齐显示参与端口、数值和最新采样点。方向还有文字标识，避免只靠颜色判断。

**改了限流，怎么回到自动？** 在[手动限流页](feature/frames/meter-limits-manual.png)，恢复入口放在两项数值左侧。[恢复后的草稿](feature/frames/meter-limits-auto.png)只高亮要改动的两格，保留功率和电池侧限额。数字键盘与试算页都显示端口名。USB3 与 DC 共用时标题写明两者。

## 按真实问题走一遍

### 插了三根线，电到底去哪了

![实时流向，模拟器 480 × 320](feature/frames/use-live.png)

示例中 USB2 输入 100 W，USB1 和 USB3 合计输出 83 W，保护板测到电池充入约 13.4 W。端口差值还受转换损耗、板上用电和采样时差影响。图只描述各测量点与公共母线间的方向，无法确定某一路输入单独供给了哪一路输出。

点击 USB1，能在这一轮找到从 21:17 开始的输出记录。20 分钟后，该口累计 21.67 Wh。回到流向图点电池，整包同期净充入约 189 mAh。两种计量处在不同电压下，请分开读。

![本轮 USB1，模拟器 480 × 320](feature/frames/bus-c1-record.png)

### 两路同时停了，去哪里找原因

![双口同时出现同期异常，模拟器 480 × 320](feature/frames/use-dual.png)

- [当前告警](feature/frames/meter-trip.png)覆盖功率图下的快捷入口。先看受影响的口和可读的原因，再点[处理建议](feature/frames/meter-reason.png)与[现场快照](feature/frames/meter-evidence.png)核对电压、方向与保护码。接连出现两条时，只确认用户实际点到的那条。
- CHGC 的含义对照 [TI BQ40Z80 技术手册第 3.19 节](https://www.ti.com/lit/ug/sluubt5c/sluubt5c.pdf)。仅见[功率骤降](feature/frames/meter-falling.png)时不推断 CHGC。事后补读的请求电流单独标注，不能当作触发那一刻的证据。
- 如果已经过去了，点日志。与记录结束时间接近、通道也匹配的事件标为「同期异常」。进入这笔流水可以核对时间和保护证据。时间相近不能证明就是同一原因。
- 正在看日志时出现新告警，异常标签亮点，当前点选目标保持原位。退出后首页继续显示未读告警。打开流水不会确认或清除保护。
- 电芯读数旁的上下小三角表示相对最高和最低。最低值不再仅因排名标红。真实保护仍单独提示。

### 是没电流，还是没读到

- [已知空闲](feature/frames/bus-idle.png)保留 0 W。[缺测](feature/frames/use-gaps.png)时保留其他有效支路，受影响的合计暂时显示横线。
- [内置 XT30](feature/frames/use-internal.png)保留测量值，不进入外部合计。[桌充](feature/frames/bus-desk.png)不累计整包充放电。
- 流向打开时每 500 ms 复制一次缓存。端口同一用途的最近成功读数最多展示 900 ms，切换用途不沿用旧值。电池侧要求采样有效且不超过 2 秒。有线或无线、内置分流计与后置推算分别标明来源。
- 积分和界面保持时间分开。采样失败立即断开积分段。界面无新增 I²C 读写、无逐帧动画、无独立采样定时器。关闭页面删除刷新计时器。当前快照只留在 RAM，持久记录仍仅写片外 SPI Flash。

### 放出了多少，容量又是怎么算的

![容量学习区间，模拟器 480 × 320](feature/frames/use-progress.png)

把 98% 降到 69% 画成 29 个百分点。空心标记起点，实心标记终点。学习门槛与刻度分开，电量区间不会被误认成剩余时间或充电进度。[完成后](feature/frames/use-learn.png)同时显示实测净放出和折算容量。没有有效电量百分比时不画区间，已有的电流积分仍可查阅。

### 停止共享之后，手机还绑定着吗

![共享已关闭但原来的绑定保留](feature/frames/meter-private.png)

原先「手机查看」和「管理绑定」之间隔着 XT30 用途说明，后者需要滚到底。现在在「设置 → 高级」第一屏就能区分共享状态与绑定状态。点「停止共享」保留绑定。点「管理绑定」解除控制权限，共享如果开着仍然开着。演示也保留了这两个不同的结果。核对码为模拟数据，不代表任何实机凭据。

如果用户查看后才确认，旧的配对请求可能已经失效，机身提示重新申请。解绑写入未能核实时，本次开机停用手机控制，显示[保存未确认](feature/frames/meter-pair-error.png)。需要在管理绑定中重新解绑，重启后核对。纯提示弹窗只有一个关闭按钮，避免「确认」被理解为仍能强行应用有问题的设置。

详见[统计口径和存储分区](dashboard.md)。模拟器可验证文字、跳转、布局和重绘，无法验证强光可读性、实板触摸延迟、真实供电通路或保护触发时序。

## 验证边界

- [首页与端口的局部重绘测试](../firmware/sim/home_panel_test.inc)覆盖 180 帧首页、100 帧端口。每次用同一时刻的全屏重绘核对每个像素，检查跳变、清空和方向切换后的残留。
- [告警测试](../firmware/sim/incident_test.inc)覆盖简体、繁体、英文共 57 个场景。另测了连续两次保护和校时窗口上方的告警，避免把新事件误标为已读。
- [模拟器计数](../firmware/sim/render.c)使用同一组输入，每个窗口 20,000 个 LVGL 时钟节拍。动态窗口内，+101 和 +102 各提交 270 次。合计发送的像素从 1,390,396 个降到 1,313,746 个，减少约 5.5%。两个读数不变的窗口都没有额外刷屏。这个数字衡量的是刷新范围，无法推算实机帧时。
- 首页沿用采样服务与缓存，绘制趋势不发起 I²C 查询或写入 SPI。演示只使用模拟数据。面板颜色、触摸手感、告警出现时机和最慢一帧仍需实机核对。
