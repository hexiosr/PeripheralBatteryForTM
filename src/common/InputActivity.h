#pragma once
// ============================================================
// InputActivity.h —— 全局键鼠活动检测（纯 Windows API，零 HID 写入）
//
// 键盘 / A5 Ultra / K5 Ultra / 罗技 Reader 都需要"用户是否刚操作过"，
// 但各自只关心不同维度。这里集中实现，避免同一段检测代码在多个
// Reader 里各维护一份（尤其是按键全量扫描与 GetLastInputInfo 粗筛）。
// ============================================================
#include <windows.h>

namespace inputact {

// 是否有任意键盘键被按下。先用 GetLastInputInfo 粗筛，避免闲置时
// 每 80ms 全量扫描约 250 个虚拟键码。
bool AnyKeyDown();

// 光标是否移动过，或任意鼠标键当前按下；last_pos 为调用方的上次位置缓存。
bool MouseMovedOrClicked(POINT& last_pos);

// 只判断光标是否移动（罗技接收器只在活动后的窗口内应答）。
bool CursorMoved(POINT& last_pos);

} // namespace inputact
