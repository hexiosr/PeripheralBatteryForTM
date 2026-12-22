#pragma once
// ============================================================
// InputActivity.h —— 全局键鼠活动检测
//
// 优先在一个隐藏窗口里接收 Raw Input：事件驱动，不轮询 GetAsyncKeyState；
// 鼠标事件按 Raw Input 设备路径里的 VID/PID 区分 A5 Ultra / K5 Ultra，
// 避免两只鼠标互相把对方“唤醒”。Raw Input 不可用时回退到原来的轮询方式。
// ============================================================
#include <windows.h>

namespace inputact {

// 各 Reader 各自持有自己的轮询状态（token 用于判断 Raw Input 是否有新事件）
struct PollState
{
    unsigned long long token = 0;
    bool raw = false;
    int source = -1; // 当前使用的 Raw Input 序号（内部使用）
    POINT mouse_pos{};
};

enum class MouseSource
{
    A5Ultra,
    K5Ultra,
};

// 启动/停止进程内的 Raw Input 监听线程（由 Plugin 生命周期调用）。
// 启动失败不抛异常，之后 Poll* 自动走轮询回退。
bool StartRawInput();
void StopRawInput();
bool RawInputReady();

// 是否有新的键盘按键事件（Raw Input）或按键按下（回退轮询）。
bool PollKeyboard(PollState& state);

// 指定鼠标是否有新的移动/按键/滚轮事件（Raw Input），
// 回退时退化为“任意鼠标移动或点击”。
bool PollMouse(PollState& state, MouseSource source);

} // namespace inputact
