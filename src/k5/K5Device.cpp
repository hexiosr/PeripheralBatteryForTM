#include "K5Device.h"
#include <setupapi.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <vector>

// ---- K5 Ultra 电量通道特征 ----
static constexpr WORD   VENDOR_VID         = 0x3837;
static constexpr USHORT CHANNEL_USAGE_PAGE = 0xFF01;
static constexpr BYTE   MODERN_RID         = 0x4D; // 请求与应答都走这个 Report ID
static constexpr BYTE   MODERN_VERSION     = 0x01;
static constexpr BYTE   CMD_STATUS_LO      = 0x00; // 命令 0x0900（小端）
static constexpr BYTE   CMD_STATUS_HI      = 0x09;
static constexpr BYTE   BUSY_MARK          = 0xFF; // payload 只有 1 字节 0xFF = 设备忙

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

    // 枚举 HID 设备接口，逐个试开；通道特征不符的在 OpenPath 里被否掉
    GUID hid_guid{};
    HidD_GetHidGuid(&hid_guid);
    HDEVINFO dev_info = SetupDiGetClassDevsW(&hid_guid, nullptr, nullptr,
                                             DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (dev_info == INVALID_HANDLE_VALUE)
        return false;

    bool found = false;
    SP_DEVICE_INTERFACE_DATA if_data;
    if_data.cbSize = sizeof(if_data);
    for (DWORD index = 0; SetupDiEnumDeviceInterfaces(dev_info, nullptr, &hid_guid, index, &if_data); ++index)
    {
        DWORD required = 0;
        SetupDiGetDeviceInterfaceDetailW(dev_info, &if_data, nullptr, 0, &required, nullptr);
        if (required == 0)
            continue;
        std::vector<BYTE> buffer(required);
        auto* detail = reinterpret_cast<PSP_DEVICE_INTERFACE_DETAIL_DATA_W>(buffer.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(dev_info, &if_data, detail, required, nullptr, nullptr))
            continue;
        if (OpenPath(detail->DevicePath))
        {
            found = true;
            break;
        }
    }
    SetupDiDestroyDeviceInfoList(dev_info);
    return found;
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

    // 0x4D 是 64 字节定长报告；短报文集合（如 FF0B 的 61 字节）不是电量通道
    if (!is_k5 || caps.InputReportByteLength < 64 || caps.OutputReportByteLength < 64)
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
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent)
        return false;

    BOOL ok = ReadFile(m_hDevice, buf, len, &got, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING)
    {
        ok = FALSE;
        // 50ms 一片地等：Stop 之后最多 50ms 就能退出，不会拖住 join
        for (DWORD waited = 0; waited < timeout_ms && !cancel.load(); waited += 50)
        {
            if (WaitForSingleObject(ov.hEvent, 50) == WAIT_OBJECT_0)
            {
                ok = GetOverlappedResult(m_hDevice, &ov, &got, FALSE);
                break;
            }
        }
        if (!ok)
        {
            // 取消后必须等这一笔 IO 真正完成，缓冲区才能交回调用方复用
            CancelIo(m_hDevice);
            WaitForSingleObject(ov.hEvent, 200);
            GetOverlappedResult(m_hDevice, &ov, &got, FALSE);
        }
    }
    CloseHandle(ov.hEvent);
    return ok != FALSE && got > 0;
}

bool K5Device::WriteReport(const BYTE* buf, DWORD len, DWORD timeout_ms,
                           const std::atomic<bool>& cancel)
{
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent)
        return false;

    DWORD wrote = 0;
    BOOL ok = WriteFile(m_hDevice, buf, len, &wrote, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING)
    {
        ok = FALSE;
        for (DWORD waited = 0; waited < timeout_ms && !cancel.load(); waited += 50)
        {
            if (WaitForSingleObject(ov.hEvent, 50) == WAIT_OBJECT_0)
            {
                ok = GetOverlappedResult(m_hDevice, &ov, &wrote, FALSE);
                break;
            }
        }
        if (!ok)
        {
            CancelIo(m_hDevice);
            WaitForSingleObject(ov.hEvent, 200);
            GetOverlappedResult(m_hDevice, &ov, &wrote, FALSE);
        }
    }
    CloseHandle(ov.hEvent);
    return ok != FALSE && wrote > 0;
}

bool K5Device::ParseResponse(const BYTE* frame, int len, BatteryReading& out)
{
    if (!frame || len < 22)
        return false;
    // 帧头与命令回显：只有 0x4D / version 1 / 命令 0x0900 才是本次请求的应答
    if (frame[0] != MODERN_RID || frame[1] != MODERN_VERSION)
        return false;
    if (frame[4] != CMD_STATUS_LO || frame[5] != CMD_STATUS_HI || frame[6] != 0 || frame[7] != 0)
        return false;

    const int payload = frame[3];
    if (payload < 14 || payload > len - 8)
        return false;

    if (frame[2] & 0x01) // bit0 = 带校验位
    {
        if (len <= 8 + payload)
            return false;
        if (XorSum(frame, 8 + payload) != frame[8 + payload])
            return false;
    }

    const int vid = frame[8] | (frame[9] << 8);
    const int battery = frame[20];
    const int charge = frame[19];
    if (vid != VENDOR_VID || battery > 100)
        return false;

    out.valid = true;
    out.percent = battery;
    // 充电码：0 电池供电 / 1 充电中 / 2 充电完成（后两者都显示 ⚡）
    out.charging = (charge == 1 || charge == 2);
    return true;
}

bool K5Device::QueryBattery(BatteryReading& out, const std::atomic<bool>& cancel)
{
    if (!m_hDevice || m_output_length < 64 || m_input_length < 64)
        return false;

    // 队列里可能积着上次查询或鼠标移动的输入报告，先排空，
    // 否则容易把上一轮的应答当成这次的读数
    BYTE drain[256];
    DWORD dropped = 0;
    while (!cancel.load() && ReadReport(drain, m_input_length, 10, cancel, dropped)) {}

    BYTE req[64] = {0};
    req[0] = MODERN_RID;
    req[1] = MODERN_VERSION;
    req[2] = 0;                 // flags：必须 0，写 1 设备会一直回忙帧
    req[3] = 0;                 // payload 长度
    req[4] = CMD_STATUS_LO;
    req[5] = CMD_STATUS_HI;
    req[8] = XorSum(req, 8);    // 校验覆盖 [2..7]

    const ULONGLONG deadline = GetTickCount64() + 1200; // 与官方 1.5s 预算同量级
    while (!cancel.load() && GetTickCount64() < deadline)
    {
        if (!WriteReport(req, m_output_length, 400, cancel))
            continue;

        // 一次请求可能先收到"忙"，或先收到与本次无关的输入报告
        while (!cancel.load() && GetTickCount64() < deadline)
        {
            BYTE frame[256];
            DWORD got = 0;
            if (!ReadReport(frame, m_input_length, 400, cancel, got))
                continue;
            if (got < 22 || frame[0] != MODERN_RID)
                continue;
            if (frame[8] == BUSY_MARK) // 设备忙：重发请求
                break;
            if (ParseResponse(frame, (int)got, out))
                return true;
        }
    }
    return false;
}
