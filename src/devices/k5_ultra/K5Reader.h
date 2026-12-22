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

class K5Reader : public BatteryReader
{
public:
    ~K5Reader() override
    {
        Stop();       // 先发退出信号
        JoinWorker(); // 再等线程退出：之后析构期间不会再回到 WorkerLoop
    }

protected:
    void WorkerLoop() override;
};
