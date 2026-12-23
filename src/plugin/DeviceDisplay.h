#pragma once
// ============================================================
// DeviceDisplay.h —— 任务栏自绘的数据模型
// 只含数据与纯计算，不依赖 GDI/GDI+，Plugin 和绘制层都能轻量包含。
// ============================================================
#include "PluginConfig.h"
#include <string>

// 单个设备的显示状态（由插件主类在 UI 线程更新）
struct DeviceDisplay
{
    int  dev = -1;              // 设备索引（kDeviceCount 范围）；命中测试用
    std::wstring name;          // 前缀名（玩家可自定义，故用 wstring 持有）
    int  percent = -1;          // 电量百分比；-1 = 暂无读数 / 未连接
    bool charging = false;      // 充电中（环内画 ⚡，不显示数字）
    DeviceStyle style;          // 该设备自己的外观（阈值 / 配色 / 缩放 / 文案）
};
