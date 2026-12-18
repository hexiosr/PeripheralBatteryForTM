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

bool G7Device::ReadMessage(BYTE* buf, int& len, DWORD timeout_ms)
{
    if (!IsOpen())
        return false;

    DWORD rd = 0;
    const overlapped::Result result =
        overlapped::Read(m_handle, buf, 512, timeout_ms, nullptr, &rd);
    if (result != overlapped::Result::Completed || rd == 0)
        return false;
    len = (int)rd;
    return true;
}
