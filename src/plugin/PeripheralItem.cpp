#include "PeripheralItem.h"
#include "Plugin.h"
#include "BatteryDraw.h"
#include <string>

// ============================================================
// 线程约定（2026-12 崩溃修复）
// TrafficMonitor 用两个不同的线程碰这个插件：一个定时调用 DataRequired 刷新数据，
// 另一个在绘制/量宽度时调这里的接口。原先这里把 m_value_text 等内部 std::wstring
// 的 c_str() 直接交给宿主，刷新线程同一时刻正在重写同一个字符串——一次赋值是
// "先释放旧缓冲、再分配新缓冲"，读方撞进中间态就拿到空指针，随后 wcslen(nullptr)
// 崩在 ucrtbase 里（error.log 里那串 Unknown Function 就是这条路径）。
// 现在：每次调用都向 Plugin 取一份加锁副本，存进本线程的缓冲再返回指针，
// 副本有效到本线程下一次调用为止，既不与刷新线程共享，也不会被它释放。
// ============================================================

namespace {

std::wstring& TlsValue()
{
    static thread_local std::wstring s;
    return s;
}

} // namespace

const wchar_t* PeripheralItem::GetItemName() const
{
    return L"外设电量显示";
}

const wchar_t* PeripheralItem::GetItemId() const
{
    return L"peripheralBattery";
}

const wchar_t* PeripheralItem::GetItemLableText() const
{
    return L"";
}

const wchar_t* PeripheralItem::GetItemValueText() const
{
    std::wstring& buf = TlsValue();
    buf = Plugin::Instance().ValueTextCopy();
    return buf.c_str();
}

const wchar_t* PeripheralItem::GetItemValueSampleText() const
{
    std::wstring& buf = TlsValue();
    buf = Plugin::Instance().SampleTextCopy();
    return buf.c_str();
}

bool PeripheralItem::IsCustomDraw() const
{
    return true; // 自绘：电量圆环 + 电量配色 + 短分隔线，纯字符文本无法实现
}

int PeripheralItem::GetItemWidth() const
{
    // 96 DPI 基准宽度（主程序会按系统 DPI 放大）
    HDC hdc = CreateCompatibleDC(nullptr);
    if (!hdc)
        return 0;
    HFONT font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    HGDIOBJ old = SelectObject(hdc, font);
    const int w = GetItemWidthEx(hdc);
    SelectObject(hdc, old);
    DeleteDC(hdc);
    return w;
}

int PeripheralItem::GetItemWidthEx(void* hDC) const
{
    // 实际 hDC 下的精确宽度（主程序不缩放）
    const std::shared_ptr<const DisplaySnapshot> snap = Plugin::Instance().GetDisplaySnapshot();
    const LayoutConfig lay = PluginConfig::Instance().Layout();
    if (!snap)
        return 0;
    if (snap->placeholder)
        return batdraw::PlaceholderWidth((HDC)hDC, snap->value_text.c_str(), lay);
    if (snap->display_count <= 0)
        return 0;
    return batdraw::LayoutWidth((HDC)hDC, snap->display, snap->display_count, lay);
}

void PeripheralItem::DrawItem(void* hDC, int x, int y, int w, int h, bool dark_mode)
{
    const std::shared_ptr<const DisplaySnapshot> snap = Plugin::Instance().GetDisplaySnapshot();
    const LayoutConfig lay = PluginConfig::Instance().Layout();
    if (!snap)
        return;
    m_k5_left = m_k5_right = m_k5_top = m_k5_bottom = 0;
    if (snap->placeholder)
    {
        batdraw::DrawPlaceholder((HDC)hDC, x, y, w, h, dark_mode, snap->value_text.c_str(), lay);
        return;
    }
    if (snap->display_count <= 0)
        return;

    // 记下 K5 Ultra 段的命中矩形（与下面 DrawSegments 同一套测量）。
    // OnMouseEvent 的坐标是宿主窗口客户坐标，DrawItem 的 x/y 也是。
    batdraw::SegBound bounds[kDeviceCount];
    const int nb = batdraw::LayoutSegmentBounds((HDC)hDC, snap->display, snap->display_count, lay,
                                                h, bounds, kDeviceCount);
    for (int i = 0; i < nb; ++i)
    {
        if (snap->display[i].dev == 4)
        {
            m_k5_left = x + bounds[i].left;
            m_k5_right = m_k5_left + bounds[i].width;
            m_k5_top = y;
            m_k5_bottom = y + h;
            break;
        }
    }

    batdraw::DrawSegments((HDC)hDC, x, y, h, dark_mode, snap->display, snap->display_count, lay);
}

bool PeripheralItem::HitK5(int x, int y) const
{
    return m_k5_right > m_k5_left && x >= m_k5_left && x < m_k5_right &&
           y >= m_k5_top && y < m_k5_bottom;
}

void PeripheralItem::ShowK5BoardMenu(void* hWnd)
{
    const int current = Plugin::Instance().K5BoardIndex();
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return;

    for (int i = 0; i < 3; ++i)
    {
        std::wstring text = std::to_wstring(i + 1) + L". " + Plugin::Instance().K5BoardLabel(i);
        AppendMenuW(menu, MF_STRING | (i == current ? MF_CHECKED : 0), 1000 + i, text.c_str());
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 2000, L"下一套（循环切换）");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 3000, L"显示设置…");

    POINT pt{};
    GetCursorPos(&pt);
    HWND hwnd = (HWND)hWnd;
    SetForegroundWindow(hwnd);
    const int cmd = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, hwnd, nullptr);
    if (cmd >= 1000 && cmd <= 1002)
        Plugin::Instance().RequestK5BoardSelect(cmd - 1000);
    else if (cmd == 2000)
        Plugin::Instance().RequestK5BoardCycle();
    else if (cmd == 3000)
        Plugin::Instance().ShowOptionsDialog(hWnd);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

int PeripheralItem::OnMouseEvent(MouseEventType type, int x, int y, void* hWnd, int flag)
{
    // K5 Ultra 电量段是板载配置的快捷开关：
    //   双击 / 滚轮：循环下一套；右键：菜单直接选 1/2/3。
    // 其它区域双击：按全局设置打开「显示设置」。
    // 返回非 0 表示事件已处理，宿主不再做默认响应（如切换任务栏条目等）。
    if (HitK5(x, y))
    {
        if (type == MT_DBCLICKED || type == MT_WHEEL_UP || type == MT_WHEEL_DOWN)
        {
            Plugin::Instance().RequestK5BoardCycle();
            return 1;
        }
        if (type == MT_RCLICKED)
        {
            ShowK5BoardMenu(hWnd);
            return 1;
        }
    }
    if (type == MT_DBCLICKED && PluginConfig::Instance().Layout().dblclick_open)
    {
        Plugin::Instance().ShowOptionsDialog(hWnd);
        return 1;
    }
    return 0;
}
