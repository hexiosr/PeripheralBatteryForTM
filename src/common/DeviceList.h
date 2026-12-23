#pragma once
// ============================================================
// DeviceList.h —— 设备清单（唯一需要手工维护的地方）
// 新增一台设备：
//   1) 实现对应的 Device（协议）+ Reader（线程，继承 BatteryReader）
//   2) 在本文件把 kDeviceCount +1，并补 kDefaultOrder / kDefaultDeviceNames / kDeviceMeta
//   3) Plugin 的 m_readers 补一个成员，并在 Plugin.cpp 构造函数里填表
// 数组一律不写死长度：数量与 kDeviceCount 不一致会在这里直接编译失败，
// 不会再出现「只改常量、别处还是 4」的静默越界。
// ============================================================

constexpr int kDeviceCount = 5;

// 默认显示顺序（设备索引）：索引本身即按默认显示名字母序排列
constexpr int kDefaultOrder[] = { 0, 1, 2, 3, 4 };

// 默认显示名（与设备索引一一对应，玩家可在“显示设置”里改）
// 索引 2 与 4 是两只迈从鼠标（A5 Ultra 走经典协议、K5 Ultra 走 0x4D 新协议），
// 各自一条任务栏条目；只插一只时另一只显示 --，可在设置里取消勾选。
constexpr const wchar_t* kDefaultDeviceNames[] = {
    L"DualSense", L"GAMESIR G7 Pro", L"MCHOSE A5 Ultra", L"MCHOSE G87", L"MCHOSE K5 Ultra"
};

// 默认勾选状态：只默认显示 DS5，其余设备默认不勾选
constexpr bool kDefaultShow[] = { true, false, false, false, false };

static_assert(sizeof(kDefaultOrder) / sizeof(kDefaultOrder[0]) == kDeviceCount,
              "DeviceList.h: kDefaultOrder 的项数与 kDeviceCount 不一致");
static_assert(sizeof(kDefaultDeviceNames) / sizeof(kDefaultDeviceNames[0]) == kDeviceCount,
              "DeviceList.h: kDefaultDeviceNames 的项数与 kDeviceCount 不一致");
static_assert(sizeof(kDefaultShow) / sizeof(kDefaultShow[0]) == kDeviceCount,
              "DeviceList.h: kDefaultShow 的项数与 kDeviceCount 不一致");

// 悬停提示的设备图标前缀（GDI 字体链接渲染为单色符号；
// emoji 为 UTF-16 代理对，\u 转义不允许代理区字符，须用 \x 逐值书写）
constexpr const wchar_t* kTipIconKb  = L"\u2328 ";       // ⌨
constexpr const wchar_t* kTipIconMs  = L"\xD83D\xDDB1 "; // 🖱
constexpr const wchar_t* kTipIconPad = L"\xD83C\xDFAE "; // 🎮

// 设备元数据（顺序 = 设备索引）：悬停图标 + 是否只有粗档读数。
// G7 Pro 只能读到 4 档（0/33/66/100），任务栏用 ▮▯ 电池图标而不是百分比。
struct DeviceMeta
{
    const wchar_t* tip_icon;
    bool bars_only;
};

const DeviceMeta kDeviceMeta[] = {
    { kTipIconPad, false }, // 0 DS5
    { kTipIconPad, true  }, // 1 GAMESIR G7 Pro
    { kTipIconMs,  false }, // 2 MCHOSE A5 Ultra
    { kTipIconKb,  false }, // 3 MCHOSE G87
    { kTipIconMs,  false }, // 4 MCHOSE K5 Ultra
};

static_assert(sizeof(kDeviceMeta) / sizeof(kDeviceMeta[0]) == kDeviceCount,
              "DeviceList.h: kDeviceMeta 的项数与 kDeviceCount 不一致");
