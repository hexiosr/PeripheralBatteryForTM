#include "Plugin.h"
#include "PluginConfig.h"
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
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
constexpr UINT_PTR kRenameBlurTimer = 1;
constexpr UINT_PTR kApplyFeedbackTimer = 2;
constexpr UINT kApplyFeedbackMs = 1600;
constexpr UINT IDC_DEVNAME = 590;
constexpr UINT IDC_OK = 700;
constexpr UINT IDC_CANCEL = 701;
constexpr UINT IDC_APPLY = 702;
constexpr UINT IDC_TAB_APP = 710;
constexpr UINT IDC_TAB_REF = 711;
constexpr UINT IDC_TAB_BOARD = 712;
constexpr int kBoardCount = 3;
constexpr UINT_PTR kBoardPollTimer = 3;

constexpr int kRefFieldsCount = 19;
constexpr UINT IDC_REF0 = 800;      // 800..818：刷新策略
constexpr UINT IDC_NUM0 = 880;      // 880..899：外观数值 dev*4 + i
constexpr UINT IDC_NOREAD0 = 910;   // 910..914：无数据时显示的文本
constexpr UINT IDC_SHOW_SEP = 916;
constexpr UINT IDC_DBLCLICK_OPEN = 917;
constexpr UINT IDC_DARK_UI = 918;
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
inline COLORREF InkColor() { return g_dark_ui ? RGB(255, 255, 255) : RGB(15, 23, 42); }
inline COLORREF Ink2Color() { return g_dark_ui ? RGB(255, 255, 255) : RGB(51, 65, 85); }
inline COLORREF MutedColor() { return g_dark_ui ? RGB(203, 213, 225) : RGB(100, 116, 139); }
inline COLORREF FaintColor() { return g_dark_ui ? RGB(148, 163, 184) : RGB(148, 163, 184); }
inline COLORREF AccentColor() { return g_dark_ui ? RGB(96, 165, 250) : RGB(37, 99, 235); }
inline COLORREF AccentDarkColor() { return g_dark_ui ? RGB(255, 255, 255) : RGB(29, 78, 216); }
inline COLORREF AccentSoftColor() { return g_dark_ui ? RGB(30, 58, 95) : RGB(234, 242, 255); }
inline COLORREF LineColor() { return g_dark_ui ? RGB(51, 65, 85) : RGB(226, 232, 240); }
inline COLORREF FieldBgColor() { return g_dark_ui ? RGB(18, 26, 44) : RGB(245, 249, 255); }
inline COLORREF InputBorderColor() { return g_dark_ui ? RGB(58, 75, 104) : RGB(213, 222, 235); }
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
#define kFieldBg FieldBgColor()
#define kInputBorder InputBorderColor()
#define kDialogBg DialogBgColor()
#define kWarm WarmColor()
constexpr DWORD kDlgStyle = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | WS_CLIPCHILDREN;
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

    // 三张主卡片
    int left_x = 0, left_y = 0, left_w = 0, left_h = 0, left_pad = 0;
    int right_x = 0, right_y = 0, right_w = 0, right_h = 0, right_pad = 0;
    int bottom_x = 0, bottom_y = 0, bottom_w = 0, bottom_h = 0, bottom_pad = 0;
    int content_x = 0, content_w = 0;

    // 左侧设备卡片
    int left_title_y = 0, left_sub_y = 0;
    int list_x = 0, list_y = 0, list_w = 0, list_h = 0, row_h = 0;
    int reorder_y = 0, reorder_h = 0, reorder_gap = 0, reorder_w = 0;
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
    int num_col_x[2] = {}, num_lbl_y[2] = {}, num_field_y[2] = {};
    int num_field_w = 0;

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
    int ref_x[2] = {}, ref_field_w = 0;
    int ref_lbl_y[8] = {}, ref_field_y[8] = {};
    int ref_callout_y = 0, ref_callout_h = 0;
    int ref_callout_pad = 0, ref_callout_icon = 0, ref_callout_text_x = 0;
    int ref_callout_text_w = 0, ref_callout_title_h = 0, ref_callout_body_h = 0;

    // 板载配置页（K5 Ultra）：标题/副标题由父窗口画，行交给自绘的板载列表子窗口
    int board_title_y = 0, board_sub_y = 0;
    int board_list_x = 0, board_list_y = 0, board_list_w = 0, board_list_h = 0;
    int board_slot_h = 0;

    // 底部全局布局
    int g_cap_x = 0, g_cap_w = 0;
    int g_lbl_x[2] = {}, g_lbl_w = 0, g_ed_x[2] = {}, g_ed_w = 0;
    int g_field_y = 0, g_field_h = 0;
    int g_tog_x[3] = {}, g_tog_w[3] = {}, g_tog_y = 0, g_tog_h = 0;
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
const wchar_t* const kDarkUiLabel = L"深色模式";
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

COLORREF g_chip_color[kChipCount] = {};
COLORREF g_cust_colors[16] = {};

WNDPROC g_origBtnProc = nullptr;
HWND g_hover_btn = nullptr;
int g_hover_row = -1;
HWND g_hTip = nullptr;
bool g_apply_feedback = false;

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
    const float r = size * 0.28f;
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

// ---- 分段页签：一整条圆角浅灰轨道 + 白色圆角滑块（选中）+ 柔和阴影 ----
// 每个页签按钮只画自己矩形内的部分（hDC 已按按钮裁剪），轨道宽度按当前
// 设备实际显示的页签数收缩，避免隐藏「板载配置」后右侧露出半截轨道。
// 注意：对话框是 WS_CLIPCHILDREN + 自绘按钮，系统默认按钮底色是灰色且父窗口
// 不会替子按钮擦背景，所以每个自绘控件都必须先把整个矩形清成所在位置的底色。
void DrawTabButton(HDC hdc, HWND ctl, const RECT& rc, int tab, bool on, bool hover, bool focus,
                   const wchar_t* caption)
{
    // 页签位于右侧白色卡片上；统一由 PaintControlBackdrop 按实际位置还原底图，
    // 不再手写 FillRect，圆角外不会露出按钮灰底或上一次的残留文字。
    PaintControlBackdrop(hdc, rc, ctl);
    const DlgLayout& L = g_lay;
    const int n = (g_cur_dev == 4) ? 3 : 2;

    // rc / hdc 都是按钮自身坐标：先换算按钮在对话框里的左上角，再把整条轨道的
    // 对话框坐标平移进来。每个按钮的 DC 会按自身矩形裁剪，三段自然拼成一条轨道。
    int bx = 0, by = 0;
    if (ctl)
    {
        RECT wr{};
        GetWindowRect(ctl, &wr);
        POINT pt{ wr.left, wr.top };
        MapWindowPoints(HWND_DESKTOP, GetParent(ctl), &pt, 1);
        bx = pt.x;
        by = pt.y;
    }
    const int track_x = L.tab_x - bx;
    const int track_y = L.tab_y - by;
    const int track_w = L.tab_btn_w * n;
    const int track_h = L.tab_h;

    if (GdiplusToken())
    {
        Gdiplus::Graphics g(hdc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);

        // 玻璃轨道：半透明渐变 + 顶部反光 + 亮边，叠在卡片上透出底色
        {
            Gdiplus::GraphicsPath tp;
            AddRoundRect(tp, Gdiplus::RectF((float)track_x, (float)track_y,
                                             (float)track_w, (float)track_h),
                         (float)S(11));
            Gdiplus::LinearGradientBrush tb(
                Gdiplus::RectF((float)track_x, (float)track_y, (float)track_w, (float)track_h),
                g_dark_ui ? Gdiplus::Color(104, 8, 14, 30) : Gdiplus::Color(98, 255, 255, 255),
                g_dark_ui ? Gdiplus::Color(72, 6, 10, 22) : Gdiplus::Color(58, 255, 255, 255), 90.0f);
            g.FillPath(&tb, &tp);
            g.SetClip(&tp);
            Gdiplus::LinearGradientBrush thl(
                Gdiplus::RectF((float)track_x, (float)track_y, (float)track_w,
                               (float)track_h * 0.45f),
                Gdiplus::Color(g_dark_ui ? 20 : 46, 255, 255, 255),
                Gdiplus::Color(0, 255, 255, 255), 90.0f);
            g.FillRectangle(&thl, (float)track_x, (float)track_y,
                            (float)track_w, (float)track_h * 0.45f);
            g.ResetClip();
        }
        Gdiplus::Pen edge(Gdiplus::Color(g_dark_ui ? 62 : 198, 255, 255, 255), 1.0f);
        StrokeRoundRect(g, (float)track_x + 0.5f, (float)track_y + 0.5f,
                        (float)track_w - 1.0f, (float)track_h - 1.0f, (float)S(11), edge);

        const int pad = L.tab_inset;
        const int px_i = rc.left + pad;
        const int py_i = rc.top + pad;
        const int pw_i = (rc.right - rc.left) - pad * 2;
        const int ph_i = (rc.bottom - rc.top) - pad * 2;
        if (on)
        {
            // 选中滑块：白玻璃渐变 + 下投影 + 亮边
            const float px = (float)px_i;
            const float py = (float)py_i;
            const float pw = (float)pw_i;
            const float ph = (float)ph_i;
            FillRoundRect(g, px, py + 1.6f, pw, ph, (float)S(8),
                          g_dark_ui ? Gdiplus::Color(38, 0, 0, 0) : Gdiplus::Color(24, 15, 23, 42));
            Gdiplus::GraphicsPath pill;
            AddRoundRect(pill, Gdiplus::RectF(px, py, pw, ph), (float)S(8));
            Gdiplus::LinearGradientBrush pb2(
                Gdiplus::RectF(px, py, pw, ph),
                g_dark_ui ? Gdiplus::Color(244, 62, 80, 122) : Gdiplus::Color(248, 255, 255, 255),
                g_dark_ui ? Gdiplus::Color(212, 44, 58, 94) : Gdiplus::Color(216, 255, 255, 255), 90.0f);
            g.FillPath(&pb2, &pill);
            Gdiplus::Pen pillEdge(Gdiplus::Color(g_dark_ui ? 132 : 238, 255, 255, 255), 1.2f);
            StrokeRoundRect(g, px + 0.5f, py + 0.5f, pw - 1.0f, ph - 1.0f, (float)S(8), pillEdge);
            Gdiplus::Pen pillInner(g_dark_ui ? Gdiplus::Color(42, 0, 0, 0)
                                             : Gdiplus::Color(24, 84, 120, 190), 1.0f);
            StrokeRoundRect(g, px + 1.3f, py + 1.3f, pw - 2.6f, ph - 2.6f,
                            (float)S(7), pillInner);
            if (focus)
            {
                Gdiplus::Pen fp(g_dark_ui ? Gdiplus::Color(120, 96, 165, 250)
                                          : Gdiplus::Color(70, 59, 130, 246), 1.0f);
                StrokeRoundRect(g, px + 1.5f, py + 1.5f, pw - 3.0f, ph - 3.0f, (float)S(7), fp);
            }
        }
        else if (hover)
        {
            // 悬停：在轨道上浮一层很淡的白
            FillRoundRect(g, (float)px_i, (float)py_i, (float)pw_i, (float)ph_i,
                          (float)S(8), Gdiplus::Color(g_dark_ui ? 38 : 126, 255, 255, 255));
        }
    }

    // 页签字重和颜色保持统一，选中态只靠白色滑块区分，不再加粗或加深文字。
    DrawTextIn(hdc, g_font_base, kInk2,
               rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
               caption, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

void DrawSwitch(HDC dc, int x, int y, int w, int h, bool on)
{
    if (!GdiplusToken())
        return;
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);

    // 轨道做纵向渐变 + 顶部玻璃反光；关闭态用中性冷灰，不再偏蓝。
    Gdiplus::RectF track((float)x, (float)y, (float)w, (float)h);
    const bool dk = g_dark_ui;
    Gdiplus::LinearGradientBrush track_brush(
        track,
        Gp(on ? RGB(80, 164, 255) : (dk ? RGB(66, 78, 100) : RGB(228, 235, 245))),
        Gp(on ? RGB(20, 104, 240) : (dk ? RGB(44, 54, 74) : RGB(199, 211, 227))), 90.0f);
    Gdiplus::GraphicsPath track_path;
    AddRoundRect(track_path, track, (float)h * 0.5f);
    g.FillPath(&track_brush, &track_path);
    g.SetClip(&track_path);
    Gdiplus::LinearGradientBrush track_hl(
        Gdiplus::RectF((float)x, (float)y, (float)w, (float)h * 0.55f),
        Gdiplus::Color(on ? (dk ? 96 : 118) : (dk ? 52 : 95), 255, 255, 255),
        Gdiplus::Color(0, 255, 255, 255), 90.0f);
    g.FillRectangle(&track_hl, (float)x, (float)y, (float)w, (float)h * 0.55f);
    Gdiplus::LinearGradientBrush track_shade(
        Gdiplus::RectF((float)x, (float)y + (float)h * 0.74f, (float)w, (float)h * 0.26f),
        Gdiplus::Color(0, 15, 23, 42), Gdiplus::Color(on ? 34 : 20, dk ? 0 : 15, dk ? 0 : 23, dk ? 0 : 42), 90.0f);
    g.FillRectangle(&track_shade, (float)x, (float)y + (float)h * 0.74f,
                    (float)w, (float)h * 0.26f);
    g.ResetClip();
    Gdiplus::Pen track_edge(dk ? Gdiplus::Color(on ? 76 : 48, 255, 255, 255)
                               : Gdiplus::Color(on ? 44 : 30, 15, 23, 42), 1.0f);
    g.DrawPath(&track_edge, &track_path);

    // 滑块：带轻微纵向渐变和柔和投影的玻璃球
    const float d = (float)h - 6.0f;
    const float kx = on ? (float)(x + w) - d - 3.0f : (float)x + 3.0f;
    const float ky = (float)y + 3.0f;
    Gdiplus::SolidBrush shadow(dk ? Gdiplus::Color(64, 0, 0, 0) : Gdiplus::Color(38, 15, 23, 42));
    g.FillEllipse(&shadow, kx, ky + 0.9f, d, d);
    Gdiplus::LinearGradientBrush knob(Gdiplus::RectF(kx, ky, d, d),
                                      dk ? Gdiplus::Color(255, 250, 252, 255) : Gdiplus::Color(255, 255, 255, 255),
                                      dk ? Gdiplus::Color(255, 206, 216, 235) : Gdiplus::Color(255, 241, 246, 253), 90.0f);
    g.FillEllipse(&knob, kx, ky, d, d);
    Gdiplus::Pen knob_edge(dk ? Gdiplus::Color(56, 0, 0, 0) : Gdiplus::Color(26, 15, 23, 42), 1.0f);
    g.DrawEllipse(&knob_edge, kx + 0.5f, ky + 0.5f, d - 1.0f, d - 1.0f);
}


// 输入框：圆角玻璃面板底色与内嵌 EDIT 的背景保持一致，避免 EDIT 在内部留下矩形底色块；
// 只靠圆角描边、顶部细高光和聚焦蓝边表现玻璃质感。
void DrawFieldBox(HDC dc, int x, int y, int w, int h, bool focused)
{
    if (!GdiplusToken())
        return;
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    const float radius = (float)S(12);
    {
        Gdiplus::GraphicsPath fp;
        AddRoundRect(fp, Gdiplus::RectF((float)x, (float)y, (float)w, (float)h), radius);
        Gdiplus::SolidBrush fill(Gp(kFieldBg));
        g.FillPath(&fill, &fp);
    }
    if (focused)
    {
        Gdiplus::Pen glow(g_dark_ui ? Gdiplus::Color(76, 96, 165, 250)
                                    : Gdiplus::Color(58, 59, 130, 246), 3.0f);
        StrokeRoundRect(g, (float)x + 1.2f, (float)y + 1.2f,
                        (float)w - 2.4f, (float)h - 2.4f, radius - 0.7f, glow);
    }
    Gdiplus::Pen pen(focused ? Gp(kAccent) : Gp(kInputBorder), focused ? 1.5f : 1.0f);
    StrokeRoundRect(g, (float)x + 0.5f, (float)y + 0.5f,
                    (float)w - 1.0f, (float)h - 1.0f, radius, pen);
    // 内侧微光只贴着描边，不进入 EDIT 区域，避免出现「框中框」。
    Gdiplus::Pen gloss(g_dark_ui ? Gdiplus::Color(30, 255, 255, 255)
                                 : Gdiplus::Color(120, 255, 255, 255), 1.0f);
    StrokeRoundRect(g, (float)x + 1.6f, (float)y + 1.6f,
                    (float)w - 3.2f, (float)h - 3.2f, radius - 1.0f, gloss);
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
    COLORREF soft = RGB(234, 242, 255), strong = kAccent;
    strong = DeviceStyleFor(dev, soft);
    if (!GdiplusToken())
        return;
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    DrawGlassTile(g, (float)x, (float)y, (float)size, soft, strong);
    const COLORREF icon_color = g_dark_ui ? MixColor(strong, RGB(255, 255, 255), 0.52f) : strong;
    const COLORREF cut_color = g_dark_ui ? MixColor(RGB(12, 18, 34), strong, 0.32f) : soft;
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
    L.field_h = S(compact ? 28 : 29);
    // 圆角为 12px、描边 1.5px：内嵌 5px 才能让子 EDIT 的方角完全
    // 落在圆角内，不会在左上角盖掉一小段描边（看起来像白色缺口）。
    L.field_inset = S(5);
    L.bottom_pad = S(compact ? 12 : 16);

    // 先算出底部全局布局行需要的宽度，必要时把窗口加宽。
    const int g_cap_w = MeasureText(hdc, g_font_section, L"全局布局");
    const int g_lbl_w = Max2(MeasureText(hdc, g_font_base, kLayoutFields[0].label),
                             MeasureText(hdc, g_font_base, kLayoutFields[1].label));
    const int g_ed_w = Max2(S(48), MeasureText(hdc, g_font_base, L"86400") + S(18));
    const int g_tog_w0 = MeasureText(hdc, g_font_base, kShowSepLabel) + S(10) + S(36);
    const int g_tog_w1 = MeasureText(hdc, g_font_base, kDblClickLabel) + S(10) + S(36);
    const int g_tog_w2 = MeasureText(hdc, g_font_base, kDarkUiLabel) + S(10) + S(36);
    const int g_reset_w = Max2(S(96), MeasureText(hdc, g_font_base, L"全部恢复默认") + S(24));
    // 底部全局布局行：标题 + 两组数值 + 三个开关共 6 组，等间距铺满整张卡片
    const int g_gap_min = S(compact ? 12 : 16);
    const int g_need = 2 * L.bottom_pad + g_cap_w +
                       (g_lbl_w + S(6) + g_ed_w) * 2 + g_tog_w0 + g_tog_w1 + g_tog_w2 +
                       5 * g_gap_min;
    const int bottom_need = g_need;
    const int left_pad = S(compact ? 18 : 20);
    int max_list_name = 0;
    for (int i = 0; i < kDeviceCount; ++i)
        max_list_name = Max2(max_list_name, MeasureText(hdc, g_font_list, kDefaultDeviceNames[i]));
    // 34px 图标 + 间距 + 名字 + 右侧 36px Switch，再留一点余量
    const int left_w = Max2(S(compact ? 240 : 270),
                            max_list_name + S(113) + left_pad * 2);
    L.w = Max2(S(compact ? 760 : 810), bottom_need + 2 * L.margin);

    // 标题栏已经显示“外设电量显示”，窗口内不再重复做一块品牌头图。
    const int cards_top = L.margin;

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
    L.tab_inset = S(3);
    L.tab_btn_y = L.tab_y;
    L.tab_btn_h = L.tab_h;
    L.tab_btn_w = L.tab_w / 3;
    L.tab_btn_x[0] = L.tab_x;
    L.tab_btn_x[1] = L.tab_btn_x[0] + L.tab_btn_w;
    L.tab_btn_x[2] = L.tab_btn_x[1] + L.tab_btn_w;
    L.body_y = L.tab_y + L.tab_h + S(compact ? 12 : 16);

    const int card_pad = S(compact ? 8 : 10);
    const int col_gap = S(compact ? 10 : 14);
    const int row_gap = S(compact ? 6 : 8);
    const int lbl_gap = S(4);
    const int sec_gap = S(compact ? 8 : 12);

    // ---- 外观页：阈值/尺寸 ----
    int y = L.body_y;
    L.sec1_title_y = y;
    y += thSection + S(6);
    L.sec1_card_y = y;
    // 阈值/尺寸只需要放两三位数字，不让输入框横向铺满半张卡片。
    L.num_field_w = Min2((L.content_w - card_pad * 2 - col_gap) / 2, S(150));
    L.num_col_x[0] = L.content_x + card_pad;
    L.num_col_x[1] = L.num_col_x[0] + L.num_field_w + col_gap;
    L.num_lbl_y[0] = y + card_pad;
    L.num_field_y[0] = L.num_lbl_y[0] + thSmall + lbl_gap;
    L.num_lbl_y[1] = L.num_field_y[0] + L.field_h + row_gap;
    L.num_field_y[1] = L.num_lbl_y[1] + thSmall + lbl_gap;
    L.sec1_card_h = L.num_field_y[1] + L.field_h + card_pad - L.sec1_card_y;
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
    L.ref_field_w = (L.content_w - card_pad * 2 - col_gap) / 2;
    L.ref_x[0] = L.content_x + card_pad;
    L.ref_x[1] = L.ref_x[0] + L.ref_field_w + col_gap;
    int max_rows = 1;
    for (int d = 0; d < kDeviceCount; ++d)
    {
        int n = 0;
        for (int i = 0; i < kRefFieldsCount; ++i)
            if (kRefFields[i].dev == d)
                ++n;
        max_rows = Max2(max_rows, (n + 1) / 2);
    }
    const int ref_row_gap = S(compact ? 8 : 10);
    const int ref_row_h = thSmall + lbl_gap + L.field_h;
    for (int r = 0; r < max_rows; ++r)
    {
        L.ref_lbl_y[r] = ry + card_pad + r * (ref_row_h + ref_row_gap);
        L.ref_field_y[r] = L.ref_lbl_y[r] + thSmall + lbl_gap;
    }
    L.ref_card_h = L.ref_lbl_y[max_rows - 1] + ref_row_h + card_pad - ry;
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
    L.hint_h = thSmall * 2 + S(2);
    L.hint_y = L.left_y + L.left_h - L.left_pad - L.hint_h;
    L.reorder_y = L.hint_y - S(10) - L.reorder_h;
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
        L.reorder_y = L.hint_y - S(10) - L.reorder_h;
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
    L.g_cap_x = L.bottom_x + L.bottom_pad;
    L.g_cap_w = g_cap_w;
    L.g_lbl_w = g_lbl_w;
    L.g_ed_w = g_ed_w;
    // 6 组内容在卡片内左右留白相等、相邻间距相等（把多余宽度均分到 5 个间隙）
    const int g_field_w = g_lbl_w + S(6) + g_ed_w;
    const int g_total = g_cap_w + g_field_w * kLayoutFieldsCount + g_tog_w0 + g_tog_w1 + g_tog_w2;
    const int g_inner = L.bottom_w - 2 * L.bottom_pad;
    int g_gap = (g_inner - g_total) / 5;
    if (g_gap < g_gap_min)
        g_gap = g_gap_min;
    L.g_tog_w[0] = g_tog_w0;
    L.g_tog_w[1] = g_tog_w1;
    L.g_tog_w[2] = g_tog_w2;
    L.g_tog_h = Max2(L.field_h, S(24));
    L.g_tog_y = L.bottom_y + (L.bottom_h - L.g_tog_h) / 2;
    int gx = L.g_cap_x + g_cap_w + g_gap;
    for (int i = 0; i < kLayoutFieldsCount; ++i)
    {
        L.g_lbl_x[i] = gx;
        L.g_ed_x[i] = gx + g_lbl_w + S(6);
        gx = L.g_ed_x[i] + g_ed_w + g_gap;
    }
    L.g_tog_x[0] = gx;
    L.g_tog_x[1] = gx + g_tog_w0 + g_gap;
    L.g_tog_x[2] = gx + g_tog_w0 + g_tog_w1 + 2 * g_gap;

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
    RECT wnd{ 0, 0, g_lay.w, g_lay.h };
    AdjustWindowRectEx(&wnd, kDlgStyle, FALSE, 0);
    if (wnd.bottom - wnd.top > wa.bottom - wa.top - S(8))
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
    return g_lay.ref_field_y[rows - 1] + g_lay.field_h + top_pad - g_lay.ref_card_y;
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
        DrawSwitch(dc, sr.left, sr.top, sr.right - sr.left, sr.bottom - sr.top, on);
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
                // 双击切换开关与设备是否在线无关，始终可以拨动。
                g_board_dblclick_cycle = !g_board_dblclick_cycle;
                InvalidateBoardRow(hwnd, row);
                return 0;
            }
            if (!BoardAvailable())
                return 0;
            RECT sr{};
            BoardSwitchRect(hwnd, row, sr);
            if (PtInRect(&sr, pt))
            {
                // 和以前一样：行内其它位置不切换，只有右侧 Switch 是热区。
                RunBoardSwitch(row);
                InvalidateRect(hwnd, nullptr, FALSE);
                InvalidateRect(hDlg, nullptr, FALSE);
            }
            return 0;
        }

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

        for (int i = 0; i < kNumFieldsCount; ++i)
        {
            const int col = i % 2, row = i / 2;
            DrawTextIn(dc, g_font_small, kMuted, L.num_col_x[col], L.num_lbl_y[row],
                       L.num_field_w, S(20), kNumFields[i].label,
                       DT_LEFT | DT_TOP | DT_SINGLELINE);
            DrawFieldBox(dc, L.num_col_x[col], L.num_field_y[row], L.num_field_w, L.field_h,
                         fieldFocused(IDC_NUM0 + g_cur_dev * kNumFieldsCount + i));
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

        for (int i = 0; i < kRefFieldsCount; ++i)
        {
            if (kRefFields[i].dev != g_cur_dev)
                continue;
            int idx = 0;
            for (int j = 0; j < i; ++j)
                if (kRefFields[j].dev == g_cur_dev)
                    ++idx;
            const int col = idx % 2, row = idx / 2;
            std::wstring label = std::wstring(kRefFields[i].label) + L"（秒）";
            DrawTextIn(dc, g_font_small, kMuted, L.ref_x[col], L.ref_lbl_y[row],
                       L.ref_field_w, S(20), label.c_str(),
                       DT_LEFT | DT_TOP | DT_SINGLELINE);
            DrawFieldBox(dc, L.ref_x[col], L.ref_field_y[row], L.ref_field_w, L.field_h,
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
    DrawTextIn(dc, g_font_section, kInk, L.g_cap_x, L.bottom_y, L.g_cap_w, L.bottom_h,
               L"全局布局", DT_LEFT | DT_VCENTER | DT_SINGLELINE);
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
    SetToggleState(GetDlgItem(hDlg, IDC_DARK_UI), lay.dark_ui);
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
    const int label_h = S(20);
    if (g_cur_tab == 0)
    {
        for (int i = 0; i < kNumFieldsCount; ++i)
        {
            const int col = i % 2, row = i / 2;
            RECT rc{ L.num_col_x[col], L.num_lbl_y[row],
                     L.num_col_x[col] + L.num_field_w, L.num_lbl_y[row] + label_h };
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
                     L.ref_x[col] + L.ref_field_w, L.ref_lbl_y[row] + label_h };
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

// 按当前设备 + 当前页签显示/隐藏子控件；所有标签由父窗口按 g_cur_dev / g_cur_tab 绘制。
void SyncDetailVisible(HWND hDlg)
{
    if (g_cur_tab == 2 && g_cur_dev != 4)
        g_cur_tab = 0;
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
    show(IDC_TAB_BOARD, g_cur_dev == 4);
    show(IDC_DEV_RESET, appearance);
    InvalidateRect(GetDlgItem(hDlg, IDC_TAB_APP), nullptr, FALSE);
    InvalidateRect(GetDlgItem(hDlg, IDC_TAB_REF), nullptr, FALSE);
    InvalidateRect(GetDlgItem(hDlg, IDC_TAB_BOARD), nullptr, FALSE);
    InvalidateRect(hDlg, nullptr, FALSE);
    RefreshLabelTips(hDlg);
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
    lay.dark_ui = GetToggle(hDlg, IDC_DARK_UI);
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

void SetRenameChrome(HWND hDlg, bool on)
{
    ShowWindow(GetDlgItem(hDlg, IDC_RENAME), on ? SW_HIDE : SW_SHOWNA);
    ShowWindow(GetDlgItem(hDlg, IDC_RENAME_OK), on ? SW_SHOWNA : SW_HIDE);
    ShowWindow(GetDlgItem(hDlg, IDC_RENAME_CANCEL), on ? SW_SHOWNA : SW_HIDE);
    InvalidateRect(GetDlgItem(hDlg, IDC_RENAME), nullptr, FALSE);
    InvalidateRect(GetDlgItem(hDlg, IDC_RENAME_OK), nullptr, FALSE);
    InvalidateRect(GetDlgItem(hDlg, IDC_RENAME_CANCEL), nullptr, FALSE);
    InvalidateRect(hDlg, nullptr, TRUE);
}

void EndRename(HWND hDlg, bool keep)
{
    if (!g_name_edit)
        return;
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
    SetRenameChrome(hDlg, false);

    HWND hList = GetDlgItem(hDlg, IDC_DEVLIST);
    RefreshDeviceList(hDlg);
    if (hList)
    {
        SetFocus(hList);
    }
    if (HWND bl = GetDlgItem(hDlg, IDC_BOARDLIST))
        InvalidateRect(bl, nullptr, FALSE); // 名称联动：板载页的开关文案跟着改
    InvalidateRect(hDlg, nullptr, TRUE);
}

void BeginRename(HWND hDlg)
{
    if (g_name_edit)
        return;
    if (g_cur_dev < 0 || g_cur_dev >= kDeviceCount)
        return;

    g_rename_dev = g_cur_dev;
    g_name_edit = CreateWindowExW(0, L"EDIT", g_dlg_names[g_cur_dev].c_str(),
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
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
    SendMessageW(g_name_edit, EM_SETSEL, 0, -1);

    SetRenameChrome(hDlg, true);
    SetFocus(g_name_edit);
    InvalidateRect(hDlg, nullptr, TRUE);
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
    case WM_MOUSEMOVE:
        if (g_hover_btn != hwnd)
        {
            g_hover_btn = hwnd;
            InvalidateRect(hwnd, nullptr, FALSE);
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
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
    return id == IDC_SHOW_SEP || id == IDC_DBLCLICK_OPEN || id == IDC_DARK_UI ||
           (id >= IDC_SHOWPCT0 && id < IDC_SHOWPCT0 + (UINT)kDeviceCount);
}

void ToggleOwnerButton(HWND hwnd)
{
    SetToggleState(hwnd, !ToggleState(hwnd));
    if (GetDlgCtrlID(hwnd) == IDC_DARK_UI)
    {
        // 深浅色开关即时预览：只改当前对话框主题，点「应用/确定」才写入配置，取消则丢弃。
        g_dark_ui = ToggleState(hwnd);
        ApplyUiTheme(GetParent(hwnd));
    }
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

        if (GdiplusToken())
        {
            Gdiplus::Graphics g(dc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            if (sel)
            {
                FillRoundRect(g, (float)rc.left, (float)rc.top,
                              (float)(rc.right - rc.left), (float)row_h,
                              (float)S(11), g_dark_ui ? Gdiplus::Color(52, 255, 255, 255)
                                                      : Gdiplus::Color(162, 255, 255, 255));
                Gdiplus::Pen p(g_dark_ui ? Gdiplus::Color(96, 255, 255, 255)
                                         : Gdiplus::Color(230, 255, 255, 255), 1.2f);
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

        const int tile = S(34);
        DrawDeviceTile(dc, rc.left + S(9), rc.top + (row_h - tile) / 2, tile, dev);

        RECT sr{};
        DeviceListSwitchRect(hwnd, row, sr);
        const int text_x = rc.left + S(9) + tile + S(10);
        const int text_w = sr.left - S(10) - text_x;
        DrawTextIn(dc, g_font_list, kInk, text_x, rc.top, text_w, row_h,
                   g_dlg_names[dev].c_str(),
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        DrawSwitch(dc, sr.left, sr.top, sr.right - sr.left, sr.bottom - sr.top,
                   self->DlgShowFor(dev));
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
                self->DlgToggle(dev);
                InvalidateDeviceRow(hwnd, row);
                InvalidateDeviceHint(hwnd);
            }
            else
            {
                SelectDevice(hDlg, dev);
            }
            return 0;
        }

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
                // 快速连点的第二下系统会发 WM_LBUTTONDBLCLK；它也是一次独立点击，
                // 必须立即再次切换，不能丢掉。
                self->DlgToggle(self->DlgOrderAt(row));
                InvalidateDeviceRow(hwnd, row);
                InvalidateDeviceHint(hwnd);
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

HBRUSH FieldBgBrush()
{
    static HBRUSH light = CreateSolidBrush(RGB(245, 249, 255));
    static HBRUSH dark = CreateSolidBrush(RGB(18, 26, 44));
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
            COLORREF caption = g_dark_ui ? RGB(12, 18, 34) : RGB(238, 245, 255);
            COLORREF captionText = kInk;
            COLORREF borderColor = g_dark_ui ? RGB(46, 60, 90) : RGB(226, 232, 240);
            pDSA(hDlg, 35, &caption, sizeof(caption));
            pDSA(hDlg, 36, &captionText, sizeof(captionText));
            pDSA(hDlg, 34, &borderColor, sizeof(borderColor));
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
            if (inside(L.num_col_x[col], L.num_field_y[row], L.num_field_w, L.field_h))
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
            if (inside(L.ref_x[col], L.ref_field_y[row], L.ref_field_w, L.field_h))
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
    if (g_dark_ui)
    {
        g_dark_ui = false;
        ApplyUiTheme(hDlg);
    }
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
            const UINT id = FieldAtPoint(pt);
            HWND target = id ? GetDlgItem(hwnd, id) : hwnd;
            if (target && GetFocus() != target)
                SetFocus(target);
            if (target && target != g_name_edit && target != hwnd)
                SendMessageW(target, EM_SETSEL, 0, -1);
            return TRUE;
        }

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
            HWND e = (HWND)lp;
            if (e == g_name_edit)
            {
                SetTextColor(hdc, kInk);
                SetBkColor(hdc, g_dark_ui ? RGB(16, 22, 38) : RGB(255, 255, 255));
                return (LRESULT)WhiteBrush();
            }
            SetTextColor(hdc, kInk);
            SetBkColor(hdc, kFieldBg);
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
        g_apply_feedback = false;
        g_name_edit = nullptr;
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
                    FillRoundRect(g, (float)rc.left, (float)rc.top,
                                  (float)(rc.right - rc.left), (float)(rc.bottom - rc.top),
                                  (float)S(9), Gp(c));
                    {
                        // 色块玻璃高光
                        Gdiplus::GraphicsPath cp;
                        AddRoundRect(cp, Gdiplus::RectF((float)rc.left, (float)rc.top,
                                                        (float)(rc.right - rc.left),
                                                        (float)(rc.bottom - rc.top)),
                                     (float)S(9));
                        g.SetClip(&cp);
                        Gdiplus::LinearGradientBrush chl(
                            Gdiplus::RectF((float)rc.left, (float)rc.top,
                                           (float)(rc.right - rc.left),
                                           (float)(rc.bottom - rc.top) * 0.5f),
                            Gdiplus::Color(85, 255, 255, 255),
                            Gdiplus::Color(0, 255, 255, 255), 90.0f);
                        g.FillRectangle(&chl, (float)rc.left, (float)rc.top,
                                        (float)(rc.right - rc.left),
                                        (float)(rc.bottom - rc.top) * 0.5f);
                        g.ResetClip();
                    }
                    // 悬停只略微加深中性描边，不再铺一圈醒目的蓝色焦点框。
                    Gdiplus::Pen border(g_dark_ui
                                            ? Gdiplus::Color(hover ? 126 : 70, 255, 255, 255)
                                            : Gdiplus::Color(hover ? 75 : 40, 15, 23, 42),
                                        hover ? 1.5f : 1.0f);
                    StrokeRoundRect(g, (float)rc.left + 1.0f, (float)rc.top + 1.0f,
                                    (float)(rc.right - rc.left) - 2.0f,
                                    (float)(rc.bottom - rc.top) - 2.0f, (float)S(8), border);
                }
                wchar_t buf[8]{};
                swprintf(buf, 8, L"%02X%02X%02X", GetRValue(c), GetGValue(c), GetBValue(c));
                DrawTextIn(hdc, g_font_section, ChipTextColor(c), rc.left, rc.top,
                           rc.right - rc.left, rc.bottom - rc.top, buf,
                           DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                return TRUE;
            }

            // ---- 页签：分段控件样式（圆角轨道 + 白色滑块 + 淡阴影） ----
            if (dis->CtlID == IDC_TAB_APP || dis->CtlID == IDC_TAB_REF ||
                dis->CtlID == IDC_TAB_BOARD)
            {
                const int tab = (dis->CtlID == IDC_TAB_APP) ? 0
                                : (dis->CtlID == IDC_TAB_REF) ? 1 : 2;
                const bool on = (g_cur_tab == tab);
                const bool hover = (g_hover_btn == dis->hwndItem) && !on;
                const bool focus = (GetFocus() == dis->hwndItem);
                wchar_t caption[32]{};
                GetWindowTextW(dis->hwndItem, caption, 32);
                DrawTabButton(dis->hDC, dis->hwndItem, dis->rcItem, tab, on, hover, focus, caption);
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
                DrawSwitch(hdc, sx, rc.top + (rc.bottom - rc.top - sh) / 2, sw, sh, on);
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

                COLORREF txt;
                const bool dk = g_dark_ui;
                Gdiplus::Color gtop, gbot, gborder, gglow(0, 0, 0, 0);
                if (disabled)
                {
                    if (dk)
                    {
                        gtop = Gdiplus::Color(56, 255, 255, 255);
                        gbot = Gdiplus::Color(30, 255, 255, 255);
                        gborder = Gdiplus::Color(48, 255, 255, 255);
                    }
                    else
                    {
                        gtop = Gdiplus::Color(118, 255, 255, 255);
                        gbot = Gdiplus::Color(68, 240, 246, 253);
                        gborder = Gdiplus::Color(155, 255, 255, 255);
                    }
                    txt = dk ? kFaint : RGB(148, 163, 184);
                }
                else if (primary)
                {
                    // 主按钮：高光蓝玻璃胶囊，顶部亮蓝 → 底部深蓝，带柔和蓝色投影
                    gtop = pressed ? Gdiplus::Color(255, 42, 94, 210)
                                   : (hover ? Gdiplus::Color(255, 104, 176, 255)
                                            : Gdiplus::Color(255, 74, 160, 255));
                    gbot = pressed ? Gdiplus::Color(255, 24, 82, 218)
                                   : (hover ? Gdiplus::Color(255, 34, 116, 245)
                                            : Gdiplus::Color(255, 20, 102, 236));
                    gborder = Gdiplus::Color(170, 255, 255, 255);
                    gglow = Gdiplus::Color(58, 30, 96, 235);
                    txt = RGB(255, 255, 255);
                }
                else if (accentSoft)
                {
                    if (g_apply_feedback)
                    {
                        if (dk)
                        {
                            gtop = hover ? Gdiplus::Color(215, 40, 140, 92)
                                         : Gdiplus::Color(200, 34, 126, 82);
                            gbot = pressed ? Gdiplus::Color(184, 24, 100, 64)
                                           : Gdiplus::Color(172, 26, 104, 66);
                            gborder = Gdiplus::Color(112, 255, 255, 255);
                            txt = RGB(134, 239, 172);
                        }
                        else
                        {
                            gtop = hover ? Gdiplus::Color(236, 244, 255, 242)
                                         : Gdiplus::Color(220, 232, 253, 236);
                            gbot = pressed ? Gdiplus::Color(215, 160, 232, 192)
                                           : Gdiplus::Color(188, 187, 238, 206);
                            gborder = Gdiplus::Color(235, 255, 255, 255);
                            txt = RGB(21, 128, 61);
                        }
                    }
                    else
                    {
                        if (dk)
                        {
                            gtop = pressed ? Gdiplus::Color(184, 40, 92, 180)
                                           : (hover ? Gdiplus::Color(210, 58, 124, 224)
                                                    : Gdiplus::Color(176, 42, 100, 200));
                            gbot = pressed ? Gdiplus::Color(160, 28, 68, 150)
                                           : (hover ? Gdiplus::Color(190, 44, 104, 194)
                                                    : Gdiplus::Color(146, 32, 80, 168));
                            gborder = Gdiplus::Color(118, 180, 210, 255);
                        }
                        else
                        {
                            gtop = pressed ? Gdiplus::Color(205, 197, 223, 252)
                                           : (hover ? Gdiplus::Color(214, 242, 250, 255)
                                                    : Gdiplus::Color(190, 235, 246, 255));
                            gbot = pressed ? Gdiplus::Color(200, 170, 208, 245)
                                           : (hover ? Gdiplus::Color(182, 222, 240, 255)
                                                    : Gdiplus::Color(145, 210, 232, 255));
                            gborder = Gdiplus::Color(238, 255, 255, 255);
                        }
                        gglow = Gdiplus::Color(34, 59, 130, 246);
                        txt = kAccentDark;
                    }
                }
                else
                {
                    // 次要按钮：清晰的中性白玻璃胶囊，靠高光边和投影浮起，不偏蓝也不发灰。
                    if (dk)
                    {
                        gtop = pressed ? Gdiplus::Color(184, 34, 46, 74)
                                       : (hover ? Gdiplus::Color(222, 62, 78, 112)
                                                : Gdiplus::Color(188, 50, 66, 98));
                        gbot = pressed ? Gdiplus::Color(162, 24, 34, 58)
                                       : (hover ? Gdiplus::Color(190, 46, 60, 92)
                                                : Gdiplus::Color(154, 36, 48, 78));
                        gborder = Gdiplus::Color(112, 255, 255, 255);
                    }
                    else
                    {
                        gtop = pressed ? Gdiplus::Color(186, 226, 235, 246)
                                       : (hover ? Gdiplus::Color(224, 255, 255, 255)
                                                : Gdiplus::Color(176, 255, 255, 255));
                        gbot = pressed ? Gdiplus::Color(160, 200, 216, 238)
                                       : (hover ? Gdiplus::Color(164, 246, 250, 255)
                                                : Gdiplus::Color(112, 242, 247, 255));
                        gborder = Gdiplus::Color(242, 255, 255, 255);
                    }
                    txt = kInk2;
                }

                if (GdiplusToken())
                {
                    Gdiplus::Graphics g(hdc);
                    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
                    const float bx = (float)rc.left;
                    const float by = (float)rc.top;
                    const float bw = (float)(rc.right - rc.left);
                    const float bh = (float)(rc.bottom - rc.top);
                    const float br = bh * 0.5f; // 胶囊圆角

                    if (primary && !disabled)
                    {
                        FillRoundRect(g, bx, by + S(2), bw, bh, br,
                                      Gdiplus::Color(42, 37, 99, 235));
                        FillRoundRect(g, bx, by + 1.0f, bw, bh, br, gglow);
                    }
                    else if (!disabled)
                    {
                        FillRoundRect(g, bx, by + 1.5f, bw, bh, br,
                                      dk ? Gdiplus::Color(38, 0, 0, 0)
                                         : Gdiplus::Color(22, 30, 41, 82));
                    }

                    // 主体：内缩 1px 的胶囊；边框改成外/内两条路径相减后填充，
                    // 不再用 1px 描边叠在填充上，避免圆角处抗锯齿重叠出现毛刺/断点。
                    const Gdiplus::RectF body_rc(bx + 1.0f, by + 1.0f, bw - 2.0f, bh - 2.0f);
                    const float br2 = br - 1.0f;
                    Gdiplus::GraphicsPath bp;
                    AddRoundRect(bp, body_rc, br2);
                    Gdiplus::LinearGradientBrush body(body_rc, gtop, gbot, 90.0f);
                    g.FillPath(&body, &bp);

                    // 顶部玻璃高光：上亮下透，底边再补一条很淡的反光
                    if (!disabled)
                    {
                        g.SetClip(&bp);
                        Gdiplus::LinearGradientBrush hl(
                            Gdiplus::RectF(bx, by, bw, bh * 0.52f),
                            Gdiplus::Color(primary ? 105 : (dk ? 46 : 120), 255, 255, 255),
                            Gdiplus::Color(0, 255, 255, 255), 90.0f);
                        g.FillRectangle(&hl, bx, by, bw, bh * 0.52f);
                        Gdiplus::LinearGradientBrush rim(
                            Gdiplus::RectF(bx, by + bh * 0.78f, bw, bh * 0.22f),
                            Gdiplus::Color(0, 255, 255, 255),
                            Gdiplus::Color(primary ? 46 : (dk ? 26 : 58), 255, 255, 255), 90.0f);
                        g.FillRectangle(&rim, bx, by + bh * 0.78f, bw, bh * 0.22f);
                        g.ResetClip();
                    }

                    Gdiplus::GraphicsPath ring;
                    ring.SetFillMode(Gdiplus::FillModeAlternate);
                    AddRoundRect(ring, Gdiplus::RectF(bx, by, bw, bh), br);
                    AddRoundRect(ring, body_rc, br2);
                    Gdiplus::SolidBrush border(gborder);
                    g.FillPath(&border, &ring);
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
                InvalidateRect(hwnd, nullptr, TRUE);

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
            if ((id == IDC_TAB_APP || id == IDC_TAB_REF || id == IDC_TAB_BOARD) &&
                code == BN_CLICKED)
            {
                const int tab = (id == IDC_TAB_APP) ? 0
                                : (id == IDC_TAB_REF) ? 1 : 2;
                if (g_cur_tab != tab)
                {
                    g_cur_tab = tab;
                    SyncDetailVisible(hwnd);
                    if (tab == 2)
                    {
                        // 只在进入板载配置页时重读一次名称。
                        Plugin::Instance().RequestK5BoardNamesRefresh();
                    }
                    InvalidateRect(hwnd, nullptr, TRUE);
                }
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

    // 按已保存的配置决定本次对话框的浅色 / 深色主题
    g_dark_ui = PluginConfig::Instance().Layout().dark_ui;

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

    RECT wnd{ 0, 0, L.w, L.h };
    AdjustWindowRectEx(&wnd, kDlgStyle, FALSE, 0);
    const int W = wnd.right - wnd.left, H = wnd.bottom - wnd.top;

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
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                    x, y, w, h, hDlg, (HMENU)(UINT_PTR)id, hInst, nullptr);
        if (ctrl)
        {
            SendMessageW(ctrl, WM_SETFONT, (WPARAM)g_font_base, TRUE);
            SendMessageW(ctrl, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                         MAKELPARAM(S(4), S(4)));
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
        mk(IDC_TAB_APP, L"外观", L.tab_btn_x[0], L.tab_btn_y, L.tab_btn_w, L.tab_btn_h,
           BS_OWNERDRAW | WS_TABSTOP);
        mk(IDC_TAB_REF, L"刷新策略", L.tab_btn_x[1], L.tab_btn_y, L.tab_btn_w, L.tab_btn_h,
           BS_OWNERDRAW | WS_TABSTOP);
        mk(IDC_TAB_BOARD, L"板载配置", L.tab_btn_x[2], L.tab_btn_y, L.tab_btn_w, L.tab_btn_h,
           BS_OWNERDRAW | WS_TABSTOP);
    }

    // 外观页：数值 2x2，每台设备一套，只显示当前设备的
    for (int i = 0; i < kNumFieldsCount; ++i)
    {
        const int col = i % 2, row = i / 2;
        for (int dev = 0; dev < kDeviceCount; ++dev)
        {
            HWND e = mkEdit(IDC_NUM0 + dev * kNumFieldsCount + i,
                            L.num_col_x[col] + L.field_inset,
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
                        L.ref_x[col] + L.field_inset,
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
        HWND theme = mk(IDC_DARK_UI, kDarkUiLabel, L.g_tog_x[2], L.g_tog_y,
                        L.g_tog_w[2], L.g_tog_h, BS_OWNERDRAW | WS_TABSTOP);
        addTip(theme, L"开启后把本设置界面切换为深色液态玻璃外观，任务栏显示不受影响。");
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
    g_hover_btn = nullptr;
    g_hover_row = -1;
    g_apply_feedback = false;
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
