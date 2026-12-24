#pragma once
// ============================================================
// Plugin.h —— 外设电量监控插件（ITMPlugin 实现）
// 单个组合显示项：外设电量显示，任务栏直接用型号名，不显示"键盘/鼠标"类别名；
// 设备清单见 common/DeviceList.h（数量、默认名、默认顺序都在那里维护）；
// 插件选项对话框中可勾选显示哪些设备并调整顺序（勾选即显示），结果持久化到 ini；
// 未勾选的设备不会启动后台读取线程。
// ============================================================
#include "PluginInterface.h"
#include "DeviceDisplay.h"
#include "BatteryReader.h"
#include "DeviceList.h"
#include "PeripheralItem.h"
#include "G87Reader.h"
#include "A5UltraReader.h"
#include "DualSenseReader.h"
#include "G7Reader.h"
#include "K5Reader.h"
#include <memory>
#include <string>

// 读取器表在构造函数里按设备索引手工填满：数量变了必须回来补表，
// 所以这里用断言把它变成编译错误，而不是运行到空指针才崩。
static_assert(kDeviceCount == 5, "新增设备时同步 Plugin 的 m_readers 与 DeviceList.h 的 kDeviceMeta");

// 一次刷新产生的完整显示状态。发布后不再修改，绘制/量宽度线程只拿 shared_ptr，
// 避免每帧深拷贝 DeviceDisplay 里的字符串。
struct DisplaySnapshot
{
    std::wstring value_text = L"DualSense: --% | GAMESIR G7 Pro: --% | MCHOSE A5 Ultra: --% | MCHOSE G87: --% | MCHOSE K5 Ultra: --%";
    std::wstring sample_text = L"DualSense: 100%\u26A1 | GAMESIR G7 Pro: \u25AE\u25AE\u25AE\u25AE\u26A1 | MCHOSE A5 Ultra: 100%\u26A1 | MCHOSE G87: 100%\u26A1 | MCHOSE K5 Ultra: 100%\u26A1";
    std::wstring tooltip;
    DeviceDisplay display[kDeviceCount];
    int display_count = 0;
    bool placeholder = false;
    // K5 Ultra 板载配置：index 为当前生效的 0..2（-1 = 尚未读到）
    int k5_board_index = -1;
    std::wstring k5_board_names[3];
    bool k5_online = false; // 检测到在线的 K5 Ultra
};

class Plugin : public ITMPlugin
{
public:
    static Plugin& Instance();
    ~Plugin();

    // ITMPlugin
    virtual IPluginItem* GetItem(int index) override;
    virtual void DataRequired() override;
    virtual const wchar_t* GetInfo(PluginInfoIndex index) override;
    virtual const wchar_t* GetTooltipInfo() override;
    virtual void OnInitialize(ITrafficMonitor* pApp) override;
    virtual OptionReturn ShowOptionsDialog(void* hParent) override;
    virtual void* GetPluginIcon() override;

    // 供显示项使用：取一份不可变快照的共享引用（只在锁内复制 shared_ptr）。
    // TrafficMonitor 的绘制与 DataRequired 不在同一个线程上（实测绘制线程量宽度时
    // 数据线程正在重写这些 std::wstring，同一次赋值会先释放旧缓冲再分配新缓冲，
    // 中间态是「指针为空、容量还是旧的」，读方一旦撞上就 wcslen(nullptr) 崩溃）。
    // 因此刷新侧整段构造新快照后原子发布，读取侧拿到快照后不再与刷新线程共享可变状态。
    std::shared_ptr<const DisplaySnapshot> GetDisplaySnapshot() const;
    std::wstring ValueTextCopy() const;
    std::wstring SampleTextCopy() const;
    std::wstring TooltipCopy() const;
    // K5 Ultra 板载配置：显示名（空名用「板载N」兜底）、当前索引、切换请求
    std::wstring K5BoardLabel(int index) const;
    int K5BoardIndex() const;
    bool K5BoardOnline() const; // 是否检测到在线的 K5 Ultra（未检测到时不允许切换板载）
    void RequestK5BoardCycle();
    void RequestK5BoardSelect(int index);
    void RequestK5BoardNamesRefresh();
    // 全部设备取消勾选：任务栏保留占位项，否则条目消失就无法右键打开设置
    bool Placeholder() const;

    void SetOptionChanged(bool v) { m_option_changed = v; }
    void ApplyOptionsNow() { RefreshDisplay(); } // 选项确定后立即刷新显示
    void LoadConfig();
    void SyncReaders();              // 勾选才查询：按勾选状态启停各设备 Reader

    // 选项对话框工作副本：勾选/排序只改副本，点"确定"才写回保存生效
    void DlgBegin();                 // 打开对话框时拷贝当前配置
    void DlgApply();                 // 确定：写回配置、保存并刷新显示
    bool DlgShowFor(int dev) const { return dev >= 0 && dev < kDeviceCount ? m_dlg_show[dev] : false; }
    void DlgToggle(int dev) { if (dev >= 0 && dev < kDeviceCount) m_dlg_show[dev] = !m_dlg_show[dev]; }
    int DlgOrderAt(int i) const { return m_dlg_order[i]; }
    void DlgMoveUp(int dev);
    void DlgMoveDown(int dev);
    void DlgRestoreDefaultOrder();
    void DlgRestoreDefault();
    void SaveConfig();

private:
    Plugin(); // 预填自绘显示数组（名称来自 PluginConfig）
    Plugin(const Plugin&) = delete;

    void RefreshDisplay();
    void BuildValueText(const BatterySnapshot& snap, std::wstring& out, const std::wstring& no_read,
                        bool bars_only);
    void BuildTooltip(const std::wstring& label, const wchar_t* icon, const BatterySnapshot& snap,
                      std::wstring& out);

private:
    static Plugin m_instance;

    PeripheralItem m_item;
    G87Reader m_g87_reader;
    A5UltraReader m_a5_reader;
    DualSenseReader m_ds_reader;
    G7Reader m_g7_reader;
    K5Reader m_k5_reader;
    IBatteryReader* m_readers[kDeviceCount] = {}; // 设备索引 → 读取器（构造时填满）
    bool m_reader_started[kDeviceCount] = {};     // 各设备 Reader 是否已启动（勾选才查询）

    ITrafficMonitor* m_app = nullptr;
    bool m_show[kDeviceCount] = {};    // 设备勾选状态（默认只勾选 DS5，见 DeviceList.h）
    int m_order[kDeviceCount] = {};    // 显示顺序（设备索引，默认按字母序）
    bool m_dlg_show[kDeviceCount];     // 选项对话框工作副本
    int m_dlg_order[kDeviceCount];
    bool m_option_changed = false;

    // 显示状态（含文本、自绘数据）由数据线程整份发布、绘制线程取共享引用。
    // 这里用 SRWLOCK 而不是 std::mutex：不依赖 CRT 初始化顺序，静态对象里也安全。
    std::shared_ptr<const DisplaySnapshot> m_disp_snapshot;
    mutable SRWLOCK m_disp_lock = SRWLOCK_INIT;
};

#ifdef __cplusplus
extern "C" {
#endif
    __declspec(dllexport) ITMPlugin* TMPluginGetInstance();
#ifdef __cplusplus
}
#endif
