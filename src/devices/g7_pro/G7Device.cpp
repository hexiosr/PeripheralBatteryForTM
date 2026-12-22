#include "G7Device.h"
#include "OverlappedIo.h"

bool G7Device::Open()
{
    if (IsOpen())
        return true;

    m_handle = CreateFileW(
        L"\\\\.\\XboxGIP",
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED,
        nullptr);

    return IsOpen();
}

void G7Device::Close()
{
    if (m_handle != INVALID_HANDLE_VALUE)
    {
        CloseHandle(m_handle);
        m_handle = INVALID_HANDLE_VALUE;
    }
}

overlapped::Result G7Device::ReadMessage(BYTE* buf, int& len, DWORD timeout_ms,
                                         const std::atomic<bool>* cancel)
{
    if (!IsOpen())
        return overlapped::Result::Failed;

    DWORD rd = 0;
    const overlapped::Result result =
        overlapped::Read(m_handle, buf, 512, timeout_ms, cancel, &rd);
    if (result != overlapped::Result::Completed)
        return result;
    if (rd == 0)
        return overlapped::Result::Failed;
    len = (int)rd;
    return overlapped::Result::Completed;
}
