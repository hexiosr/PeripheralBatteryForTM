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

设置界面采用液态玻璃风格，支持「跟随系统 / 浅色 / 深色」三档主题。

![显示设置](docs/display-settings.png)


## K5 Ultra 板载配置快捷切换

任务栏上的 K5 Ultra 电量段会带上当前板载配置的名称，例如 `K5 Ultra [日常]`。

![K5 Ultra 板载配置](docs/board-config.png)



## 安装

从 [Releases](https://github.com/hexiosr/PeripheralBatteryForTM/releases/latest) 下载 `PeripheralBattery.dll`，退出 TrafficMonitor 后放入其 `plugins` 目录，重启并启用插件。


## 构建

安装 Visual Studio「使用 C++ 的桌面开发」工作负载（含 Windows SDK），在根目录运行 `build.bat`，产物在 `out\PeripheralBattery.dll`。

## 许可

MIT
