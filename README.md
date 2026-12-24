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

- 左侧设备列表可逐台开启 / 关闭任务栏显示；上移 / 下移调整顺序，「恢复默认排序」只重置顺序，不改变勾选、名称和其他设置。
- 「外观」页调整当前设备的阈值与尺寸、电量配色、电量数值以及无数据时的显示文本。
- 「刷新策略」页调整当前设备的休眠判定、使用判定、刷新间隔和最短查询间隔。
- 选中 K5 Ultra 时会多出「板载配置」页，用于切换三套板载配置。

## K5 Ultra 板载配置快捷切换

任务栏上的 K5 Ultra 电量段会带上当前板载配置的名称，例如 `K5 Ultra [日常]`。

![K5 Ultra 板载配置](docs/board-config.png)

- 打开这个插件的**显示设置**，选中 K5 Ultra 后，在「刷新策略」后面会多出
  **板载配置**页；三套配置分别用蓝、紫、翠绿编号徽标区分，各有一个开关，一次只能开启一套，
  打开另一个开关即可切换（点击后开关立即响应，真正的切换在后台完成）；当前生效项由
  开关状态和「当前生效」副标题标识；
- **双击任务栏上的 K5 Ultra 电量段**：循环切换到下一套板载；
- 板载配置页还有一个「双击 K5 Ultra 电量段切换板载」开关，默认开启；
  关闭后双击 K5 Ultra 段不再切换，而是按底部「双击打开显示设置」的设置处理；
- 悬停提示里会显示当前板载。

板载配置页只在 K5 Ultra 下出现，其它设备段的行为不变。板载索引来自鼠标的 `0x0002` 应答，
切换用 `0x0906`（1 字节索引），名称用 `0x0905` 读取；启动时读一次，之后只在切换板载和
进入板载配置页时重读。切换由插件后台线程发送 HID 命令，
不需要打开 M HUB 网页驱动。


## 安装

从 [Releases](https://github.com/hexiosr/PeripheralBatteryForTM/releases/latest) 下载 `PeripheralBattery.dll`，退出 TrafficMonitor 后放入其 `plugins` 目录，重启并启用插件。仅提供 x64 版本。


## 构建

安装 Visual Studio「使用 C++ 的桌面开发」工作负载（含 Windows SDK），在根目录运行 `build.bat`，产物在 `out\PeripheralBattery.dll`。

## 许可

MIT
