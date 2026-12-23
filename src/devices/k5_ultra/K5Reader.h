#pragma once
// ============================================================
// K5Reader.h
// K5 Ultra 后台线程：按需采集（初次 / 唤醒 / 使用中每 5 秒刷新）
// 与 A5UltraReader 分开一套，是为了让两只迈从鼠标各用各的间隔参数（k5_*），
// 且在设置里各占一张「刷新策略」卡片。
// 线程启停与快照加锁由 BatteryReader 统一实现。
// ============================================================
#include "K5Device.h"
#include "BatteryReader.h"
#include <mutex>

// 板载配置状态：index 是当前生效的 0..2；names 来自鼠标里保存的名称
struct K5BoardState
{
    int index = -1;
    std::wstring names[3];
    bool names_loaded = false;
};

class K5Reader : public BatteryReader
{
public:
    ~K5Reader() override
    {
        Stop();       // 先发退出信号
        JoinWorker(); // 再等线程退出：之后析构期间不会再回到 WorkerLoop
    }

    // 线程安全地取板载状态快照（Plugin 的显示刷新用）
    K5BoardState GetBoardState() const;

    // 投递给后台线程：循环下一套 / 直接选某一套（0..2）。
    // 只改原子请求位，不在这里碰 HID，避免卡住 UI 线程。
    void RequestBoardCycle();
    void RequestBoardSelect(int index);
    // 请求重读三套板载名称（网页驱动改名 / 打开设置页时用）。
    void RequestBoardNamesRefresh();

    static constexpr int kBoardCycleRequest = 3;

protected:
    void WorkerLoop() override;

private:
    void ProcessBoardRequest(K5Device& device, int request);
    void LoadBoardNames(K5Device& device);
    void UpdateBoardIndex(int index);

    // 待处理请求：-1 无，0..2 选哪一套，3 循环下一套
    std::atomic<int> m_board_request{ -1 };
    std::atomic<bool> m_names_request{ false };
    ULONGLONG m_last_names_ms = 0; // 仅在后台线程访问
    mutable std::mutex m_board_mutex;
    K5BoardState m_board;
};
