#include "Plugin.h"
#include "PluginConfig.h"
#include <windows.h>
#include <string>
#include <utility>
#include <vector>

// 显示状态：占位文案 + 锁 + 合成/发布（绘制线程只通过加锁副本访问）
// 全部取消勾选：条目不能真的消失，否则任务栏上没有点击区域，右键进不来设置
static const wchar_t* const kPlaceholderText = L"外设电量";
static const wchar_t* const kPlaceholderTip =
    L"所有设备都已关闭，电量暂不显示。\n右键打开「显示设置」重新开启。";

// 显示状态的短临界区：写侧 RefreshDisplay 发布、读侧各 Accessor 取副本
namespace {
struct DispLock
{
    SRWLOCK* lock;
    explicit DispLock(SRWLOCK& l) : lock(&l) { AcquireSRWLockExclusive(lock); }
    ~DispLock() { ReleaseSRWLockExclusive(lock); }
    DispLock(const DispLock&) = delete;
    DispLock& operator=(const DispLock&) = delete;
};
struct DispReadLock
{
    SRWLOCK* lock;
    explicit DispReadLock(SRWLOCK& l) : lock(&l) { AcquireSRWLockShared(lock); }
    ~DispReadLock() { ReleaseSRWLockShared(lock); }
    DispReadLock(const DispReadLock&) = delete;
    DispReadLock& operator=(const DispReadLock&) = delete;
};
} // namespace

// 板载配置显示名：设备里存的自定义名优先（空名时用「板载N」）
static std::wstring K5BoardShortName(const std::wstring names[3], int index)
{
    if (index < 0 || index > 2)
        return L"";
    if (!names[index].empty())
        return names[index];
    wchar_t buf[16];
    swprintf_s(buf, L"板载%d", index + 1);
    return buf;
}

void Plugin::RefreshDisplay()
{
    const TextConfig tc = PluginConfig::Instance().Text();
    const LayoutConfig layout = PluginConfig::Instance().Layout();
    auto next = std::make_shared<DisplaySnapshot>();
    next->value_text.clear();
    next->sample_text.clear();
    next->tooltip.clear();

    // 各设备快照与外观一次取齐（读取器内部加锁，UI 线程只拿副本）
    BatterySnapshot snaps[kDeviceCount];
    DeviceStyle styles[kDeviceCount];
    for (int d = 0; d < kDeviceCount; ++d)
    {
        snaps[d] = m_readers[d]->GetSnapshot();
        styles[d] = PluginConfig::Instance().Style(d);
    }
    const K5BoardState board = m_k5_reader.GetBoardState();

    // 组合显示一块，按选项设置的勾选与顺序过滤设备：
    // 文本、悬停提示、自绘数据三份输出都在这一轮里按同一顺序生成，不会错位。
    // 每个条目勾选即显示（含手柄）：已连接显示电量，未连接显示 --（与键鼠一致）。
    // 注意：这一轮只写尚未发布的 next 快照，最后一次性在锁内换 shared_ptr；
    // 绘制线程任何时刻看到的都是"上一份完整状态"，不会读到写了一半的字符串。
    std::wstring val;
    std::wstring tip;
    int count = 0;
    for (int i = 0; i < kDeviceCount; ++i)
    {
        const int dev = m_order[i];
        if (!m_show[dev])
            continue;

        const BatterySnapshot& s = snaps[dev];
        const bool live = s.has_device && s.online && s.valid;

        std::wstring txt;
        BuildValueText(s, txt, styles[dev].no_read, kDeviceMeta[dev].bars_only);
        if (!val.empty())
            val += L" | ";
        val += tc.name[dev] + L": " + txt;

        BuildTooltip(tc.name[dev], kDeviceMeta[dev].tip_icon, s, tip);
        tip += L'\n';

        // 自绘数据：未连接 / 暂无读数 → 空圆环 + --（手柄与键鼠一致）
        DeviceDisplay& d = next->display[count++];
        d = DeviceDisplay{};
        d.dev = dev;
        d.name = tc.name[dev];
        if (dev == 4 && board.index >= 0)
            d.name += L" [" + K5BoardShortName(board.names, board.index) + L"]";
        d.style = styles[dev];
        if (live)
        {
            d.percent = s.percent;
            d.charging = s.charging;
        }

        // K5 Ultra 的悬停提示：当前板载 + 鼠标操作说明
        if (dev == 4 && live && board.index >= 0)
        {
            tip += L"  板载：" + K5BoardShortName(board.names, board.index) +
                   (layout.k5_dblclick_cycle
                        ? L"（双击切换；也可在显示设置 → 板载配置 里选）\n"
                        : L"（可在显示设置 → 板载配置 里切换）\n");
        }
    }
    if (!tip.empty())
        tip.pop_back();

    // 宽度测量用示例文本：设备名同步为当前自定义名称
    std::wstring sample;
    for (int i = 0; i < kDeviceCount; ++i)
    {
        const int dev = m_order[i];
        if (!m_show[dev])
            continue;
        if (!sample.empty())
            sample += L" | ";
        sample += tc.name[dev] + L": ";
        sample += kDeviceMeta[dev].bars_only ? L"\u25AE\u25AE\u25AE\u25AE\u26A1" : L"100%\u26A1";
    }

    // 全部取消勾选：保留占位项，任务栏上仍有点击区域可右键打开设置
    const bool placeholder = (count == 0);
    if (placeholder)
    {
        val = kPlaceholderText;
        tip = kPlaceholderTip;
    }

    next->value_text = std::move(val);
    next->sample_text = std::move(sample);
    next->tooltip = std::move(tip);
    next->display_count = count;
    next->placeholder = placeholder;
    next->k5_board_index = board.index;
    next->k5_online = snaps[4].has_device && snaps[4].online;
    for (int i = 0; i < 3; ++i)
        next->k5_board_names[i] = board.names[i];

    // ---- 发布：整份换掉 shared_ptr，读侧持有的旧快照会一直有效到它释放 ----
    {
        DispLock guard(m_disp_lock);
        m_disp_snapshot = std::move(next);
    }
}

// 供显示项读取的不可变快照（只在锁内复制 shared_ptr，不复制设备数据）
std::shared_ptr<const DisplaySnapshot> Plugin::GetDisplaySnapshot() const
{
    DispReadLock guard(m_disp_lock);
    return m_disp_snapshot;
}

std::wstring Plugin::ValueTextCopy() const
{
    DispReadLock guard(m_disp_lock);
    return m_disp_snapshot ? m_disp_snapshot->value_text : std::wstring();
}

std::wstring Plugin::SampleTextCopy() const
{
    DispReadLock guard(m_disp_lock);
    return m_disp_snapshot ? m_disp_snapshot->sample_text : std::wstring();
}

std::wstring Plugin::TooltipCopy() const
{
    DispReadLock guard(m_disp_lock);
    return m_disp_snapshot ? m_disp_snapshot->tooltip : std::wstring();
}

bool Plugin::Placeholder() const
{
    DispReadLock guard(m_disp_lock);
    return m_disp_snapshot && m_disp_snapshot->placeholder;
}

std::wstring Plugin::K5BoardLabel(int index) const
{
    DispReadLock guard(m_disp_lock);
    if (!m_disp_snapshot)
        return L"";
    return K5BoardShortName(m_disp_snapshot->k5_board_names, index);
}

int Plugin::K5BoardIndex() const
{
    DispReadLock guard(m_disp_lock);
    return m_disp_snapshot ? m_disp_snapshot->k5_board_index : -1;
}

bool Plugin::K5BoardOnline() const
{
    DispReadLock guard(m_disp_lock);
    return m_disp_snapshot && m_disp_snapshot->k5_online;
}

void Plugin::RequestK5BoardCycle()
{
    m_k5_reader.RequestBoardCycle();
}

void Plugin::RequestK5BoardSelect(int index)
{
    m_k5_reader.RequestBoardSelect(index);
}

void Plugin::RequestK5BoardNamesRefresh()
{
    m_k5_reader.RequestBoardNamesRefresh();
}


// 任务栏数值：普通设备显示百分比；只有粗档的设备（G7 Pro）用电池图标
//  ▮▮▮▮ = 满   ▮▮▮▯ = 高   ▮▮▯▯ = 中   ▮▯▯▯ = 低   ⚡ 后缀 = 充电中
void Plugin::BuildValueText(const BatterySnapshot& snap, std::wstring& out, const std::wstring& no_read,
                            bool bars_only)
{
    if (!snap.has_device || !snap.online || !snap.valid)
    {
        out = no_read; // 未找到设备 / 离线 / 暂无有效读数
        return;
    }

    if (snap.percent < 0)
    {
        out = no_read;
        return;
    }

    if (!bars_only)
    {
        wchar_t buf[32];
        if (snap.charging)
            swprintf_s(buf, L"%d%%\u26A1", snap.percent); // ⚡ 充电中
        else
            swprintf_s(buf, L"%d%%", snap.percent);
        out = buf;
        return;
    }

    int bars = 1; // 0% → 1 格
    if (snap.percent >= 100) bars = 4;
    else if (snap.percent >= 66) bars = 3;
    else if (snap.percent >= 33) bars = 2;

    out.clear();
    for (int i = 0; i < 4; ++i)
        out += (i < bars) ? L"\u25AE" : L"\u25AF"; // ▮ 实心 / ▯ 空心
    if (snap.charging)
        out += L"\u26A1"; // ⚡
}

// 悬停行尾部：秒级直显；分钟档带剩余秒；更大量级自动换算
static void AppendUpdatedAgo(const BatterySnapshot& snap, std::wstring& out)
{
    if (snap.last_update_ms == 0)
        return;
    ULONGLONG now = GetTickCount64();
    ULONGLONG diff = (now >= snap.last_update_ms) ? (now - snap.last_update_ms) / 1000 : 0;
    wchar_t buf[32];
    if (diff < 60)
        swprintf_s(buf, L" · %llu 秒前", diff);
    else if (diff < 3600)
        swprintf_s(buf, L" · %llu 分 %llu 秒前", diff / 60, diff % 60);
    else if (diff < 86400)
        swprintf_s(buf, L" · %llu 小时前", diff / 3600);
    else
        swprintf_s(buf, L" · %llu 天前", diff / 86400);
    out += buf;
}

// 悬停提示为一行式：图标 型号：状态 · 更新时间
// 各设备的提示格式一致，只有图标不同，图标由 kDeviceMeta 传入
void Plugin::BuildTooltip(const std::wstring& label, const wchar_t* icon, const BatterySnapshot& snap,
                          std::wstring& out)
{
    out += icon;
    out += label;

    // 未检测到 / 离线 / 尚无上报，统一显示"未连接"
    if (!snap.has_device || !snap.online || !snap.valid)
    {
        out += L"：未连接";
        return;
    }

    wchar_t buf[32];
    if (snap.charging)
        swprintf_s(buf, L"：%d%% \u26A1充电中", snap.percent); // ⚡
    else
        swprintf_s(buf, L"：%d%%", snap.percent);
    out += buf;
    AppendUpdatedAgo(snap, out);
}
