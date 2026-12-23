#include "K5Reader.h"
#include "PluginConfig.h"
#include "InputActivity.h"
#include <windows.h>

static bool EnsureOpen(K5Device& device)
{
    if (device.IsOpen())
        return true;
    // 缓存路径直开；失败或尚无缓存 → 全量搜索（接收器重插路径变化时兜底）
    bool opened = !device.DevicePath().empty() && device.Open(device.DevicePath());
    if (!opened)
        opened = device.Open(L"");
    return opened;
}

// 采集：打开句柄 → QueryBattery（4D 0x0900 查询）→ 关闭。
// 查询后释放句柄（即查即关，避免与官方驱动/网页驱动争用配置集合）；
// cancel 贯穿到查询内部，Stop() 的退出不被查询等待拖住。
static bool CollectBattery(K5Device& device, const std::atomic<bool>& cancel,
                           BatteryReading& out, int& board_index)
{
    board_index = -1;
    if (!EnsureOpen(device))
        return false;

    bool got = device.QueryBattery(out, cancel);
    // 电量读成功后顺带读一次当前板载索引：用户在 M HUB 里手动切换后，
    // 任务栏上的板载标记也能在下一轮刷新时跟上。
    if (got)
    {
        int idx = -1;
        if (device.QueryBoardIndex(idx, cancel))
            board_index = idx;
    }
    device.Close();
    return got;
}

K5BoardState K5Reader::GetBoardState() const
{
    std::lock_guard<std::mutex> lock(m_board_mutex);
    return m_board;
}

void K5Reader::RequestBoardCycle()
{
    m_board_request.store(kBoardCycleRequest);
}

void K5Reader::RequestBoardSelect(int index)
{
    if (index >= 0 && index <= 2)
        m_board_request.store(index);
}

void K5Reader::UpdateBoardIndex(int index)
{
    std::lock_guard<std::mutex> lock(m_board_mutex);
    m_board.index = index;
}

void K5Reader::RequestBoardNamesRefresh()
{
    m_names_request.store(true);
}

// 读取三套板载名称（3 套 × 最多 3 块）。名称能在网页驱动里随时改名，
// 所以不再只读一次：后台线程会定期、切换后、以及界面请求时重读。
// 名称是显示用的锦上添花：失败不置 names_loaded，下一轮还会重试。
void K5Reader::LoadBoardNames(K5Device& device)
{
    std::wstring names[3];
    for (int i = 0; i < 3; ++i)
    {
        if (!device.QueryBoardName(i, names[i], m_stop))
            return;
    }

    std::lock_guard<std::mutex> lock(m_board_mutex);
    for (int i = 0; i < 3; ++i)
        m_board.names[i] = names[i];
    m_board.names_loaded = true;
    m_last_names_ms = GetTickCount64();
}

void K5Reader::ProcessBoardRequest(K5Device& device, int request)
{
    int current = -1;
    if (!device.QueryBoardIndex(current, m_stop))
    {
        std::lock_guard<std::mutex> lock(m_board_mutex);
        current = m_board.index;
    }

    int target = request;
    if (request == kBoardCycleRequest)
        target = (current < 0) ? 0 : (current + 1) % 3;
    if (target < 0 || target > 2)
        return;

    if (device.SetBoardIndex(target, m_stop))
    {
        int now = -1;
        if (device.QueryBoardIndex(now, m_stop))
            UpdateBoardIndex(now);
        else
            UpdateBoardIndex(target);
        LoadBoardNames(device);
    }
}

void K5Reader::WorkerLoop()
{
    K5Device device;

    ULONGLONG last_query_ms = 0;
    ULONGLONG last_activity_ms = 0; // 最近一次检测到鼠标活动的时刻
    inputact::PollState activity;
    GetCursorPos(&activity.mouse_pos);

    while (!m_stop)
    {
        // 每轮取一次配置快照：玩家在选项里改完间隔后，最迟一个等待周期生效
        const RefreshConfig cfg = PluginConfig::Instance().Refresh();
        ULONGLONG now = GetTickCount64();

        // 板载切换请求：只在这里碰 HID，UI 线程只投递原子请求。
        const int board_request = m_board_request.exchange(-1);
        if (board_request != -1 && EnsureOpen(device))
        {
            ProcessBoardRequest(device, board_request);
            device.Close();
        }
        if (m_names_request.exchange(false) && EnsureOpen(device))
        {
            LoadBoardNames(device);
            device.Close();
        }

        // ---- 鼠标活动采样（GetCursorPos / GetAsyncKeyState，零 HID 写入）----
        bool active = inputact::PollMouse(activity, inputact::MouseSource::K5Ultra);
        bool wake = false;
        if (active)
        {
            if (last_activity_ms != 0 && now - last_activity_ms >= (ULONGLONG)cfg.k5_wake_ms)
                wake = true;
            last_activity_ms = now;
        }

        // ---- 采集触发条件（无周期轮询，鼠标可自然休眠）----
        bool need_collect = false;
        if (last_query_ms == 0)
        {
            need_collect = true;                 // ① 初次启动：采集一次
        }
        else if (wake)
        {
            need_collect = true;                 // ② 鼠标唤醒瞬间：采集一次
        }
        else if (now - last_activity_ms < (ULONGLONG)cfg.k5_active_ms &&
                 now - last_query_ms >= (ULONGLONG)cfg.k5_refresh_ms)
        {
            need_collect = true;                 // ③ 使用中每 5 秒刷新一次
        }

        if (need_collect && now - last_query_ms < (ULONGLONG)cfg.k5_cooldown_ms)
            need_collect = false;

        if (need_collect)
        {
            BatteryReading r;
            int board_index = -1;
            bool got = CollectBattery(device, m_stop, r, board_index);
            last_query_ms = GetTickCount64();

            if (got)
            {
                MarkDeviceFound();
                UpdateSnapshot(r, true, GetTickCount64());
            }
            // 查询失败（休眠时设备回忙帧、接收器被拔出）：不做离线判定，保持最后读数
            if (board_index >= 0)
            {
                UpdateBoardIndex(board_index);
                bool names_due = false;
                const ULONGLONG tnow = GetTickCount64();
                {
                    std::lock_guard<std::mutex> lock(m_board_mutex);
                    names_due = !m_board.names_loaded || m_last_names_ms == 0 ||
                                tnow - m_last_names_ms >= 15000;
                }
                if (names_due && EnsureOpen(device))
                {
                    LoadBoardNames(device);
                    device.Close();
                }
            }
        }

        // 空闲 tick（~80ms）：不持有句柄、不发送任何数据，
        // 只做鼠标活动检测——鼠标/接收器完全自然休眠
        if (!m_stop)
            Sleep(80);
    }

    device.Close();
}
