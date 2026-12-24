#include "Plugin.h"
#include "PluginConfig.h"
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

// ============ 选项设置对话框（Fluent 风格自绘） ============
// 左侧设备列表（开关）+ 右侧详情（纯文字页签）+ 底部全局布局。
// 所有标签/说明/卡片都由父窗口用 GDI/GDI+ 绘制，只有输入框、按钮、列表和
// 色块是子控件；外观参考 WinUI Gallery / Windows 11 Settings 的浅色卡片风格。

namespace {

constexpr UINT IDC_DEVLIST = 500;
constexpr UINT IDC_BOARDLIST = 501;
constexpr UINT IDC_UP = 600;
constexpr UINT IDC_DOWN = 601;
constexpr UINT IDC_RESET = 602;
constexpr UINT IDC_RENAME = 603;
constexpr UINT IDC_RENAME_OK = 604;
constexpr UINT IDC_RENAME_CANCEL = 605;
constexpr UINT IDC_DEV_RESET = 606;
constexpr UINT IDC_TITLE_CLOSE = 607;
constexpr UINT IDC_RESET_ORDER = 608;
constexpr UINT_PTR kRenameBlurTimer = 1;
constexpr UINT_PTR kApplyFeedbackTimer = 2;
constexpr UINT kApplyFeedbackMs = 1600;
constexpr UINT IDC_DEVNAME = 590;
constexpr UINT IDC_OK = 700;
constexpr UINT IDC_CANCEL = 701;
constexpr UINT IDC_APPLY = 702;
constexpr int kBoardCount = 3;
constexpr UINT_PTR kBoardPollTimer = 3;
constexpr UINT_PTR kTabAnimTimer = 4;
constexpr UINT_PTR kSwitchAnimTimer = 5;
constexpr UINT_PTR kThemeAnimTimer = 6;

constexpr int kRefFieldsCount = 19;
constexpr UINT IDC_REF0 = 800;      // 800..818：刷新策略
constexpr UINT IDC_NUM0 = 880;      // 880..899：外观数值 dev*4 + i
constexpr UINT IDC_NOREAD0 = 910;   // 910..914：无数据时显示的文本
constexpr UINT IDC_SHOW_SEP = 916;
constexpr UINT IDC_DBLCLICK_OPEN = 917;
constexpr UINT IDC_THEME_SEG = 918;
constexpr UINT IDC_SHOWPCT0 = 920;  // 920..924：显示百分号
constexpr UINT IDC_LAY0 = 930;      // 930..931：设备间距 / 左右边距
constexpr UINT IDC_COLOR0 = 950;    // 950..979：外观配色 dev*6 + slot

constexpr int kColorRowsCount = 3;
constexpr int kColorCount = 6;
constexpr int kChipCount = kDeviceCount * kColorCount;
constexpr size_t kNoReadMax = 15;
constexpr size_t kDevNameMax = 31;

// ---- 颜色：浅色 / 深色液态玻璃调色板 ----
// 对话框里所有文字与基础色都通过下面这组函数取色，切换深浅色时只改 g_dark_ui。
bool g_dark_ui = false;
int g_theme_mode = 0;               // 0 跟随系统 / 1 浅色 / 2 深色
HWND g_theme_seg = nullptr;
int g_theme_hover = -1;
bool g_theme_pressed = false;
// 主题三档分段导航沿用页签的液态玻璃透镜：按压 / 拖动 / 切换时鼓起折射。
bool g_theme_lens_active = false;
bool g_theme_dragging = false;
bool g_theme_moved = false;
bool g_theme_keyboard_focus = false;
int g_theme_down_x = 0;
int g_theme_down_y = 0;
int g_theme_down_slot = -1;
float g_theme_pill_pos = 0.0f;
float g_theme_lens_swell = 0.0f;
float g_theme_pointer_x = 0.0f;
bool g_theme_anim_active = false;
bool g_theme_anim_settle = true;
bool g_theme_anim_overshoot = false;
float g_theme_anim_from_pos = 0.0f;
float g_theme_anim_to_pos = 0.0f;
float g_theme_anim_from_swell = 0.0f;
float g_theme_anim_to_swell = 0.0f;
float g_theme_anim_peak = 0.0f;
ULONGLONG g_theme_anim_start = 0;
int g_theme_anim_ms = 260;

bool SystemPrefersDarkTheme()
{
    DWORD val = 1, cb = sizeof(val);
    LONG r = RegGetValueW(HKEY_CURRENT_USER,
                          L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                          L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &val, &cb);
    return r == ERROR_SUCCESS && val == 0;
}

bool ResolveDarkUi(int mode)
{
    if (mode == 1)
        return false;
    if (mode == 2)
        return true;
    return SystemPrefersDarkTheme();
}

inline COLORREF InkColor() { return g_dark_ui ? RGB(255, 255, 255) : RGB(15, 23, 42); }
inline COLORREF Ink2Color() { return g_dark_ui ? RGB(255, 255, 255) : RGB(51, 65, 85); }
inline COLORREF MutedColor() { return g_dark_ui ? RGB(203, 213, 225) : RGB(100, 116, 139); }
inline COLORREF FaintColor() { return g_dark_ui ? RGB(148, 163, 184) : RGB(148, 163, 184); }
inline COLORREF AccentColor() { return g_dark_ui ? RGB(96, 165, 250) : RGB(37, 99, 235); }
inline COLORREF AccentDarkColor() { return g_dark_ui ? RGB(255, 255, 255) : RGB(29, 78, 216); }
inline COLORREF AccentSoftColor() { return g_dark_ui ? RGB(30, 58, 95) : RGB(234, 242, 255); }
inline COLORREF LineColor() { return g_dark_ui ? RGB(51, 65, 85) : RGB(226, 232, 240); }
inline COLORREF InputBorderColor() { return g_dark_ui ? RGB(58, 75, 104) : RGB(221, 224, 241); }
inline COLORREF FieldFillColor() { return g_dark_ui ? RGB(36, 44, 64) : RGB(246, 248, 255); }
inline COLORREF DialogBgColor() { return g_dark_ui ? RGB(7, 11, 22) : RGB(243, 246, 251); }
inline COLORREF WarmColor() { return g_dark_ui ? RGB(251, 191, 36) : RGB(180, 83, 9); }
#define kInk InkColor()
#define kInk2 Ink2Color()
#define kMuted MutedColor()
#define kFaint FaintColor()
#define kAccent AccentColor()
#define kAccentDark AccentDarkColor()
#define kAccentSoft AccentSoftColor()
#define kLine LineColor()
#define kInputBorder InputBorderColor()
#define kDialogBg DialogBgColor()
#define kWarm WarmColor()
// 无系统标题栏/边框：客户区天然铺满整扇窗，顶部 40px 自绘液态玻璃标题栏（含关闭按钮）。
// 不用 WS_THICKFRAME：该样式在对话框过程里会留下非客户区黑边，拖动改由标题栏显式触发原生移动。
constexpr DWORD kDlgStyle = WS_POPUP | WS_SYSMENU | WS_CLIPCHILDREN;
constexpr const wchar_t* kDeviceListClass = L"PeripheralBattery.DeviceList";
constexpr const wchar_t* kBoardListClass = L"PeripheralBattery.BoardList";

// ---- 缩放与尺寸 ----
int g_dpi = 96;
int S(int v) { return MulDiv(v, g_dpi, 96); }
int Max2(int a, int b) { return a > b ? a : b; }
int Min2(int a, int b) { return a < b ? a : b; }

struct DlgLayout
{
    int w = 0, h = 0;
    int margin = 0;
    int field_h = 0, field_inset = 0;

    // 顶部自绘标题栏（与背景渐变连成一体）
    int title_h = 0;
    int title_close_x = 0, title_close_y = 0, title_close_w = 0, title_close_h = 0;

    // 三张主卡片
    int left_x = 0, left_y = 0, left_w = 0, left_h = 0, left_pad = 0;
    int right_x = 0, right_y = 0, right_w = 0, right_h = 0, right_pad = 0;
    int bottom_x = 0, bottom_y = 0, bottom_w = 0, bottom_h = 0, bottom_pad = 0;
    int content_x = 0, content_w = 0;

    // 左侧设备卡片
    int left_title_y = 0, left_sub_y = 0;
    int list_x = 0, list_y = 0, list_w = 0, list_h = 0, row_h = 0;
    int reorder_y = 0, reorder_h = 0, reorder_gap = 0, reorder_w = 0;
    int reset_order_y = 0, reset_order_h = 0;
    int hint_y = 0, hint_h = 0;

    // 右侧设备头部
    int name_x = 0, name_y = 0, name_h = 0;
    int rename_x = 0, rename_y = 0, rename_w = 0, rename_h = 0;
    int name_act_w = 0, name_ok_x = 0, name_cancel_x = 0;
    int name_field_x = 0, name_field_y = 0, name_field_w = 0, name_field_h = 0;
    int name_edit_x = 0, name_edit_y = 0, name_edit_w = 0, name_edit_h = 0;

    // 页签
    int tab_x = 0, tab_y = 0, tab_w = 0, tab_h = 0, tab_inset = 0;
    int tab_btn_y = 0, tab_btn_h = 0, tab_btn_w = 0, tab_btn_x[3] = {};
    int devreset_x = 0, devreset_y = 0, devreset_w = 0, devreset_h = 0;
    int body_y = 0;

    // 外观页
    int sec1_title_y = 0, sec1_card_y = 0, sec1_card_h = 0;
    int num_col_x[2] = {}, num_lbl_y[2] = {}, num_field_x[2] = {}, num_field_y[2] = {};
    int num_cell_w = 0, num_row_h = 0, num_field_w = 0;

    int sec2_title_y = 0, sec2_card_y = 0, sec2_card_h = 0;
    int color_head_y = 0, color_row_y[2] = {};
    int color_lbl_x = 0, color_lbl_w = 0;
    int color_chip_x[3] = {}, color_chip_w = 0, color_chip_h = 0;

    int bottom_row_y = 0, bottom_row_h = 0;
    int showpct_x = 0, showpct_y = 0, showpct_w = 0, showpct_h = 0;
    int noread_lbl_x = 0, noread_field_x = 0, noread_field_y = 0;
    int noread_field_w = 0, noread_field_h = 0;

    // 刷新策略页
    int ref_title_y = 0, ref_sub_y = 0, ref_card_y = 0, ref_card_h = 0;
    int ref_x[2] = {}, ref_field_x[2] = {}, ref_field_w = 0;
    int ref_cell_w = 0, ref_row_h = 0;
    int ref_lbl_y[8] = {}, ref_field_y[8] = {};
    int ref_callout_y = 0, ref_callout_h = 0;
    int ref_callout_pad = 0, ref_callout_icon = 0, ref_callout_text_x = 0;
    int ref_callout_text_w = 0, ref_callout_title_h = 0, ref_callout_body_h = 0;

    // 板载配置页（K5 Ultra）：标题/副标题由父窗口画，行交给自绘的板载列表子窗口
    int board_title_y = 0, board_sub_y = 0;
    int board_list_x = 0, board_list_y = 0, board_list_w = 0, board_list_h = 0;
    int board_slot_h = 0;

    // 底部全局布局
    int g_lbl_x[2] = {}, g_lbl_w = 0, g_ed_x[2] = {}, g_ed_w = 0;
    int g_field_y = 0, g_field_h = 0;
    int g_tog_x[2] = {}, g_tog_w[2] = {}, g_tog_y = 0, g_tog_h = 0;
    int g_theme_x = 0, g_theme_y = 0, g_theme_w = 0, g_theme_h = 0;
    int g_reset_x = 0, g_reset_y = 0, g_reset_w = 0, g_reset_h = 0;

    // 底部按钮
    int btn_y = 0, btn_h = 0;
    int btn_ok_x = 0, btn_ok_w = 0;
    int btn_apply_x = 0, btn_apply_w = 0;
    int btn_cancel_x = 0, btn_cancel_w = 0;
};
DlgLayout g_lay;

int g_cur_dev = 0;
int g_cur_tab = 0;
std::wstring g_board_ui_key;
bool g_board_ui_key_valid = false;
int g_board_ui_pending = -1;          // 已点击、等待后台确认的板载索引
ULONGLONG g_board_ui_pending_since = 0;
int g_board_hover_row = -1;           // 板载列表悬停行（0..2 板载，3 开关行）
int g_board_focus_row = -1;           // 键盘焦点行
bool g_board_dblclick_cycle = true;   // 对话框工作副本：双击 K5 Ultra 电量段切换板载

int BoardUiSelected()
{
    // 点击后先按目标索引显示，不等 HID 读回；后台确认失败才回退。
    if (g_board_ui_pending >= 0)
        return g_board_ui_pending;
    return Plugin::Instance().K5BoardIndex();
}

// 没检测到在线的 K5 Ultra 时板载页只给提示，不允许切换。
bool BoardAvailable()
{
    return Plugin::Instance().K5BoardOnline();
}

HFONT g_font_base = nullptr;
HFONT g_font_small = nullptr;
HFONT g_font_section = nullptr;
HFONT g_font_list = nullptr;
HFONT g_font_name = nullptr;

struct RefField
{
    const wchar_t* label;
    int lo, hi;
    int RefreshConfig::* member;
    int dev;
    const wchar_t* tip;
};

const RefField kRefFields[kRefFieldsCount] = {
    { L"休眠判定", 1, 86400, &RefreshConfig::kb_wake_ms, 3,
      L"闲置满这么多秒后的第一次按键算唤醒，并立刻查询一次电量；连续打字时不会误触发。默认 60 秒。" },
    { L"使用判定", 1, 86400, &RefreshConfig::kb_active_ms, 3,
      L"最近这么多秒内有按键就算正在使用，期间按「刷新间隔」查询。默认 30 秒。" },
    { L"刷新间隔", 1, 86400, &RefreshConfig::kb_refresh_ms, 3,
      L"使用中每隔这么多秒查询一次电量。默认 5 秒。" },
    { L"最短查询间隔", 1, 86400, &RefreshConfig::kb_cooldown_ms, 3,
      L"两次查询之间至少隔这么多秒，防止刚唤醒就连续查询。默认 2 秒。" },
    { L"重试间隔", 1, 86400, &RefreshConfig::kb_reconnect_ms, 3,
      L"设备打不开（接收器没插好或被占用）时隔多久重试；期间保留最后一次读数。默认 3 秒。" },
    { L"休眠判定", 1, 86400, &RefreshConfig::ms_wake_ms, 2,
      L"这么久没有移动或点击后的第一次操作算唤醒，并立刻采集一次电量。默认 120 秒。" },
    { L"使用判定", 1, 86400, &RefreshConfig::ms_active_ms, 2,
      L"最近这么多秒内有移动、滚轮或点击就算正在使用，期间按「刷新间隔」采集。默认 30 秒。" },
    { L"刷新间隔", 1, 86400, &RefreshConfig::ms_refresh_ms, 2,
      L"使用中每隔这么多秒采集一次电量。默认 5 秒。" },
    { L"最短查询间隔", 1, 86400, &RefreshConfig::ms_cooldown_ms, 2,
      L"两次采集之间至少隔这么多秒。默认 2 秒。" },
    { L"休眠判定", 1, 86400, &RefreshConfig::k5_wake_ms, 4,
      L"这只鼠标这么久没有移动或点击后的第一次操作算唤醒，并立刻采集一次电量。默认 120 秒。" },
    { L"使用判定", 1, 86400, &RefreshConfig::k5_active_ms, 4,
      L"最近这么多秒内有移动、滚轮或点击就算正在使用，期间按「刷新间隔」采集。默认 30 秒。" },
    { L"刷新间隔", 1, 86400, &RefreshConfig::k5_refresh_ms, 4,
      L"使用中每隔这么多秒采集一次电量。默认 5 秒。" },
    { L"最短查询间隔", 1, 86400, &RefreshConfig::k5_cooldown_ms, 4,
      L"两次采集之间至少隔这么多秒。默认 2 秒。" },
    { L"断开判定", 1, 86400, &RefreshConfig::g7_offline_ms, 1,
      L"超过这么多秒收不到手柄消息就认为已断开，任务栏显示 --。默认 90 秒。" },
    { L"重新识别", 1, 86400, &RefreshConfig::g7_reset_ms, 1,
      L"超过这么多秒没消息就重新识别手柄（换接收器或换手柄后能重新认上）。应小于「断开判定」。默认 60 秒。" },
    { L"重试间隔", 1, 86400, &RefreshConfig::g7_reconnect_ms, 1,
      L"GIP 总线打不开（驱动未就绪）时隔多久重试。默认 3 秒。" },
    { L"读取超时", 1, 60, &RefreshConfig::g7_read_timeout_ms, 1,
      L"单次等待手柄消息的最长时间，超时即视为这一轮没有消息。默认 1 秒。" },
    { L"连接检查", 1, 600, &RefreshConfig::ds_pnp_ms, 0,
      L"每隔这么多秒检查手柄是否还在系统中，不在则显示 --。默认 2 秒。" },
    { L"读取间隔", 1, 86400, &RefreshConfig::ds_read_ms, 0,
      L"手柄在位时每隔这么多秒读一次电量；刚接入会立刻读一次。默认 60 秒。" },
};

struct NumField
{
    const wchar_t* label;
    int lo, hi;
    int DeviceStyle::* member;
    const wchar_t* tip;
};

const NumField kNumFields[4] = {
    { L"高电量分界 %", 1, 100, &DeviceStyle::level_high,
      L"电量大于等于该值时使用高电量颜色。默认 50。" },
    { L"中电量分界 %", 0, 99, &DeviceStyle::level_low,
      L"电量大于等于该值（且低于高电量分界）时使用中电量颜色，再低为低电量颜色。默认 20。" },
    { L"数字缩放 ×0.1", 8, 40, &DeviceStyle::ring_scale_x10,
      L"数字大小相对字高的比例，数值 ×0.1；单行时圆环会随数字一起缩放，双行时圆环最大到任务栏行高。默认 15。" },
    { L"环与数字间距", 0, 20, &DeviceStyle::num_gap,
      L"任务栏分两行显示时，圆环与右侧数字的间隙。默认 2。" },
};
constexpr int kNumFieldsCount = 4;

struct LayoutField
{
    const wchar_t* label;
    int lo, hi;
    int LayoutConfig::* member;
    const wchar_t* tip;
};

const LayoutField kLayoutFields[2] = {
    { L"设备间距", 0, 60, &LayoutConfig::sep_w,
      L"相邻设备之间的间距，分隔线画在中间；设为 0 时设备紧挨在一起。所有设备共用。默认 14。" },
    { L"左右边距", 0, 20, &LayoutConfig::pad_lr,
      L"插件条目左右两侧的留白，用来与相邻任务栏项隔开。所有设备共用。默认 1。" },
};
constexpr int kLayoutFieldsCount = 2;

const wchar_t* const kColorRows[3] = { L"高电量", L"中电量", L"低电量" };
const wchar_t* const kColorHeads[2] = { L"深色任务栏", L"浅色任务栏" };
const wchar_t* const kShowSepLabel = L"显示设备分隔线";
const wchar_t* const kDblClickLabel = L"双击打开显示设置";
const wchar_t* const kThemeSegLabels[3] = { L"跟随系统", L"浅色", L"深色" };
const wchar_t* const kShowPctLabel = L"显示百分号";
const wchar_t* const kNoReadLabel = L"无数据时显示";
const wchar_t* const kRefCalloutTitle = L"什么时候会查询电量";
const wchar_t* const kRefCalloutBody =
    L"正在使用时按「刷新间隔」查询；\n闲置后第一次操作会被视为唤醒，并立刻查询一次。";

COLORREF DeviceStyle::* const kColorMembers[kColorCount] = {
    &DeviceStyle::green_dark,   &DeviceStyle::green_light,
    &DeviceStyle::yellow_dark,  &DeviceStyle::yellow_light,
    &DeviceStyle::red_dark,     &DeviceStyle::red_light,
};

const wchar_t* const kDeviceKind[kDeviceCount] = {
    L"PlayStation 手柄", L"Xbox 协议手柄", L"无线鼠标", L"无线键盘", L"无线鼠标"
};

COLORREF DeviceStyleFor(int dev, COLORREF& soft)
{
    switch (dev)
    {
    case 0: soft = RGB(239, 235, 255); return RGB(109, 74, 255);
    case 1: soft = RGB(224, 247, 243); return RGB(13, 148, 136);
    case 2: soft = RGB(224, 242, 254); return RGB(2, 132, 199);
    case 3: soft = RGB(234, 234, 254); return RGB(99, 102, 241);
    default: soft = RGB(254, 243, 199); return RGB(217, 119, 6);
    }
}

inline BYTE MixChan(BYTE a, BYTE b, float t)
{
    return (BYTE)(a + (b - a) * t + 0.5f);
}

COLORREF MixColor(COLORREF a, COLORREF b, float t)
{
    return RGB(MixChan(GetRValue(a), GetRValue(b), t),
               MixChan(GetGValue(a), GetGValue(b), t),
               MixChan(GetBValue(a), GetBValue(b), t));
}

std::wstring g_dlg_names[kDeviceCount];

// 板载页第 4 行开关文案：设备名取对话框里的当前名称（与「重命名」联动），不写死型号。
std::wstring BoardDblClickLabel()
{
    std::wstring name = g_dlg_names[4];
    if (name.empty())
        name = kDefaultDeviceNames[4];
    return L"双击 " + name + L" 电量段切换板载";
}
int g_rename_dev = -1;
HWND g_name_edit = nullptr;
// 改名 EDIT 的透明底图与子类化状态：不显示系统输入框白底，直接复用外层玻璃卡片像素
HDC g_rename_bg_dc = nullptr;
HBITMAP g_rename_bg_bmp = nullptr;
HGDIOBJ g_rename_bg_old = nullptr;
WNDPROC g_origRenameEditProc = nullptr;

// 普通输入框直接交给原生 EDIT 自绘文字/选区/光标（背景色由 WM_CTLCOLOREDIT 提供），
// 不再子类化接管 WM_PAINT；缓存同色画刷避免每次 CTLCOLOR 都新建 GDI 对象。
HBRUSH g_field_bg_brush = nullptr;
COLORREF g_field_bg_brush_color = 0;
HBRUSH FieldBgBrush()
{
    const COLORREF c = FieldFillColor();
    if (!g_field_bg_brush || g_field_bg_brush_color != c)
    {
        if (g_field_bg_brush)
            DeleteObject(g_field_bg_brush);
        g_field_bg_brush = CreateSolidBrush(c);
        g_field_bg_brush_color = c;
    }
    return g_field_bg_brush;
}

COLORREF g_chip_color[kChipCount] = {};
COLORREF g_cust_colors[16] = {};

WNDPROC g_origBtnProc = nullptr;
HWND g_hover_btn = nullptr;
int g_hover_row = -1;
HWND g_hTip = nullptr;
bool g_apply_feedback = false;

// 分段导航液态玻璃透镜状态（单自绘控件，可拖拽切换）
HWND g_tab_strip = nullptr;
bool g_tab_lens_active = false;
bool g_tab_dragging = false;
bool g_tab_pressed = false;
bool g_tab_moved = false;
bool g_tab_keyboard_focus = false;
int g_tab_down_x = 0;
int g_tab_down_y = 0;
int g_tab_down_slot = -1;
int g_tab_hover = -1;
float g_tab_pill_pos = 0.0f;
float g_tab_lens_swell = 0.0f;
float g_tab_pointer_x = 0.0f;
bool g_tab_anim_active = false;
bool g_tab_anim_settle = true;
bool g_tab_anim_overshoot = false;
float g_tab_anim_from_pos = 0.0f;
float g_tab_anim_to_pos = 0.0f;
float g_tab_anim_from_swell = 0.0f;
float g_tab_anim_to_swell = 0.0f;
float g_tab_anim_peak = 0.0f;
ULONGLONG g_tab_anim_start = 0;
int g_tab_anim_ms = 260;

// 开关（GlassSwitch）拖拽 / 弹性回位状态：所有自绘开关共享一套弹簧与按压状态。
struct SwitchAnim
{
    HWND owner = nullptr;   // 开关所属窗口：BS_OWNERDRAW 按钮或列表窗口
    int slot = -1;          // 列表行号；按钮固定 -1
    float pos = 0.0f;       // 当前滑块位置 0(关)..1(开)
    float target = 0.0f;    // 弹簧目标位置
    float vel = 0.0f;       // 速度（归一化位置/秒）
    float press = 0.0f;     // 按压鼓起程度 0..1
    float pressTarget = 0.0f;
    bool pressed = false;
    bool dragging = false;
    int down_x = 0;
    float down_pos = 0.0f;
};
std::vector<SwitchAnim> g_switch_anims;
HWND g_switch_drag_owner = nullptr;
int g_switch_drag_slot = -999;
ULONGLONG g_switch_anim_last = 0;

// 自绘标签没有自己的 HWND，用 TTF_SUBCLASS 的矩形工具恢复原来的悬停说明。
constexpr UINT_PTR kTipNumBase = 0x7100;
constexpr UINT_PTR kTipRefBase = 0x7200;
constexpr UINT_PTR kTipLayoutBase = 0x7300;

// ---- 基础绘制辅助 ----

int MeasureText(HDC hdc, HFONT font, const wchar_t* s, int* out_h = nullptr)
{
    HGDIOBJ old = SelectObject(hdc, font);
    SIZE sz{};
    GetTextExtentPoint32W(hdc, s, (int)wcslen(s), &sz);
    SelectObject(hdc, old);
    if (out_h)
        *out_h = sz.cy;
    return sz.cx;
}

int MeasureWrappedHeight(HDC hdc, HFONT font, int width, const wchar_t* text)
{
    HGDIOBJ old = SelectObject(hdc, font);
    RECT rc{ 0, 0, width, 0 };
    DrawTextW(hdc, text, -1, &rc, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(hdc, old);
    return rc.bottom - rc.top;
}

void DrawTextIn(HDC dc, HFONT font, COLORREF color, int x, int y, int w, int h,
                const wchar_t* text, UINT flags)
{
    if (!text || w <= 0 || h <= 0)
        return;
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    RECT rc{ x, y, x + w, y + h };
    DrawTextW(dc, text, -1, &rc, flags | DT_NOPREFIX);
    SelectObject(dc, old);
}

ULONG_PTR GdiplusToken()
{
    static ULONG_PTR token = 0;
    static bool ok = [] {
        Gdiplus::GdiplusStartupInput input;
        return Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok;
    }();
    return ok ? token : 0;
}

Gdiplus::Color Gp(COLORREF c, BYTE a = 255)
{
    return Gdiplus::Color(a, GetRValue(c), GetGValue(c), GetBValue(c));
}

void AddRoundRect(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& r, float rad)
{
    float d = rad * 2.0f;
    d = (std::min)(d, (std::min)(r.Width, r.Height));
    if (d <= 0.0f)
    {
        path.AddRectangle(r);
        return;
    }
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void FillRoundRect(Gdiplus::Graphics& g, float x, float y, float w, float h, float r,
                   const Gdiplus::Color& c)
{
    Gdiplus::SolidBrush b(c);
    Gdiplus::GraphicsPath p;
    AddRoundRect(p, Gdiplus::RectF(x, y, w, h), r);
    g.FillPath(&b, &p);
}

void StrokeRoundRect(Gdiplus::Graphics& g, float x, float y, float w, float h, float r,
                     const Gdiplus::Pen& pen)
{
    Gdiplus::GraphicsPath p;
    AddRoundRect(p, Gdiplus::RectF(x, y, w, h), r);
    g.DrawPath(&pen, &p);
}

// 液态玻璃背景上的柔和色团：中心有色、边缘完全透明，叠在渐变底上形成流动的
// 蓝/紫/青/粉折射感。坐标为对话框绝对坐标，控件铺底时平移同一份坐标保持连续。
void FillGlassBlob(Gdiplus::Graphics& g, float cx, float cy, float rx, float ry,
                   const Gdiplus::Color& c)
{
    Gdiplus::GraphicsPath path;
    path.AddEllipse(cx - rx, cy - ry, rx * 2.0f, ry * 2.0f);
    Gdiplus::PathGradientBrush br(&path);
    br.SetCenterPoint(Gdiplus::PointF(cx, cy));
    br.SetCenterColor(c);
    Gdiplus::Color edge(0, c.GetR(), c.GetG(), c.GetB());
    int cnt = 1;
    br.SetSurroundColors(&edge, &cnt);
    g.FillPath(&br, &path);
}

// 玻璃卡片：半透明白渐变（透出后面的色团）+ 柔和大投影 + 亮白高光边 + 底部厚度暗边。
// 更接近 Liquid Glass 的透镜质感：边缘有一圈很亮的折射高光，底部压一条淡内阴影，
// 让玻璃看起来有厚度，而不是一张半透明纯白纸片。
void DrawCard(Gdiplus::Graphics& g, int x, int y, int w, int h, int radius, bool shadow)
{
    Gdiplus::GraphicsPath path;
    AddRoundRect(path, Gdiplus::RectF((float)x, (float)y, (float)w, (float)h), (float)radius);
    const bool dk = g_dark_ui;
    if (shadow)
    {
        // 多层递减的柔和投影，模拟玻璃浮在流动背景上
        const Gdiplus::Color s1 = dk ? Gdiplus::Color(24, 0, 0, 0) : Gdiplus::Color(8, 26, 38, 78);
        const Gdiplus::Color s2 = dk ? Gdiplus::Color(32, 0, 0, 0) : Gdiplus::Color(12, 26, 38, 78);
        const Gdiplus::Color s3 = dk ? Gdiplus::Color(38, 0, 0, 0) : Gdiplus::Color(12, 26, 38, 78);
        FillRoundRect(g, (float)x - S(2), (float)y + S(8), (float)w + S(4), (float)h + S(2),
                      (float)radius + S(2), s1);
        FillRoundRect(g, (float)x - S(1), (float)y + S(4), (float)w + S(2), (float)h + S(1),
                      (float)radius + S(1), s2);
        FillRoundRect(g, (float)x, (float)y + S(2), (float)w, (float)h,
                      (float)radius, s3);
    }
    Gdiplus::LinearGradientBrush fill(
        Gdiplus::RectF((float)x, (float)y, (float)w, (float)h),
        dk ? Gdiplus::Color(150, 30, 40, 70) : Gdiplus::Color(132, 255, 255, 255),
        dk ? Gdiplus::Color(108, 18, 26, 48) : Gdiplus::Color(70, 255, 255, 255), 90.0f);
    g.FillPath(&fill, &path);

    // 顶部高光 + 底部厚度暗边（靠卡片圆角裁剪）
    g.SetClip(&path);
    Gdiplus::LinearGradientBrush gloss_br(
        Gdiplus::RectF((float)x, (float)y, (float)w, (float)h * 0.48f),
        dk ? Gdiplus::Color(34, 255, 255, 255) : Gdiplus::Color(88, 255, 255, 255),
        Gdiplus::Color(0, 255, 255, 255), 90.0f);
    g.FillRectangle(&gloss_br, (float)x, (float)y, (float)w, (float)h * 0.48f);
    const float shade_y = (float)y + (float)h * 0.72f;
    Gdiplus::LinearGradientBrush shade_br(
        Gdiplus::RectF((float)x, shade_y, (float)w, (float)h * 0.28f),
        Gdiplus::Color(0, 18, 34, 72),
        dk ? Gdiplus::Color(48, 0, 0, 0) : Gdiplus::Color(22, 18, 34, 72), 90.0f);
    g.FillRectangle(&shade_br, (float)x, shade_y, (float)w, (float)h * 0.28f);
    g.ResetClip();

    // 外层亮白折射高光边 + 内侧很淡的冷色细边 + 极淡的青粉色散边
    Gdiplus::Pen light(dk ? Gdiplus::Color(126, 255, 255, 255) : Gdiplus::Color(242, 255, 255, 255), 1.4f);
    StrokeRoundRect(g, (float)x + 0.7f, (float)y + 0.7f,
                    (float)w - 1.4f, (float)h - 1.4f, (float)radius, light);
    {
        Gdiplus::LinearGradientBrush fringe(
            Gdiplus::RectF((float)x, (float)y, (float)w, (float)h),
            dk ? Gdiplus::Color(76, 92, 198, 255) : Gdiplus::Color(44, 82, 196, 255),
            dk ? Gdiplus::Color(62, 255, 122, 198) : Gdiplus::Color(34, 255, 122, 198), 35.0f);
        Gdiplus::Pen fpen(&fringe, 1.8f);
        StrokeRoundRect(g, (float)x + 1.9f, (float)y + 1.9f,
                        (float)w - 3.8f, (float)h - 3.8f, (float)radius - 1.4f, fpen);
    }
    Gdiplus::Pen cool(dk ? Gdiplus::Color(30, 150, 190, 255) : Gdiplus::Color(30, 84, 120, 190), 1.0f);
    StrokeRoundRect(g, (float)x + 1.4f, (float)y + 1.4f,
                    (float)w - 2.8f, (float)h - 2.8f, (float)radius - 1.0f, cool);
}

// 玻璃子卡片：更通透的一层磨砂玻璃，带白色高光边、顶部反光和底部厚度暗边。
void DrawSubCard(Gdiplus::Graphics& g, int x, int y, int w, int h, int radius)
{
    Gdiplus::GraphicsPath path;
    AddRoundRect(path, Gdiplus::RectF((float)x, (float)y, (float)w, (float)h), (float)radius);
    const bool dk = g_dark_ui;
    Gdiplus::LinearGradientBrush fill(
        Gdiplus::RectF((float)x, (float)y, (float)w, (float)h),
        dk ? Gdiplus::Color(42, 255, 255, 255) : Gdiplus::Color(68, 255, 255, 255),
        dk ? Gdiplus::Color(16, 255, 255, 255) : Gdiplus::Color(28, 255, 255, 255), 90.0f);
    g.FillPath(&fill, &path);

    g.SetClip(&path);
    Gdiplus::LinearGradientBrush gloss_br(
        Gdiplus::RectF((float)x, (float)y, (float)w, (float)h * 0.42f),
        dk ? Gdiplus::Color(22, 255, 255, 255) : Gdiplus::Color(44, 255, 255, 255),
        Gdiplus::Color(0, 255, 255, 255), 90.0f);
    g.FillRectangle(&gloss_br, (float)x, (float)y, (float)w, (float)h * 0.42f);
    const float shade_y = (float)y + (float)h * 0.74f;
    Gdiplus::LinearGradientBrush shade_br(
        Gdiplus::RectF((float)x, shade_y, (float)w, (float)h * 0.26f),
        Gdiplus::Color(0, 18, 34, 72),
        dk ? Gdiplus::Color(34, 0, 0, 0) : Gdiplus::Color(15, 18, 34, 72), 90.0f);
    g.FillRectangle(&shade_br, (float)x, shade_y, (float)w, (float)h * 0.26f);
    g.ResetClip();

    Gdiplus::Pen pen(dk ? Gdiplus::Color(84, 255, 255, 255) : Gdiplus::Color(198, 255, 255, 255), 1.1f);
    StrokeRoundRect(g, (float)x + 0.55f, (float)y + 0.55f, (float)w - 1.1f, (float)h - 1.1f,
                    (float)radius, pen);
    Gdiplus::Pen inner(dk ? Gdiplus::Color(42, 0, 0, 0) : Gdiplus::Color(25, 84, 120, 180), 1.0f);
    StrokeRoundRect(g, (float)x + 1.3f, (float)y + 1.3f, (float)w - 2.6f, (float)h - 2.6f,
                    (float)radius - 1.0f, inner);
}

// 彩色玻璃小方块：设备/板载编号徽标用的着色玻璃，比实心色块更通透且有高光边。
void DrawGlassTile(Gdiplus::Graphics& g, float x, float y, float size, COLORREF soft, COLORREF strong)
{
    // 圆形玻璃徽标：和胶囊输入框、胶囊开关保持同一套圆润语言
    const float r = size * 0.5f;
    Gdiplus::Color top, bot;
    if (g_dark_ui)
    {
        // 深色模式：用强调色染一块深沉的通透色玻璃，避免浅色色块在深色界面上刺眼。
        const COLORREF ctop = MixColor(RGB(16, 24, 42), strong, 0.62f);
        const COLORREF cbot = MixColor(RGB(10, 16, 30), strong, 0.42f);
        top = Gdiplus::Color(224, GetRValue(ctop), GetGValue(ctop), GetBValue(ctop));
        bot = Gdiplus::Color(204, GetRValue(cbot), GetGValue(cbot), GetBValue(cbot));
    }
    else
    {
        auto lift = [](int ch, int add) { return (std::min)(255, ch + add); };
        const COLORREF base = soft;
        top = Gdiplus::Color(246, (BYTE)lift(GetRValue(base), 34), (BYTE)lift(GetGValue(base), 34),
                             (BYTE)lift(GetBValue(base), 34));
        bot = Gdiplus::Color(214, (BYTE)lift(GetRValue(base), 8), (BYTE)lift(GetGValue(base), 8),
                             (BYTE)lift(GetBValue(base), 8));
    }
    Gdiplus::GraphicsPath path;
    AddRoundRect(path, Gdiplus::RectF(x, y, size, size), r);
    Gdiplus::LinearGradientBrush fill(Gdiplus::RectF(x, y, size, size), top, bot, 90.0f);
    g.FillPath(&fill, &path);

    g.SetClip(&path);
    Gdiplus::LinearGradientBrush gloss(
        Gdiplus::RectF(x, y, size, size * 0.5f),
        Gdiplus::Color(g_dark_ui ? 50 : 96, 255, 255, 255),
        Gdiplus::Color(0, 255, 255, 255), 90.0f);
    g.FillRectangle(&gloss, x, y, size, size * 0.5f);
    Gdiplus::LinearGradientBrush shade(
        Gdiplus::RectF(x, y + size * 0.76f, size, size * 0.24f),
        Gdiplus::Color(0, 20, 40, 80), Gdiplus::Color(g_dark_ui ? 42 : 24, 0, 0, 0), 90.0f);
    g.FillRectangle(&shade, x, y + size * 0.76f, size, size * 0.24f);
    g.ResetClip();

    Gdiplus::Pen rim(Gdiplus::Color(g_dark_ui ? 112 : 228, 255, 255, 255), 1.1f);
    StrokeRoundRect(g, x + 0.55f, y + 0.55f, size - 1.1f, size - 1.1f, r, rim);
    Gdiplus::Pen cool(g_dark_ui ? Gdiplus::Color(36, 0, 0, 0) : Gdiplus::Color(34, 60, 90, 150), 1.0f);
    StrokeRoundRect(g, x + 1.25f, y + 1.25f, size - 2.5f, size - 2.5f, r - 0.7f, cool);
}

// 对话框底层与子控件铺底（定义在后面，供 DrawTabButton 等提前调用）
void PaintDialogChrome(HDC dc, int w, int h, int ox, int oy);
void PaintControlBackdrop(HDC hdc, const RECT& rc, HWND ctl);

// ---- 分段导航：单个自绘子窗口，整条轨道 + 可拖拽的液态玻璃透镜 ----
// 对齐 liquid-glass-uni GlassTabs / tabLens：
//  - 静止时：中性半透明胶囊轨道 + 瓷白/深灰中性玻璃滑块；
//  - 按下 / 拖动 / 切换时：滑块化作透明透镜并膨胀（宽 +12%、高 +35%），
//    跟随指针在页签间弹性滑行，松手吸附到最近页签；
//  - 透镜内含色散边缘、镜面高光、指针光斑、内折射环，文字进入透镜内会变为高对比色。
constexpr UINT IDC_TABSTRIP = 710;
int TabPadX() { return S(16); }
int TabPadY() { return S(10); }
int TabVisibleCount() { return g_cur_dev == 4 ? 3 : 2; }
float TabBasePillW() { return (float)g_lay.tab_btn_w - (float)g_lay.tab_inset * 2.0f; }
float TabBasePillH() { return (float)g_lay.tab_h - (float)g_lay.tab_inset * 2.0f; }
float TabSlotCenterLocalX(int slot)
{
    return (float)TabPadX() + (float)g_lay.tab_inset + TabBasePillW() * 0.5f +
           (float)slot * (float)g_lay.tab_btn_w;
}
bool TabPointInTrackLocal(int x, int y)
{
    const int n = TabVisibleCount();
    const int tx = TabPadX(), ty = TabPadY();
    return x >= tx && x <= tx + g_lay.tab_btn_w * n &&
           y >= ty && y <= ty + g_lay.tab_h;
}
int TabNearestSlotLocal(int x)
{
    const int n = TabVisibleCount();
    const float raw = ((float)x - (TabSlotCenterLocalX(0))) / (float)g_lay.tab_btn_w;
    int idx = (int)std::floor(raw + 0.5f);
    if (idx < 0)
        idx = 0;
    if (idx > n - 1)
        idx = n - 1;
    return idx;
}
float TabDragPosLocal(int x)
{
    const int n = TabVisibleCount();
    const float raw = ((float)x - TabSlotCenterLocalX(0)) / (float)g_lay.tab_btn_w;
    if (raw < 0.0f)
        return 0.0f;
    if (raw > (float)(n - 1))
        return (float)(n - 1);
    return raw;
}

// 静止滑块：对齐参考库 GlassTabs，干净的纯白 / 中性深灰胶囊 + 轻投影。
// 不使用半透明分层渐变，避免 GDI+ 渐变边界在滑块中间留下横向亮线。
void DrawTabFlatPill(Gdiplus::Graphics& g, float x, float y, float w, float h, float r, bool dk)
{
    // 轻投影：接触影 + 柔散影
    FillRoundRect(g, x - 0.5f, y + 2.6f, w + 1.0f, h, r,
                  Gdiplus::Color(dk ? 26 : 12, 0, 0, 0));
    FillRoundRect(g, x, y + 1.2f, w, h, r,
                  Gdiplus::Color(dk ? 58 : 26, dk ? 0 : 15, dk ? 0 : 23, dk ? 0 : 42));

    Gdiplus::GraphicsPath pp;
    AddRoundRect(pp, Gdiplus::RectF(x, y, w, h), r);
    Gdiplus::SolidBrush body(dk ? Gdiplus::Color(252, 68, 72, 84)
                                : Gdiplus::Color(255, 255, 255, 255));
    g.FillPath(&body, &pp);

    // 极淡的内描边让胶囊边缘干净，不再叠任何渐变高光。
    Gdiplus::Pen inner(dk ? Gdiplus::Color(40, 0, 0, 0) : Gdiplus::Color(24, 76, 110, 165), 1.0f);
    Gdiplus::GraphicsPath ip;
    AddRoundRect(ip, Gdiplus::RectF(x + 1.2f, y + 1.2f, w - 2.4f, h - 2.4f),
                 (std::max)(0.0f, r - 1.2f));
    g.DrawPath(&inner, &ip);
}

// 截取当前 HDC 已绘制的像素（24bpp 自顶向下），供透镜做真实折射采样。
struct HdcSnapshot24
{
    int w = 0;
    int h = 0;
    int stride = 0;
    std::vector<BYTE> bits;
};

bool CaptureHdc24(HDC src, int x, int y, int w, int h, HdcSnapshot24& out)
{
    if (!src || w <= 0 || h <= 0)
        return false;
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 24;
    bmi.bmiHeader.biCompression = BI_RGB;
    HDC mem = CreateCompatibleDC(src);
    if (!mem)
        return false;
    void* pbits = nullptr;
    HBITMAP bmp = CreateDIBSection(mem, &bmi, DIB_RGB_COLORS, &pbits, nullptr, 0);
    if (!bmp || !pbits)
    {
        if (bmp)
            DeleteObject(bmp);
        DeleteDC(mem);
        return false;
    }
    HGDIOBJ old = SelectObject(mem, bmp);
    BitBlt(mem, 0, 0, w, h, src, x, y, SRCCOPY);
    SelectObject(mem, old);
    out.w = w;
    out.h = h;
    out.stride = ((w * 3 + 3) / 4) * 4;
    out.bits.resize((size_t)out.stride * (size_t)h);
    const BYTE* px = (const BYTE*)pbits;
    for (int row = 0; row < h; ++row)
        memcpy(out.bits.data() + (size_t)row * out.stride,
               px + (size_t)row * out.stride, (size_t)out.stride);
    DeleteObject(bmp);
    DeleteDC(mem);
    return true;
}

// 活动透镜：对齐 liquid-glass-uni tabLens 的光学逻辑——透镜本体是清澈的，
// 真正把下方已绘制的内容（背景、轨道、文字）放大折射进透镜里，再叠很轻的
// 玻璃薄雾、边缘色散、指针光斑和镜面边，而不是盖一层浓白渐变。
void DrawTabGlassLens(Gdiplus::Graphics& g, const HdcSnapshot24& snap,
                      float x, float y, float w, float h, float r,
                      float swell, float pointer_local_x, bool dk,
                      bool pointer_glow = true, float magnification = 0.0f)
{
    const float cx = x + w * 0.5f;
    const float cy = y + h * 0.5f;

    // 多层柔和投影（离地阴影 + 接触阴影）
    FillRoundRect(g, x + 1.0f, y + 5.0f, w - 2.0f, h, r,
                  Gdiplus::Color(dk ? 46 : 18, 0, 0, 0));
    FillRoundRect(g, x, y + 2.4f, w, h, r,
                  Gdiplus::Color(dk ? 74 : 30, 0, 0, 0));
    FillRoundRect(g, x, y + 1.0f, w, h, r,
                  Gdiplus::Color(dk ? 60 : 22, 15, 23, 42));

    Gdiplus::GraphicsPath lp;
    AddRoundRect(lp, Gdiplus::RectF(x, y, w, h), r);
    g.SetClip(&lp);

    // 1) 真实折射：按透镜中心取一块稍小的源区域放大绘制，文字与背景会随透镜鼓起而放大。
    if (snap.w > 0 && snap.h > 0)
    {
        Gdiplus::Bitmap shot(snap.w, snap.h, snap.stride, PixelFormat24bppRGB,
                             const_cast<BYTE*>(snap.bits.data()));
        const float grow = (std::max)(0.0f, (std::min)(1.10f, swell)) / 1.10f;
        const float mag = magnification > 0.0f ? magnification : 1.07f + 0.08f * grow;
        const float sw = w / mag;
        const float sh = h / mag;
        float sx = cx - sw * 0.5f;
        float sy = cy - sh * 0.5f;
        if (sx < 0.0f)
            sx = 0.0f;
        if (sy < 0.0f)
            sy = 0.0f;
        if (sx + sw > (float)snap.w)
            sx = (float)snap.w - sw;
        if (sy + sh > (float)snap.h)
            sy = (float)snap.h - sh;
        if (sx < 0.0f)
            sx = 0.0f;
        if (sy < 0.0f)
            sy = 0.0f;
        g.DrawImage(&shot, Gdiplus::RectF(x, y, w, h), sx, sy, sw, sh, Gdiplus::UnitPixel);
    }

    // 2) 很轻的冷色玻璃薄雾：纯色半透明，不再用分层渐变，避免透镜里出现横向亮线
    {
        Gdiplus::SolidBrush mist(Gdiplus::Color(dk ? 22 : 14, 255, 255, 255));
        g.FillPath(&mist, &lp);
    }

    // 3) 左右边缘窄色散带：被胶囊路径裁剪后只在两侧露出一点青 / 紫折光
    {
        Gdiplus::SolidBrush cyan(Gdiplus::Color(dk ? 56 : 42, 120, 220, 255));
        g.FillRectangle(&cyan, x, y, 2.2f, h);
        Gdiplus::SolidBrush violet(Gdiplus::Color(dk ? 52 : 38, 205, 140, 255));
        g.FillRectangle(&violet, x + w - 2.2f, y, 2.2f, h);
    }

    // 4) 指针光斑：拖动时随指针柔和点亮透镜
    if (pointer_glow)
    {
        const float radius = (std::max)(h * 0.72f, w * 0.14f);
        float px = pointer_local_x < 0.0f ? cx : pointer_local_x;
        if (px < x + w * 0.20f)
            px = x + w * 0.20f;
        if (px > x + w * 0.80f)
            px = x + w * 0.80f;
        Gdiplus::GraphicsPath halo;
        halo.AddEllipse(Gdiplus::RectF(px - radius, cy - radius * 0.62f,
                                       radius * 2.0f, radius * 1.24f));
        Gdiplus::PathGradientBrush pgb(&halo);
        pgb.SetCenterColor(Gdiplus::Color(dk ? 58 : 86, 255, 255, 255));
        Gdiplus::Color surround[1] = { Gdiplus::Color(0, 255, 255, 255) };
        INT surroundCount = 1;
        pgb.SetSurroundColors(surround, &surroundCount);
        g.FillPath(&pgb, &halo);
    }
    g.ResetClip();

    // 5) 外缘：细暗线 + 柔光过渡 + 玻璃亮边。用高质量描边并把亮边拆成
    //    「柔光外晕 + 核心细线」，避免深色背景上一条 1.3px 亮线形成硬锯齿。
    g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
    g.SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);
    {
        Gdiplus::Pen outer_shadow(Gdiplus::Color(dk ? 64 : 26, 0, 0, 0), 1.0f);
        g.DrawPath(&outer_shadow, &lp);
        Gdiplus::Pen halo(Gdiplus::Color(dk ? 22 : 18, 255, 255, 255), 4.2f);
        g.DrawPath(&halo, &lp);
        Gdiplus::Pen soft(Gdiplus::Color(dk ? 48 : 42, 255, 255, 255), 2.5f);
        g.DrawPath(&soft, &lp);
        Gdiplus::Pen rim(Gdiplus::Color(dk ? 122 : 175, 255, 255, 255), 1.15f);
        g.DrawPath(&rim, &lp);
    }
}

void PaintTabStrip(HDC hdc, HWND ctl)
{
    RECT cr{};
    GetClientRect(ctl, &cr);
    PaintControlBackdrop(hdc, cr, ctl);

    const DlgLayout& L = g_lay;
    const int n = TabVisibleCount();
    const int tx_i = TabPadX(), ty_i = TabPadY();
    const int th_i = L.tab_h;
    const int btn_w = L.tab_btn_w;
    const int tw_i = btn_w * n;
    const float tx = (float)tx_i, ty = (float)ty_i;
    const float tw = (float)tw_i, th = (float)th_i;
    const float r = th * 0.5f;
    const bool dk = g_dark_ui;

    if (GdiplusToken())
    {
        Gdiplus::Graphics g(hdc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

        // ---- 轨道：对齐参考库的干净半透明中性胶囊（纯色填充 + 细边，不再叠多层渐变）----
        {
            Gdiplus::GraphicsPath tp;
            AddRoundRect(tp, Gdiplus::RectF(tx, ty, tw, th), r);
            Gdiplus::SolidBrush tb(dk ? Gdiplus::Color(22, 255, 255, 255)
                                      : Gdiplus::Color(16, 15, 23, 42));
            g.FillPath(&tb, &tp);
            Gdiplus::Pen edge(dk ? Gdiplus::Color(34, 255, 255, 255)
                                 : Gdiplus::Color(26, 255, 255, 255), 1.0f);
            Gdiplus::GraphicsPath ep;
            AddRoundRect(ep, Gdiplus::RectF(tx + 0.6f, ty + 0.6f, tw - 1.2f, th - 1.2f),
                         (std::max)(0.0f, r - 0.6f));
            g.DrawPath(&edge, &ep);
        }

        // ---- 滑块 / 活动透镜几何 ----
        float lensX = 0.0f, lensY = 0.0f, lensW = 0.0f, lensH = 0.0f;
        const float baseW = TabBasePillW();
        const float baseH = TabBasePillH();
        const float pos = g_tab_pill_pos;
        const float cx = tx + (float)L.tab_inset + baseW * 0.5f + pos * (float)btn_w;
        const float cy = ty + th * 0.5f;
        const float swell = (std::max)(0.0f, (std::min)(1.10f, g_tab_lens_swell));

        if (g_tab_lens_active)
        {
            lensW = baseW * (1.0f + 0.12f * swell);
            lensH = baseH * (1.0f + 0.35f * swell);
        }
        else
        {
            lensW = baseW;
            lensH = baseH;
        }
        lensX = cx - lensW * 0.5f;
        lensY = cy - lensH * 0.5f;

        // 静止状态先画瓷白滑块，文字压在上面；活动透镜则先画文字，再折射到透镜里
        if (!g_tab_lens_active)
            DrawTabFlatPill(g, lensX, lensY, lensW, lensH, baseH * 0.5f, dk);

        // ---- 页签文字 ----
        const wchar_t* caps[3] = { L"外观", L"刷新策略", L"板载配置" };
        const COLORREF ink = dk ? RGB(255, 255, 255) : RGB(23, 23, 23);
        const COLORREF muted = dk ? RGB(160, 160, 166) : RGB(115, 115, 115);
        for (int i = 0; i < n; ++i)
        {
            const float slot_cx = tx + (float)btn_w * (float)i + (float)btn_w * 0.5f;
            const int text_w = MeasureText(hdc, g_font_section, caps[i]);
            bool lit = false;
            if (g_tab_lens_active)
            {
                const float l0 = (float)slot_cx - (float)text_w * 0.5f;
                const float l1 = (float)slot_cx + (float)text_w * 0.5f;
                const float overlap = (std::min)(lensX + lensW, l1) - (std::max)(lensX, l0);
                lit = overlap > (float)text_w * 0.45f;
            }
            else
            {
                lit = (i == g_cur_tab) || (!g_tab_pressed && i == g_tab_hover);
            }
            const COLORREF col = lit ? ink : muted;
            DrawTextIn(hdc, g_font_section, col,
                       tx_i + btn_w * i, ty_i, btn_w, th_i,
                       caps[i], DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        // ---- 活动透镜：截取刚画好的轨道与文字，放大折射进透镜 ----
        if (g_tab_lens_active)
        {
            g.Flush(Gdiplus::FlushIntentionSync);
            HdcSnapshot24 snap;
            if (CaptureHdc24(hdc, 0, 0, cr.right - cr.left, cr.bottom - cr.top, snap))
                DrawTabGlassLens(g, snap, lensX, lensY, lensW, lensH, lensH * 0.5f, swell,
                                 g_tab_dragging ? g_tab_pointer_x : -1.0f, dk);
        }

        // 键盘聚焦时的焦点环（鼠标点击不显示）
        if (g_tab_keyboard_focus && GetFocus() == ctl)
        {
            const int cur = (std::min)((std::max)(g_cur_tab, 0), n - 1);
            const float fx = tx + (float)L.tab_inset + (float)cur * (float)btn_w;
            const float fw = baseW;
            const float fy = ty + (float)L.tab_inset;
            const float fh = baseH;
            Gdiplus::Pen fp(Gdiplus::Color(dk ? 210 : 180, 50, 145, 255),
                            (Gdiplus::REAL)(std::max)(1.5f, (float)S(2)));
            Gdiplus::GraphicsPath fr;
            AddRoundRect(fr, Gdiplus::RectF(fx - 1.5f, fy - 1.5f, fw + 3.0f, fh + 3.0f),
                         fh * 0.5f + 1.5f);
            g.DrawPath(&fp, &fr);
        }
    }
}

// ---- 主题分段导航：跟随系统 / 浅色 / 深色 ----
void ApplyDlgThemeMode(HWND hDlg, int mode);

void PaintThemeSeg(HDC hdc, HWND ctl)
{
    RECT cr{};
    GetClientRect(ctl, &cr);
    PaintControlBackdrop(hdc, cr, ctl);
    const int W = cr.right - cr.left;
    const int H = cr.bottom - cr.top;
    if (W <= 0 || H <= 0)
        return;

    const bool dk = g_dark_ui;
    const int sel = (std::min)((std::max)(g_theme_mode, 0), 2);
    const int inset = S(3);
    const float slot_w = (float)W / 3.0f;
    const float base_w = slot_w - (float)inset * 2.0f;
    const float base_h = (float)H - (float)inset * 2.0f;
    const float pos = g_theme_pill_pos;
    const float cx = slot_w * (pos + 0.5f);
    const float cy = (float)H * 0.5f;
    const float swell = (std::max)(0.0f, (std::min)(1.10f, g_theme_lens_swell));
    float lens_w = base_w, lens_h = base_h;
    if (g_theme_lens_active)
    {
        lens_w = base_w * (1.0f + 0.12f * swell);
        lens_h = base_h * (1.0f + 0.35f * swell);
    }
    const float lens_x = cx - lens_w * 0.5f;
    const float lens_y = cy - lens_h * 0.5f;

    if (GdiplusToken())
    {
        Gdiplus::Graphics g(hdc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

        const float r = (float)H * 0.5f;
        Gdiplus::GraphicsPath tp;
        AddRoundRect(tp, Gdiplus::RectF(0.0f, 0.0f, (float)W, (float)H), r);
        Gdiplus::SolidBrush tb(dk ? Gdiplus::Color(22, 255, 255, 255)
                                  : Gdiplus::Color(16, 15, 23, 42));
        g.FillPath(&tb, &tp);
        Gdiplus::Pen edge(dk ? Gdiplus::Color(34, 255, 255, 255)
                             : Gdiplus::Color(26, 255, 255, 255), 1.0f);
        Gdiplus::GraphicsPath ep;
        AddRoundRect(ep, Gdiplus::RectF(0.6f, 0.6f, (float)W - 1.2f, (float)H - 1.2f),
                     (std::max)(0.0f, r - 0.6f));
        g.DrawPath(&edge, &ep);

        // 静止时是和页签相同的瓷白 / 深灰胶囊；按压、拖动、切换时换成玻璃透镜。
        if (!g_theme_lens_active && base_w > 0.0f && base_h > 0.0f)
            DrawTabFlatPill(g, lens_x, lens_y, lens_w, lens_h, base_h * 0.5f, dk);

        const COLORREF ink = dk ? RGB(255, 255, 255) : RGB(23, 23, 23);
        const COLORREF muted = dk ? RGB(160, 160, 166) : RGB(115, 115, 115);
        for (int i = 0; i < 3; ++i)
        {
            const float slot_cx = slot_w * ((float)i + 0.5f);
            const int text_w = MeasureText(hdc, g_font_base, kThemeSegLabels[i]);
            bool lit = false;
            if (g_theme_lens_active)
            {
                const float l0 = slot_cx - (float)text_w * 0.5f;
                const float l1 = slot_cx + (float)text_w * 0.5f;
                const float overlap = (std::min)(lens_x + lens_w, l1) -
                                      (std::max)(lens_x, l0);
                lit = overlap > (float)text_w * 0.45f;
            }
            else
            {
                lit = (i == sel) || (!g_theme_pressed && i == g_theme_hover);
            }
            DrawTextIn(hdc, g_font_base, lit ? ink : muted,
                       (int)(slot_w * (float)i), 0, (int)slot_w, H,
                       kThemeSegLabels[i], DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        if (g_theme_lens_active)
        {
            g.Flush(Gdiplus::FlushIntentionSync);
            HdcSnapshot24 snap;
            if (CaptureHdc24(hdc, 0, 0, W, H, snap))
                DrawTabGlassLens(g, snap, lens_x, lens_y, lens_w, lens_h,
                                 lens_h * 0.5f, swell,
                                 g_theme_dragging ? g_theme_pointer_x : -1.0f, dk);
        }

        if (g_theme_keyboard_focus && GetFocus() == ctl &&
            base_w > 0.0f && base_h > 0.0f)
        {
            const float fx = slot_w * (float)sel + (float)inset;
            const float fy = (float)inset;
            Gdiplus::Pen fp(Gdiplus::Color(dk ? 210 : 180, 50, 145, 255),
                            (Gdiplus::REAL)(std::max)(1.5f, (float)S(2)));
            Gdiplus::GraphicsPath fr;
            AddRoundRect(fr, Gdiplus::RectF(fx - 1.5f, fy - 1.5f,
                                            base_w + 3.0f, base_h + 3.0f),
                         base_h * 0.5f + 1.5f);
            g.DrawPath(&fp, &fr);
        }
    }
}

int ThemeSegSlotAt(HWND hwnd, int x, int y)
{
    RECT cr{};
    GetClientRect(hwnd, &cr);
    const int w = cr.right - cr.left;
    const int h = cr.bottom - cr.top;
    if (w <= 0 || h <= 0 || y < 0 || y >= h)
        return -1;
    int slot = (int)std::floor((float)x * 3.0f / (float)w);
    if (slot < 0)
        slot = 0;
    if (slot > 2)
        slot = 2;
    return slot;
}

int ThemeSegSlotFromX(HWND hwnd, int x)
{
    RECT cr{};
    GetClientRect(hwnd, &cr);
    if (cr.right <= 0)
        return 0;
    int slot = (int)std::floor((float)x * 3.0f / (float)cr.right);
    if (slot < 0)
        slot = 0;
    if (slot > 2)
        slot = 2;
    return slot;
}

float ThemeSegDragPos(HWND hwnd, int x)
{
    RECT cr{};
    GetClientRect(hwnd, &cr);
    if (cr.right <= 0)
        return 0.0f;
    const float slot_w = (float)cr.right / 3.0f;
    float pos = (float)x / slot_w - 0.5f;
    if (pos < 0.0f)
        pos = 0.0f;
    if (pos > 2.0f)
        pos = 2.0f;
    return pos;
}

void StartThemeAnimation(HWND seg, float toPos, float toSwell, float swellPeak,
                         int ms, bool settle, bool overshoot)
{
    if (!seg)
        return;
    g_theme_anim_active = true;
    g_theme_anim_from_pos = g_theme_pill_pos;
    g_theme_anim_to_pos = toPos;
    g_theme_anim_from_swell = g_theme_lens_swell;
    g_theme_anim_to_swell = toSwell;
    g_theme_anim_peak = swellPeak;
    g_theme_anim_settle = settle;
    g_theme_anim_overshoot = overshoot;
    g_theme_anim_ms = ms;
    g_theme_anim_start = GetTickCount64();
    g_theme_lens_active = true;
    SetTimer(GetParent(seg), kThemeAnimTimer, 12, nullptr);
    InvalidateRect(seg, nullptr, FALSE);
}

void ThemeSegSlideTo(HWND seg, int target)
{
    if (!seg)
        return;
    target = (std::min)((std::max)(target, 0), 2);
    const bool changed = (target != g_theme_mode);
    // 先起始动画：ApplyDlgThemeMode 会整窗重绘，动画中的 pill_pos 必须保留起点。
    StartThemeAnimation(seg, (float)target, 0.0f, 1.0f, 320, true, true);
    if (changed)
        ApplyDlgThemeMode(GetParent(seg), target);
}

void ThemeSegFinishDrag(HWND seg, int localX, bool canceled)
{
    g_theme_dragging = false;
    int target = canceled ? g_theme_mode : ThemeSegSlotFromX(seg, localX);
    if (target < 0)
        target = 0;
    if (target > 2)
        target = 2;
    g_theme_lens_active = true;
    if (target != g_theme_mode)
    {
        StartThemeAnimation(seg, (float)target, 0.0f, 0.0f, 240, true, false);
        ApplyDlgThemeMode(GetParent(seg), target);
    }
    else
    {
        StartThemeAnimation(seg, (float)target, 0.0f, 0.0f, 240, true, false);
    }
}

LRESULT CALLBACK ThemeSegWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            RECT cr{};
            GetClientRect(hwnd, &cr);
            const int w = cr.right - cr.left, h = cr.bottom - cr.top;
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
            HGDIOBJ old = SelectObject(mem, bmp);
            PaintThemeSeg(mem, hwnd);
            BitBlt(dc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT)
        {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE:
        {
            const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            g_theme_pointer_x = (float)x;
            if (g_theme_pressed)
            {
                if (!g_theme_moved && std::abs(x - g_theme_down_x) >= S(4))
                {
                    g_theme_moved = true;
                    g_theme_dragging = true;
                    g_theme_lens_active = true;
                    g_theme_anim_active = false;
                    KillTimer(GetParent(hwnd), kThemeAnimTimer);
                    g_theme_pill_pos = ThemeSegDragPos(hwnd, x);
                    g_theme_lens_swell = 1.0f;
                    g_theme_hover = -1;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                else if (g_theme_dragging)
                {
                    g_theme_pill_pos = ThemeSegDragPos(hwnd, x);
                    g_theme_lens_swell = 1.0f;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            const int slot = ThemeSegSlotAt(hwnd, x, y);
            if (slot != g_theme_hover)
            {
                g_theme_hover = slot;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
    case WM_MOUSELEAVE:
        if (!g_theme_pressed && g_theme_hover != -1)
        {
            g_theme_hover = -1;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN:
        {
            const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            const int slot = ThemeSegSlotAt(hwnd, x, y);
            if (slot < 0)
                return 0;
            SetFocus(hwnd);
            g_theme_keyboard_focus = false;
            SetCapture(hwnd);
            g_theme_pressed = true;
            g_theme_moved = false;
            g_theme_dragging = false;
            g_theme_down_x = x;
            g_theme_down_y = y;
            g_theme_down_slot = slot;
            g_theme_pointer_x = (float)x;
            g_theme_hover = slot;
            if (slot == g_theme_mode)
            {
                if (g_theme_anim_active)
                    KillTimer(GetParent(hwnd), kThemeAnimTimer);
                g_theme_anim_active = false;
                g_theme_lens_active = true;
                g_theme_pill_pos = (float)g_theme_mode;
                g_theme_lens_swell = 0.0f;
                StartThemeAnimation(hwnd, (float)g_theme_mode, 1.0f, 0.0f, 130, false, false);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
    case WM_LBUTTONUP:
        {
            if (!g_theme_pressed)
                return 0;
            const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            const bool was_dragging = g_theme_dragging;
            g_theme_pressed = false;
            g_theme_dragging = false;
            if (GetCapture() == hwnd)
                ReleaseCapture();
            if (was_dragging)
            {
                ThemeSegFinishDrag(hwnd, x, false);
                return 0;
            }
            int target = ThemeSegSlotAt(hwnd, x, y);
            if (target < 0)
                target = g_theme_mode;
            if (target != g_theme_mode)
                ThemeSegSlideTo(hwnd, target);
            else
            {
                g_theme_lens_active = true;
                StartThemeAnimation(hwnd, (float)g_theme_mode, 0.0f, 0.0f, 150, true, false);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
    case WM_CAPTURECHANGED:
        if ((HWND)lp != hwnd && (g_theme_pressed || g_theme_dragging))
        {
            const bool was_dragging = g_theme_dragging;
            g_theme_pressed = false;
            g_theme_dragging = false;
            g_theme_hover = -1;
            if (was_dragging)
                ThemeSegFinishDrag(hwnd, (int)g_theme_pointer_x, true);
            else if (g_theme_lens_active)
                StartThemeAnimation(hwnd, (float)g_theme_mode, 0.0f, 0.0f, 150, true, false);
            else
                InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_KEYDOWN:
        {
            const int cur = (std::min)((std::max)(g_theme_mode, 0), 2);
            int next = cur;
            if (wp == VK_LEFT)
                next = (std::max)(0, cur - 1);
            else if (wp == VK_RIGHT)
                next = (std::min)(2, cur + 1);
            else if (wp == VK_HOME)
                next = 0;
            else if (wp == VK_END)
                next = 2;
            g_theme_keyboard_focus = true;
            if (next != cur)
            {
                g_theme_lens_active = true;
                ThemeSegSlideTo(hwnd, next);
            }
            else
                InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---- 开关：对齐 liquid-glass-uni GlassSwitch ----
// 参考库就是干净的纯色胶囊轨道 + 纯白长胶囊滑钮（仅柔和投影），不叠高光/描边；
// 支持点击切换、横向拖拽（滑钮跟手、按压放大 1.13 倍并带弹簧回弹），轨道颜色连续过渡。
void DrawSwitch(HDC dc, int x, int y, int w, int h, bool on, float pos = -1.0f, float press = 0.0f)
{
    if (!GdiplusToken())
        return;
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    const bool dk = g_dark_ui;

    float t = (pos < 0.0f) ? (on ? 1.0f : 0.0f) : pos;
    if (t < 0.0f)
        t = 0.0f;
    if (t > 1.0f)
        t = 1.0f;
    float pr = press;
    if (pr < 0.0f)
        pr = 0.0f;
    if (pr > 1.0f)
        pr = 1.0f;

    auto mix = [](const Gdiplus::Color& a, const Gdiplus::Color& b, float k) -> Gdiplus::Color
    {
        auto ch = [k](BYTE va, BYTE vb) -> BYTE
        {
            return (BYTE)((float)va + ((float)vb - (float)va) * k + 0.5f);
        };
        return Gdiplus::Color(ch(a.GetA(), b.GetA()), ch(a.GetR(), b.GetR()),
                              ch(a.GetG(), b.GetG()), ch(a.GetB(), b.GetB()));
    };

    const float fx = (float)x, fy = (float)y, fw = (float)w, fh = (float)h;
    const float tr = fh * 0.5f;

    // 轨道：纯色填充（关闭 #d6d9de / 开启 #3478f6），不画顶部高光带和描边，
    // 避免 GDI+ 渐变边界回卷产生横贯轨道的白线，也更贴近参考演示的干净观感。
    const Gdiplus::Color off_col = dk ? Gdiplus::Color(255, 78, 84, 100)
                                      : Gdiplus::Color(255, 214, 217, 222);
    const Gdiplus::Color on_col(255, 52, 120, 246);
    FillRoundRect(g, fx, fy, fw, fh, tr, mix(off_col, on_col, t));

    // 纯白长胶囊滑钮：宽 59.1%、高 85%，位置由 pos 决定，按压放大 1.13 倍
    const float kw0 = fw * 0.591f;
    const float kh0 = fh * 0.85f;
    const float inset = fw * 0.033f;
    const float travel = fw - inset * 2.0f - kw0;
    const float scale = 1.0f + 0.13f * pr;
    const float kw = kw0 * scale;
    const float kh = kh0 * scale;
    const float center_x = fx + inset + kw0 * 0.5f + t * travel;
    const float center_y = fy + fh * 0.5f;
    const float kx = center_x - kw * 0.5f;
    const float ky = center_y - kh * 0.5f;
    const float kr = kh * 0.5f;

    // 柔和投影，模拟 box-shadow: 0 1px 3px rgba(24,34,55,.23)
    const int sh_a = (int)((dk ? 58.0f : 40.0f) + 22.0f * pr + 0.5f);
    FillRoundRect(g, kx - 0.7f, ky + 1.2f, kw + 1.4f, kh + 1.0f, kr + 0.7f,
                  Gdiplus::Color((BYTE)(sh_a * 0.45f + 0.5f), 24, 34, 55));
    FillRoundRect(g, kx, ky + 1.0f, kw, kh, kr, Gdiplus::Color((BYTE)sh_a, 24, 34, 55));

    // 滑钮本体：纯白，不加渐变高光和边缘描边
    FillRoundRect(g, kx, ky, kw, kh, kr, Gdiplus::Color(255, 255, 255, 255));
}

// ---- 开关拖拽与弹簧动画辅助 ----
SwitchAnim* FindSwitchAnim(HWND owner, int slot, bool create, float initPos)
{
    for (auto& a : g_switch_anims)
    {
        if (a.owner == owner && a.slot == slot)
            return &a;
    }
    if (!create)
        return nullptr;
    SwitchAnim a;
    a.owner = owner;
    a.slot = slot;
    a.pos = initPos;
    a.target = initPos;
    g_switch_anims.push_back(a);
    return &g_switch_anims.back();
}

void EnsureSwitchTimer(HWND owner)
{
    if (!owner)
        return;
    if (HWND dlg = GetParent(owner))
        SetTimer(dlg, kSwitchAnimTimer, 12, nullptr);
}

float SwitchTravelPx()
{
    // 与 DrawSwitch 中几何一致：轨道宽 S(36) 的 34.3% 为滑块行程。
    return (float)S(36) * 0.343f;
}

// 读取开关当前应显示的滑块位置和按压鼓起程度；如果外部状态变化（点击/键盘/重置），
// 自动把目标更新并启动弹簧动画，不需要每个调用点单独维护动画状态。
void GetSwitchVisual(HWND owner, int slot, bool on, float& pos, float& press)
{
    const float want = on ? 1.0f : 0.0f;
    SwitchAnim* a = FindSwitchAnim(owner, slot, true, want);
    if (!a->pressed && !a->dragging)
    {
        if (std::fabs(a->target - want) > 0.001f)
        {
            a->target = want;
            if (std::fabs(a->pos - want) > 0.001f || std::fabs(a->vel) > 0.001f)
                EnsureSwitchTimer(owner);
        }
    }
    pos = a->pos;
    press = a->press;
}

void SwitchPressBegin(HWND owner, int slot, bool on, int x)
{
    const float want = on ? 1.0f : 0.0f;
    SwitchAnim* a = FindSwitchAnim(owner, slot, true, want);
    a->pressed = true;
    a->dragging = false;
    a->down_x = x;
    a->down_pos = a->pos;
    a->pressTarget = 1.0f;
    a->vel = 0.0f;
    a->target = want;
    g_switch_drag_owner = owner;
    g_switch_drag_slot = slot;
    EnsureSwitchTimer(owner);
    InvalidateRect(owner, nullptr, FALSE);
}

void SwitchPressMove(HWND owner, int slot, int x)
{
    if (g_switch_drag_owner != owner || g_switch_drag_slot != slot)
        return;
    SwitchAnim* a = FindSwitchAnim(owner, slot, false, 0.0f);
    if (!a || !a->pressed)
        return;
    const int dx = x - a->down_x;
    if (!a->dragging && std::abs(dx) >= S(3))
        a->dragging = true;
    if (!a->dragging)
        return;
    float np = a->down_pos + (float)dx / SwitchTravelPx();
    if (np < 0.0f)
        np = 0.0f;
    if (np > 1.0f)
        np = 1.0f;
    a->pos = np;
    a->target = np;
    a->vel = 0.0f;
    InvalidateRect(owner, nullptr, FALSE);
}

// 结束按压/拖拽：返回状态是否改变；newOn 为最终开关态。
bool SwitchPressEnd(HWND owner, int slot, bool canceled, bool currentOn, bool& newOn)
{
    if (g_switch_drag_owner == owner && g_switch_drag_slot == slot)
    {
        g_switch_drag_owner = nullptr;
        g_switch_drag_slot = -999;
    }
    SwitchAnim* a = FindSwitchAnim(owner, slot, false, 0.0f);
    if (!a || !a->pressed)
    {
        newOn = currentOn;
        return false;
    }
    a->pressed = false;
    a->pressTarget = 0.0f;
    if (a->dragging)
    {
        a->dragging = false;
        newOn = !canceled && a->pos >= 0.5f;
    }
    else
    {
        newOn = canceled ? currentOn : !currentOn;
    }
    a->target = newOn ? 1.0f : 0.0f;
    a->vel = 0.0f;
    EnsureSwitchTimer(owner);
    InvalidateRect(owner, nullptr, FALSE);
    return newOn != currentOn;
}

// 不能切换时（如拖走当前生效的板载配置）让滑块弹回原状态。
void SnapSwitchTo(HWND owner, int slot, bool on)
{
    SwitchAnim* a = FindSwitchAnim(owner, slot, false, 0.0f);
    if (!a)
        return;
    a->pressed = false;
    a->dragging = false;
    a->pressTarget = 0.0f;
    a->target = on ? 1.0f : 0.0f;
    EnsureSwitchTimer(owner);
    InvalidateRect(owner, nullptr, FALSE);
}


// 输入框：半高胶囊圆角，内填与原生 EDIT 背景画刷完全一致的实色底，保证文字由系统原生绘制时
// 胶囊内部和边框之间没有色差接缝；再叠细边、内高光和聚焦蓝边。
void DrawFieldBox(HDC dc, int x, int y, int w, int h, bool focused)
{
    if (!GdiplusToken())
        return;
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    const float radius = (float)h * 0.5f;
    // 实色圆角底：与 EDIT 的 WM_CTLCOLOREDIT 实心画刷同色，原生 EDIT 矩形被包在胶囊内。
    {
        Gdiplus::GraphicsPath fillp;
        AddRoundRect(fillp, Gdiplus::RectF((float)x + 0.55f, (float)y + 0.55f,
                                           (float)w - 1.1f, (float)h - 1.1f),
                     radius - 0.55f);
        Gdiplus::SolidBrush fill(Gp(FieldFillColor()));
        g.FillPath(&fill, &fillp);
    }
    if (focused)
    {
        Gdiplus::Pen glow(g_dark_ui ? Gdiplus::Color(76, 96, 165, 250)
                                    : Gdiplus::Color(58, 59, 130, 246), 3.0f);
        StrokeRoundRect(g, (float)x + 1.2f, (float)y + 1.2f,
                        (float)w - 2.4f, (float)h - 2.4f, radius - 1.2f, glow);
    }
    Gdiplus::Pen pen(focused ? Gp(kAccent) : Gp(kInputBorder), focused ? 1.5f : 1.1f);
    StrokeRoundRect(g, (float)x + 0.55f, (float)y + 0.55f,
                    (float)w - 1.1f, (float)h - 1.1f, radius - 0.55f, pen);
    // 内侧柔光贴边，不覆盖内部透明区域。
    Gdiplus::Pen gloss(g_dark_ui ? Gdiplus::Color(46, 255, 255, 255)
                                 : Gdiplus::Color(168, 255, 255, 255), 1.0f);
    StrokeRoundRect(g, (float)x + 1.65f, (float)y + 1.65f,
                    (float)w - 3.3f, (float)h - 3.3f, radius - 1.65f, gloss);
}

enum class DeviceGlyph { Gamepad, Mouse, Keyboard };

DeviceGlyph DeviceGlyphFor(int dev)
{
    if (dev >= 0 && dev < kDeviceCount)
    {
        if (kDeviceMeta[dev].tip_icon == kTipIconKb)
            return DeviceGlyph::Keyboard;
        if (kDeviceMeta[dev].tip_icon == kTipIconMs)
            return DeviceGlyph::Mouse;
    }
    return DeviceGlyph::Gamepad;
}

// ---- 设备图标（全部用 GDI+ 自绘，不再用字母缩写代替） ----
//
// 坐标都按图标底色方块的边长 u 等比书写，所以在 96~200% DPI 下形状一致。
// 鼠标/键盘是线框图标；手柄是实心剪影，按键用底色挖空。

void DrawMouseGlyph(Gdiplus::Graphics& g, float x, float y, float u, const Gdiplus::Color& ink)
{
    const float w = u * 0.38f;
    const float h = u * 0.60f;
    const float bx = x + (u - w) * 0.5f;
    const float by = y + (u - h) * 0.5f;
    Gdiplus::GraphicsPath body;
    AddRoundRect(body, Gdiplus::RectF(bx, by, w, h), w * 0.48f);
    Gdiplus::Pen pen(ink, u * 0.062f);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    g.DrawPath(&pen, &body);

    const float cx = x + u * 0.5f;
    const float splitY = by + h * 0.39f;
    g.DrawLine(&pen, bx + u * 0.018f, splitY, bx + w - u * 0.018f, splitY);
    g.DrawLine(&pen, cx, by + u * 0.028f, cx, splitY);
    FillRoundRect(g, cx - u * 0.045f, by + h * 0.12f, u * 0.09f, h * 0.17f,
                  u * 0.045f, ink);
}

void DrawKeyboardGlyph(Gdiplus::Graphics& g, float x, float y, float u, const Gdiplus::Color& ink)
{
    const float w = u * 0.76f;
    const float h = u * 0.48f;
    const float bx = x + (u - w) * 0.5f;
    const float by = y + (u - h) * 0.5f;
    Gdiplus::GraphicsPath body;
    AddRoundRect(body, Gdiplus::RectF(bx, by, w, h), u * 0.085f);
    Gdiplus::Pen pen(ink, u * 0.055f);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    g.DrawPath(&pen, &body);

    const float innerX = bx + w * 0.12f;
    const float innerW = w * 0.76f;
    const float keyW = u * 0.053f;
    const float keyH = u * 0.062f;
    const float gap = (innerW - keyW * 5.0f) / 4.0f;
    for (int row = 0; row < 2; ++row)
    {
        const float ky = by + h * (row == 0 ? 0.25f : 0.51f);
        for (int i = 0; i < 5; ++i)
            FillRoundRect(g, innerX + i * (keyW + gap), ky, keyW, keyH,
                          u * 0.018f, ink);
    }

    const float bottomY = by + h * 0.74f;
    const float bottomGap = u * 0.040f;
    float lx = innerX;
    for (int i = 0; i < 2; ++i)
    {
        FillRoundRect(g, lx, bottomY, keyW, keyH, u * 0.018f, ink);
        lx += keyW + bottomGap;
    }
    const float rightBlock = innerX + innerW - (keyW * 2.0f + bottomGap);
    float rx = rightBlock;
    for (int i = 0; i < 2; ++i)
    {
        FillRoundRect(g, rx, bottomY, keyW, keyH, u * 0.018f, ink);
        rx += keyW + bottomGap;
    }
    const float pad = u * 0.02f;
    const float spX = lx + pad;
    const float spW = rightBlock - pad - spX;
    if (spW > 0.0f)
        FillRoundRect(g, spX, bottomY, spW, keyH, u * 0.018f, ink);
}

void DrawGamepadGlyph(Gdiplus::Graphics& g, float x, float y, float u,
                      const Gdiplus::Color& ink, const Gdiplus::Color& cut)
{
    Gdiplus::SolidBrush body(ink);
    // 主体 + 左右握把
    FillRoundRect(g, x + u * 0.10f, y + u * 0.27f, u * 0.80f, u * 0.38f,
                  u * 0.18f, ink);
    g.FillEllipse(&body, x + u * 0.14f, y + u * 0.365f, u * 0.25f, u * 0.41f);
    g.FillEllipse(&body, x + u * 0.61f, y + u * 0.365f, u * 0.25f, u * 0.41f);

    // 十字方向键与右侧四颗按键，用底色挖空。
    const float gx = x + u * 0.30f;
    const float gy = y + u * 0.445f;
    FillRoundRect(g, gx - u * 0.078f, gy - u * 0.026f, u * 0.156f, u * 0.052f,
                  u * 0.018f, cut);
    FillRoundRect(g, gx - u * 0.026f, gy - u * 0.078f, u * 0.052f, u * 0.156f,
                  u * 0.018f, cut);

    const float bx = x + u * 0.70f;
    const float r = u * 0.030f;
    Gdiplus::SolidBrush dot(cut);
    for (int i = 0; i < 4; ++i)
    {
        const float dx = (i == 0 || i == 2) ? -u * 0.056f : u * 0.056f;
        const float dy = (i < 2) ? -u * 0.050f : u * 0.050f;
        g.FillEllipse(&dot, bx + dx - r, gy + dy - r, r * 2.0f, r * 2.0f);
    }
}

void DrawDeviceTile(HDC dc, int x, int y, int size, int dev)
{
    COLORREF soft = RGB(234, 242, 255);
    const COLORREF strong = DeviceStyleFor(dev, soft);
    if (!GdiplusToken())
        return;
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    // 设备图标不再带背景框/玻璃底块，直接以设备主题色画在卡片上。
    const COLORREF icon_color = g_dark_ui ? MixColor(strong, RGB(255, 255, 255), 0.42f)
                                          : MixColor(strong, RGB(16, 24, 40), 0.12f);
    // 手柄剪影上的按键挖空直接用卡片底色的近似值，不再用彩色玻璃底的 soft。
    const COLORREF cut_color = g_dark_ui ? RGB(22, 29, 46) : RGB(234, 236, 247);
    const Gdiplus::Color ink = Gp(icon_color);
    switch (DeviceGlyphFor(dev))
    {
    case DeviceGlyph::Mouse:
        DrawMouseGlyph(g, (float)x, (float)y, (float)size, ink);
        break;
    case DeviceGlyph::Keyboard:
        DrawKeyboardGlyph(g, (float)x, (float)y, (float)size, ink);
        break;
    default:
        DrawGamepadGlyph(g, (float)x, (float)y, (float)size, ink, Gp(cut_color));
        break;
    }
}

void DrawTag(HDC dc, int x, int y, int w, int h, const wchar_t* text)
{
    if (GdiplusToken())
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::GraphicsPath tp;
        AddRoundRect(tp, Gdiplus::RectF((float)x, (float)y, (float)w, (float)h), (float)h * 0.5f);
        Gdiplus::LinearGradientBrush tb(
            Gdiplus::RectF((float)x, (float)y, (float)w, (float)h),
            g_dark_ui ? Gdiplus::Color(148, 48, 104, 188) : Gdiplus::Color(182, 230, 242, 255),
            g_dark_ui ? Gdiplus::Color(112, 34, 76, 146) : Gdiplus::Color(150, 211, 230, 255), 90.0f);
        g.FillPath(&tb, &tp);
        Gdiplus::Pen tp_edge(Gdiplus::Color(g_dark_ui ? 96 : 198, 255, 255, 255), 1.0f);
        StrokeRoundRect(g, (float)x + 0.5f, (float)y + 0.5f, (float)w - 1.0f,
                        (float)h - 1.0f, (float)h * 0.5f, tp_edge);
    }
    DrawTextIn(dc, g_font_small, kAccentDark, x, y, w, h, text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

// ---- 颜色选择/格式化 ----

COLORREF ChipTextColor(COLORREF c)
{
    const int luma = ((int)GetRValue(c) * 299 + (int)GetGValue(c) * 587 + (int)GetBValue(c) * 114) / 1000;
    return luma > 150 ? RGB(0, 0, 0) : RGB(255, 255, 255);
}

// ---- 布局 ----

void ComputeLayoutPass(HWND hDlg, bool compact)
{
    g_lay = DlgLayout{};
    DlgLayout& L = g_lay;

    HDC hdc = GetDC(hDlg);
    int thBase = 0, thSmall = 0, thSection = 0, thName = 0;
    MeasureText(hdc, g_font_base, L"国Ag", &thBase);
    MeasureText(hdc, g_font_small, L"国Ag", &thSmall);
    MeasureText(hdc, g_font_section, L"国Ag", &thSection);
    MeasureText(hdc, g_font_name, L"国Ag", &thName);

    L.margin = S(compact ? 16 : 24);
    L.title_h = S(40);
    L.field_h = S(compact ? 28 : 29);
    // 输入框做成半高胶囊圆角；内嵌 5px 让子 EDIT 的四角完全落在胶囊轮廓内，
    // 同时保留足够的行高，文字不会被裁切。
    L.field_inset = S(5);
    L.bottom_pad = S(compact ? 12 : 16);

    // 底部全局布局行：两组数值 + 两个开关 + 主题三档分段导航，去掉标题后等间距铺满卡片。
    const int g_lbl_w = Max2(MeasureText(hdc, g_font_base, kLayoutFields[0].label),
                             MeasureText(hdc, g_font_base, kLayoutFields[1].label));
    const int g_ed_w = Max2(S(48), MeasureText(hdc, g_font_base, L"86400") + S(18));
    const int g_tog_w0 = MeasureText(hdc, g_font_base, kShowSepLabel) + S(10) + S(36);
    const int g_tog_w1 = MeasureText(hdc, g_font_base, kDblClickLabel) + S(10) + S(36);
    const int g_seg_slot_w =
        Max2(Max2(MeasureText(hdc, g_font_base, kThemeSegLabels[0]),
                  MeasureText(hdc, g_font_base, kThemeSegLabels[1])),
             MeasureText(hdc, g_font_base, kThemeSegLabels[2])) + S(18);
    const int g_seg_w = g_seg_slot_w * 3 + S(4);
    const int g_reset_w = Max2(S(96), MeasureText(hdc, g_font_base, L"全部恢复默认") + S(24));
    const int g_gap_min = S(compact ? 12 : 16);
    const int g_field_w = g_lbl_w + S(6) + g_ed_w;
    const int g_need = 2 * L.bottom_pad + g_field_w * 2 + g_tog_w0 + g_tog_w1 +
                       g_seg_w + 4 * g_gap_min;
    const int bottom_need = g_need;
    const int left_pad = S(compact ? 18 : 20);
    int max_list_name = 0;
    for (int i = 0; i < kDeviceCount; ++i)
        max_list_name = Max2(max_list_name, MeasureText(hdc, g_font_list, kDefaultDeviceNames[i]));
    // 34px 图标 + 间距 + 名字 + 右侧 36px Switch，再留一点余量
    const int left_w = Max2(S(compact ? 240 : 270),
                            max_list_name + S(113) + left_pad * 2);
    L.w = Max2(S(compact ? 760 : 810), bottom_need + 2 * L.margin);

    // 标题栏本身也是液态玻璃背景，文字直接叠在极光渐变上，不再重复做品牌头图。
    L.title_close_w = S(32);
    L.title_close_h = S(32);
    L.title_close_x = L.w - S(16) - L.title_close_w;
    L.title_close_y = (L.title_h - L.title_close_h) / 2;
    const int cards_top = L.title_h + S(compact ? 2 : 6);

    // 左右卡片
    L.left_w = left_w;
    L.left_x = L.margin;
    L.left_y = cards_top;
    L.left_pad = left_pad;
    L.right_x = L.left_x + L.left_w + S(compact ? 12 : 16);
    L.right_y = cards_top;
    L.right_w = L.w - L.margin - L.right_x;
    L.right_pad = S(compact ? 20 : 24);
    L.content_x = L.right_x + L.right_pad;
    L.content_w = L.right_w - L.right_pad * 2;

    // 右侧头部：设备名 / 类别标签 / 重命名
    L.name_x = L.content_x;
    L.name_y = L.right_y + L.right_pad;
    const int title_field_h = S(compact ? 33 : 34);
    L.name_h = Max2(thName + S(4), title_field_h + S(6));
    L.rename_h = Max2(S(28), thBase + S(14));
    L.rename_w = Max2(S(68), MeasureText(hdc, g_font_base, L"重命名") + S(24));
    L.rename_x = L.right_x + L.right_w - L.right_pad - L.rename_w;
    L.rename_y = L.name_y + (L.name_h - L.rename_h) / 2;
    L.name_act_w = Max2(Max2(MeasureText(hdc, g_font_base, L"确认"),
                             MeasureText(hdc, g_font_base, L"取消")) + S(20), S(56));
    const int act_gap = S(6);
    const int pair_w = L.name_act_w * 2 + act_gap;
    L.name_ok_x = L.right_x + L.right_w - L.right_pad - pair_w;
    L.name_cancel_x = L.name_ok_x + L.name_act_w + act_gap;
    // 改名时不画圆角输入框：单行 EDIT 的文字本身是靠上画的，所以给它标题字体的
    // 行高并在标题行内垂直居中。这样编辑中的字形与保存后的标题落在同一高度，
    // 不会编辑时上移、点“确认”后又突然往下跳。
    L.name_field_x = L.name_x;
    L.name_field_y = L.name_y;
    L.name_field_w = L.name_ok_x - S(10) - L.name_field_x;
    L.name_field_h = L.name_h;
    L.name_edit_x = L.name_field_x;
    L.name_edit_y = L.name_y + (L.name_h - thName) / 2;
    L.name_edit_w = L.name_field_w;
    L.name_edit_h = thName;

    // 分段页签：三个按钮首尾相接铺满整条轨道（各自只画自己那块，裁剪后无缝拼接），
    // 选中滑块在按钮内部再内缩一圈。这样轨道两端的圆角和左右留白都在按钮矩形内。
    L.tab_x = L.content_x;
    L.tab_y = L.name_y + L.name_h + S(compact ? 10 : 12);
    L.tab_w = L.content_w;
    L.tab_h = S(compact ? 32 : 34);
    L.tab_inset = S(4);
    L.tab_btn_y = L.tab_y;
    L.tab_btn_h = L.tab_h;
    L.tab_btn_w = L.tab_w / 3;
    L.tab_btn_x[0] = L.tab_x;
    L.tab_btn_x[1] = L.tab_btn_x[0] + L.tab_btn_w;
    L.tab_btn_x[2] = L.tab_btn_x[1] + L.tab_btn_w;
    L.body_y = L.tab_y + L.tab_h + S(compact ? 12 : 16);

    const int card_pad = S(compact ? 8 : 10);
    const int sec_gap = S(compact ? 8 : 12);
    // 表单行：两列左右的「标签 + 短胶囊输入框」网格，行高统一、分隔线对齐。
    const int form_pad_x = S(compact ? 12 : 14);
    const int form_pad_y = S(compact ? 10 : 12);
    const int form_col_gap = S(compact ? 18 : 24);
    const int form_row_gap = S(compact ? 6 : 8);
    const int form_row_h = Max2(L.field_h + S(8), S(compact ? 32 : 36));

    // ---- 外观页：阈值/尺寸 ----
    int y = L.body_y;
    L.sec1_title_y = y;
    y += thSection + S(6);
    L.sec1_card_y = y;
    L.num_field_w = Max2(S(60), MeasureText(hdc, g_font_base, L"100") + S(28));
    L.num_field_w = Min2(L.num_field_w, S(74));
    L.num_cell_w = (L.content_w - form_pad_x * 2 - form_col_gap) / 2;
    L.num_row_h = form_row_h;
    L.num_col_x[0] = L.content_x + form_pad_x;
    L.num_col_x[1] = L.num_col_x[0] + L.num_cell_w + form_col_gap;
    L.num_field_x[0] = L.num_col_x[0] + L.num_cell_w - L.num_field_w;
    L.num_field_x[1] = L.num_col_x[1] + L.num_cell_w - L.num_field_w;
    L.num_lbl_y[0] = L.sec1_card_y + form_pad_y;
    L.num_lbl_y[1] = L.num_lbl_y[0] + form_row_h + form_row_gap;
    for (int r = 0; r < 2; ++r)
        L.num_field_y[r] = L.num_lbl_y[r] + (form_row_h - L.field_h) / 2;
    L.sec1_card_h = L.num_lbl_y[1] + form_row_h + form_pad_y - L.sec1_card_y;
    y = L.sec1_card_y + L.sec1_card_h + sec_gap;

    // ---- 外观页：电量配色 ----
    L.sec2_title_y = y;
    y += thSection + S(6);
    L.sec2_card_y = y;
    L.color_lbl_x = L.content_x + card_pad;
    L.color_lbl_w = Max2(MeasureText(hdc, g_font_small, kColorHeads[0]),
                         MeasureText(hdc, g_font_small, kColorHeads[1])) + S(8);
    const int chip_gap = S(compact ? 6 : 8);
    const int chip_area = L.content_w - card_pad * 2 - L.color_lbl_w - S(8);
    L.color_chip_w = (chip_area - chip_gap * 2) / 3;
    L.color_chip_h = S(compact ? 24 : 28);
    L.color_chip_x[0] = L.color_lbl_x + L.color_lbl_w + S(8);
    L.color_chip_x[1] = L.color_chip_x[0] + L.color_chip_w + chip_gap;
    L.color_chip_x[2] = L.color_chip_x[1] + L.color_chip_w + chip_gap;
    L.color_head_y = y + card_pad;
    const int color_head_h = thSmall + S(2);
    L.color_row_y[0] = L.color_head_y + color_head_h + S(2);
    L.color_row_y[1] = L.color_row_y[0] + L.color_chip_h + S(compact ? 6 : 8);
    L.sec2_card_h = L.color_row_y[1] + L.color_chip_h + card_pad - L.sec2_card_y;
    y = L.sec2_card_y + L.sec2_card_h + S(compact ? 10 : 12);

    // ---- 外观页底部：本设备恢复默认 / 显示百分号 / 无数据时显示，三栏均分 ----
    L.bottom_row_y = y;
    L.bottom_row_h = Max2(L.field_h, Max2(S(28), thBase + S(14)));
    const int bottom_col_w = L.content_w / 3;
    L.devreset_w = Max2(S(88), MeasureText(hdc, g_font_base, L"本设备恢复默认") + S(24));
    L.devreset_h = Max2(S(28), thBase + S(14));
    L.devreset_x = L.content_x + (bottom_col_w - L.devreset_w) / 2;
    L.devreset_y = y + (L.bottom_row_h - L.devreset_h) / 2;
    L.showpct_w = MeasureText(hdc, g_font_base, kShowPctLabel) + S(10) + S(36);
    L.showpct_h = L.field_h;
    L.showpct_x = L.content_x + bottom_col_w + (bottom_col_w - L.showpct_w) / 2;
    L.showpct_y = y + (L.bottom_row_h - L.showpct_h) / 2;
    const int noread_lbl_w = MeasureText(hdc, g_font_base, kNoReadLabel);
    L.noread_field_w = Max2(S(66), MeasureText(hdc, g_font_base, L"--") + S(30));
    L.noread_field_w = Min2(L.noread_field_w, Max2(S(40), bottom_col_w - noread_lbl_w - S(8)));
    L.noread_field_h = L.field_h;
    const int no_read_group_w = noread_lbl_w + S(8) + L.noread_field_w;
    const int no_read_group_x =
        L.content_x + bottom_col_w * 2 + (bottom_col_w - no_read_group_w) / 2;
    L.noread_lbl_x = no_read_group_x;
    L.noread_field_x = no_read_group_x + noread_lbl_w + S(8);
    L.noread_field_y = y + (L.bottom_row_h - L.noread_field_h) / 2;
    y += L.bottom_row_h;
    const int appearance_end = y + L.right_pad;

    // ---- 刷新策略页 ----
    int ry = L.body_y;
    L.ref_title_y = ry;
    L.ref_sub_y = ry + thSection + S(2);
    ry = L.ref_sub_y + thSmall + S(8);
    L.ref_card_y = ry;
    L.ref_field_w = Max2(S(64), MeasureText(hdc, g_font_base, L"86400") + S(28));
    L.ref_cell_w = (L.content_w - form_pad_x * 2 - form_col_gap) / 2;
    L.ref_row_h = form_row_h;
    L.ref_x[0] = L.content_x + form_pad_x;
    L.ref_x[1] = L.ref_x[0] + L.ref_cell_w + form_col_gap;
    L.ref_field_x[0] = L.ref_x[0] + L.ref_cell_w - L.ref_field_w;
    L.ref_field_x[1] = L.ref_x[1] + L.ref_cell_w - L.ref_field_w;
    int max_rows = 1;
    for (int d = 0; d < kDeviceCount; ++d)
    {
        int n = 0;
        for (int i = 0; i < kRefFieldsCount; ++i)
            if (kRefFields[i].dev == d)
                ++n;
        max_rows = Max2(max_rows, (n + 1) / 2);
    }
    for (int r = 0; r < max_rows; ++r)
    {
        L.ref_lbl_y[r] = ry + form_pad_y + r * (form_row_h + form_row_gap);
        L.ref_field_y[r] = L.ref_lbl_y[r] + (form_row_h - L.field_h) / 2;
    }
    L.ref_card_h = L.ref_lbl_y[max_rows - 1] + form_row_h + form_pad_y - ry;
    // 说明卡片（按最大行数计算占位，实际按当前设备行数动态定位）
    L.ref_callout_pad = S(compact ? 10 : 12);
    L.ref_callout_icon = S(22);
    L.ref_callout_text_x = L.ref_callout_pad + L.ref_callout_icon + S(10);
    L.ref_callout_text_w = L.content_w - L.ref_callout_text_x - L.ref_callout_pad;
    L.ref_callout_title_h = thSection + S(2);
    L.ref_callout_body_h = MeasureWrappedHeight(hdc, g_font_small, L.ref_callout_text_w, kRefCalloutBody);
    L.ref_callout_h = L.ref_callout_pad + L.ref_callout_title_h + S(2) +
                      L.ref_callout_body_h + L.ref_callout_pad;
    L.ref_callout_y = L.ref_card_y + L.ref_card_h + S(14);
    const int refresh_end = L.ref_callout_y + L.ref_callout_h + L.right_pad;

    // ---- 板载配置页（K5 Ultra 专属）----
    // ---- 板载配置页（K5 Ultra 专属）：标题 + 副标题由父窗口绘制，4 行（3 套板载 + 1 个开关）
    // 交给自绘的板载列表子窗口，行高/高亮/悬停/开关几何与左侧设备列表完全一致 ----
    int by = L.body_y;
    L.board_title_y = by;
    L.board_sub_y = by + thSection + S(2);
    by = L.board_sub_y + thSmall + S(8);
    L.board_list_x = L.content_x - S(2);
    L.board_list_y = by;
    L.board_list_w = L.content_w + S(4);
    L.board_slot_h = S(compact ? 46 : 52);
    L.board_list_h = (kBoardCount + 1) * L.board_slot_h;
    const int board_end = L.board_list_y + L.board_list_h + L.right_pad;

    L.right_h = Max2(Max2(appearance_end, refresh_end), board_end) - L.right_y;

    // ---- 左侧设备列表 ----
    L.left_h = L.right_h;
    L.left_title_y = L.left_y + L.left_pad;
    L.left_sub_y = L.left_title_y + thSection + S(3);
    L.list_x = L.left_x + L.left_pad;
    L.list_y = L.left_sub_y + thSmall + S(compact ? 10 : 12);
    L.list_w = L.left_w - L.left_pad * 2;
    L.reorder_h = Max2(S(28), thBase + S(14));
    L.reorder_gap = S(8);
    L.reorder_w = (L.list_w - L.reorder_gap) / 2;
    L.reset_order_h = L.reorder_h;
    L.hint_h = thSmall * 2 + S(2);
    L.hint_y = L.left_y + L.left_h - L.left_pad - L.hint_h;
    L.reset_order_y = L.hint_y - S(10) - L.reset_order_h;
    L.reorder_y = L.reset_order_y - L.reorder_gap - L.reorder_h;
    L.list_h = L.reorder_y - S(10) - L.list_y;
    L.row_h = L.list_h / kDeviceCount;

    // 板载列表行高与设备列表保持一致；若 4 行把右卡片撑得更高，就重算左栏行高
    // （每次迭代按 4/5 比例收敛，几次即可稳定）
    for (int pass = 0; pass < 6; ++pass)
    {
        L.board_slot_h = L.row_h;
        L.board_list_h = (kBoardCount + 1) * L.board_slot_h;
        const int need = L.board_list_y + L.board_list_h + L.right_pad - L.right_y;
        if (need <= L.right_h)
            break;
        L.right_h = need;
        L.left_h = L.right_h;
        L.hint_y = L.left_y + L.left_h - L.left_pad - L.hint_h;
        L.reset_order_y = L.hint_y - S(10) - L.reset_order_h;
        L.reorder_y = L.reset_order_y - L.reorder_gap - L.reorder_h;
        L.list_h = L.reorder_y - S(10) - L.list_y;
        L.row_h = L.list_h / kDeviceCount;
    }
    L.board_slot_h = L.row_h;
    L.board_list_h = (kBoardCount + 1) * L.board_slot_h;

    // ---- 底部全局布局 ----
    L.bottom_y = L.right_y + L.right_h + S(compact ? 12 : 14);
    L.bottom_x = L.margin;
    L.bottom_w = L.w - L.margin * 2;
    L.bottom_h = L.field_h + S(compact ? 16 : 20);
    L.g_field_h = L.field_h;
    L.g_field_y = L.bottom_y + (L.bottom_h - L.field_h) / 2;
    L.g_lbl_w = g_lbl_w;
    L.g_ed_w = g_ed_w;
    // 5 组内容在卡片内左右留白相等、相邻间距相等（把多余宽度均分到 4 个间隙）
    const int g_total = g_field_w * kLayoutFieldsCount + g_tog_w0 + g_tog_w1 + g_seg_w;
    const int g_inner = L.bottom_w - 2 * L.bottom_pad;
    int g_gap = (g_inner - g_total) / 4;
    if (g_gap < g_gap_min)
        g_gap = g_gap_min;
    L.g_tog_w[0] = g_tog_w0;
    L.g_tog_w[1] = g_tog_w1;
    L.g_tog_h = Max2(L.field_h, S(24));
    L.g_tog_y = L.bottom_y + (L.bottom_h - L.g_tog_h) / 2;
    L.g_theme_w = g_seg_w;
    L.g_theme_h = L.field_h;
    L.g_theme_y = L.bottom_y + (L.bottom_h - L.g_theme_h) / 2;
    int gx = L.bottom_x + L.bottom_pad;
    for (int i = 0; i < kLayoutFieldsCount; ++i)
    {
        L.g_lbl_x[i] = gx;
        L.g_ed_x[i] = gx + g_lbl_w + S(6);
        gx = L.g_ed_x[i] + g_ed_w + g_gap;
    }
    L.g_tog_x[0] = gx;
    L.g_tog_x[1] = gx + g_tog_w0 + g_gap;
    L.g_theme_x = L.g_tog_x[1] + g_tog_w1 + g_gap;

    // ---- 底部按钮 ----
    L.btn_h = Max2(S(compact ? 32 : 34), thBase + S(16));
    L.btn_y = L.bottom_y + L.bottom_h + S(compact ? 12 : 14);
    // “全部恢复默认”放在底部按钮行最左侧，和右侧的应用 / 取消 / 确定同高
    L.g_reset_w = g_reset_w;
    L.g_reset_h = L.btn_h;
    L.g_reset_x = L.margin;
    L.g_reset_y = L.btn_y;
    const int btn_gap = S(8);
    L.btn_ok_w = Max2(S(compact ? 76 : 84), MeasureText(hdc, g_font_base, L"确定") + S(32));
    L.btn_apply_w = Max2(S(68), MeasureText(hdc, g_font_base, L"应用") + S(28));
    L.btn_cancel_w = Max2(S(68), MeasureText(hdc, g_font_base, L"取消") + S(28));
    L.btn_ok_x = L.w - L.margin - L.btn_ok_w;
    L.btn_cancel_x = L.btn_ok_x - btn_gap - L.btn_cancel_w;
    L.btn_apply_x = L.btn_cancel_x - btn_gap - L.btn_apply_w;
    L.h = L.btn_y + L.btn_h + S(compact ? 16 : 20);

    ReleaseDC(hDlg, hdc);
}

void ComputeLayout(HWND hDlg)
{
    ComputeLayoutPass(hDlg, false);
    RECT wa{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0))
        return;
    if (g_lay.h > wa.bottom - wa.top - S(8))
        ComputeLayoutPass(hDlg, true);
}

int RefRowsForDev(int dev)
{
    int n = 0;
    for (int i = 0; i < kRefFieldsCount; ++i)
        if (kRefFields[i].dev == dev)
            ++n;
    return Max2(1, (n + 1) / 2);
}

int RefCardHeightForRows(int rows)
{
    const int top_pad = g_lay.ref_lbl_y[0] - g_lay.ref_card_y;
    return g_lay.ref_lbl_y[rows - 1] + g_lay.ref_row_h + top_pad - g_lay.ref_card_y;
}

// ---- 背景、卡片、文字绘制 ----

// 对话框底层：浅灰蓝底 + 三张主卡片 + 当前页签的子卡片。
// (ox, oy) 是该层在目标 DC 里的坐标偏移：PaintAll 传 0；自绘控件铺底时传负的控件左上角，
// 并把 w/h 设为控件宽高，就等于"把父窗口在该位置的底图原样画进这块小位图"。
// 这是所有清底的唯一来源，以后新增任何圆角自绘控件都不用（也不能）自己另写底色。
void PaintDialogChrome(HDC dc, int w, int h, int ox, int oy)
{
    if (!GdiplusToken())
        return;
    const DlgLayout& L = g_lay;
    const int ref_rows_cur = RefRowsForDev(g_cur_dev);
    const int ref_card_h_cur = RefCardHeightForRows(ref_rows_cur);
    const int ref_callout_y_cur = L.ref_card_y + ref_card_h_cur + S(14);

    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);

    // 液态玻璃底：冰蓝 → 浅紫的清澈渐变，叠上冷调为主、暖色点缀的柔和色团，
        // 像流动的壁纸一样透过玻璃卡片，而不是一团发灰的粉紫。
        const float dw = (float)L.w;
        const float dh = (float)L.h;
        if (dw <= 0.0f || dh <= 0.0f)
        {
            Gdiplus::SolidBrush bg(Gp(kDialogBg));
            g.FillRectangle(&bg, 0, 0, w, h);
        }
        else
        {
            const bool dk = g_dark_ui;
            Gdiplus::LinearGradientBrush bg(
                Gdiplus::PointF((float)ox, (float)oy),
                Gdiplus::PointF((float)ox + dw, (float)oy + dh),
                dk ? Gdiplus::Color(255, 8, 12, 24) : Gdiplus::Color(255, 216, 236, 255),
                dk ? Gdiplus::Color(255, 24, 16, 46) : Gdiplus::Color(255, 241, 229, 255));
            g.FillRectangle(&bg, 0, 0, w, h);

            if (dk)
            {
                // 深色极光：低亮度底上叠几团深蓝/紫/青/玫红/琥珀色光晕，玻璃卡片后仍能透出层次。
                FillGlassBlob(g, (float)ox + dw * 0.10f, (float)oy + dh * 0.06f,
                              dw * 0.50f, dh * 0.42f, Gdiplus::Color(172, 30, 92, 255));
                FillGlassBlob(g, (float)ox + dw * 0.94f, (float)oy + dh * 0.12f,
                              dw * 0.44f, dh * 0.38f, Gdiplus::Color(138, 128, 76, 255));
                FillGlassBlob(g, (float)ox + dw * 0.14f, (float)oy + dh * 0.96f,
                              dw * 0.54f, dh * 0.44f, Gdiplus::Color(122, 16, 186, 212));
                FillGlassBlob(g, (float)ox + dw * 0.90f, (float)oy + dh * 0.84f,
                              dw * 0.48f, dh * 0.42f, Gdiplus::Color(96, 236, 72, 142));
                FillGlassBlob(g, (float)ox + dw * 0.56f, (float)oy + dh * 0.02f,
                              dw * 0.34f, dh * 0.22f, Gdiplus::Color(48, 245, 176, 96));
                FillGlassBlob(g, (float)ox + dw * 0.50f, (float)oy + dh * 0.52f,
                              dw * 0.40f, dh * 0.34f, Gdiplus::Color(26, 120, 170, 255));
            }
            else
            {
                FillGlassBlob(g, (float)ox + dw * 0.10f, (float)oy + dh * 0.06f,
                              dw * 0.50f, dh * 0.42f, Gdiplus::Color(180, 68, 148, 255));
                FillGlassBlob(g, (float)ox + dw * 0.94f, (float)oy + dh * 0.12f,
                              dw * 0.44f, dh * 0.38f, Gdiplus::Color(148, 146, 122, 255));
                FillGlassBlob(g, (float)ox + dw * 0.14f, (float)oy + dh * 0.96f,
                              dw * 0.54f, dh * 0.44f, Gdiplus::Color(148, 42, 214, 214));
                FillGlassBlob(g, (float)ox + dw * 0.90f, (float)oy + dh * 0.84f,
                              dw * 0.48f, dh * 0.42f, Gdiplus::Color(112, 255, 126, 172));
                FillGlassBlob(g, (float)ox + dw * 0.56f, (float)oy + dh * 0.02f,
                              dw * 0.34f, dh * 0.22f, Gdiplus::Color(76, 255, 222, 160));
                FillGlassBlob(g, (float)ox + dw * 0.50f, (float)oy + dh * 0.52f,
                              dw * 0.40f, dh * 0.34f, Gdiplus::Color(42, 255, 255, 255));
            }
        }

    // 顶部液态玻璃标题栏：直接延续整窗极光渐变，只在最上方叠一层很淡的玻璃高光，
    // 不单独铺一条不透明色带，避免出现和内容割裂的“系统标题栏”。
    if (L.title_h > 0 && dw > 0.0f && dh > 0.0f)
    {
        Gdiplus::RectF th_rc((float)ox, (float)oy, dw, (float)L.title_h);
        Gdiplus::LinearGradientBrush th_hl(
            th_rc,
            g_dark_ui ? Gdiplus::Color(34, 255, 255, 255) : Gdiplus::Color(96, 255, 255, 255),
            Gdiplus::Color(0, 255, 255, 255), 90.0f);
        g.FillRectangle(&th_hl, th_rc);
    }

    DrawCard(g, ox + L.left_x, oy + L.left_y, L.left_w, L.left_h, S(16), true);
    DrawCard(g, ox + L.right_x, oy + L.right_y, L.right_w, L.right_h, S(16), true);
    DrawCard(g, ox + L.bottom_x, oy + L.bottom_y, L.bottom_w, L.bottom_h, S(14), true);

    if (g_cur_tab == 0)
    {
        DrawSubCard(g, ox + L.content_x, oy + L.sec1_card_y, L.content_w, L.sec1_card_h, S(12));
        DrawSubCard(g, ox + L.content_x, oy + L.sec2_card_y, L.content_w, L.sec2_card_h, S(12));
    }
    else if (g_cur_tab == 1)
    {
        DrawSubCard(g, ox + L.content_x, oy + L.ref_card_y, L.content_w, ref_card_h_cur, S(12));
        const int call_x = ox + L.content_x;
        const int call_y = oy + ref_callout_y_cur;
        {
            Gdiplus::GraphicsPath cp;
            AddRoundRect(cp, Gdiplus::RectF((float)call_x, (float)call_y,
                                             (float)L.content_w, (float)L.ref_callout_h),
                         (float)S(12));
            Gdiplus::LinearGradientBrush cb(
                Gdiplus::RectF((float)call_x, (float)call_y,
                               (float)L.content_w, (float)L.ref_callout_h),
                g_dark_ui ? Gdiplus::Color(138, 28, 72, 138) : Gdiplus::Color(150, 226, 241, 255),
                g_dark_ui ? Gdiplus::Color(102, 18, 52, 108) : Gdiplus::Color(108, 200, 226, 255), 90.0f);
            g.FillPath(&cb, &cp);
            g.SetClip(&cp);
            Gdiplus::LinearGradientBrush chl(
                Gdiplus::RectF((float)call_x, (float)call_y,
                               (float)L.content_w, (float)L.ref_callout_h * 0.48f),
                Gdiplus::Color(g_dark_ui ? 26 : 56, 255, 255, 255),
                Gdiplus::Color(0, 255, 255, 255), 90.0f);
            g.FillRectangle(&chl, (float)call_x, (float)call_y,
                            (float)L.content_w, (float)L.ref_callout_h * 0.48f);
            g.ResetClip();
        }
        Gdiplus::Pen infoPen(Gdiplus::Color(g_dark_ui ? 90 : 220, 255, 255, 255), 1.2f);
        StrokeRoundRect(g, (float)call_x + 0.6f, (float)call_y + 0.6f,
                        (float)L.content_w - 1.2f, (float)L.ref_callout_h - 1.2f,
                        (float)S(12), infoPen);
    }
}

// 自绘控件通用铺底：把控件矩形位置下方的真实底图（底色/卡片/子卡片）重画一遍。
// WS_CLIPCHILDREN 下父窗口不会替子按钮擦背景，BS_OWNERDRAW 默认又是按钮灰，
// 统一走这里后，无论控件落在卡片上还是窗口底部，四角都不会再露灰底或残留旧像素。
void PaintControlBackdrop(HDC hdc, const RECT& rc, HWND ctl)
{
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0)
        return;
    if (g_lay.w <= 0)
    {
        FillRect(hdc, &rc, (HBRUSH)GetStockObject(WHITE_BRUSH));
        return;
    }
    // rcItem 是控件自身客户坐标（从 0 开始），必须另外取控件在父对话框客户区里的
    // 位置，才能知道它下面压着的是哪一块底图（白卡片 / 子卡片 / 窗口底色）。
    int left = 0, top = 0;
    if (ctl)
    {
        RECT wr{};
        GetWindowRect(ctl, &wr);
        POINT pt{ wr.left, wr.top };
        MapWindowPoints(HWND_DESKTOP, GetParent(ctl), &pt, 1);
        left = pt.x;
        top = pt.y;
    }
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old = SelectObject(mem, bmp);
    PaintDialogChrome(mem, w, h, -left, -top);
    BitBlt(hdc, rc.left, rc.top, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}

// 点击“应用”后的短暂成功提示：底部左侧现在是“全部恢复默认”按钮，提示放在
// 它和右侧“应用”按钮之间的空白里，避免被子窗口盖住；按钮本身也切到“已应用”。
void DrawApplyToast(HDC dc)
{
    if (!g_apply_feedback)
        return;
    const int d = S(18);
    const int text_w = MeasureText(dc, g_font_base, L"设置已应用");
    const int toast_w = d + S(8) + text_w;
    const int gap_left = g_lay.g_reset_x + g_lay.g_reset_w + S(16);
    const int gap_right = g_lay.btn_apply_x - S(16);
    int x = gap_left + (gap_right - gap_left - toast_w) / 2;
    if (x < gap_left)
        x = gap_left;
    const int y = g_lay.btn_y + (g_lay.btn_h - d) / 2;
    if (GdiplusToken())
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::SolidBrush circle(Gp(RGB(22, 163, 74)));
        g.FillEllipse(&circle, (float)x, (float)y, (float)d, (float)d);
        Gdiplus::Pen tick(Gdiplus::Color(255, 255, 255, 255), (Gdiplus::REAL)Max2(2, S(2)));
        tick.SetStartCap(Gdiplus::LineCapRound);
        tick.SetEndCap(Gdiplus::LineCapRound);
        Gdiplus::PointF pts[3] = {
            { (Gdiplus::REAL)(x + d * 0.26f), (Gdiplus::REAL)(y + d * 0.53f) },
            { (Gdiplus::REAL)(x + d * 0.43f), (Gdiplus::REAL)(y + d * 0.69f) },
            { (Gdiplus::REAL)(x + d * 0.75f), (Gdiplus::REAL)(y + d * 0.35f) }
        };
        g.DrawLines(&tick, pts, 3);
    }
    DrawTextIn(dc, g_font_base, g_dark_ui ? RGB(134, 239, 172) : RGB(21, 128, 61),
               x + d + S(8), g_lay.btn_y, S(220),
               g_lay.btn_h, L"设置已应用", DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}

HBRUSH WhiteBrush();

// ---- 全自绘板载列表（K5 Ultra 板载配置页）----
// 与左侧设备列表同款：独立子窗口整块双缓冲绘制，悬停/当前生效行用同一组圆角底色和描边，
// 34px 方形徽标 + g_font_list 名称 + 36×20 Switch，只把设备图标换成板载编号。
// 前 kBoardCount 行是三套板载（互斥，只有 Switch 是切换热区），
// 最后一行是「双击 K5 Ultra 电量段切换板载」开关（整行可点）。
int BoardRowCount()
{
    return kBoardCount + 1;
}

void BoardRowRect(HWND hwnd, int row, RECT& rc)
{
    RECT cr{};
    GetClientRect(hwnd, &cr);
    rc.left = cr.left + S(2);
    rc.right = cr.right - S(2);
    rc.top = row * g_lay.board_slot_h + S(2);
    rc.bottom = (row + 1) * g_lay.board_slot_h - S(2);
}

void BoardSwitchRect(HWND hwnd, int row, RECT& rc)
{
    RECT rr{};
    BoardRowRect(hwnd, row, rr);
    const int sw = S(36), sh = S(20);
    rc.right = rr.right - S(10);
    rc.left = rc.right - sw;
    rc.top = rr.top + ((rr.bottom - rr.top) - sh) / 2;
    rc.bottom = rc.top + sh;
}

void InvalidateBoardRow(HWND hwnd, int row)
{
    if (row < 0 || row >= BoardRowCount())
        return;
    RECT rc{};
    BoardRowRect(hwnd, row, rc);
    InflateRect(&rc, S(1), S(1));
    InvalidateRect(hwnd, &rc, FALSE);
}

int BoardRowAt(HWND hwnd, LPARAM lp, POINT* out_pt = nullptr)
{
    RECT cr{};
    GetClientRect(hwnd, &cr);
    POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
    if (out_pt)
        *out_pt = pt;
    if (pt.x < cr.left || pt.x >= cr.right || pt.y < cr.top || pt.y >= cr.bottom)
        return -1;
    if (g_lay.board_slot_h <= 0)
        return -1;
    const int row = (pt.y - cr.top) / g_lay.board_slot_h;
    return (row >= 0 && row < BoardRowCount()) ? row : -1;
}

void RunBoardSwitch(int target)
{
    if (target < 0 || target >= kBoardCount)
        return;
    if (!BoardAvailable())
        return;
    if (BoardUiSelected() == target)
        return;
    // 点击即先亮目标开关；真正的 HID 切换在后台线程完成。
    g_board_ui_pending = target;
    g_board_ui_pending_since = GetTickCount64();
    Plugin::Instance().RequestK5BoardSelect(target);
}

void PaintBoardList(HWND hwnd, HDC dc)
{
    RECT cr{};
    GetClientRect(hwnd, &cr);
    // 列表窗口自身不再铺纯白：直接复用整窗的玻璃底图，和所在卡片连成一体。
    PaintControlBackdrop(dc, cr, hwnd);

    const bool avail = BoardAvailable();
    // 未检测到 K5 Ultra：前三行板载位置改为居中提示（无法切换），
    // 最后一行的「双击切换板载」开关仍然显示并可以拨动。
    if (!avail)
    {
        const int cx = (cr.left + cr.right) / 2;
        const int hint_h = kBoardCount * g_lay.board_slot_h;
        const int cy = cr.top + hint_h / 2;
        const int icon = S(40);
        const int top = cy - S(48);
        if (GdiplusToken())
        {
            Gdiplus::Graphics g(dc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            Gdiplus::SolidBrush ib(g_dark_ui ? Gdiplus::Color(42, 255, 255, 255) : Gdiplus::Color(150, 255, 255, 255));
            g.FillEllipse(&ib, (float)(cx - icon / 2), (float)top, (float)icon, (float)icon);
            Gdiplus::Pen ep(Gdiplus::Color(g_dark_ui ? 96 : 225, 255, 255, 255), 1.0f);
            g.DrawEllipse(&ep, (float)(cx - icon / 2) + 0.5f, (float)top + 0.5f,
                          (float)icon - 1.0f, (float)icon - 1.0f);
        }
        DrawTextIn(dc, g_font_section, kMuted, cx - icon / 2, top, icon, icon, L"!",
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        DrawTextIn(dc, g_font_list, kInk, cr.left + S(10), top + icon + S(10),
                   (cr.right - cr.left) - S(20), S(24), L"未检测到 K5 Ultra，无法切换板载配置",
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        DrawTextIn(dc, g_font_small, kMuted, cr.left + S(10), top + icon + S(36),
                   (cr.right - cr.left) - S(20), S(22), L"请确认鼠标已连接并处于唤醒状态",
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    const int cur = BoardUiSelected();
    for (int row = 0; row < BoardRowCount(); ++row)
    {
        if (!avail && row < kBoardCount)
            continue;
        RECT rc{};
        BoardRowRect(hwnd, row, rc);
        const int row_h = rc.bottom - rc.top;
        const bool is_toggle = (row == kBoardCount);
        const bool on = is_toggle ? g_board_dblclick_cycle : (cur == row);
        const bool hov = (row == g_board_hover_row) || (row == g_board_focus_row);
        const bool active = !is_toggle && cur == row;

        if (GdiplusToken())
        {
            Gdiplus::Graphics g(dc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            if (active)
            {
                FillRoundRect(g, (float)rc.left, (float)rc.top,
                              (float)(rc.right - rc.left), (float)row_h,
                              (float)S(11), g_dark_ui ? Gdiplus::Color(52, 255, 255, 255)
                                                      : Gdiplus::Color(158, 255, 255, 255));
                Gdiplus::Pen p(g_dark_ui ? Gdiplus::Color(96, 255, 255, 255)
                                         : Gdiplus::Color(228, 255, 255, 255), 1.2f);
                StrokeRoundRect(g, (float)rc.left + 0.6f, (float)rc.top + 0.6f,
                                (float)(rc.right - rc.left) - 1.2f, (float)row_h - 1.2f,
                                (float)S(11), p);
            }
            else if (hov)
            {
                FillRoundRect(g, (float)rc.left, (float)rc.top,
                              (float)(rc.right - rc.left), (float)row_h,
                              (float)S(11), g_dark_ui ? Gdiplus::Color(26, 255, 255, 255)
                                                      : Gdiplus::Color(88, 255, 255, 255));
            }
        }

        RECT sr{};
        BoardSwitchRect(hwnd, row, sr);
        if (is_toggle)
        {
            const int text_x = rc.left + S(9);
            const int text_w = sr.left - S(10) - text_x;
            const std::wstring toggle_label = BoardDblClickLabel();
            DrawTextIn(dc, g_font_base, hov ? kAccentDark : kInk2, text_x, rc.top, text_w, row_h,
                       toggle_label.c_str(), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        else
        {
            // 左侧 34px 方块沿用 K5 Ultra 在设备列表里的暖色，只把图标换成编号。
            const int tile = S(34);
            const int tile_x = rc.left + S(9);
            const int tile_y = rc.top + (row_h - tile) / 2;
            COLORREF soft = RGB(254, 243, 199);
            const COLORREF strong = DeviceStyleFor(4, soft);
            if (GdiplusToken())
            {
                Gdiplus::Graphics g(dc);
                g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                DrawGlassTile(g, (float)tile_x, (float)tile_y, (float)tile, soft, strong);
            }
            wchar_t num[8]{};
            swprintf(num, 8, L"%d", row + 1);
            DrawTextIn(dc, g_font_list,
                       g_dark_ui ? MixColor(strong, RGB(255, 255, 255), 0.52f) : strong,
                       tile_x, tile_y, tile, tile, num,
                       DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            const std::wstring label = Plugin::Instance().K5BoardLabel(row);
            const int text_x = tile_x + tile + S(10);
            const int text_w = sr.left - S(10) - text_x;
            DrawTextIn(dc, g_font_list, kInk, text_x, rc.top, text_w, row_h, label.c_str(),
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        float sw_pos = 0.0f, sw_press = 0.0f;
        GetSwitchVisual(hwnd, row, on, sw_pos, sw_press);
        DrawSwitch(dc, sr.left, sr.top, sr.right - sr.left, sr.bottom - sr.top, on,
                   sw_pos, sw_press);
    }
}

LRESULT CALLBACK BoardListProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    const HWND hDlg = GetParent(hwnd);
    switch (msg)
    {
    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int w = rc.right, h = rc.bottom;
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
            HGDIOBJ old = SelectObject(mem, bmp);
            PaintBoardList(hwnd, mem);
            BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }

    case WM_MOUSEMOVE:
        {
            if (g_switch_drag_owner == hwnd && g_switch_drag_slot >= 0)
            {
                SwitchPressMove(hwnd, g_switch_drag_slot, GET_X_LPARAM(lp));
                return 0;
            }
            int row = BoardRowAt(hwnd, lp);
            if (!BoardAvailable() && row < kBoardCount)
                row = -1; // 未检测到设备时前三行只是提示，不参与悬停高亮
            if (row != g_board_hover_row)
            {
                const int old = g_board_hover_row;
                g_board_hover_row = row;
                InvalidateBoardRow(hwnd, old);
                InvalidateBoardRow(hwnd, row);
            }
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            return 0;
        }

    case WM_MOUSELEAVE:
        if (g_board_hover_row != -1)
        {
            const int old = g_board_hover_row;
            g_board_hover_row = -1;
            InvalidateBoardRow(hwnd, old);
        }
        return 0;

    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        {
            POINT pt{};
            const int row = BoardRowAt(hwnd, lp, &pt);
            if (row < 0)
                return 0;
            SetFocus(hwnd);
            if (row == kBoardCount)
            {
                // 第 4 行双击切换开关与设备是否在线无关，整行可点，也支持拖拽拨动。
                SwitchPressBegin(hwnd, row, g_board_dblclick_cycle, pt.x);
                SetCapture(hwnd);
                return 0;
            }
            if (!BoardAvailable())
                return 0;
            RECT sr{};
            BoardSwitchRect(hwnd, row, sr);
            if (PtInRect(&sr, pt))
            {
                // 只有右侧 Switch 是板载切换热区：先捕获，松手时再决定点击/拖拽结果。
                SwitchPressBegin(hwnd, row, BoardUiSelected() == row, pt.x);
                SetCapture(hwnd);
            }
            return 0;
        }

    case WM_LBUTTONUP:
        {
            if (g_switch_drag_owner == hwnd && g_switch_drag_slot >= 0)
            {
                const int row = g_switch_drag_slot;
                const bool cur = (row == kBoardCount) ? g_board_dblclick_cycle
                                                      : (BoardUiSelected() == row);
                bool newOn = cur;
                const bool changed = SwitchPressEnd(hwnd, row, false, cur, newOn);
                if (GetCapture() == hwnd)
                    ReleaseCapture();
                if (row == kBoardCount)
                {
                    if (changed)
                        g_board_dblclick_cycle = newOn;
                    InvalidateBoardRow(hwnd, row);
                }
                else if (cur)
                {
                    // 板载配置互斥，当前生效项不能“拖关”，松开后弹回开启位。
                    if (!newOn)
                        SnapSwitchTo(hwnd, row, true);
                    InvalidateBoardRow(hwnd, row);
                }
                else if (changed)
                {
                    RunBoardSwitch(row);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    InvalidateRect(hDlg, nullptr, FALSE);
                }
                else
                {
                    InvalidateBoardRow(hwnd, row);
                }
                return 0;
            }
            return 0;
        }

    case WM_CAPTURECHANGED:
        if ((HWND)lp != hwnd && g_switch_drag_owner == hwnd && g_switch_drag_slot >= 0)
        {
            const int row = g_switch_drag_slot;
            const bool cur = (row == kBoardCount) ? g_board_dblclick_cycle
                                                  : (BoardUiSelected() == row);
            bool newOn = cur;
            SwitchPressEnd(hwnd, row, true, cur, newOn);
            InvalidateBoardRow(hwnd, row);
            return 0;
        }
        return 0;

    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;

    case WM_KEYDOWN:
        if (wp == VK_UP || wp == VK_DOWN)
        {
            const int total = BoardRowCount();
            int row = (g_board_focus_row < 0) ? 0 : g_board_focus_row;
            row += (wp == VK_UP) ? -1 : 1;
            if (row < 0)
                row = 0;
            if (row >= total)
                row = total - 1;
            if (row != g_board_focus_row)
            {
                const int old = g_board_focus_row;
                g_board_focus_row = row;
                InvalidateBoardRow(hwnd, old);
                InvalidateBoardRow(hwnd, row);
            }
            return 0;
        }
        if (wp == VK_SPACE || wp == VK_RETURN)
        {
            const int row = g_board_focus_row;
            if (row == kBoardCount)
            {
                g_board_dblclick_cycle = !g_board_dblclick_cycle;
                InvalidateBoardRow(hwnd, row);
            }
            else if (row >= 0 && row < kBoardCount && BoardAvailable())
            {
                RunBoardSwitch(row);
                InvalidateRect(hwnd, nullptr, FALSE);
                InvalidateRect(hDlg, nullptr, FALSE);
            }
            return 0;
        }
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void PaintAll(HWND hDlg, HDC dc, int w, int h)
{
    Plugin* self = (Plugin*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
    if (!self || !g_font_base || g_cur_dev < 0 || g_cur_dev >= kDeviceCount)
        return;
    const DlgLayout& L = g_lay;
    // 底色、三张卡片、子卡片与自绘控件铺底共用同一份实现
    PaintDialogChrome(dc, w, h, 0, 0);
    // 自绘标题栏文字：和整窗背景同为液态玻璃质感，标题文字直接落在极光渐变上。
    if (L.title_h > 0)
        DrawTextIn(dc, g_font_section, kInk, L.margin, 0,
                   L.title_close_x - L.margin - S(8), L.title_h, L"外设电量显示",
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    const int ref_rows_cur = RefRowsForDev(g_cur_dev);
    const int ref_card_h_cur = RefCardHeightForRows(ref_rows_cur);
    const int ref_callout_y_cur = L.ref_card_y + ref_card_h_cur + S(14);

    // 左侧标题与提示
    DrawTextIn(dc, g_font_section, kInk, L.list_x, L.left_title_y, L.list_w, S(24),
               L"设备", DT_LEFT | DT_TOP | DT_SINGLELINE);
    DrawTextIn(dc, g_font_small, kMuted, L.list_x, L.left_sub_y, L.list_w, S(20),
               L"开启后显示在任务栏", DT_LEFT | DT_TOP | DT_SINGLELINE);

    bool any = false;
    for (int d = 0; d < kDeviceCount; ++d)
        any = any || self->DlgShowFor(d);
    if (!any)
        DrawTextIn(dc, g_font_small, kWarm, L.list_x, L.hint_y, L.list_w, L.hint_h,
                   L"全部已关闭，任务栏只显示占位项", DT_LEFT | DT_TOP | DT_WORDBREAK);

    // 右侧设备标题、类别、重命名框
    const bool renaming = (g_name_edit != nullptr);
    if (!renaming)
    {
        const wchar_t* name = g_dlg_names[g_cur_dev].c_str();
        const int maxNameW = L.rename_x - S(10) - L.name_x;
        const int nameW = Min2(MeasureText(dc, g_font_name, name), maxNameW);
        DrawTextIn(dc, g_font_name, kInk, L.name_x, L.name_y, maxNameW, L.name_h, name,
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        const wchar_t* kind = kDeviceKind[g_cur_dev];
        const int tagW = MeasureText(dc, g_font_small, kind) + S(16);
        const int tagH = S(24);
        const int tagX = L.name_x + nameW + S(10);
        if (tagX + tagW <= L.rename_x - S(8))
            DrawTag(dc, tagX, L.name_y + (L.name_h - tagH) / 2, tagW, tagH, kind);
    }
    // 改名状态：不再画圆角框，EDIT 直接替换标题文字（见 BeginRename）。

    // 当前焦点输入框的圆角外框
    HWND focus = GetFocus();
    auto fieldFocused = [&](UINT id) { return GetDlgItem(hDlg, id) == focus; };

    if (g_cur_tab == 0)
    {
        DrawTextIn(dc, g_font_section, kInk2, L.content_x, L.sec1_title_y, L.content_w, S(24),
                   L"阈值与尺寸", DT_LEFT | DT_TOP | DT_SINGLELINE);

        {
            // 细分隔线：让两列设置项有轻盈的网格结构，不靠整块色条切割卡片。
            if (GdiplusToken())
            {
                Gdiplus::Graphics g(dc);
                g.SetSmoothingMode(Gdiplus::SmoothingModeNone);
                Gdiplus::Pen sep(g_dark_ui ? Gdiplus::Color(26, 255, 255, 255)
                                           : Gdiplus::Color(24, 15, 23, 42), 1.0f);
                const int gap_x = L.num_col_x[1] - (L.num_col_x[0] + L.num_cell_w);
                const int div_x = L.num_col_x[0] + L.num_cell_w + gap_x / 2;
                const int pad_y = L.num_lbl_y[0] - L.sec1_card_y;
                g.DrawLine(&sep, div_x, L.sec1_card_y + pad_y,
                           div_x, L.sec1_card_y + L.sec1_card_h - pad_y);
                const int gap_y = L.num_lbl_y[1] - (L.num_lbl_y[0] + L.num_row_h);
                const int div_y = L.num_lbl_y[0] + L.num_row_h + gap_y / 2;
                const int line_x0 = L.num_col_x[0];
                const int line_x1 = L.num_col_x[1] + L.num_cell_w;
                g.DrawLine(&sep, line_x0, div_y, line_x1, div_y);
            }
            for (int i = 0; i < kNumFieldsCount; ++i)
            {
                const int col = i % 2, row = i / 2;
                const int lbl_w = L.num_cell_w - L.num_field_w - S(8);
                DrawTextIn(dc, g_font_base, kInk2, L.num_col_x[col], L.num_lbl_y[row],
                           lbl_w, L.num_row_h, kNumFields[i].label,
                           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                DrawFieldBox(dc, L.num_field_x[col], L.num_field_y[row], L.num_field_w, L.field_h,
                             fieldFocused(IDC_NUM0 + g_cur_dev * kNumFieldsCount + i));
            }
        }

        DrawTextIn(dc, g_font_section, kInk2, L.content_x, L.sec2_title_y, L.content_w, S(24),
                   L"电量配色", DT_LEFT | DT_TOP | DT_SINGLELINE);
        const int hintW = MeasureText(dc, g_font_small, L"点击色块修改");
        DrawTextIn(dc, g_font_small, kMuted, L.content_x + L.content_w - hintW, L.sec2_title_y,
                   hintW, S(24), L"点击色块修改", DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        for (int k = 0; k < kColorRowsCount; ++k)
            DrawTextIn(dc, g_font_small, kMuted, L.color_chip_x[k], L.color_head_y,
                       L.color_chip_w, S(20), kColorRows[k],
                       DT_CENTER | DT_TOP | DT_SINGLELINE);
        for (int r = 0; r < 2; ++r)
            DrawTextIn(dc, g_font_small, kInk2, L.color_lbl_x, L.color_row_y[r],
                       L.color_lbl_w, L.color_chip_h, kColorHeads[r],
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        DrawTextIn(dc, g_font_base, kInk2, L.noread_lbl_x, L.bottom_row_y,
                   L.noread_field_x - S(8) - L.noread_lbl_x, L.bottom_row_h, kNoReadLabel,
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        DrawFieldBox(dc, L.noread_field_x, L.noread_field_y, L.noread_field_w, L.noread_field_h,
                     fieldFocused(IDC_NOREAD0 + g_cur_dev));
    }
    else if (g_cur_tab == 1)
    {
        DrawTextIn(dc, g_font_section, kInk2, L.content_x, L.ref_title_y, L.content_w, S(24),
                   L"刷新参数", DT_LEFT | DT_TOP | DT_SINGLELINE);
        DrawTextIn(dc, g_font_small, kMuted, L.content_x, L.ref_sub_y, L.content_w, S(20),
                   L"仅作用于当前设备，单位为秒", DT_LEFT | DT_TOP | DT_SINGLELINE);

        if (GdiplusToken())
        {
            Gdiplus::Graphics g(dc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeNone);
            Gdiplus::Pen sep(g_dark_ui ? Gdiplus::Color(26, 255, 255, 255)
                                       : Gdiplus::Color(24, 15, 23, 42), 1.0f);
            const int gap_x = L.ref_x[1] - (L.ref_x[0] + L.ref_cell_w);
            const int div_x = L.ref_x[0] + L.ref_cell_w + gap_x / 2;
            const int pad_y = L.ref_lbl_y[0] - L.ref_card_y;
            g.DrawLine(&sep, div_x, L.ref_card_y + pad_y,
                       div_x, L.ref_card_y + ref_card_h_cur - pad_y);
            const int gap_y = L.ref_lbl_y[1] - (L.ref_lbl_y[0] + L.ref_row_h);
            const int line_x0 = L.ref_x[0];
            const int line_x1 = L.ref_x[1] + L.ref_cell_w;
            for (int r = 1; r < ref_rows_cur; ++r)
            {
                const int div_y = L.ref_lbl_y[r - 1] + L.ref_row_h + gap_y / 2;
                g.DrawLine(&sep, line_x0, div_y, line_x1, div_y);
            }
        }
        for (int i = 0; i < kRefFieldsCount; ++i)
        {
            if (kRefFields[i].dev != g_cur_dev)
                continue;
            int idx = 0;
            for (int j = 0; j < i; ++j)
                if (kRefFields[j].dev == g_cur_dev)
                    ++idx;
            const int col = idx % 2, row = idx / 2;
            const int lbl_w = L.ref_cell_w - L.ref_field_w - S(8);
            // 单位已写在上方副标题里，行标签不再重复“（秒）”，版面更干净。
            DrawTextIn(dc, g_font_base, kInk2, L.ref_x[col], L.ref_lbl_y[row],
                       lbl_w, L.ref_row_h, kRefFields[i].label,
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            DrawFieldBox(dc, L.ref_field_x[col], L.ref_field_y[row], L.ref_field_w, L.field_h,
                         fieldFocused(IDC_REF0 + i));
        }

        const int info_x = L.content_x + L.ref_callout_pad;
        const int info_top = ref_callout_y_cur + L.ref_callout_pad;
        const int info_text_x = L.content_x + L.ref_callout_text_x;
        const int icon_y = info_top + (L.ref_callout_title_h - L.ref_callout_icon) / 2;
        if (GdiplusToken())
        {
            Gdiplus::Graphics g(dc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            Gdiplus::SolidBrush ib(g_dark_ui ? Gdiplus::Color(66, 96, 165, 250) : Gp(RGB(219, 234, 254)));
            g.FillEllipse(&ib, (float)info_x, (float)icon_y, (float)L.ref_callout_icon,
                          (float)L.ref_callout_icon);
        }
        DrawTextIn(dc, g_font_section, kAccentDark, info_x, icon_y, L.ref_callout_icon,
                   L.ref_callout_icon, L"i", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        DrawTextIn(dc, g_font_section, kAccentDark, info_text_x, info_top,
                   L.ref_callout_text_w, L.ref_callout_title_h, kRefCalloutTitle,
                   DT_LEFT | DT_TOP | DT_SINGLELINE);
        DrawTextIn(dc, g_font_small, kInk2, info_text_x, info_top + L.ref_callout_title_h + S(2),
                   L.ref_callout_text_w, L.ref_callout_body_h + S(2), kRefCalloutBody,
                   DT_LEFT | DT_TOP | DT_WORDBREAK);
    }
    else
    {
        DrawTextIn(dc, g_font_section, kInk2, L.content_x, L.board_title_y, L.content_w, S(24),
                   L"板载配置", DT_LEFT | DT_TOP | DT_SINGLELINE);
        const int cur = BoardUiSelected();
        std::wstring sub;
        if (!BoardAvailable())
            sub = L"未检测到 K5 Ultra，无法切换板载配置。";
        else if (cur >= 0)
            sub = L"当前生效：" + Plugin::Instance().K5BoardLabel(cur);
        else
            sub = L"未读取到 K5 Ultra，请确认它已连接并处于唤醒状态。";
        DrawTextIn(dc, g_font_small, kMuted, L.content_x, L.board_sub_y, L.content_w, S(20),
                   sub.c_str(), DT_LEFT | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    // 底部全局布局
    for (int i = 0; i < kLayoutFieldsCount; ++i)
    {
        DrawTextIn(dc, g_font_base, kInk2, L.g_lbl_x[i], L.bottom_y, L.g_lbl_w, L.bottom_h,
                   kLayoutFields[i].label, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        DrawFieldBox(dc, L.g_ed_x[i], L.g_field_y, L.g_ed_w, L.g_field_h,
                     fieldFocused(IDC_LAY0 + i));
    }

    DrawApplyToast(dc);
}

// ---- 颜色、配置读写 ----

void SetIntText(HWND edit, int v)
{
    wchar_t buf[32];
    swprintf(buf, 32, L"%d", v);
    SetWindowTextW(edit, buf);
}

int SecFromMs(int ms)
{
    int s = (ms + 500) / 1000;
    return s < 1 ? 1 : s;
}

// Ownerdraw 按钮不会自动保存 BS_AUTOCHECKBOX 的勾选状态，用窗口属性自己记。
constexpr const wchar_t* kToggleProp = L"PeripheralBattery.Toggle";

bool ToggleState(HWND button)
{
    return button && GetPropW(button, kToggleProp) != nullptr;
}

void SetToggleState(HWND button, bool on)
{
    if (!button)
        return;
    if (on)
        SetPropW(button, kToggleProp, (HANDLE)1);
    else
        RemovePropW(button, kToggleProp);
    InvalidateRect(button, nullptr, FALSE);
}

bool GetToggle(HWND dlg, UINT id)
{
    return ToggleState(GetDlgItem(dlg, id));
}

void FillAdvancedFields(HWND hDlg, const RefreshConfig& r, const LayoutConfig& lay,
                        const DeviceStyle* styles, const TextConfig& t)
{
    for (int i = 0; i < kRefFieldsCount; ++i)
        SetIntText(GetDlgItem(hDlg, IDC_REF0 + i), SecFromMs(r.*kRefFields[i].member));

    for (int i = 0; i < kLayoutFieldsCount; ++i)
        SetIntText(GetDlgItem(hDlg, IDC_LAY0 + i), lay.*kLayoutFields[i].member);
    SetToggleState(GetDlgItem(hDlg, IDC_SHOW_SEP), lay.show_sep);
    SetToggleState(GetDlgItem(hDlg, IDC_DBLCLICK_OPEN), lay.dblclick_open);
    g_theme_mode = (std::min)((std::max)(lay.theme_mode, 0), 2);
    if (g_theme_seg)
        InvalidateRect(g_theme_seg, nullptr, FALSE);
    g_board_dblclick_cycle = lay.k5_dblclick_cycle;
    if (HWND bl = GetDlgItem(hDlg, IDC_BOARDLIST))
        InvalidateRect(bl, nullptr, FALSE);

    for (int dev = 0; dev < kDeviceCount; ++dev)
    {
        const DeviceStyle& s = styles[dev];
        for (int i = 0; i < kNumFieldsCount; ++i)
            SetIntText(GetDlgItem(hDlg, IDC_NUM0 + dev * kNumFieldsCount + i),
                       s.*kNumFields[i].member);
        SetToggleState(GetDlgItem(hDlg, IDC_SHOWPCT0 + dev), s.show_pct_sign);
        for (int i = 0; i < kColorCount; ++i)
        {
            const int idx = dev * kColorCount + i;
            g_chip_color[idx] = s.*kColorMembers[i];
            InvalidateRect(GetDlgItem(hDlg, IDC_COLOR0 + idx), nullptr, FALSE);
        }
        SetWindowTextW(GetDlgItem(hDlg, IDC_NOREAD0 + dev), s.no_read.c_str());
    }

    for (int i = 0; i < kDeviceCount; ++i)
        g_dlg_names[i] = t.name[i];
}

void FillAdvancedFields(HWND hDlg)
{
    DeviceStyle styles[kDeviceCount];
    for (int i = 0; i < kDeviceCount; ++i)
        styles[i] = PluginConfig::Instance().Style(i);
    FillAdvancedFields(hDlg, PluginConfig::Instance().Refresh(), PluginConfig::Instance().Layout(),
                       styles, PluginConfig::Instance().Text());
}

void AddRectTip(HWND hDlg, UINT_PTR id, const RECT& rc, const wchar_t* text)
{
    if (!g_hTip || !text)
        return;
    TOOLINFOW ti{};
    ti.cbSize = TTTOOLINFOW_V1_SIZE;
    ti.uFlags = TTF_SUBCLASS;
    ti.hwnd = hDlg;
    ti.uId = id;
    ti.rect = rc;
    ti.lpszText = const_cast<LPWSTR>(text);
    SendMessageW(g_hTip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
}

void DelRectTip(HWND hDlg, UINT_PTR id)
{
    if (!g_hTip)
        return;
    TOOLINFOW ti{};
    ti.cbSize = TTTOOLINFOW_V1_SIZE;
    ti.hwnd = hDlg;
    ti.uId = id;
    SendMessageW(g_hTip, TTM_DELTOOLW, 0, (LPARAM)&ti);
}

// 自绘标签没有 HWND；按当前设备和页签重建矩形 tooltip（数值标签 / 刷新参数标签 / 布局标签）。
void RefreshLabelTips(HWND hDlg)
{
    if (!g_hTip)
        return;
    for (int i = 0; i < kNumFieldsCount; ++i)
        DelRectTip(hDlg, kTipNumBase + i);
    for (int i = 0; i < kRefFieldsCount; ++i)
        DelRectTip(hDlg, kTipRefBase + i);
    for (int i = 0; i < kLayoutFieldsCount; ++i)
        DelRectTip(hDlg, kTipLayoutBase + i);

    const DlgLayout& L = g_lay;
    if (g_cur_tab == 0)
    {
        for (int i = 0; i < kNumFieldsCount; ++i)
        {
            const int col = i % 2, row = i / 2;
            RECT rc{ L.num_col_x[col], L.num_lbl_y[row],
                     L.num_col_x[col] + L.num_cell_w, L.num_lbl_y[row] + L.num_row_h };
            AddRectTip(hDlg, kTipNumBase + i, rc, kNumFields[i].tip);
        }
    }
    else if (g_cur_tab == 1)
    {
        for (int i = 0; i < kRefFieldsCount; ++i)
        {
            if (kRefFields[i].dev != g_cur_dev)
                continue;
            int idx = 0;
            for (int j = 0; j < i; ++j)
                if (kRefFields[j].dev == g_cur_dev)
                    ++idx;
            const int col = idx % 2, row = idx / 2;
            RECT rc{ L.ref_x[col], L.ref_lbl_y[row],
                     L.ref_x[col] + L.ref_cell_w, L.ref_lbl_y[row] + L.ref_row_h };
            AddRectTip(hDlg, kTipRefBase + i, rc, kRefFields[i].tip);
        }
    }
    for (int i = 0; i < kLayoutFieldsCount; ++i)
    {
        RECT rc{ L.g_lbl_x[i], L.bottom_y, L.g_lbl_x[i] + L.g_lbl_w, L.bottom_y + L.bottom_h };
        AddRectTip(hDlg, kTipLayoutBase + i, rc, kLayoutFields[i].tip);
    }
}

// 板载页的“快照”：当前索引 + 三套名称。定时器只在它变化时才重画，
// 不再每 500ms 无条件刷新（那会让三行开关一闪一闪）。
std::wstring BoardUiKey()
{
    std::wstring key = Plugin::Instance().K5BoardOnline() ? L"1" : L"0";
    key.push_back(L'\x1f');
    key += std::to_wstring(Plugin::Instance().K5BoardIndex());
    for (int i = 0; i < kBoardCount; ++i)
    {
        key.push_back(L'\x1f');
        key += Plugin::Instance().K5BoardLabel(i);
    }
    return key;
}

// 外部状态（切换设备 / 重置页签）同步到分段导航：静止时直接吸附，动画中只做边界约束。
void SyncTabStripState(HWND hDlg)
{
    const int n = (g_cur_dev == 4) ? 3 : 2;
    const int cur = (std::min)((std::max)(g_cur_tab, 0), n - 1);
    if (g_tab_hover >= n)
        g_tab_hover = -1;
    if (!g_tab_lens_active && !g_tab_anim_active && !g_tab_dragging)
    {
        g_tab_pill_pos = (float)cur;
        g_tab_lens_swell = 0.0f;
    }
    (void)hDlg;
}

// 按当前设备 + 当前页签显示/隐藏子控件；所有标签由父窗口按 g_cur_dev / g_cur_tab 绘制。
void SyncDetailVisible(HWND hDlg)
{
    if (g_cur_tab == 2 && g_cur_dev != 4)
        g_cur_tab = 0;
    SyncTabStripState(hDlg);
    const bool appearance = (g_cur_tab == 0);
    const bool refresh = (g_cur_tab == 1);
    const bool board = (g_cur_tab == 2);
    if (!board)
        g_board_ui_pending = -1;
    auto show = [&](UINT id, bool on)
    {
        HWND w = GetDlgItem(hDlg, id);
        if (!w)
            return;
        // 不能用 IsWindowVisible：对话框首次显示前父窗口还不可见，所有子控件的
        // IsWindowVisible 都会是 false，从而跳过真正的隐藏。只看控件自己的样式位。
        if (((GetWindowLongPtrW(w, GWL_STYLE) & WS_VISIBLE) != 0) == on)
            return;
        ShowWindow(w, on ? SW_SHOWNA : SW_HIDE);
    };
    for (int dev = 0; dev < kDeviceCount; ++dev)
    {
        const bool cur = (dev == g_cur_dev);
        for (int i = 0; i < kNumFieldsCount; ++i)
            show(IDC_NUM0 + dev * kNumFieldsCount + i, appearance && cur);
        show(IDC_NOREAD0 + dev, appearance && cur);
        show(IDC_SHOWPCT0 + dev, appearance && cur);
        for (int i = 0; i < kColorCount; ++i)
            show(IDC_COLOR0 + dev * kColorCount + i, appearance && cur);
    }
    for (int i = 0; i < kRefFieldsCount; ++i)
        show(IDC_REF0 + i, refresh && kRefFields[i].dev == g_cur_dev);
    show(IDC_BOARDLIST, board);
    if (board)
    {
        g_board_hover_row = -1;
        g_board_focus_row = -1;
        InvalidateRect(GetDlgItem(hDlg, IDC_BOARDLIST), nullptr, FALSE);
        g_board_ui_key = BoardUiKey();
        g_board_ui_key_valid = true;
    }
    show(IDC_DEV_RESET, appearance);
    if (g_tab_strip)
        InvalidateRect(g_tab_strip, nullptr, FALSE);
    InvalidateRect(hDlg, nullptr, FALSE);
    RefreshLabelTips(hDlg);
}

// ---- 分段导航交互：点击 / 拖拽液态透镜 / 键盘箭头 ----
void StartTabAnimation(HWND strip, float toPos, float toSwell, float swellPeak,
                       int ms, bool settle, bool overshoot)
{
    if (!strip)
        return;
    g_tab_anim_active = true;
    g_tab_anim_from_pos = g_tab_pill_pos;
    g_tab_anim_to_pos = toPos;
    g_tab_anim_from_swell = g_tab_lens_swell;
    g_tab_anim_to_swell = toSwell;
    g_tab_anim_peak = swellPeak;
    g_tab_anim_settle = settle;
    g_tab_anim_overshoot = overshoot;
    g_tab_anim_ms = ms;
    g_tab_anim_start = GetTickCount64();
    g_tab_lens_active = true;
    SetTimer(GetParent(strip), kTabAnimTimer, 12, nullptr);
    InvalidateRect(strip, nullptr, FALSE);
}

void ApplyStripTabSelection(HWND strip, int tab)
{
    if (!strip || tab < 0 || tab >= TabVisibleCount())
        return;
    if (g_cur_tab == tab)
        return;
    g_cur_tab = tab;
    HWND hDlg = GetParent(strip);
    // 此时通常已有活动透镜，SyncDetailVisible 不会把透镜位置瞬间重置。
    g_tab_lens_active = true;
    SyncDetailVisible(hDlg);
    if (tab == 2)
        Plugin::Instance().RequestK5BoardNamesRefresh();
    InvalidateRect(hDlg, nullptr, FALSE);
    InvalidateRect(strip, nullptr, FALSE);
}

void TabStripSlideTo(HWND strip, int target)
{
    if (!strip)
        return;
    target = (std::min)((std::max)(target, 0), TabVisibleCount() - 1);
    if (target != g_cur_tab)
        ApplyStripTabSelection(strip, target);
    // 滑行过程让透镜鼓起再落下；位置末端略微过冲回弹。
    StartTabAnimation(strip, (float)target, 0.0f, 1.0f, 320, true, true);
}

void TabStripFinishDrag(HWND strip, int localX, bool canceled)
{
    g_tab_dragging = false;
    int target = canceled ? g_cur_tab : TabNearestSlotLocal(localX);
    if (target < 0)
        target = 0;
    if (target > TabVisibleCount() - 1)
        target = TabVisibleCount() - 1;
    if (target != g_cur_tab)
    {
        g_tab_lens_active = true;
        ApplyStripTabSelection(strip, target);
    }
    else
    {
        g_tab_lens_active = true;
    }
    // 松手后透镜收拢吸附到目标页签。
    StartTabAnimation(strip, (float)target, 0.0f, 0.0f, 240, true, false);
}

LRESULT CALLBACK TabStripWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            RECT cr{};
            GetClientRect(hwnd, &cr);
            const int w = cr.right - cr.left, h = cr.bottom - cr.top;
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
            HGDIOBJ old = SelectObject(mem, bmp);
            PaintTabStrip(mem, hwnd);
            BitBlt(dc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT)
        {
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            const bool hand = g_tab_pressed || TabPointInTrackLocal(pt.x, pt.y);
            SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE:
        {
            const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            g_tab_pointer_x = (float)x;
            if (g_tab_pressed)
            {
                if (!g_tab_moved && std::abs(x - g_tab_down_x) >= S(4))
                {
                    g_tab_moved = true;
                    g_tab_dragging = true;
                    g_tab_lens_active = true;
                    g_tab_anim_active = false;
                    KillTimer(GetParent(hwnd), kTabAnimTimer);
                    g_tab_pill_pos = TabDragPosLocal(x);
                    g_tab_lens_swell = 1.0f;
                    g_tab_hover = -1;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                else if (g_tab_dragging)
                {
                    g_tab_pill_pos = TabDragPosLocal(x);
                    g_tab_lens_swell = 1.0f;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            int hv = -1;
            if (TabPointInTrackLocal(x, y))
                hv = TabNearestSlotLocal(x);
            if (hv != g_tab_hover)
            {
                g_tab_hover = hv;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
    case WM_MOUSELEAVE:
        if (!g_tab_pressed && g_tab_hover != -1)
        {
            g_tab_hover = -1;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN:
        {
            const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            if (!TabPointInTrackLocal(x, y))
                return 0;
            SetFocus(hwnd);
            g_tab_keyboard_focus = false;
            SetCapture(hwnd);
            g_tab_pressed = true;
            g_tab_moved = false;
            g_tab_dragging = false;
            g_tab_down_x = x;
            g_tab_down_y = y;
            g_tab_down_slot = TabNearestSlotLocal(x);
            g_tab_pointer_x = (float)x;
            if (g_tab_down_slot == g_cur_tab)
            {
                // 按在当前页签上：透镜原地鼓起，可直接开始拖拽。
                if (g_tab_anim_active)
                    KillTimer(GetParent(hwnd), kTabAnimTimer);
                g_tab_anim_active = false;
                g_tab_lens_active = true;
                g_tab_pill_pos = (float)g_cur_tab;
                g_tab_lens_swell = 0.0f;
                StartTabAnimation(hwnd, (float)g_cur_tab, 1.0f, 0.0f, 130, false, false);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
    case WM_LBUTTONUP:
        {
            if (!g_tab_pressed)
                return 0;
            const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            const bool was_dragging = g_tab_dragging;
            g_tab_pressed = false;
            g_tab_dragging = false;
            if (GetCapture() == hwnd)
                ReleaseCapture();
            if (was_dragging)
            {
                TabStripFinishDrag(hwnd, x, false);
                return 0;
            }
            // 没有拖动：点击切换到指针所在页签；点在当前页签则收回透镜。
            int target = TabNearestSlotLocal(x);
            if (target != g_cur_tab)
            {
                TabStripSlideTo(hwnd, target);
            }
            else
            {
                g_tab_lens_active = true;
                StartTabAnimation(hwnd, (float)g_cur_tab, 0.0f, 0.0f, 150, true, false);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
    case WM_CAPTURECHANGED:
        if ((HWND)lp != hwnd && (g_tab_pressed || g_tab_dragging))
        {
            const bool was_dragging = g_tab_dragging;
            g_tab_pressed = false;
            g_tab_dragging = false;
            if (was_dragging)
                TabStripFinishDrag(hwnd, (int)g_tab_pointer_x, true);
            else if (g_tab_lens_active)
                StartTabAnimation(hwnd, (float)(std::min)((std::max)(g_cur_tab, 0),
                                                          TabVisibleCount() - 1),
                                  0.0f, 0.0f, 150, true, false);
            else
                InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_KEYDOWN:
        {
            const int n = TabVisibleCount();
            int next = g_cur_tab;
            if (wp == VK_LEFT || wp == VK_UP)
                next = (g_cur_tab - 1 + n) % n;
            else if (wp == VK_RIGHT || wp == VK_DOWN)
                next = (g_cur_tab + 1) % n;
            else if (wp == VK_HOME)
                next = 0;
            else if (wp == VK_END)
                next = n - 1;
            else
                break;
            g_tab_keyboard_focus = true;
            if (next != g_cur_tab)
            {
                g_tab_lens_active = true;
                TabStripSlideTo(hwnd, next);
            }
            return 0;
        }
    case WM_DESTROY:
        if (g_tab_strip == hwnd)
            g_tab_strip = nullptr;
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void WarnField(HWND hDlg, HWND edit, const std::wstring& msg)
{
    MessageBoxW(hDlg, msg.c_str(), L"显示设置", MB_OK | MB_ICONWARNING);
    SetFocus(edit);
    SendMessageW(edit, EM_SETSEL, 0, -1);
}

bool ReadIntField(HWND hDlg, HWND edit, const wchar_t* label, int lo, int hi,
                  const std::wstring& unit, int& out)
{
    wchar_t buf[32]{};
    GetWindowTextW(edit, buf, 32);
    wchar_t* end = nullptr;
    long v = wcstol(buf, &end, 10);
    while (*end == L' ' || *end == L'\t')
        ++end;
    if (end == buf || *end != L'\0' || v < lo || v > hi)
    {
        WarnField(hDlg, edit, std::wstring(L"“") + label + L"”" + unit + L"需要是 " +
                                   std::to_wstring(lo) + L" ~ " + std::to_wstring(hi) +
                                   L" 的整数。");
        return false;
    }
    out = static_cast<int>(v);
    return true;
}

bool ReadTextField(HWND hDlg, HWND edit, const wchar_t* label, size_t maxlen, std::wstring& out)
{
    wchar_t buf[128]{};
    GetWindowTextW(edit, buf, 128);
    std::wstring v(buf);
    size_t b = 0;
    size_t e = v.size();
    while (b < e && (v[b] == L' ' || v[b] == L'\t'))
        ++b;
    while (e > b && (v[e - 1] == L' ' || v[e - 1] == L'\t'))
        --e;
    v = v.substr(b, e - b);
    if (v.empty())
    {
        WarnField(hDlg, edit, std::wstring(L"“") + label + L"” 不能为空。");
        return false;
    }
    if (v.size() > maxlen)
    {
        WarnField(hDlg, edit, std::wstring(L"“") + label + L"” 最多 " +
                                   std::to_wstring(maxlen) + L" 个字符。");
        return false;
    }
    out = v;
    return true;
}

bool ReadColorField(HWND, int dev, int slot, COLORREF& out)
{
    out = g_chip_color[dev * kColorCount + slot];
    return true;
}

bool ReadAdvancedFields(HWND hDlg)
{
    RefreshConfig r;
    int sec[kRefFieldsCount]{};
    for (int i = 0; i < kRefFieldsCount; ++i)
    {
        const std::wstring label =
            PluginConfig::Instance().Name(kRefFields[i].dev) + L" " + kRefFields[i].label;
        if (!ReadIntField(hDlg, GetDlgItem(hDlg, IDC_REF0 + i), label.c_str(),
                          kRefFields[i].lo, kRefFields[i].hi, L"（秒）", sec[i]))
            return false;
    }
    for (int i = 0; i < kRefFieldsCount; ++i)
        r.*kRefFields[i].member = sec[i] * 1000;

    LayoutConfig lay = PluginConfig::Instance().Layout();
    for (int i = 0; i < kLayoutFieldsCount; ++i)
        if (!ReadIntField(hDlg, GetDlgItem(hDlg, IDC_LAY0 + i), kLayoutFields[i].label,
                          kLayoutFields[i].lo, kLayoutFields[i].hi, L" ", lay.*kLayoutFields[i].member))
            return false;
    lay.show_sep = GetToggle(hDlg, IDC_SHOW_SEP);
    lay.dblclick_open = GetToggle(hDlg, IDC_DBLCLICK_OPEN);
    lay.theme_mode = (std::min)((std::max)(g_theme_mode, 0), 2);
    lay.k5_dblclick_cycle = g_board_dblclick_cycle;

    DeviceStyle styles[kDeviceCount];
    for (int dev = 0; dev < kDeviceCount; ++dev)
        styles[dev] = PluginConfig::Instance().Style(dev);
    for (int dev = 0; dev < kDeviceCount; ++dev)
    {
        const std::wstring dev_name =
            g_dlg_names[dev].empty() ? PluginConfig::Instance().Name(dev) : g_dlg_names[dev];
        const std::wstring prefix = dev_name + L" ";
        DeviceStyle& s = styles[dev];
        const int prev_high = s.level_high;
        const int prev_low = s.level_low;
        s.show_pct_sign = GetToggle(hDlg, IDC_SHOWPCT0 + dev);

        for (int i = 0; i < kNumFieldsCount; ++i)
        {
            const std::wstring label = prefix + kNumFields[i].label;
            int v = 0;
            if (!ReadIntField(hDlg, GetDlgItem(hDlg, IDC_NUM0 + dev * kNumFieldsCount + i),
                              label.c_str(), kNumFields[i].lo, kNumFields[i].hi, L" ", v))
                return false;
            s.*kNumFields[i].member = v;
        }
        if (s.level_low >= s.level_high)
        {
            // 从用户刚改的那个字段出发给出规则，别把错误永远算到“中电量”头上。
            // 高电量改小时应提示“高电量必须大于中电量”；中电量改大时反过来。
            HWND high_edit = GetDlgItem(hDlg, IDC_NUM0 + dev * kNumFieldsCount);
            HWND low_edit = GetDlgItem(hDlg, IDC_NUM0 + dev * kNumFieldsCount + 1);
            const bool high_changed = s.level_high != prev_high;
            const bool low_changed = s.level_low != prev_low;
            if (low_changed && !high_changed)
            {
                WarnField(hDlg, low_edit,
                          std::wstring(L"“") + dev_name +
                              L"”的「中电量分界 %」必须小于「高电量分界 %」。");
            }
            else
            {
                WarnField(hDlg, high_edit,
                          std::wstring(L"“") + dev_name +
                              L"”的「高电量分界 %」必须大于「中电量分界 %」。");
            }
            return false;
        }
        for (int i = 0; i < kColorCount; ++i)
            if (!ReadColorField(hDlg, dev, i, s.*kColorMembers[i]))
                return false;
        if (!ReadTextField(hDlg, GetDlgItem(hDlg, IDC_NOREAD0 + dev), kNoReadLabel, kNoReadMax, s.no_read))
            return false;
    }

    TextConfig t;
    for (int i = 0; i < kDeviceCount; ++i)
    {
        if (g_dlg_names[i].empty())
        {
            MessageBoxW(hDlg, (L"“" + PluginConfig::Instance().Name(i) + L"” 的名称不能为空。").c_str(),
                        L"显示设置", MB_OK | MB_ICONWARNING);
            return false;
        }
        t.name[i] = g_dlg_names[i];
    }

    PluginConfig::Instance().SetAll(r, lay, styles, t);
    return true;
}

// ---- 列表与改名 ----

int CurrentDeviceRow(HWND hDlg)
{
    Plugin* self = (Plugin*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
    if (!self)
        return 0;
    for (int row = 0; row < kDeviceCount; ++row)
        if (self->DlgOrderAt(row) == g_cur_dev)
            return row;
    return 0;
}

void UpdateDeviceListButtons(HWND hDlg)
{
    const int row = CurrentDeviceRow(hDlg);
    EnableWindow(GetDlgItem(hDlg, IDC_UP), row > 0);
    EnableWindow(GetDlgItem(hDlg, IDC_DOWN), row < kDeviceCount - 1);
    Plugin* self = (Plugin*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
    bool order_default = (self != nullptr);
    if (self)
    {
        for (int i = 0; i < kDeviceCount; ++i)
            if (self->DlgOrderAt(i) != kDefaultOrder[i])
            {
                order_default = false;
                break;
            }
    }
    EnableWindow(GetDlgItem(hDlg, IDC_RESET_ORDER), !order_default);
}

// 自绘设备栏不再依赖原生 LISTBOX：重绘由自己的窗口过程整块双缓冲完成，
// 这里只负责让按钮可用性和整块区域跟上状态。
void RefreshDeviceList(HWND hDlg)
{
    UpdateDeviceListButtons(hDlg);
    InvalidateRect(GetDlgItem(hDlg, IDC_DEVLIST), nullptr, FALSE);
    InvalidateRect(hDlg, nullptr, FALSE);
}

void SelectDevice(HWND hDlg, int dev)
{
    if (dev < 0 || dev >= kDeviceCount || dev == g_cur_dev)
        return;
    g_cur_dev = dev;
    SyncDetailVisible(hDlg);
    RefreshDeviceList(hDlg);
}

void ReleaseRenameBackdrop()
{
    if (g_rename_bg_dc)
    {
        if (g_rename_bg_old)
            SelectObject(g_rename_bg_dc, g_rename_bg_old);
        g_rename_bg_old = nullptr;
        DeleteDC(g_rename_bg_dc);
        g_rename_bg_dc = nullptr;
    }
    if (g_rename_bg_bmp)
    {
        DeleteObject(g_rename_bg_bmp);
        g_rename_bg_bmp = nullptr;
    }
}

// 点击改名 EDIT 的 x 坐标对应到最近的字符边界，用于在全选状态下点击后正确放置光标。
int RenameEditHitIndex(HWND hwnd, int click_x)
{
    wchar_t buf[256]{};
    const int len = GetWindowTextW(hwnd, buf, (int)(sizeof(buf) / sizeof(buf[0])));
    if (len <= 0)
        return 0;
    HDC dc = GetDC(hwnd);
    HFONT font = (HFONT)SendMessageW(hwnd, WM_GETFONT, 0, 0);
    HGDIOBJ old_font = font ? SelectObject(dc, font) : nullptr;
    POINT org{ 0, 0 };
    if (SendMessageW(hwnd, EM_POSFROMCHAR, (WPARAM)0, (LPARAM)&org) == -1)
    {
        org.x = 0;
        org.y = 0;
    }
    int best = 0;
    int best_dist = INT_MAX;
    SIZE sz{};
    for (int i = 0; i <= len; ++i)
    {
        int px = org.x;
        if (i > 0)
        {
            GetTextExtentPoint32W(dc, buf, i, &sz);
            px += sz.cx;
        }
        const int d = std::abs(px - click_x);
        if (d < best_dist)
        {
            best_dist = d;
            best = i;
        }
    }
    if (old_font)
        SelectObject(dc, old_font);
    ReleaseDC(hwnd, dc);
    return best;
}

// 改名 EDIT 的自绘：标准 EDIT 会用系统白底把整个矩形盖住；这里不改输入逻辑，
// 只接管绘制——先铺上与父窗口完全一致的玻璃卡片底图，再自己画文字、选区高亮，
// 光标与键盘/IME/拖选仍由原生 EDIT 处理。
LRESULT CALLBACK RenameEditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_ERASEBKGND:
        return 1;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        {
            DWORD before0 = 0, before1 = 0;
            SendMessageW(hwnd, EM_GETSEL, (WPARAM)&before0, (LPARAM)&before1);
            LRESULT r = g_origRenameEditProc
                            ? CallWindowProcW(g_origRenameEditProc, hwnd, msg, wp, lp)
                            : DefWindowProcW(hwnd, msg, wp, lp);
            DWORD after0 = 0, after1 = 0;
            SendMessageW(hwnd, EM_GETSEL, (WPARAM)&after0, (LPARAM)&after1);
            const int len = GetWindowTextLengthW(hwnd);
            // 默认是全选；点一下应落光标。如果原生 EDIT 没有改变选区（自绘窗口下会这样），
            // 就按点击位置手动收起选区并放置光标。
            if (msg == WM_LBUTTONDOWN && len > 0 &&
                before0 == 0 && before1 == (DWORD)len &&
                after0 == before0 && after1 == before1)
            {
                const int idx = RenameEditHitIndex(hwnd, GET_X_LPARAM(lp));
                SendMessageW(hwnd, EM_SETSEL, (WPARAM)idx, (LPARAM)idx);
            }
            SetFocus(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return r;
        }
    case WM_LBUTTONUP:
    case WM_MOUSEMOVE:
    case WM_KEYDOWN:
    case WM_KEYUP:
    case WM_CHAR:
    case WM_SETTEXT:
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_CUT:
    case WM_COPY:
    case WM_PASTE:
    case WM_CLEAR:
    case WM_UNDO:
    case EM_SETSEL:
        {
            const LRESULT r = g_origRenameEditProc
                                  ? CallWindowProcW(g_origRenameEditProc, hwnd, msg, wp, lp)
                                  : DefWindowProcW(hwnd, msg, wp, lp);
            InvalidateRect(hwnd, nullptr, FALSE);
            return r;
        }
    case WM_PAINT:
        {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            const bool has_caret = (GetFocus() == hwnd);
            if (has_caret)
                HideCaret(hwnd);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int w = rc.right - rc.left;
            const int h = rc.bottom - rc.top;
            if (w > 0 && h > 0)
            {
                HDC mem = CreateCompatibleDC(dc);
                HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
                HGDIOBJ old_bmp = SelectObject(mem, bmp);
                if (g_rename_bg_dc && g_rename_bg_bmp)
                {
                    BitBlt(mem, 0, 0, w, h, g_rename_bg_dc, 0, 0, SRCCOPY);
                }
                else
                {
                    RECT all{ 0, 0, w, h };
                    FillRect(mem, &all, (HBRUSH)GetStockObject(BLACK_BRUSH));
                }

                HFONT font = (HFONT)SendMessageW(hwnd, WM_GETFONT, 0, 0);
                HGDIOBJ old_font = font ? SelectObject(mem, font) : nullptr;
                SetBkMode(mem, TRANSPARENT);

                wchar_t buf[256]{};
                const int len = GetWindowTextW(hwnd, buf, (int)(sizeof(buf) / sizeof(buf[0])));
                DWORD sel0 = 0, sel1 = 0;
                SendMessageW(hwnd, EM_GETSEL, (WPARAM)&sel0, (LPARAM)&sel1);
                if (sel0 > (DWORD)len)
                    sel0 = (DWORD)len;
                if (sel1 > (DWORD)len)
                    sel1 = (DWORD)len;
                if (sel1 < sel0)
                    sel1 = sel0;

                // EM_POSFROMCHAR 返回原生 EDIT 为第 0 个字排出的位置（含横向滚动偏移），
                // 自绘文字和系统光标保持同一基线。
                POINT org{ 0, 0 };
                if (len > 0)
                {
                    if (SendMessageW(hwnd, EM_POSFROMCHAR, (WPARAM)0, (LPARAM)&org) == -1)
                    {
                        org.x = 0;
                        org.y = 0;
                    }
                }

                SetTextColor(mem, kInk);
                if (len > 0)
                    TextOutW(mem, org.x, org.y, buf, len);

                if (sel1 > sel0)
                {
                    SIZE sz0{}, sz1{};
                    TEXTMETRICW tm{};
                    GetTextMetricsW(mem, &tm);
                    GetTextExtentPoint32W(mem, buf, (int)sel0, &sz0);
                    GetTextExtentPoint32W(mem, buf, (int)sel1, &sz1);
                    RECT sr{ org.x + sz0.cx, org.y, org.x + sz1.cx, org.y + tm.tmHeight };
                    if (sr.right > sr.left)
                    {
                        HBRUSH sb = CreateSolidBrush(g_dark_ui ? RGB(58, 122, 246) : RGB(52, 120, 246));
                        FillRect(mem, &sr, sb);
                        DeleteObject(sb);
                        const int saved = SaveDC(mem);
                        IntersectClipRect(mem, sr.left, sr.top, sr.right, sr.bottom);
                        SetTextColor(mem, RGB(255, 255, 255));
                        TextOutW(mem, org.x, org.y, buf, len);
                        RestoreDC(mem, saved);
                    }
                }

                if (old_font)
                    SelectObject(mem, old_font);
                BitBlt(dc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
                SelectObject(mem, old_bmp);
                DeleteObject(bmp);
                DeleteDC(mem);
            }
            EndPaint(hwnd, &ps);
            if (has_caret)
                ShowCaret(hwnd);
            return 0;
        }
    }
    return g_origRenameEditProc ? CallWindowProcW(g_origRenameEditProc, hwnd, msg, wp, lp)
                                : DefWindowProcW(hwnd, msg, wp, lp);
}

void InvalidateFieldFocusArea(HWND hDlg, HWND edit)
{
    if (!hDlg || !edit || !IsWindow(edit))
        return;
    RECT rc{};
    if (!GetWindowRect(edit, &rc))
        return;
    MapWindowPoints(nullptr, hDlg, reinterpret_cast<POINT*>(&rc), 2);
    // EDIT 比胶囊外框内缩 5px，再向外扩 7px，覆盖聚焦蓝边/柔光，不牵动整窗重绘。
    InflateRect(&rc, S(7), S(7));
    InvalidateRect(hDlg, &rc, FALSE);
}

// 改名进入/退出时同时涉及隐藏按钮、显示/销毁 EDIT、切换父窗口标题绘制和焦点变化；
// 这些操作若分散刷新，会先露出旧按钮或空白 EDIT 再补画，看起来就是“闪一下”。
// 用 LockWindowUpdate 把整段切换期间的绘制收进离屏缓冲，结束前强制同步重绘所有子窗口，
// 解锁时一次性贴到屏幕，状态切换就是单帧原子更新。
struct DialogRedrawLock
{
    HWND hwnd = nullptr;
    explicit DialogRedrawLock(HWND h) : hwnd(h)
    {
        if (hwnd)
            LockWindowUpdate(hwnd);
    }
    ~DialogRedrawLock()
    {
        if (!hwnd)
            return;
        RedrawWindow(hwnd, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
        LockWindowUpdate(nullptr);
    }
};

void SetRenameChrome(HWND hDlg, bool on)
{
    ShowWindow(GetDlgItem(hDlg, IDC_RENAME), on ? SW_HIDE : SW_SHOWNA);
    ShowWindow(GetDlgItem(hDlg, IDC_RENAME_OK), on ? SW_SHOWNA : SW_HIDE);
    ShowWindow(GetDlgItem(hDlg, IDC_RENAME_CANCEL), on ? SW_SHOWNA : SW_HIDE);
    InvalidateRect(GetDlgItem(hDlg, IDC_RENAME), nullptr, FALSE);
    InvalidateRect(GetDlgItem(hDlg, IDC_RENAME_OK), nullptr, FALSE);
    InvalidateRect(GetDlgItem(hDlg, IDC_RENAME_CANCEL), nullptr, FALSE);
    InvalidateRect(hDlg, nullptr, FALSE);
}

void EndRename(HWND hDlg, bool keep)
{
    if (!g_name_edit)
        return;
    DialogRedrawLock redraw_lock(hDlg);
    HWND e = g_name_edit;
    const int dev = g_rename_dev;
    g_name_edit = nullptr;
    g_rename_dev = -1;
    if (keep && dev >= 0)
    {
        wchar_t buf[128]{};
        GetWindowTextW(e, buf, 128);
        std::wstring v(buf);
        size_t b = 0, n = v.size();
        while (b < n && (v[b] == L' ' || v[b] == L'\t'))
            ++b;
        while (n > b && (v[n - 1] == L' ' || v[n - 1] == L'\t'))
            --n;
        v = v.substr(b, n - b);
        if (v.size() > kDevNameMax)
            v.resize(kDevNameMax);
        if (!v.empty())
            g_dlg_names[dev] = v;
    }
    DestroyWindow(e);
    g_origRenameEditProc = nullptr;
    ReleaseRenameBackdrop();
    SetRenameChrome(hDlg, false);

    HWND hList = GetDlgItem(hDlg, IDC_DEVLIST);
    RefreshDeviceList(hDlg);
    if (hList)
    {
        SetFocus(hList);
    }
    if (HWND bl = GetDlgItem(hDlg, IDC_BOARDLIST))
        InvalidateRect(bl, nullptr, FALSE); // 名称联动：板载页的开关文案跟着改
    InvalidateRect(hDlg, nullptr, FALSE);
}

void BeginRename(HWND hDlg)
{
    if (g_name_edit)
        return;
    if (g_cur_dev < 0 || g_cur_dev >= kDeviceCount)
        return;

    DialogRedrawLock redraw_lock(hDlg);
    g_rename_dev = g_cur_dev;
    g_name_edit = CreateWindowExW(0, L"EDIT", g_dlg_names[g_cur_dev].c_str(),
                                  WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
                                  g_lay.name_edit_x, g_lay.name_edit_y,
                                  g_lay.name_edit_w, g_lay.name_edit_h, hDlg,
                                  (HMENU)(UINT_PTR)IDC_DEVNAME, GetModuleHandleW(nullptr), nullptr);
    if (!g_name_edit)
    {
        g_rename_dev = -1;
        return;
    }

    SendMessageW(g_name_edit, WM_SETFONT, (WPARAM)g_font_name, TRUE);
    SendMessageW(g_name_edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                 MAKELPARAM(0, 0));
    SendMessageW(g_name_edit, EM_SETLIMITTEXT, (WPARAM)kDevNameMax, 0);

    // 先按“正在改名”的状态把父窗口完整画到离屏位图，截取标题区域作为 EDIT 的透明底图。
    // 这样 EDIT 里不再出现系统白底，露出的就是和周围连续的玻璃卡片。
    ReleaseRenameBackdrop();
    {
        RECT drc{};
        GetClientRect(hDlg, &drc);
        const int dw = drc.right - drc.left;
        const int dh = drc.bottom - drc.top;
        const int ew = g_lay.name_edit_w;
        const int eh = g_lay.name_edit_h;
        if (dw > 0 && dh > 0 && ew > 0 && eh > 0)
        {
            HDC screen = GetDC(hDlg);
            HDC full = CreateCompatibleDC(screen);
            HBITMAP full_bmp = CreateCompatibleBitmap(screen, dw, dh);
            HGDIOBJ full_old = SelectObject(full, full_bmp);
            PaintAll(hDlg, full, dw, dh);

            HDC bg = CreateCompatibleDC(screen);
            HBITMAP bg_bmp = CreateCompatibleBitmap(screen, ew, eh);
            HGDIOBJ bg_old = SelectObject(bg, bg_bmp);
            BitBlt(bg, 0, 0, ew, eh, full, g_lay.name_edit_x, g_lay.name_edit_y, SRCCOPY);

            SelectObject(full, full_old);
            DeleteObject(full_bmp);
            DeleteDC(full);
            ReleaseDC(hDlg, screen);
            g_rename_bg_dc = bg;
            g_rename_bg_bmp = bg_bmp;
            g_rename_bg_old = bg_old;
        }
    }

    g_origRenameEditProc = (WNDPROC)SetWindowLongPtrW(g_name_edit, GWLP_WNDPROC,
                                                      (LONG_PTR)RenameEditProc);
    SendMessageW(g_name_edit, EM_SETSEL, 0, -1);
    ShowWindow(g_name_edit, SW_SHOW);

    SetRenameChrome(hDlg, true);
    SetFocus(g_name_edit);
    InvalidateRect(g_name_edit, nullptr, FALSE);
}

// ---- 按钮悬停子类化 / 颜色选择 ----

void PickChipColor(HWND hDlg, int idx)
{
    if (idx < 0 || idx >= kChipCount)
        return;
    CHOOSECOLORW cc{};
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = hDlg;
    cc.lpCustColors = g_cust_colors;
    cc.rgbResult = g_chip_color[idx];
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (ChooseColorW(&cc))
    {
        g_chip_color[idx] = cc.rgbResult;
        InvalidateRect(GetDlgItem(hDlg, IDC_COLOR0 + idx), nullptr, TRUE);
    }
}

bool IsToggleId(UINT id);

// 自绘开关按钮右侧的开关热区（与 WM_DRAWITEM 中的 sx/sh 保持一致）。
bool ToggleSwitchHit(HWND hwnd, LPARAM lp, int* out_x)
{
    RECT cr{};
    GetClientRect(hwnd, &cr);
    const int sw = S(36), sh = S(20);
    const int sx = cr.right - sw;
    const int sy = cr.top + ((cr.bottom - cr.top) - sh) / 2;
    RECT sr{ sx, sy, sx + sw, sy + sh };
    POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
    if (out_x)
        *out_x = pt.x;
    return PtInRect(&sr, pt) != 0;
}

void ToggleOwnerButton(HWND hwnd);

LRESULT CALLBACK BtnProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_ERASEBKGND:
        // 自绘按钮在 WM_PAINT 里整块重画，先让系统擦成白底会闪一下。
        return 1;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        // 自绘按钮的焦点框不是由系统画的；焦点移走后必须自己重绘，
        // 否则上一只开关的蓝色焦点圈会留在原地，看起来像残留选中态。
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        if (IsToggleId((UINT)GetDlgCtrlID(hwnd)))
        {
            int x = 0;
            if (ToggleSwitchHit(hwnd, lp, &x))
            {
                SetFocus(hwnd);
                SetCapture(hwnd);
                SwitchPressBegin(hwnd, -1, ToggleState(hwnd), x);
                return 0;
            }
        }
        break;
    case WM_MOUSEMOVE:
        if (g_switch_drag_owner == hwnd && g_switch_drag_slot == -1)
        {
            SwitchPressMove(hwnd, -1, GET_X_LPARAM(lp));
            return 0;
        }
        if (g_hover_btn != hwnd)
        {
            g_hover_btn = hwnd;
            InvalidateRect(hwnd, nullptr, FALSE);
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
        }
        break;
    case WM_LBUTTONUP:
        if (g_switch_drag_owner == hwnd && g_switch_drag_slot == -1)
        {
            const bool cur = ToggleState(hwnd);
            bool newOn = cur;
            const bool changed = SwitchPressEnd(hwnd, -1, false, cur, newOn);
            if (GetCapture() == hwnd)
                ReleaseCapture();
            if (changed)
                ToggleOwnerButton(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        break;
    case WM_CAPTURECHANGED:
        if ((HWND)lp != hwnd && g_switch_drag_owner == hwnd && g_switch_drag_slot == -1)
        {
            const bool cur = ToggleState(hwnd);
            bool newOn = cur;
            SwitchPressEnd(hwnd, -1, true, cur, newOn);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        break;
    case WM_MOUSELEAVE:
        if (g_hover_btn == hwnd)
        {
            g_hover_btn = nullptr;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        break;
    }
    return CallWindowProcW(g_origBtnProc, hwnd, msg, wp, lp);
}

void ApplyUiTheme(HWND hDlg, bool refreshFrame = true);

bool IsToggleId(UINT id)
{
    return id == IDC_SHOW_SEP || id == IDC_DBLCLICK_OPEN ||
           (id >= IDC_SHOWPCT0 && id < IDC_SHOWPCT0 + (UINT)kDeviceCount);
}

void ToggleOwnerButton(HWND hwnd)
{
    SetToggleState(hwnd, !ToggleState(hwnd));
}

void ClearApplyFeedback(HWND hDlg)
{
    if (!g_apply_feedback)
        return;
    g_apply_feedback = false;
    KillTimer(hDlg, kApplyFeedbackTimer);
    if (HWND apply = GetDlgItem(hDlg, IDC_APPLY))
        SetWindowTextW(apply, L"应用");
    if (HWND apply = GetDlgItem(hDlg, IDC_APPLY))
        InvalidateRect(apply, nullptr, FALSE);
    InvalidateRect(hDlg, nullptr, FALSE);
}

void ShowApplyFeedback(HWND hDlg)
{
    g_apply_feedback = true;
    if (HWND apply = GetDlgItem(hDlg, IDC_APPLY))
        SetWindowTextW(apply, L"已应用");
    SetTimer(hDlg, kApplyFeedbackTimer, kApplyFeedbackMs, nullptr);
    if (HWND apply = GetDlgItem(hDlg, IDC_APPLY))
        InvalidateRect(apply, nullptr, FALSE);
    InvalidateRect(hDlg, nullptr, FALSE);
}

// ---- 全自绘设备栏（独立窗口类，不再用原生 LISTBOX） ----

void DeviceListRowRect(HWND hwnd, int row, RECT& rc)
{
    RECT cr{};
    GetClientRect(hwnd, &cr);
    rc.left = cr.left + S(2);
    rc.right = cr.right - S(2);
    rc.top = row * g_lay.row_h + S(2);
    rc.bottom = (row + 1) * g_lay.row_h - S(2);
}

void DeviceListSwitchRect(HWND hwnd, int row, RECT& rc)
{
    RECT rr{};
    DeviceListRowRect(hwnd, row, rr);
    const int sw = S(36), sh = S(20);
    rc.right = rr.right - S(10);
    rc.left = rc.right - sw;
    rc.top = rr.top + ((rr.bottom - rr.top) - sh) / 2;
    rc.bottom = rc.top + sh;
}

void InvalidateDeviceRow(HWND hwnd, int row)
{
    if (row < 0 || row >= kDeviceCount)
        return;
    RECT rc{};
    DeviceListRowRect(hwnd, row, rc);
    InflateRect(&rc, S(1), S(1));
    InvalidateRect(hwnd, &rc, FALSE);
}

int DeviceRowAt(HWND hwnd, LPARAM lp, POINT* out_pt = nullptr)
{
    RECT cr{};
    GetClientRect(hwnd, &cr);
    POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
    if (out_pt)
        *out_pt = pt;
    if (pt.x < cr.left || pt.x >= cr.right || pt.y < cr.top || pt.y >= cr.bottom)
        return -1;
    const int row = (pt.y - cr.top) / g_lay.row_h;
    return (row >= 0 && row < kDeviceCount) ? row : -1;
}

void PaintDeviceList(HWND hwnd, HDC dc)
{
    RECT cr{};
    GetClientRect(hwnd, &cr);
    // 列表窗口自身不再铺纯白：直接复用整窗的玻璃底图，和所在卡片连成一体。
    PaintControlBackdrop(dc, cr, hwnd);

    Plugin* self = (Plugin*)GetWindowLongPtrW(GetParent(hwnd), GWLP_USERDATA);
    if (!self)
        return;
    int sel_row = -1;

    for (int row = 0; row < kDeviceCount; ++row)
    {
        const int dev = self->DlgOrderAt(row);
        if (dev < 0 || dev >= kDeviceCount)
            continue;
        RECT rc{};
        DeviceListRowRect(hwnd, row, rc);
        const int row_h = rc.bottom - rc.top;
        const bool sel = (dev == g_cur_dev);
        const bool hov = (row == g_hover_row) && !sel;
        if (sel)
            sel_row = row;

        if (GdiplusToken())
        {
            Gdiplus::Graphics g(dc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            if (hov)
            {
                FillRoundRect(g, (float)rc.left, (float)rc.top,
                              (float)(rc.right - rc.left), (float)row_h,
                              (float)S(11), g_dark_ui ? Gdiplus::Color(26, 255, 255, 255)
                                                      : Gdiplus::Color(88, 255, 255, 255));
            }
        }

        const int tile = S(34);
        DrawDeviceTile(dc, rc.left + S(9), rc.top + (row_h - tile) / 2, tile, dev);

        RECT sr{};
        DeviceListSwitchRect(hwnd, row, sr);
        const int text_x = rc.left + S(9) + tile + S(10);
        const int text_w = sr.left - S(10) - text_x;
        DrawTextIn(dc, g_font_list, kInk, text_x, rc.top, text_w, row_h,
                   g_dlg_names[dev].c_str(),
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        const bool sw_on = self->DlgShowFor(dev);
        float sw_pos = 0.0f, sw_press = 0.0f;
        GetSwitchVisual(hwnd, row, sw_on, sw_pos, sw_press);
        DrawSwitch(dc, sr.left, sr.top, sr.right - sr.left, sr.bottom - sr.top, sw_on,
                   sw_pos, sw_press);
    }

    // 选中行不做平铺底色，改为整块液态玻璃透镜：折射下方图标 / 名称 / 开关，
    // 叠加玻璃薄雾、边缘色散和柔光描边，让「设备选中」也有和分段导航一致的质感。
    if (GdiplusToken() && sel_row >= 0)
    {
        RECT sr{};
        DeviceListRowRect(hwnd, sel_row, sr);
        HdcSnapshot24 snap;
        if (CaptureHdc24(dc, 0, 0, cr.right, cr.bottom, snap))
        {
            Gdiplus::Graphics g(dc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
            DrawTabGlassLens(g, snap, (float)sr.left, (float)sr.top,
                             (float)(sr.right - sr.left), (float)(sr.bottom - sr.top),
                             (float)S(11), 0.0f, -1.0f, g_dark_ui,
                             false, 1.03f);
        }
    }
}

void InvalidateDeviceHint(HWND hList)
{
    RECT hint{ g_lay.list_x, g_lay.hint_y,
               g_lay.list_x + g_lay.list_w, g_lay.hint_y + g_lay.hint_h };
    InvalidateRect(GetParent(hList), &hint, FALSE);
}

LRESULT CALLBACK DeviceListProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    const HWND hDlg = GetParent(hwnd);
    switch (msg)
    {
    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int w = rc.right, h = rc.bottom;
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
            HGDIOBJ old = SelectObject(mem, bmp);
            PaintDeviceList(hwnd, mem);
            BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }

    case WM_MOUSEMOVE:
        {
            if (g_switch_drag_owner == hwnd && g_switch_drag_slot >= 0)
            {
                SwitchPressMove(hwnd, g_switch_drag_slot, GET_X_LPARAM(lp));
                return 0;
            }
            const int row = DeviceRowAt(hwnd, lp);
            if (row != g_hover_row)
            {
                const int old = g_hover_row;
                g_hover_row = row;
                InvalidateDeviceRow(hwnd, old);
                InvalidateDeviceRow(hwnd, row);
            }
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            return 0;
        }

    case WM_MOUSELEAVE:
        if (g_hover_row != -1)
        {
            const int old = g_hover_row;
            g_hover_row = -1;
            InvalidateDeviceRow(hwnd, old);
        }
        return 0;

    case WM_LBUTTONDOWN:
        {
            POINT pt{};
            const int row = DeviceRowAt(hwnd, lp, &pt);
            if (row < 0)
                return 0;
            Plugin* self = (Plugin*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
            if (!self)
                return 0;
            SetFocus(hwnd);
            const int dev = self->DlgOrderAt(row);
            RECT sr{};
            DeviceListSwitchRect(hwnd, row, sr);
            if (PtInRect(&sr, pt))
            {
                // 开关热区：先捕获鼠标，松手时根据是否拖动决定点击切换或拖到新状态。
                SwitchPressBegin(hwnd, row, self->DlgShowFor(dev), pt.x);
                SetCapture(hwnd);
                return 0;
            }
            SelectDevice(hDlg, dev);
            return 0;
        }

    case WM_LBUTTONUP:
        {
            if (g_switch_drag_owner == hwnd && g_switch_drag_slot >= 0)
            {
                const int row = g_switch_drag_slot;
                Plugin* self = (Plugin*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
                const int dev = self ? self->DlgOrderAt(row) : -1;
                const bool cur = (self && dev >= 0 && dev < kDeviceCount) ? self->DlgShowFor(dev) : false;
                bool newOn = cur;
                const bool changed = SwitchPressEnd(hwnd, row, false, cur, newOn);
                if (GetCapture() == hwnd)
                    ReleaseCapture();
                if (changed && self && dev >= 0 && dev < kDeviceCount)
                {
                    self->DlgToggle(dev);
                    InvalidateDeviceHint(hwnd);
                }
                InvalidateDeviceRow(hwnd, row);
                return 0;
            }
            return 0;
        }

    case WM_CAPTURECHANGED:
        if ((HWND)lp != hwnd && g_switch_drag_owner == hwnd && g_switch_drag_slot >= 0)
        {
            const int row = g_switch_drag_slot;
            Plugin* self = (Plugin*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
            const int dev = self ? self->DlgOrderAt(row) : -1;
            const bool cur = (self && dev >= 0 && dev < kDeviceCount) ? self->DlgShowFor(dev) : false;
            bool newOn = cur;
            SwitchPressEnd(hwnd, row, true, cur, newOn);
            InvalidateDeviceRow(hwnd, row);
            return 0;
        }
        return 0;

    case WM_LBUTTONDBLCLK:
        {
            POINT pt{};
            const int row = DeviceRowAt(hwnd, lp, &pt);
            if (row < 0)
                return 0;
            Plugin* self = (Plugin*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
            if (!self)
                return 0;
            RECT sr{};
            DeviceListSwitchRect(hwnd, row, sr);
            SetFocus(hwnd);
            if (PtInRect(&sr, pt))
            {
                // 双击的第二下同样走按下/松手模型：按下捕获，松手切换一次。
                SwitchPressBegin(hwnd, row, self->DlgShowFor(self->DlgOrderAt(row)), pt.x);
                SetCapture(hwnd);
                return 0;
            }
            SelectDevice(hDlg, self->DlgOrderAt(row));
            BeginRename(hDlg);
            return 0;
        }

    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;

    case WM_KEYDOWN:
        {
            if (wp == VK_UP || wp == VK_DOWN || wp == VK_HOME || wp == VK_END)
            {
                int row = CurrentDeviceRow(hDlg);
                if (wp == VK_UP && row > 0)
                    --row;
                else if (wp == VK_DOWN && row < kDeviceCount - 1)
                    ++row;
                else if (wp == VK_HOME)
                    row = 0;
                else if (wp == VK_END)
                    row = kDeviceCount - 1;
                Plugin* self = (Plugin*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
                if (self)
                    SelectDevice(hDlg, self->DlgOrderAt(row));
                return 0;
            }
            if (wp == VK_SPACE)
            {
                Plugin* self = (Plugin*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
                const int row = CurrentDeviceRow(hDlg);
                if (self)
                {
                    self->DlgToggle(g_cur_dev);
                    InvalidateDeviceRow(hwnd, row);
                    InvalidateDeviceHint(hwnd);
                }
                return 0;
            }
            break;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---- 颜色块与按钮绘制 ----

HBRUSH WhiteBrush()
{
    static HBRUSH light = CreateSolidBrush(RGB(255, 255, 255));
    static HBRUSH dark = CreateSolidBrush(RGB(16, 22, 38));
    return g_dark_ui ? dark : light;
}

// 主题切换过渡遮罩：用切换前整窗（含子控件）的屏幕快照盖住客户区，
// 等新主题的所有控件同步重绘完成后再一次性撤掉，避免逐个子控件重绘时出现闪跳。
HBITMAP g_theme_snap = nullptr;
int g_theme_snap_w = 0, g_theme_snap_h = 0;

LRESULT CALLBACK ThemeSnapProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            if (g_theme_snap)
            {
                HDC mem = CreateCompatibleDC(dc);
                HGDIOBJ old = SelectObject(mem, g_theme_snap);
                BitBlt(dc, 0, 0, g_theme_snap_w, g_theme_snap_h, mem, 0, 0, SRCCOPY);
                SelectObject(mem, old);
                DeleteDC(mem);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void ApplyDwmTheme(HWND hDlg)
{
    if (HMODULE dwm = LoadLibraryW(L"dwmapi.dll"))
    {
        typedef HRESULT(__stdcall* PFN_DSA)(HWND, DWORD, const void*, DWORD);
        if (auto pDSA = (PFN_DSA)GetProcAddress(dwm, "DwmSetWindowAttribute"))
        {
            int pref = 2;
            pDSA(hDlg, 33, &pref, sizeof(pref));
            BOOL dark = g_dark_ui ? TRUE : FALSE;
            pDSA(hDlg, 20, &dark, sizeof(dark));
            // 圆角由 DWM 处理；无边框窗口不需要额外边框描边，设为 COLOR_NONE 避免顶部/四周出现黑线。
            constexpr DWORD kDwmColorNone = 0xFFFFFFFE;
            pDSA(hDlg, 34, &kDwmColorNone, sizeof(kDwmColorNone));
        }
        FreeLibrary(dwm);
    }
}

// 切换深浅色：同步 DWM 标题栏/边框配色并整窗重绘（含所有子控件和自绘列表）。
void ApplyUiTheme(HWND hDlg, bool refreshFrame)
{
    if (!hDlg)
        return;
    if (!refreshFrame)
    {
        ApplyDwmTheme(hDlg);
        return;
    }

    // 1. 截下切换前的客户区画面（包含 EDIT、自绘按钮、自绘列表等所有子窗口）
    RECT cr{};
    GetClientRect(hDlg, &cr);
    POINT tl{ 0, 0 };
    ClientToScreen(hDlg, &tl);
    const int w = cr.right - cr.left;
    const int h = cr.bottom - cr.top;
    HBITMAP snap = nullptr;
    if (w > 0 && h > 0 && IsWindowVisible(hDlg))
    {
        HDC screen = GetDC(nullptr);
        if (screen)
        {
            HDC mem = CreateCompatibleDC(screen);
            if (mem)
            {
                snap = CreateCompatibleBitmap(screen, w, h);
                if (snap)
                {
                    HGDIOBJ old = SelectObject(mem, snap);
                    if (!BitBlt(mem, 0, 0, w, h, screen, tl.x, tl.y, SRCCOPY))
                    {
                        SelectObject(mem, old);
                        DeleteObject(snap);
                        snap = nullptr;
                    }
                    else
                    {
                        SelectObject(mem, old);
                    }
                }
                DeleteDC(mem);
            }
            ReleaseDC(nullptr, screen);
        }
    }

    // 2. 若有快照，先盖一层同画面顶窗，遮住下面正在重绘的控件
    HWND overlay = nullptr;
    if (snap)
    {
        g_theme_snap = snap;
        g_theme_snap_w = w;
        g_theme_snap_h = h;
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = ThemeSnapProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"PeripheralBatteryThemeSnap";
        RegisterClassExW(&wc); // 已注册时返回 0，类本身仍然可用
        overlay = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                  wc.lpszClassName, L"", WS_POPUP,
                                  tl.x, tl.y, w, h, hDlg, nullptr, inst, nullptr);
        if (overlay)
        {
            ShowWindow(overlay, SW_SHOWNOACTIVATE);
            UpdateWindow(overlay); // 先让旧画面完整显示，避免下面重绘透出来
        }
    }

    // 3. 新主题整窗同步重绘（不擦背景，所有自绘控件都自行整块覆盖）
    RedrawWindow(hDlg, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);

    // 4. 标题栏与内容一起切换，然后撤掉遮罩
    ApplyDwmTheme(hDlg);
    if (overlay)
        DestroyWindow(overlay);
    if (snap)
        DeleteObject(snap);
    g_theme_snap = nullptr;
    g_theme_snap_w = g_theme_snap_h = 0;
}

// 主题三档切换：即时预览当前对话框，点「应用/确定」才写入配置，取消则丢弃。
void ApplyDlgThemeMode(HWND hDlg, int mode)
{
    mode = (std::min)((std::max)(mode, 0), 2);
    const bool mode_changed = (g_theme_mode != mode);
    g_theme_mode = mode;
    if (!g_theme_anim_active && !g_theme_dragging)
        g_theme_pill_pos = (float)g_theme_mode;
    const bool dark = ResolveDarkUi(mode);
    if (dark != g_dark_ui)
    {
        g_dark_ui = dark;
        ApplyUiTheme(hDlg);
        return;
    }
    if (mode_changed)
    {
        if (g_theme_seg)
            InvalidateRect(g_theme_seg, nullptr, FALSE);
        if (hDlg)
            InvalidateRect(hDlg, nullptr, FALSE);
    }
}

// 输入框只画在内侧 3px 的圆角里；让整个圆角字段（包括边框）都可点击，
// 点击标签/卡片空白时则把焦点移走，从而退出输入态并保留已输入的值。
UINT FieldAtPoint(POINT pt)
{
    const DlgLayout& L = g_lay;
    auto inside = [&](int x, int y, int w, int h)
    {
        return pt.x >= x && pt.y >= y && pt.x < x + w && pt.y < y + h;
    };
    if (g_name_edit &&
        inside(L.name_field_x, L.name_field_y, L.name_field_w, L.name_field_h))
        return IDC_DEVNAME;
    if (g_cur_tab == 0)
    {
        for (int i = 0; i < kNumFieldsCount; ++i)
        {
            const int col = i % 2, row = i / 2;
            if (inside(L.num_field_x[col], L.num_field_y[row], L.num_field_w, L.field_h))
                return IDC_NUM0 + g_cur_dev * kNumFieldsCount + i;
        }
        if (inside(L.noread_field_x, L.noread_field_y, L.noread_field_w, L.noread_field_h))
            return IDC_NOREAD0 + g_cur_dev;
    }
    else if (g_cur_tab == 1)
    {
        for (int i = 0; i < kRefFieldsCount; ++i)
        {
            if (kRefFields[i].dev != g_cur_dev)
                continue;
            int idx = 0;
            for (int j = 0; j < i; ++j)
                if (kRefFields[j].dev == g_cur_dev)
                    ++idx;
            const int col = idx % 2, row = idx / 2;
            if (inside(L.ref_field_x[col], L.ref_field_y[row], L.ref_field_w, L.field_h))
                return IDC_REF0 + i;
        }
    }
    for (int i = 0; i < kLayoutFieldsCount; ++i)
        if (inside(L.g_ed_x[i], L.g_field_y, L.g_ed_w, L.g_field_h))
            return IDC_LAY0 + i;
    return 0;
}

// 全局恢复默认：勾选、顺序、名称、外观配色、刷新策略和全局布局全部回到出厂值。
// 只改对话框里的工作副本（Plugin 的勾选/顺序副本 + 各输入控件），点「应用 / 确定」
// 才会写回配置并刷新任务栏；点「取消」直接丢弃。调用前已弹确认框防误触。
void ResetAllDefaults(HWND hDlg, Plugin* self)
{
    if (!self)
        return;
    self->DlgRestoreDefault();

    DeviceStyle styles[kDeviceCount]; // 默认构造即出厂外观
    FillAdvancedFields(hDlg, RefreshConfig{}, LayoutConfig{}, styles, TextConfig{});
    ApplyDlgThemeMode(hDlg, 0);
    SyncDetailVisible(hDlg);
    RefreshDeviceList(hDlg);
    InvalidateRect(hDlg, nullptr, FALSE);
}

void ResetDeviceDefaults(HWND hDlg, int dev)
{
    if (dev < 0 || dev >= kDeviceCount)
        return;

    const DeviceStyle d;
    for (int i = 0; i < kNumFieldsCount; ++i)
        SetIntText(GetDlgItem(hDlg, IDC_NUM0 + dev * kNumFieldsCount + i),
                   d.*kNumFields[i].member);
    SetToggleState(GetDlgItem(hDlg, IDC_SHOWPCT0 + dev), d.show_pct_sign);
    for (int i = 0; i < kColorCount; ++i)
    {
        const int idx = dev * kColorCount + i;
        g_chip_color[idx] = d.*kColorMembers[i];
        InvalidateRect(GetDlgItem(hDlg, IDC_COLOR0 + idx), nullptr, FALSE);
    }
    SetWindowTextW(GetDlgItem(hDlg, IDC_NOREAD0 + dev), d.no_read.c_str());

    const RefreshConfig r;
    for (int i = 0; i < kRefFieldsCount; ++i)
        if (kRefFields[i].dev == dev)
            SetIntText(GetDlgItem(hDlg, IDC_REF0 + i), SecFromMs(r.*kRefFields[i].member));

    g_dlg_names[dev] = kDefaultDeviceNames[dev];
    SyncDetailVisible(hDlg);
    RefreshDeviceList(hDlg);
    InvalidateRect(hDlg, nullptr, FALSE);
}

LRESULT CALLBACK OptionDlgProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    Plugin* self = (Plugin*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg)
    {
    case WM_INITDIALOG:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, lp);
        return TRUE;

    case WM_LBUTTONDOWN:
        {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            // 自绘标题栏没有系统非客户区，按下空白/标题文字时主动进入原生窗口拖动循环。
            if (pt.y >= 0 && pt.y < g_lay.title_h)
            {
                POINT sp{};
                GetCursorPos(&sp);
                ReleaseCapture();
                SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(sp.x, sp.y));
                return TRUE;
            }
            const UINT id = FieldAtPoint(pt);
            HWND target = id ? GetDlgItem(hwnd, id) : hwnd;
            if (target && target == g_name_edit)
            {
                // 改名框上下有几像素空白 padding，点在文字外但仍落在标题字段里时，
                // 把点击转给 EDIT 并按 x 收起全选、放置光标。
                POINT cp = pt;
                MapWindowPoints(hwnd, target, &cp, 1);
                SetFocus(target);
                SendMessageW(target, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(cp.x, cp.y));
                SendMessageW(target, WM_LBUTTONUP, 0, MAKELPARAM(cp.x, cp.y));
                return TRUE;
            }
            if (target && target != hwnd)
            {
                // 普通输入框的胶囊边缘有几像素 padding 属于父窗口：把这次点击原样
                // 转交给内部 EDIT，由原生 EDIT 负责聚焦、按点击位置落光标。
                // 不再先 SetFocus + 全选，避免“全选高亮闪一下再收起”。
                POINT cp = pt;
                MapWindowPoints(hwnd, target, &cp, 1);
                RECT cr{};
                GetClientRect(target, &cr);
                if (cp.x < 0) cp.x = 0;
                if (cp.y < 0) cp.y = 0;
                if (cp.x >= cr.right) cp.x = cr.right - 1;
                if (cp.y >= cr.bottom) cp.y = cr.bottom - 1;
                SendMessageW(target, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(cp.x, cp.y));
                SendMessageW(target, WM_LBUTTONUP, 0, MAKELPARAM(cp.x, cp.y));
                return TRUE;
            }
            if (target && GetFocus() != target)
                SetFocus(target);
            return TRUE;
        }

    case WM_SETTINGCHANGE:
        if (g_theme_mode == 0 && lp &&
            lstrcmpiW(reinterpret_cast<LPCWSTR>(lp), L"ImmersiveColorSet") == 0)
        {
            const bool dark = ResolveDarkUi(0);
            if (dark != g_dark_ui)
            {
                g_dark_ui = dark;
                ApplyUiTheme(hwnd);
            }
        }
        break;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int w = rc.right - rc.left;
            const int h = rc.bottom - rc.top;
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
            HGDIOBJ old = SelectObject(mem, bmp);
            PaintAll(hwnd, mem, w, h);
            BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }

    case WM_CTLCOLOREDIT:
        {
            HDC hdc = (HDC)wp;
            HWND edit = (HWND)lp;
            SetTextColor(hdc, kInk);
            if (edit == g_name_edit)
            {
                // 改名框直接叠在标题文字位置，保持透明，由自定义底图接管绘制。
                SetBkMode(hdc, TRANSPARENT);
                return (LRESULT)GetStockObject(HOLLOW_BRUSH);
            }
            // 普通输入框交给原生 EDIT 完整绘制：实色背景 + 文字 + 原生选区/光标，
            // 和父窗口 DrawFieldBox 的实色胶囊底色完全一致，不再自绘文字。
            SetBkMode(hdc, OPAQUE);
            SetBkColor(hdc, FieldFillColor());
            return (LRESULT)FieldBgBrush();
        }

    // 自绘按钮（BS_OWNERDRAW）在没铺满整个矩形时，圆角外露出的就是系统默认的
// 按钮灰底（父窗口 WS_CLIPCHILDREN 不会替它擦）。把按钮底色统一改成白色，
// 以后再新增圆角自绘控件也不会在四个角冒灰色底。
    case WM_CTLCOLORBTN:
        return (LRESULT)WhiteBrush();

    case WM_CTLCOLORLISTBOX:
        {
            HDC hdc = (HDC)wp;
            SetTextColor(hdc, kInk);
            SetBkColor(hdc, g_dark_ui ? RGB(16, 22, 38) : RGB(255, 255, 255));
            return (LRESULT)WhiteBrush();
        }

    case WM_DESTROY:
        KillTimer(hwnd, kRenameBlurTimer);
        KillTimer(hwnd, kApplyFeedbackTimer);
        KillTimer(hwnd, kBoardPollTimer);
        KillTimer(hwnd, kTabAnimTimer);
        KillTimer(hwnd, kSwitchAnimTimer);
        KillTimer(hwnd, kThemeAnimTimer);
        g_switch_anims.clear();
        g_switch_drag_owner = nullptr;
        g_switch_drag_slot = -999;
        g_switch_anim_last = 0;
        g_tab_anim_active = false;
        g_tab_lens_active = false;
        g_tab_dragging = false;
        g_tab_pressed = false;
        g_tab_moved = false;
        g_tab_hover = -1;
        g_tab_pill_pos = g_tab_lens_swell = g_tab_pointer_x = 0.0f;
        g_theme_anim_active = false;
        g_theme_lens_active = false;
        g_theme_dragging = false;
        g_theme_pressed = false;
        g_theme_moved = false;
        g_theme_keyboard_focus = false;
        g_theme_down_slot = -1;
        g_theme_pill_pos = g_theme_lens_swell = g_theme_pointer_x = 0.0f;
        g_theme_seg = nullptr;
        g_theme_hover = -1;
        g_theme_pressed = false;
        g_apply_feedback = false;
        g_name_edit = nullptr;
        g_origRenameEditProc = nullptr;
        ReleaseRenameBackdrop();
        if (g_field_bg_brush)
        {
            DeleteObject(g_field_bg_brush);
            g_field_bg_brush = nullptr;
            g_field_bg_brush_color = 0;
        }
        g_rename_dev = -1;
        g_hover_row = -1;
        g_hover_btn = nullptr;
        g_hTip = nullptr;
        break;

    case WM_DRAWITEM:
        {
            LPDRAWITEMSTRUCT outer = (LPDRAWITEMSTRUCT)lp;
            const int cw = outer->rcItem.right - outer->rcItem.left;
            const int ch = outer->rcItem.bottom - outer->rcItem.top;
            if (cw <= 0 || ch <= 0)
                return FALSE;
            // 整个控件先完整画到离屏位图，最后一次 BitBlt 贴到屏幕：
            // 铺底和前景不会分两帧出现，鼠标移上去切换悬停态不再闪。
            HDC out = outer->hDC;
            HDC mem = CreateCompatibleDC(out);
            HBITMAP bmp = CreateCompatibleBitmap(out, cw, ch);
            HGDIOBJ old = SelectObject(mem, bmp);
            DRAWITEMSTRUCT local = *outer;
            local.hDC = mem;
            local.rcItem = RECT{ 0, 0, cw, ch };

            auto paint = [&](LPDRAWITEMSTRUCT dis) -> BOOL {

            // ---- 标题栏关闭按钮：无底玻璃圆钮，悬停/按下才浮出红色玻璃胶囊 ----
            if (dis->CtlID == IDC_TITLE_CLOSE)
            {
                HDC hdc = dis->hDC;
                RECT rc = dis->rcItem;
                PaintControlBackdrop(hdc, rc, dis->hwndItem);
                const bool hover = (g_hover_btn == dis->hwndItem);
                const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
                if (GdiplusToken())
                {
                    Gdiplus::Graphics g(hdc);
                    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
                    const float cw = (float)(rc.right - rc.left);
                    const float ch = (float)(rc.bottom - rc.top);
                    const float d = (float)Min2((int)cw, (int)ch) - (float)S(6);
                    const float cx = (float)rc.left + cw * 0.5f;
                    const float cy = (float)rc.top + ch * 0.5f;
                    const Gdiplus::RectF circle(cx - d * 0.5f, cy - d * 0.5f, d, d);
                    if (hover || pressed)
                    {
                        Gdiplus::Color top, bot, edge;
                        if (g_dark_ui)
                        {
                            top = pressed ? Gdiplus::Color(242, 153, 27, 27)
                                          : Gdiplus::Color(230, 220, 68, 68);
                            bot = pressed ? Gdiplus::Color(238, 127, 29, 29)
                                          : Gdiplus::Color(220, 180, 35, 35);
                            edge = Gdiplus::Color(118, 255, 255, 255);
                        }
                        else
                        {
                            top = pressed ? Gdiplus::Color(242, 220, 38, 38)
                                          : Gdiplus::Color(232, 246, 113, 113);
                            bot = pressed ? Gdiplus::Color(238, 185, 28, 28)
                                          : Gdiplus::Color(218, 234, 64, 64);
                            edge = Gdiplus::Color(190, 255, 255, 255);
                        }
                        Gdiplus::GraphicsPath cp;
                        AddRoundRect(cp, circle, d * 0.5f);
                        Gdiplus::LinearGradientBrush fill(circle, top, bot, 90.0f);
                        g.FillPath(&fill, &cp);
                        g.SetClip(&cp);
                        Gdiplus::LinearGradientBrush hl(
                            Gdiplus::RectF(circle.X, circle.Y, d, d * 0.52f),
                            Gdiplus::Color(g_dark_ui ? 56 : 96, 255, 255, 255),
                            Gdiplus::Color(0, 255, 255, 255), 90.0f);
                        g.FillRectangle(&hl, circle.X, circle.Y, d, d * 0.52f);
                        g.ResetClip();
                        Gdiplus::Pen ring(edge, 1.0f);
                        g.DrawPath(&ring, &cp);
                    }
                    const float arm = d * 0.16f;
                    Gdiplus::Pen mark((hover || pressed) ? Gdiplus::Color(255, 255, 255, 255)
                                                         : Gp(kMuted),
                                      (Gdiplus::REAL)Max2(2, S(2)));
                    mark.SetStartCap(Gdiplus::LineCapRound);
                    mark.SetEndCap(Gdiplus::LineCapRound);
                    g.DrawLine(&mark, cx - arm, cy - arm, cx + arm, cy + arm);
                    g.DrawLine(&mark, cx + arm, cy - arm, cx - arm, cy + arm);
                }
                return TRUE;
            }

            // ---- 配色块 ----
            if (dis->CtlID >= IDC_COLOR0 && dis->CtlID < IDC_COLOR0 + (UINT)kChipCount)
            {
                const int idx = (int)dis->CtlID - (int)IDC_COLOR0;
                const COLORREF c = g_chip_color[idx];
                const bool hover = (g_hover_btn == dis->hwndItem);
                HDC hdc = dis->hDC;
                RECT rc = dis->rcItem;
                PaintControlBackdrop(hdc, rc, dis->hwndItem);
                if (GdiplusToken())
                {
                    Gdiplus::Graphics g(hdc);
                    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                    const float cw = (float)(rc.right - rc.left);
                    const float ch = (float)(rc.bottom - rc.top);
                    // 和下方玻璃按钮同款全圆角胶囊：半径取高度一半，色块变成饱满的药丸形。
                    const float crad = ch * 0.5f;
                    FillRoundRect(g, (float)rc.left, (float)rc.top, cw, ch,
                                  crad, Gp(c));
                    {
                        // 色块玻璃高光
                        Gdiplus::GraphicsPath cp;
                        AddRoundRect(cp, Gdiplus::RectF((float)rc.left, (float)rc.top, cw, ch),
                                     crad);
                        g.SetClip(&cp);
                        Gdiplus::LinearGradientBrush chl(
                            Gdiplus::RectF((float)rc.left, (float)rc.top, cw, ch * 0.5f),
                            Gdiplus::Color(85, 255, 255, 255),
                            Gdiplus::Color(0, 255, 255, 255), 90.0f);
                        g.FillRectangle(&chl, (float)rc.left, (float)rc.top, cw, ch * 0.5f);
                        g.ResetClip();
                    }
                    // 内侧玻璃折光边，和按钮的透镜内缘一致。
                    Gdiplus::Pen rim(g_dark_ui ? Gdiplus::Color(74, 255, 255, 255)
                                               : Gdiplus::Color(94, 255, 255, 255), 1.0f);
                    StrokeRoundRect(g, (float)rc.left + 1.8f, (float)rc.top + 1.8f,
                                    cw - 3.6f, ch - 3.6f,
                                    (std::max)(0.0f, crad - 1.8f), rim);
                    // 悬停只略微加深中性描边，不再铺一圈醒目的蓝色焦点框。
                    Gdiplus::Pen border(g_dark_ui
                                            ? Gdiplus::Color(hover ? 126 : 70, 255, 255, 255)
                                            : Gdiplus::Color(hover ? 75 : 40, 15, 23, 42),
                                        hover ? 1.5f : 1.0f);
                    StrokeRoundRect(g, (float)rc.left + 0.8f, (float)rc.top + 0.8f,
                                    cw - 1.6f, ch - 1.6f,
                                    (std::max)(0.0f, crad - 0.8f), border);
                }
                wchar_t buf[8]{};
                swprintf(buf, 8, L"%02X%02X%02X", GetRValue(c), GetGValue(c), GetBValue(c));
                DrawTextIn(hdc, g_font_section, ChipTextColor(c), rc.left, rc.top,
                           rc.right - rc.left, rc.bottom - rc.top, buf,
                           DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                return TRUE;
            }

            // ---- 开关按钮（标签 + 右侧 Switch） ----
            if (IsToggleId(dis->CtlID))
            {
                HDC hdc = dis->hDC;
                RECT rc = dis->rcItem;
                PaintControlBackdrop(hdc, rc, dis->hwndItem);
                const bool on = ToggleState(dis->hwndItem);
                const bool disabled = (dis->itemState & ODS_DISABLED) != 0;
                const bool hover = (g_hover_btn == dis->hwndItem) && !disabled;
                wchar_t caption[128];
                GetWindowTextW(dis->hwndItem, caption, 128);
                const int sw = S(36), sh = S(20);
                const int sx = rc.right - sw;
                DrawTextIn(hdc, g_font_base, disabled ? kFaint : (hover ? kAccentDark : kInk2),
                           rc.left, rc.top, rc.right - rc.left - sw - S(8), rc.bottom - rc.top,
                           caption, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                float sw_pos = 0.0f, sw_press = 0.0f;
                GetSwitchVisual(dis->hwndItem, -1, on, sw_pos, sw_press);
                DrawSwitch(hdc, sx, rc.top + (rc.bottom - rc.top - sh) / 2, sw, sh, on,
                           sw_pos, sw_press);
                return TRUE;
            }

            // ---- 普通按钮 ----
            if (dis->CtlType == ODT_BUTTON)
            {
                HDC hdc = dis->hDC;
                RECT rc = dis->rcItem;
                const UINT id = dis->CtlID;
                const bool disabled = (dis->itemState & ODS_DISABLED) != 0;
                const bool hover = (g_hover_btn == dis->hwndItem) && !disabled;
                const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
                const bool primary = (id == IDC_OK || id == IDC_RENAME_OK);
                const bool accentSoft = (id == IDC_APPLY);

                // 清掉整个按钮矩形：按按钮实际位置还原底图（卡片白或底部底色），
                // 圆角外不会露灰底，也不再需要区分按钮在不在 footer。
                PaintControlBackdrop(hdc, rc, dis->hwndItem);

                // 对齐 liquid-glass-uni GlassButton 的材质体系：
                // 次要操作 = 纯透玻璃（透出底图 + 折光内缘 + 细描边），
                // 确定 = 品牌主色着色玻璃，应用 = 瓷白描边玻璃，已应用反馈 = 绿色着色玻璃。
                // 不再使用厚重的高光渐变和层叠投影，整体更清透、边缘更利落。
                COLORREF txt;
                const bool dk = g_dark_ui;
                Gdiplus::Color cTop, cBot, cBorderTop, cBorderBot, cRimTop, cRimBot, cGloss, cDeep;
                if (disabled)
                {
                    cTop = dk ? Gdiplus::Color(26, 255, 255, 255) : Gdiplus::Color(70, 255, 255, 255);
                    cBot = dk ? Gdiplus::Color(14, 255, 255, 255) : Gdiplus::Color(38, 246, 250, 255);
                    cBorderTop = cBorderBot = dk ? Gdiplus::Color(38, 255, 255, 255)
                                                 : Gdiplus::Color(40, 60, 60, 67);
                    cRimTop = cRimBot = Gdiplus::Color(0, 255, 255, 255);
                    cGloss = Gdiplus::Color(0, 255, 255, 255);
                    cDeep = Gdiplus::Color(0, 0, 0, 0);
                    txt = dk ? kFaint : RGB(148, 163, 184);
                }
                else if (primary)
                {
                    // 品牌主色着色玻璃：饱和蓝仍能看到一点背后的光，边缘压一圈亮白折光。
                    cTop = pressed ? Gdiplus::Color(244, 36, 132, 250)
                                   : (hover ? Gdiplus::Color(248, 78, 172, 255)
                                            : Gdiplus::Color(242, 52, 148, 255));
                    cBot = pressed ? Gdiplus::Color(238, 0, 94, 216)
                                   : (hover ? Gdiplus::Color(240, 8, 120, 242)
                                            : Gdiplus::Color(236, 0, 102, 226));
                    cBorderTop = Gdiplus::Color(150, 255, 255, 255);
                    cBorderBot = Gdiplus::Color(70, 205, 232, 255);
                    cRimTop = Gdiplus::Color(118, 255, 255, 255);
                    cRimBot = Gdiplus::Color(38, 255, 255, 255);
                    cGloss = Gdiplus::Color(88, 255, 255, 255);
                    cDeep = Gdiplus::Color(28, 0, 42, 120);
                    txt = RGB(255, 255, 255);
                }
                else if (accentSoft)
                {
                    if (g_apply_feedback)
                    {
                        // 成功提示：绿色着色玻璃
                        cTop = hover ? Gdiplus::Color(244, 68, 220, 126) : Gdiplus::Color(240, 44, 204, 110);
                        cBot = pressed ? Gdiplus::Color(238, 14, 150, 68) : Gdiplus::Color(234, 20, 165, 82);
                        cBorderTop = Gdiplus::Color(145, 255, 255, 255);
                        cBorderBot = Gdiplus::Color(68, 205, 255, 220);
                        cRimTop = Gdiplus::Color(112, 255, 255, 255);
                        cRimBot = Gdiplus::Color(34, 255, 255, 255);
                        cGloss = Gdiplus::Color(82, 255, 255, 255);
                        cDeep = Gdiplus::Color(24, 0, 80, 34);
                        txt = RGB(255, 255, 255);
                    }
                    else
                    {
                        // 瓷白描边：浅色瓷白玻璃，配深色文字和中性细描边（深浅主题都保持瓷白）
                        cTop = pressed ? Gdiplus::Color(232, 226, 232, 240)
                                       : (hover ? Gdiplus::Color(250, 255, 255, 255)
                                                : Gdiplus::Color(240, 255, 255, 255));
                        cBot = pressed ? Gdiplus::Color(220, 202, 212, 226)
                                       : (hover ? Gdiplus::Color(232, 243, 248, 255)
                                                : Gdiplus::Color(214, 240, 247, 255));
                        cBorderTop = Gdiplus::Color(90, 60, 60, 67);
                        cBorderBot = Gdiplus::Color(64, 60, 60, 67);
                        cRimTop = Gdiplus::Color(205, 255, 255, 255);
                        cRimBot = Gdiplus::Color(105, 255, 255, 255);
                        cGloss = Gdiplus::Color(116, 255, 255, 255);
                        cDeep = Gdiplus::Color(24, 30, 41, 82);
                        txt = RGB(23, 23, 23);
                    }
                }
                else
                {
                    // 纯透玻璃：低不透明度白色覆盖，背后极光/卡片直接透出来，靠内外折射边把轮廓托起来。
                    if (dk)
                    {
                        cTop = pressed ? Gdiplus::Color(74, 255, 255, 255)
                                       : (hover ? Gdiplus::Color(56, 255, 255, 255)
                                                : Gdiplus::Color(38, 255, 255, 255));
                        cBot = pressed ? Gdiplus::Color(42, 255, 255, 255)
                                       : (hover ? Gdiplus::Color(30, 255, 255, 255)
                                                : Gdiplus::Color(18, 255, 255, 255));
                        cBorderTop = Gdiplus::Color(hover ? 112 : 72, 255, 255, 255);
                        cBorderBot = Gdiplus::Color(hover ? 78 : 48, 255, 255, 255);
                        cRimTop = Gdiplus::Color(hover ? 162 : 128, 255, 255, 255);
                        cRimBot = Gdiplus::Color(hover ? 74 : 52, 190, 225, 255);
                        cGloss = Gdiplus::Color(hover ? 58 : 42, 255, 255, 255);
                        cDeep = Gdiplus::Color(34, 0, 0, 0);
                        txt = RGB(255, 255, 255);
                    }
                    else
                    {
                        cTop = pressed ? Gdiplus::Color(190, 255, 255, 255)
                                       : (hover ? Gdiplus::Color(170, 255, 255, 255)
                                                : Gdiplus::Color(132, 255, 255, 255));
                        cBot = pressed ? Gdiplus::Color(116, 242, 249, 255)
                                       : (hover ? Gdiplus::Color(108, 243, 250, 255)
                                                : Gdiplus::Color(72, 242, 248, 255));
                        cBorderTop = Gdiplus::Color(hover ? 92 : 52, 60, 60, 67);
                        cBorderBot = Gdiplus::Color(hover ? 66 : 34, 60, 60, 67);
                        cRimTop = Gdiplus::Color(hover ? 230 : 186, 255, 255, 255);
                        cRimBot = Gdiplus::Color(hover ? 128 : 86, 168, 220, 255);
                        cGloss = Gdiplus::Color(hover ? 108 : 88, 255, 255, 255);
                        cDeep = Gdiplus::Color(18, 20, 36, 78);
                        txt = RGB(23, 23, 23);
                    }
                }

                if (GdiplusToken())
                {
                    Gdiplus::Graphics g(hdc);
                    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
                    const float bx = (float)rc.left + 0.5f;
                    const float by = (float)rc.top + 0.5f;
                    const float bw = (float)(rc.right - rc.left) - 1.0f;
                    const float bh = (float)(rc.bottom - rc.top) - 1.0f;
                    const float br = bh * 0.5f;

                    auto fill_ring = [&](const Gdiplus::RectF& outer_r, float outer_rad,
                                         float inset, const Gdiplus::Color& top,
                                         const Gdiplus::Color& bot) {
                        const Gdiplus::RectF inner_r(outer_r.X + inset, outer_r.Y + inset,
                                                     outer_r.Width - inset * 2.0f,
                                                     outer_r.Height - inset * 2.0f);
                        if (inner_r.Width <= 0.0f || inner_r.Height <= 0.0f)
                            return;
                        Gdiplus::GraphicsPath ring;
                        ring.SetFillMode(Gdiplus::FillModeAlternate);
                        AddRoundRect(ring, outer_r, outer_rad);
                        AddRoundRect(ring, inner_r, (std::max)(0.0f, outer_rad - inset));
                        Gdiplus::LinearGradientBrush rb(
                            Gdiplus::RectF(bx, by, bw, bh), top, bot, 90.0f);
                        g.FillPath(&rb, &ring);
                    };

                    // 极轻的悬浮投影：只托起 1px，保持清透不臃肿
                    if (!disabled)
                    {
                        const Gdiplus::Color sh = primary
                            ? Gdiplus::Color(hover ? 42 : 26, 0, 90, 220)
                            : (dk ? Gdiplus::Color(pressed ? 16 : 34, 0, 0, 0)
                                  : Gdiplus::Color(pressed ? 10 : (hover ? 24 : 16), 30, 41, 82));
                        FillRoundRect(g, bx, by + 1.0f, bw, bh, br, sh);
                    }

                    const Gdiplus::RectF body_rc(bx + 1.0f, by + 1.0f, bw - 2.0f, bh - 2.0f);
                    const float body_br = br - 1.0f;
                    Gdiplus::GraphicsPath bp;
                    AddRoundRect(bp, body_rc, body_br);

                    // 玻璃主体：半透明或着色渐变，直接透出背部背景
                    Gdiplus::LinearGradientBrush body(body_rc, cTop, cBot, 90.0f);
                    g.FillPath(&body, &bp);

                    // 内部上下折射：顶部镜面高光 + 底部内侧压暗（玻璃厚度感）
                    if (!disabled)
                    {
                        g.SetClip(&bp);
                        Gdiplus::LinearGradientBrush hl(
                            Gdiplus::RectF(bx, by, bw, bh * 0.50f), cGloss,
                            Gdiplus::Color(0, 255, 255, 255), 90.0f);
                        g.FillRectangle(&hl, bx, by, bw, bh * 0.50f);
                        const float deep_y = by + bh * 0.72f;
                        Gdiplus::LinearGradientBrush deep(
                            Gdiplus::RectF(bx, deep_y, bw, bh * 0.28f),
                            Gdiplus::Color(0, cDeep.GetR(), cDeep.GetG(), cDeep.GetB()),
                            cDeep, 90.0f);
                        g.FillRectangle(&deep, bx, deep_y, bw, bh * 0.28f);
                        g.ResetClip();
                    }

                    // 内侧折光环：2px 左右的透镜边缘高光/环境反光
                    if (!disabled)
                        fill_ring(body_rc, body_br, 2.0f, cRimTop, cRimBot);

                    // 1px 外描边：外/内两条路径相减后填充，圆角处连续不发毛
                    fill_ring(Gdiplus::RectF(bx, by, bw, bh), br, 1.0f, cBorderTop, cBorderBot);

                    // 按下瞬间的轻微内亮，模拟按压时玻璃受光
                    if (pressed && !disabled)
                        FillRoundRect(g, body_rc.X + 2.0f, body_rc.Y + 2.0f,
                                      body_rc.Width - 4.0f, body_rc.Height - 4.0f,
                                      (std::max)(0.0f, body_br - 2.0f),
                                      Gdiplus::Color(22, 255, 255, 255));
                }
                wchar_t caption[64];
                GetWindowTextW(dis->hwndItem, caption, 64);
                DrawTextIn(hdc, g_font_section, txt, rc.left, rc.top, rc.right - rc.left,
                           rc.bottom - rc.top, caption,
                           DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                return TRUE;
            }
            return FALSE;
            };
            BOOL ok = paint(&local);
            if (ok)
                BitBlt(out, outer->rcItem.left, outer->rcItem.top, cw, ch, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
            return ok;
        }

    case WM_COMMAND:
        {
            const UINT id = LOWORD(wp);
            const UINT code = HIWORD(wp);

            if (code == EN_SETFOCUS || code == EN_KILLFOCUS)
                InvalidateFieldFocusArea(hwnd, (HWND)lp);

            // BS_OWNERDRAW 的按钮在双击时第二次点击发的是 BN_DOUBLECLICKED 而不是
            // BN_CLICKED；把两者都当成一次点击，这样快速连点开关不会“点一下卡一下”。
            if ((code == BN_CLICKED || code == BN_DOUBLECLICKED) && IsToggleId(id))
            {
                ToggleOwnerButton((HWND)lp);
                return TRUE;
            }
            if (code == BN_CLICKED && id >= IDC_COLOR0 && id < IDC_COLOR0 + (UINT)kChipCount)
            {
                PickChipColor(hwnd, (int)id - (int)IDC_COLOR0);
                return TRUE;
            }
            if (id == IDC_DEVNAME && code == EN_KILLFOCUS)
            {
                SetTimer(hwnd, kRenameBlurTimer, 60, nullptr);
                return TRUE;
            }
            if ((id == IDC_RENAME_OK || id == IDC_RENAME_CANCEL) && code == BN_KILLFOCUS)
            {
                if (g_name_edit)
                    SetTimer(hwnd, kRenameBlurTimer, 60, nullptr);
                return TRUE;
            }
            if ((id == IDC_UP || id == IDC_DOWN) && code == BN_CLICKED)
            {
                const int dev = g_cur_dev;
                if (self)
                {
                    if (id == IDC_UP)
                        self->DlgMoveUp(dev);
                    else
                        self->DlgMoveDown(dev);
                    RefreshDeviceList(hwnd);
                }
                SetFocus(GetDlgItem(hwnd, IDC_DEVLIST));
                return TRUE;
            }
            if (id == IDC_RESET_ORDER && code == BN_CLICKED)
            {
                if (self)
                {
                    self->DlgRestoreDefaultOrder();
                    RefreshDeviceList(hwnd);
                }
                SetFocus(GetDlgItem(hwnd, IDC_DEVLIST));
                return TRUE;
            }
            if (id == IDC_RENAME && code == BN_CLICKED)
            {
                BeginRename(hwnd);
                return TRUE;
            }
            if (id == IDC_RENAME_OK && code == BN_CLICKED)
            {
                EndRename(hwnd, true);
                return TRUE;
            }
            if (id == IDC_RENAME_CANCEL && code == BN_CLICKED)
            {
                EndRename(hwnd, false);
                return TRUE;
            }
            if (id == IDC_TITLE_CLOSE && code == BN_CLICKED)
            {
                SendMessageW(hwnd, WM_CLOSE, 0, 0);
                return TRUE;
            }
            if (id == IDC_RESET)
            {
                if (code == BN_CLICKED && self)
                {
                    // 还原范围是全部设置，误点代价大，保留二次确认
                    if (MessageBoxW(hwnd,
                                    L"确定要把所有设置恢复为默认值吗？",
                                    L"全部恢复默认",
                                    MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) == IDOK)
                    {
                        EndRename(hwnd, false);
                        ResetAllDefaults(hwnd, self);
                    }
                }
                return TRUE;
            }
            if (id == IDC_DEV_RESET)
            {
                if (code == BN_CLICKED && self)
                {
                    const int dev = g_cur_dev;
                    if (dev >= 0 && dev < kDeviceCount)
                    {
                        const std::wstring dev_name = g_dlg_names[dev].empty()
                                                          ? std::wstring(kDefaultDeviceNames[dev])
                                                          : g_dlg_names[dev];
                        const std::wstring confirm =
                            std::wstring(L"确定要恢复“") + dev_name +
                            L"”的设备默认设置吗？";
                        if (MessageBoxW(hwnd, confirm.c_str(), L"本设备恢复默认",
                                        MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) == IDOK)
                        {
                            EndRename(hwnd, false);
                            ResetDeviceDefaults(hwnd, dev);
                        }
                    }
                }
                return TRUE;
            }
            switch (id)
            {
            case IDC_APPLY:
                EndRename(hwnd, true);
                ClearApplyFeedback(hwnd);
                if (self && ReadAdvancedFields(hwnd))
                {
                    self->DlgApply();
                    self->SetOptionChanged(true);
                    SyncDetailVisible(hwnd);
                    InvalidateRect(hwnd, nullptr, TRUE);
                    ShowApplyFeedback(hwnd);
                }
                return TRUE;
            case IDC_OK:
                EndRename(hwnd, true);
                if (self)
                {
                    if (!ReadAdvancedFields(hwnd))
                        return TRUE;
                    self->DlgApply();
                    self->SetOptionChanged(true);
                }
                {
                    HWND p = GetParent(hwnd);
                    if (p)
                    {
                        EnableWindow(p, TRUE);
                        SetActiveWindow(p);
                        SetForegroundWindow(p);
                    }
                }
                DestroyWindow(hwnd);
                return TRUE;
            case IDC_CANCEL:
                {
                    HWND p = GetParent(hwnd);
                    if (p)
                    {
                        EnableWindow(p, TRUE);
                        SetActiveWindow(p);
                        SetForegroundWindow(p);
                    }
                }
                DestroyWindow(hwnd);
                return TRUE;
            }
        }
        break;

    case WM_TIMER:
        if (wp == kBoardPollTimer)
        {
            // 低频只读比较：板载索引 / 名称有变化才重画（网页驱动改名也能跟上）。
            // 没有变化时只做两次字符串快照比较，不触发任何绘制。
            if (g_cur_tab == 2)
            {
                bool force_redraw = false;
                const int actual = Plugin::Instance().K5BoardIndex();
                if (g_board_ui_pending >= 0)
                {
                    if (actual == g_board_ui_pending)
                        g_board_ui_pending = -1;
                    else if (GetTickCount64() - g_board_ui_pending_since >= 5000)
                    {
                        // 后台切换超时：回到真实索引，避免开关一直停在目标上。
                        g_board_ui_pending = -1;
                        force_redraw = true;
                    }
                }
                const std::wstring key = BoardUiKey();
                if (force_redraw || !g_board_ui_key_valid || key != g_board_ui_key)
                {
                    g_board_ui_key = key;
                    g_board_ui_key_valid = true;
                    InvalidateRect(GetDlgItem(hwnd, IDC_BOARDLIST), nullptr, FALSE);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return TRUE;
        }
        if (wp == kTabAnimTimer)
        {
            if (!g_tab_anim_active)
            {
                KillTimer(hwnd, kTabAnimTimer);
                return TRUE;
            }
            const double a = (double)(GetTickCount64() - g_tab_anim_start) /
                             (double)(std::max)(1, g_tab_anim_ms);
            const float t = (float)(a < 0.0 ? 0.0 : (a > 1.0 ? 1.0 : a));
            float e;
            if (g_tab_anim_overshoot)
            {
                const float c1 = 0.85f;
                const float c3 = c1 + 1.0f;
                const float u = t - 1.0f;
                e = 1.0f + c3 * u * u * u + c1 * u * u;
            }
            else
            {
                const float inv = 1.0f - t;
                e = 1.0f - inv * inv * inv;
            }
            g_tab_pill_pos = g_tab_anim_from_pos + (g_tab_anim_to_pos - g_tab_anim_from_pos) * e;
            float sw = g_tab_anim_from_swell +
                       (g_tab_anim_to_swell - g_tab_anim_from_swell) * t +
                       g_tab_anim_peak * std::sin(3.14159265f * t);
            if (sw < 0.0f)
                sw = 0.0f;
            if (sw > 1.10f)
                sw = 1.10f;
            g_tab_lens_swell = sw;
            if (t >= 1.0f)
            {
                g_tab_pill_pos = g_tab_anim_to_pos;
                g_tab_lens_swell = g_tab_anim_to_swell;
                g_tab_anim_active = false;
                if (g_tab_anim_settle)
                {
                    g_tab_lens_active = false;
                    g_tab_lens_swell = 0.0f;
                    const int n = TabVisibleCount();
                    g_tab_pill_pos = (float)(std::min)((std::max)(g_cur_tab, 0), n - 1);
                }
                KillTimer(hwnd, kTabAnimTimer);
            }
            if (g_tab_strip)
                InvalidateRect(g_tab_strip, nullptr, FALSE);
            return TRUE;
        }
        if (wp == kThemeAnimTimer)
        {
            if (!g_theme_anim_active)
            {
                KillTimer(hwnd, kThemeAnimTimer);
                return TRUE;
            }
            const double a = (double)(GetTickCount64() - g_theme_anim_start) /
                             (double)(std::max)(1, g_theme_anim_ms);
            const float t = (float)(a < 0.0 ? 0.0 : (a > 1.0 ? 1.0 : a));
            float e;
            if (g_theme_anim_overshoot)
            {
                const float c1 = 0.85f;
                const float c3 = c1 + 1.0f;
                const float u = t - 1.0f;
                e = 1.0f + c3 * u * u * u + c1 * u * u;
            }
            else
            {
                const float inv = 1.0f - t;
                e = 1.0f - inv * inv * inv;
            }
            g_theme_pill_pos = g_theme_anim_from_pos +
                               (g_theme_anim_to_pos - g_theme_anim_from_pos) * e;
            float sw = g_theme_anim_from_swell +
                       (g_theme_anim_to_swell - g_theme_anim_from_swell) * t +
                       g_theme_anim_peak * std::sin(3.14159265f * t);
            if (sw < 0.0f)
                sw = 0.0f;
            if (sw > 1.10f)
                sw = 1.10f;
            g_theme_lens_swell = sw;
            if (t >= 1.0f)
            {
                g_theme_pill_pos = g_theme_anim_to_pos;
                g_theme_lens_swell = g_theme_anim_to_swell;
                g_theme_anim_active = false;
                if (g_theme_anim_settle)
                {
                    g_theme_lens_active = false;
                    g_theme_lens_swell = 0.0f;
                    g_theme_pill_pos =
                        (float)(std::min)((std::max)(g_theme_mode, 0), 2);
                }
                KillTimer(hwnd, kThemeAnimTimer);
            }
            if (g_theme_seg)
                InvalidateRect(g_theme_seg, nullptr, FALSE);
            return TRUE;
        }
        if (wp == kSwitchAnimTimer)
        {
            const ULONGLONG now = GetTickCount64();
            float dt = 0.012f;
            if (g_switch_anim_last != 0)
            {
                const float sec = (float)((double)(now - g_switch_anim_last) / 1000.0);
                if (sec > 0.002f)
                    dt = (std::min)(0.03f, sec);
            }
            g_switch_anim_last = now;
            bool any = false;
            HWND invalidated[32];
            int inv_count = 0;
            for (auto& a : g_switch_anims)
            {
                if (!a.dragging)
                {
                    const float k = 520.0f, c = 34.0f;
                    a.vel += ((a.target - a.pos) * k - a.vel * c) * dt;
                    a.pos += a.vel * dt;
                    if (std::fabs(a.pos - a.target) < 0.001f && std::fabs(a.vel) < 0.01f)
                    {
                        a.pos = a.target;
                        a.vel = 0.0f;
                    }
                }
                if (std::fabs(a.press - a.pressTarget) > 0.0005f)
                {
                    float np = a.press + (a.pressTarget - a.press) * (std::min)(1.0f, dt * 22.0f);
                    if (std::fabs(np - a.pressTarget) < 0.01f)
                        np = a.pressTarget;
                    a.press = np;
                }
                const bool moving = a.dragging || a.pressed ||
                                    std::fabs(a.pos - a.target) > 0.001f ||
                                    std::fabs(a.vel) > 0.01f ||
                                    std::fabs(a.press - a.pressTarget) > 0.001f;
                if (moving)
                {
                    any = true;
                    if (a.owner)
                    {
                        bool seen = false;
                        for (int i = 0; i < inv_count; ++i)
                        {
                            if (invalidated[i] == a.owner)
                            {
                                seen = true;
                                break;
                            }
                        }
                        if (!seen && inv_count < 32)
                        {
                            invalidated[inv_count++] = a.owner;
                            InvalidateRect(a.owner, nullptr, FALSE);
                        }
                    }
                }
            }
            if (!any)
            {
                KillTimer(hwnd, kSwitchAnimTimer);
                g_switch_anim_last = 0;
            }
            return TRUE;
        }
        if (wp == kApplyFeedbackTimer)
        {
            ClearApplyFeedback(hwnd);
            return TRUE;
        }
        if (wp == kRenameBlurTimer)
        {
            KillTimer(hwnd, kRenameBlurTimer);
            if (!g_name_edit)
                return TRUE;
            HWND nf = GetFocus();
            if (nf == g_name_edit || nf == GetDlgItem(hwnd, IDC_RENAME_OK) ||
                nf == GetDlgItem(hwnd, IDC_RENAME_CANCEL))
                return TRUE;
            EndRename(hwnd, true);
            return TRUE;
        }
        break;

    case WM_CLOSE:
        {
            HWND p = GetParent(hwnd);
            if (p)
            {
                EnableWindow(p, TRUE);
                SetActiveWindow(p);
                SetForegroundWindow(p);
            }
        }
        DestroyWindow(hwnd);
        return TRUE;
    }
    return FALSE;
}

int CALLBACK FontFoundProc(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM lp)
{
    if (lp)
        *(bool*)lp = true;
    return 0;
}

bool FontFaceInstalled(const wchar_t* face)
{
    HDC dc = GetDC(nullptr);
    if (!dc)
        return false;
    LOGFONTW lf{};
    lf.lfCharSet = DEFAULT_CHARSET;
    lstrcpynW(lf.lfFaceName, face, LF_FACESIZE);
    bool found = false;
    EnumFontFamiliesExW(dc, &lf, FontFoundProc, (LPARAM)&found, 0);
    ReleaseDC(nullptr, dc);
    return found;
}

} // namespace

ITMPlugin::OptionReturn Plugin::ShowOptionsDialog(void* hParent)
{
    HWND parent = (HWND)hParent;
    HINSTANCE hInst = GetModuleHandleW(nullptr);

    struct
    {
        DLGTEMPLATE tpl{};
        WORD menu = 0;
        WORD cls = 0;
        wchar_t title[16]{};
    } tmpl;
    tmpl.tpl.style = kDlgStyle;
    tmpl.tpl.cx = 440;
    tmpl.tpl.cy = 620;
    lstrcpynW(tmpl.title, L"外设电量显示", 16);

    HWND hDlg = CreateDialogIndirectParamW(hInst, &tmpl.tpl, parent, OptionDlgProc, (LPARAM)this);
    if (!hDlg)
        return OR_OPTION_UNCHANGED;

    // 当前显示器 DPI
    {
        UINT dpi = 0;
        if (HMODULE u32 = GetModuleHandleW(L"user32.dll"))
        {
            typedef UINT(WINAPI * PFN_GDFW)(HWND);
            if (auto p = (PFN_GDFW)GetProcAddress(u32, "GetDpiForWindow"))
                dpi = p(hDlg);
        }
        if (!dpi)
        {
            HDC dc = GetDC(nullptr);
            dpi = (UINT)GetDeviceCaps(dc, LOGPIXELSX);
            ReleaseDC(nullptr, dc);
        }
        g_dpi = dpi ? (int)dpi : 96;
    }

    // 按已保存的主题模式决定本次对话框的浅色 / 深色外观
    g_theme_mode = PluginConfig::Instance().Layout().theme_mode;
    g_theme_mode = (std::min)((std::max)(g_theme_mode, 0), 2);
    g_dark_ui = ResolveDarkUi(g_theme_mode);
    g_theme_pill_pos = (float)g_theme_mode;

    // Win11 圆角 + 标题栏/边框配色（旧系统失败自动忽略）
    ApplyUiTheme(hDlg, false);

    DlgBegin();

    // 字体：系统字体族 + 几档字号/字重
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    bool got_ncm = false;
    if (HMODULE u32 = GetModuleHandleW(L"user32.dll"))
    {
        typedef BOOL(WINAPI * PFN_SPIFD)(UINT, UINT, void*, UINT, UINT);
        if (auto p = (PFN_SPIFD)GetProcAddress(u32, "SystemParametersInfoForDpi"))
            got_ncm = p(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, (UINT)g_dpi) != FALSE;
    }
    if (!got_ncm)
        SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);

    // 界面字体优先用思源黑体（Noto Sans SC），字形更现代、字重层次清晰；
    // 没装时退回系统默认的微软雅黑 UI。
    const wchar_t* uiFace = FontFaceInstalled(L"Noto Sans SC") ? L"Noto Sans SC"
                                                              : L"Microsoft YaHei UI";
    auto makeFont = [&](int px, int weight) -> HFONT
    {
        LOGFONTW lf = ncm.lfMessageFont;
        lf.lfHeight = -S(px);
        lf.lfWeight = weight;
        lf.lfCharSet = DEFAULT_CHARSET;
        lf.lfOutPrecision = OUT_TT_PRECIS;
        lf.lfQuality = CLEARTYPE_QUALITY;
        wcscpy_s(lf.lfFaceName, uiFace);
        return CreateFontIndirectW(&lf);
    };
    g_font_base = makeFont(14, FW_NORMAL);
    g_font_small = makeFont(12, FW_NORMAL);
    g_font_section = makeFont(14, FW_MEDIUM);
    g_font_list = makeFont(15, FW_MEDIUM);
    g_font_name = makeFont(23, FW_SEMIBOLD);

    ComputeLayout(hDlg);
    const DlgLayout& L = g_lay;

    const int W = L.w, H = L.h;

    auto mk = [&](UINT id, const wchar_t* text, int x, int y, int w, int h, DWORD style) {
        HWND ctrl = CreateWindowExW(0, L"BUTTON", text,
                                    WS_CHILD | WS_VISIBLE | style,
                                    x, y, w, h, hDlg, (HMENU)(UINT_PTR)id, hInst, nullptr);
        if (ctrl)
        {
            SendMessageW(ctrl, WM_SETFONT, (WPARAM)g_font_base, TRUE);
            WNDPROC prev = (WNDPROC)SetWindowLongPtrW(ctrl, GWLP_WNDPROC, (LONG_PTR)BtnProc);
            if (!g_origBtnProc)
                g_origBtnProc = prev;
        }
        return ctrl;
    };
    auto mkEdit = [&](UINT id, int x, int y, int w, int h) {
        HWND ctrl = CreateWindowExW(0, L"EDIT", L"",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS |
                                        ES_AUTOHSCROLL,
                                    x, y, w, h, hDlg, (HMENU)(UINT_PTR)id, hInst, nullptr);
        if (ctrl)
        {
            SendMessageW(ctrl, WM_SETFONT, (WPARAM)g_font_base, TRUE);
            SendMessageW(ctrl, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                         MAKELPARAM(S(12), S(12)));
            // 不子类化 EDIT：文字/选区/光标/背景全部由原生控件绘制，彻底避免自绘闪烁。
        }
        return ctrl;
    };

    g_hTip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
                             WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                             0, 0, 0, 0, hDlg, nullptr, hInst, nullptr);
    if (g_hTip)
    {
        SendMessageW(g_hTip, WM_SETFONT, (WPARAM)g_font_base, FALSE);
        SendMessageW(g_hTip, TTM_SETMAXTIPWIDTH, 0, S(380));
        SendMessageW(g_hTip, TTM_SETDELAYTIME, TTDT_INITIAL, 400);
        SendMessageW(g_hTip, TTM_SETDELAYTIME, TTDT_RESHOW, 80);
    }
    auto addTip = [&](HWND ctl, const wchar_t* text) {
        if (!g_hTip || !ctl || !text)
            return;
        TOOLINFOW ti{};
        ti.cbSize = TTTOOLINFOW_V1_SIZE;
        ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        ti.hwnd = hDlg;
        ti.uId = (UINT_PTR)ctl;
        ti.lpszText = const_cast<LPWSTR>(text);
        SendMessageW(g_hTip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    };

    // 自绘液态玻璃标题栏右上角的关闭按钮（和背景连成一体，无系统标题栏外壳）
    if (HWND close_btn = mk(IDC_TITLE_CLOSE, L"", L.title_close_x, L.title_close_y,
                            L.title_close_w, L.title_close_h, BS_OWNERDRAW))
        addTip(close_btn, L"关闭窗口");

    // 左侧设备栏：自定义窗口类，整块先画到内存位图再一次性 BitBlt。
    // 不使用原生 LISTBOX / LBS_OWNERDRAWFIXED，鼠标扫过时没有系统列表的闪白。
    {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = DeviceListProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kDeviceListClass;
        RegisterClassExW(&wc); // 已注册时返回 0，类本身仍然可用
        CreateWindowExW(0, kDeviceListClass, L"设备列表", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                        L.list_x, L.list_y, L.list_w, L.list_h, hDlg,
                        (HMENU)(UINT_PTR)IDC_DEVLIST, hInst, nullptr);
        mk(IDC_UP, L"上移", L.list_x, L.reorder_y, L.reorder_w, L.reorder_h,
           BS_OWNERDRAW | WS_TABSTOP);
        mk(IDC_DOWN, L"下移", L.list_x + L.reorder_w + L.reorder_gap, L.reorder_y,
           L.reorder_w, L.reorder_h, BS_OWNERDRAW | WS_TABSTOP);
        if (HWND reset_order = mk(IDC_RESET_ORDER, L"恢复默认排序", L.list_x, L.reset_order_y,
                                  L.list_w, L.reset_order_h, BS_OWNERDRAW | WS_TABSTOP))
            addTip(reset_order,
                   L"把设备列表恢复为默认顺序，不影响勾选、名称和其他设置。");
    }

    // 右侧头部与页签
    {
        if (HWND rb = mk(IDC_RENAME, L"重命名", L.rename_x, L.rename_y, L.rename_w, L.rename_h,
                         BS_OWNERDRAW | WS_TABSTOP))
            addTip(rb, L"改的是任务栏上显示的型号名，双击左侧列表项也可以改名。");
        if (HWND okb = mk(IDC_RENAME_OK, L"确认", L.name_ok_x, L.rename_y, L.name_act_w,
                          L.rename_h, BS_OWNERDRAW | WS_TABSTOP))
        {
            ShowWindow(okb, SW_HIDE);
            addTip(okb, L"保存新的设备名。");
        }
        if (HWND cb = mk(IDC_RENAME_CANCEL, L"取消", L.name_cancel_x, L.rename_y, L.name_act_w,
                         L.rename_h, BS_OWNERDRAW | WS_TABSTOP))
        {
            ShowWindow(cb, SW_HIDE);
            addTip(cb, L"放弃改名，保留原设备名。");
        }
        // 分段导航：单个自绘控件，四周留出膨胀余量以便液态透镜能溢出轨道边缘。
        {
            static const wchar_t* kTabStripClass = L"PeripheralBatteryTabStrip";
            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            if (!GetClassInfoExW(hInst, kTabStripClass, &wc))
            {
                wc.style = CS_HREDRAW | CS_VREDRAW;
                wc.lpfnWndProc = TabStripWndProc;
                wc.hInstance = hInst;
                wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
                wc.lpszClassName = kTabStripClass;
                RegisterClassExW(&wc);
            }
            const int px = TabPadX(), py = TabPadY();
            HWND strip = CreateWindowExW(0, kTabStripClass, L"",
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                         L.tab_x - px, L.tab_y - py,
                                         L.tab_w + px * 2, L.tab_h + py * 2,
                                         hDlg, (HMENU)(UINT_PTR)IDC_TABSTRIP, hInst, nullptr);
            g_tab_strip = strip;
        }
        // 主题分段导航：跟随系统 / 浅色 / 深色
        {
            static const wchar_t* kThemeSegClass = L"PeripheralBattery.ThemeSeg";
            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            if (!GetClassInfoExW(hInst, kThemeSegClass, &wc))
            {
                wc.style = CS_HREDRAW | CS_VREDRAW;
                wc.lpfnWndProc = ThemeSegWndProc;
                wc.hInstance = hInst;
                wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
                wc.lpszClassName = kThemeSegClass;
                RegisterClassExW(&wc);
            }
        }
    }

    // 外观页：数值 2x2，每台设备一套，只显示当前设备的
    for (int i = 0; i < kNumFieldsCount; ++i)
    {
        const int col = i % 2, row = i / 2;
        for (int dev = 0; dev < kDeviceCount; ++dev)
        {
            HWND e = mkEdit(IDC_NUM0 + dev * kNumFieldsCount + i,
                            L.num_field_x[col] + L.field_inset,
                            L.num_field_y[row] + L.field_inset,
                            L.num_field_w - L.field_inset * 2,
                            L.field_h - L.field_inset * 2);
            addTip(e, kNumFields[i].tip);
        }
    }

    // 外观页：配色块（dev * 6 + slot）
    for (int r = 0; r < 2; ++r)
    {
        for (int k = 0; k < kColorRowsCount; ++k)
        {
            const int slot = k * 2 + r;
            for (int dev = 0; dev < kDeviceCount; ++dev)
            {
                HWND chip = mk(IDC_COLOR0 + dev * kColorCount + slot, L"",
                               L.color_chip_x[k], L.color_row_y[r], L.color_chip_w,
                               L.color_chip_h, BS_OWNERDRAW | WS_TABSTOP);
                addTip(chip, L"点击选择颜色");
            }
        }
    }

    // 外观页底部：本设备恢复默认 → 显示百分号开关 → 无数据文案
    mk(IDC_DEV_RESET, L"本设备恢复默认", L.devreset_x, L.devreset_y,
       L.devreset_w, L.devreset_h, BS_OWNERDRAW | WS_TABSTOP);
    for (int dev = 0; dev < kDeviceCount; ++dev)
    {
        HWND t = mk(IDC_SHOWPCT0 + dev, kShowPctLabel, L.showpct_x, L.showpct_y,
                    L.showpct_w, L.showpct_h, BS_OWNERDRAW | WS_TABSTOP);
        addTip(t, L"任务栏双行显示时生效，默认开启。只影响这一台设备。");
    }
    {
        for (int dev = 0; dev < kDeviceCount; ++dev)
        {
            HWND e = mkEdit(IDC_NOREAD0 + dev, L.noread_field_x + L.field_inset,
                            L.noread_field_y + L.field_inset,
                            L.noread_field_w - L.field_inset * 2,
                            L.noread_field_h - L.field_inset * 2);
            SendMessageW(e, EM_SETLIMITTEXT, (WPARAM)kNoReadMax, 0);
        }
    }

    // 刷新策略页
    for (int i = 0; i < kRefFieldsCount; ++i)
    {
        const int dev = kRefFields[i].dev;
        int idx = 0;
        for (int j = 0; j < i; ++j)
            if (kRefFields[j].dev == dev)
                ++idx;
        const int col = idx % 2, row = idx / 2;
        HWND e = mkEdit(IDC_REF0 + i,
                        L.ref_field_x[col] + L.field_inset,
                        L.ref_field_y[row] + L.field_inset,
                        L.ref_field_w - L.field_inset * 2,
                        L.field_h - L.field_inset * 2);
        addTip(e, kRefFields[i].tip);
    }

    // 板载配置页（K5 Ultra）：和左侧设备列表同款的自绘列表（3 套板载 + 1 个开关行）
    {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = BoardListProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kBoardListClass;
        RegisterClassExW(&wc); // 已注册时返回 0，类本身仍然可用
        CreateWindowExW(0, kBoardListClass, L"板载配置", WS_CHILD | WS_TABSTOP,
                        L.board_list_x, L.board_list_y, L.board_list_w, L.board_list_h, hDlg,
                        (HMENU)(UINT_PTR)IDC_BOARDLIST, hInst, nullptr);
    }

    // 底部全局布局
    for (int i = 0; i < kLayoutFieldsCount; ++i)
    {
        HWND e = mkEdit(IDC_LAY0 + i, L.g_ed_x[i] + L.field_inset,
                        L.g_field_y + L.field_inset, L.g_ed_w - L.field_inset * 2,
                        L.field_h - L.field_inset * 2);
        addTip(e, kLayoutFields[i].tip);
    }
    {
        HWND sep = mk(IDC_SHOW_SEP, kShowSepLabel, L.g_tog_x[0], L.g_tog_y,
                      L.g_tog_w[0], L.g_tog_h, BS_OWNERDRAW | WS_TABSTOP);
        addTip(sep, L"关闭后设备之间只保留间距，不画竖线。所有设备共用。");
        HWND dbl = mk(IDC_DBLCLICK_OPEN, kDblClickLabel, L.g_tog_x[1], L.g_tog_y,
                      L.g_tog_w[1], L.g_tog_h, BS_OWNERDRAW | WS_TABSTOP);
        addTip(dbl, L"开启后双击任务栏上的电量区域可直接打开本显示设置。");
        HWND theme = CreateWindowExW(0, L"PeripheralBattery.ThemeSeg", L"",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                     L.g_theme_x, L.g_theme_y, L.g_theme_w, L.g_theme_h,
                                     hDlg, (HMENU)(UINT_PTR)IDC_THEME_SEG, hInst, nullptr);
        g_theme_seg = theme;
        addTip(theme, L"设置界面外观：跟随系统会随 Windows 深色 / 浅色自动切换。");
        mk(IDC_RESET, L"全部恢复默认", L.g_reset_x, L.g_reset_y,
           L.g_reset_w, L.g_reset_h, BS_OWNERDRAW | WS_TABSTOP);
        addTip(GetDlgItem(hDlg, IDC_RESET),
               L"把所有设置（设备开关与顺序、名称、外观配色、刷新策略和全局布局）恢复为默认值。");
    }

    FillAdvancedFields(hDlg);

    g_cur_dev = DlgOrderAt(0);
    g_cur_tab = 0;
    g_board_ui_key_valid = false;
    g_board_ui_pending = -1;
    g_board_ui_pending_since = 0;
    g_switch_anims.clear();
    g_switch_drag_owner = nullptr;
    g_switch_drag_slot = -999;
    g_switch_anim_last = 0;
    g_hover_btn = nullptr;
    g_hover_row = -1;
    g_apply_feedback = false;
    g_tab_anim_active = false;
    g_tab_anim_settle = true;
    g_tab_anim_overshoot = false;
    g_tab_lens_active = false;
    g_tab_dragging = false;
    g_tab_pressed = false;
    g_tab_moved = false;
    g_tab_keyboard_focus = false;
    g_tab_hover = -1;
    g_tab_down_slot = -1;
    g_tab_pill_pos = 0.0f;
    g_tab_lens_swell = 0.0f;
    g_tab_pointer_x = 0.0f;
    g_theme_anim_active = false;
    g_theme_anim_settle = true;
    g_theme_anim_overshoot = false;
    g_theme_lens_active = false;
    g_theme_dragging = false;
    g_theme_pressed = false;
    g_theme_moved = false;
    g_theme_keyboard_focus = false;
    g_theme_hover = -1;
    g_theme_down_slot = -1;
    g_theme_pill_pos = (float)g_theme_mode;
    g_theme_lens_swell = 0.0f;
    g_theme_pointer_x = 0.0f;
    SyncDetailVisible(hDlg);
    RefreshDeviceList(hDlg);
    SetTimer(hDlg, kBoardPollTimer, 1000, nullptr);

    // 底部按钮
    mk(IDC_OK, L"确定", L.btn_ok_x, L.btn_y, L.btn_ok_w, L.btn_h,
       BS_OWNERDRAW | WS_TABSTOP);
    mk(IDC_APPLY, L"应用", L.btn_apply_x, L.btn_y, L.btn_apply_w, L.btn_h,
       BS_OWNERDRAW | WS_TABSTOP);
    mk(IDC_CANCEL, L"取消", L.btn_cancel_x, L.btn_y, L.btn_cancel_w, L.btn_h,
       BS_OWNERDRAW | WS_TABSTOP);

    m_option_changed = false;
    if (parent)
        EnableWindow(parent, FALSE);

    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    const int x = wa.left + ((wa.right - wa.left) - W) / 2;
    const int y = wa.top + ((wa.bottom - wa.top) - H) / 2;
    SetWindowPos(hDlg, nullptr, x, y, W, H, SWP_NOZORDER | SWP_SHOWWINDOW);
    InvalidateRect(hDlg, nullptr, TRUE);
    UpdateWindow(hDlg);

    MSG msg;
    int gm = -1;
    while ((gm = (int)GetMessageW(&msg, nullptr, 0, 0)) > 0)
    {
        if (!IsDialogMessageW(hDlg, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!IsWindow(hDlg))
            break;
    }
    if (IsWindow(hDlg))
        DestroyWindow(hDlg);

    if (parent)
    {
        EnableWindow(parent, TRUE);
        SetForegroundWindow(parent);
    }
    if (gm == 0)
        PostQuitMessage((int)msg.wParam);

    DeleteObject(g_font_base);
    DeleteObject(g_font_small);
    DeleteObject(g_font_section);
    DeleteObject(g_font_list);
    DeleteObject(g_font_name);
    g_font_base = g_font_small = g_font_section = g_font_list = nullptr;
    g_font_name = nullptr;
    return m_option_changed ? OR_OPTION_CHANGED : OR_OPTION_UNCHANGED;
}
