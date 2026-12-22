#pragma once
// ============================================================
// K5Device.h
// 迈从（MCHOSE）K5 Ultra 2.4G 鼠标电量读取（0x4D 新协议）
//
// 适用设备：K5 Ultra 2.4G 接收器（VID_3837 & PID_1018）
//   电量走 MI_02 的 UsagePage 0xFF01 配置通道（In/Out/Feature 各 64 字节）；
//   同一接收器上还有一个 UsagePage 0xFF0B 的集合，与电量无关，靠 UsagePage 排除。
//   与 A5 Ultra（A5UltraDevice，Feature 0x11 / 命令 0x06）是两代协议，互不通用。
//
// 协议（实测确认，固件读回的内部 PID 为 0x4038）：
//   ① WriteFile(64B) 请求帧：
//        [0] 0x4D  Report ID
//        [1] 0x01  version
//        [2] 0x00  flags
//        [3] 0x00  payload 长度
//        [4..5] 0x00 0x09  命令 0x0900（小端）
//        [6] bizCode / [7] sequence，均 0
//        [8] 校验 = [2..7] 异或
//   ② ReadFile 收 64B 输入报告，payload 从 [8] 开始：
//        [8..9]   VID u16
//        [10..11] PID u16
//        [12..17] 能力位
//        [18] 连接码 / [19] 充电码 / [20] 电量 / [21] 游戏模式
//      全部直接取值，不做反码；[3] 是 payload 长度，[2] bit0 表示带校验位。
//
// 注意：
//  - flags 必须是 0。写成 1 时设备会稳定回 "4D 01 01 01 00 09 00 00 FF"，
//    看着像鼠标休眠，实际是请求不合法（[8]=0xFF 是官方文档里的"忙"标记）。
//  - 应答可能先于噪声帧到达（接收器同时转发鼠标移动报告），必须按
//    Report ID + 命令回显过滤，不能直接把第一条输入报告当成电量。
// ============================================================
#include <windows.h>
#include <string>
#include <atomic>
#include "BatteryCommon.h"

class K5Device
{
public:
    K5Device();
    ~K5Device();

    // 搜索 K5 Ultra 电量通道（0xFF01 且有 Feature Report 0x4D）并打开
    bool Open(const std::wstring& device_path = L"");

    void Close();

    bool IsOpen() const { return m_hDevice != nullptr; }

    const std::wstring& DevicePath() const { return m_device_path; }

    // 发一次状态查询并等应答；等待按 50ms 分片，cancel 置位后尽快返回
    bool QueryBattery(BatteryReading& out, const std::atomic<bool>& cancel);

private:
    bool OpenPath(const std::wstring& path);
    bool ReadReport(BYTE* buf, DWORD len, DWORD timeout_ms,
                    const std::atomic<bool>& cancel, DWORD& got);
    bool WriteReport(const BYTE* buf, DWORD len, DWORD timeout_ms,
                     const std::atomic<bool>& cancel);
    static bool ParseResponse(const BYTE* frame, int len, BatteryReading& out);

private:
    HANDLE       m_hDevice = nullptr;
    std::wstring m_device_path;
    USHORT       m_input_length = 0;   // 输入报告长度（含 Report ID）
    USHORT       m_output_length = 0;  // 输出报告长度（含 Report ID）
};
