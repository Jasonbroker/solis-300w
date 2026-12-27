# Solis 使用指南

[PD300W 产品与购买](https://jasonbroker.github.io/LBDZ-300w/) · [外壳打印](https://jasonbroker.github.io/LBDZ-300w/#case) · [固件下载](https://jasonbroker.github.io/LBDZ-300w/firmware.html#download) · [在线试用仪表盘](https://jasonbroker.github.io/LBDZ-300w/feature/)

## 第一次使用

1. [查看 v0.3.1 Beta 1 更新说明](releases/v0.3.1-beta.1.md)，再按[仪表盘指南](dashboard.md)操作。公开的 `APP.BIN` 只适用于原厂 BL，已装 Next BL 请勿刷入。[旧版 v0.2.2 经典手册](https://jasonbroker.github.io/LBDZ-300w/manual.html)供对照。
2. 只用屏幕和有线 BQ40Z80 无需蓝牙。需要微信或蓝牙保护板时，任选 CH582F 或 ESP32-C3，按[模块选购](bluetooth.md#parts)、[接线](bluetooth.md#wiring)和[选择保护板](bluetooth.md#pair)操作。
3. [连接微信](bluetooth.md#phone)看电量、端口和电芯。首次在手机上调节 USB 前，先在机身[确认配对码](bluetooth.md#control)。

## 按问题查找

| 想做什么 | 从这里开始 |
| --- | --- |
| 分清充电器输入、电池充电和端口输出 | [实时流向](dashboard.md#现在谁给谁供电) |
| 查看各口累计用电或估算电池容量 | [端口流水](dashboard.md#端口流水和电池统计) · [容量学习](dashboard.md#容量学习) |
| 恢复自动限流、排查双口停充 | [恢复自动](dashboard.md#端口限流怎么恢复自动) · [停充记录](dual-input.md) |
| 切换第三方保护板 | [锂安参数与保护记录](bluetooth.md#lian) · [蚂蚁 BLE 只读范围](ant-ble.md) |
| 手机连不上，或找不到升级按钮 | [微信小程序](../wechat/README.md) · [按模块选择升级方式](bluetooth.md#ota) |

## 开发与维护

`v0.3.0-beta` 持续开发。复现某次发布时，使用[对应的版本标签](https://github.com/Jasonbroker/solis-300w/tags)，例如 `v0.3.1-beta.1`。设备显示的 `+104` 是主板构建号，小程序和蓝牙模块单独编号。

[SW6306 控制项](sw6306.md) · [Next BL 开发指南](dev-loader.md) · [CH582 分区更新](ch582-iap.md) · [ESP32-C3 构建](../firmware/esp32c3/README.md) · [历史工程记录](engineering.md)
