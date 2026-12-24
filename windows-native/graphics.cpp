#include "graphics.hpp"

#include <wtypes.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace pbt {
namespace {

Gdiplus::Color color(COLORREF value, BYTE alpha = 255) {
    return Gdiplus::Color(alpha, GetRValue(value), GetGValue(value), GetBValue(value));
}

constexpr auto green = RGB(46, 204, 113);
constexpr auto amber = RGB(245, 166, 35);
constexpr auto red = RGB(255, 77, 79);
constexpr auto blue = RGB(59, 157, 255);
constexpr auto grey = RGB(140, 140, 140);

COLORREF ringColor(const Badge& badge) {
    if (badge.level < 0) return grey;
    if (badge.charging) return blue;
    if (badge.low) return red;
    return badge.level >= 60 ? green : amber;
}

// The notification area usually gives us only 16 logical pixels. A number
// with large, pixel-aligned strokes is clearer than a tiny battery outline.
COLORREF trayColor(const Badge& badge) {
    if (badge.charging) return RGB(24, 101, 201);
    if (badge.level < 0) return RGB(55, 91, 139);
    if (badge.low || badge.level == 0) return RGB(193, 46, 62);
    return badge.level >= 60 ? RGB(16, 130, 77) : RGB(181, 91, 9);
}

// Each digit occupies a 6 x 10 logical pixel cell. At 16 pixels the two
// digits are nearly the width of the icon; integer scaling avoids blurry
// font hinting and fractional-pixel edges at all the supported DPI sizes.
constexpr std::string_view trayDigits[] = {
    ".####." "######" "##..##" "##..##" "##..##" "##..##" "##..##" "##..##" "######" ".####.",
    "..##.." ".###.." "####.." "..##.." "..##.." "..##.." "..##.." "..##.." "######" "######",
    ".####." "######" "....##" "....##" "...##." "..##.." ".##..." "##...." "######" "######",
    "#####." "######" "....##" "....##" ".####." ".####." "....##" "....##" "######" "#####.",
    "##..##" "##..##" "##..##" "##..##" "######" "######" "....##" "....##" "....##" "....##",
    "######" "######" "##...." "##...." "#####." "######" "....##" "....##" "######" ".####.",
    ".####." "######" "##...." "##...." "#####." "######" "##..##" "##..##" "######" ".####.",
    "######" "######" "....##" "...##." "...##." "..##.." "..##.." ".##..." ".##..." ".##...",
    ".####." "######" "##..##" "##..##" ".####." ".####." "##..##" "##..##" "######" ".####.",
    ".####." "######" "##..##" "##..##" "######" ".#####" "....##" "....##" "######" ".####."
};
constexpr std::string_view compactOne = ".##" "###" ".##" ".##" ".##" ".##" ".##" ".##" "###" "###";
constexpr std::string_view compactZero = ".##." "####" "#..#" "#..#" "#..#" "#..#" "#..#" "#..#" "####" ".##.";

void drawTrayPixels(Gdiplus::Graphics& paint, int size, std::string_view pixels, int width, int x, int y) {
    using namespace Gdiplus;
    SolidBrush ink(Color(255, 255, 255, 255));
    const auto edge = [size](int logical) { return static_cast<INT>(std::lround(logical * size / 16.f)); };
    for (int row = 0; row < static_cast<int>(pixels.size()) / width; ++row) {
        for (int col = 0; col < width; ++col) {
            if (pixels[static_cast<std::size_t>(row * width + col)] != '#') continue;
            paint.FillRectangle(&ink, edge(x + col), edge(y + row),
                                edge(x + col + 1) - edge(x + col), edge(y + row + 1) - edge(y + row));
        }
    }
}

void drawTrayGlyph(Gdiplus::Graphics& paint, int size, const Badge& badge) {
    using namespace Gdiplus;
    paint.Clear(Color(0, 0, 0, 0));
    paint.SetSmoothingMode(SmoothingModeAntiAlias);
    const REAL scale = size / 16.f;
    paint.ScaleTransform(scale, scale);
    const RectF tile(0.f, 0.f, 16.f, 16.f);
    const REAL diameter = 5.f;
    GraphicsPath background;
    background.AddArc(tile.X, tile.Y, diameter, diameter, 180.f, 90.f);
    background.AddArc(tile.GetRight() - diameter, tile.Y, diameter, diameter, 270.f, 90.f);
    background.AddArc(tile.GetRight() - diameter, tile.GetBottom() - diameter, diameter, diameter, 0.f, 90.f);
    background.AddArc(tile.X, tile.GetBottom() - diameter, diameter, diameter, 90.f, 90.f);
    background.CloseFigure();
    SolidBrush tileBrush(color(trayColor(badge)));
    paint.FillPath(&tileBrush, &background);

    paint.ResetTransform();
    paint.SetSmoothingMode(SmoothingModeNone);
    paint.SetPixelOffsetMode(PixelOffsetModeNone);

    const int level = std::clamp(badge.level, -1, 100);
    if (level < 0) {
        if (badge.charging) {
            drawTrayPixels(paint, size, "...###.." "..###..." "..###..." ".###...."
                "#######." "....###." "...###.." "...###.." "..###..." "..##....", 8, 4, 3);
        } else {
            drawTrayPixels(paint, size, "####.####" "####.####", 9, 3, 7);
        }
    } else if (level == 100) {
        drawTrayPixels(paint, size, compactOne, 3, 1, 3);
        drawTrayPixels(paint, size, compactZero, 4, 5, 3);
        drawTrayPixels(paint, size, compactZero, 4, 10, 3);
    } else if (level >= 10) {
        drawTrayPixels(paint, size, trayDigits[level / 10], 6, 1, 3);
        drawTrayPixels(paint, size, trayDigits[level % 10], 6, 8, 3);
    } else {
        drawTrayPixels(paint, size, trayDigits[level], 6, 5, 3);
    }
    // Cached readings keep the same visible number. The tooltip reports
    // their age/state; a tiny dot would compete with these digits.
}

enum class RingStyle { floating, settingsPreview };

void drawRingLabel(Gdiplus::Graphics& paint, int size, float scale, const Badge& badge, RingStyle style) {
    using namespace Gdiplus;
    const bool preview = style == RingStyle::settingsPreview;
    const std::wstring label = badge.level < 0 ? L"--" : std::to_wstring(badge.level);
    const FontFamily semibold(L"Segoe UI Semibold");
    const FontFamily fallback(L"Segoe UI");
    const auto* font = semibold.IsAvailable() ? &semibold : &fallback;
    GraphicsPath text;
    text.AddString(label.c_str(), static_cast<INT>(label.size()), font, FontStyleRegular,
                   preview ? 10.f * size / 29.f : 13.f * scale,
                   PointF{}, StringFormat::GenericTypographic());
    RectF inkBounds{};
    if (text.GetBounds(&inkBounds) != Ok || inkBounds.IsEmptyArea()) return;
    // Keep all three digits of 100 inside the smaller settings ring.
    if (preview && inkBounds.Width > size * .52f) {
        const REAL fit = size * .52f / inkBounds.Width;
        Matrix shrink;
        shrink.Scale(fit, fit);
        text.Transform(&shrink);
        if (text.GetBounds(&inkBounds) != Ok || inkBounds.IsEmptyArea()) return;
    }
    Matrix placement;
    placement.Translate((size - inkBounds.Width) / 2 - inkBounds.X, (size - inkBounds.Height) / 2 - inkBounds.Y);
    text.Transform(&placement);
    const auto neutral = badge.dark ? RGB(168, 168, 168) : RGB(95, 95, 95);
    const auto ink = preview
        ? (badge.faded || badge.disconnected ? neutral : batteryColor(badge))
        : badge.level >= 0 && badge.charging ? blue : badge.level < 0
        ? neutral
        : (badge.dark ? RGB(255, 255, 255) : RGB(26, 26, 26));
    SolidBrush brush(color(ink, !preview && (badge.faded || badge.disconnected) ? 150 : 255));
    const auto pixelOffset = paint.GetPixelOffsetMode();
    paint.SetPixelOffsetMode(PixelOffsetModeHalf);
    paint.FillPath(&brush, &text);
    paint.SetPixelOffsetMode(pixelOffset);
}

void drawChargeBadge(Gdiplus::Graphics& paint, float size, float inset, float outline, bool dark) {
    using namespace Gdiplus;
    const REAL radius = (size - 2 * inset) * 7.f / 44.f;
    const REAL center = size - inset - radius - outline * .5f;
    const REAL unit = radius * .78f;
    const PointF points[] = {{center + unit * .18f, center - unit},
                             {center - unit * .62f, center + unit * .14f},
                             {center - unit * .06f, center + unit * .14f},
                             {center - unit * .18f, center + unit},
                             {center + unit * .62f, center - unit * .14f},
                             {center + unit * .06f, center - unit * .14f}};
    const RectF bounds(center - radius, center - radius, 2 * radius, 2 * radius);
    SolidBrush background(color(dark ? RGB(31, 31, 31) : RGB(243, 243, 243)));
    SolidBrush bolt(color(blue));
    Pen rim(color(blue), outline);
    paint.FillEllipse(&background, bounds);
    paint.DrawEllipse(&rim, bounds);
    paint.FillPolygon(&bolt, points, static_cast<INT>(std::size(points)));
}

class Surface {
public:
    explicit Surface(int size) : dc(CreateCompatibleDC(nullptr)), size(size) {
        if (!dc) return;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = size;
        info.bmiHeader.biHeight = -size;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (bitmap) previous = SelectObject(dc, bitmap);
    }
    ~Surface() {
        if (previous) SelectObject(dc, previous);
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
    }
    void draw(const Badge& badge, RingStyle style, BYTE alpha = 255) const {
        using namespace Gdiplus;
        if (!bitmap) return;
        const bool floating = style == RingStyle::floating;
        Bitmap image(size, size, size * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(pixels));
        Graphics paint(&image);
        paint.SetSmoothingMode(SmoothingModeAntiAlias);
        // Keep the ring's clear center clickable without obscuring the taskbar.
        paint.Clear(floating ? Color(1, 0, 0, 0) : Color(0, 0, 0, 0));
        const REAL scale = static_cast<REAL>(size) / ringWindowPixels;
        const REAL stroke = floating ? 4.f * scale : static_cast<REAL>(size) / 8;
        const REAL inset = floating ? 7.f * scale : stroke + size / 64.f;
        const REAL extent = static_cast<REAL>(size) - inset * 2;
        const bool faded = badge.faded || badge.disconnected;
        const auto fade = static_cast<BYTE>(faded ? alpha * 150 / 255 : alpha);
        const auto trackAlpha = static_cast<BYTE>((badge.dark ? 46 : 38) * fade / 255);
        Pen track(color(badge.dark ? RGB(255, 255, 255) : RGB(0, 0, 0), trackAlpha), stroke);
        paint.DrawEllipse(&track, inset, inset, extent, extent);
        if (badge.level > 0) {
            const auto progress = color(ringColor(badge), fade);
            Pen arc(progress, stroke);
            if (badge.level == 100) paint.DrawEllipse(&arc, inset, inset, extent, extent);
            else {
                const REAL sweep = badge.level * 3.6f;
                paint.DrawArc(&arc, inset, inset, extent, extent, -90.f, sweep);
                SolidBrush caps(progress);
                const REAL half = stroke / 2;
                const REAL radius = extent / 2 + half;
                for (const REAL degrees : {-90.f, sweep - 90.f}) {
                    const REAL angle = degrees * .01745329252f;
                    paint.FillEllipse(&caps, size / 2.f + radius * std::cos(angle) - half,
                                      size / 2.f + radius * std::sin(angle) - half, stroke, stroke);
                }
            }
        }
        if (badge.charging && !faded) drawChargeBadge(paint, static_cast<REAL>(size), floating ? 2 * scale : 0, scale, badge.dark);
        if (badge.disconnected) {
            Pen slash(color(grey, static_cast<BYTE>(200 * fade / 255)), std::max(1.f, stroke * .65f));
            paint.DrawLine(&slash, size * .1875f, size * .8125f, size * .8125f, size * .1875f);
        }
        drawRingLabel(paint, size, scale, badge, style);
    }
    HICON toIcon() const {
        if (!bitmap) return nullptr;
        const std::vector<BYTE> maskBits(static_cast<std::size_t>(((size + 15) / 16) * 2 * size));
        HBITMAP mask = CreateBitmap(size, size, 1, 1, maskBits.data());
        if (!mask) return nullptr;
        ICONINFO icon{TRUE, 0, 0, mask, bitmap};
        HICON result = CreateIconIndirect(&icon);
        DeleteObject(mask);
        return result;
    }
    HDC dc{};
    HBITMAP bitmap{};
    HGDIOBJ previous{};
    void* pixels{};
    int size;
};

struct TrayLeft {
    RECT tray;
    LONG left;
};

BOOL CALLBACK includeTrayChildren(HWND child, LPARAM value) {
    auto& region = *reinterpret_cast<TrayLeft*>(value);
    RECT bounds{};
    if (IsWindowVisible(child) && GetWindowRect(child, &bounds) && bounds.right > bounds.left
        && bounds.top < region.tray.bottom && bounds.bottom > region.tray.top) {
        region.left = std::min(region.left, bounds.left);
    }
    return TRUE;
}

} // namespace

void softBox(HDC dc, const RECT& bounds, int radius, COLORREF background) {
    using namespace Gdiplus;
    const int width = bounds.right - bounds.left;
    const int height = bounds.bottom - bounds.top;
    const int arc = std::min({radius * 2, width, height});
    if (arc <= 0) return;
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    GraphicsPath path;
    path.AddArc(bounds.left, bounds.top, arc, arc, 180, 90);
    path.AddArc(bounds.right - arc, bounds.top, arc, arc, 270, 90);
    path.AddArc(bounds.right - arc, bounds.bottom - arc, arc, arc, 0, 90);
    path.AddArc(bounds.left, bounds.bottom - arc, arc, arc, 90, 90);
    path.CloseFigure();
    SolidBrush brush(color(background));
    g.FillPath(&brush, &path);
}

void drawDeviceIcon(HDC dc, int x, int y, int size, const Badge& badge, DeviceGlyph glyph, COLORREF ink) {
    using namespace Gdiplus;
    if (size <= 0) return;
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.TranslateTransform(static_cast<REAL>(x), static_cast<REAL>(y));
    g.ScaleTransform(size / 44.f, size / 44.f);
    Pen track(color(badge.dark ? RGB(87,89,96) : RGB(227,230,237)), 3.2f);
    g.DrawEllipse(&track, 3, 3, 38, 38);
    if (badge.level > 0) {
        Pen charge(color(badge.faded || badge.disconnected ? grey : ringColor(badge)), 3.2f);
        charge.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        g.DrawArc(&charge, 3.f, 3.f, 38.f, 38.f, -90.f, 3.6f * badge.level);
    }
    Pen pen(color(ink), 1.85f);
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    pen.SetLineJoin(LineJoinRound);
    const auto capsule = [&](int left, int top, int w, int h, int d) {
        GraphicsPath p;
        p.AddArc(left, top, d, d, 180, 90);
        p.AddArc(left+w-d, top, d, d, 270, 90);
        p.AddArc(left+w-d, top+h-d, d, d, 0, 90);
        p.AddArc(left, top+h-d, d, d, 90, 90);
        p.CloseFigure();
        g.DrawPath(&pen, &p);
    };
    switch (glyph) {
    case DeviceGlyph::mouse:
        capsule(15, 12, 14, 20, 14);
        g.DrawLine(&pen, 22, 16, 22, 20);
        break;
    case DeviceGlyph::keyboard:
        capsule(11, 15, 22, 14, 5);
        for (int row : {19, 22}) for (int col : {15, 19, 23, 27, 30})
            g.DrawLine(&pen, float(col), float(row), col + 0.15f, float(row));
        g.DrawLine(&pen, 18, 25, 26, 25);
        break;
    case DeviceGlyph::remote:
        capsule(16, 11, 12, 22, 12);
        g.DrawEllipse(&pen, 19, 14, 6, 6);
        for (int col : {20, 24}) for (int row : {24, 27})
            g.DrawLine(&pen, float(col), float(row), col + 0.15f, float(row));
        break;
    case DeviceGlyph::headset:
        g.DrawArc(&pen, 12, 13, 20, 20, 180, 180);
        capsule(12, 22, 5, 9, 4);
        capsule(27, 22, 5, 9, 4);
        break;
    case DeviceGlyph::generic:
        capsule(12, 16, 18, 12, 4);
        g.DrawLine(&pen, 33, 20, 33, 24);
        g.DrawLine(&pen, 16, 22, 24, 22);
        break;
    }
}

COLORREF batteryColor(const Badge& badge) {
    switch (const auto ink = ringColor(badge); ink) {
    case green: return badge.dark ? ink : RGB(19, 117, 65);
    case amber: return badge.dark ? ink : RGB(137, 82, 0);
    case red: return badge.dark ? RGB(255, 127, 129) : RGB(164, 38, 44);
    case blue: return badge.dark ? RGB(105, 178, 255) : RGB(29, 91, 167);
    default: return badge.dark ? ink : RGB(95, 95, 95);
    }
}

HICON trayNumberIcon(Badge badge, int size) {
    Surface drawing(size);
    if (!drawing.bitmap) return nullptr;
    {
        Gdiplus::Bitmap image(size, size, size * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(drawing.pixels));
        Gdiplus::Graphics paint(&image);
        drawTrayGlyph(paint, size, badge);
    }
    return drawing.toIcon();
}

HICON settingsRingIcon(Badge badge, int size) {
    Surface drawing(size);
    if (!drawing.bitmap) return nullptr;
    drawing.draw(badge, RingStyle::settingsPreview);
    return drawing.toIcon();
}

bool drawRing(HWND window, POINT point, int size, Badge badge, BYTE alpha) {
    Surface drawing(size);
    if (!drawing.bitmap) return false;
    drawing.draw(badge, RingStyle::floating, alpha);
    SIZE dimensions{size, size};
    POINT source{};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    return UpdateLayeredWindow(window, nullptr, &point, &dimensions, drawing.dc, &source, 0, &blend, ULW_ALPHA);
}

Taskbar findTaskbar() {
    Taskbar result;
    const auto window = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!window || !IsWindowVisible(window) || !GetWindowRect(window, &result.bounds)) return {};
    const auto monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    RECT intersection{};
    if (!GetMonitorInfoW(monitor, &info) || !IntersectRect(&intersection, &info.rcMonitor, &result.bounds)) return {};
    const LONG width = result.bounds.right - result.bounds.left, height = result.bounds.bottom - result.bounds.top;
    result.vertical = height > width;
    const LONG thickness = result.vertical ? intersection.right - intersection.left : intersection.bottom - intersection.top;
    if (thickness < 12) return {};
    const auto tray = FindWindowExW(window, nullptr, L"TrayNotifyWnd", nullptr);
    if (!tray || !GetWindowRect(tray, &result.tray)) return {};
    RECT trayIntersection{};
    if (!IntersectRect(&trayIntersection, &result.bounds, &result.tray)) return {};
    if (!result.vertical) {
        TrayLeft extent{result.tray, result.tray.left};
        EnumChildWindows(tray, includeTrayChildren, reinterpret_cast<LPARAM>(&extent));
        result.tray.left = extent.left;
    }
    result.window = window;
    return result;
}

bool coveredByTaskbar(HWND ring, HWND taskbar) {
    for (HWND above = GetWindow(ring, GW_HWNDPREV); above; above = GetWindow(above, GW_HWNDPREV)) {
        if (above == taskbar) return true;
    }
    return false;
}

bool fullscreenOn(const RECT& taskbar) {
    const HWND front = GetForegroundWindow();
    if (!front || !IsWindowVisible(front) || IsIconic(front)) return false;
    const auto display = MonitorFromRect(&taskbar, MONITOR_DEFAULTTONEAREST);
    if (display != MonitorFromWindow(front, MONITOR_DEFAULTTONEAREST)) return false;
    wchar_t type[64]{};
    GetClassNameW(front, type, std::size(type));
    if (wcscmp(type, L"Progman") == 0 || wcscmp(type, L"WorkerW") == 0
        || wcscmp(type, L"Shell_TrayWnd") == 0 || wcscmp(type, L"PbtNativePanel") == 0) return false;
    MONITORINFO screen{};
    screen.cbSize = sizeof(screen);
    RECT bounds{};
    if (!GetMonitorInfoW(display, &screen) || !GetWindowRect(front, &bounds)) return false;
    const auto edge = screen.rcMonitor;
    return bounds.left <= edge.left + 2 && bounds.top <= edge.top + 2
        && bounds.right >= edge.right - 2 && bounds.bottom >= edge.bottom - 2;
}

} // namespace pbt
