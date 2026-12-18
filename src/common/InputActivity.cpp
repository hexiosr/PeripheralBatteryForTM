#include "InputActivity.h"

bool inputact::AnyKeyDown()
{
    // 全量扫描约 250 个虚拟键码本身不贵，但每 80ms 一轮、一天下来是几百万次调用。
    // 先用 GetLastInputInfo 粗筛：整个会话最近一次输入（键或鼠标）没有变化时，
    // 不可能有新的按键，直接返回 false —— 真正闲着的机器上每轮只剩一次极轻的查询。
    static DWORD s_last_input_tick = 0;
    LASTINPUTINFO li{};
    li.cbSize = sizeof(li);
    if (GetLastInputInfo(&li))
    {
        if (li.dwTime == s_last_input_tick)
            return false;
        s_last_input_tick = li.dwTime;
    }

    // 跳过鼠标键（0x01..0x07），只扫键盘键
    for (int vk = 0x08; vk <= 0xFE; ++vk)
    {
        if (GetAsyncKeyState(vk) & 0x8000)
            return true;
    }
    return false;
}

bool inputact::MouseMovedOrClicked(POINT& last_pos)
{
    POINT pt{};
    GetCursorPos(&pt);
    const bool moved = (pt.x != last_pos.x || pt.y != last_pos.y);
    last_pos = pt;

    static const int keys[] = { VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2 };
    for (int k : keys)
    {
        if (GetAsyncKeyState(k) & 0x8000)
            return true;
    }
    return moved;
}

bool inputact::CursorMoved(POINT& last_pos)
{
    POINT pt{};
    GetCursorPos(&pt);
    const bool moved = (pt.x != last_pos.x || pt.y != last_pos.y);
    last_pos = pt;
    return moved;
}
