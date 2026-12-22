#include "InputActivity.h"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cwctype>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

// 鼠标来源分类：Raw Input 的设备路径里带接收器的 VID/PID
enum MouseKind
{
    kMouseA5 = 0,
    kMouseK5 = 1,
    kMouseOther = 2,
    kMouseUnknown = 3,
};

constexpr int kSeqKeyboard = 0;
constexpr int kSeqA5 = 1;
constexpr int kSeqK5 = 2;
constexpr int kSeqAnyMouse = 3;
constexpr int kSeqCount = 4;

struct DeviceCache
{
    HANDLE handle;
    int kind;
};

struct RawState
{
    std::atomic<unsigned long long> seq[kSeqCount]{};
    std::atomic<bool> deviceSeen[2]{}; // 0=A5 Ultra, 1=K5 Ultra
    std::atomic<bool> available{ false };
    std::atomic<DWORD> thread_id{ 0 };
    std::atomic<HWND> hwnd{ nullptr };

    std::mutex lifecycle_mutex;
    std::mutex init_mutex;
    std::condition_variable init_cv;
    bool init_done = false;
    bool init_started = false;
    std::thread thread;

    // 只在 Raw Input 窗口线程访问
    std::vector<DeviceCache> devices;
};

// 故意不析构：Plugin 析构时会显式 StopRawInput；之后若还有 reader 线程短暂
// 调用 Poll*，也只会读到仍有效的原子状态并回退轮询。
RawState& Raw()
{
    static RawState* state = new RawState();
    return *state;
}

int ClassifyMouseName(const wchar_t* name)
{
    if (!name || !*name)
        return kMouseUnknown;
    std::wstring lower;
    for (const wchar_t* p = name; *p; ++p)
        lower.push_back((wchar_t)towlower(*p));

    if (lower.find(L"vid_3837") == std::wstring::npos)
        return kMouseOther;
    if (lower.find(L"pid_100c") != std::wstring::npos)
        return kMouseA5;
    if (lower.find(L"pid_1018") != std::wstring::npos)
        return kMouseK5;
    return kMouseOther;
}

int ClassifyRawDevice(HANDLE hDevice)
{
    RawState& s = Raw();
    for (const DeviceCache& d : s.devices)
        if (d.handle == hDevice)
            return d.kind;

    int kind = kMouseUnknown;
    UINT chars = 0;
    GetRawInputDeviceInfoW(hDevice, RIDI_DEVICENAME, nullptr, &chars);
    if (chars > 0)
    {
        std::vector<wchar_t> buf((size_t)chars + 1, L'\0');
        UINT size = (UINT)buf.size();
        if (GetRawInputDeviceInfoW(hDevice, RIDI_DEVICENAME, buf.data(), &size) != (UINT)-1)
            kind = ClassifyMouseName(buf.data());
    }
    if (kind == kMouseA5)
        s.deviceSeen[0].store(true, std::memory_order_release);
    else if (kind == kMouseK5)
        s.deviceSeen[1].store(true, std::memory_order_release);
    s.devices.push_back(DeviceCache{ hDevice, kind });
    return kind;
}

void ScanPresentMouseDevices()
{
    UINT count = 0;
    if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) == (UINT)-1 || count == 0)
        return;
    std::vector<RAWINPUTDEVICELIST> list(count);
    const UINT got = GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST));
    if (got == (UINT)-1)
        return;
    for (UINT i = 0; i < got; ++i)
        if (list[i].dwType == RIM_TYPEMOUSE)
            ClassifyRawDevice(list[i].hDevice);
}

void NotifyInit(RawState& s, bool ok)
{
    {
        std::lock_guard<std::mutex> lock(s.init_mutex);
        s.init_started = ok;
        s.init_done = true;
    }
    s.init_cv.notify_all();
}

LRESULT CALLBACK RawWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_INPUT)
    {
        RAWINPUT input{};
        UINT size = sizeof(input);
        if (GetRawInputData((HRAWINPUT)lp, RID_INPUT, &input, &size, sizeof(RAWINPUTHEADER)) != (UINT)-1)
        {
            RawState& s = Raw();
            if (input.header.dwType == RIM_TYPEKEYBOARD)
            {
                s.seq[kSeqKeyboard].fetch_add(1, std::memory_order_relaxed);
            }
            else if (input.header.dwType == RIM_TYPEMOUSE)
            {
                s.seq[kSeqAnyMouse].fetch_add(1, std::memory_order_relaxed);
                const int kind = ClassifyRawDevice(input.header.hDevice);
                if (kind == kMouseA5)
                    s.seq[kSeqA5].fetch_add(1, std::memory_order_relaxed);
                else if (kind == kMouseK5)
                    s.seq[kSeqK5].fetch_add(1, std::memory_order_relaxed);
                else if (kind == kMouseUnknown)
                {
                    // 拿不到设备名时退回“任意鼠标”的语义，保证功能不丢。
                    s.seq[kSeqA5].fetch_add(1, std::memory_order_relaxed);
                    s.seq[kSeqK5].fetch_add(1, std::memory_order_relaxed);
                }
            }
        }
        return 0;
    }
    if (msg == WM_INPUT_DEVICE_CHANGE)
    {
        RawState& s = Raw();
        const HANDLE changed = (HANDLE)lp;
        if (wp == GIDC_ARRIVAL)
        {
            ClassifyRawDevice(changed);
        }
        else if (wp == GIDC_REMOVAL)
        {
            s.devices.erase(std::remove_if(s.devices.begin(), s.devices.end(),
                                           [changed](const DeviceCache& d) { return d.handle == changed; }),
                            s.devices.end());
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void RawThreadProc()
{
    RawState& s = Raw();
    const wchar_t* className = L"PeripheralBatteryRawInputWnd";

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = RawWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = className;
    const ATOM atom = RegisterClassExW(&wc);
    if (!atom && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
    {
        NotifyInit(s, false);
        return;
    }

    HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, className, L"", WS_POPUP,
                                0, 0, 0, 0, nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd)
    {
        UnregisterClassW(className, wc.hInstance);
        NotifyInit(s, false);
        return;
    }

    s.hwnd.store(hwnd);
    s.thread_id.store(GetCurrentThreadId());
    s.devices.clear();
    s.deviceSeen[0].store(false, std::memory_order_relaxed);
    s.deviceSeen[1].store(false, std::memory_order_relaxed);

    RAWINPUTDEVICE rid[2]{};
    rid[0].usUsagePage = 0x01; // Generic Desktop
    rid[0].usUsage = 0x06;     // Keyboard
    rid[0].dwFlags = RIDEV_INPUTSINK | RIDEV_DEVNOTIFY;
    rid[0].hwndTarget = hwnd;
    rid[1].usUsagePage = 0x01;
    rid[1].usUsage = 0x02;     // Mouse
    rid[1].dwFlags = RIDEV_INPUTSINK | RIDEV_DEVNOTIFY;
    rid[1].hwndTarget = hwnd;

    if (!RegisterRawInputDevices(rid, 2, sizeof(RAWINPUTDEVICE)))
    {
        DestroyWindow(hwnd);
        UnregisterClassW(className, wc.hInstance);
        s.hwnd.store(nullptr);
        s.thread_id.store(0);
        NotifyInit(s, false);
        return;
    }

    // 开机时就枚举一次鼠标设备：这样“一直闲着没动过的鼠标”也知道自己的
    // Raw Input 已被正确识别，可以直接走按设备计数，而不用退回“任意鼠标”。
    ScanPresentMouseDevices();
    s.available.store(true);
    NotifyInit(s, true);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    s.available.store(false);
    for (RAWINPUTDEVICE& dev : rid)
    {
        dev.dwFlags = RIDEV_REMOVE;
        dev.hwndTarget = nullptr;
    }
    RegisterRawInputDevices(rid, 2, sizeof(RAWINPUTDEVICE));
    s.devices.clear();
    DestroyWindow(hwnd);
    UnregisterClassW(className, wc.hInstance);
    s.hwnd.store(nullptr);
    s.thread_id.store(0);
}

// ---- Raw Input 不可用时的回退轮询（原实现） ----

bool AnyKeyDownFallback()
{
    static DWORD s_last_input_tick = 0;
    LASTINPUTINFO li{};
    li.cbSize = sizeof(li);
    if (GetLastInputInfo(&li))
    {
        if (li.dwTime == s_last_input_tick)
            return false;
        s_last_input_tick = li.dwTime;
    }

    // 跳过鼠标键（0x01..0x07），只扫键盘键
    for (int vk = 0x08; vk <= 0xFE; ++vk)
    {
        if (GetAsyncKeyState(vk) & 0x8000)
            return true;
    }
    return false;
}

bool MouseMovedOrClickedFallback(POINT& last_pos)
{
    POINT pt{};
    GetCursorPos(&pt);
    const bool moved = (pt.x != last_pos.x || pt.y != last_pos.y);
    last_pos = pt;

    static const int keys[] = { VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2 };
    for (int k : keys)
    {
        if (GetAsyncKeyState(k) & 0x8000)
            return true;
    }
    return moved;
}

} // namespace

bool inputact::StartRawInput()
{
    RawState& s = Raw();
    std::lock_guard<std::mutex> life(s.lifecycle_mutex);
    if (s.thread.joinable())
    {
        if (s.available.load())
            return true;
        s.thread.join(); // 上一轮初始化失败/线程已退出
    }

    {
        std::lock_guard<std::mutex> lock(s.init_mutex);
        s.init_done = false;
        s.init_started = false;
    }
    try
    {
        s.thread = std::thread(RawThreadProc);
    }
    catch (...)
    {
        return false;
    }

    std::unique_lock<std::mutex> lock(s.init_mutex);
    s.init_cv.wait(lock, [&s] { return s.init_done; });
    const bool ok = s.init_started;
    lock.unlock();
    if (!ok && s.thread.joinable())
        s.thread.join();
    return ok;
}

void inputact::StopRawInput()
{
    RawState& s = Raw();
    std::thread worker;
    {
        std::lock_guard<std::mutex> life(s.lifecycle_mutex);
        if (!s.thread.joinable())
            return;
        const DWORD tid = s.thread_id.load();
        if (tid)
            PostThreadMessageW(tid, WM_QUIT, 0, 0);
        worker = std::move(s.thread);
    }
    if (worker.joinable())
        worker.join();
}

bool inputact::RawInputReady()
{
    return Raw().available.load(std::memory_order_acquire);
}

bool inputact::PollKeyboard(PollState& state)
{
    RawState& s = Raw();
    if (s.available.load(std::memory_order_acquire))
    {
        const unsigned long long cur = s.seq[kSeqKeyboard].load(std::memory_order_relaxed);
        if (!state.raw)
        {
            state.raw = true;
            state.token = cur; // 忽略启动前的旧事件
            return false;
        }
        const bool active = (cur != state.token);
        state.token = cur;
        return active;
    }
    state.raw = false;
    return AnyKeyDownFallback();
}

bool inputact::PollMouse(PollState& state, MouseSource source)
{
    RawState& s = Raw();
    if (s.available.load(std::memory_order_acquire))
    {
        const int seq_index = (source == MouseSource::A5Ultra) ? kSeqA5 : kSeqK5;
        // 该设备的 Raw Input 路径尚未识别出来时，先用“任意鼠标”兜底，
        // 保证拿不到设备名/路径格式不同的系统上仍有原来的活动检测能力。
        const bool identified =
            s.deviceSeen[(seq_index == kSeqA5) ? 0 : 1].load(std::memory_order_acquire);
        const int index = identified ? seq_index : kSeqAnyMouse;
        const unsigned long long cur = s.seq[index].load(std::memory_order_relaxed);
        if (!state.raw)
        {
            state.raw = true;
            state.source = index;
            state.token = cur;
            return false;
        }
        if (state.source != index)
        {
            // 从“任意鼠标”切换到已识别的本设备：触发切换的这条事件就是新活动。
            state.source = index;
            state.token = cur;
            return true;
        }
        const bool active = (cur != state.token);
        state.token = cur;
        return active;
    }
    state.raw = false;
    return MouseMovedOrClickedFallback(state.mouse_pos);
}
