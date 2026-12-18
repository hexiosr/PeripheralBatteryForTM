#include "PeripheralItem.h"
#include "Plugin.h"
#include "BatteryDraw.h"
#include <string>
#include <vector>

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

// 每线程复用的显示副本：绘制频率高，避免每帧重新分配
std::vector<DeviceDisplay>& TlsDisplay()
{
    static thread_local std::vector<DeviceDisplay> v;
    return v;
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
    Plugin& p = Plugin::Instance();
    const LayoutConfig lay = PluginConfig::Instance().Layout();
    if (p.Placeholder())
    {
        std::wstring& buf = TlsValue();
        buf = p.ValueTextCopy();
        return batdraw::PlaceholderWidth((HDC)hDC, buf.c_str(), lay);
    }
    std::vector<DeviceDisplay>& list = TlsDisplay();
    p.CopyDisplay(list);
    if (list.empty())
        return 0;
    return batdraw::LayoutWidth((HDC)hDC, list.data(), (int)list.size(), lay);
}

void PeripheralItem::DrawItem(void* hDC, int x, int y, int w, int h, bool dark_mode)
{
    Plugin& p = Plugin::Instance();
    const LayoutConfig lay = PluginConfig::Instance().Layout();
    if (p.Placeholder())
    {
        std::wstring& buf = TlsValue();
        buf = p.ValueTextCopy();
        batdraw::DrawPlaceholder((HDC)hDC, x, y, w, h, dark_mode, buf.c_str(), lay);
        return;
    }
    std::vector<DeviceDisplay>& list = TlsDisplay();
    p.CopyDisplay(list);
    if (list.empty())
        return;
    batdraw::DrawSegments((HDC)hDC, x, y, h, dark_mode, list.data(), (int)list.size(), lay);
}

int PeripheralItem::OnMouseEvent(MouseEventType type, int x, int y, void* hWnd, int flag)
{
    // 双击任务栏电量区域：按全局设置决定是否打开「显示设置」对话框。
    // 返回非 0 表示事件已处理，宿主不再做默认响应（如切换任务栏条目等）。
    if (type == MT_DBCLICKED && PluginConfig::Instance().Layout().dblclick_open)
    {
        Plugin::Instance().ShowOptionsDialog(hWnd);
        return 1;
    }
    return 0;
}
