#include "A5UltraDevice.h"
#include "HidUtil.h"
#include "OverlappedIo.h"
#include <hidsdi.h>
#include <hidpi.h>
#include <winioctl.h>
#include <hidclass.h>

// ---- A5 Ultra 2.4G 电量通道特征 ----
static constexpr WORD   VENDOR_VID      = 0x3837; // 14391
static constexpr WORD   A5U_PID         = 0x100C; // 4108
static constexpr USHORT CHANNEL_USAGE_PAGE = 0xFF01;
static constexpr BYTE   FEATURE_RID     = 0x11;   // feature report ID
static constexpr BYTE   CMD_DEVICE_INFO = 0x06;   // "11 06" 设备信息（含电量）

A5UltraDevice::A5UltraDevice() = default;

A5UltraDevice::~A5UltraDevice()
{
    Close();
}

bool A5UltraDevice::Open(const std::wstring& device_path)
{
    Close();
    if (!device_path.empty())
        return OpenPath(device_path);

    // 枚举 HID 接口，找 3837:100C 且 UsagePage=0xFF01 的电量通道
    return hidutil::VisitInterfaces([this](const wchar_t* path) { return OpenPath(path); });
}

bool A5UltraDevice::OpenPath(const std::wstring& path)
{
    HANDLE h = CreateFileW(path.c_str(),
                           GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;

    HIDD_ATTRIBUTES attr{};
    attr.Size = sizeof(attr);
    if (!HidD_GetAttributes(h, &attr) || attr.VendorID != VENDOR_VID || attr.ProductID != A5U_PID)
    {
        CloseHandle(h);
        return false;
    }

    PHIDP_PREPARSED_DATA ppd = nullptr;
    if (!HidD_GetPreparsedData(h, &ppd))
    {
        CloseHandle(h);
        return false;
    }
    HIDP_CAPS caps{};
    HidP_GetCaps(ppd, &caps);
    if (caps.UsagePage != CHANNEL_USAGE_PAGE ||
        caps.FeatureReportByteLength < 20)
    {
        HidD_FreePreparsedData(ppd);
        CloseHandle(h);
        return false;
    }

    HidD_FreePreparsedData(ppd);

    m_hDevice = h;
    m_device_path = path;
    return true;
}

void A5UltraDevice::Close()
{
    if (m_hDevice)
    {
        CloseHandle(m_hDevice);
        m_hDevice = nullptr;
    }
    // 保留 m_device_path：路径作为下次 Open() 的缓存
    // （接收器未重插时直接按路径重开，免全量枚举）
}

// HidD_SetFeature / HidD_GetFeature 是同步调用，设备休眠时可能一直不返回，
// Stop() 无法打断。这里改走 overlapped DeviceIoControl，超时与取消由公共封装处理。
bool A5UltraDevice::SetFeature(const BYTE* buf, int len, const std::atomic<bool>& cancel)
{
    if (!m_hDevice || !buf || len <= 0)
        return false;
    DWORD transferred = 0;
    return overlapped::Ioctl(m_hDevice, IOCTL_HID_SET_FEATURE, buf, (DWORD)len,
                             nullptr, 0, 500, &cancel, &transferred) == overlapped::Result::Completed;
}

bool A5UltraDevice::GetFeature(BYTE* buf, int len, const std::atomic<bool>& cancel)
{
    if (!m_hDevice || !buf || len <= 0)
        return false;
    DWORD transferred = 0;
    return overlapped::Ioctl(m_hDevice, IOCTL_HID_GET_FEATURE, nullptr, 0,
                             buf, (DWORD)len, 500, &cancel, &transferred) == overlapped::Result::Completed;
}

bool A5UltraDevice::ParseFeatureResponse(const BYTE* resp, int len, BatteryReading& out)
{
    // resp[0] = Report ID(0x11)，resp[1] = 命令原码(0x06)或反码(0xF9)
    if (!resp || len < 13 || resp[0] != FEATURE_RID)
        return false;
    BYTE marker = resp[1];
    if (marker != CMD_DEVICE_INFO && marker != (BYTE)(CMD_DEVICE_INFO ^ 0xFF))
        return false;
    bool inverted = (marker == (BYTE)(CMD_DEVICE_INFO ^ 0xFF));
    int percent = inverted ? (resp[11] ^ 0xFF) : resp[11];
    int charge  = inverted ? (resp[12] ^ 0xFF) : resp[12];
    // ≤1 一律视为无效读数（设备休眠/链路未就绪时电量字段为 0，
    // 真实电量到不了 1；避免把 0 当有效值显示，保持最后读数）
    if (percent <= 1 || percent > 100)
        return false;
    out.valid = true;
    out.percent = percent;
    // 充电标志：实测插电 0x01 / 拔线 0x00 → bit0 = 充电中
    out.charging = (charge & 0x01) != 0;
    return true;
}

bool A5UltraDevice::QueryBattery(BatteryReading& out, const std::atomic<bool>& cancel)
{
    if (!m_hDevice)
        return false;

    // ① SetFeature(11 06) 请求设备信息（21B，反码填充）
    BYTE cmd[65] = {0};
    cmd[0] = FEATURE_RID;
    cmd[1] = CMD_DEVICE_INFO ^ 0xFF;
    for (int i = 0; i < 19; ++i)
        cmd[2 + i] = 0xFF;

    // ② GetFeature 读响应；原码/反码交替，最多重试 3 次。
    //    等待总时长与原实现一致，但按 50ms 分片可被 cancel 打断
    for (int attempt = 0; attempt < 3; ++attempt)
    {
        if (!SetFeature(cmd, 21, cancel))
            return false;
        SleepInterruptible(cancel, 200);
        if (cancel.load())
            return false;

        BYTE resp[66] = {0};
        resp[0] = FEATURE_RID;
        if (GetFeature(resp, (int)sizeof(resp), cancel))
        {
            if (ParseFeatureResponse(resp, (int)sizeof(resp), out))
                return true;
        }
        else if (cancel.load())
        {
            return false;
        }
        if (attempt < 2)
        {
            SleepInterruptible(cancel, 100);
            if (cancel.load())
                return false;
        }
    }
    return false;
}
