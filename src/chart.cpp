/*
 * chart.cpp - GDI+ chart control for SWQ Rework/Defect Log
 *
 * Modern anti-aliased chart rendering using GDI+ (C++).
 * Public API remains extern "C" for seamless integration with the C codebase.
 */

#include "../include/chart.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <commctrl.h>   /* Tooltip control */
#include <wingdi.h>     /* AlphaBlend */

/* GDI+ headers */
#include <objidl.h>
#include <gdiplus.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

using namespace Gdiplus;

static float g_chart_ui_scale = 1.0f;

extern "C" void chart_set_ui_scale(float scale)
{
    if (scale < 0.5f) scale = 0.5f;
    if (scale > 4.0f) scale = 4.0f;
    g_chart_ui_scale = scale;
}

static REAL chart_pt(REAL base)
{
    return base * g_chart_ui_scale;
}

static float chart_px(float base)
{
    return base * g_chart_ui_scale;
}

/* ---- GDI+ Startup / Shutdown -------------------------------------------- */

static ULONG_PTR s_gdiplus_token = 0;

static void gdiplus_init()
{
    if (s_gdiplus_token) return;
    GdiplusStartupInput si;
    GdiplusStartup(&s_gdiplus_token, &si, nullptr);
}

/* GDI+ shutdown is handled automatically by the OS when the process exits.
 * Explicit shutdown can cause crashes if any GDI+ objects are still alive. */

/* ---- Color Palette ------------------------------------------------------ */

static const Color PALETTE[] = {
    Color(255, 66, 133, 244),    /* Blue */
    Color(255, 234, 67, 53),     /* Red */
    Color(255, 52, 168, 83),     /* Green */
    Color(255, 251, 188, 4),     /* Gold */
    Color(255, 171, 71, 188),    /* Purple */
    Color(255, 0, 172, 193),     /* Teal */
    Color(255, 255, 112, 67),    /* Deep Orange */
    Color(255, 158, 157, 36),    /* Olive */
    Color(255, 255, 167, 38),    /* Orange */
    Color(255, 121, 134, 203),   /* Indigo Light */
    Color(255, 77, 182, 172),    /* Teal Light */
    Color(255, 240, 98, 146),    /* Pink */
};
static const int PALETTE_COUNT = sizeof(PALETTE) / sizeof(PALETTE[0]);

struct ChartThemeColors {
    Color bg;
    Color text;
    Color axis;
    Color grid;
    Color cumline;
    Color thresh;
    Color nodata;
    Color border;
    Color shadow;
    Color card_top;
    Color card_bot;
    Color title;
    Color accent;
    Color page;
};

static ChartThemeColors g_ct;
static bool g_theme_inited = false;

static void chart_apply_theme(int mode)
{
    g_theme_inited = true;
    if (mode == 2) {
        g_ct.bg = Color(255, 0, 0, 0);
        g_ct.text = Color(255, 255, 255, 255);
        g_ct.axis = Color(255, 255, 255, 0);
        g_ct.grid = Color(255, 64, 64, 64);
        g_ct.cumline = Color(255, 255, 176, 0);
        g_ct.thresh = Color(255, 255, 255, 0);
        g_ct.nodata = Color(255, 220, 220, 220);
        g_ct.border = Color(255, 255, 255, 255);
        g_ct.shadow = Color(40, 255, 255, 255);
        g_ct.card_top = Color(255, 0, 0, 0);
        g_ct.card_bot = Color(255, 12, 12, 12);
        g_ct.title = Color(255, 255, 255, 0);
        g_ct.accent = Color(255, 255, 255, 0);
        g_ct.page = Color(255, 0, 0, 0);
    } else if (mode == 0) {
        g_ct.bg = Color(255, 250, 251, 254);
        g_ct.text = Color(255, 40, 40, 50);
        g_ct.axis = Color(255, 130, 135, 145);
        g_ct.grid = Color(255, 232, 234, 240);
        g_ct.cumline = Color(255, 220, 50, 50);
        g_ct.thresh = Color(255, 100, 180, 100);
        g_ct.nodata = Color(255, 160, 165, 175);
        g_ct.border = Color(255, 215, 218, 228);
        g_ct.shadow = Color(30, 0, 0, 0);
        g_ct.card_top = Color(255, 255, 255, 255);
        g_ct.card_bot = Color(255, 248, 249, 252);
        g_ct.title = Color(255, 30, 30, 45);
        g_ct.accent = Color(255, 0, 120, 212);
        g_ct.page = Color(255, 245, 246, 250);
    } else {
        g_ct.bg = Color(255, 40, 43, 54);
        g_ct.text = Color(255, 230, 232, 240);
        g_ct.axis = Color(255, 168, 174, 188);
        g_ct.grid = Color(255, 62, 66, 78);
        g_ct.cumline = Color(255, 255, 130, 120);
        g_ct.thresh = Color(255, 130, 210, 150);
        g_ct.nodata = Color(255, 170, 176, 190);
        g_ct.border = Color(255, 78, 84, 98);
        g_ct.shadow = Color(50, 0, 0, 0);
        g_ct.card_top = Color(255, 48, 52, 64);
        g_ct.card_bot = Color(255, 36, 39, 50);
        g_ct.title = Color(255, 236, 238, 245);
        g_ct.accent = Color(255, 90, 170, 235);
        g_ct.page = Color(255, 32, 34, 42);
    }
}

static void chart_ensure_theme(void)
{
    if (!g_theme_inited)
        chart_apply_theme(0);
}

extern "C" void chart_set_theme_mode(int mode)
{
    if (mode < 0) mode = 0;
    if (mode > 2) mode = 2;
    chart_apply_theme(mode);
}

extern "C" void chart_set_dark_theme(bool dark)
{
    chart_apply_theme(dark ? 1 : 0);
}

/* ---- Helpers ------------------------------------------------------------ */

static Color lighter(const Color &c, int amount)
{
    int r = (std::min)(255, (int)c.GetR() + amount);
    int g = (std::min)(255, (int)c.GetG() + amount);
    int b = (std::min)(255, (int)c.GetB() + amount);
    return Color(255, r, g, b);
}

static Color darker(const Color &c, int amount)
{
    int r = (std::max)(0, (int)c.GetR() - amount);
    int g = (std::max)(0, (int)c.GetG() - amount);
    int b = (std::max)(0, (int)c.GetB() - amount);
    return Color(255, r, g, b);
}

static Color with_alpha(const Color &c, int alpha)
{
    return Color(alpha, c.GetR(), c.GetG(), c.GetB());
}

static void truncate_label(const char *src, char *dst, int max_chars)
{
    if (!src || max_chars <= 0) { dst[0] = '\0'; return; }
    if ((int)strlen(src) <= max_chars) {
        strncpy(dst, src, max_chars + 1);
        dst[max_chars] = '\0';
    } else {
        if (max_chars >= 3) {
            strncpy(dst, src, max_chars - 2);
            dst[max_chars - 2] = '.';
            dst[max_chars - 1] = '.';
        } else {
            strncpy(dst, src, max_chars);
        }
        dst[max_chars] = '\0';
    }
}

/* ANSI to wide string helper (stack buffer) */
static void to_wide(const char *src, WCHAR *dst, int dst_count)
{
    MultiByteToWideChar(CP_ACP, 0, src, -1, dst, dst_count);
}

static double find_max(const double *values, int count)
{
    double mx = 0;
    for (int i = 0; i < count; i++)
        if (values[i] > mx) mx = values[i];
    return mx > 0 ? mx : 1.0;
}

static double find_sum(const double *values, int count)
{
    double s = 0;
    for (int i = 0; i < count; i++) s += values[i];
    return s;
}

/* ---- Helper: draw a bar with rounded top corners ------------------------ */

static void draw_rounded_bar(Graphics &gfx, float x, float y, float w, float h,
                              const Color &base, float radius = 4.0f)
{
    if (h <= 0 || w <= 0) return;
    if (radius > w / 2) radius = w / 2;
    if (radius > h) radius = h;

    GraphicsPath path;
    /* Top-left arc */
    path.AddArc(x, y, radius * 2, radius * 2, 180, 90);
    /* Top-right arc */
    path.AddArc(x + w - radius * 2, y, radius * 2, radius * 2, 270, 90);
    /* Bottom-right corner (square) */
    path.AddLine(x + w, y + h, x, y + h);
    path.CloseFigure();

    /* Gradient fill */
    LinearGradientBrush br(
        PointF(x, y), PointF(x, y + h + 1),
        lighter(base, 40), darker(base, 20));
    gfx.FillPath(&br, &path);

    /* Subtle left highlight for 3D depth */
    if (w >= 12 && h > 4) {
        float hw = w * 0.2f;
        GraphicsPath hi_path;
        hi_path.AddArc(x, y, radius * 2, radius * 2, 180, 90);
        hi_path.AddLine(x + radius, y, x + hw, y);
        hi_path.AddLine(x + hw, y + h, x, y + h);
        hi_path.CloseFigure();
        SolidBrush hi_br(with_alpha(Color(255, 255, 255, 255), 60));
        gfx.FillPath(&hi_br, &hi_path);
    }

    /* Subtle top edge */
    Pen edge_pen(darker(base, 30), 1.0f);
    GraphicsPath top_path;
    top_path.AddArc(x, y, radius * 2, radius * 2, 180, 90);
    top_path.AddArc(x + w - radius * 2, y, radius * 2, radius * 2, 270, 90);
    gfx.DrawPath(&edge_pen, &top_path);
}

/* ---- Hit-test info for tooltips ----------------------------------------- */

struct HitRect {
    RectF rect;
    char text[128];
};

/* Per-control extra data stored alongside ChartData */
struct ChartExtra {
    HWND tooltip;
    std::vector<HitRect> hits;
    int last_hit_index;
    /* Fade-in animation */
    BYTE fade_alpha;
    bool fade_active;
};

static ChartExtra *get_extra(HWND hwnd)
{
    return (ChartExtra *)GetPropA(hwnd, "ChartExtra");
}

static void update_tooltip(HWND hwnd, ChartExtra *ex, int mx, int my)
{
    if (!ex || !ex->tooltip) return;

    int hit = -1;
    PointF pt((float)mx, (float)my);
    for (int i = 0; i < (int)ex->hits.size(); i++) {
        if (ex->hits[i].rect.Contains(pt)) { hit = i; break; }
    }

    if (hit == ex->last_hit_index) return;
    ex->last_hit_index = hit;

    TOOLINFOA ti = {};
    ti.cbSize = sizeof(ti);
    ti.hwnd = hwnd;
    ti.uId = 1;

    if (hit >= 0) {
        SendMessageA(ex->tooltip, TTM_UPDATETIPTEXTA, 0, (LPARAM)&ti);
        ti.lpszText = ex->hits[hit].text;
        SendMessageA(ex->tooltip, TTM_UPDATETIPTEXTA, 0, (LPARAM)&ti);
        SendMessageA(ex->tooltip, TTM_TRACKACTIVATE, TRUE, (LPARAM)&ti);
        POINT screen_pt = { mx, my };
        ClientToScreen(hwnd, &screen_pt);
        SendMessageA(ex->tooltip, TTM_TRACKPOSITION, 0,
                     MAKELPARAM(screen_pt.x + 15, screen_pt.y + 15));
    } else {
        SendMessageA(ex->tooltip, TTM_TRACKACTIVATE, FALSE, (LPARAM)&ti);
    }
}

/* ---- Draw rounded rectangle card background ----------------------------- */

static void draw_card_background(Graphics &gfx, int w, int h)
{
    /* Card shadow */
    GraphicsPath shadow_path;
    int sr = 10;
    shadow_path.AddArc(2, 2, sr, sr, 180, 90);
    shadow_path.AddArc(w - sr - 1, 2, sr, sr, 270, 90);
    shadow_path.AddArc(w - sr - 1, h - sr - 1, sr, sr, 0, 90);
    shadow_path.AddArc(2, h - sr - 1, sr, sr, 90, 90);
    shadow_path.CloseFigure();
    SolidBrush shadow_br(g_ct.shadow);
    gfx.FillPath(&shadow_br, &shadow_path);

    /* Card body */
    GraphicsPath card_path;
    int cr = 8;
    card_path.AddArc(0, 0, cr, cr, 180, 90);
    card_path.AddArc(w - cr - 2, 0, cr, cr, 270, 90);
    card_path.AddArc(w - cr - 2, h - cr - 2, cr, cr, 0, 90);
    card_path.AddArc(0, h - cr - 2, cr, cr, 90, 90);
    card_path.CloseFigure();

    /* Subtle gradient background. Follows the light or dark theme. */
    chart_ensure_theme();
    LinearGradientBrush bg_br(
        Point(0, 0), Point(0, h),
        g_ct.card_top, g_ct.card_bot);
    gfx.FillPath(&bg_br, &card_path);

    /* Border */
    Pen border_pen(g_ct.border, 1.0f);
    gfx.DrawPath(&border_pen, &card_path);
}

/* ---- Draw Title --------------------------------------------------------- */

static int draw_title(Graphics &gfx, int w, const char *title)
{
    if (!title || !title[0]) return 0;

    WCHAR wtitle[256];
    to_wide(title, wtitle, 256);

    Font font(L"Segoe UI", chart_pt(11.0f), FontStyleBold, UnitPoint);
    chart_ensure_theme();
    SolidBrush br(g_ct.title);
    StringFormat sf;
    sf.SetAlignment(StringAlignmentNear);
    sf.SetLineAlignment(StringAlignmentNear);
    sf.SetTrimming(StringTrimmingEllipsisCharacter);

    RectF title_rc(chart_px(12.0f), chart_px(8.0f),
                   (REAL)w - chart_px(24.0f), chart_px(24.0f));
    gfx.DrawString(wtitle, -1, &font, title_rc, &sf, &br);

    /* Subtle accent line under title */
    Pen accent(g_ct.accent, 2.0f);
    gfx.DrawLine(&accent, chart_px(12.0f), chart_px(32.0f),
                 chart_px(80.0f), chart_px(32.0f));

    return (int)(chart_px(38.0f) + 0.5f);
}

/* ---- Draw "No Data" ----------------------------------------------------- */

static void draw_no_data(Graphics &gfx, const RectF &area)
{
    Font font(L"Segoe UI", chart_pt(11.0f), FontStyleItalic, UnitPoint);
    SolidBrush br(g_ct.nodata);
    StringFormat sf;
    sf.SetAlignment(StringAlignmentCenter);
    sf.SetLineAlignment(StringAlignmentCenter);
    gfx.DrawString(L"No Data Available", -1, &font, area, &sf, &br);
}

/* ---- BAR CHART ---------------------------------------------------------- */

static void draw_bar(Graphics &gfx, const RectF &area, ChartData *data,
                     std::vector<HitRect> *hits = nullptr)
{
    if (data->count == 0) { draw_no_data(gfx, area); return; }

    float ml = chart_px(50), mr = chart_px(15), mt = chart_px(10), mb = chart_px(55);
    float chart_x = area.X + ml;
    float chart_y = area.Y + mt;
    float cw = area.Width - ml - mr;
    float ch = area.Height - mt - mb;
    if (cw < 20 || ch < 20) return;

    double max_val = find_max(data->values, data->count);

    Font label_font(L"Segoe UI", chart_pt(8.0f), FontStyleBold, UnitPoint);
    Font value_font(L"Segoe UI", chart_pt(8.0f), FontStyleBold, UnitPoint);
    StringFormat sf_center;
    sf_center.SetAlignment(StringAlignmentCenter);
    sf_center.SetLineAlignment(StringAlignmentCenter);
    StringFormat sf_right;
    sf_right.SetAlignment(StringAlignmentFar);
    sf_right.SetLineAlignment(StringAlignmentCenter);

    /* Grid lines */
    Pen grid_pen(g_ct.grid, 1.0f);
    grid_pen.SetDashStyle(DashStyleDot);
    Pen axis_pen(g_ct.axis, 1.0f);
    SolidBrush axis_br(g_ct.axis);

    int grid_lines = 4;
    for (int i = 0; i <= grid_lines; i++) {
        float y = chart_y + ch - (float)i / grid_lines * ch;
        double val = (double)i / grid_lines * max_val;
        char lbl[16];
        snprintf(lbl, sizeof(lbl), "%.0f", val);
        WCHAR wlbl[16];
        to_wide(lbl, wlbl, 16);

        RectF lr(area.X, y - chart_px(8), ml - chart_px(4), chart_px(16));
        gfx.DrawString(wlbl, -1, &label_font, lr, &sf_right, &axis_br);

        if (i > 0 && i < grid_lines)
            gfx.DrawLine(&grid_pen, chart_x, y, chart_x + cw, y);
    }

    /* Axes */
    gfx.DrawLine(&axis_pen, chart_x, chart_y, chart_x, chart_y + ch);
    gfx.DrawLine(&axis_pen, chart_x, chart_y + ch, chart_x + cw, chart_y + ch);

    /* Bars */
    float gap = chart_px(6);
    float bar_w = (cw - gap * (data->count + 1)) / data->count;
    if (bar_w < chart_px(8)) bar_w = chart_px(8);
    if (bar_w > chart_px(60)) bar_w = chart_px(60);

    /* Dynamic label char limit based on bar width */
    int label_chars = (int)(bar_w / 6);
    if (label_chars < 4) label_chars = 4;
    if (label_chars > 14) label_chars = 14;
    /* Skip labels if too many bars are crammed */
    int label_step = 1;
    if (data->count > 0 && (bar_w + gap) < 25) {
        label_step = (int)(25 / (bar_w + gap)) + 1;
    }

    float total_bw = data->count * (bar_w + gap) + gap;
    float bsx = chart_x + (cw - total_bw) / 2 + gap;

    for (int i = 0; i < data->count; i++) {
        float bar_h = (float)(data->values[i] / max_val * ch);
        if (bar_h < 1 && data->values[i] > 0) bar_h = 1;

        float x1 = bsx + i * (bar_w + gap);
        float y1 = chart_y + ch - bar_h;

        /* Rounded-top bar */
        if (bar_h > 0) {
            Color base = PALETTE[i % PALETTE_COUNT];
            draw_rounded_bar(gfx, x1, y1, bar_w, bar_h, base);
        }

        /* Hit rect for tooltip */
        if (hits) {
            HitRect hr;
            hr.rect = RectF(x1, y1, bar_w, bar_h);
            snprintf(hr.text, sizeof(hr.text), "%s: %.0f",
                     data->labels[i], data->values[i]);
            hits->push_back(hr);
        }

        /* Value on top */
        char val_str[16];
        snprintf(val_str, sizeof(val_str), "%.0f", data->values[i]);
        WCHAR wval[16];
        to_wide(val_str, wval, 16);
        RectF vr(x1 - chart_px(4), y1 - chart_px(18), bar_w + chart_px(8), chart_px(16));
        SolidBrush text_br(g_ct.text);
        gfx.DrawString(wval, -1, &value_font, vr, &sf_center, &text_br);

        /* X-axis label (skip some if too dense) */
        if (i % label_step == 0) {
            char trunc[16];
            truncate_label(data->labels[i], trunc, label_chars);
            WCHAR wtrunc[16];
            to_wide(trunc, wtrunc, 16);
            RectF xlr(x1 - gap, chart_y + ch + 4, bar_w + 2 * gap, 48);
            gfx.DrawString(wtrunc, -1, &label_font, xlr, &sf_center, &axis_br);
        }
    }
}

/* ---- PIE CHART ---------------------------------------------------------- */

static void draw_pie(Graphics &gfx, const RectF &area, ChartData *data,
                     std::vector<HitRect> *hits = nullptr)
{
    if (data->count == 0) { draw_no_data(gfx, area); return; }

    double total = find_sum(data->values, data->count);
    if (total <= 0) { draw_no_data(gfx, area); return; }

    float area_w = area.Width;
    float area_h = area.Height;

    /* Pie left, legend right */
    float legend_w = chart_px(170);
    float pie_area_w = area_w - legend_w;
    float diameter = (std::min)(pie_area_w, area_h) - chart_px(20);
    if (diameter < 40) diameter = 40;

    float pcx = area.X + pie_area_w / 2;
    float pcy = area.Y + area_h / 2;
    float rad = diameter / 2;

    RectF pie_rc(pcx - rad, pcy - rad, diameter, diameter);

    /* Draw shadow under pie */
    RectF shadow_rc(pcx - rad + 3, pcy - rad + 3, diameter, diameter);
    SolidBrush shadow_br(Color(30, 0, 0, 0));
    gfx.FillEllipse(&shadow_br, shadow_rc);

    /* Draw slices and build hit rects */
    float start_angle = -90.0f; /* Start from top */
    for (int i = 0; i < data->count; i++) {
        float sweep = (float)(data->values[i] / total * 360.0);
        if (sweep < 0.5f && data->values[i] > 0) sweep = 0.5f;

        Color base = PALETTE[i % PALETTE_COUNT];

        /* Gradient brush for slice */
        GraphicsPath slice_path;
        slice_path.AddPie(pie_rc.X, pie_rc.Y, pie_rc.Width, pie_rc.Height,
                          start_angle, sweep);

        PathGradientBrush pgb(&slice_path);
        pgb.SetCenterColor(lighter(base, 30));
        int surround_count = 1;
        Color surround = darker(base, 10);
        pgb.SetSurroundColors(&surround, &surround_count);
        gfx.FillPath(&pgb, &slice_path);

        /* White separator line between slices */
        Pen sep_pen(Color(255, 255, 255, 255), 2.0f);
        gfx.DrawPie(&sep_pen, pie_rc, start_angle, sweep);

        /* Hit rect for tooltip - approximate as sector bounding box */
        if (hits) {
            double pct = data->values[i] / total * 100.0;
            float mid_angle = start_angle + sweep / 2.0f;
            float mid_rad = mid_angle * (float)M_PI / 180.0f;
            /* Place hit rect around the midpoint of the slice at ~60% radius */
            float hx = pcx + cosf(mid_rad) * rad * 0.6f;
            float hy = pcy + sinf(mid_rad) * rad * 0.6f;
            float hit_size = (std::max)(20.0f, rad * 0.4f);

            HitRect hr;
            hr.rect = RectF(hx - hit_size / 2, hy - hit_size / 2, hit_size, hit_size);
            snprintf(hr.text, sizeof(hr.text), "%s: %.0f (%.1f%%)",
                     data->labels[i], data->values[i], pct);
            hits->push_back(hr);
        }

        start_angle += sweep;
    }

    /* Legend */
    Font legend_font(L"Segoe UI", chart_pt(8.0f), FontStyleRegular, UnitPoint);
    SolidBrush text_br(g_ct.text);
    StringFormat sf;
    sf.SetAlignment(StringAlignmentNear);
    sf.SetLineAlignment(StringAlignmentCenter);
    sf.SetTrimming(StringTrimmingEllipsisCharacter);

    float lx = area.X + pie_area_w + chart_px(8);
    float ly = area.Y + chart_px(10);
    float line_h = chart_px(20);

    for (int i = 0; i < data->count && i < 12; i++) {
        Color base = PALETTE[i % PALETTE_COUNT];

        /* Rounded color swatch */
        SolidBrush swatch_br(base);
        RectF swatch_rc(lx, ly + 3, 12, 12);
        gfx.FillRectangle(&swatch_br, swatch_rc);

        /* Label text */
        double pct = data->values[i] / total * 100.0;
        char legend_text[96];
        char trunc[18];
        truncate_label(data->labels[i], trunc, 14);
        snprintf(legend_text, sizeof(legend_text), "%s  %.0f (%.1f%%)",
                 trunc, data->values[i], pct);
        WCHAR wleg[96];
        to_wide(legend_text, wleg, 96);

        RectF lr(lx + 17, ly, area.X + area.Width - lx - 21, line_h);
        gfx.DrawString(wleg, -1, &legend_font, lr, &sf, &text_br);

        ly += line_h;
    }
}

/* ---- LINE CHART --------------------------------------------------------- */

static void draw_line_chart(Graphics &gfx, const RectF &area, ChartData *data,
                            std::vector<HitRect> *hits = nullptr)
{
    if (data->count == 0) { draw_no_data(gfx, area); return; }

    int nseries = (data->series_count > 1) ? data->series_count : 1;
    if (nseries > MAX_CHART_SERIES) nseries = MAX_CHART_SERIES;
    float legend_h = (nseries > 1) ? chart_px(18) : 0.0f;

    float ml = chart_px(50), mr = chart_px(15), mt = chart_px(10) + legend_h, mb = chart_px(50);
    float chart_x = area.X + ml;
    float chart_y = area.Y + mt;
    float cw = area.Width - ml - mr;
    float ch = area.Height - mt - mb;
    if (cw < 20 || ch < 20) return;

    double max_val = 0;
    for (int s = 0; s < nseries; s++) {
        for (int i = 0; i < data->count; i++) {
            double v = (nseries > 1) ? data->series_values[s][i] : data->values[i];
            if (v > max_val) max_val = v;
        }
    }
    if (nseries > 1 && data->has_overlay) {
        for (int i = 0; i < data->ma_count; i++)
            if (data->ma_values[i] > max_val) max_val = data->ma_values[i];
        for (int i = 0; i < data->forecast_count; i++)
            if (data->forecast_values[i] > max_val) max_val = data->forecast_values[i];
    }
    if (max_val <= 0) max_val = 1.0;

    Font label_font(L"Segoe UI", chart_pt(8.0f), FontStyleBold, UnitPoint);
    StringFormat sf_center;
    sf_center.SetAlignment(StringAlignmentCenter);
    sf_center.SetLineAlignment(StringAlignmentCenter);
    StringFormat sf_right;
    sf_right.SetAlignment(StringAlignmentFar);
    sf_right.SetLineAlignment(StringAlignmentCenter);

    /* Grid */
    Pen grid_pen(g_ct.grid, 1.0f);
    grid_pen.SetDashStyle(DashStyleDot);
    Pen axis_pen(g_ct.axis, 1.0f);
    SolidBrush axis_br(g_ct.axis);

    int grid_lines = 4;
    for (int i = 0; i <= grid_lines; i++) {
        float y = chart_y + ch - (float)i / grid_lines * ch;
        double val = (double)i / grid_lines * max_val;
        char lbl[16];
        snprintf(lbl, sizeof(lbl), "%.0f", val);
        WCHAR wlbl[16];
        to_wide(lbl, wlbl, 16);

        RectF lr(area.X, y - chart_px(8), ml - chart_px(4), chart_px(16));
        gfx.DrawString(wlbl, -1, &label_font, lr, &sf_right, &axis_br);

        if (i > 0 && i < grid_lines)
            gfx.DrawLine(&grid_pen, chart_x, y, chart_x + cw, y);
    }

    /* Axes */
    gfx.DrawLine(&axis_pen, chart_x, chart_y, chart_x, chart_y + ch);
    gfx.DrawLine(&axis_pen, chart_x, chart_y + ch, chart_x + cw, chart_y + ch);

    /* Compute X positions once. Y depends on the series. */
    int n = data->count;
    std::vector<PointF> pts(n);
    for (int i = 0; i < n; i++) {
        if (n > 1)
            pts[i].X = chart_x + (float)i / (n - 1) * cw;
        else
            pts[i].X = chart_x + cw / 2;
        double v0 = (nseries > 1) ? data->series_values[0][i] : data->values[i];
        pts[i].Y = chart_y + ch - (float)(v0 / max_val * ch);
    }

    if (nseries > 1) {
        float lx = chart_x;
        Font legend_font(L"Segoe UI", chart_pt(8.0f), FontStyleBold, UnitPoint);
        StringFormat sf_near;
        sf_near.SetAlignment(StringAlignmentNear);
        sf_near.SetLineAlignment(StringAlignmentCenter);
        for (int s = 0; s < nseries; s++) {
            char trunc[18];
            WCHAR wname[18];
            truncate_label(data->series_names[s], trunc, 14);
            to_wide(trunc, wname, 18);
            SolidBrush swatch(PALETTE[s % PALETTE_COUNT]);
            gfx.FillRectangle(&swatch, RectF(lx, area.Y + chart_px(2), chart_px(10), chart_px(10)));
            RectF lr(lx + chart_px(12), area.Y, chart_px(78), legend_h);
            gfx.DrawString(wname, -1, &legend_font, lr, &sf_near, &axis_br);
            lx += chart_px(92);
            if (lx > chart_x + cw - chart_px(40)) break;
        }
    }

    /* Filled area under the single series. Several lines stay unfilled. */
    if (n >= 2 && nseries == 1) {
        GraphicsPath fill_path;
        fill_path.AddLines(pts.data(), n);
        fill_path.AddLine(pts[n - 1].X, pts[n - 1].Y, pts[n - 1].X, chart_y + ch);
        fill_path.AddLine(pts[n - 1].X, chart_y + ch, pts[0].X, chart_y + ch);
        fill_path.CloseFigure();

        Color fill_top = with_alpha(PALETTE[0], 80);
        Color fill_bot = with_alpha(PALETTE[0], 10);
        LinearGradientBrush fill_br(
            PointF(0, chart_y), PointF(0, chart_y + ch), fill_top, fill_bot);
        gfx.FillPath(&fill_br, &fill_path);
    }

    for (int s = 0; s < nseries; s++) {
        Color base = PALETTE[s % PALETTE_COUNT];
        std::vector<PointF> spts(n);
        for (int i = 0; i < n; i++) {
            double v = (nseries > 1) ? data->series_values[s][i] : data->values[i];
            spts[i].X = pts[i].X;
            spts[i].Y = chart_y + ch - (float)(v / max_val * ch);
        }
        Pen line_pen(base, nseries > 1 ? 2.0f : 3.0f);
        line_pen.SetLineJoin(LineJoinRound);
        line_pen.SetStartCap(LineCapRound);
        line_pen.SetEndCap(LineCapRound);
        if (n >= 2)
            gfx.DrawLines(&line_pen, spts.data(), n);

        for (int i = 0; i < n; i++) {
            float dot = (nseries > 1) ? 3.0f : 4.0f;
            SolidBrush glow_br(with_alpha(base, 40));
            gfx.FillEllipse(&glow_br, spts[i].X - dot - 3, spts[i].Y - dot - 3,
                            (dot + 3) * 2, (dot + 3) * 2);
            SolidBrush white_br(Color(255, 255, 255, 255));
            gfx.FillEllipse(&white_br, spts[i].X - dot, spts[i].Y - dot, dot * 2, dot * 2);
            Pen ring_pen(base, 2.0f);
            gfx.DrawEllipse(&ring_pen, spts[i].X - dot, spts[i].Y - dot, dot * 2, dot * 2);
            if (hits) {
                HitRect hr;
                double v = (nseries > 1) ? data->series_values[s][i] : data->values[i];
                hr.rect = RectF(spts[i].X - 8, spts[i].Y - 8, 16.0f, 16.0f);
                if (nseries > 1)
                    snprintf(hr.text, sizeof(hr.text), "%s %s: %.0f",
                             data->series_names[s], data->labels[i], v);
                else
                    snprintf(hr.text, sizeof(hr.text), "%s: %.0f", data->labels[i], v);
                hits->push_back(hr);
            }
        }
        if (s == 0) {
            for (int i = 0; i < n; i++)
                pts[i].Y = spts[i].Y;
        }
    }

    /* Moving average overlay */
    if (data->has_overlay && data->ma_count > 1) {
        Pen ma_pen(Color(255, 255, 140, 0), 2.0f);
        ma_pen.SetDashStyle(DashStyleDash);
        std::vector<PointF> ma_pts;
        for (int i = 0; i < data->ma_count; i++) {
            int idx = data->ma_start_index + i;
            if (idx < 0 || idx >= n) continue;
            float my = chart_y + ch - (float)(data->ma_values[i] / max_val * ch);
            ma_pts.push_back(PointF(pts[idx].X, my));
        }
        if ((int)ma_pts.size() >= 2)
            gfx.DrawLines(&ma_pen, ma_pts.data(), (int)ma_pts.size());
    }

    /* Forecast overlay */
    if (data->has_overlay && data->forecast_count > 0 && n > 0) {
        Pen fc_pen(Color(255, 220, 50, 50), 2.0f);
        fc_pen.SetDashStyle(DashStyleDot);

        float last_x = pts[n - 1].X;
        float last_y = pts[n - 1].Y;
        float x_step = n > 1 ? (pts[n - 1].X - pts[0].X) / (n - 1) : cw / 4;

        std::vector<PointF> fc_pts;
        fc_pts.push_back(PointF(last_x, last_y));
        for (int i = 0; i < data->forecast_count; i++) {
            float fx = last_x + x_step * (i + 1);
            if (fx > chart_x + cw) fx = chart_x + cw;
            float fy = chart_y + ch - (float)(data->forecast_values[i] / max_val * ch);
            if (fy < chart_y) fy = chart_y;
            fc_pts.push_back(PointF(fx, fy));
        }
        if ((int)fc_pts.size() >= 2)
            gfx.DrawLines(&fc_pen, fc_pts.data(), (int)fc_pts.size());
    }

    /* X-axis labels */
    int label_step = 1;
    if (n > 12) label_step = (n + 5) / 6;

    for (int i = 0; i < n; i += label_step) {
        char trunc[14];
        truncate_label(data->labels[i], trunc, 12);
        WCHAR wtrunc[14];
        to_wide(trunc, wtrunc, 14);
        RectF xlr(pts[i].X - chart_px(30), chart_y + ch + chart_px(3), chart_px(60), chart_px(42));
        gfx.DrawString(wtrunc, -1, &label_font, xlr, &sf_center, &axis_br);
    }
}

/* ---- PARETO CHART ------------------------------------------------------- */

static void draw_pareto(Graphics &gfx, const RectF &area, ChartData *data,
                        std::vector<HitRect> *hits = nullptr)
{
    if (data->count == 0) { draw_no_data(gfx, area); return; }

    float ml = chart_px(50), mr = chart_px(45), mt = chart_px(10), mb = chart_px(55);
    float chart_x = area.X + ml;
    float chart_y = area.Y + mt;
    float cw = area.Width - ml - mr;
    float ch = area.Height - mt - mb;
    if (cw < 40 || ch < 40) return;

    double max_val = find_max(data->values, data->count);

    Font label_font(L"Segoe UI", chart_pt(8.0f), FontStyleBold, UnitPoint);
    StringFormat sf_center;
    sf_center.SetAlignment(StringAlignmentCenter);
    sf_center.SetLineAlignment(StringAlignmentCenter);
    StringFormat sf_right;
    sf_right.SetAlignment(StringAlignmentFar);
    sf_right.SetLineAlignment(StringAlignmentCenter);
    StringFormat sf_left;
    sf_left.SetAlignment(StringAlignmentNear);
    sf_left.SetLineAlignment(StringAlignmentCenter);

    /* Grid */
    Pen grid_pen(g_ct.grid, 1.0f);
    grid_pen.SetDashStyle(DashStyleDot);
    Pen axis_pen(g_ct.axis, 1.0f);
    SolidBrush axis_br(g_ct.axis);
    SolidBrush cum_br(g_ct.cumline);

    int grid_lines = 4;
    for (int i = 0; i <= grid_lines; i++) {
        float y = chart_y + ch - (float)i / grid_lines * ch;
        double val = (double)i / grid_lines * max_val;
        char lbl[16];
        snprintf(lbl, sizeof(lbl), "%.0f", val);
        WCHAR wlbl[16];
        to_wide(lbl, wlbl, 16);

        RectF lr(area.X, y - chart_px(8), ml - chart_px(4), chart_px(16));
        gfx.DrawString(wlbl, -1, &label_font, lr, &sf_right, &axis_br);

        if (i > 0 && i < grid_lines)
            gfx.DrawLine(&grid_pen, chart_x, y, chart_x + cw, y);
    }

    /* Right Y-axis (percentage) */
    for (int i = 0; i <= grid_lines; i++) {
        float y = chart_y + ch - (float)i / grid_lines * ch;
        double pct = (double)i / grid_lines * 100.0;
        char lbl[16];
        snprintf(lbl, sizeof(lbl), "%.0f%%", pct);
        WCHAR wlbl[16];
        to_wide(lbl, wlbl, 16);

        RectF lr(chart_x + cw + chart_px(4), y - chart_px(8), mr - chart_px(4), chart_px(16));
        gfx.DrawString(wlbl, -1, &label_font, lr, &sf_left, &cum_br);
    }

    /* Axes */
    gfx.DrawLine(&axis_pen, chart_x, chart_y, chart_x, chart_y + ch);
    gfx.DrawLine(&axis_pen, chart_x, chart_y + ch, chart_x + cw, chart_y + ch);
    gfx.DrawLine(&axis_pen, chart_x + cw, chart_y, chart_x + cw, chart_y + ch);

    /* 80% threshold. Quality Report can turn this off. Other Pareto charts leave it on. */
    if (data->show_80_20_line) {
        float y80 = chart_y + ch - 0.80f * ch;
        Pen thresh_pen(g_ct.thresh, 1.5f);
        thresh_pen.SetDashStyle(DashStyleDash);
        gfx.DrawLine(&thresh_pen, chart_x, y80, chart_x + cw, y80);
    }

    /* Bars with gradient */
    float gap = chart_px(5);
    float bar_w = (cw - gap * (data->count + 1)) / data->count;
    if (bar_w < chart_px(8)) bar_w = chart_px(8);
    if (bar_w > chart_px(50)) bar_w = chart_px(50);

    float total_bw = data->count * (bar_w + gap) + gap;
    float bsx = chart_x + (cw - total_bw) / 2 + gap;

    /* Dynamic label char limit and step for pareto */
    int label_chars = (int)(bar_w / 6);
    if (label_chars < 4) label_chars = 4;
    if (label_chars > 12) label_chars = 12;
    int label_step = 1;
    if (data->count > 0 && (bar_w + gap) < 25) {
        label_step = (int)(25 / (bar_w + gap)) + 1;
    }

    for (int i = 0; i < data->count; i++) {
        float bar_h = (float)(data->values[i] / max_val * ch);
        if (bar_h < 1 && data->values[i] > 0) bar_h = 1;

        float x1 = bsx + i * (bar_w + gap);
        float y1 = chart_y + ch - bar_h;

        /* Rounded-top bar */
        if (bar_h > 0) {
            Color base = PALETTE[i % PALETTE_COUNT];
            draw_rounded_bar(gfx, x1, y1, bar_w, bar_h, base);
        }

        /* Hit rect for tooltip */
        if (hits) {
            HitRect hr;
            hr.rect = RectF(x1, y1, bar_w, bar_h);
            double cum_pct = (i < data->count) ? data->cumulative_pct[i] : 0;
            snprintf(hr.text, sizeof(hr.text), "%s: %.0f (cum %.0f%%)",
                     data->labels[i], data->values[i], cum_pct);
            hits->push_back(hr);
        }

        /* X-axis label (skip some if too dense) */
        if (i % label_step == 0) {
            char trunc[16];
            truncate_label(data->labels[i], trunc, label_chars);
            WCHAR wtrunc[16];
            to_wide(trunc, wtrunc, 16);
            RectF xlr(x1 - gap, chart_y + ch + 4, bar_w + 2 * gap, 48);
            gfx.DrawString(wtrunc, -1, &label_font, xlr, &sf_center, &axis_br);
        }
    }

    /* Cumulative percentage line */
    if (data->count > 1) {
        Pen cum_pen(g_ct.cumline, 2.5f);
        cum_pen.SetLineJoin(LineJoinRound);

        std::vector<PointF> cum_pts(data->count);
        for (int i = 0; i < data->count; i++) {
            cum_pts[i].X = bsx + i * (bar_w + gap) + bar_w / 2;
            cum_pts[i].Y = chart_y + ch - (float)(data->cumulative_pct[i] / 100.0 * ch);
        }
        gfx.DrawLines(&cum_pen, cum_pts.data(), data->count);

        /* Markers on cumulative line */
        for (int i = 0; i < data->count; i++) {
            SolidBrush marker_br(g_ct.cumline);
            gfx.FillEllipse(&marker_br,
                          cum_pts[i].X - 4, cum_pts[i].Y - 4, 8.0f, 8.0f);
            SolidBrush white_br(Color(255, 255, 255, 255));
            gfx.FillEllipse(&white_br,
                          cum_pts[i].X - 2, cum_pts[i].Y - 2, 4.0f, 4.0f);
        }
    }
}

/* ---- Window Procedure --------------------------------------------------- */

static LRESULT CALLBACK ChartWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_CREATE: {
        ChartData *cd = (ChartData *)calloc(1, sizeof(ChartData));
        SetWindowLongPtrA(hwnd, GWLP_USERDATA, (LONG_PTR)cd);

        /* Create tooltip and extra data */
        ChartExtra *ex = new ChartExtra();
        ex->last_hit_index = -1;
        ex->fade_alpha = 255;
        ex->fade_active = false;
        ex->tooltip = CreateWindowExA(WS_EX_TOPMOST, TOOLTIPS_CLASSA, NULL,
            WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
            CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
            hwnd, NULL, NULL, NULL);
        if (ex->tooltip) {
            TOOLINFOA ti = {};
            ti.cbSize = sizeof(ti);
            ti.uFlags = TTF_IDISHWND;
            ti.hwnd = hwnd;
            ti.uId = 1;
            ti.lpszText = (LPSTR)"";
            SendMessageA(ex->tooltip, TTM_ADDTOOLA, 0, (LPARAM)&ti);
            SendMessageA(ex->tooltip, TTM_SETMAXTIPWIDTH, 0, 300);
        }
        SetPropA(hwnd, "ChartExtra", (HANDLE)ex);
        return 0;
    }

    case WM_DESTROY: {
        ChartData *cd = (ChartData *)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
        if (cd) free(cd);
        SetWindowLongPtrA(hwnd, GWLP_USERDATA, 0);

        ChartExtra *ex = get_extra(hwnd);
        if (ex) {
            if (ex->tooltip) DestroyWindow(ex->tooltip);
            delete ex;
        }
        RemovePropA(hwnd, "ChartExtra");
        return 0;
    }

    case WM_MOUSEMOVE: {
        ChartExtra *ex = get_extra(hwnd);
        if (ex) {
            /* Request WM_MOUSELEAVE tracking */
            TRACKMOUSEEVENT tme = {};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);

            int mx = (int)(short)LOWORD(lParam);
            int my = (int)(short)HIWORD(lParam);
            update_tooltip(hwnd, ex, mx, my);
        }
        return 0;
    }

    case WM_MOUSELEAVE: {
        ChartExtra *ex = get_extra(hwnd);
        if (ex) {
            ex->last_hit_index = -1;
            if (ex->tooltip) {
                TOOLINFOA ti = {};
                ti.cbSize = sizeof(ti);
                ti.hwnd = hwnd;
                ti.uId = 1;
                SendMessageA(ex->tooltip, TTM_TRACKACTIVATE, FALSE, (LPARAM)&ti);
            }
        }
        return 0;
    }

    case WM_TIMER: {
        if (wParam == 1) { /* Fade-in timer */
            ChartExtra *ex = get_extra(hwnd);
            if (ex && ex->fade_active) {
                if (ex->fade_alpha < 245) {
                    ex->fade_alpha += 15;
                } else {
                    ex->fade_alpha = 255;
                    ex->fade_active = false;
                    KillTimer(hwnd, 1);
                }
                InvalidateRect(hwnd, NULL, FALSE);
            } else {
                KillTimer(hwnd, 1);
            }
        }
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);

        RECT rc;
        GetClientRect(hwnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;

        /* Double buffer */
        HDC memDC = CreateCompatibleDC(hdc);
        HBITMAP memBmp = CreateCompatibleBitmap(hdc, w, h);
        HBITMAP oldBmp = (HBITMAP)SelectObject(memDC, memBmp);

        /* Use GDI+ on the memory DC */
        {
            Graphics gfx(memDC);
            gfx.SetSmoothingMode(SmoothingModeHighQuality);
            gfx.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
            gfx.SetCompositingQuality(CompositingQualityHighQuality);

            /* Clear to the theme page color */
            chart_ensure_theme();
            gfx.Clear(g_ct.page);

            /* Card background */
            draw_card_background(gfx, w, h);

            ChartData *cd = (ChartData *)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
            ChartExtra *ex = get_extra(hwnd);
            if (cd) {
                int title_h = draw_title(gfx, w, cd->title);

                RectF chart_area(6.0f, (float)title_h, (float)(w - 12), (float)(h - title_h - 6));

                /* Collect hit rects for tooltips */
                std::vector<HitRect> hits;

                if (cd->count > 0) {
                    switch (cd->type) {
                    case CHART_BAR:    draw_bar(gfx, chart_area, cd, &hits);        break;
                    case CHART_PIE:    draw_pie(gfx, chart_area, cd, &hits);        break;
                    case CHART_LINE:   draw_line_chart(gfx, chart_area, cd, &hits); break;
                    case CHART_PARETO: draw_pareto(gfx, chart_area, cd, &hits);     break;
                    }
                } else {
                    draw_no_data(gfx, chart_area);
                }

                if (ex) ex->hits = std::move(hits);
            }
        } /* Graphics destructor flushes to memDC */

        /* Apply fade-in alpha */
        ChartExtra *ex_fade = get_extra(hwnd);
        if (ex_fade && ex_fade->fade_active && ex_fade->fade_alpha < 255) {
            /* Blend with background using AlphaBlend */
            BLENDFUNCTION bf = {};
            bf.BlendOp = AC_SRC_OVER;
            bf.SourceConstantAlpha = ex_fade->fade_alpha;

            /* Fill hdc with bg color first */
            HBRUSH bg_brush = CreateSolidBrush(RGB(245, 246, 250));
            RECT fill_rc = { 0, 0, w, h };
            FillRect(hdc, &fill_rc, bg_brush);
            DeleteObject(bg_brush);

            AlphaBlend(hdc, 0, 0, w, h, memDC, 0, 0, w, h, bf);
        } else {
            BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
        }

        SelectObject(memDC, oldBmp);
        DeleteObject(memBmp);
        DeleteDC(memDC);

        EndPaint(hwnd, &ps);
        return 0;
    }
    }

    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

/* ---- Public API (extern "C") -------------------------------------------- */

extern "C" {

bool chart_register_class(HINSTANCE hInst)
{
    gdiplus_init();

    WNDCLASSEXA wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = ChartWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = CHART_WND_CLASS;
    return RegisterClassExA(&wc) != 0;
}

HWND chart_create(HWND parent, int x, int y, int w, int h, int id)
{
    return CreateWindowExA(0, CHART_WND_CLASS, NULL,
        WS_CHILD | WS_VISIBLE,
        x, y, w, h, parent, (HMENU)(intptr_t)id, NULL, NULL);
}

/* True when no ancestor is hidden before the tab control.
 * A scroll canvas stays WS_VISIBLE under a hidden tab page, so the check
 * walks up. The main window may still be hidden at startup. A chart on a
 * visible dialog (no tab control) is allowed once its parents are visible. */
static bool chart_parent_selected(HWND hwnd)
{
    HWND w = GetParent(hwnd);
    if (!w) return false;
    while (w) {
        char cls[64];
        GetClassNameA(w, cls, (int)sizeof(cls));
        if (_stricmp(cls, WC_TABCONTROLA) == 0)
            return true;
        if ((GetWindowLongA(w, GWL_STYLE) & WS_VISIBLE) == 0)
            return false;
        HWND next = GetParent(w);
        if (!next)
            return true;
        w = next;
    }
    return false;
}

void chart_set_data(HWND hwnd, ChartType type,
                    const char *labels[], const double values[], int count)
{
    ChartData *cd = (ChartData *)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    if (!cd) return;

    int new_count = count < MAX_CHART_ITEMS ? count : MAX_CHART_ITEMS;
    if (new_count < 0) new_count = 0;

    /* Build sorted working copy first (Pareto sorts in place) so we can
       compare against the currently displayed series and skip no-op refreshes. */
    char tmp_labels[MAX_CHART_ITEMS][MAX_CHART_LABEL];
    double tmp_values[MAX_CHART_ITEMS];
    double tmp_cum[MAX_CHART_ITEMS];
    memset(tmp_labels, 0, sizeof(tmp_labels));
    memset(tmp_values, 0, sizeof(tmp_values));
    memset(tmp_cum, 0, sizeof(tmp_cum));

    for (int i = 0; i < new_count; i++) {
        strncpy(tmp_labels[i], labels && labels[i] ? labels[i] : "", MAX_CHART_LABEL - 1);
        tmp_labels[i][MAX_CHART_LABEL - 1] = '\0';
        tmp_values[i] = values ? values[i] : 0.0;
    }

    if (type == CHART_PARETO && new_count > 1) {
        for (int i = 1; i < new_count; i++) {
            double tmpv = tmp_values[i];
            char tmpl[MAX_CHART_LABEL];
            memcpy(tmpl, tmp_labels[i], MAX_CHART_LABEL);
            int j = i - 1;
            while (j >= 0 && tmp_values[j] < tmpv) {
                tmp_values[j + 1] = tmp_values[j];
                memcpy(tmp_labels[j + 1], tmp_labels[j], MAX_CHART_LABEL);
                j--;
            }
            tmp_values[j + 1] = tmpv;
            memcpy(tmp_labels[j + 1], tmpl, MAX_CHART_LABEL);
        }
        double total_val = find_sum(tmp_values, new_count);
        double cum = 0;
        for (int i = 0; i < new_count; i++) {
            cum += tmp_values[i];
            tmp_cum[i] = total_val > 0 ? (cum / total_val * 100.0) : 0;
        }
    }

    /* Skip redraw + fade when auto-refresh finds identical data (stops dashboard jump). */
    bool same = (cd->type == type && cd->count == new_count && cd->series_count == 0);
    if (same) {
        for (int i = 0; i < new_count; i++) {
            if (cd->values[i] != tmp_values[i] ||
                strncmp(cd->labels[i], tmp_labels[i], MAX_CHART_LABEL) != 0) {
                same = false;
                break;
            }
        }
    }
    if (same)
        return;

    int old_count = cd->count;
    ChartType old_type = cd->type;

    cd->type = type;
    cd->count = new_count;
    cd->series_count = 0;
    for (int i = 0; i < new_count; i++) {
        memcpy(cd->labels[i], tmp_labels[i], MAX_CHART_LABEL);
        cd->values[i] = tmp_values[i];
        cd->cumulative_pct[i] = tmp_cum[i];
    }
    /* Dashboard and Analyze Pareto keep the dashed line. Quality sets it again
       after this call so an unchanged series still follows the checkbox. */
    if (type == CHART_PARETO)
        cd->show_80_20_line = true;

    /* Fade only on first population or chart-type change — not every auto-refresh.
     * Never start fade/paint when the parent tab is not selected (avoids ghosting
     * dashboard/analyze charts over the Log tab after login). */
    bool can_paint = chart_parent_selected(hwnd);
    bool do_fade = can_paint &&
        ((old_count == 0 && new_count > 0) || (old_type != type && new_count > 0));
    ChartExtra *ex = get_extra(hwnd);
    if (ex) {
        ex->hits.clear();
        ex->last_hit_index = -1;
        if (do_fade) {
            ex->fade_alpha = 60;
            ex->fade_active = true;
            SetTimer(hwnd, 1, 16, NULL);
        } else {
            ex->fade_alpha = 255;
            ex->fade_active = false;
            KillTimer(hwnd, 1);
        }
    }

    if (can_paint)
        InvalidateRect(hwnd, NULL, FALSE);
}

void chart_set_series(HWND hwnd, ChartType type,
                      const char *labels[], int count,
                      const char *const series_names[],
                      const double *const series_values[],
                      int series_count)
{
    ChartData *cd = (ChartData *)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    int n, s, i;
    if (!cd) return;
    if (series_count <= 1) {
        const double *vals = (series_values && series_count == 1) ? series_values[0] : NULL;
        chart_set_data(hwnd, type, labels, vals, count);
        return;
    }
    if (series_count > MAX_CHART_SERIES) series_count = MAX_CHART_SERIES;
    n = count < MAX_CHART_ITEMS ? count : MAX_CHART_ITEMS;
    if (n < 0) n = 0;
    cd->type = type;
    cd->count = n;
    cd->series_count = series_count;
    memset(cd->labels, 0, sizeof(cd->labels));
    memset(cd->values, 0, sizeof(cd->values));
    memset(cd->series_names, 0, sizeof(cd->series_names));
    memset(cd->series_values, 0, sizeof(cd->series_values));
    for (i = 0; i < n; i++) {
        strncpy(cd->labels[i], labels && labels[i] ? labels[i] : "", MAX_CHART_LABEL - 1);
        if (series_values && series_values[0])
            cd->values[i] = series_values[0][i];
    }
    for (s = 0; s < series_count; s++) {
        strncpy(cd->series_names[s],
                series_names && series_names[s] ? series_names[s] : "",
                MAX_CHART_LABEL - 1);
        if (!series_values || !series_values[s]) continue;
        for (i = 0; i < n; i++)
            cd->series_values[s][i] = series_values[s][i];
    }
    if (chart_parent_selected(hwnd))
        InvalidateRect(hwnd, NULL, FALSE);
}

void chart_set_title(HWND hwnd, const char *title)
{
    ChartData *cd = (ChartData *)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    if (!cd) return;

    const char *t = title ? title : "";
    if (strcmp(cd->title, t) == 0)
        return;

    strncpy(cd->title, t, sizeof(cd->title) - 1);
    cd->title[sizeof(cd->title) - 1] = '\0';

    if (chart_parent_selected(hwnd))
        InvalidateRect(hwnd, NULL, FALSE);
}

void chart_clear(HWND hwnd)
{
    ChartData *cd = (ChartData *)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    if (!cd) return;

    if (cd->count == 0 && cd->series_count == 0 && cd->title[0] == '\0' &&
        !cd->has_overlay && !cd->show_80_20_line)
        return;

    cd->count = 0;
    cd->series_count = 0;
    cd->title[0] = '\0';
    cd->has_overlay = false;
    cd->ma_count = 0;
    cd->forecast_count = 0;
    cd->show_80_20_line = false;

    ChartExtra *ex = get_extra(hwnd);
    if (ex) {
        ex->fade_active = false;
        ex->fade_alpha = 255;
        KillTimer(hwnd, 1);
        ex->hits.clear();
    }

    if (chart_parent_selected(hwnd))
        InvalidateRect(hwnd, NULL, FALSE);
}

void chart_set_overlay(HWND hwnd, const ChartOverlay *overlay)
{
    ChartData *cd = (ChartData *)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    if (!cd || !overlay) return;

    cd->has_overlay = true;
    cd->ma_count = overlay->ma_count;
    cd->ma_start_index = overlay->ma_start_index;
    cd->forecast_count = overlay->forecast_count;
    cd->show_80_20_line = overlay->show_80_20_line;

    for (int i = 0; i < overlay->ma_count && i < MAX_OVERLAY_POINTS; i++)
        cd->ma_values[i] = overlay->ma_values[i];
    for (int i = 0; i < overlay->forecast_count && i < MAX_OVERLAY_POINTS; i++) {
        cd->forecast_values[i] = overlay->forecast_values[i];
        strncpy(cd->forecast_labels[i], overlay->forecast_labels[i], MAX_CHART_LABEL - 1);
    }

    if (chart_parent_selected(hwnd))
        InvalidateRect(hwnd, NULL, TRUE);
}

void chart_clear_overlay(HWND hwnd)
{
    ChartData *cd = (ChartData *)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    if (!cd) return;
    if (!cd->has_overlay && cd->ma_count == 0 && cd->forecast_count == 0)
        return;

    cd->has_overlay = false;
    cd->ma_count = 0;
    cd->forecast_count = 0;

    if (chart_parent_selected(hwnd))
        InvalidateRect(hwnd, NULL, FALSE);
}

void chart_set_threshold_line(HWND hwnd, bool show)
{
    ChartData *cd = (ChartData *)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    if (!cd) return;
    if (cd->show_80_20_line == show)
        return;

    cd->show_80_20_line = show;
    if (chart_parent_selected(hwnd))
        InvalidateRect(hwnd, NULL, FALSE);
}

bool chart_export_bitmap(HWND hwnd, const char *filepath)
{
    if (!hwnd || !filepath) return false;

    RECT rc;
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    /* A minimized window can report a tiny client size. Still write a review image. */
    if (w < 80 || h < 80) {
        w = 640;
        h = 360;
    }

    HWND dc_wnd = hwnd;
    HDC screenDC = GetDC(hwnd);
    if (!screenDC) {
        dc_wnd = NULL;
        screenDC = GetDC(NULL);
    }
    if (!screenDC) return false;

    HDC memDC = CreateCompatibleDC(screenDC);
    HBITMAP bmp = CreateCompatibleBitmap(screenDC, w, h);
    HBITMAP oldBmp = (HBITMAP)SelectObject(memDC, bmp);

    /* Render via GDI+ into memDC */
    {
        Graphics gfx(memDC);
        gfx.SetSmoothingMode(SmoothingModeHighQuality);
        gfx.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        chart_ensure_theme();
        gfx.Clear(g_ct.page);

        draw_card_background(gfx, w, h);

        ChartData *cd = (ChartData *)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
        if (cd) {
            int title_h = draw_title(gfx, w, cd->title);
            RectF chart_area(6.0f, (float)title_h, (float)(w - 12), (float)(h - title_h - 6));
            if (cd->count > 0) {
                switch (cd->type) {
                case CHART_BAR:    draw_bar(gfx, chart_area, cd);        break;
                case CHART_PIE:    draw_pie(gfx, chart_area, cd);        break;
                case CHART_LINE:   draw_line_chart(gfx, chart_area, cd); break;
                case CHART_PARETO: draw_pareto(gfx, chart_area, cd);     break;
                }
            } else {
                draw_no_data(gfx, chart_area);
            }
        }
    }

    /* Save as BMP */
    BITMAPINFOHEADER bi = {};
    bi.biSize = sizeof(BITMAPINFOHEADER);
    bi.biWidth = w;
    bi.biHeight = -h;
    bi.biPlanes = 1;
    bi.biBitCount = 24;
    bi.biCompression = BI_RGB;

    int row_size = ((w * 3 + 3) / 4) * 4;
    int data_size = row_size * h;
    BYTE *pixels = (BYTE *)malloc(data_size);
    if (!pixels) {
        SelectObject(memDC, oldBmp);
        DeleteObject(bmp);
        DeleteDC(memDC);
        ReleaseDC(dc_wnd, screenDC);
        return false;
    }

    GetDIBits(memDC, bmp, 0, h, pixels, (BITMAPINFO *)&bi, DIB_RGB_COLORS);

    FILE *f = fopen(filepath, "wb");
    if (!f) {
        free(pixels);
        SelectObject(memDC, oldBmp);
        DeleteObject(bmp);
        DeleteDC(memDC);
        ReleaseDC(dc_wnd, screenDC);
        return false;
    }

    BITMAPFILEHEADER bfh = {};
    bfh.bfType = 0x4D42;
    bfh.bfSize = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER) + data_size;
    bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);

    fwrite(&bfh, sizeof(bfh), 1, f);
    fwrite(&bi, sizeof(bi), 1, f);
    fwrite(pixels, data_size, 1, f);
    fclose(f);

    free(pixels);
    SelectObject(memDC, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDC);
    ReleaseDC(dc_wnd, screenDC);
    return true;
}

} /* extern "C" */
