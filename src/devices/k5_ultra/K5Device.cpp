#include "K5Device.h"
#include "HidUtil.h"
#include "OverlappedIo.h"
#include <hidsdi.h>
#include <hidpi.h>
#include <vector>
#include <cstring>

// ---- K5 Ultra 电量通道特征 ----
static constexpr WORD   VENDOR_VID         = 0x3837;
static constexpr USHORT CHANNEL_USAGE_PAGE = 0xFF01;
static constexpr BYTE   MODERN_RID         = 0x4D; // 请求与应答都走这个 Report ID
static constexpr BYTE   MODERN_VERSION     = 0x01;
static constexpr BYTE   CMD_STATUS_LO      = 0x00; // 命令 0x0900（小端）
static constexpr BYTE   CMD_STATUS_HI      = 0x09;
static constexpr BYTE   BUSY_MARK          = 0xFF; // payload 只有 1 字节 0xFF = 设备忙
static constexpr DWORD  REPORT_LEN         = 64;   // In/Out 报告均为 64 字节（含 Report ID）

// [2..end) 异或：请求校验覆盖 [2..7]，应答校验覆盖 [2..8+payload)
static BYTE XorSum(const BYTE* frame, int end)
{
    BYTE sum = 0;
    for (int i = 2; i < end; ++i)
        sum ^= frame[i];
    return sum;
}

// 描述符里是否声明过该 Feature Report ID：用来确认这就是 K5 的配置通道
// （同厂商的 FF0B 集合没有 0x4D，老 A5 Ultra 也没有）
static bool HasFeatureReportId(PHIDP_PREPARSED_DATA ppd, USHORT count, BYTE rid)
{
    if (!count)
        return false;
    std::vector<HIDP_VALUE_CAPS> caps(count);
    USHORT n = count;
    if (HidP_GetValueCaps(HidP_Feature, caps.data(), &n, ppd) != HIDP_STATUS_SUCCESS)
        return false;
    for (USHORT i = 0; i < n; ++i)
    {
        if (caps[i].ReportID == rid)
            return true;
    }
    return false;
}

K5Device::K5Device() = default;

K5Device::~K5Device()
{
    Close();
}

bool K5Device::Open(const std::wstring& device_path)
{
    Close();
    if (!device_path.empty())
        return OpenPath(device_path);

    // 枚举 HID 接口，逐个试开；通道特征不符的在 OpenPath 里被否掉
    return hidutil::VisitInterfaces([this](const wchar_t* path) { return OpenPath(path); });
}

bool K5Device::OpenPath(const std::wstring& path)
{
    Close();

    // 先用普通句柄读属性与描述符确认通道，再换成 overlapped 句柄做异步读写
    HANDLE probe = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, 0, nullptr);
    if (probe == INVALID_HANDLE_VALUE)
        return false;

    HIDD_ATTRIBUTES attr{};
    attr.Size = sizeof(attr);
    if (!HidD_GetAttributes(probe, &attr) || attr.VendorID != VENDOR_VID)
    {
        CloseHandle(probe);
        return false;
    }

    PHIDP_PREPARSED_DATA ppd = nullptr;
    if (!HidD_GetPreparsedData(probe, &ppd))
    {
        CloseHandle(probe);
        return false;
    }
    HIDP_CAPS caps{};
    HidP_GetCaps(ppd, &caps);
    const bool is_k5 = (caps.UsagePage == CHANNEL_USAGE_PAGE) &&
                       HasFeatureReportId(ppd, caps.NumberFeatureValueCaps, MODERN_RID);
    HidD_FreePreparsedData(ppd);
    CloseHandle(probe);

    // 0x4D 是 64 字节定长报告；短报文集合（如 FF0B 的 61 字节）不是电量通道。
    // 同时必须挡住更长的报告：QueryBattery 使用固定 64 字节请求/256 字节接收缓冲。
    if (!is_k5 || caps.InputReportByteLength != REPORT_LEN ||
        caps.OutputReportByteLength != REPORT_LEN)
        return false;

    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;

    m_hDevice = h;
    m_device_path = path;
    m_input_length = caps.InputReportByteLength;
    m_output_length = caps.OutputReportByteLength;
    return true;
}

void K5Device::Close()
{
    if (m_hDevice)
    {
        CloseHandle(m_hDevice);
        m_hDevice = nullptr;
    }
    // 保留 m_device_path：路径作为下次 Open() 的缓存（接收器未重插时免全量枚举）
}

bool K5Device::ReadReport(BYTE* buf, DWORD len, DWORD timeout_ms,
                          const std::atomic<bool>& cancel, DWORD& got)
{
    got = 0;
    // 50ms 一片地等：Stop 之后最多 50ms 就能退出，不会拖住 join
    const overlapped::Result result =
        overlapped::Read(m_hDevice, buf, len, timeout_ms, &cancel, &got, 50);
    return result == overlapped::Result::Completed && got > 0;
}

bool K5Device::WriteReport(const BYTE* buf, DWORD len, DWORD timeout_ms,
                           const std::atomic<bool>& cancel)
{
    DWORD wrote = 0;
    const overlapped::Result result =
        overlapped::Write(m_hDevice, buf, len, timeout_ms, &cancel, &wrote, 50);
    return result == overlapped::Result::Completed && wrote > 0;
}

// 通用命令交换。
//  - 请求固定 64 字节（Report ID 0x4D + version + flags + len + cmd + data + XOR）。
//  - flags 用 0：K5 Ultra 的 0x0900 曾实测 flags=1 会一直回忙帧；
//    0x0906（切板载）也用同一写法，已实测成功。
//  - 应答按 command echo 过滤，不能把鼠标移动等噪声输入报告当成应答。
bool K5Device::SendCommand(BYTE cmd_lo, BYTE cmd_hi, const BYTE* data, int data_len,
                           std::vector<BYTE>& payload, const std::atomic<bool>& cancel,
                           DWORD timeout_ms)
{
    payload.clear();
    if (!m_hDevice || m_output_length != REPORT_LEN || m_input_length != REPORT_LEN)
        return false;
    if (data_len < 0 || data_len > REPORT_LEN - 9)
        return false;

    // 队列里可能积着上次查询或鼠标移动的输入报告，先排空
    BYTE drain[256];
    DWORD dropped = 0;
    constexpr int kMaxDrainReports = 64;
    const ULONGLONG drain_deadline = GetTickCount64() + 80;
    for (int i = 0;
         i < kMaxDrainReports && !cancel.load() && GetTickCount64() < drain_deadline;
         ++i)
    {
        if (!ReadReport(drain, m_input_length, 10, cancel, dropped))
            break;
    }

    BYTE req[REPORT_LEN] = {0};
    req[0] = MODERN_RID;
    req[1] = MODERN_VERSION;
    req[2] = 0;
    req[3] = (BYTE)data_len;
    req[4] = cmd_lo;
    req[5] = cmd_hi;
    if (data_len > 0)
        memcpy(req + 8, data, (size_t)data_len);
    req[8 + data_len] = XorSum(req, 8 + data_len);

    const ULONGLONG deadline = GetTickCount64() + timeout_ms;
    while (!cancel.load() && GetTickCount64() < deadline)
    {
        if (!WriteReport(req, m_output_length, 400, cancel))
            continue;

        while (!cancel.load() && GetTickCount64() < deadline)
        {
            BYTE frame[256];
            DWORD got = 0;
            if (!ReadReport(frame, m_input_length, 400, cancel, got))
                continue;
            if (got < 8 || frame[0] != MODERN_RID)
                continue;
            if (got >= 9 && frame[3] == 1 && frame[8] == BUSY_MARK)
                break; // 设备忙：重发请求
            if (frame[4] != cmd_lo || frame[5] != cmd_hi)
                continue;

            const int plen = frame[3];
            if (plen < 0 || 8 + plen > (int)got)
                continue;
            if (frame[2] & 0x01)
            {
                if (8 + plen >= (int)got || XorSum(frame, 8 + plen) != frame[8 + plen])
                    continue;
            }
            payload.assign(frame + 8, frame + 8 + plen);
            return true;
        }
    }
    return false;
}

bool K5Device::QueryBattery(BatteryReading& out, const std::atomic<bool>& cancel)
{
    std::vector<BYTE> p;
    if (!SendCommand(CMD_STATUS_LO, CMD_STATUS_HI, nullptr, 0, p, cancel))
        return false;

    // 0x0900 应答 payload：
    //   [0..1] VID，[11] 充电码，[12] 电量（即原始 64 字节帧的 [19] / [20]）
    if (p.size() < 14)
        return false;
    const int vid = p[0] | (p[1] << 8);
    const int battery = p[12];
    const int charge = p[11];
    if (vid != VENDOR_VID || battery > 100)
        return false;

    out.valid = true;
    out.percent = battery;
    // 充电码：0 电池供电 / 1 充电中 / 2 充电完成
    out.charging = (charge == 1 || charge == 2);
    return true;
}

bool K5Device::QueryBoardIndex(int& index, const std::atomic<bool>& cancel)
{
    // 0x0002（读取全部设置）的 payload[0] 就是当前生效的板载索引。
    // 与官方 M HUB 的 allInfo.profileIndex 字段对应。
    std::vector<BYTE> p;
    if (!SendCommand(0x02, 0x00, nullptr, 0, p, cancel))
        return false;
    if (p.empty() || p[0] > 2)
        return false;
    index = p[0];
    return true;
}

bool K5Device::SetBoardIndex(int index, const std::atomic<bool>& cancel)
{
    // 官方 setTemplateIndex([i]) 的协议：0x0906，data 只有 1 字节索引。
    // 应答 payload[0] 回显目标索引（例：设 1 → ...06 09 00 00 01 00 0d）。
    if (index < 0 || index > 2)
        return false;
    const BYTE data[1] = { (BYTE)index };
    std::vector<BYTE> p;
    if (!SendCommand(0x06, 0x09, data, 1, p, cancel))
        return false;
    return !p.empty() && p[0] == (BYTE)index;
}

bool K5Device::QueryBoardName(int index, std::wstring& name, const std::atomic<bool>& cancel)
{
    // 官方 readBoardName()：0x0905，data = [profileIndex, offset, len]，
    // 每块最多 23 字节，总共读 60 字节；内容是 UTF-8（可能为空）。
    name.clear();
    if (index < 0 || index > 2)
        return false;

    std::vector<BYTE> all;
    for (int off = 0; off < 60; off += 23)
    {
        const BYTE data[3] = { (BYTE)index, (BYTE)off, (BYTE)((60 - off) < 23 ? (60 - off) : 23) };
        std::vector<BYTE> p;
        if (!SendCommand(0x05, 0x09, data, 3, p, cancel))
            return false;
        all.insert(all.end(), p.begin(), p.end());
    }
    while (!all.empty() && all.back() == 0)
        all.pop_back();
    if (all.empty())
        return true; // 空白名称：调用方用「板载N」兜底

    const int n = MultiByteToWideChar(CP_UTF8, 0, (const char*)all.data(), (int)all.size(), nullptr, 0);
    if (n <= 0)
        return false;
    std::wstring s((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, (const char*)all.data(), (int)all.size(), &s[0], n);

    // 设备里实际存的是 "名称$id$source"（官方读出来后会再拆分），
    // 显示/菜单只需要 $ 前面的名称。
    const size_t cut = s.find(L'$');
    if (cut != std::wstring::npos)
        s.resize(cut);
    name = std::move(s);
    return true;
}
