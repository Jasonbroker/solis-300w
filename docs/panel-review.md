# 仪表盘第二轮复查

2026 年 12 月 27 日。先完成 +100，再回到 Pinterest 和 Dribbble 看面板里的信息层次与状态切换，最后在 +101 的 480 × 320 模拟器上复查。文中所有设备画面都由本项目的 LVGL 绘制。

下载仓库后打开 [可点击演示](feature/index.html)。首页、停充、USB1、电池和容量学习等场景能点「改动前」在同一位置切换两版。演示只重放模拟器场景，不能控制硬件。LCD 的颜色还会受 RGB565 量化和面板校色影响。

![仪表盘首页，模拟器 480 × 320](feature/frames/meter-home.png)

## 哪些参考真正改变了界面

Pinterest 部分作品详情弹出登录提示。我从作品页打开了各自公开的图片，下面只评价静态画面。Dribbble 的动态案例来自作品页里的演示视频。演示能说明设计者如何呈现状态变化，不能证明成品的触控、刷新速度或可用性。

| 实际查看的作品 | 画面中的具体处理 | 在小屏上怎么用 |
| --- | --- | --- |
| Pinterest · [Manikanth Acharya](https://www.pinterest.com/pin/289989663525083958/) · [公开原图](https://i.pinimg.com/736x/b6/a0/c9/b6a0c914a319b615901f51964841d6c7.jpg) | 同一组图表并排比较亮暗两种方案。主图、环形指标和下方卡片的位置能一一对照 | 两种主题共用布局和触摸坐标。特别检查浅色模式下的方向、箭头、低电量和告警对比 |
| Pinterest · [Shop Dashboard](https://www.pinterest.com/pin/624170829580362698/) · [公开原图](https://i.pinimg.com/736x/16/7d/29/167d290765f0dc171e8af95e778a4eb3.jpg) | 顶部三组趋势与大数字使用相同构图。下方曲线以单点提示具体时刻 | 首页两条趋势保持同尺度。点功率图进入可读点的曲线，方向标签和准确读数不随曲线移动 |
| Pinterest · [Abhishek Gupta](https://www.pinterest.com/pin/31947478603262716/) · [公开原图](https://i.pinimg.com/736x/db/2d/24/db2d2412d5f9d469dddd1a69cfc1d2fd.jpg) | 摘要卡按同一基线排列，时间选择独立成组，表格整行显示选中状态 | 底部端口顺序固定。流水按整行点选，筛选栏留在原处，当前选项用实色区分 |
| Pinterest · [Anna Sazonova](https://www.pinterest.com/pin/308215168231094037/) | 时间、车型筛选留在所解释的数据上方 | 从流向点某口时直接选中该口的过滤条件。第三路标作 USB3 / DC，具体记录仍区分 USB3、DC、MPPT |
| Pinterest · [Natalia Mikichura](https://www.pinterest.com/pin/9499849195375802/) | 以单个大数字建立读数顺序，其他图表重复使用规则尺寸 | 容量学习先给参考容量，旁边明列实测净放出，避免把推算量误读为已经放出的电量 |
| Dribbble · [Solora · Phenomenon Studio](https://dribbble.com/shots/27210300-Energy-Monitoring-Dashboard-Design-Solora) | 动画中周期选择保留在上方，同一个时间点对齐上下两组曲线。附图用四个节点显示电池、光伏、住宅与电网 | 实时页使用一条公共母线连接电池和各端口，箭头只说明测得的方向。容量页统一使用 0–100% 刻度 |
| Dribbble · [KEEL · Kate Zhurenko](https://dribbble.com/shots/27876078-KEEL-Home-Power-Station-Dashboard) | 动画里左边的续航一直占据视觉中心，右边展开消耗项或天气信息。空闲卡片明显弱化 | 在同一处显示充电状态和剩余时间。端口空闲时保留位置，只收起无效读数。发生异常时替换操作条，功率和曲线都留在原位 |
| Dribbble · [Smart Home · NICKELFOX](https://dribbble.com/shots/27816149-Smart-Home-App-Energy-Dashboard-UI-Animation) | 动画从总用量切到选中日期、读点和设备明细，设备行有数值和进入提示 | 点电池看整包统计，点端口看该口的流水。点开一条，返回先回到筛选列表，再回流向 |
| Dribbble · [Shubo 车机充电界面](https://dribbble.com/shots/19742927-HMI-Smart-Car-Charging-UI) | 主视图明确展示剩余时间和充电记录入口 | 日志从设置移到首页可直接点到的位置，同时保留曲线、设置中的入口。端口详情增加「本口日志」 |

还对照了 [Electra 的车身电量图](https://dribbble.com/shots/26624578-EV-Charging-Dashboard-UI)、[Home Energy 的单柱强调](https://dribbble.com/shots/27780856-Home-Energy-Management-Dashboard)和 [Pinterest 上的多套深色大屏](https://www.pinterest.com/pin/841891724128261429/)。设备的首要任务是判断电流方向和异常。在 480 × 320 像素里，装饰性背景、复杂 3D 物体和持续运动的光点会占用文字空间和重绘预算。保留可读的数字、短箭头和局部高亮。

## 按真实问题走一遍

### 插了三根线，电到底去哪了

![实时流向，模拟器 480 × 320](feature/frames/use-live.png)

示例中 USB2 输入 100 W，USB1 和 USB3 合计输出 83 W，保护板测到电池充入约 13.4 W。端口差值还受转换损耗、板上用电和采样时差影响。图只描述各测量点与公共母线间的方向，无法确定某一路输入单独供给了哪一路输出。

点击 USB1，能在这一轮找到从 21:17 开始的输出记录。20 分钟后，该口累计 21.67 Wh。回到流向图点电池，整包同期净充入约 189 mAh。两种计量处在不同电压下，请分开读。

![本轮 USB1，模拟器 480 × 320](feature/frames/bus-c1-record.png)

### 两路同时停了，去哪里找原因

![双口同时出现同期异常，模拟器 480 × 320](feature/frames/use-dual.png)

- 当前告警在首页功率图下面。点开看原因和处理建议，再点现场快照核对电压、方向与保护码。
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

详见[统计口径和存储分区](dashboard.md)。模拟器可验证文字、跳转、布局和重绘，无法验证强光可读性、实板触摸延迟、真实供电通路或保护触发时序。
