# PeripheralBattery

基于[TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) 插件：在任务栏显示无线键盘、鼠标、手柄的剩余电量。

![任务栏显示效果](docs/taskbar-real.png)

## 支持设备

| 设备 | 通道 | 电量来源 | 刷新策略 |
| --- | --- | --- | --- |
| 迈从（MCHOSE）G87 2.4G 键盘 | HID `VID_41E4`，0x13 协议帧 | 响应 `[5]`，充电位 `[6] & 0x10` | 闲置后再操作时查一次，使用中每 5 秒一次，闲置即停并保留最后读数 |
| 迈从（MCHOSE）A5 Ultra 2.4G 鼠标 | HID `VID_3837 / PID_100C`，UsagePage `0xFF01` | `GetFeature(0x11)` 的 `[11]`，充电位 `[12]` | 同上 |
| 迈从（MCHOSE）K5 Ultra 2.4G 鼠标 | HID `VID_3837 / PID_1018`，UsagePage `0xFF01`，报告 `0x4D` | 输入报告 `[20]`，充电码 `[19]`（1 充电 / 2 充满） | 首次与唤醒时各查一次，使用中每 5 秒一次；鼠标休眠时设备回忙帧，保留最后读数 |
| 盖世小鸡（GameSir）G7 Pro 手柄 | `\\.\XboxGIP` 总线，只读旁观 | Status 消息，低 2 位为 4 档，bit4 为充电 | 不发查询；90 秒无消息视为断开 |
| PS5 DualSense 手柄 | USB HID `VID_054C / PID_0CE6`（需 [DS5Dongle](https://github.com/awalol/DS5Dongle) 桥接） | Input Report `0x01` 的 `byte[53]`，低 4 位档位 0~10，高 4 位充电状态 | 每 2 秒枚举在位状态，在位时每 60 秒读一次 |
| 罗技（Logitech）2.4G 鼠标 | 接收器 `VID_046D`，HID++ 2.0 `BATTERY_VOLTAGE` | 电压毫伏；采样点在内部二极管后，显示时补 0.15 V | 每 2 秒查一次；鼠标休眠时接收器不回包，保留上次读数 |

G7 Pro 只有 4 档，精确值走未公开的私有协议。罗技只报电压，设置里可选显示电压或电量环（百分比）；分界分别按毫伏和百分比调。

两只迈从鼠标（A5 Ultra / K5 Ultra）可以同时插着：各占一条显示、各用各的刷新间隔，读取线程按接收器 PID 分流，不会都去抢枚举到的第一只。只插一只时另一只显示 `--`，在设置里取消勾选即可隐藏。

## 显示

圆环按电量描弧，数字在环内。默认 ≥50% 绿、20~49% 黄、<20% 红；充电时换成 ⚡；未连接则不画环、`--` 置灰。跟随深色 / 浅色任务栏与系统字体缩放。

![深色任务栏](docs/states-dark.png)
![浅色任务栏](docs/states-light.png)

## 设置

参数按设备独立可自定义。

![显示设置](docs/display-settings.png)

## 安装

从 [Releases](https://github.com/hexiosr/PeripheralBatteryForTM/releases/latest) 下载 `PeripheralBattery.dll`，放入 TrafficMonitor 的 `plugins` 目录，重启。

## 构建

用 Visual Studio 的「使用 C++ 的桌面开发」工作负载（含 Windows SDK），然后运行：

```
build.bat
```

产物在 `out\PeripheralBattery.dll`。

## 更新日志

### 0.1.4

- 重构：拆分 `Plugin.cpp` 为调度核心、显示合成、设置对话框三个部分；绘图实现与公开声明分离
- 统一 HID 设备枚举、键鼠活动检测与重叠 I/O 工具，消除各设备间的重复代码
- 修复超时/取消路径中未等待异步 I/O 完成就返回的潜在崩溃隐患
- 刷新策略配置改为表驱动加载、保存与校验；无取消需求的异步 I/O 改为单次等待
- 设备协议、配置格式、刷新节奏与界面行为保持不变

### 0.1.3

- 性能：字体改为按「字体族 + 字号 + 字重」缓存，不再每帧反复创建/删除 GDI 字体
  （量宽度 291 → 57 µs，绘制 582 → 340 µs，6 台设备全显示时；顺带消除了每帧几十个 GDI 句柄的反复申请）
- 环内数字的字号测量结果按「字体 + 内孔直径」缓存，同一帧内多台设备不再重复推算

### 0.1.2

- 修复偶发崩溃：宿主在绘制线程量宽度、插件在数据线程刷新显示时并发访问同一份状态，偶尔读到「写了一半」的字符串而崩溃（`ucrtbase!wcslen`，任务栏弹出错误框）
- 显示状态改为加锁发布 + 加锁取副本，宿主拿到的文本指针在本线程内始终有效

### 0.1.1

- 支持迈从 K5 Ultra 2.4G 鼠标（`VID_3837 / PID_1018`，新 `0x4D` 协议）；与 A5 Ultra 可同时插着，各占一条显示、各用各的刷新间隔
- 高电量分界默认值 60% → 50%

### 0.1.0

- 首个版本：G87 键盘、A5 Ultra 鼠标、G7 Pro / DualSense 手柄、罗技 2.4G 鼠标

## License

MIT
