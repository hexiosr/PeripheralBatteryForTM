#pragma once
// ============================================================
// DeviceDisplay.h —— 任务栏自绘的数据模型 + 罗技电压显示刻度
// 只含数据与纯计算，不依赖 GDI/GDI+，Plugin 和绘制层都能轻量包含。
// ============================================================
#include "PluginConfig.h"
#include <string>

// 单个设备的显示状态（由插件主类在 UI 线程更新）
struct DeviceDisplay
{
    std::wstring name;          // 前缀名（玩家可自定义，故用 wstring 持有）
    int  percent = -1;          // 电量百分比；-1 = 暂无读数 / 未连接
    int  millivolt = 0;         // 电压（mV）：只报电压的设备用它决定文字颜色
    std::wstring value_text;    // 非空时替代圆环显示该文本（如 "1.35V"）
    bool charging = false;      // 充电中（环内画 ⚡，不显示数字）
    DeviceStyle style;          // 该设备自己的外观（阈值 / 配色 / 缩放 / 文案）
};

// ---- 罗技电压设备的显示刻度 ----
// 罗技的电压采样点在内部防反接二极管之后，比电池标称低约 0.15 V：
// 新碱性 AA 空载 1.55 V，设备只报 1.35 V。显示时补回来，
// 补偿后按「满电 1.50 V / 耗尽 1.15 V」线性换算成百分比。
constexpr int kVoltOffsetMv = 150;
constexpr int kVoltFullMv = 1500;
constexpr int kVoltEmptyMv = 1150;

inline int VoltShownMv(int raw) { return raw + kVoltOffsetMv; }

inline int VoltPercentOf(int shown_mv)
{
    if (shown_mv >= kVoltFullMv)
        return 100;
    if (shown_mv <= kVoltEmptyMv)
        return 0;
    return (shown_mv - kVoltEmptyMv) * 100 / (kVoltFullMv - kVoltEmptyMv);
}

