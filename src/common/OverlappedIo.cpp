#include "OverlappedIo.h"

namespace {

HANDLE ThreadEvent()
{
    // 每次 I/O 都 CreateEventW/CloseHandle 没有意义；同一线程上的传输是串行的，
    // 复用一个手动重置事件即可（线程退出时由 Holder 关闭）。
    struct Holder
    {
        HANDLE handle = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        ~Holder()
        {
            if (handle)
                CloseHandle(handle);
        }
    };
    thread_local Holder holder;
    return holder.handle;
}

overlapped::Result WaitForCompletion(HANDLE h, HANDLE event, OVERLAPPED& ov, BOOL started,
                                     DWORD timeout_ms, const std::atomic<bool>* cancel,
                                     DWORD* transferred, DWORD slice_ms)
{
    DWORD wait = WAIT_FAILED;
    overlapped::Result result = overlapped::Result::Completed;
    bool completed = started != FALSE;

    if (!completed && !cancel)
    {
        // 不需要响应取消：一次等到位，不做无意义的分片唤醒。
        wait = WaitForSingleObject(event, timeout_ms);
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
            wait = WaitForSingleObject(event, wait_ms);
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

    return result;
}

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

    HANDLE event = ThreadEvent();
    if (!event)
        return overlapped::Result::Failed;
    ResetEvent(event);

    OVERLAPPED ov{};
    ov.hEvent = event;
    const BOOL started = is_read
        ? ReadFile(h, buffer, length, nullptr, &ov)
        : WriteFile(h, buffer, length, nullptr, &ov);
    if (!started && GetLastError() != ERROR_IO_PENDING)
        return overlapped::Result::Failed;

    return WaitForCompletion(h, event, ov, started, timeout_ms, cancel, transferred, slice_ms);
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

overlapped::Result overlapped::Ioctl(HANDLE h, DWORD ioctl, const void* input, DWORD input_length,
                                     void* output, DWORD output_length, DWORD timeout_ms,
                                     const std::atomic<bool>* cancel, DWORD* transferred,
                                     DWORD slice_ms)
{
    if (transferred)
        *transferred = 0;
    if (!h || (input_length > 0 && !input) || (output_length > 0 && !output))
        return overlapped::Result::Failed;
    if (slice_ms == 0)
        slice_ms = 50;

    HANDLE event = ThreadEvent();
    if (!event)
        return overlapped::Result::Failed;
    ResetEvent(event);

    OVERLAPPED ov{};
    ov.hEvent = event;
    // const_cast 仅用于 DeviceIoControl 的输入缓冲参数；输入缓冲不会被写。
    const BOOL started = DeviceIoControl(h, ioctl, const_cast<void*>(input), input_length,
                                         output, output_length, nullptr, &ov);
    if (!started && GetLastError() != ERROR_IO_PENDING)
        return overlapped::Result::Failed;

    return WaitForCompletion(h, event, ov, started, timeout_ms, cancel, transferred, slice_ms);
}
