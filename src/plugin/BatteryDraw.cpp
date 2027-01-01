#include "BatteryDraw.h"
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <string>
#include <vector>

#pragma comment(lib, "msimg32.lib") // AlphaBlend

namespace batdraw {

// 段内间距：随字号缩放（高 DPI 下不显得拥挤）
int GapFor(HDC hdc)
{
    TEXTMETRIC tm{};
    GetTextMetrics(hdc, &tm);
    int g = tm.tmHeight / 7;
    return g < 3 ? 3 : g;
}

int TextW(HDC hdc, const wchar_t* s)
{
    // 空指针兜底：量宽度是宿主线程高频调用的路径，宁可量成 0 也不能崩
    // （曾经因为并发读到"半写"的 std::wstring 而 wcslen(nullptr) 崩溃）
    if (!s || !*s)
        return 0;
    SIZE sz{};
    GetTextExtentPoint32W(hdc, s, (int)wcslen(s), &sz);
    return sz.cx;
}

// 界面配色（轨道 / 数字 / 弱化文字 / 分隔线）固定，按深/浅色任务栏各一组
COLORREF MutedColor(bool dark)
{
    return dark ? RGB(152, 152, 158) : RGB(118, 118, 124);
}

// 段间短分隔线：比文字更轻，只做分组提示
COLORREF SepColor(bool dark)
{
    return dark ? RGB(112, 112, 118) : RGB(176, 176, 182);
}

// 设备名等正文颜色
COLORREF TextColor(bool dark)
{
    return dark ? RGB(235, 235, 235) : RGB(30, 30, 30);
}

// 带缓存的字体：绘制与量宽度每帧都要同一批字体，而 CreateFontW 在 GDI 里并不便宜
// （实测每帧几十次创建/删除占了绘制开销的大头，而且每次都占一个 GDI 句柄）。
// 键 = 当前 HDC 的字体族名 + 像素高 + 字重。不能用 HFONT 句柄值做键：
// 宿主删除并重建字体后句柄值可能被复用成另一个字体族，会命中错误的缓存。
// 缓存里的 HFONT 归缓存所有，调用方【不要】DeleteObject；键的数量受
// 「字体族 × 字号 × 字重」限制，实际只有个位数，进程退出时随进程释放。
HFONT CachedFont(HDC hdc, int pixel_h, int weight)
{
    wchar_t face[64] = {};
    GetTextFaceW(hdc, 64, face);

    struct Entry
    {
        std::wstring face;
        int px;
        int weight;
        HFONT font;  // 缓存出来的同类字体
    };
    static std::mutex mutex;
    static std::vector<Entry> cache;

    std::lock_guard<std::mutex> lock(mutex);
    for (const Entry& e : cache)
        if (e.px == pixel_h && e.weight == weight && e.face == face)
            return e.font;

    HFONT font = CreateFontW(-pixel_h, 0, 0, 0, weight, 0, 0, 0,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    if (!font)
        return (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    cache.push_back(Entry{ std::wstring(face), pixel_h, weight, font });
    return font;
}

// 圆环尺寸随字号与该设备的缩放倍率变化（兼容不同 DPI / 任务栏字体）
// 默认外径约 1.5 倍字高，内孔才容得下百分比数字
struct RingMetrics
{
    int dia;     // 外径（含描边）
    int stroke;  // 环宽
    int inner;   // 内孔直径
};

RingMetrics RingSize(HDC hdc, const DeviceStyle& c)
{
    TEXTMETRIC tm{};
    GetTextMetrics(hdc, &tm);
    RingMetrics r;
    r.dia = tm.tmHeight * c.ring_scale_x10 / 10;
    if (r.dia < 17) r.dia = 17;
    r.stroke = r.dia / 8;
    if (r.stroke < 2) r.stroke = 2;
    r.inner = r.dia - r.stroke * 2;
    return r;
}

// 行高不足时收缩圆环（双行排列的行高小于圆环，原尺寸会溢出到相邻行）
RingMetrics FitRing(const RingMetrics& rm, int avail_h)
{
    if (avail_h <= 0)
        return rm;
    const int cap = avail_h - 2; // 上下各留 1px，描边不贴边
    if (cap >= rm.dia || cap < 10)
        return rm;
    RingMetrics f;
    f.dia = cap;
    f.stroke = cap / 8;
    if (f.stroke < 2) f.stroke = 2;
    f.inner = cap - f.stroke * 2;
    return f;
}

// 宽度计算阶段拿不到条目矩形，只能从任务栏窗口高度推算：
// 双行排列的窗口约两倍行高，行高约为字高（0.75~1.25 倍）；单行排列只有约 0.66 倍
int ItemHeightFromDC(HDC hdc)
{
    HWND wnd = WindowFromDC(hdc);
    if (!wnd)
        return 0;
    RECT rc{};
    if (!GetClientRect(wnd, &rc))
        return 0;
    TEXTMETRIC tm{};
    GetTextMetrics(hdc, &tm);
    const int row = (rc.bottom - rc.top) / 2;
    if (row * 4 >= tm.tmHeight * 3 && row * 4 <= tm.tmHeight * 5)
        return row;
    return 0;
}

// 环内百分比排版：加粗数字，字号收窄到内孔装得下 "100"
struct NumMetrics
{
    int num_h = 0;
    int w = 0;         // "100%" 宽度：双行排列数值区按它固定宽，读数变化不抖动
    int w_nopct = 0;   // "100" 宽度：关闭环外百分号时按它定宽
};

// max_h > 0 时限制数字字高（双行任务栏里圆环会被 FitRing 缩小，数字也必须能放进行高）
NumMetrics NumSize(HDC hdc, const RingMetrics& rm, int max_h = 0)
{
    // 结果只取决于「当前字体族 + 内孔直径 + 高度上限」，而一次绘制里每台设备都会问一遍。
    // 按这三个键在本线程缓存；各设备缩放不同（inner 不同）时也能分别命中。
    wchar_t face[64] = {};
    GetTextFaceW(hdc, 64, face);
    struct Cache
    {
        std::wstring face;
        int inner = -1;
        int max_h = 0;
        NumMetrics n;
    };
    static thread_local std::vector<Cache> cache;
    for (const Cache& c : cache)
        if (c.inner == rm.inner && c.max_h == max_h && c.face == face)
            return c.n;

    NumMetrics n;
    int nh = rm.inner * 3 / 5;
    if (max_h >= 8 && nh > max_h)
        nh = max_h;
    if (nh < 8) nh = 8;
    const int limit = rm.inner * 92 / 100;
    for (;;)
    {
        HFONT nf = CachedFont(hdc, nh, FW_BOLD);
        HGDIOBJ of = SelectObject(hdc, nf);
        int w = TextW(hdc, L"100");
        int wp = TextW(hdc, L"100%");
        SelectObject(hdc, of);
        if (w <= limit || nh <= 8)
        {
            n.num_h = nh;
            n.w = wp;
            n.w_nopct = w;
            break;
        }
        --nh;
    }
    if (cache.size() >= 32)
        cache.erase(cache.begin());
    cache.push_back(Cache{ std::wstring(face), rm.inner, max_h, n });
    return n;
}

struct BoltMetrics
{
    int w = 0;
    int h = 0;
};

// 充电闪电：嵌在圆环内孔中央（充电时替代百分比数字）
BoltMetrics BoltSize(const RingMetrics& rm)
{
    BoltMetrics b;
    b.h = rm.inner * 3 / 4;
    if (b.h < 6) b.h = 6;
    b.w = b.h * 7 / 10;
    if (b.w < 4) b.w = 4;
    return b;
}

// 三档电量色：阈值与配色都取自该设备自己的样式
COLORREF LevelColor(int percent, bool dark, const DeviceStyle& c)
{
    if (percent >= c.level_high) return dark ? c.green_dark : c.green_light;
    if (percent >= c.level_low) return dark ? c.yellow_dark : c.yellow_light;
    return dark ? c.red_dark : c.red_light;
}

// 圆环轨道色：比背景略亮的灰，不抢电量弧
COLORREF TrackColor(bool dark)
{
    return dark ? RGB(82, 82, 88) : RGB(206, 206, 212);
}

struct SegMetrics
{
    RingMetrics ring;
    NumMetrics num;
    bool compact = false; // 行高不足：环收缩，数字画在环右侧
    int gap_colon = 1;  // 中文冒号自带右侧留白，后面只补很小间距
    int name_w = 0;     // 名称宽
    int colon_w = 0;    // 名称后冒号宽
    int value_w = 0;    // 数值区宽：有读数时 = 圆环（+数字），未连接时 = no_read 文本宽
    int total = 0;      // 段总宽
};

SegMetrics MeasureSeg(HDC hdc, const DeviceDisplay& d, int avail_h = 0)
{
    const DeviceStyle& c = d.style;
    SegMetrics s;
    s.gap_colon = GapFor(hdc) / 3;
    if (s.gap_colon < 1) s.gap_colon = 1;
    s.name_w = TextW(hdc, d.name.c_str());
    s.colon_w = TextW(hdc, L"：");
    s.ring = RingSize(hdc, c);
    TEXTMETRIC tm{};
    GetTextMetrics(hdc, &tm);
    // 双行排列：条目只有约字高那么高，比圆环小一大截，环内装不下数字
    int num_max_h = 0;
    if (avail_h > 0 && avail_h <= tm.tmHeight)
    {
        s.compact = true;
        num_max_h = avail_h - 2; // 数字按原始圆环算字号，但字高不能超过任务栏行高
    }
    s.num = NumSize(hdc, s.ring, num_max_h);
    if (s.compact)
    {
        s.ring = FitRing(s.ring, avail_h);
        if (d.percent >= 0)
            s.value_w = s.ring.dia + c.num_gap + (c.show_pct_sign ? s.num.w : s.num.w_nopct);
    }
    if (s.value_w == 0)
    {
        if (d.percent >= 0)
            s.value_w = s.ring.dia;
        else
            s.value_w = TextW(hdc, c.no_read.c_str()) + 4;
    }
    s.total = s.name_w + s.colon_w + s.gap_colon + s.value_w;
    return s;
}

// 全部取消勾选时的占位项宽度：必须非 0，任务栏上才有可右键的点击区域
int PlaceholderWidth(HDC hdc, const wchar_t* text, const LayoutConfig& lay)
{
    if (!text || !*text)
        return 0;
    return lay.pad_lr * 2 + TextW(hdc, text);
}

// 全部取消勾选：画一行弱化文字，保留条目位置
void DrawPlaceholder(HDC dc, int x, int y, int w, int h, bool dark,
                            const wchar_t* text, const LayoutConfig& lay)
{
    if (!text || !*text)
        return;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, MutedColor(dark));
    RECT rc{ x + lay.pad_lr, y, x + w - lay.pad_lr, y + h };
    DrawTextW(dc, text, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

// 整个显示项的宽度（与 DrawSegments 的布局完全一致）
int LayoutWidth(HDC hdc, const DeviceDisplay* list, int n, const LayoutConfig& lay)
{
    if (n <= 0)
        return 0; // 全部取消勾选：调用方改用 PlaceholderWidth
    const int avail_h = ItemHeightFromDC(hdc);
    int w = lay.pad_lr * 2;
    for (int i = 0; i < n; ++i)
    {
        if (i) w += lay.sep_w;
        w += MeasureSeg(hdc, list[i], avail_h).total;
    }
    return w;
}

int LayoutSegmentBounds(HDC hdc, const DeviceDisplay* list, int n, const LayoutConfig& lay,
                        int avail_h, SegBound* out, int max_out)
{
    if (!list || !out || n <= 0 || max_out <= 0)
        return 0;
    int cx = lay.pad_lr;
    int count = 0;
    for (int i = 0; i < n && i < max_out; ++i)
    {
        if (i)
            cx += lay.sep_w;
        const int w = MeasureSeg(hdc, list[i], avail_h).total;
        out[i].left = cx;
        out[i].width = w;
        cx += w;
        ++count;
    }
    return count;
}

// ⚡ 闪电（归一化轮廓 0~1，缩放到给定矩形）
void DrawBolt(HDC dc, int x, int y, int w, int h, COLORREF col)
{
    static const double pts[][2] = {
        { 0.62, 0.00 }, { 0.20, 0.56 }, { 0.47, 0.56 }, { 0.38, 1.00 },
        { 0.84, 0.34 }, { 0.56, 0.34 }, { 0.74, 0.00 },
    };
    POINT p[7];
    for (int i = 0; i < 7; ++i)
    {
        p[i].x = x + (int)(pts[i][0] * (w - 1) + 0.5);
        p[i].y = y + (int)(pts[i][1] * (h - 1) + 0.5);
    }
    HPEN pen = CreatePen(PS_SOLID, 1, col);
    HBRUSH br = CreateSolidBrush(col);
    HGDIOBJ op = SelectObject(dc, pen);
    HGDIOBJ ob = SelectObject(dc, br);
    Polygon(dc, p, 7);
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(pen);
    DeleteObject(br);
}

// GDI+ 启动（首次绘制时初始化；插件进程内长期有效，无需 Shutdown）
ULONG_PTR GdiplusToken()
{
    static ULONG_PTR token = 0;
    static bool ok = [] {
        Gdiplus::GdiplusStartupInput input;
        return Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok;
    }();
    return ok ? token : 0;
}

Gdiplus::Color GpColor(COLORREF c)
{
    return Gdiplus::Color(255, GetRValue(c), GetGValue(c), GetBValue(c));
}

// TrafficMonitor 开启 Direct2D 时，插件拿到的 HDC 是 32bpp DIB，宿主把自绘结果作为
// 纹理按 SrcBlend=SRC_ALPHA / DestBlend=INV_DEST_ALPHA 合成到清空的目标上。
// GDI+ 抗锯齿边缘本身已经输出了预乘 alpha，宿主再乘一次 alpha，细圆环边缘被压暗、
// 发硬，看起来就是一圈锯齿。判断宿主是否为 D2D 模式：读宿主 exe 同目录 config.ini
// 的 [task_bar] disable_d2d（false/0 即开启 D2D）。缓存并每秒刷新一次以跟随设置变化。
bool HostUsesD2D()
{
    static ULONGLONG last_check = 0;
    static bool cached = false;
    const ULONGLONG now = GetTickCount64();
    if (last_check && now - last_check < 1000)
        return cached;
    last_check = now;
    wchar_t path[MAX_PATH] = {};
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH)
        return cached = false;
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash)
        return cached = false;
    slash[1] = 0;
    wcscat_s(path, L"config.ini");
    wchar_t val[32] = {};
    GetPrivateProfileStringW(L"task_bar", L"disable_d2d", L"1", val, 32, path);
    cached = (_wcsicmp(val, L"false") == 0 || wcscmp(val, L"0") == 0);
    return cached;
}

// GDI+ 图元不能直接画到宿主的 HDC 上：TrafficMonitor 用 D2D 渲染时，自绘插件拿到的是
// 它的 GDI/D2D 互操作 DC，在双行排列的下半格（条目 top > 0）里 GDI+ 的坐标会被向上偏
// 一个条目 top（圆环跑到上一行，GDI 文字 / 分隔线却正常）。这里统一把 GDI+ 内容先画进
// 自己的 32bpp 预乘位图（本地坐标，不依赖宿主 DC 状态），再用 GDI 的 AlphaBlend 贴到
// 目标位置。宿主不会清互操作缓冲区里的 alpha 通道——AlphaBlend 写入的正是预乘 alpha，
// 和宿主自己的 DrawText 钩子走的是同一条路。
template <class Fn>
bool DrawGdiplusLayer(HDC dc, int x, int y, int w, int h, Fn&& draw)
{
    if (!GdiplusToken() || w <= 0 || h <= 0)
        return false;

    Gdiplus::Bitmap bmp(w, h, PixelFormat32bppPARGB);
    if (bmp.GetLastStatus() != Gdiplus::Ok)
        return false;
    {
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));
        draw(g);
    }

    Gdiplus::BitmapData data{};
    Gdiplus::Rect rc(0, 0, w, h);
    if (bmp.LockBits(&rc, Gdiplus::ImageLockModeRead, PixelFormat32bppPARGB, &data) != Gdiplus::Ok)
        return false;

    // D2D 模式下宿主会再乘一次 alpha：把反预乘后的 RGB 直接写回宿主 32bpp DIB，
    // 避免 AlphaBlend 写入的预乘 RGB 被宿主二次压暗（保持 GDI+ 抗锯齿边缘平滑）。
    if (HostUsesD2D())
    {
        HBITMAP tbmp = (HBITMAP)GetCurrentObject(dc, OBJ_BITMAP);
        DIBSECTION tds{};
        if (tbmp && GetObjectW(tbmp, sizeof(tds), &tds) == sizeof(DIBSECTION) &&
            tds.dsBm.bmBits && tds.dsBm.bmBitsPixel == 32)
        {
            // D2D 互操作目标是自顶向下布局：GetObject 返回的 dsBmih.biHeight 是正数，
            // 但宿主读取 bmBits 时第 0 行就是屏幕最上面一行。若按常规 bottom-up DIB
            // 翻转行号，双行任务栏下半格的圆环会被镜像到上半格（上移复发的原因）。
            // 这里直接按屏幕自上而下的行号写入。
            POINT dp0{ x, y }, dp1{ x + w, y + h };
            LPtoDP(dc, &dp0, 1);
            LPtoDP(dc, &dp1, 1);
            const int dx = dp0.x, dy = dp0.y;
            const int dw = dp1.x - dp0.x, dh = dp1.y - dp0.y;
            if (dw == w && dh == h)
            {
                const int tw = tds.dsBm.bmWidth;
                const int th = tds.dsBm.bmHeight;
                const int l = (std::max)(0, dx);
                const int t = (std::max)(0, dy);
                const int r = (std::min)(tw, dx + w);
                const int b = (std::min)(th, dy + h);
                if (l < r && t < b)
                {
                    const int cw = r - l, ch = b - t;
                    const int stride = tds.dsBm.bmWidthBytes;
                    BYTE* base = (BYTE*)tds.dsBm.bmBits;
                    for (int row = 0; row < ch; ++row)
                    {
                        BYTE* dst = base + (size_t)(t + row) * (size_t)stride + (size_t)l * 4;
                        const BYTE* sp = (const BYTE*)data.Scan0 +
                                         (ptrdiff_t)(t + row - dy) * data.Stride +
                                         (size_t)(l - dx) * 4;
                        for (int col = 0; col < cw; ++col, dst += 4, sp += 4)
                        {
                            const int bb = sp[0], gg = sp[1], rr = sp[2], aa = sp[3];
                            if (aa <= 1)
                                continue;
                            if (aa < 255)
                            {
                                dst[0] = (BYTE)(std::min)(255, (bb * 255 + aa / 2) / aa);
                                dst[1] = (BYTE)(std::min)(255, (gg * 255 + aa / 2) / aa);
                                dst[2] = (BYTE)(std::min)(255, (rr * 255 + aa / 2) / aa);
                                dst[3] = (BYTE)aa;
                            }
                            else
                            {
                                dst[0] = (BYTE)bb;
                                dst[1] = (BYTE)gg;
                                dst[2] = (BYTE)rr;
                                dst[3] = 255;
                            }
                        }
                    }
                }
                bmp.UnlockBits(&data);
                return true;
            }
        }
    }

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h; // 自上而下，和 GDI+ 位图行序一致
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    HDC mem = CreateCompatibleDC(dc);
    void* bits = nullptr;
    HBITMAP hbm = mem ? CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    bool ok = false;
    if (mem && hbm && bits)
    {
        for (int row = 0; row < h; ++row)
            memcpy((BYTE*)bits + (size_t)row * (size_t)w * 4,
                   (const BYTE*)data.Scan0 + (ptrdiff_t)row * data.Stride,
                   (size_t)w * 4);
        HGDIOBJ old = SelectObject(mem, hbm);
        BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        ok = AlphaBlend(dc, x, y, w, h, mem, 0, 0, w, h, bf) != FALSE;
        SelectObject(mem, old);
    }
    bmp.UnlockBits(&data);
    if (hbm) DeleteObject(hbm);
    if (mem) DeleteDC(mem);
    return ok;
}

// 闪电用 GDI+ 抗锯齿填充（双行排列的闪电只有十几像素，硬边多边形会糊成一团）
void DrawBoltAa(HDC dc, int x, int y, int w, int h, COLORREF col)
{
    static const double pts[][2] = {
        { 0.60, 0.00 }, { 0.10, 0.60 }, { 0.44, 0.60 }, { 0.34, 1.00 },
        { 0.90, 0.38 }, { 0.54, 0.38 }, { 0.78, 0.00 },
    };
    // 四周各留 1px 给抗锯齿边缘
    const int lx = x - 1, ly = y - 1, lw = w + 2, lh = h + 2;
    bool ok = DrawGdiplusLayer(dc, lx, ly, lw, lh, [&](Gdiplus::Graphics& g) {
        Gdiplus::PointF p[7];
        for (int i = 0; i < 7; ++i)
        {
            p[i].X = (Gdiplus::REAL)((x - lx) + pts[i][0] * (w - 1));
            p[i].Y = (Gdiplus::REAL)((y - ly) + pts[i][1] * (h - 1));
        }
        Gdiplus::SolidBrush br(GpColor(col));
        g.FillPolygon(&br, p, 7);
    });
    if (!ok)
        DrawBolt(dc, x, y, w, h, col);
}

// 圆环用 GDI+ 抗锯齿绘制：连续曲率、圆头端点，无锯齿
bool DrawRingGdiplus(HDC dc, int cx, int cy, const RingMetrics& rm,
                            int percent, bool dark, const DeviceStyle& c)
{
    // 离屏盒子：外径 dia 再加四周 1px 抗锯齿余量
    const int box = rm.dia + 2;
    const int ox = cx - rm.dia / 2 - 1;
    const int oy = cy - rm.dia / 2 - 1;
    return DrawGdiplusLayer(dc, ox, oy, box, box, [&](Gdiplus::Graphics& g) {
        const Gdiplus::REAL lcx = (Gdiplus::REAL)(cx - ox);
        const Gdiplus::REAL lcy = (Gdiplus::REAL)(cy - oy);
        const Gdiplus::REAL r = (rm.dia - rm.stroke) / 2.0f;
        const Gdiplus::REAL x = lcx - r;
        const Gdiplus::REAL y = lcy - r;
        const Gdiplus::REAL d = r * 2.0f;

        Gdiplus::Pen track(GpColor(TrackColor(dark)), (Gdiplus::REAL)rm.stroke);
        g.DrawEllipse(&track, x, y, d, d);

        if (percent > 0)
        {
            Gdiplus::Pen arc(GpColor(LevelColor(percent, dark, c)), (Gdiplus::REAL)rm.stroke);
            arc.SetStartCap(Gdiplus::LineCapRound);
            arc.SetEndCap(Gdiplus::LineCapRound);
            if (percent >= 100)
                g.DrawEllipse(&arc, x, y, d, d);
            else
                g.DrawArc(&arc, x, y, d, d, -90.0f, 3.6f * percent); // -90°=12 点，顺时针
        }
    });
}

// 电量圆环：淡灰轨道 + 按比例顺时针描弧（从 12 点方向起）
// 优先 GDI+ 抗锯齿；极端情况下 GDI+ 启动失败时退回折线描边
void DrawRing(HDC dc, int cx, int cy, const RingMetrics& rm,
                     int percent, bool dark, const DeviceStyle& c)
{
    if (GdiplusToken() && DrawRingGdiplus(dc, cx, cy, rm, percent, dark, c))
        return;

    int r = (rm.dia - rm.stroke) / 2;
    if (r < 3) r = 3;
    LOGBRUSH lb{ BS_SOLID, TrackColor(dark), 0 };
    HPEN track = ExtCreatePen(PS_GEOMETRIC | PS_SOLID, rm.stroke, &lb, 0, nullptr);
    HGDIOBJ op = SelectObject(dc, track);
    HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Ellipse(dc, cx - r, cy - r, cx + r, cy + r);
    SelectObject(dc, op);
    DeleteObject(track);
    if (percent > 0)
    {
        LOGBRUSH ab{ BS_SOLID, LevelColor(percent, dark, c), 0 };
        HPEN arc = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND, rm.stroke, &ab, 0, nullptr);
        op = SelectObject(dc, arc);
        if (percent >= 100)
            Ellipse(dc, cx - r, cy - r, cx + r, cy + r);
        else
        {
            POINT pts[65];
            int steps = 64 * percent / 100;
            if (steps < 4) steps = 4;
            for (int i = 0; i <= steps; ++i)
            {
                double a = 3.6 * percent * i / steps * 3.14159265358979 / 180.0;
                pts[i].x = cx + (int)lround(r * std::sin(a));
                pts[i].y = cy - (int)lround(r * std::cos(a));
            }
            Polyline(dc, pts, steps + 1);
        }
        SelectObject(dc, op);
        DeleteObject(arc);
    }
    SelectObject(dc, ob);
}

// 百分比画在数值区中央（环内不显示 %；环外有空间，可带 % 更直观）
void DrawPercent(HDC dc, int x, int y, int h, int box_w,
                        const NumMetrics& nm, int percent, bool dark,
                        const DeviceStyle& c, bool with_percent = false)
{
    wchar_t buf[8];
    const wchar_t* s = c.no_read.c_str();
    if (percent >= 0)
    {
        if (with_percent)
            swprintf_s(buf, L"%d%%", percent);
        else
            swprintf_s(buf, L"%d", percent);
        s = buf;
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, percent >= 0 ? LevelColor(percent, dark, c) : MutedColor(dark));

    HFONT nf = CachedFont(dc, nm.num_h, FW_BOLD); // 缓存字体：不要 DeleteObject
    HGDIOBJ of = SelectObject(dc, nf);
    RECT rd{ x, y, x + box_w, y + h };
    DrawTextW(dc, s, -1, &rd, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, of);
}

// 绘制整个显示项：竖排居中，设备间短弱化分隔线
// 每段用自己 DeviceDisplay 里的样式，间距 / 边距 / 分隔线取全局 LayoutConfig
void DrawSegments(HDC dc, int x, int y, int h, bool dark,
                         const DeviceDisplay* list, int n, const LayoutConfig& lay)
{
    SetBkMode(dc, TRANSPARENT);
    COLORREF text_col  = TextColor(dark);
    COLORREF muted_col = MutedColor(dark);

    if (n <= 0)
        return; // 全部取消勾选：什么都不画

    int cy = y + h / 2; // 图标 / 圆环 / 数字的垂直中心

    int cx = x + lay.pad_lr;
    for (int i = 0; i < n; ++i)
    {
        const DeviceDisplay& d = list[i];
        const DeviceStyle& s = d.style;
        SegMetrics m = MeasureSeg(dc, d, h);

        if (i > 0)
        {
            // 短分隔线：弱化灰、上下缩进，不切断整行视觉；关闭时只保留间距
            if (lay.show_sep)
            {
                HPEN pen = CreatePen(PS_SOLID, 1, SepColor(dark));
                HGDIOBJ op = SelectObject(dc, pen);
                int sx = cx + lay.sep_w / 2;
                MoveToEx(dc, sx, y + h / 4, nullptr);
                LineTo(dc, sx, y + h - h / 4);
                SelectObject(dc, op);
                DeleteObject(pen);
            }
            cx += lay.sep_w;
        }

        // 名称: （未连接时与数值一起弱化）
        const bool has_value = (d.percent >= 0);
        SetTextColor(dc, has_value ? text_col : muted_col);
        {
            RECT rcName{ cx, y, cx + m.name_w + 2, y + h };
            DrawTextW(dc, d.name.c_str(), -1, &rcName, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            int colon_x = cx + m.name_w;
            RECT rcColon{ colon_x, y, colon_x + m.colon_w + 2, y + h };
            DrawTextW(dc, L"：", 1, &rcColon, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        int value_x = cx + m.name_w + m.colon_w + m.gap_colon;

        // 电量圆环：充电时画 ⚡，否则画百分比；未连接不画环、数值区收窄
        if (d.percent >= 0)
        {
            const int ring_cx = value_x + m.ring.dia / 2;
            const COLORREF level = LevelColor(d.percent, dark, s);
            if (m.compact)
            {
                // 双行排列：环照画，充电时环右侧的百分比换成 ⚡
                DrawRing(dc, ring_cx, cy, m.ring, d.percent, dark, s);
                const int num_x = value_x + m.ring.dia + s.num_gap;
                const int num_w = s.show_pct_sign ? m.num.w : m.num.w_nopct;
                if (d.charging)
                {
                    const int bh = h - 2;
                    const int bw = bh * 4 / 5;
                    DrawBoltAa(dc, num_x + (num_w - bw) / 2, cy - bh / 2, bw, bh, level);
                }
                else
                {
                    DrawPercent(dc, num_x, y, h, num_w, m.num, d.percent, dark, s, s.show_pct_sign);
                }
            }
            else
            {
                DrawRing(dc, ring_cx, cy, m.ring, d.percent, dark, s);
                if (d.charging)
                {
                    BoltMetrics b = BoltSize(m.ring);
                    DrawBolt(dc, ring_cx - b.w / 2, cy - b.h / 2, b.w, b.h, level);
                }
                else
                {
                    DrawPercent(dc, value_x, y, h, m.ring.dia, m.num, d.percent, dark, s);
                }
            }
        }
        else
        {
            DrawPercent(dc, value_x, y, h, m.value_w, m.num, d.percent, dark, s);
        }

        cx += m.total;
    }
}

} // namespace batdraw
