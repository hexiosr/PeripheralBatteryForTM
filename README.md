# 外设电量显示（PeripheralBattery）

[TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) 插件，在任务栏显示无线键盘、鼠标、手柄的剩余电量。

![任务栏显示效果](docs/taskbar-real.png)

## 支持设备

| 设备 | 接口 | 电量来源 | 刷新 |
| --- | --- | --- | --- |
| 迈从 G87 键盘 | HID `VID_41E4`，Usage Page `0xFF02`，Report `0x13` | 查询响应 `[5]` 电量、`[6] & 0x10` 充电；亦接收 `0x0A` 推送 | 首次/唤醒各查一次，使用中每 5 秒 |
| 迈从 A5 Ultra 鼠标 | HID `VID_3837 / PID_100C`，Usage Page `0xFF01` | Feature `0x11`：`[11]` 电量、`[12] & 0x01` 充电 | 同上（唤醒判定 120 秒） |
| 迈从 K5 Ultra 鼠标 | HID `VID_3837 / PID_1018`，Usage Page `0xFF01`，Report `0x4D` | 命令 `0x0900` 应答：`[20]` 电量、`[19]` 充电码 | 同上（唤醒判定 120 秒） |
| GameSir G7 Pro 手柄 | `\\.\XboxGIP`，只读 | Status 消息：4 档（0/33/66/100），`bit4` 充电 | 不查询；90 秒无消息视为断开 |
| PS5 DualSense 手柄 | HID `VID_054C / PID_0CE6`（Edge `0x0DF2`），需 [DS5Dongle](https://github.com/awalol/DS5Dongle) | Input Report `0x01` 的 `byte[53]`，0~10 档换算为 5%~100%，高 4 位充电状态 | 每 2 秒查在位，在位每 60 秒读一次 |

键鼠无周期轮询：启动后首次、闲置后首次操作各读一次，使用中每 5 秒一次（最小间隔 2 秒）；读失败保留最后读数。A5 Ultra 与 K5 Ultra 可同时接入，各占一条显示。

## 显示

圆环按电量描弧，数字在环内。默认 ≥50% 绿、20%~49% 黄、<20% 红；充电时环内显示 ⚡；未连接不画环、只显示 `--`。跟随任务栏深浅色与系统缩放，双行任务栏自动切换为紧凑布局。双击电量区域打开显示设置。示意图由绘制代码渲染，实际以任务栏字体与 DPI 为准。

![深色任务栏](docs/states-dark.png)
![浅色任务栏](docs/states-light.png)

## 显示设置

![显示设置](docs/display-settings.png)

- 左侧：勾选是否显示、上移 / 下移排序、重命名（点「重命名」后变为「确认 / 取消」，失焦自动保存）、恢复默认。
- 右侧：按设备独立的「外观」（分界阈值、缩放、配色、百分号、无数据文本）与「刷新策略」。
- 底部：全局的设备间距、左右边距、分隔线、双击打开显示设置。

0.1.5 默认只勾选 DS5。配置存于 TrafficMonitor 插件配置目录的 `PeripheralBattery.ini`。

## 安装

从 [Releases](https://github.com/hexiosr/PeripheralBatteryForTM/releases/latest) 下载 `PeripheralBattery.dll`，退出 TrafficMonitor 后放入其 `plugins` 目录，重启并启用插件。仅提供 x64 版本。

从 0.1.4 及更早版本升级时，设备索引已重排，旧 `PeripheralBattery.ini` 会错位，建议删除旧配置或点「恢复默认」。

## 构建

安装 Visual Studio「使用 C++ 的桌面开发」工作负载（含 Windows SDK），在根目录运行 `build.bat`，产物在 `out\PeripheralBattery.dll`。仅支持 MSVC 构建。

## 更新日志

### 0.1.5

- 移除罗技 2.4G 鼠标支持及相关电压显示、电压分界配置
- 设备实现整理到 `src/devices/`，目录按型号命名（g87 / a5_ultra / k5_ultra / g7_pro / ds5）
- 设备索引按默认名称字母序重排：0 DS5、1 GAMESIR G7 Pro、2 MCHOSE A5 Ultra、3 MCHOSE G87、4 MCHOSE K5 Ultra
- 默认只勾选 DS5；默认设备名增加品牌前缀
- 新增：双击任务栏电量区域打开显示设置（可在「全局布局」中关闭）
- 显示设置：设备列表按名称宽度自适应；右侧详情卡片随窗口拉伸铺满；重命名改为「确认 / 取消」并支持失焦保存
- 注意：设备索引已变化，旧版 `PeripheralBattery.ini` 的勾选、排序与外观配置会对应到不同设备，建议删除或点「恢复默认」

### 0.1.4

- 重构：拆分 `Plugin.cpp` 为调度核心、显示合成、设置对话框；绘图实现与声明分离
- 统一 HID 枚举、活动检测与重叠 I/O 工具，消除重复代码
- 修复超时/取消路径未等待异步 I/O 完成就返回的潜在崩溃隐患
- 刷新策略配置改为表驱动加载、保存与校验；无需取消的异步 I/O 改为单次等待

### 0.1.3

- 性能：字体按「字体族 + 字号 + 字重」缓存，不再每帧创建/销毁（量宽度 291 → 57 µs，绘制 582 → 340 µs）
- 环内数字字号测量结果按「字体 + 内孔直径」缓存

### 0.1.2

- 修复偶发崩溃：绘制线程与刷新线程并发访问显示状态，读到写入中的字符串导致 `wcslen(nullptr)`
- 显示状态改为加锁发布、加锁取副本

### 0.1.1

- 支持迈从 K5 Ultra 2.4G 鼠标（`VID_3837 / PID_1018`，`0x4D` 协议）；与 A5 Ultra 可同时接入
- 高电量分界默认值 60% → 50%

### 0.1.0

- 首个版本：G87 键盘、A5 Ultra 鼠标、G7 Pro 与 DualSense 手柄

## 许可

MIT
