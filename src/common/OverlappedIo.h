#pragma once
// ============================================================
// OverlappedIo.h —— 可超时 / 可取消的重叠 I/O 公共封装
//
// 键盘、K5、DualSense、G7 各自手写过 WaitForSingleObject + CancelIo。
// 统一后：
//   - 句柄必须以 FILE_FLAG_OVERLAPPED 打开；
//   - 超时或取消时先 CancelIo，再等 I/O 真正完成才返回，避免内核仍在使用
//     已离开作用域的 OVERLAPPED；
//   - 分片等待期间检查 cancel，Stop() 后线程能尽快退出。
// ============================================================
#include <windows.h>
#include <atomic>

namespace overlapped {

enum class Result
{
    Completed, // 操作成功完成，transferred 有效
    TimedOut,  // 等满 timeout_ms
    Cancelled, // cancel 置位
    Failed,    // 同步失败 / 等待失败 / 完成失败
};

// 发起异步 ReadFile 并等待至多 timeout_ms。transferred 可为空。
Result Read(HANDLE h, void* buffer, DWORD length, DWORD timeout_ms,
            const std::atomic<bool>* cancel, DWORD* transferred, DWORD slice_ms = 50);

// 发起异步 WriteFile 并等待至多 timeout_ms。transferred 可为空。
Result Write(HANDLE h, const void* buffer, DWORD length, DWORD timeout_ms,
             const std::atomic<bool>* cancel, DWORD* transferred, DWORD slice_ms = 50);

// 发起异步 DeviceIoControl（例如 IOCTL_HID_GET_FEATURE / SET_FEATURE）并等待至多 timeout_ms。
// 输入/输出缓冲按 IOCTL 的约定传入；transferred 可为空。
Result Ioctl(HANDLE h, DWORD ioctl, const void* input, DWORD input_length,
             void* output, DWORD output_length, DWORD timeout_ms,
             const std::atomic<bool>* cancel, DWORD* transferred, DWORD slice_ms = 50);

} // namespace overlapped
