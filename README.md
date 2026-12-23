# 外设电量显示（PeripheralBattery）

基于[TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) 的一个插件，在任务栏显示无线键盘、鼠标、手柄的剩余电量。

## 支持设备

| 设备 | 接口 | 电量来源 | 刷新 |
| --- | --- | --- | --- |
| 迈从 G87 键盘 | HID `VID_41E4`，Usage Page `0xFF02`，Report `0x13` | 查询响应 `[5]` 电量、`[6] & 0x10` 充电；亦接收 `0x0A` 推送 | 首次/唤醒各查一次，使用中每 5 秒 |
| 迈从 A5 Ultra 鼠标 | HID `VID_3837 / PID_100C`，Usage Page `0xFF01` | Feature `0x11`：`[11]` 电量、`[12] & 0x01` 充电 | 同上（唤醒判定 120 秒） |
| 迈从 K5 Ultra 鼠标 | HID `VID_3837 / PID_1018`，Usage Page `0xFF01`，Report `0x4D` | 命令 `0x0900` 应答：`[20]` 电量、`[19]` 充电码 | 同上（唤醒判定 120 秒） |
| GameSir G7 Pro 手柄 | `\\.\XboxGIP`，只读 | Status 消息：4 档（0/33/66/100），`bit4` 充电 | 不查询；90 秒无消息视为断开 |
| PS5 DualSense 手柄 | HID `VID_054C / PID_0CE6`（Edge `0x0DF2`），需 [DS5Dongle](https://github.com/awalol/DS5Dongle) | Input Report `0x01` 的 `byte[53]`，0~10 档换算为 5%~100%，高 4 位充电状态 | 每 2 秒查在位，在位每 60 秒读一次 |


## 显示

![深色任务栏](docs/states-dark.png)
![浅色任务栏](docs/states-light.png)

## 显示设置

![显示设置](docs/display-settings.png)

## K5 Ultra 板载配置快捷切换

任务栏上的 K5 Ultra 电量段会带上当前板载配置的名称，例如 `K5 Ultra [日常]`。

- 打开这个插件的**显示设置**，选中 K5 Ultra 后，在「刷新策略」后面会多出
  **板载配置**页；三套配置各有一个开关，一次只能开启一套，打开另一个开关即可切换；
- **双击任务栏上的 K5 Ultra 电量段**：循环切换到下一套板载；
- 板载配置页还有一个「双击 K5 Ultra 电量段切换板载」开关，默认开启；
  关闭后双击 K5 Ultra 段不再切换，而是按底部「双击打开显示设置」的设置处理；
- 悬停提示里会显示当前板载。

板载配置页只在 K5 Ultra 下出现，其它设备段的行为不变。板载索引来自鼠标的 `0x0002` 应答，
切换用 `0x0906`（1 字节索引），名称用 `0x0905` 读取；进入板载页、切换板载或从网页驱动
切回设置窗口时会重读名称，使用中也约每 15 秒重读一次，改名会同步过来。切换由插件后台线程发送 HID 命令，
不需要打开 M HUB 网页驱动。


## 安装

从 [Releases](https://github.com/hexiosr/PeripheralBatteryForTM/releases/latest) 下载 `PeripheralBattery.dll`，退出 TrafficMonitor 后放入其 `plugins` 目录，重启并启用插件。仅提供 x64 版本。


## 构建

安装 Visual Studio「使用 C++ 的桌面开发」工作负载（含 Windows SDK），在根目录运行 `build.bat`，产物在 `out\PeripheralBattery.dll`。

## 许可

MIT
