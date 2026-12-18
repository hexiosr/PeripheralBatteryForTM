#pragma once
// ============================================================
// HidUtil.h —— HID 设备接口枚举（SetupAPI 的公共封装）
//
// 各设备的 Open()/Find*Path() 原来各写一份 SetupDi 枚举循环，逐字重复。
// 这里只负责枚举当前在位的 HID 接口并回调；设备特征（VID/PID/UsagePage）
// 的判断仍由各自 Device 的 OpenPath 完成，行为不变。
// ============================================================
#include <functional>

namespace hidutil {

// 枚举当前在位的 HID 设备接口。visitor 收到接口路径，返回 true 表示已找到
// 目标设备并停止枚举。函数返回 visitor 是否要求了停止。
bool VisitInterfaces(const std::function<bool(const wchar_t* path)>& visitor);

} // namespace hidutil
