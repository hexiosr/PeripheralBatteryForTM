#pragma once
// ============================================================
// BatteryDraw.h —— 任务栏外设电量绘制（GDI + GDI+ 圆环）
// 一段 = 名称: [电量圆环(内含百分比/充电图标)]，设备间用短弱化分隔线；
//  - 圆环用 GDI+ 抗锯齿绘制（连续曲率，无锯齿），按比例顺时针描弧
//  - 外观来自每台设备自己的 DeviceStyle；间距 / 边距 / 分隔线来自 LayoutConfig
//  - 百分比加粗画在圆环内孔中央；充电时环内改画 ⚡
//  - 无读数 / 未连接 → 不画圆环，只显示该设备的 no_read 文本
//  - 双行任务栏时圆环收缩，百分比改画在环右侧
// 实现集中在 BatteryDraw.cpp，内部度量/缓存细节不再暴露给其他翻译单元。
// ============================================================
#include "DeviceDisplay.h"
#include <windows.h>

namespace batdraw {

// 全部取消勾选时的占位项宽度
int PlaceholderWidth(HDC hdc, const wchar_t* text, const LayoutConfig& lay);

// 全部取消勾选时绘制占位文案（保留任务栏点击区域）
void DrawPlaceholder(HDC dc, int x, int y, int w, int h, bool dark,
                     const wchar_t* text, const LayoutConfig& lay);

// 整个显示项的宽度（与 DrawSegments 的布局完全一致）
int LayoutWidth(HDC hdc, const DeviceDisplay* list, int n, const LayoutConfig& lay);

// 每段（设备）在显示项内的横向位置（相对显示项左边缘），给点击命中测试用。
// 与 DrawSegments 完全同一套测量：先 pad_lr，再逐段 sep_w + MeasureSeg.total。
struct SegBound
{
    int left = 0;
    int width = 0;
};
int LayoutSegmentBounds(HDC hdc, const DeviceDisplay* list, int n, const LayoutConfig& lay,
                        int avail_h, SegBound* out, int max_out);

// 绘制整个显示项：竖排居中，设备间短弱化分隔线
void DrawSegments(HDC dc, int x, int y, int h, bool dark,
                  const DeviceDisplay* list, int n, const LayoutConfig& lay);

} // namespace batdraw
