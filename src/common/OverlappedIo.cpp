#include "OverlappedIo.h"

namespace {

overlapped::Result Transfer(HANDLE h, void* buffer, DWORD length, DWORD timeout_ms,
                            const std::atomic<bool>* cancel, DWORD* transferred,
                            DWORD slice_ms, bool is_read)
{
    if (transferred)
        *transferred = 0;
    if (!h || !buffer || length == 0)
        return overlapped::Result::Failed;
    if (slice_ms == 0)
        slice_ms = 50;

    HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!event)
        return overlapped::Result::Failed;

    OVERLAPPED ov{};
    ov.hEvent = event;
    const BOOL started = is_read
        ? ReadFile(h, buffer, length, nullptr, &ov)
        : WriteFile(h, buffer, length, nullptr, &ov);
    if (!started && GetLastError() != ERROR_IO_PENDING)
    {
        CloseHandle(event);
        return overlapped::Result::Failed;
    }

    overlapped::Result result = overlapped::Result::Completed;
    bool completed = started != FALSE;
    if (!completed && !cancel)
    {
        // 不需要响应取消：一次等到位，不做无意义的分片唤醒。
        const DWORD wait = WaitForSingleObject(event, timeout_ms);
        if (wait == WAIT_OBJECT_0)
            completed = true;
        else if (wait == WAIT_TIMEOUT)
            result = overlapped::Result::TimedOut;
        else
            result = overlapped::Result::Failed;
    }
    else if (!completed)
    {
        const ULONGLONG deadline = GetTickCount64() + timeout_ms;
        for (;;)
        {
            if (cancel && cancel->load())
            {
                result = overlapped::Result::Cancelled;
                break;
            }
            const ULONGLONG now = GetTickCount64();
            if (now >= deadline)
            {
                result = overlapped::Result::TimedOut;
                break;
            }
            const ULONGLONG remain = deadline - now;
            const DWORD wait_ms = remain < slice_ms ? static_cast<DWORD>(remain) : slice_ms;
            const DWORD wait = WaitForSingleObject(event, wait_ms);
            if (wait == WAIT_OBJECT_0)
            {
                completed = true;
                break;
            }
            if (wait == WAIT_TIMEOUT)
                continue;
            result = overlapped::Result::Failed;
            break;
        }
    }

    DWORD io_bytes = 0;
    if (completed)
    {
        if (GetOverlappedResult(h, &ov, &io_bytes, FALSE))
        {
            if (transferred)
                *transferred = io_bytes;
            result = overlapped::Result::Completed;
        }
        else
        {
            result = overlapped::Result::Failed;
        }
    }
    else
    {
        // 必须等取消完成：否则内核仍可能在返回后写栈上的 OVERLAPPED / 缓冲区。
        CancelIo(h);
        DWORD ignored = 0;
        GetOverlappedResult(h, &ov, &ignored, TRUE);
    }

    CloseHandle(event);
    return result;
}

} // namespace

overlapped::Result overlapped::Read(HANDLE h, void* buffer, DWORD length, DWORD timeout_ms,
                                    const std::atomic<bool>* cancel, DWORD* transferred,
                                    DWORD slice_ms)
{
    return Transfer(h, buffer, length, timeout_ms, cancel, transferred, slice_ms, true);
}

overlapped::Result overlapped::Write(HANDLE h, const void* buffer, DWORD length, DWORD timeout_ms,
                                     const std::atomic<bool>* cancel, DWORD* transferred,
                                     DWORD slice_ms)
{
    // const_cast 仅用于转发到 Win32 的 LPVOID 参数；WriteFile 不会写这块输入缓冲。
    return Transfer(h, const_cast<void*>(buffer), length, timeout_ms, cancel, transferred, slice_ms, false);
}
