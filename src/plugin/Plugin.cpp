#include "Plugin.h"
#include "PluginConfig.h"
#include "VersionCheck.h" // 版本宏 + 一致性断言（Version.h 只有宏，供 rc 使用）
#include "InputActivity.h"
#include <windows.h>

extern HMODULE g_hDllModule; // dllmain.cpp：本 DLL 模块句柄

// ============ 设备条目 ============
// 设备清单（数量、默认名、默认顺序、元数据）统一在 common/DeviceList.h 维护；
// 本文件只负责把各 Reader 按设备索引填进 m_readers 并调度它们的启停。

Plugin Plugin::m_instance;

Plugin::Plugin()
{
    // 设备索引 → 读取器（数量变化由 Plugin.h 的 static_assert 拦下）
    m_readers[0] = &m_ds_reader;    // DS5
    m_readers[1] = &m_g7_reader;    // GAMESIR G7 Pro
    m_readers[2] = &m_a5_reader; // MCHOSE A5 Ultra
    m_readers[3] = &m_g87_reader;   // MCHOSE G87
    m_readers[4] = &m_k5_reader;    // MCHOSE K5 Ultra

    // 预填显示数组：首次 DataRequired 之前，自绘也能按完整布局计算宽度
    for (int i = 0; i < kDeviceCount; ++i)
    {
        m_show[i] = kDefaultShow[i];
        m_order[i] = kDefaultOrder[i];
    }
    auto initial = std::make_shared<DisplaySnapshot>();
    for (int i = 0; i < kDeviceCount; ++i)
    {
        const int dev = m_order[i];
        if (m_show[dev])
            initial->display[initial->display_count++].name = PluginConfig::Instance().Name(dev);
    }
    m_disp_snapshot = std::move(initial);
}

Plugin& Plugin::Instance()
{
    return m_instance;
}

Plugin::~Plugin()
{
    // 先停 Raw Input 窗口线程；之后各 Reader 的析构会 Stop + join 自己的工作线程，
    // 期间即使再 Poll 也只会回退到轮询，不会访问已释放的状态。
    inputact::StopRawInput();
}

IPluginItem* Plugin::GetItem(int index)
{
    switch (index)
    {
    case 0: return &m_item;    // 外设电量显示（组合键盘 / 鼠标 / 手柄）
    default: return nullptr;
    }
}

void Plugin::DataRequired()
{
    // 勾选才查询：按当前勾选启动各设备的后台读取线程
    SyncReaders();

    RefreshDisplay();
}


const wchar_t* Plugin::GetInfo(PluginInfoIndex index)
{
    switch (index)
    {
    case TMI_NAME:
        return L"外设电量显示";
    case TMI_DESCRIPTION:
        return L"在任务栏显示无线键盘、鼠标与手柄的电量";
    case TMI_AUTHOR:
        return L"ziphooo";
    case TMI_COPYRIGHT:
        return L"MIT License";
    case TMI_VERSION:
        return L"" PB_VERSION_STRING; // 版本号唯一来源：common/Version.h
    default:
        break;
    }
    return L"";
}

const wchar_t* Plugin::GetTooltipInfo()
{
    // 宿主拿到的指针要一直有效到它用完为止，不能直接交内部缓冲
    // （刷新线程会换掉快照，旧字符串的底层缓冲随时可能被释放）
    static thread_local std::wstring buf;
    buf = TooltipCopy();
    return buf.c_str();
}

void Plugin::OnInitialize(ITrafficMonitor* pApp)
{
    m_app = pApp;
    LoadConfig();
    inputact::StartRawInput(); // 失败时各 Reader 自动回退到轮询
}

// ============ 选项配置（勾选显示哪些设备，存 ini） ============

// 老版本写出的 ini 没有 BOM，Windows 会按 ANSI（GBK）读写，UTF-8 编辑器打开时中文全是乱码。
// 首次加载时把文件整体转成带 BOM 的 UTF-16LE，之后 WritePrivateProfileStringW 也会按 Unicode 写。
static void EnsureIniUnicode(const std::wstring& path)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        // 文件还不存在：先建一个只有 BOM 的空文件，后续写入即为 UTF-16
        h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return;
        const WORD bom = 0xFEFF;
        DWORD written = 0;
        WriteFile(h, &bom, 2, &written, nullptr);
        CloseHandle(h);
        return;
    }

    LARGE_INTEGER size{};
    GetFileSizeEx(h, &size);
    if (size.QuadPart <= 0 || size.QuadPart > 4 * 1024 * 1024)
    {
        CloseHandle(h);
        return;
    }
    std::string raw((size_t)size.QuadPart, '\0');
    DWORD read = 0;
    BOOL ok = ReadFile(h, &raw[0], (DWORD)raw.size(), &read, nullptr);
    CloseHandle(h);
    if (!ok || read < 2)
        return;

    const unsigned char b0 = (unsigned char)raw[0];
    const unsigned char b1 = (unsigned char)raw[1];
    if (b0 == 0xFF && b1 == 0xFE)
        return; // 已经是 UTF-16LE

    UINT cp = CP_ACP;
    int skip = 0;
    if (read >= 3 && b0 == 0xEF && b1 == 0xBB && (unsigned char)raw[2] == 0xBF)
    {
        cp = CP_UTF8;
        skip = 3;
    }
    int n = MultiByteToWideChar(cp, 0, raw.data() + skip, (int)read - skip, nullptr, 0);
    if (n <= 0)
        return;
    std::wstring text((size_t)n, L'\0');
    MultiByteToWideChar(cp, 0, raw.data() + skip, (int)read - skip, &text[0], n);
    text.insert(text.begin(), L'\uFEFF');

    h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return;
    DWORD written = 0;
    WriteFile(h, text.data(), (DWORD)(text.size() * sizeof(wchar_t)), &written, nullptr);
    CloseHandle(h);
}

void Plugin::LoadConfig()
{
    if (!m_app)
        return;
    std::wstring path = m_app->GetPluginConfigDir();
    path += L"\\PeripheralBattery.ini";

    EnsureIniUnicode(path);

    // 玩家自定义的刷新 / 外观 / 文案参数（[Advanced] 段）
    PluginConfig::Instance().SetIniPath(path);
    PluginConfig::Instance().Load();

    // 勾选：show{id}=0/1（按设备 id 持久化，新增设备自动多一个 key）
    wchar_t buf[16];
    for (int d = 0; d < kDeviceCount; ++d)
    {
        wchar_t key[16];
        swprintf_s(key, L"show%d", d);
        m_show[d] = kDefaultShow[d];
        if (GetPrivateProfileStringW(L"Options", key, kDefaultShow[d] ? L"1" : L"0", buf, 16, path.c_str()) > 0)
            m_show[d] = (buf[0] == L'1');
    }

    // 显示顺序：order=1,3,2,0（设备索引，逗号分隔；默认按型号字母序）
    wchar_t ord[64];
    for (int i = 0; i < kDeviceCount; ++i)
        m_order[i] = kDefaultOrder[i];
    if (GetPrivateProfileStringW(L"Options", L"order", L"", ord, 64, path.c_str()) > 0)
    {
        int idx = 0;
        wchar_t* ctx = nullptr;
        wchar_t* tok = wcstok_s(ord, L",", &ctx);
        while (tok && idx < kDeviceCount)
        {
            int dev = _wtoi(tok);
            if (dev >= 0 && dev < kDeviceCount)
                m_order[idx++] = dev;
            tok = wcstok_s(nullptr, L",", &ctx);
        }
        // 去重补全（保证每个设备恰好出现一次）
        bool seen[kDeviceCount] = {};
        int cnt = 0;
        for (int i = 0; i < kDeviceCount; ++i)
            if (!seen[m_order[i]])
            {
                seen[m_order[i]] = true;
                m_order[cnt++] = m_order[i];
            }
        for (int d = 0; d < kDeviceCount; ++d)
            if (!seen[d])
                m_order[cnt++] = d;
    }
}

void Plugin::SaveConfig()
{
    if (!m_app)
        return;
    std::wstring path = m_app->GetPluginConfigDir();
    path += L"\\PeripheralBattery.ini";
    EnsureIniUnicode(path); // 兜底：运行期间文件被删掉时重建，保证仍以 UTF-16 写入
    for (int d = 0; d < kDeviceCount; ++d)
    {
        wchar_t key[16];
        swprintf_s(key, L"show%d", d);
        WritePrivateProfileStringW(L"Options", key, m_show[d] ? L"1" : L"0", path.c_str());
    }
    wchar_t ord[64];
    swprintf_s(ord, L"%d", m_order[0]);
    for (int i = 1; i < kDeviceCount; ++i)
    {
        wchar_t seg[16];
        swprintf_s(seg, L",%d", m_order[i]);
        wcscat_s(ord, seg);
    }
    WritePrivateProfileStringW(L"Options", L"order", ord, path.c_str());
    PluginConfig::Instance().Save();
}

// ============ 选项对话框工作副本 ============

void Plugin::DlgBegin()
{
    memcpy(m_dlg_show, m_show, sizeof(m_show));
    memcpy(m_dlg_order, m_order, sizeof(m_order));
}

void Plugin::DlgApply()
{
    memcpy(m_show, m_dlg_show, sizeof(m_show));
    memcpy(m_order, m_dlg_order, sizeof(m_order));
    SaveConfig();
    ApplyOptionsNow();
    SyncReaders(); // 勾选才查询：按最新勾选启动/停止设备 Reader
}

void Plugin::SyncReaders()
{
    for (int d = 0; d < kDeviceCount; ++d)
    {
        if (m_show[d] == m_reader_started[d])
            continue;
        if (m_show[d])
            m_readers[d]->Start();
        else
            m_readers[d]->Stop(); // 非阻塞：线程自行退出，join 推迟到下次 Start / 析构
        m_reader_started[d] = m_show[d];
    }
}

void Plugin::DlgMoveUp(int dev)
{
    for (int i = 0; i < kDeviceCount; ++i)
    {
        if (m_dlg_order[i] == dev && i > 0)
        {
            std::swap(m_dlg_order[i], m_dlg_order[i - 1]);
            return;
        }
    }
}

void Plugin::DlgMoveDown(int dev)
{
    for (int i = 0; i < kDeviceCount; ++i)
    {
        if (m_dlg_order[i] == dev && i < kDeviceCount - 1)
        {
            std::swap(m_dlg_order[i], m_dlg_order[i + 1]);
            return;
        }
    }
}

void Plugin::DlgRestoreDefaultOrder()
{
    for (int i = 0; i < kDeviceCount; ++i)
        m_dlg_order[i] = kDefaultOrder[i];
}

void Plugin::DlgRestoreDefault()
{
    for (int d = 0; d < kDeviceCount; ++d)
    {
        m_dlg_show[d] = kDefaultShow[d];
        m_dlg_order[d] = kDefaultOrder[d];
    }
}

void* Plugin::GetPluginIcon()
{
    // 任务栏插件管理列表按小图标尺寸显示；按当前 DPI 取对应尺寸避免缩放发虚
    static HICON icon = (HICON)LoadImageW(g_hDllModule, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                         GetSystemMetrics(SM_CXSMICON),
                                         GetSystemMetrics(SM_CYSMICON),
                                         LR_DEFAULTCOLOR);
    return icon;
}

ITMPlugin* TMPluginGetInstance()
{
    return &Plugin::Instance();
}
