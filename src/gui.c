/*
 * gui.c - Win32 GUI creation and event handling for SWQ Rework/Defect Log
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../include/constants.h"
#include "../include/database.h"
#include "../include/gui.h"
#include "../include/chart.h"
#include "../include/functions.h"
#include "../include/settings.h"
#include "../include/utils.h"

static const char *WND_CLASS = "SWQ_RQDF_LOG_WND";
const char *MODAL_POPUP_CLASS = "SWQ_MODAL_POPUP";

/* DPI scaling — PerMonitorV2 (app.manifest); prefer window monitor when known */
static int g_dpi = 96;
static int g_system_dpi = 96;
static float g_ui_zoom = 1.0f;   /* user multiplier from Settings */
static float g_dpi_scale = 1.0f;

void gui_set_ui_zoom(float zoom)
{
    if (zoom < 0.75f) zoom = 0.75f;
    if (zoom > 2.50f) zoom = 2.50f;
    g_ui_zoom = zoom;
    g_dpi_scale = ((float)g_system_dpi / 96.0f) * g_ui_zoom;
    chart_set_ui_scale(g_dpi_scale);
    listview_set_ui_scale(g_dpi_scale);
}

float gui_get_dpi_scale(void)
{
    return g_dpi_scale;
}

/* Modern GUI theming (declared early — recreated on DPI change) */
static HFONT g_font_ui = NULL;      /* Segoe UI for all controls */
static HFONT g_font_bold = NULL;    /* Segoe UI Bold for headings */
static HFONT g_font_metric = NULL;  /* Segoe UI Bold for dashboard metrics */
static HBRUSH g_brush_bg = NULL;    /* Light background for tab pages */
static HBRUSH g_brush_edit = NULL;  /* Edit / combo fill */

/* KPI card background brushes (pastel, high-contrast text) */
static HBRUSH g_brush_kpi_open = NULL;   /* amber — open work */
static HBRUSH g_brush_kpi_crit = NULL;   /* red — critical */
static HBRUSH g_brush_kpi_rate = NULL;   /* green — resolution */
static HBRUSH g_brush_kpi_units = NULL;  /* blue — production / FPY */

#define CLR_KPI_OPEN_BG   RGB(255, 243, 205)
#define CLR_KPI_OPEN_FG   RGB(140, 90, 0)
#define CLR_KPI_CRIT_BG   RGB(255, 220, 220)
#define CLR_KPI_CRIT_FG   RGB(160, 30, 30)
#define CLR_KPI_RATE_BG   RGB(220, 245, 225)
#define CLR_KPI_RATE_FG   RGB(20, 100, 50)
#define CLR_KPI_UNITS_BG  RGB(220, 235, 255)
#define CLR_KPI_UNITS_FG  RGB(20, 70, 140)

/* ListView zebra / severity */
#define CLR_ZEBRA         RGB(240, 244, 250)
#define CLR_SEV_CRIT_BG   RGB(220, 53, 69)
#define CLR_SEV_CRIT_FG   RGB(255, 255, 255)
#define CLR_SEV_MAJOR_BG  RGB(255, 193, 7)
#define CLR_SEV_MAJOR_FG  RGB(60, 40, 0)
#define CLR_SEV_MINOR_BG  RGB(200, 230, 201)
#define CLR_SEV_MINOR_FG  RGB(27, 94, 32)

static int g_theme_mode = 0; /* 0 Light, 1 Dark, 2 High Contrast */
static COLORREF g_clr_page_bg = RGB(245, 246, 250);
static COLORREF g_clr_label_fg = RGB(30, 30, 40);
static COLORREF g_clr_zebra = CLR_ZEBRA;
static COLORREF g_clr_row_bg = RGB(255, 255, 255);
static COLORREF g_clr_row_fg = RGB(30, 30, 40);
static COLORREF g_clr_edit_bg = RGB(255, 255, 255);
static COLORREF g_clr_edit_fg = RGB(30, 30, 40);
static COLORREF g_clr_cue_fg = RGB(96, 104, 120);
static COLORREF g_clr_btn_bg = RGB(255, 255, 255);
static COLORREF g_clr_btn_fg = RGB(25, 28, 36);
static COLORREF g_clr_btn_border = RGB(160, 168, 184);
static COLORREF g_clr_accent = RGB(0, 102, 204);
static COLORREF g_clr_header_bg = RGB(230, 234, 242);
static COLORREF g_clr_header_fg = RGB(25, 28, 36);
static COLORREF g_clr_tab_bg = RGB(226, 230, 238);
static COLORREF g_clr_tab_fg = RGB(25, 28, 36);
static COLORREF g_clr_tab_sel_bg = RGB(245, 246, 250);
static COLORREF g_clr_tab_sel_fg = RGB(0, 84, 168);
static COLORREF g_clr_status_bg = RGB(232, 235, 242);
static COLORREF g_clr_status_fg = RGB(25, 28, 36);
static COLORREF g_clr_disabled = RGB(130, 136, 148);
static HBRUSH g_brush_btn = NULL;
static HBRUSH g_brush_header = NULL;
static HBRUSH g_brush_tab = NULL;
static HBRUSH g_brush_tab_sel = NULL;
static HBRUSH g_brush_status = NULL;
static int s_settings_scroll = 0;
static int s_log_scroll = 0;
static int s_anl_scroll = 0;
static int s_dash_scroll = 0;
static int s_qr_scroll = 0;

/* Full Manage column widths, in pixels. Floor view sets the others to 0. */
static int s_mng_full_w[DEFECT_COLUMN_COUNT];
static int s_mng_floor_on = 0;
static void gui_apply_manage_columns(void);
static void gui_scale_manage_column_memory(float ratio);

/* Design positions (pixels at capture) so a narrow high-DPI window can
   shrink a filter row without drifting after the next DPI or zoom change. */
#define GUI_PLACED_MAX 64
typedef struct {
    HWND hwnd;
    int x, y, w, h;
} GuiPlaced;
static GuiPlaced s_log_placed[GUI_PLACED_MAX];
static int s_log_placed_n = 0;
static float s_log_placed_scale = 1.0f;
static GuiPlaced s_set_placed[GUI_PLACED_MAX];
static int s_set_placed_n = 0;
static float s_set_placed_scale = 1.0f;
static GuiPlaced s_mng_placed[GUI_PLACED_MAX];
static int s_mng_placed_n = 0;
static float s_mng_placed_scale = 1.0f;
static GuiPlaced s_anl_placed[GUI_PLACED_MAX];
static int s_anl_placed_n = 0;
static float s_anl_placed_scale = 1.0f;
static GuiPlaced s_qr_placed[GUI_PLACED_MAX];
static int s_qr_placed_n = 0;
static float s_qr_placed_scale = 1.0f;
static GuiPlaced s_dash_placed[GUI_PLACED_MAX];
static int s_dash_placed_n = 0;
static float s_dash_placed_scale = 1.0f;
static GuiPlaced s_db_placed[GUI_PLACED_MAX];
static int s_db_placed_n = 0;
static float s_db_placed_scale = 1.0f;

int dpi_scale(int value) { return (int)(value * g_dpi_scale + 0.5f); }

/* Resolve DPI for a specific HWND (or primary screen if hwnd is NULL).
 * Uses GetDpiForWindow when available (Win10 1607+), else GDI LOGPIXELSX. */
static void gui_detect_dpi_for(HWND hwnd)
{
    typedef UINT (WINAPI *GetDpiForWindow_fn)(HWND);
    static GetDpiForWindow_fn pGetDpiForWindow = NULL;
    static bool dpi_api_resolved = false;

    if (!dpi_api_resolved) {
        HMODULE user32 = GetModuleHandleA("user32.dll");
        if (user32)
            pGetDpiForWindow = (GetDpiForWindow_fn)(void *)GetProcAddress(user32, "GetDpiForWindow");
        dpi_api_resolved = true;
    }

    int dpi = 0;
    if (hwnd && pGetDpiForWindow) {
        dpi = (int)pGetDpiForWindow(hwnd);
    }
    if (dpi <= 0) {
        HDC hdc = GetDC(hwnd ? hwnd : NULL);
        if (hdc) {
            dpi = GetDeviceCaps(hdc, LOGPIXELSX);
            ReleaseDC(hwnd, hdc);
        }
    }
    if (dpi <= 0) dpi = 96;
    g_system_dpi = dpi;
    g_dpi = dpi;
    g_dpi_scale = ((float)g_system_dpi / 96.0f) * g_ui_zoom;
    chart_set_ui_scale(g_dpi_scale);
    listview_set_ui_scale(g_dpi_scale);
}

static void gui_detect_dpi(void)
{
    gui_detect_dpi_for(NULL);
}

/* Recreate theme fonts after a DPI change (monitor move / scale change). */
static void gui_recreate_theme_fonts(void)
{
    if (g_font_ui) { DeleteObject(g_font_ui); g_font_ui = NULL; }
    if (g_font_bold) { DeleteObject(g_font_bold); g_font_bold = NULL; }
    if (g_font_metric) { DeleteObject(g_font_metric); g_font_metric = NULL; }

    int font_size = dpi_scale(15);
    int metric_size = dpi_scale(22);
    g_font_ui = CreateFontA(font_size, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        ANSI_CHARSET, 0, 0, CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    g_font_bold = CreateFontA(font_size, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        ANSI_CHARSET, 0, 0, CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    g_font_metric = CreateFontA(metric_size, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        ANSI_CHARSET, 0, 0, CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
}

#define CLR_UI_BG         RGB(245, 246, 250)   /* Light grayish-blue background */
#define CLR_UI_ACCENT     RGB(0, 120, 212)     /* Windows blue accent */
#define CLR_UI_ACCENT_FG  RGB(255, 255, 255)   /* White text on accent */
#define CLR_UI_SECTION_BG RGB(230, 235, 245)   /* Section header background */

/* Initialize modern fonts and brushes (DPI-scaled) */
static void gui_init_theme(void)
{
    gui_detect_dpi();
    gui_recreate_theme_fonts();
    if (!g_brush_bg)
        g_brush_bg = CreateSolidBrush(CLR_UI_BG);
    if (!g_brush_kpi_open)
        g_brush_kpi_open = CreateSolidBrush(CLR_KPI_OPEN_BG);
    if (!g_brush_kpi_crit)
        g_brush_kpi_crit = CreateSolidBrush(CLR_KPI_CRIT_BG);
    if (!g_brush_kpi_rate)
        g_brush_kpi_rate = CreateSolidBrush(CLR_KPI_RATE_BG);
    if (!g_brush_kpi_units)
        g_brush_kpi_units = CreateSolidBrush(CLR_KPI_UNITS_BG);
}

/* ListView zebra rows + optional severity cell colors (Manage/Analyze). */
static LRESULT gui_listview_customdraw(NMLVCUSTOMDRAW *cd, bool color_severity)
{
    switch (cd->nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;

    case CDDS_ITEMPREPAINT: {
        int i = (int)cd->nmcd.dwItemSpec;
        if (i % 2)
            cd->clrTextBk = g_clr_zebra;
        else
            cd->clrTextBk = g_clr_row_bg;
        cd->clrText = g_clr_row_fg;
        if (color_severity)
            return CDRF_NOTIFYSUBITEMDRAW | CDRF_NEWFONT;
        return CDRF_NEWFONT;
    }

    case CDDS_SUBITEM | CDDS_ITEMPREPAINT:
        if (color_severity && cd->iSubItem == COL_SEVERITY) {
            char sev[32] = "";
            ListView_GetItemText(cd->nmcd.hdr.hwndFrom, (int)cd->nmcd.dwItemSpec,
                                 COL_SEVERITY, sev, (int)sizeof(sev));
            if (_stricmp(sev, "Critical") == 0) {
                cd->clrTextBk = CLR_SEV_CRIT_BG;
                cd->clrText = CLR_SEV_CRIT_FG;
            } else if (_stricmp(sev, "Major") == 0) {
                cd->clrTextBk = CLR_SEV_MAJOR_BG;
                cd->clrText = CLR_SEV_MAJOR_FG;
            } else if (_stricmp(sev, "Minor") == 0) {
                cd->clrTextBk = CLR_SEV_MINOR_BG;
                cd->clrText = CLR_SEV_MINOR_FG;
            }
            return CDRF_NEWFONT;
        }
        /* Keep zebra from parent item for non-severity cells */
        {
            int i = (int)cd->nmcd.dwItemSpec;
            cd->clrTextBk = (i % 2) ? g_clr_zebra : g_clr_row_bg;
            cd->clrText = g_clr_row_fg;
        }
        if (color_severity && cd->iSubItem == COL_DAYS_OPEN) {
            char days[16] = "", status[64] = "";
            ListView_GetItemText(cd->nmcd.hdr.hwndFrom, (int)cd->nmcd.dwItemSpec,
                                 COL_DAYS_OPEN, days, (int)sizeof(days));
            ListView_GetItemText(cd->nmcd.hdr.hwndFrom, (int)cd->nmcd.dwItemSpec,
                                 11, status, (int)sizeof(status));
            if (!status_is_closed(status)) {
                int d = atoi(days);
                if (d >= 30) {
                    cd->clrTextBk = CLR_SEV_CRIT_BG;
                    cd->clrText = CLR_SEV_CRIT_FG;
                } else if (d >= 7) {
                    cd->clrTextBk = CLR_SEV_MAJOR_BG;
                    cd->clrText = CLR_SEV_MAJOR_FG;
                }
            }
        }
        return CDRF_NEWFONT;

    default:
        return CDRF_DODEFAULT;
    }
}

/* Apply font to a window and all its children */
static BOOL CALLBACK apply_font_proc(HWND hwnd, LPARAM lParam)
{
    SendMessageA(hwnd, WM_SETFONT, (WPARAM)lParam, TRUE);
    return TRUE;
}

static void gui_apply_font(HWND parent, HFONT font)
{
    SendMessageA(parent, WM_SETFONT, (WPARAM)font, TRUE);
    EnumChildWindows(parent, apply_font_proc, (LPARAM)font);
}

void gui_apply_font_to_window(HWND hwnd)
{
    if (g_font_ui) gui_apply_font(hwnd, g_font_ui);
}

/* Title bar, border, and caption text follow the active palette.
   Attribute 20 is immersive dark mode. 34/35/36 are Win11 caption colors. */
static void gui_set_dark_titlebar(HWND hwnd)
{
    BOOL dark = g_theme_mode != 0 ? TRUE : FALSE;
    COLORREF caption = g_clr_page_bg;
    COLORREF text = g_clr_label_fg;
    COLORREF border = g_clr_accent;
    if (!hwnd) return;
    DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
    DwmSetWindowAttribute(hwnd, 19, &dark, sizeof(dark));
    DwmSetWindowAttribute(hwnd, 35, &caption, sizeof(caption));
    DwmSetWindowAttribute(hwnd, 36, &text, sizeof(text));
    DwmSetWindowAttribute(hwnd, 34, &border, sizeof(border));
}

/* Cleanup */
void gui_cleanup_theme(void)
{
    if (g_font_ui)     { DeleteObject(g_font_ui);     g_font_ui = NULL; }
    if (g_font_bold)   { DeleteObject(g_font_bold);   g_font_bold = NULL; }
    if (g_font_metric) { DeleteObject(g_font_metric); g_font_metric = NULL; }
    if (g_brush_bg)    { DeleteObject(g_brush_bg);    g_brush_bg = NULL; }
    if (g_brush_edit)  { DeleteObject(g_brush_edit);  g_brush_edit = NULL; }
    if (g_brush_kpi_open)  { DeleteObject(g_brush_kpi_open);  g_brush_kpi_open = NULL; }
    if (g_brush_kpi_crit)  { DeleteObject(g_brush_kpi_crit);  g_brush_kpi_crit = NULL; }
    if (g_brush_kpi_rate)  { DeleteObject(g_brush_kpi_rate);  g_brush_kpi_rate = NULL; }
    if (g_brush_kpi_units) { DeleteObject(g_brush_kpi_units); g_brush_kpi_units = NULL; }
    if (g_brush_btn)    { DeleteObject(g_brush_btn);    g_brush_btn = NULL; }
    if (g_brush_header) { DeleteObject(g_brush_header); g_brush_header = NULL; }
    if (g_brush_tab)    { DeleteObject(g_brush_tab);    g_brush_tab = NULL; }
    if (g_brush_tab_sel){ DeleteObject(g_brush_tab_sel); g_brush_tab_sel = NULL; }
    if (g_brush_status) { DeleteObject(g_brush_status); g_brush_status = NULL; }
}

/* ──── Whole-window theme ─────────────────────────────────────────────────── */

static COLORREF rgb_mix(COLORREF a, COLORREF b, int pct_b)
{
    int pa = 100 - pct_b;
    if (pct_b < 0) pct_b = 0;
    if (pct_b > 100) pct_b = 100;
    pa = 100 - pct_b;
    return RGB(
        (GetRValue(a) * pa + GetRValue(b) * pct_b) / 100,
        (GetGValue(a) * pa + GetGValue(b) * pct_b) / 100,
        (GetBValue(a) * pa + GetBValue(b) * pct_b) / 100);
}

static HBRUSH gui_rebush(HBRUSH *slot, COLORREF color)
{
    if (*slot) DeleteObject(*slot);
    *slot = CreateSolidBrush(color);
    return *slot;
}

static void gui_select_palette(const char *name)
{
    int mode = 0;
    if (name && _stricmp(name, "Dark") == 0) mode = 1;
    else if (name && _stricmp(name, "High Contrast") == 0) mode = 2;
    g_theme_mode = mode;

    if (mode == 2) {
        g_clr_page_bg = RGB(0, 0, 0);
        g_clr_label_fg = RGB(255, 255, 255);
        g_clr_zebra = RGB(28, 28, 28);
        g_clr_row_bg = RGB(0, 0, 0);
        g_clr_row_fg = RGB(255, 255, 255);
        g_clr_edit_bg = RGB(0, 0, 0);
        g_clr_edit_fg = RGB(255, 255, 0);
        g_clr_cue_fg = RGB(255, 255, 128);
        g_clr_btn_bg = RGB(255, 255, 0);
        g_clr_btn_fg = RGB(0, 0, 0);
        g_clr_btn_border = RGB(255, 255, 255);
        g_clr_accent = RGB(255, 255, 0);
        g_clr_header_bg = RGB(0, 0, 0);
        g_clr_header_fg = RGB(255, 255, 0);
        g_clr_tab_bg = RGB(0, 0, 0);
        g_clr_tab_fg = RGB(255, 255, 255);
        g_clr_tab_sel_bg = RGB(255, 255, 0);
        g_clr_tab_sel_fg = RGB(0, 0, 0);
        g_clr_status_bg = RGB(0, 0, 0);
        g_clr_status_fg = RGB(255, 255, 0);
        g_clr_disabled = RGB(170, 170, 170);
    } else if (mode == 1) {
        g_clr_page_bg = RGB(28, 30, 36);
        g_clr_label_fg = RGB(236, 238, 244);
        g_clr_zebra = RGB(40, 44, 54);
        g_clr_row_bg = RGB(28, 30, 36);
        g_clr_row_fg = RGB(236, 238, 244);
        g_clr_edit_bg = RGB(16, 18, 22);
        g_clr_edit_fg = RGB(244, 246, 250);
        g_clr_cue_fg = RGB(176, 182, 196);
        g_clr_btn_bg = RGB(54, 58, 70);
        g_clr_btn_fg = RGB(244, 246, 250);
        g_clr_btn_border = RGB(140, 148, 166);
        g_clr_accent = RGB(110, 176, 245);
        g_clr_header_bg = RGB(42, 46, 56);
        g_clr_header_fg = RGB(236, 238, 244);
        g_clr_tab_bg = RGB(20, 22, 28);
        g_clr_tab_fg = RGB(210, 214, 224);
        g_clr_tab_sel_bg = RGB(28, 30, 36);
        g_clr_tab_sel_fg = RGB(244, 246, 250);
        g_clr_status_bg = RGB(18, 20, 26);
        g_clr_status_fg = RGB(220, 224, 232);
        g_clr_disabled = RGB(140, 146, 160);
    } else {
        g_clr_page_bg = RGB(245, 246, 250);
        g_clr_label_fg = RGB(25, 28, 36);
        g_clr_zebra = CLR_ZEBRA;
        g_clr_row_bg = RGB(255, 255, 255);
        g_clr_row_fg = RGB(25, 28, 36);
        g_clr_edit_bg = RGB(255, 255, 255);
        g_clr_edit_fg = RGB(25, 28, 36);
        g_clr_cue_fg = RGB(90, 98, 112);
        g_clr_btn_bg = RGB(255, 255, 255);
        g_clr_btn_fg = RGB(25, 28, 36);
        g_clr_btn_border = RGB(160, 168, 184);
        g_clr_accent = RGB(0, 102, 204);
        g_clr_header_bg = RGB(230, 234, 242);
        g_clr_header_fg = RGB(25, 28, 36);
        g_clr_tab_bg = RGB(226, 230, 238);
        g_clr_tab_fg = RGB(25, 28, 36);
        g_clr_tab_sel_bg = RGB(245, 246, 250);
        g_clr_tab_sel_fg = RGB(0, 84, 168);
        g_clr_status_bg = RGB(232, 235, 242);
        g_clr_status_fg = RGB(25, 28, 36);
        g_clr_disabled = RGB(120, 126, 138);
    }
    gui_rebush(&g_brush_bg, g_clr_page_bg);
    gui_rebush(&g_brush_edit, g_clr_edit_bg);
    gui_rebush(&g_brush_btn, g_clr_btn_bg);
    gui_rebush(&g_brush_header, g_clr_header_bg);
    gui_rebush(&g_brush_tab, g_clr_tab_bg);
    gui_rebush(&g_brush_tab_sel, g_clr_tab_sel_bg);
    gui_rebush(&g_brush_status, g_clr_status_bg);
}

static void theme_paint_push(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc;
    DWORD style = GetWindowLongA(hwnd, GWL_STYLE);
    COLORREF fill = g_clr_btn_bg;
    COLORREF border = g_clr_btn_border;
    COLORREF textc = g_clr_btn_fg;
    HBRUSH br;
    HPEN pen, old_pen;
    HFONT old_font = NULL;
    char text[256];
    int thick = 1;
    GetClientRect(hwnd, &rc);
    if (!IsWindowEnabled(hwnd)) {
        fill = rgb_mix(g_clr_btn_bg, g_clr_page_bg, 45);
        textc = g_clr_disabled;
    } else if (GetPropA(hwnd, "SWQ_DOWN")) {
        fill = rgb_mix(g_clr_btn_bg, RGB(0, 0, 0), 18);
        border = g_clr_accent;
    } else if (GetPropA(hwnd, "SWQ_HOT")) {
        fill = rgb_mix(g_clr_btn_bg, g_clr_accent, 16);
        border = g_clr_accent;
    }
    if (GetFocus() == hwnd || (style & BS_DEFPUSHBUTTON)) {
        border = g_clr_accent;
        thick = 2;
    }
    br = CreateSolidBrush(fill);
    pen = CreatePen(PS_SOLID, thick, border);
    old_pen = (HPEN)SelectObject(hdc, pen);
    SelectObject(hdc, br);
    Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
    SelectObject(hdc, old_pen);
    DeleteObject(pen);
    DeleteObject(br);
    text[0] = '\0';
    GetWindowTextA(hwnd, text, (int)sizeof(text));
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, textc);
    if (g_font_ui) old_font = (HFONT)SelectObject(hdc, (HFONT)SendMessageA(hwnd, WM_GETFONT, 0, 0));
    if (!old_font && g_font_ui) old_font = (HFONT)SelectObject(hdc, g_font_ui);
    DrawTextA(hdc, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (old_font) SelectObject(hdc, old_font);
    if (GetFocus() == hwnd) {
        RECT fr = rc;
        InflateRect(&fr, -dpi_scale(3), -dpi_scale(3));
        DrawFocusRect(hdc, &fr);
    }
    EndPaint(hwnd, &ps);
}

static void theme_paint_check(HWND hwnd, int radio)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc, box, tr;
    int checked, box_sz, y;
    COLORREF mark;
    HBRUSH fill, old_br;
    HPEN pen, old_pen;
    char text[256];
    GetClientRect(hwnd, &rc);
    if (g_brush_bg) FillRect(hdc, &rc, g_brush_bg);
    checked = (int)SendMessageA(hwnd, BM_GETCHECK, 0, 0);
    box_sz = dpi_scale(14);
    if (box_sz < 12) box_sz = 12;
    y = (rc.bottom - box_sz) / 2;
    if (y < 0) y = 0;
    box.left = 0;
    box.top = y;
    box.right = box_sz;
    box.bottom = y + box_sz;
    fill = CreateSolidBrush(checked == BST_CHECKED ? g_clr_accent : g_clr_edit_bg);
    pen = CreatePen(PS_SOLID, 1, GetPropA(hwnd, "SWQ_HOT") ? g_clr_accent : g_clr_label_fg);
    old_pen = (HPEN)SelectObject(hdc, pen);
    old_br = (HBRUSH)SelectObject(hdc, fill);
    if (radio)
        Ellipse(hdc, box.left, box.top, box.right, box.bottom);
    else
        Rectangle(hdc, box.left, box.top, box.right, box.bottom);
    SelectObject(hdc, old_pen);
    SelectObject(hdc, old_br);
    DeleteObject(pen);
    DeleteObject(fill);
    if (checked == BST_CHECKED || checked == BST_INDETERMINATE) {
        mark = g_theme_mode == 0 ? RGB(255, 255, 255) : RGB(0, 0, 0);
        pen = CreatePen(PS_SOLID, dpi_scale(2) > 1 ? 2 : 1, mark);
        old_pen = (HPEN)SelectObject(hdc, pen);
        if (radio) {
            int m = dpi_scale(3);
            HBRUSH dot = CreateSolidBrush(mark);
            SelectObject(hdc, dot);
            Ellipse(hdc, box.left + m, box.top + m, box.right - m, box.bottom - m);
            DeleteObject(dot);
        } else if (checked == BST_INDETERMINATE) {
            MoveToEx(hdc, box.left + dpi_scale(3), (box.top + box.bottom) / 2, NULL);
            LineTo(hdc, box.right - dpi_scale(3), (box.top + box.bottom) / 2);
        } else {
            MoveToEx(hdc, box.left + dpi_scale(3), box.top + box_sz / 2, NULL);
            LineTo(hdc, box.left + box_sz / 2 - dpi_scale(1), box.bottom - dpi_scale(3));
            LineTo(hdc, box.right - dpi_scale(3), box.top + dpi_scale(3));
        }
        SelectObject(hdc, old_pen);
        DeleteObject(pen);
    }
    text[0] = '\0';
    GetWindowTextA(hwnd, text, (int)sizeof(text));
    tr = rc;
    tr.left = box.right + dpi_scale(6);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, IsWindowEnabled(hwnd) ? g_clr_label_fg : g_clr_disabled);
    if (g_font_ui) SelectObject(hdc, (HFONT)SendMessageA(hwnd, WM_GETFONT, 0, 0));
    DrawTextA(hdc, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK ThemeBtnProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                      UINT_PTR id, DWORD_PTR ref)
{
    DWORD type = GetWindowLongA(hwnd, GWL_STYLE) & BS_TYPEMASK;
    int kind = 0;
    (void)id;
    (void)ref;
    if (type == BS_CHECKBOX || type == BS_AUTOCHECKBOX ||
        type == BS_3STATE || type == BS_AUTO3STATE)
        kind = 1;
    else if (type == BS_RADIOBUTTON || type == BS_AUTORADIOBUTTON)
        kind = 2;
    else if (type == BS_GROUPBOX)
        kind = 3;

    if (kind != 3 && msg == WM_PAINT) {
        if (kind == 0) theme_paint_push(hwnd);
        else theme_paint_check(hwnd, kind == 2);
        return 0;
    }
    if (kind != 3 && msg == WM_ERASEBKGND)
        return 1;
    if (msg == WM_MOUSEMOVE) {
        if (!GetPropA(hwnd, "SWQ_HOT")) {
            TRACKMOUSEEVENT tme;
            SetPropA(hwnd, "SWQ_HOT", (HANDLE)1);
            memset(&tme, 0, sizeof(tme));
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);
            InvalidateRect(hwnd, NULL, FALSE);
        }
    } else if (msg == WM_MOUSELEAVE) {
        RemovePropA(hwnd, "SWQ_HOT");
        RemovePropA(hwnd, "SWQ_DOWN");
        InvalidateRect(hwnd, NULL, FALSE);
    } else if (msg == WM_LBUTTONDOWN) {
        SetPropA(hwnd, "SWQ_DOWN", (HANDLE)1);
        InvalidateRect(hwnd, NULL, FALSE);
    } else if (msg == WM_LBUTTONUP || msg == BM_SETCHECK ||
               msg == WM_ENABLE || msg == WM_SETFOCUS || msg == WM_KILLFOCUS) {
        LRESULT r = DefSubclassProc(hwnd, msg, wParam, lParam);
        if (msg == WM_LBUTTONUP) RemovePropA(hwnd, "SWQ_DOWN");
        InvalidateRect(hwnd, NULL, FALSE);
        return r;
    } else if (msg == WM_NCDESTROY) {
        RemovePropA(hwnd, "SWQ_HOT");
        RemovePropA(hwnd, "SWQ_DOWN");
        RemovePropA(hwnd, "SWQ_THEME_BTN");
        RemoveWindowSubclass(hwnd, ThemeBtnProc, 0x53574231);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

static LRESULT CALLBACK ThemeTabProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                      UINT_PTR id, DWORD_PTR ref)
{
    (void)id;
    (void)ref;
    if (msg == WM_ERASEBKGND && g_brush_tab) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect((HDC)wParam, &rc, g_brush_tab);
        return 1;
    }
    if (msg == WM_NCDESTROY) {
        RemovePropA(hwnd, "SWQ_THEME_TAB");
        RemoveWindowSubclass(hwnd, ThemeTabProc, 0x53574233);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

static LRESULT CALLBACK ThemeStatusProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                         UINT_PTR id, DWORD_PTR ref)
{
    (void)id;
    (void)ref;
    if (msg == WM_ERASEBKGND && g_brush_status) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect((HDC)wParam, &rc, g_brush_status);
        return 1;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        int n, i;
        GetClientRect(hwnd, &rc);
        if (g_brush_status) FillRect(hdc, &rc, g_brush_status);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, g_clr_status_fg);
        if (g_font_ui) SelectObject(hdc, g_font_ui);
        n = (int)SendMessageA(hwnd, SB_GETPARTS, 0, 0);
        for (i = 0; i < n; i++) {
            RECT pr;
            char text[512];
            if (!SendMessageA(hwnd, SB_GETRECT, (WPARAM)i, (LPARAM)&pr)) continue;
            text[0] = '\0';
            SendMessageA(hwnd, SB_GETTEXTA, (WPARAM)i, (LPARAM)text);
            pr.left += dpi_scale(6);
            pr.right -= dpi_scale(4);
            DrawTextA(hdc, text, -1, &pr,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        RemovePropA(hwnd, "SWQ_THEME_STATUS");
        RemoveWindowSubclass(hwnd, ThemeStatusProc, 0x53574234);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

static LRESULT CALLBACK CueEditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                     UINT_PTR id, DWORD_PTR ref)
{
    (void)id;
    (void)ref;
    if (msg == WM_NCDESTROY) {
        wchar_t *cue = (wchar_t *)RemovePropW(hwnd, L"SWQ_CUE");
        if (cue) free(cue);
        RemovePropA(hwnd, "SWQ_CUE_SUB");
        RemoveWindowSubclass(hwnd, CueEditProc, 0x53574232);
        return DefSubclassProc(hwnd, msg, wParam, lParam);
    }
    if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS) {
        LRESULT r = DefSubclassProc(hwnd, msg, wParam, lParam);
        InvalidateRect(hwnd, NULL, FALSE);
        return r;
    }
    if (msg == WM_PAINT) {
        LRESULT r = DefSubclassProc(hwnd, msg, wParam, lParam);
        wchar_t *cue = (wchar_t *)GetPropW(hwnd, L"SWQ_CUE");
        if (cue && cue[0] && GetWindowTextLengthW(hwnd) == 0 && GetFocus() != hwnd) {
            HDC hdc = GetDC(hwnd);
            RECT rc;
            DWORD style = GetWindowLongA(hwnd, GWL_STYLE);
            HFONT font, old = NULL;
            if (hdc) {
                GetClientRect(hwnd, &rc);
                rc.left += dpi_scale(4);
                rc.right -= dpi_scale(2);
                if (style & ES_MULTILINE)
                    rc.top += dpi_scale(3);
                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, g_clr_cue_fg);
                font = (HFONT)SendMessageA(hwnd, WM_GETFONT, 0, 0);
                if (font) old = (HFONT)SelectObject(hdc, font);
                DrawTextW(hdc, cue, -1, &rc,
                          (style & ES_MULTILINE)
                              ? (DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX)
                              : (DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX));
                if (old) SelectObject(hdc, old);
                ReleaseDC(hwnd, hdc);
            }
        }
        return r;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void gui_set_cue(HWND hwnd, const wchar_t *cue)
{
    char cls[32];
    HWND target;
    wchar_t *copy, *old;
    size_t n;
    if (!hwnd || !cue) return;
    target = hwnd;
    GetClassNameA(hwnd, cls, (int)sizeof(cls));
    if (_stricmp(cls, "ComboBox") == 0) {
        HWND edit = FindWindowExA(hwnd, NULL, "Edit", NULL);
        if (!edit) return;
        target = edit;
    }
    n = wcslen(cue) + 1;
    copy = (wchar_t *)malloc(n * sizeof(wchar_t));
    if (!copy) return;
    memcpy(copy, cue, n * sizeof(wchar_t));
    old = (wchar_t *)GetPropW(target, L"SWQ_CUE");
    if (old) free(old);
    SetPropW(target, L"SWQ_CUE", copy);
    if (!GetPropA(target, "SWQ_CUE_SUB")) {
        SetWindowSubclass(target, CueEditProc, 0x53574232, 0);
        SetPropA(target, "SWQ_CUE_SUB", (HANDLE)1);
    }
    InvalidateRect(target, NULL, FALSE);
}

static void gui_style_window(HWND hwnd)
{
    char cls[40];
    if (!hwnd) return;
    GetClassNameA(hwnd, cls, (int)sizeof(cls));
    if (_stricmp(cls, "Button") == 0) {
        DWORD type = GetWindowLongA(hwnd, GWL_STYLE) & BS_TYPEMASK;
        SetWindowTheme(hwnd, L"", L"");
        if (type != BS_GROUPBOX && !GetPropA(hwnd, "SWQ_THEME_BTN")) {
            SetWindowSubclass(hwnd, ThemeBtnProc, 0x53574231, 0);
            SetPropA(hwnd, "SWQ_THEME_BTN", (HANDLE)1);
        }
        InvalidateRect(hwnd, NULL, TRUE);
        return;
    }
    if (_stricmp(cls, "Edit") == 0 || _stricmp(cls, "ListBox") == 0 ||
        _stricmp(cls, "ComboBox") == 0) {
        SetWindowTheme(hwnd, L"", L"");
        InvalidateRect(hwnd, NULL, TRUE);
        return;
    }
    if (_stricmp(cls, "SysDateTimePick32") == 0) {
        SetWindowTheme(hwnd, g_theme_mode == 0 ? L"Explorer" : L"DarkMode_CFD", NULL);
        return;
    }
    if (_stricmp(cls, "SysListView32") == 0) {
        HWND hdr;
        SetWindowTheme(hwnd, g_theme_mode == 0 ? L"Explorer" : L"DarkMode_Explorer", NULL);
        ListView_SetBkColor(hwnd, g_clr_row_bg);
        ListView_SetTextBkColor(hwnd, g_clr_row_bg);
        ListView_SetTextColor(hwnd, g_clr_row_fg);
        hdr = ListView_GetHeader(hwnd);
        if (hdr) {
            SetWindowTheme(hdr, L"", L"");
            if (g_font_ui) SendMessageA(hdr, WM_SETFONT, (WPARAM)g_font_ui, TRUE);
            InvalidateRect(hdr, NULL, TRUE);
        }
        InvalidateRect(hwnd, NULL, TRUE);
        return;
    }
    if (_stricmp(cls, "SysHeader32") == 0) {
        SetWindowTheme(hwnd, L"", L"");
        InvalidateRect(hwnd, NULL, TRUE);
        return;
    }
    if (_stricmp(cls, "SysTabControl32") == 0) {
        SetWindowTheme(hwnd, L"", L"");
        if (!GetPropA(hwnd, "SWQ_THEME_TAB")) {
            SetWindowSubclass(hwnd, ThemeTabProc, 0x53574233, 0);
            SetPropA(hwnd, "SWQ_THEME_TAB", (HANDLE)1);
        }
        InvalidateRect(hwnd, NULL, TRUE);
        return;
    }
    if (_stricmp(cls, STATUSCLASSNAMEA) == 0) {
        SendMessageA(hwnd, SB_SETBKCOLOR, 0, (LPARAM)g_clr_status_bg);
        if (!GetPropA(hwnd, "SWQ_THEME_STATUS")) {
            SetWindowSubclass(hwnd, ThemeStatusProc, 0x53574234, 0);
            SetPropA(hwnd, "SWQ_THEME_STATUS", (HANDLE)1);
        }
        InvalidateRect(hwnd, NULL, TRUE);
        return;
    }
    if (_stricmp(cls, "Static") == 0) {
        SetWindowTheme(hwnd, g_theme_mode == 0 ? L"Explorer" : L"DarkMode_Explorer", NULL);
        InvalidateRect(hwnd, NULL, TRUE);
    }
}

static void gui_theme_children(HWND root)
{
    HWND child, next;
    if (!root) return;
    gui_style_window(root);
    child = GetWindow(root, GW_CHILD);
    while (child) {
        next = GetWindow(child, GW_HWNDNEXT);
        gui_theme_children(child);
        child = next;
    }
}

static void gui_sync_app_mode(HWND hwnd)
{
    HMODULE ux = GetModuleHandleA("uxtheme.dll");
    typedef int (WINAPI *SetModeFn)(int);
    typedef void (WINAPI *FlushFn)(void);
    typedef BOOL (WINAPI *AllowFn)(HWND, BOOL);
    SetModeFn set_mode;
    FlushFn flush;
    AllowFn allow;
    BOOL dark = g_theme_mode != 0 ? TRUE : FALSE;
    if (!ux) ux = LoadLibraryA("uxtheme.dll");
    if (!ux) return;
    set_mode = (SetModeFn)(void *)GetProcAddress(ux, (LPCSTR)135);
    flush = (FlushFn)(void *)GetProcAddress(ux, (LPCSTR)136);
    allow = (AllowFn)(void *)GetProcAddress(ux, (LPCSTR)133);
    if (set_mode) set_mode(dark ? 2 : 3);
    if (allow && hwnd) allow(hwnd, dark);
    if (flush) flush();
}

static LRESULT gui_on_ctlcolor(UINT msg, WPARAM wParam, LPARAM lParam)
{
    HDC hdc = (HDC)wParam;
    HWND ctl = (HWND)lParam;
    char cls[32];
    int id = ctl ? GetDlgCtrlID(ctl) : 0;
    cls[0] = '\0';
    if (ctl) GetClassNameA(ctl, cls, (int)sizeof(cls));

    if (msg == WM_CTLCOLORSTATIC && id == IDC_DASH_OPEN_LABEL && g_brush_kpi_open) {
        SetBkMode(hdc, OPAQUE);
        SetTextColor(hdc, CLR_KPI_OPEN_FG);
        SetBkColor(hdc, CLR_KPI_OPEN_BG);
        return (LRESULT)g_brush_kpi_open;
    }
    if (msg == WM_CTLCOLORSTATIC && id == IDC_DASH_CRIT_LABEL && g_brush_kpi_crit) {
        SetBkMode(hdc, OPAQUE);
        SetTextColor(hdc, CLR_KPI_CRIT_FG);
        SetBkColor(hdc, CLR_KPI_CRIT_BG);
        return (LRESULT)g_brush_kpi_crit;
    }
    if (msg == WM_CTLCOLORSTATIC && id == IDC_DASH_RATE_LABEL && g_brush_kpi_rate) {
        SetBkMode(hdc, OPAQUE);
        SetTextColor(hdc, CLR_KPI_RATE_FG);
        SetBkColor(hdc, CLR_KPI_RATE_BG);
        return (LRESULT)g_brush_kpi_rate;
    }
    if (msg == WM_CTLCOLORSTATIC && id == IDC_DASH_UNITS_LABEL && g_brush_kpi_units) {
        SetBkMode(hdc, OPAQUE);
        SetTextColor(hdc, CLR_KPI_UNITS_FG);
        SetBkColor(hdc, CLR_KPI_UNITS_BG);
        return (LRESULT)g_brush_kpi_units;
    }

    if (msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX ||
        _stricmp(cls, "ComboBox") == 0 || _stricmp(cls, "Edit") == 0) {
        SetBkMode(hdc, OPAQUE);
        SetTextColor(hdc, g_clr_edit_fg);
        SetBkColor(hdc, g_clr_edit_bg);
        if (g_brush_edit) return (LRESULT)g_brush_edit;
    }
    if (msg == WM_CTLCOLORBTN) {
        SetBkMode(hdc, OPAQUE);
        SetTextColor(hdc, g_clr_btn_fg);
        SetBkColor(hdc, g_clr_btn_bg);
        if (g_brush_btn) return (LRESULT)g_brush_btn;
    }
    SetBkMode(hdc, OPAQUE);
    SetTextColor(hdc, g_clr_label_fg);
    SetBkColor(hdc, g_clr_page_bg);
    if (g_brush_bg) return (LRESULT)g_brush_bg;
    return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
}

#ifndef HDF_SORTUP
#define HDF_SORTUP 0x0400
#endif
#ifndef HDF_SORTDOWN
#define HDF_SORTDOWN 0x0200
#endif

static LRESULT gui_draw_header(NMCUSTOMDRAW *cd)
{
    char text[128];
    HDITEMA item;
    RECT tr;
    int i;
    if (!cd) return CDRF_DODEFAULT;
    if (cd->dwDrawStage == CDDS_PREPAINT) {
        if (g_brush_header) FillRect(cd->hdc, &cd->rc, g_brush_header);
        return CDRF_NOTIFYITEMDRAW;
    }
    if (cd->dwDrawStage != CDDS_ITEMPREPAINT)
        return CDRF_DODEFAULT;
    i = (int)cd->dwItemSpec;
    memset(&item, 0, sizeof(item));
    text[0] = '\0';
    item.mask = HDI_TEXT | HDI_FORMAT;
    item.pszText = text;
    item.cchTextMax = (int)sizeof(text);
    SendMessageA(cd->hdr.hwndFrom, HDM_GETITEMA, (WPARAM)i, (LPARAM)&item);
    if (g_brush_header) FillRect(cd->hdc, &cd->rc, g_brush_header);
    SetBkMode(cd->hdc, TRANSPARENT);
    SetTextColor(cd->hdc, g_clr_header_fg);
    if (g_font_ui) SelectObject(cd->hdc, g_font_ui);
    tr = cd->rc;
    tr.left += dpi_scale(6);
    tr.right -= dpi_scale(16);
    DrawTextA(cd->hdc, text, -1, &tr,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    {
        HPEN pen = CreatePen(PS_SOLID, 1, g_clr_btn_border);
        HPEN old = (HPEN)SelectObject(cd->hdc, pen);
        MoveToEx(cd->hdc, cd->rc.left, cd->rc.bottom - 1, NULL);
        LineTo(cd->hdc, cd->rc.right, cd->rc.bottom - 1);
        MoveToEx(cd->hdc, cd->rc.right - 1, cd->rc.top, NULL);
        LineTo(cd->hdc, cd->rc.right - 1, cd->rc.bottom);
        SelectObject(cd->hdc, old);
        DeleteObject(pen);
    }
    if (item.fmt & (HDF_SORTUP | HDF_SORTDOWN)) {
        int x = cd->rc.right - dpi_scale(10);
        int y = (cd->rc.top + cd->rc.bottom) / 2;
        POINT p[3];
        HBRUSH br = CreateSolidBrush(g_clr_accent);
        HBRUSH oldb;
        if (item.fmt & HDF_SORTUP) {
            p[0].x = x; p[0].y = y + dpi_scale(3);
            p[1].x = x + dpi_scale(4); p[1].y = y - dpi_scale(2);
            p[2].x = x - dpi_scale(4); p[2].y = y - dpi_scale(2);
        } else {
            p[0].x = x; p[0].y = y - dpi_scale(3);
            p[1].x = x + dpi_scale(4); p[1].y = y + dpi_scale(2);
            p[2].x = x - dpi_scale(4); p[2].y = y + dpi_scale(2);
        }
        oldb = (HBRUSH)SelectObject(cd->hdc, br);
        Polygon(cd->hdc, p, 3);
        SelectObject(cd->hdc, oldb);
        DeleteObject(br);
    }
    return CDRF_SKIPDEFAULT;
}

static void gui_draw_tab_item(const DRAWITEMSTRUCT *di)
{
    char text[64];
    TCITEMA item;
    RECT rc;
    int sel;
    if (!di) return;
    sel = (di->itemState & ODS_SELECTED) != 0;
    rc = di->rcItem;
    if (sel && g_brush_tab_sel) FillRect(di->hDC, &rc, g_brush_tab_sel);
    else if (g_brush_tab) FillRect(di->hDC, &rc, g_brush_tab);
    text[0] = '\0';
    memset(&item, 0, sizeof(item));
    item.mask = TCIF_TEXT;
    item.pszText = text;
    item.cchTextMax = (int)sizeof(text);
    SendMessageA(di->hwndItem, TCM_GETITEMA, (WPARAM)di->itemID, (LPARAM)&item);
    SetBkMode(di->hDC, TRANSPARENT);
    SetTextColor(di->hDC, sel ? g_clr_tab_sel_fg : g_clr_tab_fg);
    if (g_font_ui) SelectObject(di->hDC, g_font_ui);
    DrawTextA(di->hDC, text, -1, &rc,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (sel && g_theme_mode != 2) {
        RECT bar = rc;
        HBRUSH ab = CreateSolidBrush(g_clr_accent);
        bar.top = bar.bottom - dpi_scale(3);
        if (bar.top < bar.bottom) FillRect(di->hDC, &bar, ab);
        DeleteObject(ab);
    }
}

/* ──── ListView Column Sorting ────────────────────────────────────────────── */

/* Sort state: column + direction, tracked per ListView via a small table */
#define MAX_SORT_TRACKED 8
static struct { HWND lv; int column; int ascending; } s_sort_state[MAX_SORT_TRACKED];
static int s_sort_count = 0;

static int *sort_state_find(HWND lv, int *out_col)
{
    for (int i = 0; i < s_sort_count; i++) {
        if (s_sort_state[i].lv == lv) {
            if (out_col) *out_col = s_sort_state[i].column;
            return &s_sort_state[i].ascending;
        }
    }
    return NULL;
}

/* Data passed to the sort callback (static so it outlives the call stack) */
static HWND s_sort_lv;
static int  s_sort_col;
static int  s_sort_asc;

/* Comparison callback for LVM_SORTITEMSEX */
static int CALLBACK lv_sort_compare(LPARAM idx1, LPARAM idx2, LPARAM lParamSort)
{
    (void)lParamSort;
    char a[256] = "", b[256] = "";
    LVITEMA lviA = {0};
    lviA.iSubItem = s_sort_col;
    lviA.pszText = a;
    lviA.cchTextMax = sizeof(a);
    SendMessageA(s_sort_lv, LVM_GETITEMTEXTA, (WPARAM)idx1, (LPARAM)&lviA);
    LVITEMA lviB = {0};
    lviB.iSubItem = s_sort_col;
    lviB.pszText = b;
    lviB.cchTextMax = sizeof(b);
    SendMessageA(s_sort_lv, LVM_GETITEMTEXTA, (WPARAM)idx2, (LPARAM)&lviB);

    /* Percents sort as numbers. A trailing % is not part of the value. */
    char na[256], nb[256];
    const char *pa = a;
    const char *pb = b;
    int na_n = (int)strlen(a);
    int nb_n = (int)strlen(b);
    while (na_n > 0 && (a[na_n - 1] == ' ' || a[na_n - 1] == '\t')) na_n--;
    while (nb_n > 0 && (b[nb_n - 1] == ' ' || b[nb_n - 1] == '\t')) nb_n--;
    if (na_n > 0 && a[na_n - 1] == '%') na_n--;
    if (nb_n > 0 && b[nb_n - 1] == '%') nb_n--;
    if (na_n >= (int)sizeof(na)) na_n = (int)sizeof(na) - 1;
    if (nb_n >= (int)sizeof(nb)) nb_n = (int)sizeof(nb) - 1;
    memcpy(na, a, (size_t)na_n);
    memcpy(nb, b, (size_t)nb_n);
    na[na_n] = '\0';
    nb[nb_n] = '\0';
    pa = na;
    pb = nb;

    /* Try numeric comparison first */
    char *end_a, *end_b;
    double da = strtod(pa, &end_a);
    double db = strtod(pb, &end_b);
    int result;
    if (*end_a == '\0' && *end_b == '\0' && pa[0] != '\0' && pb[0] != '\0') {
        result = (da > db) - (da < db);
    } else {
        result = _stricmp(a, b);
    }
    return s_sort_asc ? result : -result;
}

#ifndef HDF_SORTUP
#define HDF_SORTUP 0x0400
#endif
#ifndef HDF_SORTDOWN
#define HDF_SORTDOWN 0x0200
#endif

static void lv_mark_sort_header(HWND lv, int column, int ascending)
{
    HWND hdr = ListView_GetHeader(lv);
    int n, i;
    if (!hdr) return;
    n = Header_GetItemCount(hdr);
    for (i = 0; i < n; i++) {
        HDITEMA item;
        memset(&item, 0, sizeof(item));
        item.mask = HDI_FORMAT;
        if (!SendMessageA(hdr, HDM_GETITEMA, (WPARAM)i, (LPARAM)&item)) continue;
        item.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (i == column)
            item.fmt |= ascending ? HDF_SORTUP : HDF_SORTDOWN;
        SendMessageA(hdr, HDM_SETITEMA, (WPARAM)i, (LPARAM)&item);
    }
}

static void lv_handle_column_click(HWND lv, int column)
{
    /* Look up previous sort state for this ListView */
    int prev_col = -1;
    int *asc_ptr = sort_state_find(lv, &prev_col);
    int asc;

    if (asc_ptr && prev_col == column)
        asc = !(*asc_ptr); /* toggle direction */
    else
        asc = 1; /* default ascending */

    /* Store state */
    if (asc_ptr) {
        /* Update existing entry */
        for (int i = 0; i < s_sort_count; i++) {
            if (s_sort_state[i].lv == lv) {
                s_sort_state[i].column = column;
                s_sort_state[i].ascending = asc;
                break;
            }
        }
    } else if (s_sort_count < MAX_SORT_TRACKED) {
        s_sort_state[s_sort_count].lv = lv;
        s_sort_state[s_sort_count].column = column;
        s_sort_state[s_sort_count].ascending = asc;
        s_sort_count++;
    }

    /* Set static sort params and sort (LVM_SORTITEMSEX is synchronous) */
    s_sort_lv = lv;
    s_sort_col = column;
    s_sort_asc = asc;
    SendMessageA(lv, LVM_SORTITEMSEX, 0, (LPARAM)lv_sort_compare);
    lv_mark_sort_header(lv, column, asc);
}

/* ──── Helper Control Creators ────────────────────────────────────────────── */

HWND create_label(HWND parent, const char *text, int x, int y, int w, int h, int id)
{
    return CreateWindowExA(0, "STATIC", text,
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        dpi_scale(x), dpi_scale(y), dpi_scale(w), dpi_scale(h),
        parent, (HMENU)(intptr_t)id, NULL, NULL);
}

HWND create_edit(HWND parent, const char *text, int x, int y, int w, int h, int id, DWORD style)
{
    return CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", text ? text : "",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | style,
        dpi_scale(x), dpi_scale(y), dpi_scale(w), dpi_scale(h),
        parent, (HMENU)(intptr_t)id, NULL, NULL);
}

HWND create_combo(HWND parent, int x, int y, int w, int h, int id)
{
    return CreateWindowExA(0, "COMBOBOX", NULL,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | CBS_HASSTRINGS | WS_VSCROLL,
        dpi_scale(x), dpi_scale(y), dpi_scale(w), dpi_scale(h),
        parent, (HMENU)(intptr_t)id, NULL, NULL);
}

HWND create_button(HWND parent, const char *text, int x, int y, int w, int h, int id)
{
    return CreateWindowExA(0, "BUTTON", text,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        dpi_scale(x), dpi_scale(y), dpi_scale(w), dpi_scale(h),
        parent, (HMENU)(intptr_t)id, NULL, NULL);
}

HWND create_checkbox(HWND parent, const char *text, int x, int y, int w, int h, int id)
{
    return CreateWindowExA(0, "BUTTON", text,
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        dpi_scale(x), dpi_scale(y), dpi_scale(w), dpi_scale(h),
        parent, (HMENU)(intptr_t)id, NULL, NULL);
}

HWND create_listview(HWND parent, int x, int y, int w, int h, int id)
{
    HWND lv = CreateWindowExA(WS_EX_CLIENTEDGE, WC_LISTVIEWA, NULL,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP |
        LVS_REPORT | LVS_SHOWSELALWAYS | LVS_SINGLESEL,
        dpi_scale(x), dpi_scale(y), dpi_scale(w), dpi_scale(h),
        parent, (HMENU)(intptr_t)id, NULL, NULL);
    ListView_SetExtendedListViewStyle(lv,
        LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_HEADERDRAGDROP |
        LVS_EX_DOUBLEBUFFER);
    return lv;
}

/* Colored KPI card label (used on Dashboard) */
static HWND create_kpi_card(HWND parent, const char *text, int x, int y, int w, int h, int id)
{
    HWND hwnd = CreateWindowExA(WS_EX_CLIENTEDGE, "STATIC", text,
        WS_CHILD | WS_VISIBLE | SS_CENTER,
        dpi_scale(x), dpi_scale(y), dpi_scale(w), dpi_scale(h),
        parent, (HMENU)(intptr_t)id, NULL, NULL);
    return hwnd;
}

HWND create_multiline_edit(HWND parent, int x, int y, int w, int h, int id, bool readonly)
{
    DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
                  ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN;
    if (readonly) style |= ES_READONLY;
    return CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        style, dpi_scale(x), dpi_scale(y), dpi_scale(w), dpi_scale(h),
        parent, (HMENU)(intptr_t)id, NULL, NULL);
}

static bool s_applying_range = false;

static void dtp_set_ymd(HWND dtp, const char *ymd)
{
    if (!dtp) return;
    SYSTEMTIME st;
    memset(&st, 0, sizeof(st));
    int y = 0, m = 0, d = 0;
    if (!ymd || sscanf(ymd, "%d-%d-%d", &y, &m, &d) != 3) {
        SendMessageA(dtp, DTM_SETSYSTEMTIME, GDT_NONE, 0);
        return;
    }
    st.wYear = (WORD)y;
    st.wMonth = (WORD)m;
    st.wDay = (WORD)d;
    SendMessageA(dtp, DTM_SETSYSTEMTIME, GDT_VALID, (LPARAM)&st);
}

static void apply_range_combo(HWND combo, HWND from, HWND to)
{
    if (!combo || !from || !to) return;
    int sel = (int)SendMessageA(combo, CB_GETCURSEL, 0, 0);
    s_applying_range = true;
    if (sel <= 0) {
        SendMessageA(from, DTM_SETSYSTEMTIME, GDT_NONE, 0);
        SendMessageA(to, DTM_SETSYSTEMTIME, GDT_NONE, 0);
    } else {
        char start[32], end[32];
        if (date_range_preset(sel, start, (int)sizeof(start), end, (int)sizeof(end))) {
            dtp_set_ymd(from, start);
            dtp_set_ymd(to, end);
        }
    }
    s_applying_range = false;
}

HWND create_date_picker(HWND parent, int x, int y, int w, int h, int id)
{
    HWND hwnd = CreateWindowExA(0, DATETIMEPICK_CLASSA, NULL,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | DTS_SHORTDATEFORMAT | DTS_SHOWNONE,
        dpi_scale(x), dpi_scale(y), dpi_scale(w), dpi_scale(h),
        parent, (HMENU)(intptr_t)id, NULL, NULL);
    /* DTS_SHOWNONE starts checked on today. Leave it blank so Analyze and
       Quality Report do not hide every defect that was not created today. */
    if (hwnd)
        SendMessageA(hwnd, DTM_SETSYSTEMTIME, GDT_NONE, 0);
    return hwnd;
}

/* ──── ComboBox Population ────────────────────────────────────────────────── */

void gui_populate_products(AppState *app, HWND combo, bool add_all, bool add_other)
{
    combo_populate_stringlist(combo, app->products_cache, add_all, add_other);
    if (add_all) SendMessageA(combo, CB_SETCURSEL, 0, 0);
}

void gui_add_custom_product_names(AppState *app, HWND combo)
{
    StringList *names;
    int i;
    if (!app || !app->db || !combo) return;
    names = db_fetch_custom_product_names(app->db);
    if (!names) return;
    for (i = 0; i < names->count; i++) {
        const char *n = names->items[i];
        if (!n || !n[0]) continue;
        if (SendMessageA(combo, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)n) == CB_ERR)
            SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)n);
    }
    string_list_free(names);
}

void gui_add_custom_category_names(AppState *app, HWND combo)
{
    StringList *names;
    int i;
    if (!app || !app->db || !combo) return;
    names = db_fetch_custom_category_names(app->db);
    if (!names) return;
    for (i = 0; i < names->count; i++) {
        const char *n = names->items[i];
        if (!n || !n[0]) continue;
        if (SendMessageA(combo, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)n) == CB_ERR)
            SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)n);
    }
    string_list_free(names);
}

void gui_populate_categories(AppState *app, HWND combo, bool add_all, bool add_other)
{
    combo_populate_stringlist(combo, app->categories_cache, add_all, add_other);
    if (add_all) SendMessageA(combo, CB_SETCURSEL, 0, 0);
}

void gui_populate_statuses(AppState *app, HWND combo, bool add_all)
{
    combo_populate_stringlist(combo, app->statuses_cache, add_all, false);
    if (add_all) SendMessageA(combo, CB_SETCURSEL, 0, 0);
}

void gui_populate_stages(AppState *app, HWND combo, const char *product_name)
{
    SendMessageA(combo, CB_RESETCONTENT, 0, 0);
    if (!product_name || !*product_name || _stricmp(product_name, "All") == 0) return;
    StringList *stages = db_fetch_stages(app->db, product_name);
    if (stages) {
        for (int i = 0; i < stages->count; i++)
            SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)stages->items[i]);
        string_list_free(stages);
    }
}

void gui_populate_components(AppState *app, HWND combo)
{
    char keep[MAX_COMPONENT_LEN];
    StringList *names;
    if (!combo) return;
    keep[0] = '\0';
    GetWindowTextA(combo, keep, (int)sizeof(keep));
    SendMessageA(combo, CB_RESETCONTENT, 0, 0);
    names = app ? db_fetch_components(app->db) : NULL;
    if (names) {
        for (int i = 0; i < names->count; i++)
            SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)names->items[i]);
        string_list_free(names);
    }
    if (keep[0])
        SetWindowTextA(combo, keep);
}

void gui_populate_part_numbers(AppState *app, HWND combo)
{
    char keep[MAX_PART_NUMBER_LEN];
    StringList *names;
    if (!combo) return;
    keep[0] = '\0';
    GetWindowTextA(combo, keep, (int)sizeof(keep));
    SendMessageA(combo, CB_RESETCONTENT, 0, 0);
    names = app ? db_fetch_part_numbers(app->db) : NULL;
    if (names) {
        for (int i = 0; i < names->count; i++)
            SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)names->items[i]);
        string_list_free(names);
    }
    if (keep[0])
        SetWindowTextA(combo, keep);
}

/* ──── Login Dialog ───────────────────────────────────────────────────────── */

static AppState *s_login_app = NULL;

/* Password dialog control IDs (local to login flow) */
#define IDC_PWD_LABEL   1200
#define IDC_PWD_ENTRY   1201
#define IDC_PWD_OK      1202

static char s_login_initials[MAX_INITIALS_LEN];  /* Passed between login steps */

static INT_PTR CALLBACK PasswordDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_INITDIALOG: {
        if (g_font_ui) gui_apply_font_to_window(hwnd);
        int dw = dpi_scale(LOGIN_WIDTH), dh = dpi_scale(LOGIN_HEIGHT);
        int x = (GetSystemMetrics(SM_CXSCREEN) - dw) / 2;
        int y = (GetSystemMetrics(SM_CYSCREEN) - dh) / 2;
        MoveWindow(hwnd, x, y, dw, dh, TRUE);
        HWND lbl = GetDlgItem(hwnd, IDC_PWD_LABEL);
        HWND edt = GetDlgItem(hwnd, IDC_PWD_ENTRY);
        HWND ok  = GetDlgItem(hwnd, IDC_PWD_OK);
        if (lbl) MoveWindow(lbl, dpi_scale(20), dpi_scale(18), dpi_scale(340), dpi_scale(24), TRUE);
        if (edt) MoveWindow(edt, dpi_scale(20), dpi_scale(50), dpi_scale(240), dpi_scale(28), TRUE);
        if (ok)  MoveWindow(ok,  dpi_scale(270), dpi_scale(48), dpi_scale(90), dpi_scale(32), TRUE);
        gui_set_dark_titlebar(hwnd);
        gui_theme_children(hwnd);
        SetFocus(edt ? edt : hwnd);
        return FALSE;
    }
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return (INT_PTR)gui_on_ctlcolor(msg, wParam, lParam);

    case WM_COMMAND:
        if (LOWORD(wParam) == IDC_PWD_OK || LOWORD(wParam) == IDOK) {
            char password[MAX_PASSWORD_LEN];
            GetDlgItemTextA(hwnd, IDC_PWD_ENTRY, password, MAX_PASSWORD_LEN);

            if (db_verify_password(s_login_app->db, s_login_initials, password)) {
                SecureZeroMemory(password, sizeof(password));
                EndDialog(hwnd, IDOK);
            } else {
                SecureZeroMemory(password, sizeof(password));
                show_error(hwnd, "Incorrect password.");
            }
            return TRUE;
        }
        if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        break;

    case WM_CLOSE:
        EndDialog(hwnd, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

static bool show_password_dialog(HWND parent, HINSTANCE hInst)
{
    BYTE buf[512];
    memset(buf, 0, sizeof(buf));
    int offset = 0;

    DLGTEMPLATE *tmpl = (DLGTEMPLATE *)&buf[offset];
    tmpl->style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
    tmpl->cdit = 3;
    tmpl->cx = 190;
    tmpl->cy = 55;
    offset += sizeof(DLGTEMPLATE);

    *(WORD *)&buf[offset] = 0; offset += sizeof(WORD);  /* menu */
    *(WORD *)&buf[offset] = 0; offset += sizeof(WORD);  /* class */
    {
        const WCHAR title[] = L"Password Required";
        memcpy(&buf[offset], title, sizeof(title));
        offset += sizeof(title);
    }

    /* STATIC label */
    offset = (offset + 3) & ~3;
    DLGITEMTEMPLATE *item1 = (DLGITEMTEMPLATE *)&buf[offset];
    item1->style = WS_CHILD | WS_VISIBLE | SS_LEFT;
    item1->x = 10; item1->y = 8; item1->cx = 170; item1->cy = 10;
    item1->id = IDC_PWD_LABEL;
    offset += sizeof(DLGITEMTEMPLATE);
    *(WORD *)&buf[offset] = 0xFFFF; offset += sizeof(WORD);
    *(WORD *)&buf[offset] = 0x0082; offset += sizeof(WORD);
    {
        const WCHAR text[] = L"Enter password:";
        memcpy(&buf[offset], text, sizeof(text));
        offset += sizeof(text);
    }
    *(WORD *)&buf[offset] = 0; offset += sizeof(WORD);

    /* EDIT (password masked) */
    offset = (offset + 3) & ~3;
    DLGITEMTEMPLATE *item2 = (DLGITEMTEMPLATE *)&buf[offset];
    item2->style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL | ES_PASSWORD;
    item2->x = 10; item2->y = 22; item2->cx = 105; item2->cy = 14;
    item2->id = IDC_PWD_ENTRY;
    offset += sizeof(DLGITEMTEMPLATE);
    *(WORD *)&buf[offset] = 0xFFFF; offset += sizeof(WORD);
    *(WORD *)&buf[offset] = 0x0081; offset += sizeof(WORD);
    *(WCHAR *)&buf[offset] = L'\0'; offset += sizeof(WCHAR);
    *(WORD *)&buf[offset] = 0; offset += sizeof(WORD);

    /* BUTTON */
    offset = (offset + 3) & ~3;
    DLGITEMTEMPLATE *item3 = (DLGITEMTEMPLATE *)&buf[offset];
    item3->style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON;
    item3->x = 125; item3->y = 22; item3->cx = 55; item3->cy = 14;
    item3->id = IDC_PWD_OK;
    offset += sizeof(DLGITEMTEMPLATE);
    *(WORD *)&buf[offset] = 0xFFFF; offset += sizeof(WORD);
    *(WORD *)&buf[offset] = 0x0080; offset += sizeof(WORD);
    {
        const WCHAR text[] = L"OK";
        memcpy(&buf[offset], text, sizeof(text));
        offset += sizeof(text);
    }
    *(WORD *)&buf[offset] = 0; offset += sizeof(WORD);

    INT_PTR result = DialogBoxIndirectA(hInst, (DLGTEMPLATE *)buf, parent, PasswordDlgProc);
    return result == IDOK;
}

static INT_PTR CALLBACK LoginDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_INITDIALOG: {
        if (g_font_ui) gui_apply_font_to_window(hwnd);
        int dw = dpi_scale(LOGIN_WIDTH), dh = dpi_scale(LOGIN_HEIGHT);
        int x = (GetSystemMetrics(SM_CXSCREEN) - dw) / 2;
        int y = (GetSystemMetrics(SM_CYSCREEN) - dh) / 2;
        MoveWindow(hwnd, x, y, dw, dh, TRUE);
        HWND lbl = GetDlgItem(hwnd, IDC_LOGIN_LABEL);
        HWND edt = GetDlgItem(hwnd, IDC_LOGIN_ENTRY);
        HWND btn = GetDlgItem(hwnd, IDC_LOGIN_BUTTON);
        if (lbl) MoveWindow(lbl, dpi_scale(20), dpi_scale(18), dpi_scale(340), dpi_scale(24), TRUE);
        if (edt) MoveWindow(edt, dpi_scale(20), dpi_scale(50), dpi_scale(240), dpi_scale(28), TRUE);
        if (btn) MoveWindow(btn, dpi_scale(270), dpi_scale(48), dpi_scale(90), dpi_scale(32), TRUE);
        gui_set_dark_titlebar(hwnd);
        gui_theme_children(hwnd);
        SetFocus(edt ? edt : hwnd);
        return FALSE;
    }
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return (INT_PTR)gui_on_ctlcolor(msg, wParam, lParam);

    case WM_COMMAND:
        if (LOWORD(wParam) == IDC_LOGIN_BUTTON || LOWORD(wParam) == IDOK) {
            char initials[MAX_INITIALS_LEN];
            GetDlgItemTextA(hwnd, IDC_LOGIN_ENTRY, initials, MAX_INITIALS_LEN);
            str_trim(initials);
            str_upper(initials);

            if (!validate_initials(initials)) {
                show_error(hwnd, "Please enter valid initials (2-5 alphanumeric characters).");
                return TRUE;
            }

            /* Check if user exists, create as Assembler if not */
            char role[32] = {0};
            if (!db_get_user_role(s_login_app->db, initials, role, sizeof(role))) {
                db_create_user(s_login_app->db, initials, "Assembler");
                str_copy(role, "Assembler", sizeof(role));
            }

            /* Check if password is required */
            if (db_user_has_password(s_login_app->db, initials)) {
                str_copy(s_login_initials, initials, MAX_INITIALS_LEN);
                if (!show_password_dialog(hwnd, s_login_app->hInstance)) {
                    return TRUE;  /* Password failed or cancelled - stay on login */
                }
            }

            str_copy(s_login_app->current_user, initials, MAX_INITIALS_LEN);
            str_copy(s_login_app->user_role, role, sizeof(s_login_app->user_role));

            db_add_audit(s_login_app->db, 0, 0, "LOGIN", initials, "User logged in");
            EndDialog(hwnd, IDOK);
            return TRUE;
        }
        if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        break;

    case WM_CLOSE:
        EndDialog(hwnd, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

bool gui_show_login_dialog(HWND parent, AppState *app)
{
    s_login_app = app;
    HINSTANCE hInst = app->hInstance;

    /*
     * Build an in-memory dialog template with 3 controls:
     *   - STATIC label   ("Enter your initials:")
     *   - EDIT box        (IDC_LOGIN_ENTRY)
     *   - BUTTON          (IDC_LOGIN_BUTTON, default push-button)
     *
     * All strings are wide-char in the template, items DWORD-aligned.
     */
    /*
     * Layout reference (packed, 2-byte aligned):
     *   DLGTEMPLATE, menu(WORD), cls(WORD), title(WCHAR[24]),
     *   DLGITEMTEMPLATE[3] with cls_arr(0xFFFF), cls_id, text, extra
     * Built manually in buf[] below for proper DWORD alignment.
     */

    /* Use a byte buffer to ensure proper DWORD alignment of each DLGITEMTEMPLATE */
    BYTE buf[512];
    memset(buf, 0, sizeof(buf));
    int offset = 0;

    /* --- DLGTEMPLATE header --- */
    DLGTEMPLATE *tmpl = (DLGTEMPLATE *)&buf[offset];
    tmpl->style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
    tmpl->dwExtendedStyle = 0;
    tmpl->cdit = 3;   /* 3 controls */
    tmpl->x = 0;
    tmpl->y = 0;
    tmpl->cx = 190;   /* dialog units */
    tmpl->cy = 55;
    offset += sizeof(DLGTEMPLATE);

    /* menu array: none */
    *(WORD *)&buf[offset] = 0; offset += sizeof(WORD);
    /* class array: default */
    *(WORD *)&buf[offset] = 0; offset += sizeof(WORD);
    /* title: "Login - Enter Initials" */
    {
        const WCHAR title[] = L"Login - Enter Initials";
        int len = (int)(sizeof(title));
        memcpy(&buf[offset], title, len);
        offset += len;
    }

    /* --- Control 1: STATIC label --- */
    /* Align to DWORD */
    offset = (offset + 3) & ~3;
    DLGITEMTEMPLATE *item1 = (DLGITEMTEMPLATE *)&buf[offset];
    item1->style = WS_CHILD | WS_VISIBLE | SS_LEFT;
    item1->x = 10;
    item1->y = 8;
    item1->cx = 110;
    item1->cy = 10;
    item1->id = IDC_LOGIN_LABEL;
    offset += sizeof(DLGITEMTEMPLATE);
    /* class: STATIC (0x0082) */
    *(WORD *)&buf[offset] = 0xFFFF; offset += sizeof(WORD);
    *(WORD *)&buf[offset] = 0x0082; offset += sizeof(WORD);
    /* text */
    {
        const WCHAR text[] = L"Enter your initials:";
        int len = (int)(sizeof(text));
        memcpy(&buf[offset], text, len);
        offset += len;
    }
    /* extra data */
    *(WORD *)&buf[offset] = 0; offset += sizeof(WORD);

    /* --- Control 2: EDIT --- */
    offset = (offset + 3) & ~3;
    DLGITEMTEMPLATE *item2 = (DLGITEMTEMPLATE *)&buf[offset];
    item2->style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL | ES_UPPERCASE;
    item2->x = 10;
    item2->y = 22;
    item2->cx = 105;
    item2->cy = 14;
    item2->id = IDC_LOGIN_ENTRY;
    offset += sizeof(DLGITEMTEMPLATE);
    /* class: EDIT (0x0081) */
    *(WORD *)&buf[offset] = 0xFFFF; offset += sizeof(WORD);
    *(WORD *)&buf[offset] = 0x0081; offset += sizeof(WORD);
    /* text: empty */
    *(WCHAR *)&buf[offset] = L'\0'; offset += sizeof(WCHAR);
    /* extra data */
    *(WORD *)&buf[offset] = 0; offset += sizeof(WORD);

    /* --- Control 3: BUTTON (defpushbutton) --- */
    offset = (offset + 3) & ~3;
    DLGITEMTEMPLATE *item3 = (DLGITEMTEMPLATE *)&buf[offset];
    item3->style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON;
    item3->x = 125;
    item3->y = 22;
    item3->cx = 55;
    item3->cy = 14;
    item3->id = IDC_LOGIN_BUTTON;
    offset += sizeof(DLGITEMTEMPLATE);
    /* class: BUTTON (0x0080) */
    *(WORD *)&buf[offset] = 0xFFFF; offset += sizeof(WORD);
    *(WORD *)&buf[offset] = 0x0080; offset += sizeof(WORD);
    /* text */
    {
        const WCHAR text[] = L"Login";
        int len = (int)(sizeof(text));
        memcpy(&buf[offset], text, len);
        offset += len;
    }
    /* extra data */
    *(WORD *)&buf[offset] = 0; offset += sizeof(WORD);

    INT_PTR result = DialogBoxIndirectA(hInst, (DLGTEMPLATE *)buf, parent, LoginDlgProc);
    return result == IDOK;
}

/* ──── Window Registration ────────────────────────────────────────────────── */

/* ──── Modal Popup Window Class ───────────────────────────────────────────── */
/* The "STATIC" window class ignores WM_COMMAND from child buttons, so button
   clicks never reach the custom modal message loop.  This lightweight class
   re-posts WM_COMMAND as WM_APP so the modal loop's GetMessage can see it. */

/* Work area of the monitor this window is on, not the primary display. */
static void gui_work_area(HWND hwnd, RECT *work)
{
    HMONITOR mon = NULL;
    MONITORINFO mi;
    if (!work) return;
    if (hwnd)
        mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    mi.cbSize = sizeof(mi);
    if (mon && GetMonitorInfoA(mon, &mi)) {
        *work = mi.rcWork;
        return;
    }
    if (!SystemParametersInfoA(SPI_GETWORKAREA, 0, work, 0)) {
        work->left = 0;
        work->top = 0;
        work->right = GetSystemMetrics(SM_CXSCREEN);
        work->bottom = GetSystemMetrics(SM_CYSCREEN);
    }
}

/* Keep a requested pixel size inside the monitor work area (taskbar excluded). */
static void gui_clamp_to_workarea(HWND hwnd, int *w, int *h)
{
    RECT work;
    int maxw, maxh;
    if (!w || !h) return;
    gui_work_area(hwnd, &work);
    maxw = work.right - work.left;
    maxh = work.bottom - work.top;
    if (maxw < 200) maxw = 200;
    if (maxh < 160) maxh = 160;
    if (*w > maxw) *w = maxw;
    if (*h > maxh) *h = maxh;
}

/* Shrink a popup that does not fit the owner's monitor, and scale its children
   so buttons stay on screen at 150% and 200% DPI. The title bar is reserved
   so the bottom button is not clipped by the work area. Combo drop-lists
   stay usable. */
static void gui_fit_popup_to_workarea(HWND dlg)
{
    RECT work, wr, cr;
    HWND anchor;
    int frame_w, frame_h, maxw, maxh, avail_w, avail_h;
    int client_w, client_h, w, h, x, y;
    double sx = 1.0, sy = 1.0;
    if (!dlg) return;
    anchor = GetParent(dlg);
    if (!anchor) anchor = dlg;
    gui_work_area(anchor, &work);
    maxw = work.right - work.left;
    maxh = work.bottom - work.top;
    if (maxw < 200) maxw = 200;
    if (maxh < 160) maxh = 160;
    GetWindowRect(dlg, &wr);
    GetClientRect(dlg, &cr);
    client_w = cr.right - cr.left;
    client_h = cr.bottom - cr.top;
    if (client_w < 1) client_w = 1;
    if (client_h < 1) client_h = 1;
    frame_w = (wr.right - wr.left) - client_w;
    frame_h = (wr.bottom - wr.top) - client_h;
    if (frame_w < 0) frame_w = 0;
    if (frame_h < 0) frame_h = 0;
    avail_w = maxw - frame_w;
    avail_h = maxh - frame_h;
    if (avail_w < 160) avail_w = 160;
    if (avail_h < 120) avail_h = 120;
    if (client_w > avail_w) sx = (double)avail_w / (double)client_w;
    if (client_h > avail_h) sy = (double)avail_h / (double)client_h;
    if (sx < 0.995 || sy < 0.995) {
        HWND child = GetWindow(dlg, GW_CHILD);
        while (child) {
            HWND next = GetWindow(child, GW_HWNDNEXT);
            RECT r;
            int nw, nh;
            char cls[32];
            GetWindowRect(child, &r);
            MapWindowPoints(NULL, dlg, (POINT *)&r, 2);
            nw = (int)((r.right - r.left) * sx + 0.5);
            nh = (int)((r.bottom - r.top) * sy + 0.5);
            GetClassNameA(child, cls, (int)sizeof(cls));
            if (_stricmp(cls, "ComboBox") == 0) {
                int drop = dpi_scale(140);
                if (nh > drop) nh = drop;
                if (nh < dpi_scale(80)) nh = dpi_scale(80);
            }
            if (nw < dpi_scale(12)) nw = dpi_scale(12);
            if (nh < dpi_scale(12)) nh = dpi_scale(12);
            MoveWindow(child, (int)(r.left * sx + 0.5), (int)(r.top * sy + 0.5),
                       nw, nh, FALSE);
            child = next;
        }
    }
    w = (int)(client_w * sx + 0.5) + frame_w;
    h = (int)(client_h * sy + 0.5) + frame_h;
    if (w > maxw) w = maxw;
    if (h > maxh) h = maxh;
    x = work.left + (maxw - w) / 2;
    y = work.top + (maxh - h) / 2;
    if (x < work.left) x = work.left;
    if (y < work.top) y = work.top;
    MoveWindow(dlg, x, y, w, h, TRUE);
}

static LRESULT CALLBACK ModalPopupProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_CREATE:
        gui_set_dark_titlebar(hwnd);
        return 0;
    case WM_SHOWWINDOW:
        /* Children exist by the time the dialog is shown. Fit once. */
        if (wParam) {
            gui_theme_children(hwnd);
            gui_set_dark_titlebar(hwnd);
        }
        if (wParam && !GetPropA(hwnd, "SWQ_FITTED") && GetWindow(hwnd, GW_CHILD)) {
            SetPropA(hwnd, "SWQ_FITTED", (HANDLE)(INT_PTR)1);
            gui_fit_popup_to_workarea(hwnd);
        }
        break;
    case WM_ERASEBKGND:
        if (g_brush_bg) {
            RECT rc;
            GetClientRect(hwnd, &rc);
            FillRect((HDC)wParam, &rc, g_brush_bg);
            return 1;
        }
        break;
    case WM_DESTROY:
        RemovePropA(hwnd, "SWQ_FITTED");
        break;
    case WM_NCDESTROY: {
        HFONT ext_font = (HFONT)RemovePropA(hwnd, "SWQ_EXT_FONT");
        if (ext_font) DeleteObject(ext_font);
        break;
    }
    case WM_COMMAND:
        /* Re-post as WM_APP so the hand-rolled modal loop picks it up */
        PostMessageA(hwnd, WM_APP, wParam, lParam);
        return 0;
    case WM_NOTIFY: {
        NMHDR *nm = (NMHDR *)lParam;
        if (nm && nm->hwndFrom && nm->code == NM_CUSTOMDRAW) {
            char cls[40];
            cls[0] = '\0';
            GetClassNameA(nm->hwndFrom, cls, (int)sizeof(cls));
            if (_stricmp(cls, "SysHeader32") == 0)
                return gui_draw_header((NMCUSTOMDRAW *)lParam);
        }
        break;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLORDLG:
        return gui_on_ctlcolor(msg, wParam, lParam);
    case WM_SIZE: {
        /* Resize the read-only EDIT (id 200) and reposition close button (IDCANCEL) */
        int cw = LOWORD(lParam), ch = HIWORD(lParam);
        HWND rate_lv = GetDlgItem(hwnd, 9001);
        HWND rate_chart = GetDlgItem(hwnd, 9003);
        HWND ext_chart = GetDlgItem(hwnd, 5001);
        if (rate_lv && rate_chart) {
            int margin = dpi_scale(12);
            int btn_h = dpi_scale(28);
            int note_h = dpi_scale(36);
            int gap = dpi_scale(8);
            int btn_y = ch - margin - btn_h;
            int note_y = btn_y - gap - note_h;
            int body = note_y - margin - gap;
            int list_h, chart_h;
            HWND note = GetDlgItem(hwnd, 9004);
            HWND exp = GetDlgItem(hwnd, 9002);
            HWND close_btn = GetDlgItem(hwnd, IDCANCEL);
            int bw = dpi_scale(100);
            if (body < dpi_scale(160)) body = dpi_scale(160);
            list_h = body * 55 / 100;
            chart_h = body - list_h - gap;
            if (chart_h < dpi_scale(120)) chart_h = dpi_scale(120);
            MoveWindow(rate_lv, margin, margin, cw - 2 * margin, list_h, TRUE);
            MoveWindow(rate_chart, margin, margin + list_h + gap,
                       cw - 2 * margin, chart_h, TRUE);
            if (note)
                MoveWindow(note, margin, note_y, cw - 2 * margin, note_h, TRUE);
            if (exp)
                MoveWindow(exp, cw / 2 - bw - dpi_scale(8), btn_y, bw, btn_h, TRUE);
            if (close_btn)
                MoveWindow(close_btn, cw / 2 + dpi_scale(8), btn_y, bw, btn_h, TRUE);
            return 0;
        }
        if (ext_chart) {
            int margin = dpi_scale(10);
            int gap = dpi_scale(8);
            int kpi_h = dpi_scale(22);
            int btn_h = dpi_scale(28);
            int btn_w = dpi_scale(100);
            int kpi_w = (cw - 2 * margin - 3 * gap) / 4;
            int top, grid_h, cell_w, cell_h, btn_y;
            int k;
            if (kpi_w < 1) kpi_w = 1;
            for (k = 0; k < 8; k++) {
                HWND lbl = GetDlgItem(hwnd, 5010 + k);
                int x = margin + (k % 4) * (kpi_w + gap);
                int y = margin + (k / 4) * (kpi_h + dpi_scale(4));
                if (lbl) MoveWindow(lbl, x, y, kpi_w, kpi_h, TRUE);
            }
            top = margin + 2 * (kpi_h + dpi_scale(4)) + gap;
            btn_y = ch - margin - btn_h;
            grid_h = btn_y - gap - top;
            if (grid_h < dpi_scale(160)) grid_h = dpi_scale(160);
            cell_w = (cw - 2 * margin - gap) / 2;
            cell_h = (grid_h - gap) / 2;
            if (cell_w < dpi_scale(80)) cell_w = dpi_scale(80);
            if (cell_h < dpi_scale(80)) cell_h = dpi_scale(80);
            MoveWindow(GetDlgItem(hwnd, 5001), margin, top, cell_w, cell_h, TRUE);
            MoveWindow(GetDlgItem(hwnd, 5002), margin + cell_w + gap, top, cell_w, cell_h, TRUE);
            MoveWindow(GetDlgItem(hwnd, 5003), margin, top + cell_h + gap, cell_w, cell_h, TRUE);
            MoveWindow(GetDlgItem(hwnd, 5004), margin + cell_w + gap, top + cell_h + gap,
                       cell_w, cell_h, TRUE);
            if (GetDlgItem(hwnd, IDCANCEL))
                MoveWindow(GetDlgItem(hwnd, IDCANCEL), (cw - btn_w) / 2, btn_y, btn_w, btn_h, TRUE);
            return 0;
        }
        HWND edit = GetDlgItem(hwnd, 200);
        HWND btn  = GetDlgItem(hwnd, IDCANCEL);
        if (edit && btn) {
            int margin = dpi_scale(10), btn_w = dpi_scale(80), btn_h = dpi_scale(28);
            int btn_y = ch - margin - btn_h;
            if (btn_y < margin) btn_y = margin;
            MoveWindow(edit, margin, margin, cw - 2 * margin, btn_y - margin - margin, TRUE);
            MoveWindow(btn, (cw - btn_w) / 2, btn_y, btn_w, btn_h, TRUE);
        }
        return 0;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lParam;
        int minw = dpi_scale(350);
        int minh = dpi_scale(300);
        gui_clamp_to_workarea(hwnd, &minw, &minh);
        mmi->ptMinTrackSize.x = minw;
        mmi->ptMinTrackSize.y = minh;
        return 0;
    }
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

bool gui_register_class(HINSTANCE hInst)
{
    gui_init_theme();

    /* Register modal popup helper class */
    WNDCLASSEXA pc;
    memset(&pc, 0, sizeof(pc));
    pc.cbSize = sizeof(pc);
    pc.lpfnWndProc = ModalPopupProc;
    pc.hInstance = hInst;
    pc.hCursor = LoadCursor(NULL, IDC_ARROW);
    pc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    pc.lpszClassName = MODAL_POPUP_CLASS;
    RegisterClassExA(&pc);

    /* Register main window class */
    WNDCLASSEXA wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = WND_CLASS;
    wc.hIcon = LoadIconA(hInst, "IDI_APPICON");
    wc.hIconSm = LoadIconA(hInst, "IDI_APPICON");
    if (!wc.hIcon) wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    if (!wc.hIconSm) wc.hIconSm = LoadIcon(NULL, IDI_APPLICATION);
    return RegisterClassExA(&wc) != 0;
}

HWND gui_create_main_window(HINSTANCE hInst, AppState *app)
{
    HWND hwnd = CreateWindowExA(0, WND_CLASS, APP_TITLE,
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, dpi_scale(MAIN_WIDTH), dpi_scale(MAIN_HEIGHT),
        NULL, NULL, hInst, app);
    if (hwnd) {
        app->hwnd_statusbar = CreateWindowExA(0, STATUSCLASSNAMEA, NULL,
            WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
            0, 0, 0, 0, hwnd, (HMENU)(intptr_t)IDC_STATUSBAR,
            GetModuleHandle(NULL), NULL);
        gui_set_dark_titlebar(hwnd);
    }
    return hwnd;
}

void gui_update_statusbar(AppState *app)
{
    if (!app->hwnd_statusbar) return;

    /* Set 3 parts — user | DB path | mode/DPI/status */
    int parts[3] = { dpi_scale(180), dpi_scale(520), -1 };
    SendMessageA(app->hwnd_statusbar, SB_SETPARTS, 3, (LPARAM)parts);

    char user_info[128];
    snprintf(user_info, sizeof(user_info), " User: %s (%s)", app->current_user, app->user_role);
    SendMessageA(app->hwnd_statusbar, SB_SETTEXTA, 0, (LPARAM)user_info);

    char db_info[MAX_PATH_LEN + 8];
    snprintf(db_info, sizeof(db_info), " DB: %s", app->db_path);
    SendMessageA(app->hwnd_statusbar, SB_SETTEXTA, 1, (LPARAM)db_info);

    char status[256];
    if (app->last_search_note[0])
        snprintf(status, sizeof(status), " %s", app->last_search_note);
    else if (app->last_data_refresh[0])
        snprintf(status, sizeof(status), " %s | DPI %d%% | As of %s",
                 app->network_db ? "Network multi-user" : "Local",
                 (int)(g_dpi_scale * 100.0f + 0.5f),
                 app->last_data_refresh);
    else
        snprintf(status, sizeof(status), " %s | DPI %d%% | Ready",
                 app->network_db ? "Network multi-user" : "Local",
                 (int)(g_dpi_scale * 100.0f + 0.5f));
    SendMessageA(app->hwnd_statusbar, SB_SETTEXTA, 2, (LPARAM)status);
}

/* ──── Tab Page Panel Subclass ────────────────────────────────────────────── */
/*
 * The tab page panels are STATIC windows. By default, the STATIC class
 * swallows WM_COMMAND and WM_NOTIFY from child controls (buttons, combos,
 * list views, etc.) instead of forwarding them. We subclass each panel
 * to relay those messages to the top-level main window so that MainWndProc
 * can handle all control interactions.
 */
/* Combo windows include the drop list. Measure the closed field so the
   scroll range matches what the operator sees. */
static int gui_child_content_bottom(HWND child, HWND parent)
{
    RECT r;
    GetWindowRect(child, &r);
    MapWindowPoints(NULL, parent, (POINT *)&r, 2);
    char cls[32];
    GetClassNameA(child, cls, (int)sizeof(cls));
    if (_stricmp(cls, "ComboBox") == 0) {
        int closed = dpi_scale(24);
        if ((r.bottom - r.top) > closed)
            return r.top + closed;
    }
    return r.bottom;
}

static int gui_canvas_content_h(HWND canvas)
{
    int maxb = 0;
    if (!canvas) return 0;
    HWND child = GetWindow(canvas, GW_CHILD);
    while (child) {
        int bottom = gui_child_content_bottom(child, canvas);
        if (bottom > maxb) maxb = bottom;
        child = GetWindow(child, GW_HWNDNEXT);
    }
    return maxb + dpi_scale(24);
}

static void gui_update_one_scroll(HWND host, HWND canvas, int *scroll)
{
    RECT rc;
    int ch, cw, max_scroll;
    SCROLLINFO si;
    if (!host || !canvas || !scroll) return;
    GetClientRect(host, &rc);
    ch = gui_canvas_content_h(canvas);
    cw = rc.right;
    if (cw < 8) cw = 8;
    if (ch < rc.bottom) ch = rc.bottom;
    max_scroll = ch - rc.bottom;
    if (max_scroll < 0) max_scroll = 0;
    if (*scroll > max_scroll) *scroll = max_scroll;
    if (*scroll < 0) *scroll = 0;
    MoveWindow(canvas, 0, -*scroll, cw, ch, TRUE);
    /* Children of a hidden page often never paint until the mouse moves. */
    RedrawWindow(canvas, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
    memset(&si, 0, sizeof(si));
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = ch > 0 ? ch - 1 : 0;
    si.nPage = (UINT)(rc.bottom > 0 ? rc.bottom : 1);
    si.nPos = *scroll;
    SetScrollInfo(host, SB_VERT, &si, TRUE);
}

static void gui_scroll_hosts(AppState *app, int tab, HWND *host, HWND *canvas, int **scroll)
{
    *host = NULL;
    *canvas = NULL;
    *scroll = NULL;
    if (!app) return;
    if (tab == TAB_SETTINGS) {
        *host = app->tab_pages[TAB_SETTINGS];
        *canvas = app->settings_canvas;
        *scroll = &s_settings_scroll;
    } else if (tab == TAB_LOG) {
        *host = app->tab_pages[TAB_LOG];
        *canvas = app->log_canvas;
        *scroll = &s_log_scroll;
    } else if (tab == TAB_ANALYZE) {
        *host = app->tab_pages[TAB_ANALYZE];
        *canvas = app->anl_canvas;
        *scroll = &s_anl_scroll;
    } else if (tab == TAB_DASHBOARD) {
        *host = app->tab_pages[TAB_DASHBOARD];
        *canvas = app->dash_canvas;
        *scroll = &s_dash_scroll;
    } else if (tab == TAB_QUALITY) {
        *host = app->tab_pages[TAB_QUALITY];
        *canvas = app->qr_canvas;
        *scroll = &s_qr_scroll;
    }
}

static void gui_update_settings_scroll(AppState *app)
{
    if (!app || !app->tab_pages[TAB_SETTINGS] || !app->settings_canvas) return;
    gui_update_one_scroll(app->tab_pages[TAB_SETTINGS], app->settings_canvas, &s_settings_scroll);
}

static void gui_update_log_scroll(AppState *app)
{
    if (!app || !app->tab_pages[TAB_LOG] || !app->log_canvas) return;
    gui_update_one_scroll(app->tab_pages[TAB_LOG], app->log_canvas, &s_log_scroll);
}

static void gui_update_anl_scroll(AppState *app)
{
    if (!app || !app->anl_canvas) return;
    gui_update_one_scroll(app->tab_pages[TAB_ANALYZE], app->anl_canvas, &s_anl_scroll);
}

static void gui_update_dash_scroll(AppState *app)
{
    if (!app || !app->dash_canvas) return;
    gui_update_one_scroll(app->tab_pages[TAB_DASHBOARD], app->dash_canvas, &s_dash_scroll);
}

static void gui_update_qr_scroll(AppState *app)
{
    if (!app || !app->qr_canvas) return;
    gui_update_one_scroll(app->tab_pages[TAB_QUALITY], app->qr_canvas, &s_qr_scroll);
}

static void gui_page_vscroll(AppState *app, int tab, WPARAM wParam)
{
    HWND host, canvas;
    int *scroll;
    RECT rc;
    int line, page, pos;
    gui_scroll_hosts(app, tab, &host, &canvas, &scroll);
    if (!host || !canvas || !scroll) return;
    GetClientRect(host, &rc);
    line = dpi_scale(32);
    page = rc.bottom * 8 / 10;
    if (page < line) page = line;
    pos = *scroll;
    switch (LOWORD(wParam)) {
    case SB_LINEUP:     pos -= line; break;
    case SB_LINEDOWN:   pos += line; break;
    case SB_PAGEUP:     pos -= page; break;
    case SB_PAGEDOWN:   pos += page; break;
    case SB_TOP:        pos = 0; break;
    case SB_BOTTOM:     pos = 100000; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION:
        pos = (int)HIWORD(wParam);
        break;
    default:
        return;
    }
    *scroll = pos;
    gui_update_one_scroll(host, canvas, scroll);
}

static LRESULT CALLBACK TabPageSubclassProc(
    HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
    UINT_PTR uIdSubclass, DWORD_PTR dwRefData)
{
    HWND hwndMain = (HWND)dwRefData;

    switch (msg) {
    case WM_COMMAND:
        /* Forward button clicks, combo selections, etc. to main window */
        SendMessageA(hwndMain, WM_COMMAND, wParam, lParam);
        return 0;

    case WM_NOTIFY:
        /* The list view reads this return value for header and row colors. */
        return SendMessageA(hwndMain, WM_NOTIFY, wParam, lParam);

    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return gui_on_ctlcolor(msg, wParam, lParam);

    case WM_VSCROLL:
        if (g_app)
            gui_page_vscroll(g_app, (int)uIdSubclass, wParam);
        return 0;

    case WM_MOUSEWHEEL:
        if (g_app && (uIdSubclass == TAB_SETTINGS || uIdSubclass == TAB_LOG ||
                      uIdSubclass == TAB_ANALYZE || uIdSubclass == TAB_DASHBOARD ||
                      uIdSubclass == TAB_QUALITY)) {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            WPARAM wp = MAKEWPARAM(delta > 0 ? SB_LINEUP : SB_LINEDOWN, 0);
            for (int i = 0; i < 3; i++)
                gui_page_vscroll(g_app, (int)uIdSubclass, wp);
            return 0;
        }
        break;

    case WM_ERASEBKGND: {
        if (g_brush_bg) {
            RECT rc;
            GetClientRect(hwnd, &rc);
            FillRect((HDC)wParam, &rc, g_brush_bg);
            return 1;
        }
        break;
    }

    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, TabPageSubclassProc, uIdSubclass);
        break;
    }

    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

/* Equal-width owner-drawn tabs. Shrink them so the row still fits the window. */
static void gui_size_tab_items(HWND tab)
{
    HDC hdc;
    HFONT old = NULL;
    RECT rc;
    int count, i, max_w, avail;
    if (!tab) return;
    count = (int)SendMessageA(tab, TCM_GETITEMCOUNT, 0, 0);
    if (count < 1) return;
    hdc = GetDC(tab);
    if (!hdc) return;
    if (g_font_ui) old = (HFONT)SelectObject(hdc, g_font_ui);
    max_w = dpi_scale(64);
    for (i = 0; i < count; i++) {
        TCITEMA item;
        char text[64];
        SIZE sz;
        memset(&item, 0, sizeof(item));
        text[0] = '\0';
        item.mask = TCIF_TEXT;
        item.pszText = text;
        item.cchTextMax = (int)sizeof(text);
        if (SendMessageA(tab, TCM_GETITEMA, (WPARAM)i, (LPARAM)&item) &&
            GetTextExtentPoint32A(hdc, text, (int)strlen(text), &sz)) {
            int need = sz.cx + dpi_scale(22);
            if (need > max_w) max_w = need;
        }
    }
    if (old) SelectObject(hdc, old);
    ReleaseDC(tab, hdc);
    GetClientRect(tab, &rc);
    avail = rc.right - dpi_scale(6);
    if (avail > dpi_scale(80) && max_w * count > avail)
        max_w = avail / count;
    if (max_w < dpi_scale(40)) max_w = dpi_scale(40);
    {
        int height = dpi_scale(26);
        int prev_w = (int)(INT_PTR)GetPropA(tab, "SWQ_TAB_W");
        int prev_h = (int)(INT_PTR)GetPropA(tab, "SWQ_TAB_H");
        if (prev_w == max_w && prev_h == height) return;
        SetPropA(tab, "SWQ_TAB_W", (HANDLE)(INT_PTR)max_w);
        SetPropA(tab, "SWQ_TAB_H", (HANDLE)(INT_PTR)height);
        SendMessageA(tab, TCM_SETITEMSIZE, 0, MAKELPARAM(max_w, height));
    }
}

/* ──── Tab Creation ───────────────────────────────────────────────────────── */

void gui_create_tabs(AppState *app)
{
    RECT rc;
    GetClientRect(app->hwnd_main, &rc);

    app->hwnd_tab = CreateWindowExA(0, WC_TABCONTROLA, NULL,
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | TCS_TABS | TCS_OWNERDRAWFIXED,
        0, 0, rc.right, rc.bottom,
        app->hwnd_main, (HMENU)(intptr_t)IDC_TAB_CONTROL, app->hInstance, NULL);

    /* Add tab items */
    app->tab_count = 0;
    for (int i = 0; i < TAB_COUNT; i++) {
        if (i == TAB_QUALITY && !app->show_quality_tab) continue;
        TCITEMA tci;
        memset(&tci, 0, sizeof(tci));
        tci.mask = TCIF_TEXT;
        tci.pszText = (LPSTR)TAB_NAMES[i];
        SendMessageA(app->hwnd_tab, TCM_INSERTITEMA, app->tab_count, (LPARAM)&tci);
        app->tab_count++;
    }

    /* Create tab page panels and subclass them to forward messages */
    RECT tabrc;
    GetClientRect(app->hwnd_tab, &tabrc);
    SendMessageA(app->hwnd_tab, TCM_ADJUSTRECT, FALSE, (LPARAM)&tabrc);

    for (int i = 0; i < TAB_COUNT; i++) {
        /* WS_CLIPSIBLINGS: prevent a sibling tab page from painting over the active one */
        DWORD extra = (i == TAB_SETTINGS || i == TAB_LOG || i == TAB_ANALYZE ||
                       i == TAB_DASHBOARD || i == TAB_QUALITY) ? WS_VSCROLL : 0;
        app->tab_pages[i] = CreateWindowExA(0, "STATIC", NULL,
            WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS | extra,
            tabrc.left, tabrc.top,
            tabrc.right - tabrc.left, tabrc.bottom - tabrc.top,
            app->hwnd_tab, NULL, app->hInstance, NULL);

        /* Subclass each panel so WM_COMMAND/WM_NOTIFY reach MainWndProc */
        if (app->tab_pages[i])
            SetWindowSubclass(app->tab_pages[i], TabPageSubclassProc,
                              (UINT_PTR)i, (DWORD_PTR)app->hwnd_main);
    }

    /* Apply modern font to tab control */
    if (g_font_ui) {
        SendMessageA(app->hwnd_tab, WM_SETFONT, (WPARAM)g_font_ui, TRUE);
    }
    gui_size_tab_items(app->hwnd_tab);
}

/* ──── Tab Page Content ───────────────────────────────────────────────────── */

/* USB wedge scanners send the code then Enter. Search must run on Enter. */
static WNDPROC g_orig_mng_search_proc = NULL;
static WNDPROC g_orig_log_board_proc = NULL;
static WNDPROC g_orig_log_serial_proc = NULL;

static LRESULT CALLBACK ManageSearchEditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if ((msg == WM_KEYDOWN && wParam == VK_RETURN) ||
        (msg == WM_CHAR && (wParam == '\r' || wParam == '\n'))) {
        if (g_app)
            fn_refresh_manage_table_ex(g_app, true);
        return 0;
    }
    if (g_orig_mng_search_proc)
        return CallWindowProcA(g_orig_mng_search_proc, hwnd, msg, wParam, lParam);
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static LRESULT CALLBACK LogBoardCodeEditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if ((msg == WM_KEYDOWN && wParam == VK_RETURN) ||
        (msg == WM_CHAR && (wParam == '\r' || wParam == '\n'))) {
        if (g_app)
            fn_log_add_pending_board_code(g_app);
        return 0;
    }
    if (g_orig_log_board_proc)
        return CallWindowProcA(g_orig_log_board_proc, hwnd, msg, wParam, lParam);
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static LRESULT CALLBACK LogSerialEditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if ((msg == WM_KEYDOWN && wParam == VK_RETURN) ||
        (msg == WM_CHAR && (wParam == '\r' || wParam == '\n'))) {
        if (g_app)
            fn_log_resolve_serial_field(g_app);
        return 0;
    }
    if (g_orig_log_serial_proc)
        return CallWindowProcA(g_orig_log_serial_proc, hwnd, msg, wParam, lParam);
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

/* Wheel over a label, button, or single-line edit does nothing by itself.
   Forward it so the Log and Settings canvases scroll at high DPI. Combos,
   lists, and multiline edits keep their own wheel behavior. */
static LRESULT CALLBACK WheelForwardProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    WNDPROC old = (WNDPROC)GetPropA(hwnd, "SWQ_WHEEL_OLD");
    if (msg == WM_MOUSEWHEEL) {
        HWND parent = GetParent(hwnd);
        if (parent) {
            SendMessageA(parent, WM_MOUSEWHEEL, wParam, lParam);
            return 0;
        }
    }
    if (msg == WM_NCDESTROY)
        RemovePropA(hwnd, "SWQ_WHEEL_OLD");
    if (old)
        return CallWindowProcA(old, hwnd, msg, wParam, lParam);
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static BOOL CALLBACK wheel_forward_install(HWND child, LPARAM unused)
{
    char cls[32];
    LONG style;
    (void)unused;
    GetClassNameA(child, cls, (int)sizeof(cls));
    if (_stricmp(cls, "ComboBox") == 0) return TRUE;
    if (_stricmp(cls, "ListBox") == 0) return TRUE;
    if (_stricmp(cls, "SysListView32") == 0) return TRUE;
    if (_stricmp(cls, "SysDateTimePick32") == 0) return TRUE;
    if (_stricmp(cls, "Edit") == 0) {
        style = GetWindowLongA(child, GWL_STYLE);
        if (style & ES_MULTILINE) return TRUE;
    }
    if (GetPropA(child, "SWQ_WHEEL_OLD")) return TRUE;
    {
        WNDPROC old = (WNDPROC)SetWindowLongPtrA(child, GWLP_WNDPROC, (LONG_PTR)WheelForwardProc);
        SetPropA(child, "SWQ_WHEEL_OLD", (HANDLE)old);
    }
    return TRUE;
}

static void gui_install_wheel_forward(HWND parent)
{
    if (parent)
        EnumChildWindows(parent, wheel_forward_install, 0);
}

static void gui_capture_children(HWND parent, int y_min, int y_max,
                                 GuiPlaced *out, int *n, float *scale_out)
{
    HWND child;
    float scale = g_dpi_scale > 0.01f ? g_dpi_scale : 1.0f;
    if (n) *n = 0;
    if (scale_out) *scale_out = scale;
    if (!parent || !out || !n) return;
    child = GetWindow(parent, GW_CHILD);
    while (child && *n < GUI_PLACED_MAX) {
        RECT r;
        int top;
        GetWindowRect(child, &r);
        MapWindowPoints(NULL, parent, (POINT *)&r, 2);
        top = (int)(r.top / scale + 0.5f);
        if (top >= y_min && top < y_max) {
            out[*n].hwnd = child;
            out[*n].x = r.left;
            out[*n].y = r.top;
            out[*n].w = r.right - r.left;
            out[*n].h = r.bottom - r.top;
            if (out[*n].w < 1) out[*n].w = 1;
            if (out[*n].h < 1) out[*n].h = 1;
            (*n)++;
        }
        child = GetWindow(child, GW_HWNDNEXT);
    }
}

/* Shrink a captured row on X so the rightmost control stays inside avail_right.
   Y and height stay put, which keeps combo drop-lists and the log scroll range. */
static void gui_fit_captured(const GuiPlaced *slots, int n, float cap_scale, int avail_right)
{
    int design_right = 0;
    double fit = 1.0;
    float ratio;
    int edge;
    if (!slots || n <= 0 || avail_right < 80) return;
    if (cap_scale < 0.01f) cap_scale = 1.0f;
    ratio = g_dpi_scale / cap_scale;
    if (ratio < 0.01f) ratio = 1.0f;
    for (int i = 0; i < n; i++) {
        int right = (int)((slots[i].x + slots[i].w) * ratio + 0.5f);
        if (right > design_right) design_right = right;
    }
    edge = avail_right - dpi_scale(6);
    if (edge < 80) edge = 80;
    if (design_right > edge && design_right > 0)
        fit = (double)edge / (double)design_right;
    if (fit < 0.45) fit = 0.45;
    if (fit > 1.0) fit = 1.0;
    for (int i = 0; i < n; i++) {
        int x, y, w, h;
        if (!slots[i].hwnd || !IsWindow(slots[i].hwnd)) continue;
        x = (int)(slots[i].x * ratio * fit + 0.5);
        y = (int)(slots[i].y * ratio + 0.5);
        w = (int)(slots[i].w * ratio * fit + 0.5);
        h = (int)(slots[i].h * ratio + 0.5);
        if (w < 1) w = 1;
        if (h < 1) h = 1;
        MoveWindow(slots[i].hwnd, x, y, w, h, FALSE);
    }
}

void gui_create_log_tab(AppState *app)
{
    HWND host = app->tab_pages[TAB_LOG];
    RECT hrc;
    GetClientRect(host, &hrc);
    app->log_canvas = CreateWindowExA(0, "STATIC", NULL,
        WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
        0, 0, hrc.right > 0 ? hrc.right : dpi_scale(900), dpi_scale(640),
        host, NULL, app->hInstance, NULL);
    if (app->log_canvas)
        SetWindowSubclass(app->log_canvas, TabPageSubclassProc,
                          (UINT_PTR)TAB_LOG, (DWORD_PTR)app->hwnd_main);
    HWND page = app->log_canvas ? app->log_canvas : host;
    int y = 10, lw = 120, fw = 200, gap = 30;

    create_label(page, "Product:", 10, y, lw, 20, 0);
    app->log_product = create_combo(page, 130, y, fw, 200, IDC_LOG_PRODUCT);
    gui_populate_products(app, app->log_product, false, true);
    app->log_custom_product = create_edit(page, "", 340, y, fw, 22, IDC_LOG_CUSTOM_PRODUCT, 0);
    SendMessageA(app->log_custom_product, EM_SETLIMITTEXT, MAX_NAME_LEN - 1, 0);
    ShowWindow(app->log_custom_product, SW_HIDE);
    y += gap;

    create_label(page, "Stage Found:", 10, y, lw, 20, 0);
    app->log_stage_found = create_combo(page, 130, y, fw, 200, IDC_LOG_STAGE_FOUND);
    app->log_custom_stage = create_edit(page, "", 340, y, fw, 22, IDC_LOG_CUSTOM_STAGE, 0);
    SendMessageA(app->log_custom_stage, EM_SETLIMITTEXT, MAX_NAME_LEN - 1, 0);
    ShowWindow(app->log_custom_stage, SW_HIDE);
    y += gap;

    create_label(page, "Suspected Source:", 10, y, lw, 20, 0);
    app->log_suspected = create_combo(page, 130, y, fw, 200, IDC_LOG_SUSPECTED);
    app->log_custom_suspect = create_edit(page, "", 340, y, fw, 22, IDC_LOG_CUSTOM_SUSPECT, 0);
    SendMessageA(app->log_custom_suspect, EM_SETLIMITTEXT, MAX_NAME_LEN - 1, 0);
    ShowWindow(app->log_custom_suspect, SW_HIDE);
    y += gap;

    create_label(page, "Category:", 10, y, lw, 20, 0);
    app->log_category = create_combo(page, 130, y, fw, 200, IDC_LOG_CATEGORY);
    gui_populate_categories(app, app->log_category, false, true);
    app->log_custom_category = create_edit(page, "", 340, y, fw, 22, IDC_LOG_CUSTOM_CATEGORY, 0);
    SendMessageA(app->log_custom_category, EM_SETLIMITTEXT, MAX_NAME_LEN - 1, 0);
    ShowWindow(app->log_custom_category, SW_HIDE);
    y += gap;

    create_label(page, "Component:", 10, y, lw, 20, 0);
    app->log_component = CreateWindowExA(0, "COMBOBOX", NULL,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWN | CBS_HASSTRINGS |
        CBS_AUTOHSCROLL | WS_VSCROLL,
        dpi_scale(130), dpi_scale(y), dpi_scale(fw), dpi_scale(200),
        page, (HMENU)(intptr_t)IDC_LOG_COMPONENT, NULL, NULL);
    SendMessageA(app->log_component, CB_LIMITTEXT, MAX_COMPONENT_LEN - 1, 0);
    gui_populate_components(app, app->log_component);
    y += gap;

    create_label(page, "Part Number:", 10, y, lw, 20, 0);
    app->log_part_number = CreateWindowExA(0, "COMBOBOX", NULL,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWN | CBS_HASSTRINGS |
        CBS_AUTOHSCROLL | WS_VSCROLL,
        dpi_scale(130), dpi_scale(y), dpi_scale(fw), dpi_scale(200),
        page, (HMENU)(intptr_t)IDC_LOG_PART, NULL, NULL);
    SendMessageA(app->log_part_number, CB_LIMITTEXT, MAX_PART_NUMBER_LEN - 1, 0);
    gui_populate_part_numbers(app, app->log_part_number);
    y += gap;

    create_label(page, "Parts:", 10, y, lw, 20, 0);
    app->log_parts_list = CreateWindowExA(WS_EX_CLIENTEDGE, "LISTBOX", NULL,
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY,
        dpi_scale(130), dpi_scale(y), dpi_scale(280), dpi_scale(72),
        page, (HMENU)(intptr_t)IDC_LOG_PARTS_LIST, NULL, NULL);
    app->log_part_add = create_button(page, "Add", 420, y, 70, 24, IDC_LOG_PART_ADD);
    app->log_part_remove = create_button(page, "Remove", 500, y, 70, 24, IDC_LOG_PART_REMOVE);
    y += 78;

    create_label(page, "Severity:", 10, y, lw, 20, 0);
    app->log_severity = create_combo(page, 130, y, fw, 200, IDC_LOG_SEVERITY);
    combo_populate(app->log_severity, SEVERITY_NAMES + 1, SEVERITY_COUNT - 1);
    y += gap;

    create_label(page, "Serial Number:", 10, y, lw, 20, 0);
    app->log_serial = create_edit(page, "", 130, y, fw, 22, IDC_LOG_SERIAL, 0);
    SendMessageA(app->log_serial, EM_SETLIMITTEXT, MAX_SERIAL_LEN - 1, 0);
    app->log_no_serial = create_checkbox(page, "No serial", 340, y, 110, 22, IDC_LOG_NO_SERIAL);
    g_orig_log_serial_proc = (WNDPROC)SetWindowLongPtrA(app->log_serial,
        GWLP_WNDPROC, (LONG_PTR)LogSerialEditProc);
    y += gap;

    create_label(page, "Board codes:", 10, y, lw, 20, 0);
    app->log_board_code = create_edit(page, "", 130, y, fw, 22, IDC_LOG_BOARD_CODE, 0);
    SendMessageA(app->log_board_code, EM_SETLIMITTEXT, MAX_BOARD_CODE_LEN - 1, 0);
    g_orig_log_board_proc = (WNDPROC)SetWindowLongPtrA(app->log_board_code,
        GWLP_WNDPROC, (LONG_PTR)LogBoardCodeEditProc);
    app->log_board_list = CreateWindowExA(WS_EX_CLIENTEDGE, "LISTBOX", NULL,
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY,
        dpi_scale(340), dpi_scale(y), dpi_scale(200), dpi_scale(52),
        page, (HMENU)(intptr_t)IDC_LOG_BOARD_LIST, NULL, NULL);
    app->log_board_remove = create_button(page, "Remove", 550, y, 70, 24, IDC_LOG_BOARD_REMOVE);
    y += 56;

    create_label(page, "Run Number:", 10, y, lw, 20, 0);
    app->log_run = create_edit(page, "", 130, y, fw, 22, IDC_LOG_RUN, 0);
    SendMessageA(app->log_run, EM_SETLIMITTEXT, MAX_RUN_LEN - 1, 0);
    y += gap;

    create_label(page, "Comments:", 10, y, lw, 20, 0);
    app->log_comment = create_multiline_edit(page, 130, y, 400, 120, IDC_LOG_COMMENT, false);
    SendMessageA(app->log_comment, EM_SETLIMITTEXT, MAX_COMMENT_LEN - 1, 0);
    y += 130;

    create_label(page, "Status:", 10, y, lw, 20, 0);
    app->log_status = create_combo(page, 130, y, fw, 200, IDC_LOG_STATUS);
    gui_populate_statuses(app, app->log_status, false);
    SendMessageA(app->log_status, CB_SETCURSEL, 0, 0);
    y += gap;

    create_label(page, "Attachment:", 10, y, lw, 20, 0);
    app->log_attach_path = create_edit(page, "", 130, y, 300, 22, IDC_LOG_ATTACH_PATH, ES_READONLY);
    SendMessageA(app->log_attach_path, EM_SETLIMITTEXT, MAX_PATH_LEN - 1, 0);
    create_button(page, "Browse...", 440, y, 80, 24, IDC_LOG_ATTACH_BROWSE);
    y += gap + 10;

    /* Initials (read-only, filled from login) */
    create_label(page, "Initials:", 10, y, lw, 20, 0);
    app->log_initials = create_edit(page, app->current_user, 130, y, 100, 22, IDC_LOG_INITIALS, ES_READONLY);
    SendMessageA(app->log_initials, EM_SETLIMITTEXT, MAX_INITIALS_LEN - 1, 0);
    y += gap + 10;

    create_button(page, "Submit Defect", 130, y, 150, 30, IDC_LOG_SUBMIT);
    gui_capture_children(page, 0, 10000, s_log_placed, &s_log_placed_n, &s_log_placed_scale);
    gui_install_wheel_forward(page);
    s_log_scroll = 0;
    gui_update_log_scroll(app);
}

static int gui_manage_floor_keeps(int col)
{
    return col == 0 || col == 1 || col == 6 || col == COL_STATUS ||
           col == COL_DAYS_OPEN || col == COL_COMPONENT || col == COL_PART_NUMBER;
}

static void gui_apply_manage_columns(void)
{
    int i;
    if (!g_app || !g_app->mng_table) return;
    for (i = 0; i < DEFECT_COLUMN_COUNT; i++) {
        int w = s_mng_full_w[i];
        if (s_mng_floor_on && !gui_manage_floor_keeps(i))
            w = 0;
        ListView_SetColumnWidth(g_app->mng_table, i, w);
    }
}

static void gui_scale_manage_column_memory(float ratio)
{
    int i;
    /* Keep a drag-resized full view. Hidden floor columns stay in memory. */
    if (!s_mng_floor_on && g_app && g_app->mng_table) {
        for (i = 0; i < DEFECT_COLUMN_COUNT; i++) {
            int w = ListView_GetColumnWidth(g_app->mng_table, i);
            if (w > 0)
                s_mng_full_w[i] = w;
        }
    }
    if (ratio == 1.0f) {
        gui_apply_manage_columns();
        return;
    }
    for (i = 0; i < DEFECT_COLUMN_COUNT; i++) {
        if (s_mng_full_w[i] > 0)
            s_mng_full_w[i] = (int)(s_mng_full_w[i] * ratio + 0.5f);
        if (s_mng_full_w[i] > 0 && s_mng_full_w[i] < 8)
            s_mng_full_w[i] = 8;
    }
    gui_apply_manage_columns();
}

static void gui_toggle_manage_columns(AppState *app)
{
    HWND btn;
    int i;
    if (!app || !app->mng_table) return;
    if (!s_mng_floor_on) {
        for (i = 0; i < DEFECT_COLUMN_COUNT; i++) {
            int w = ListView_GetColumnWidth(app->mng_table, i);
            if (w > 0)
                s_mng_full_w[i] = w;
        }
    }
    s_mng_floor_on = !s_mng_floor_on;
    gui_apply_manage_columns();
    btn = GetDlgItem(app->tab_pages[TAB_MANAGE], IDC_MNG_COLUMNS);
    if (btn)
        SetWindowTextA(btn, s_mng_floor_on ? "All columns" : "Floor columns");
}

void gui_create_manage_tab(AppState *app)
{
    HWND page = app->tab_pages[TAB_MANAGE];

    /* Filters row */
    create_label(page, "Status:", 10, 10, 50, 20, 0);
    app->mng_status_filter = create_combo(page, 60, 8, 150, 200, IDC_MNG_STATUS_FILTER);
    gui_populate_statuses(app, app->mng_status_filter, true);

    create_label(page, "Product:", 220, 10, 50, 20, 0);
    app->mng_product_filter = create_combo(page, 275, 8, 150, 200, IDC_MNG_PRODUCT_FILTER);
    gui_populate_products(app, app->mng_product_filter, true, false);
    gui_add_custom_product_names(app, app->mng_product_filter);

    create_label(page, "Search:", 440, 10, 50, 20, 0);
    app->mng_serial_search = create_edit(page, "", 490, 8, 150, 22, IDC_MNG_SERIAL_SEARCH, 0);
    SendMessageA(app->mng_serial_search, EM_SETLIMITTEXT, MAX_BOARD_CODE_LEN - 1, 0);
    g_orig_mng_search_proc = (WNDPROC)SetWindowLongPtrA(app->mng_serial_search,
        GWLP_WNDPROC, (LONG_PTR)ManageSearchEditProc);

    create_button(page, "Search", 650, 7, 70, 24, IDC_MNG_SEARCH_BTN);
    create_button(page, "Clear", 725, 7, 60, 24, IDC_MNG_CLEAR_BTN);
    create_button(page, "Refresh", 790, 7, 70, 24, IDC_MNG_REFRESH);

    /* Action buttons */
    create_button(page, "View", 10, 38, 70, 24, IDC_MNG_VIEW);
    create_button(page, "Edit", 85, 38, 70, 24, IDC_MNG_EDIT);
    create_button(page, "Bulk Update", 160, 38, 100, 24, IDC_MNG_BULK_UPDATE);
    create_button(page, "Search Comments", 265, 38, 130, 24, IDC_MNG_SEARCH_COMMENTS);
    create_button(page, "Link QR", 405, 38, 80, 24, IDC_MNG_LINK_QR);
    create_button(page, "8D / CAPA", 495, 38, 90, 24, IDC_MNG_CAPA);
    create_button(page, "Repeats", 595, 38, 80, 24, IDC_MNG_REPEATS);
    create_button(page, "Export", 685, 38, 70, 24, IDC_MNG_EXPORT);
    create_button(page, "Floor columns", 765, 38, 120, 24, IDC_MNG_COLUMNS);

    /* Table */
    app->mng_table = create_listview(page, 10, 68, 860, 500, IDC_MNG_TABLE);

    /* Set up columns */
    int col_widths[] = { 40, 80, 80, 80, 80, 60, 80, 80, 120, 50, 120, 70, 120, 50, 50, 70, 90, 110 };
    for (int i = 0; i < DEFECT_COLUMN_COUNT; i++) {
        listview_add_column(app->mng_table, i, DEFECT_COLUMNS[i], col_widths[i]);
        s_mng_full_w[i] = ListView_GetColumnWidth(app->mng_table, i);
    }
    s_mng_floor_on = 0;

    gui_capture_children(page, 0, 66, s_mng_placed, &s_mng_placed_n, &s_mng_placed_scale);

    /* Enable multi-select for bulk operations */
    DWORD style = GetWindowLongA(app->mng_table, GWL_STYLE);
    style &= ~LVS_SINGLESEL;
    SetWindowLongA(app->mng_table, GWL_STYLE, style);
}

static HWND gui_make_canvas(AppState *app, int tab, int min_h)
{
    HWND host = app->tab_pages[tab];
    RECT hrc;
    HWND canvas;
    if (!host) return NULL;
    GetClientRect(host, &hrc);
    canvas = CreateWindowExA(0, "STATIC", NULL,
        WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
        0, 0,
        hrc.right > 0 ? hrc.right : dpi_scale(900),
        dpi_scale(min_h),
        host, NULL, app->hInstance, NULL);
    if (canvas)
        SetWindowSubclass(canvas, TabPageSubclassProc,
                          (UINT_PTR)tab, (DWORD_PTR)app->hwnd_main);
    return canvas;
}

void gui_create_analyze_tab(AppState *app)
{
    app->anl_canvas = gui_make_canvas(app, TAB_ANALYZE, 980);
    HWND page = app->anl_canvas ? app->anl_canvas : app->tab_pages[TAB_ANALYZE];

    create_label(page, "Product:", 10, 10, 55, 20, 0);
    app->anl_product = create_combo(page, 70, 8, 150, 200, IDC_ANL_PRODUCT);
    gui_populate_products(app, app->anl_product, true, false);
    gui_add_custom_product_names(app, app->anl_product);

    create_label(page, "Status:", 230, 10, 45, 20, 0);
    app->anl_status = create_combo(page, 280, 8, 120, 200, IDC_ANL_STATUS);
    gui_populate_statuses(app, app->anl_status, true);

    create_label(page, "Serial:", 410, 10, 45, 20, 0);
    app->anl_serial = create_edit(page, "", 460, 8, 120, 22, IDC_ANL_SERIAL, 0);
    SendMessageA(app->anl_serial, EM_SETLIMITTEXT, MAX_SERIAL_LEN - 1, 0);

    create_label(page, "Range:", 600, 10, 45, 20, 0);
    app->anl_range = create_combo(page, 650, 8, 140, 200, IDC_ANL_RANGE);
    {
        const char *ranges[] = { "Custom", "Last 7 days", "Last 30 days", "Last 90 days", "This month" };
        combo_populate(app->anl_range, ranges, 5);
        SendMessageA(app->anl_range, CB_SETCURSEL, 0, 0);
    }

    create_label(page, "From:", 10, 40, 35, 20, 0);
    app->anl_date_from = create_date_picker(page, 50, 38, 140, 22, IDC_ANL_DATE_FROM);

    create_label(page, "To:", 200, 40, 25, 20, 0);
    app->anl_date_to = create_date_picker(page, 230, 38, 140, 22, IDC_ANL_DATE_TO);

    create_label(page, "Granularity:", 390, 40, 70, 20, 0);
    app->anl_granularity = create_combo(page, 465, 38, 100, 200, IDC_ANL_GRANULARITY);
    {
        const char *gran[] = { "Daily", "Weekly", "Monthly" };
        combo_populate(app->anl_granularity, gran, 3);
        SendMessageA(app->anl_granularity, CB_SETCURSEL, 0, 0);
    }

    create_button(page, "Apply", 580, 37, 70, 24, IDC_ANL_APPLY);
    create_button(page, "Clear", 655, 37, 60, 24, IDC_ANL_CLEAR);
    create_button(page, "Export CSV", 725, 37, 90, 24, IDC_ANL_EXPORT_CSV);
    create_button(page, "Aging Report", 825, 37, 100, 24, IDC_ANL_AGING);

    /* Charts are placed again in WM_SIZE. Component sits beside Product. */
    int acw = 455, ach = 200, acx1 = 10, acx2 = 475;
    app->anl_chart_product   = chart_create(page, acx1, 70, acw, ach, IDC_ANL_CHART_PRODUCT);
    app->anl_chart_component = chart_create(page, acx2, 70, acw, ach, IDC_ANL_CHART_COMPONENT);
    app->anl_chart_stage     = chart_create(page, acx1, 280, acw, ach, IDC_ANL_CHART_STAGE);
    app->anl_chart_source    = chart_create(page, acx2, 280, acw, ach, IDC_ANL_CHART_SOURCE);
    app->anl_chart_timeline  = chart_create(page, acx1, 490, 920, ach, IDC_ANL_CHART_TIMELINE);

    /* Data table below charts */
    app->anl_table = create_listview(page, 10, 700, 920, 190, IDC_ANL_TABLE);
    gui_capture_children(page, 0, 66, s_anl_placed, &s_anl_placed_n, &s_anl_placed_scale);
    gui_install_wheel_forward(page);
    s_anl_scroll = 0;
}

void gui_create_dashboard_tab(AppState *app)
{
    app->dash_canvas = gui_make_canvas(app, TAB_DASHBOARD, 980);
    HWND page = app->dash_canvas ? app->dash_canvas : app->tab_pages[TAB_DASHBOARD];

    /* Four colored KPI cards across the top */
    int card_y = 12, card_h = 58, card_w = 220, gap = 12, x0 = 12;
    app->dash_open_label  = create_kpi_card(page, "Open Work: 0",
        x0, card_y, card_w, card_h, IDC_DASH_OPEN_LABEL);
    app->dash_crit_label  = create_kpi_card(page, "Critical: 0",
        x0 + (card_w + gap), card_y, card_w, card_h, IDC_DASH_CRIT_LABEL);
    app->dash_rate_label  = create_kpi_card(page, "Resolution: 0%",
        x0 + 2 * (card_w + gap), card_y, card_w, card_h, IDC_DASH_RATE_LABEL);
    app->dash_units_label = create_kpi_card(page, "Units / FPY: —",
        x0 + 3 * (card_w + gap), card_y, card_w, card_h, IDC_DASH_UNITS_LABEL);

    if (g_font_metric) {
        SendMessageA(app->dash_open_label,  WM_SETFONT, (WPARAM)g_font_metric, TRUE);
        SendMessageA(app->dash_crit_label,  WM_SETFONT, (WPARAM)g_font_metric, TRUE);
        SendMessageA(app->dash_rate_label,  WM_SETFONT, (WPARAM)g_font_metric, TRUE);
        SendMessageA(app->dash_units_label, WM_SETFONT, (WPARAM)g_font_metric, TRUE);
    }

    app->dash_summary = create_label(page, "Top component: —    MTTR: —    FPY: —",
                                     12, 76, 900, 36, IDC_DASH_SUMMARY);

    create_button(page, "Refresh", 12, 116, 80, 26, IDC_DASH_REFRESH);
    create_button(page, "Extended Dashboard", 100, 116, 150, 26, IDC_DASH_EXTENDED);
    create_button(page, "Export", 260, 116, 80, 26, IDC_DASH_EXPORT);
    create_button(page, "Rate by Run", 350, 116, 110, 26, IDC_DASH_RATE_BY_RUN);
    create_button(page, "30-Day Quality Pack", 470, 116, 160, 26, IDC_DASH_QUALITY_PACK);

    /* Stats breakdown table (compact). The summary line above stays visible. */
    app->dash_stats_table = create_listview(page, 12, 150, 900, 130, IDC_DASH_STATS_TABLE);
    listview_add_column(app->dash_stats_table, 0, "Metric", 300);
    listview_add_column(app->dash_stats_table, 1, "Value", 200);

    /* 2x2 Chart grid below stats table */
    int cw = 450, ch = 210, cx1 = 10, cx2 = 470, cy1 = 260, cy2 = 480;
    app->dash_chart_pareto   = chart_create(page, cx1, cy1, cw, ch, IDC_DASH_CHART_PARETO);
    app->dash_chart_sev_pie  = chart_create(page, cx2, cy1, cw, ch, IDC_DASH_CHART_SEV_PIE);
    app->dash_chart_stat_pie = chart_create(page, cx1, cy2, cw, ch, IDC_DASH_CHART_STAT_PIE);
    app->dash_chart_timeline = chart_create(page, cx2, cy2, cw, ch, IDC_DASH_CHART_TIMELINE);
    /* Buttons moved down to clear the summary line. Summary itself is full width. */
    gui_capture_children(page, 110, 150, s_dash_placed, &s_dash_placed_n, &s_dash_placed_scale);
    gui_install_wheel_forward(page);
    s_dash_scroll = 0;
}

void gui_create_settings_tab(AppState *app)
{
    HWND host = app->tab_pages[TAB_SETTINGS];
    RECT hrc;
    GetClientRect(host, &hrc);
    app->settings_canvas = CreateWindowExA(0, "STATIC", NULL,
        WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
        0, 0, hrc.right > 0 ? hrc.right : dpi_scale(900), dpi_scale(980),
        host, NULL, app->hInstance, NULL);
    if (app->settings_canvas)
        SetWindowSubclass(app->settings_canvas, TabPageSubclassProc,
                          (UINT_PTR)TAB_SETTINGS, (DWORD_PTR)app->hwnd_main);
    HWND page = app->settings_canvas ? app->settings_canvas : host;
    int y = 10;

    create_label(page, "Display scale (TV / projector):", 10, y, 200, 20, 0);
    app->set_ui_scale = create_combo(page, 220, y - 2, 110, 200, IDC_SET_UI_SCALE);
    {
        static const char *scales[] = {
            "75%", "100%", "125%", "150%", "175%", "200%", "250%"
        };
        static const int percents[] = { 75, 100, 125, 150, 175, 200, 250 };
        int sel = 1;
        for (int i = 0; i < 7; i++) {
            int idx = (int)SendMessageA(app->set_ui_scale, CB_ADDSTRING, 0, (LPARAM)scales[i]);
            SendMessageA(app->set_ui_scale, CB_SETITEMDATA, (WPARAM)idx, (LPARAM)percents[i]);
            if (percents[i] == app->ui_scale_pct) sel = i;
        }
        SendMessageA(app->set_ui_scale, CB_SETCURSEL, (WPARAM)sel, 0);
    }
    app->set_ui_scale_apply = create_button(page, "Apply", 340, y - 2, 80, 24, IDC_SET_UI_SCALE_APPLY);
    create_label(page, "Theme:", 430, y, 50, 20, 0);
    app->set_theme = create_combo(page, 485, y - 2, 150, 200, IDC_SET_THEME);
    SendMessageA(app->set_theme, CB_ADDSTRING, 0, (LPARAM)"Light");
    SendMessageA(app->set_theme, CB_ADDSTRING, 0, (LPARAM)"Dark");
    SendMessageA(app->set_theme, CB_ADDSTRING, 0, (LPARAM)"High Contrast");
    {
        int sel = 0;
        if (_stricmp(app->theme, "Dark") == 0) sel = 1;
        else if (_stricmp(app->theme, "High Contrast") == 0) sel = 2;
        SendMessageA(app->set_theme, CB_SETCURSEL, (WPARAM)sel, 0);
    }
    create_label(page, "Saved. Applies now.", 645, y, 170, 20, 0);
    y += 32;

    /* Product management section header (Manager+ for add/edit/delete) */
    HWND lbl_prod = create_label(page, "Product Management  (Manager+)", 10, y, 280, 20, 0);
    if (g_font_bold) SendMessageA(lbl_prod, WM_SETFONT, (WPARAM)g_font_bold, TRUE);
    y += 24;

    /* Products listview with Rename / Delete column on the right */
    app->set_products_table = create_listview(page, 10, y, 350, 100, IDC_SET_PRODUCTS_TABLE);
    listview_add_column(app->set_products_table, 0, "Product Name", 320);
    app->set_rename_product_btn = create_button(page, "Rename",  370, y,      80, 24, IDC_SET_RENAME_PRODUCT);
    app->set_delete_product_btn = create_button(page, "Delete",  370, y + 30, 80, 24, IDC_SET_DELETE_PRODUCT);
    y += 108;

    create_label(page, "Name:", 10, y, 40, 20, 0);
    app->set_product_name = create_edit(page, "", 55, y, 200, 22, IDC_SET_PRODUCT_NAME, 0);
    SendMessageA(app->set_product_name, EM_SETLIMITTEXT, MAX_NAME_LEN - 1, 0);
    app->set_add_product_btn = create_button(page, "Add Product", 265, y - 1, 100, 24, IDC_SET_ADD_PRODUCT);
    y += 35;

    /* Stage management section header */
    HWND lbl_stage = create_label(page, "Stage Management", 10, y, 200, 20, 0);
    if (g_font_bold) SendMessageA(lbl_stage, WM_SETFONT, (WPARAM)g_font_bold, TRUE);
    y += 22;

    create_label(page, "Product:", 10, y, 55, 20, 0);
    app->set_stage_product = create_combo(page, 70, y, 170, 200, IDC_SET_STAGE_PRODUCT);
    gui_populate_products(app, app->set_stage_product, false, false);

    create_label(page, "Stage:", 250, y, 40, 20, 0);
    app->set_stage_name = create_edit(page, "", 295, y, 150, 22, IDC_SET_STAGE_NAME, 0);
    SendMessageA(app->set_stage_name, EM_SETLIMITTEXT, MAX_NAME_LEN - 1, 0);

    create_label(page, "Type:", 455, y, 35, 20, 0);
    app->set_stage_type = create_combo(page, 495, y, 110, 200, IDC_SET_STAGE_TYPE);
    combo_populate(app->set_stage_type, STAGE_TYPE_NAMES, STAGE_TYPE_COUNT);

    create_label(page, "Order:", 615, y, 40, 20, 0);
    app->set_stage_order = create_edit(page, "", 660, y, 50, 22, IDC_SET_STAGE_ORDER, ES_NUMBER);
    SendMessageA(app->set_stage_order, EM_SETLIMITTEXT, 4, 0);
    create_button(page, "Add Stage", 720, y - 1, 90, 24, IDC_SET_ADD_STAGE);
    y += 28;

    /* Stage table and action buttons */
    app->set_stages_table = create_listview(page, 10, y, 500, 180, IDC_SET_STAGES_TABLE);
    listview_add_column(app->set_stages_table, 0, "Stage Name", 200);
    listview_add_column(app->set_stages_table, 1, "Type", 100);
    listview_add_column(app->set_stages_table, 2, "Order", 80);

    app->set_move_up = create_button(page, "Move Up", 520, y, 90, 24, IDC_SET_MOVE_UP);
    app->set_move_down = create_button(page, "Move Down", 520, y + 30, 90, 24, IDC_SET_MOVE_DOWN);
    app->set_rename = create_button(page, "Rename", 520, y + 60, 90, 24, IDC_SET_RENAME_STAGE);
    app->set_delete = create_button(page, "Delete", 520, y + 90, 90, 24, IDC_SET_DELETE_STAGE);
    y += 195;

    /* Category management section header (Manager+ for add/edit/delete) */
    HWND lbl_cat = create_label(page, "Category Management  (Manager+)", 10, y, 280, 20, 0);
    if (g_font_bold) SendMessageA(lbl_cat, WM_SETFONT, (WPARAM)g_font_bold, TRUE);
    y += 24;

    /* Categories listview with Rename / Delete column on the right */
    app->set_categories_table = create_listview(page, 10, y, 350, 100, IDC_SET_CATEGORIES_TABLE);
    listview_add_column(app->set_categories_table, 0, "Category Name", 320);
    app->set_rename_category_btn = create_button(page, "Rename", 370, y,      80, 24, IDC_SET_RENAME_CATEGORY);
    app->set_delete_category_btn = create_button(page, "Delete", 370, y + 30, 80, 24, IDC_SET_DELETE_CATEGORY);
    y += 108;

    create_label(page, "Name:", 10, y, 40, 20, 0);
    app->set_category_name = create_edit(page, "", 55, y, 200, 22, IDC_SET_CATEGORY_NAME, 0);
    SendMessageA(app->set_category_name, EM_SETLIMITTEXT, MAX_NAME_LEN - 1, 0);
    app->set_add_category_btn = create_button(page, "Add Category", 265, y - 1, 100, 24, IDC_SET_ADD_CATEGORY);
    y += 35;

    /* Administration section header */
    HWND lbl_admin = create_label(page, "Administration", 10, y, 200, 20, 0);
    if (g_font_bold) SendMessageA(lbl_admin, WM_SETFONT, (WPARAM)g_font_bold, TRUE);
    y += 26;

    app->set_manage_status = create_button(page, "Manage Statuses", 10, y, 140, 26, IDC_SET_MANAGE_STATUS);
    app->set_manage_users = create_button(page, "Manage Users", 160, y, 120, 26, IDC_SET_MANAGE_USERS);
    app->set_manage_runs = create_button(page, "Manage Production Runs", 290, y, 180, 26, IDC_SET_MANAGE_RUNS);
    app->set_import_csv = create_button(page, "Bulk Import CSV", 480, y, 130, 26, IDC_SET_IMPORT_CSV);
    app->set_export_template = create_button(page, "Download Template", 620, y, 150, 26, IDC_SET_EXPORT_TEMPLATE);
    gui_capture_children(page, 0, 10000, s_set_placed, &s_set_placed_n, &s_set_placed_scale);
    gui_install_wheel_forward(page);
    s_settings_scroll = 0;
    gui_update_settings_scroll(app);
}

void gui_create_database_tab(AppState *app)
{
    HWND page = app->tab_pages[TAB_DATABASE];

    /* Section: Backup & Restore */
    HWND lbl_db = create_label(page, "Backup & Restore", 20, 15, 200, 22, 0);
    if (g_font_bold) SendMessageA(lbl_db, WM_SETFONT, (WPARAM)g_font_bold, TRUE);

    create_label(page, "Create a backup of the current database or restore from a previous backup.", 20, 40, 500, 20, 0);

    app->db_backup = create_button(page, "Backup Database", 20, 70, 160, 30, IDC_DB_BACKUP);
    app->db_restore = create_button(page, "Restore Database", 195, 70, 160, 30, IDC_DB_RESTORE);

    /* Section: Legacy Import */
    HWND lbl_legacy = create_label(page, "Import from Legacy Database", 20, 130, 250, 22, 0);
    if (g_font_bold) SendMessageA(lbl_legacy, WM_SETFONT, (WPARAM)g_font_bold, TRUE);

    create_label(page, "Import data from an older version of the SWQ database.", 20, 155, 500, 20, 0);

    app->db_import_products = create_button(page, "Import Products", 20, 185, 150, 30, IDC_DB_IMPORT_PRODUCTS);
    app->db_import_stages = create_button(page, "Import Stages", 180, 185, 150, 30, IDC_DB_IMPORT_STAGES);
    app->db_import_defects = create_button(page, "Import Defects", 340, 185, 150, 30, IDC_DB_IMPORT_DEFECTS);
    gui_capture_children(page, 0, 10000, s_db_placed, &s_db_placed_n, &s_db_placed_scale);
}

void gui_create_quality_tab(AppState *app)
{
    app->qr_canvas = gui_make_canvas(app, TAB_QUALITY, 860);
    HWND page = app->qr_canvas ? app->qr_canvas : app->tab_pages[TAB_QUALITY];

    /* Filter row 1: Data Field, Filter, Secondary */
    create_label(page, "Data Field:", 10, 10, 65, 20, 0);
    app->qr_data_field = create_combo(page, 80, 8, 120, 200, IDC_QR_DATA_FIELD);
    {
        const char *fields[] = { "Product", "Stage Found", "Suspected Source", "Category", "Severity", "Status", "Component", "Part Number", "Run" };
        combo_populate(app->qr_data_field, fields, 9);
        SendMessageA(app->qr_data_field, CB_SETCURSEL, 0, 0);
    }

    create_label(page, "Product:", 210, 10, 50, 20, 0);
    app->qr_filter_value = create_combo(page, 265, 8, 110, 200, IDC_QR_FILTER_VALUE);

    create_label(page, "Secondary:", 385, 10, 65, 20, 0);
    app->qr_secondary_field = create_combo(page, 455, 8, 120, 200, IDC_QR_SECONDARY_FIELD);
    {
        const char *fields[] = { "None", "Product", "Stage Found", "Suspected Source", "Category", "Severity", "Status", "Component", "Part Number", "Run" };
        combo_populate(app->qr_secondary_field, fields, 10);
        SendMessageA(app->qr_secondary_field, CB_SETCURSEL, 0, 0);
    }

    create_label(page, "Chart Type:", 585, 10, 70, 20, 0);
    app->qr_chart_type = create_combo(page, 660, 8, 100, 200, IDC_QR_CHART_TYPE);
    {
        const char *types[] = { "Bar", "Pie", "Line", "Pareto" };
        combo_populate(app->qr_chart_type, types, 4);
        SendMessageA(app->qr_chart_type, CB_SETCURSEL, 0, 0);
    }

    /* Filter row 2: Severity, Status, Category, Granularity */
    create_label(page, "Severity:", 10, 40, 55, 20, 0);
    app->qr_severity_filter = create_combo(page, 70, 38, 100, 200, IDC_QR_SEVERITY_FILTER);
    {
        const char *sev[] = { "All", "Minor", "Major", "Critical" };
        combo_populate(app->qr_severity_filter, sev, 4);
        SendMessageA(app->qr_severity_filter, CB_SETCURSEL, 0, 0);
    }

    create_label(page, "Status:", 180, 40, 45, 20, 0);
    app->qr_status_filter = create_combo(page, 230, 38, 100, 200, IDC_QR_STATUS_FILTER);
    gui_populate_statuses(app, app->qr_status_filter, true);

    create_label(page, "Category:", 340, 40, 60, 20, 0);
    app->qr_category_filter = create_combo(page, 405, 38, 120, 200, IDC_QR_CATEGORY_FILTER);
    gui_populate_categories(app, app->qr_category_filter, true, false);
    gui_add_custom_category_names(app, app->qr_category_filter);

    create_label(page, "Granularity:", 535, 40, 70, 20, 0);
    app->qr_granularity = create_combo(page, 610, 38, 100, 200, IDC_QR_GRANULARITY);
    {
        const char *gran[] = { "Daily", "Weekly", "Monthly" };
        combo_populate(app->qr_granularity, gran, 3);
        SendMessageA(app->qr_granularity, CB_SETCURSEL, 0, 0);
    }

    /* Filter row 3: Dates + checkboxes */
    create_label(page, "Range:", 770, 10, 45, 20, 0);
    app->qr_range = create_combo(page, 815, 8, 130, 200, IDC_QR_RANGE);
    {
        const char *ranges[] = { "Custom", "Last 7 days", "Last 30 days", "Last 90 days", "This month" };
        combo_populate(app->qr_range, ranges, 5);
        SendMessageA(app->qr_range, CB_SETCURSEL, 0, 0);
    }

    create_label(page, "From:", 10, 70, 35, 20, 0);
    app->qr_date_from = create_date_picker(page, 50, 68, 140, 22, IDC_QR_DATE_FROM);

    create_label(page, "To:", 200, 70, 25, 20, 0);
    app->qr_date_to = create_date_picker(page, 230, 68, 140, 22, IDC_QR_DATE_TO);

    app->qr_chk_moving_avg = create_checkbox(page, "Moving Average", 390, 70, 115, 20, IDC_QR_CHK_MA);
    app->qr_chk_forecast = create_checkbox(page, "Forecast", 510, 70, 75, 20, IDC_QR_CHK_FORECAST);
    app->qr_chk_pareto_line = create_checkbox(page, "80/20 Line", 595, 70, 85, 20, IDC_QR_CHK_PARETO_LINE);
    SendMessageA(app->qr_chk_pareto_line, BM_SETCHECK, BST_CHECKED, 0);
    app->qr_chk_closed_runs = create_checkbox(page, "Closed Runs Only", 690, 70, 125, 20, IDC_QR_CHK_CLOSED_RUNS);
    ShowWindow(app->qr_chk_closed_runs, SW_SHOW);

    /* Buttons */
    create_button(page, "Generate", 10, 100, 80, 24, IDC_QR_GENERATE);
    create_button(page, "Clear", 95, 100, 60, 24, IDC_QR_CLEAR);
    create_button(page, "Export Data", 160, 100, 100, 24, IDC_QR_EXPORT_DATA);
    create_button(page, "Export Chart", 265, 100, 100, 24, IDC_QR_EXPORT_CHART);
    create_button(page, "Print", 370, 100, 60, 24, IDC_QR_PRINT);
    create_button(page, "Preview", 435, 100, 70, 24, IDC_QR_PREVIEW);
    create_button(page, "Audit Report", 510, 100, 100, 24, IDC_QR_AUDIT);

    /* Stats sit on their own row so the sentence can wrap. */
    app->qr_stats_label = create_label(page, "", 10, 128, 900, 36, IDC_QR_STATS_LABEL);

    /* Results table (compact) */
    app->qr_table = create_listview(page, 10, 170, 920, 200, IDC_QR_TABLE);

    /* Chart area below table */
    app->qr_chart = chart_create(page, 10, 380, 920, 250, IDC_QR_CHART);
    gui_capture_children(page, 0, 125, s_qr_placed, &s_qr_placed_n, &s_qr_placed_scale);
    gui_install_wheel_forward(page);
    s_qr_scroll = 0;
}

void gui_create_help_tab(AppState *app)
{
    HWND page = app->tab_pages[TAB_HELP];
    create_button(page, "Change History", 10, 8, 140, 24, IDC_HELP_HISTORY);
    app->help_text = create_multiline_edit(page, 10, 40, 920, 530, 0, true);
    SetWindowTextA(app->help_text,
        "SWQ Rework/Defect Log v" APP_VERSION "\r\n"
        "==============================================================\r\n\r\n"
        "This application tracks manufacturing defects from first observation\r\n"
        "through resolution, with full audit history, role-based access, and\r\n"
        "built-in trend analysis.\r\n\r\n"

        "REVISION HISTORY\r\n"
        "--------------------------------------------------------------\r\n"
        "  Full version notes: Change History button on this tab.\r\n"
        "  v2.7.0: Product Other still asks for stage and suspected\r\n"
        "  source. Edit uses the same Other boxes. One component per\r\n"
        "  defect (R101, Fil102) can be logged, searched, and charted.\r\n"
        "  The Log tab scrolls when the window is short or the DPI is high.\r\n"
        "  Analyze, Dashboard, and Quality scroll the same way.\r\n"
        "  Manage Floor columns keeps ID, Product, Serial, Status,\r\n"
        "  Days Open, Component, and Part Number.\r\n"
        "  Comments hold the failure story. Edit can correct the component\r\n"
        "  and the part number. Filter rows shrink on a narrow screen.\r\n"
        "  v2.6.0 adds Created-date edit, date presets, Days Open,\r\n"
        "  repeat-serial report, import duplicate skip, bulk reason,\r\n"
        "  and a required serial (or No serial).\r\n"
        "  v2.5.0 (2026-09-21)\r\n"
        "    - Analyze and Quality Report dates start blank. History is\r\n"
        "      no longer hidden as today-only until Clear is clicked.\r\n"
        "    - Quality line charts honor the Severity and Category\r\n"
        "      filters, the same as bar, pie, and Pareto.\r\n"
        "    - Logging a serial that already has an open defect asks\r\n"
        "      before saving another one.\r\n"
        "    - Search treats % and _ as letters, not wildcards.\r\n"
        "    - Undo of a reopen keeps the original close time (MTTR).\r\n"
        "    - Suspected-source charts count real unassigned defects.\r\n"
        "      They no longer draw a fake count of 1 when nothing matches.\r\n"
        "    - A failed database upgrade stops instead of skipping ahead.\r\n"
        "    - The 30-day quality pack ends at the export time.\r\n"
        "  v2.4.0\r\n"
        "    - 8D / CAPA log, session undo, email, print preview,\r\n"
        "      display scale, theme, closed-run quality filter.\r\n\r\n"

        "TABS\r\n"
        "--------------------------------------------------------------\r\n"
        "  Log Defect      - Submit a new defect (product, stage, category,\r\n"
        "                    component, part number, severity, serial,\r\n"
        "                    board QR codes, run, comment). The comment is\r\n"
        "                    the failure story. Product Other opens a name box\r\n"
        "                    and still offers Other for stage and source.\r\n"
        "  Manage Defects  - View / edit / bulk-update existing defects.\r\n"
        "                    View opens and deletes attachments.\r\n"
        "                    Search box: scan a linked QR (Enter) to jump to\r\n"
        "                    that serial; otherwise matches serial, run,\r\n"
        "                    product, component, part number, status, category, and comment.\r\n"
        "                    Export saves this filtered table as CSV.\r\n"
        "                    'Link QR' attaches more board codes to a serial.\r\n"
        "                    Right-click any row for View / Edit / Copy.\r\n"
        "                    'Search Comments' button opens the trend\r\n"
        "                    analysis dialog (see below).\r\n"
        "  Analyze Data    - Filter by product/status/serial/date range.\r\n"
        "                    Export CSV saves that table and the four chart\r\n"
        "                    images beside it. Dates start blank (all history).\r\n"
        "  Dashboard       - Live KPI cards: open count, resolution rate,\r\n"
        "                    critical count, plus extended metrics (MTTR,\r\n"
        "                    FPY, DPMO).  Auto-refreshes every 30 seconds.\r\n"
        "                    Export saves the metrics and the four chart images.\r\n"
        "  Settings        - Product / Stage / Category management,\r\n"
        "                    User and Status management, Production Runs,\r\n"
        "                    Bulk CSV import (Import date dialog +\r\n"
        "                    optional date column; see BULK IMPORT).\r\n"
        "  Database        - Backup, restore, and import from a legacy DB.\r\n"
        "  Quality Report  - Advanced multi-field aggregation (QCM Admin).\r\n"
        "                    A line chart counts defects over time. Data Field\r\n"
        "                    is for bar, pie, and Pareto. Export Data and Export\r\n"
        "                    Chart each save the table and the chart image.\r\n"
        "  Help            - This screen.\r\n\r\n"

        "COMMENT SEARCH (Trend Analysis)\r\n"
        "--------------------------------------------------------------\r\n"
        "  Reachable from the Manage Defects tab via 'Search Comments'.\r\n"
        "  Type a keyword and press Search (or Enter) to find every\r\n"
        "  defect whose comment thread mentions that keyword. Use the\r\n"
        "  From/To date pickers to narrow by when the comment was\r\n"
        "  written (leave blank for no date filter). Results show the\r\n"
        "  defect ID, date, product, serial, severity, status, author,\r\n"
        "  and a single-line comment excerpt. Double-click View Defect\r\n"
        "  to see the full defect + every comment in its thread.\r\n\r\n"
        "  TOP WORDS button: tokenizes the matched comments and ranks\r\n"
        "  the top 50 recurring words. This is the fastest way to spot\r\n"
        "  trending failure modes ('connector', 'reflow', 'pin', ...)\r\n"
        "  across many defects without reading every comment.\r\n\r\n"
        "  EXPORT CSV: dump the current result set to a .csv file.\r\n\r\n"

        "BULK IMPORT (CSV)\r\n"
        "--------------------------------------------------------------\r\n"
        "  Settings tab -> 'Bulk Import CSV' (Technician+).\r\n"
        "  Settings tab -> 'Download Template' for headers, examples,\r\n"
        "  and a # reference block (lines starting with # are ignored).\r\n"
        "\r\n"
        "  Flow:\r\n"
        "    1) Choose the default Created date (dialog) — or current\r\n"
        "       date/time. Cancel stops with no file pick.\r\n"
        "    2) Pick the CSV file.\r\n"
        "    3) Good rows are saved; bad rows are skipped (partial\r\n"
        "       commit). A summary lists up to 15 errors as L#line: reason.\r\n"
        "\r\n"
        "  Columns (in order):\r\n"
        "      product, stage, category, severity, serial, run,\r\n"
        "      status, initials, comment, date, component, part_number\r\n"
        "  date, component, and part_number are optional. Older files still work.\r\n"
        "  component is a designator such as R101. part_number is the catalog number.\r\n"
        "  The first spelling of each is kept (r101 counts as R101).\r\n"
        "\r\n"
        "  Created date (for Analyze day filters / aging):\r\n"
        "    - Non-empty CSV date cell, if valid -> that row's Created\r\n"
        "    - Else -> default from the Import date dialog\r\n"
        "    - Invalid non-empty date -> that row errors (not imported)\r\n"
        "    - Last Updated is always the time of import (not the\r\n"
        "      historical Created date)\r\n"
        "\r\n"
        "  STAGE column meaning:\r\n"
        "    - CSV \"stage\" maps to Stage Found (where it was seen).\r\n"
        "    - Suspected Source is left blank on CSV import; edit later.\r\n"
        "\r\n"
        "  Severity: Minor | Major | Critical (blank -> Minor; case-insensitive).\r\n"
        "  Status blank -> Open. Initials blank -> your login.\r\n"
        "  Unknown initials still import (row uses your login; comment\r\n"
        "  [Orig initials: XX]).\r\n"
        "  Unknown products/categories store as free text on the defect.\r\n"
        "\r\n"
        "  Re-import: rows that match an existing serial, Created day,\r\n"
        "  and comment are skipped. The import asks before saving when\r\n"
        "  some rows are new and some are already in the log.\r\n"
        "  Blank serials are not treated as duplicates.\r\n"
        "  Do not re-import a whole file to fix blank Stage Found — that\r\n"
        "  duplicates history. Use Edit, or let the app remap blank Stage\r\n"
        "  Found from Suspected Source on database upgrade.\r\n\r\n"

        "AGING & HISTORICAL IMPORTS\r\n"
        "--------------------------------------------------------------\r\n"
        "  Analyze and Quality Report date filters use Created\r\n"
        "  (created_at). Bulk import can backfill Created to a past\r\n"
        "  date so trends match the real event day.\r\n"
        "\r\n"
        "  Caveat: aging and day charts will treat that past Created\r\n"
        "  as real history. If the default date or CSV date is wrong,\r\n"
        "  charts and open-aging views will be wrong until you edit\r\n"
        "  or re-enter data. Prefer the template date column for mixed\r\n"
        "  days; use the dialog default only when the whole file shares\r\n"
        "  one Created day.\r\n"
        "\r\n"
        "  Closing a production run (Settings -> Production Runs) does\r\n"
        "  not by itself change defect Created dates.\r\n\r\n"

        "RUN NUMBERS vs SERIAL NUMBERS\r\n"
        "--------------------------------------------------------------\r\n"
        "  Serial number identifies a specific unit (e.g. SN-001).\r\n"
        "  A serial is required. Check No serial only when the unit\r\n"
        "  truly has none. If that serial already has an open defect,\r\n"
        "  Log Defect asks before saving another. Resolved and\r\n"
        "  Scrapped do not count as open.\r\n"
        "  Manage -> Repeats lists open duplicates and the same\r\n"
        "  category coming back within 30 days.\r\n"
        "  Days Open counts from Created. It freezes when the defect\r\n"
        "  is Resolved or Scrapped. Seven and thirty days are highlighted.\r\n"
        "  Run number identifies the production run that built it,\r\n"
        "  following the alphabetical scheme A..Z, then A2..Z2, then\r\n"
        "  A3..Z3, and so on. Both fields are searchable from the\r\n"
        "  Manage tab Search box and the Comment Search dialog.\r\n\r\n"

        "PRODUCT & CATEGORY MANAGEMENT (Manager+)\r\n"
        "--------------------------------------------------------------\r\n"
        "  Settings tab has separate Product and Category sections,\r\n"
        "  each with a list, Add field, and Rename / Delete buttons.\r\n"
        "  A product or category cannot be deleted while any defect,\r\n"
        "  stage, or production record references it. Rename is safe:\r\n"
        "  historical defects automatically follow the new name.\r\n\r\n"

        "ROLES\r\n"
        "--------------------------------------------------------------\r\n"
        "  Admin       - Full access including stage CRUD, user mgmt,\r\n"
        "                set/clear passwords.\r\n"
        "  Manager     - Add/edit/delete products & categories, manage\r\n"
        "                statuses, manage production runs, DB backup,\r\n"
        "                restore, legacy import. No stage CRUD.\r\n"
        "  Technician  - Log defects, edit defects, bulk import CSV,\r\n"
        "                view/analyze/export.\r\n"
        "  Assembler   - Log defects, view defects, run analytics.\r\n"
        "  QCM Admin   - Login 'QCM' + Admin role: unlocks the\r\n"
        "                Quality Report tab.\r\n\r\n"
        "  First-time logins are created as Assembler. Contact an\r\n"
        "  Admin to change your role or set a password.\r\n\r\n"

        "KEYBOARD SHORTCUTS\r\n"
        "--------------------------------------------------------------\r\n"
        "  Ctrl+N        New defect (jumps to Log tab)\r\n"
        "  Ctrl+Z        Undo last edit or status change (this session)\r\n"
        "  Ctrl+Y        Redo\r\n"
        "  Ctrl+F        Focus the Manage tab Search box\r\n"
        "  Ctrl+B        Backup database\r\n"
        "  F5            Refresh current tab (switching to Analyze\r\n"
        "                also refreshes analysis)\r\n"
        "  Ctrl+Tab      Next tab\r\n"
        "  Ctrl+Shift+Tab Previous tab\r\n"
        "  Enter (in keyword field) Run a Comment Search\r\n"
        "  Enter (Manage Search)    Resolve QR / search (USB scanner)\r\n"
        "  Enter (Log Board codes)  Attach a scanned QR to this serial\r\n\r\n"

        "DISPLAY SCALE & THEME\r\n"
        "--------------------------------------------------------------\r\n"
        "  Settings -> Display scale. Pick 125% to 250% and click Apply\r\n"
        "  to enlarge the window, text, charts, and table columns\r\n"
        "  (TV / projector). 100% follows Windows DPI only. Saved.\r\n"
        "  Theme: Light, Dark, or High Contrast covers the whole window\r\n"
        "  and is saved. Dragging to another monitor re-lays out the\r\n"
        "  tabs and tab titles. Settings scrolls if it is taller than\r\n"
        "  the window.\r\n\r\n"

        "BOARD QR / SERIAL ALIASES\r\n"
        "--------------------------------------------------------------\r\n"
        "  Vendor QR stickers are not your plant serial. On Log Defect,\r\n"
        "  enter the SWQ serial, then scan each board QR into Board\r\n"
        "  codes (Enter adds it). Submit stores the links.\r\n"
        "  Later, Manage -> Link QR adds more codes to that serial.\r\n"
        "  Scanning any linked code in Search pulls up that unit.\r\n"
        "  One QR can belong to only one serial. Leading zeros matter:\r\n"
        "  000000123 is not the same as 123 unless you link both.\r\n"
        "  Technician+ can Remove a wrong link. USB/Bluetooth scanners\r\n"
        "  type into the focused field and send Enter (no camera).\r\n\r\n"

        "INTERNATIONAL CHARACTERS\r\n"
        "--------------------------------------------------------------\r\n"
        "  Comments, custom product names, custom category names, and\r\n"
        "  attachment paths all accept Unicode (UTF-8) on Windows 10\r\n"
        "  May 2019 (1903) or later. Type accented characters, smart\r\n"
        "  quotes, em-dashes, CJK, etc. directly into any text field.\r\n"
        "  Older Windows versions silently fall back to the legacy ANSI\r\n"
        "  code page (8-bit, region-dependent).\r\n"
        "  Initials, serial numbers, and run numbers stay ASCII-only on\r\n"
        "  purpose — they're identifiers and benefit from no ambiguity.\r\n\r\n"

        "DATA SAFETY\r\n"
        "--------------------------------------------------------------\r\n"
        "  - Every mutating action is recorded in AuditLog.\r\n"
        "  - WAL journaling means crashes don't corrupt the DB.\r\n"
        "  - Database/Backup writes a timestamped .db copy to the\r\n"
        "    backups/ folder; Restore writes a .pre-restore safety\r\n"
        "    copy before overwriting and auto-rolls-back on failure.\r\n"
        "  - Attachments are copied (not moved) into attachments/\r\n"
        "  - After log, View Defect -> Add to attach more files.\r\n"
        "    Delete attachment requires Technician+.\r\n"
        "  - Attachment limits: 10 MB max; allowed types png/jpg/bmp/gif,\r\n"
        "    pdf, txt, csv, doc(x), xls(x), msg, log.\r\n"
        "  - Production Runs: Add/Update upserts by product+run. Edit Units\r\n"
        "    corrects a selected row without inserting a duplicate.\r\n"
        "  - Dashboard: Rate by Run and 30-Day Quality Pack for QA.\r\n"
        "  - Status bar shows As of HH:MM:SS after data refresh.\r\n"
        "  - Auto-refresh is every 30 seconds on Manage/Analyze/Dashboard.\r\n\r\n"

        "CAPA / 8D\r\n"
        "--------------------------------------------------------------\r\n"
        "  Manage -> select a defect -> '8D / CAPA'. Technician+ can\r\n"
        "  create and edit the eight disciplines (D1 team through D8).\r\n"
        "  Records stay linked to that defect. This is a floor 8D log,\r\n"
        "  not a full corporate CAPA package.\r\n\r\n"

        "EMAIL\r\n"
        "--------------------------------------------------------------\r\n"
        "  View Defect -> Email opens Outlook (MAPI) with the defect\r\n"
        "  summary. If Outlook is not installed, a mailto: draft opens.\r\n"
        "  Quality Report Print uses the Windows printer dialog — pick\r\n"
        "  'Microsoft Print to PDF' when you have no paper printer.\r\n"
        "  Preview shows the report on screen without printing.\r\n\r\n"

        "UNDO\r\n"
        "--------------------------------------------------------------\r\n"
        "  Ctrl+Z undoes the last defect edit or status change in this\r\n"
        "  login session. Ctrl+Y redoes. Logging a new defect is not\r\n"
        "  undoable (delete is not offered on the floor).\r\n\r\n"

        "  - Attachment files use unique '<id>_<timestamp>_<original>' names\r\n"
        "    so deleting the source file is safe.\r\n\r\n"

        "TROUBLESHOOTING\r\n"
        "--------------------------------------------------------------\r\n"
        "  - 'Cannot delete product/category in use' -> reassign or\r\n"
        "    delete the referencing defects/stages first.\r\n"
        "  - Bulk import lists L#line errors -> open the CSV and fix\r\n"
        "    those lines (need >=4 fields; valid optional date). Re-import\r\n"
        "    only the fixed rows. Good rows from a partial import stay\r\n"
        "    in the database.\r\n"
        "  - Charts look \"too new\" after bulk import -> check Created\r\n"
        "    date dialog / date column; Analyze filters on Created, not\r\n"
        "    Last Updated.\r\n"
        "  - Stage Found empty after an old CSV import -> Edit the defect\r\n"
        "    or restart after this version's database upgrade (blank Stage\r\n"
        "    Found is copied from Suspected Source once). Do not re-import.\r\n"
        "  - Legacy import shows 0 defects -> verify the old defect.db\r\n"
        "    path in the file picker. Stages may import as 'assembly'\r\n"
        "    if their legacy type was unrecognized; rename in Settings\r\n"
        "    if needed.\r\n"
        "  - Window looks tiny on a high-DPI monitor after dragging\r\n"
        "    from a 100% display -> the app now re-lays out tab children.\r\n"
        "    If a control still looks off, Apply the display scale again.\r\n"
    );
}

/* ──── Tab Visibility ─────────────────────────────────────────────────────── */

void gui_show_tab_page(AppState *app, int tab_index)
{
    /* Hide non-selected pages first so a forced redraw on another tab cannot
       leave sibling content stacked above the active page. */
    for (int i = 0; i < TAB_COUNT; i++) {
        if (!app->tab_pages[i] || i == tab_index)
            continue;
        ShowWindow(app->tab_pages[i], SW_HIDE);
    }
    if (tab_index >= 0 && tab_index < TAB_COUNT && app->tab_pages[tab_index]) {
        ShowWindow(app->tab_pages[tab_index], SW_SHOW);
        /* Ensure the active page is topmost among sibling tab panels */
        SetWindowPos(app->tab_pages[tab_index], HWND_TOP, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        /* A page created hidden often skips WM_PAINT until the mouse moves. */
        RedrawWindow(app->tab_pages[tab_index], NULL, NULL,
                     RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
    }
}

static void scale_listview_columns(HWND lv, float ratio)
{
    HWND hdr = ListView_GetHeader(lv);
    if (!hdr) return;
    int n = Header_GetItemCount(hdr);
    for (int i = 0; i < n; i++) {
        int w = ListView_GetColumnWidth(lv, i);
        if (w > 0)
            ListView_SetColumnWidth(lv, i, (int)(w * ratio + 0.5f));
    }
}

static void scale_direct_children(HWND parent, float ratio)
{
    if (!parent || ratio == 1.0f) return;
    HWND child = GetWindow(parent, GW_CHILD);
    while (child) {
        HWND next = GetWindow(child, GW_HWNDNEXT);
        if (g_app && (child == g_app->settings_canvas || child == g_app->log_canvas ||
                      child == g_app->anl_canvas || child == g_app->dash_canvas ||
                      child == g_app->qr_canvas)) {
            scale_direct_children(child, ratio);
            child = next;
            continue;
        }
        RECT r;
        GetWindowRect(child, &r);
        MapWindowPoints(NULL, parent, (POINT *)&r, 2);
        int x = (int)(r.left * ratio + 0.5f);
        int y = (int)(r.top * ratio + 0.5f);
        int w = (int)((r.right - r.left) * ratio + 0.5f);
        int h = (int)((r.bottom - r.top) * ratio + 0.5f);
        if (w < 8) w = 8;
        if (h < 8) h = 8;
        MoveWindow(child, x, y, w, h, TRUE);

        char cls[32];
        GetClassNameA(child, cls, (int)sizeof(cls));
        if (_stricmp(cls, WC_LISTVIEWA) == 0 &&
            !(g_app && child == g_app->mng_table))
            scale_listview_columns(child, ratio);

        child = next;
    }
}

void gui_apply_ui_scale(AppState *app)
{
    if (!app || !app->hwnd_main) return;

    float old_scale = g_dpi_scale;
    gui_set_ui_zoom((float)app->ui_scale_pct / 100.0f);
    float ratio = (old_scale > 0.01f) ? (g_dpi_scale / old_scale) : 1.0f;

    gui_recreate_theme_fonts();
    gui_apply_theme_to_tabs(app);

    RECT rc;
    GetWindowRect(app->hwnd_main, &rc);
    int nw = (int)((rc.right - rc.left) * ratio + 0.5f);
    int nh = (int)((rc.bottom - rc.top) * ratio + 0.5f);
    int minw = dpi_scale(900);
    int minh = dpi_scale(650);
    RECT work;
    int x = rc.left, y = rc.top;
    gui_clamp_to_workarea(app->hwnd_main, &minw, &minh);
    if (nw < minw) nw = minw;
    if (nh < minh) nh = minh;
    gui_clamp_to_workarea(app->hwnd_main, &nw, &nh);
    gui_work_area(app->hwnd_main, &work);
    if (x + nw > work.right) x = work.right - nw;
    if (y + nh > work.bottom) y = work.bottom - nh;
    if (x < work.left) x = work.left;
    if (y < work.top) y = work.top;
    MoveWindow(app->hwnd_main, x, y, nw, nh, TRUE);

    s_settings_scroll = 0;
    s_log_scroll = 0;
    s_anl_scroll = 0;
    s_dash_scroll = 0;
    s_qr_scroll = 0;
    gui_scale_manage_column_memory(ratio);
    for (int i = 0; i < TAB_COUNT; i++) {
        if (app->tab_pages[i])
            scale_direct_children(app->tab_pages[i], ratio);
    }

    /* Re-run layout so tables/charts pick up the new dpi_scale. */
    {
        RECT cr;
        GetClientRect(app->hwnd_main, &cr);
        SendMessageA(app->hwnd_main, WM_SIZE, SIZE_RESTORED,
                     MAKELPARAM(cr.right - cr.left, cr.bottom - cr.top));
    }

    if (app->hwnd_tab)
        InvalidateRect(app->hwnd_tab, NULL, TRUE);
    for (int i = 0; i < TAB_COUNT; i++) {
        if (app->tab_pages[i])
            InvalidateRect(app->tab_pages[i], NULL, TRUE);
    }

    {
        RECT wr;
        if (GetWindowRect(app->hwnd_main, &wr)) {
            snprintf(app->window_geometry, sizeof(app->window_geometry),
                     "%dx%d+%d+%d",
                     (int)(wr.right - wr.left), (int)(wr.bottom - wr.top),
                     (int)wr.left, (int)wr.top);
        }
    }
    char cfg[MAX_PATH_LEN];
    build_path(cfg, MAX_PATH_LEN, app->base_path, CONFIG_FILENAME);
    config_save(cfg, app->window_geometry, app->theme, app->ui_scale_pct);
    gui_update_statusbar(app);
}

void gui_apply_theme_to_tabs(AppState *app)
{
    if (!g_font_ui) return;
    for (int i = 0; i < TAB_COUNT; i++) {
        if (app->tab_pages[i]) {
            gui_apply_font(app->tab_pages[i], g_font_ui);
        }
    }
    if (app->settings_canvas)
        gui_apply_font(app->settings_canvas, g_font_ui);
    if (app->log_canvas)
        gui_apply_font(app->log_canvas, g_font_ui);
    if (app->anl_canvas)
        gui_apply_font(app->anl_canvas, g_font_ui);
    if (app->dash_canvas)
        gui_apply_font(app->dash_canvas, g_font_ui);
    if (app->qr_canvas)
        gui_apply_font(app->qr_canvas, g_font_ui);
    if (app->hwnd_tab)
        SendMessageA(app->hwnd_tab, WM_SETFONT, (WPARAM)g_font_ui, TRUE);
    if (app->hwnd_statusbar)
        SendMessageA(app->hwnd_statusbar, WM_SETFONT, (WPARAM)g_font_ui, TRUE);
    /* Re-apply metric font to dashboard labels */
    if (g_font_metric) {
        if (app->dash_open_label)  SendMessageA(app->dash_open_label,  WM_SETFONT, (WPARAM)g_font_metric, TRUE);
        if (app->dash_rate_label)  SendMessageA(app->dash_rate_label,  WM_SETFONT, (WPARAM)g_font_metric, TRUE);
        if (app->dash_crit_label)  SendMessageA(app->dash_crit_label,  WM_SETFONT, (WPARAM)g_font_metric, TRUE);
        if (app->dash_units_label) SendMessageA(app->dash_units_label, WM_SETFONT, (WPARAM)g_font_metric, TRUE);
    }
}

/* Placeholders are painted by us. Install them after theming and after the
   wheel forwarder, so a later SetWindowTheme does not drop the text. */
static void gui_apply_cues(AppState *app)
{
    if (!app) return;
    if (app->log_canvas) gui_install_wheel_forward(app->log_canvas);
    if (app->settings_canvas) gui_install_wheel_forward(app->settings_canvas);
    if (app->anl_canvas) gui_install_wheel_forward(app->anl_canvas);
    if (app->dash_canvas) gui_install_wheel_forward(app->dash_canvas);
    if (app->qr_canvas) gui_install_wheel_forward(app->qr_canvas);
    gui_set_cue(app->log_component, L"R101, Fil102, or leave blank");
    gui_set_cue(app->log_part_number, L"catalog number, or leave blank");
    gui_set_cue(app->log_board_code, L"scan or type board QR, Enter");
    gui_set_cue(app->log_comment, L"Why this component or unit failed");
    gui_set_cue(app->mng_serial_search, L"serial, QR, run, product, component, part...");
}

void gui_apply_color_theme(AppState *app)
{
    if (!app) return;
    gui_select_palette(app->theme);
    chart_set_theme_mode(g_theme_mode);
    if (!app->hwnd_main) return;
    gui_sync_app_mode(app->hwnd_main);
    gui_set_dark_titlebar(app->hwnd_main);
    gui_theme_children(app->hwnd_main);
    gui_apply_cues(app);
    RedrawWindow(app->hwnd_main, NULL, NULL,
                 RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN |
                 RDW_FRAME | RDW_UPDATENOW);
    DrawMenuBar(app->hwnd_main);
}

/* Map visual tab index to actual tab index (accounts for hidden Quality tab) */
static int visual_to_tab_index(AppState *app, int visual_idx)
{
    if (app->show_quality_tab) return visual_idx;
    /* Quality tab hidden: indices 0-5 map directly, 6 -> 7 (Help, skipping Quality) */
    if (visual_idx < TAB_QUALITY) return visual_idx;
    return visual_idx + 1; /* Skip TAB_QUALITY */
}

static int tab_to_visual_index(AppState *app, int tab_idx)
{
    if (app->show_quality_tab) return tab_idx;
    if (tab_idx < TAB_QUALITY) return tab_idx;
    return tab_idx - 1; /* Shift down since Quality tab is hidden */
}

/* ──── Refresh Operations ─────────────────────────────────────────────────── */

void gui_refresh_manage_table(AppState *app)
{
    fn_refresh_manage_table(app);
}

void gui_refresh_analysis(AppState *app)
{
    fn_update_analysis(app);
}

void gui_refresh_dashboard(AppState *app)
{
    fn_update_dashboard(app);
}

void gui_refresh_stages_table(AppState *app)
{
    set_update_stages_table(app);
}

void gui_update_log_stages(AppState *app)
{
    fn_update_log_stages(app);
}

HACCEL gui_create_accelerators(void)
{
    ACCEL accels[] = {
        { FCONTROL | FVIRTKEY, 'N', IDM_NEW_DEFECT },           /* Ctrl+N: New defect (switch to Log tab) */
        { FVIRTKEY, VK_F5, IDM_REFRESH },                       /* F5: Refresh current tab */
        { FCONTROL | FVIRTKEY, 'F', IDM_ACCEL_SEARCH },         /* Ctrl+F: Focus search */
        { FCONTROL | FVIRTKEY, 'B', IDM_BACKUP },               /* Ctrl+B: Backup database */
        { FCONTROL | FVIRTKEY, VK_TAB, IDM_TAB_NEXT },          /* Ctrl+Tab: Next tab */
        { FCONTROL | FSHIFT | FVIRTKEY, VK_TAB, IDM_TAB_PREV }, /* Ctrl+Shift+Tab: Previous tab */
        { FCONTROL | FVIRTKEY, 'Z', IDM_UNDO },                 /* Ctrl+Z */
        { FCONTROL | FVIRTKEY, 'Y', IDM_REDO },                 /* Ctrl+Y */
    };
    return CreateAcceleratorTableA(accels, sizeof(accels) / sizeof(accels[0]));
}

void gui_update_button_states(AppState *app)
{
    bool is_admin = role_at_least(app->user_role, "Admin");
    bool is_manager = role_at_least(app->user_role, "Manager");
    bool is_tech = role_at_least(app->user_role, "Technician");

    /* Settings tab buttons */
    EnableWindow(app->set_move_up, is_admin);
    EnableWindow(app->set_move_down, is_admin);
    EnableWindow(app->set_rename, is_admin);
    EnableWindow(app->set_delete, is_admin);
    {
        HWND stage_host = app->settings_canvas ? app->settings_canvas : app->tab_pages[TAB_SETTINGS];
        if (stage_host) {
            HWND add_stage = GetDlgItem(stage_host, IDC_SET_ADD_STAGE);
            if (add_stage) EnableWindow(add_stage, is_admin);
        }
    }
    EnableWindow(app->set_manage_status, is_manager);
    EnableWindow(app->set_manage_users, is_admin);
    EnableWindow(app->set_import_csv, is_tech);
    EnableWindow(app->set_manage_runs, is_manager);
    if (app->set_add_product_btn)     EnableWindow(app->set_add_product_btn,     is_manager);
    if (app->set_add_category_btn)    EnableWindow(app->set_add_category_btn,    is_manager);
    if (app->set_rename_product_btn)  EnableWindow(app->set_rename_product_btn,  is_manager);
    if (app->set_delete_product_btn)  EnableWindow(app->set_delete_product_btn,  is_manager);
    if (app->set_rename_category_btn) EnableWindow(app->set_rename_category_btn, is_manager);
    if (app->set_delete_category_btn) EnableWindow(app->set_delete_category_btn, is_manager);

    /* Database tab buttons */
    EnableWindow(app->db_backup, is_manager);
    EnableWindow(app->db_restore, is_manager);
    EnableWindow(app->db_import_products, is_manager);
    EnableWindow(app->db_import_stages, is_manager);
    EnableWindow(app->db_import_defects, is_manager);

    /* Manage tab: Edit / Bulk Update are Technician+ (handlers also check). */
    if (app->tab_pages[TAB_MANAGE]) {
        HWND edit_btn = GetDlgItem(app->tab_pages[TAB_MANAGE], IDC_MNG_EDIT);
        HWND bulk_btn = GetDlgItem(app->tab_pages[TAB_MANAGE], IDC_MNG_BULK_UPDATE);
        if (edit_btn) EnableWindow(edit_btn, is_tech);
        if (bulk_btn) EnableWindow(bulk_btn, is_tech);
    }
}

static int gui_page_is_selected(AppState *app, int tab)
{
    return app && app->tab_pages[tab] &&
        (GetWindowLongA(app->tab_pages[tab], GWL_STYLE) & WS_VISIBLE);
}

static void gui_layout_analyze(AppState *app, int host_w, int host_h)
{
    BOOL repaint;
    int margin, content_w, chart_top1, chart_gap, half_w, min_chart, min_table;
    int avail, chart_h, table_h, y1, y2, y3, table_top, cx2;
    if (!app || host_w < 8) return;
    repaint = gui_page_is_selected(app, TAB_ANALYZE);
    margin = dpi_scale(10);
    content_w = host_w - margin * 2;
    if (content_w < dpi_scale(160)) content_w = dpi_scale(160);
    chart_top1 = dpi_scale(70);
    chart_gap = dpi_scale(10);
    half_w = (content_w - chart_gap) / 2;
    if (half_w < dpi_scale(40)) half_w = dpi_scale(40);
    min_chart = dpi_scale(150);
    min_table = dpi_scale(80);
    avail = host_h - chart_top1 - margin;
    if (avail >= min_chart * 3 + chart_gap * 3 + min_table) {
        int charts_budget = (avail * 62) / 100;
        chart_h = (charts_budget - chart_gap * 2) / 3;
        if (chart_h < min_chart) chart_h = min_chart;
        table_h = avail - (chart_h * 3 + chart_gap * 2) - chart_gap;
        if (table_h < min_table) table_h = min_table;
    } else {
        chart_h = min_chart;
        table_h = min_table;
    }
    y1 = chart_top1;
    y2 = y1 + chart_h + chart_gap;
    y3 = y2 + chart_h + chart_gap;
    table_top = y3 + chart_h + chart_gap;
    cx2 = margin + half_w + chart_gap;
    if (app->anl_chart_product)
        MoveWindow(app->anl_chart_product, margin, y1, half_w, chart_h, repaint);
    if (app->anl_chart_component)
        MoveWindow(app->anl_chart_component, cx2, y1, half_w, chart_h, repaint);
    if (app->anl_chart_stage)
        MoveWindow(app->anl_chart_stage, margin, y2, half_w, chart_h, repaint);
    if (app->anl_chart_source)
        MoveWindow(app->anl_chart_source, cx2, y2, half_w, chart_h, repaint);
    if (app->anl_chart_timeline)
        MoveWindow(app->anl_chart_timeline, margin, y3, content_w, chart_h, repaint);
    if (app->anl_table)
        MoveWindow(app->anl_table, margin, table_top, content_w, table_h, repaint);
}

static void gui_layout_dashboard(AppState *app, int host_w, int host_h)
{
    BOOL repaint;
    int margin, content_w, card_h, card_y, gap, card_w;
    int summary_y, summary_h, stats_top, stats_h, chart_top1, chart_gap;
    int half_w, chart_h, chart_top2, cx2;
    if (!app || host_w < 8) return;
    repaint = gui_page_is_selected(app, TAB_DASHBOARD);
    margin = dpi_scale(10);
    content_w = host_w - margin * 2;
    if (content_w < dpi_scale(160)) content_w = dpi_scale(160);
    card_h = dpi_scale(58);
    card_y = dpi_scale(12);
    gap = dpi_scale(12);
    card_w = (content_w - 3 * gap) / 4;
    if (card_w < 1) card_w = 1;
    if (app->dash_open_label)
        MoveWindow(app->dash_open_label, margin, card_y, card_w, card_h, repaint);
    if (app->dash_crit_label)
        MoveWindow(app->dash_crit_label, margin + card_w + gap, card_y, card_w, card_h, repaint);
    if (app->dash_rate_label)
        MoveWindow(app->dash_rate_label, margin + 2 * (card_w + gap), card_y, card_w, card_h, repaint);
    if (app->dash_units_label)
        MoveWindow(app->dash_units_label, margin + 3 * (card_w + gap), card_y, card_w, card_h, repaint);

    summary_y = card_y + card_h + dpi_scale(6);
    summary_h = dpi_scale(36);
    if (app->dash_summary)
        MoveWindow(app->dash_summary, margin, summary_y, content_w, summary_h, repaint);

    stats_top = dpi_scale(150);
    stats_h = dpi_scale(130);
    if (app->dash_stats_table)
        MoveWindow(app->dash_stats_table, margin, stats_top, content_w, stats_h, repaint);

    chart_top1 = stats_top + stats_h + dpi_scale(10);
    chart_gap = dpi_scale(10);
    half_w = (content_w - chart_gap) / 2;
    if (half_w < dpi_scale(40)) half_w = dpi_scale(40);
    chart_h = (host_h - chart_top1 - chart_gap - margin) / 2;
    if (chart_h < dpi_scale(150)) chart_h = dpi_scale(150);
    chart_top2 = chart_top1 + chart_h + chart_gap;
    cx2 = margin + half_w + chart_gap;
    if (app->dash_chart_pareto)
        MoveWindow(app->dash_chart_pareto, margin, chart_top1, half_w, chart_h, repaint);
    if (app->dash_chart_sev_pie)
        MoveWindow(app->dash_chart_sev_pie, cx2, chart_top1, half_w, chart_h, repaint);
    if (app->dash_chart_stat_pie)
        MoveWindow(app->dash_chart_stat_pie, margin, chart_top2, half_w, chart_h, repaint);
    if (app->dash_chart_timeline)
        MoveWindow(app->dash_chart_timeline, cx2, chart_top2, half_w, chart_h, repaint);
}

static void gui_layout_quality(AppState *app, int host_w, int host_h)
{
    BOOL repaint;
    int margin, content_w, stats_y, stats_h, table_top, table_h, chart_top, chart_h;
    if (!app || host_w < 8) return;
    repaint = gui_page_is_selected(app, TAB_QUALITY);
    margin = dpi_scale(10);
    content_w = host_w - margin * 2;
    if (content_w < dpi_scale(160)) content_w = dpi_scale(160);
    stats_y = dpi_scale(128);
    stats_h = dpi_scale(36);
    if (app->qr_stats_label)
        MoveWindow(app->qr_stats_label, margin, stats_y, content_w, stats_h, repaint);
    table_top = dpi_scale(170);
    table_h = dpi_scale(200);
    chart_top = table_top + table_h + dpi_scale(10);
    chart_h = host_h - chart_top - margin;
    if (chart_h < dpi_scale(150)) chart_h = dpi_scale(150);
    if (app->qr_table)
        MoveWindow(app->qr_table, margin, table_top, content_w, table_h, repaint);
    if (app->qr_chart)
        MoveWindow(app->qr_chart, margin, chart_top, content_w, chart_h, repaint);
}

static void gui_layout_scroll_pages(AppState *app)
{
    RECT rc;
    if (!app) return;
    if (app->tab_pages[TAB_ANALYZE]) {
        GetClientRect(app->tab_pages[TAB_ANALYZE], &rc);
        gui_layout_analyze(app, rc.right, rc.bottom);
    }
    if (app->tab_pages[TAB_DASHBOARD]) {
        GetClientRect(app->tab_pages[TAB_DASHBOARD], &rc);
        gui_layout_dashboard(app, rc.right, rc.bottom);
    }
    if (app->tab_pages[TAB_QUALITY]) {
        GetClientRect(app->tab_pages[TAB_QUALITY], &rc);
        gui_layout_quality(app, rc.right, rc.bottom);
    }
}

static void gui_update_page_scrolls(AppState *app)
{
    if (!app) return;
    gui_update_settings_scroll(app);
    gui_update_log_scroll(app);
    gui_update_anl_scroll(app);
    gui_update_dash_scroll(app);
    gui_update_qr_scroll(app);
}

static void gui_fit_header_rows(AppState *app)
{
    RECT rc;
    if (!app) return;
    if (app->tab_pages[TAB_MANAGE]) {
        GetClientRect(app->tab_pages[TAB_MANAGE], &rc);
        gui_fit_captured(s_mng_placed, s_mng_placed_n, s_mng_placed_scale, rc.right);
    }
    if (app->tab_pages[TAB_ANALYZE]) {
        GetClientRect(app->tab_pages[TAB_ANALYZE], &rc);
        gui_fit_captured(s_anl_placed, s_anl_placed_n, s_anl_placed_scale, rc.right);
    }
    if (app->tab_pages[TAB_QUALITY]) {
        GetClientRect(app->tab_pages[TAB_QUALITY], &rc);
        gui_fit_captured(s_qr_placed, s_qr_placed_n, s_qr_placed_scale, rc.right);
    }
    if (app->tab_pages[TAB_DASHBOARD]) {
        GetClientRect(app->tab_pages[TAB_DASHBOARD], &rc);
        gui_fit_captured(s_dash_placed, s_dash_placed_n, s_dash_placed_scale, rc.right);
    }
    if (app->tab_pages[TAB_DATABASE]) {
        GetClientRect(app->tab_pages[TAB_DATABASE], &rc);
        gui_fit_captured(s_db_placed, s_db_placed_n, s_db_placed_scale, rc.right);
    }
    if (app->tab_pages[TAB_SETTINGS]) {
        GetClientRect(app->tab_pages[TAB_SETTINGS], &rc);
        gui_fit_captured(s_set_placed, s_set_placed_n, s_set_placed_scale, rc.right);
    }
    if (app->tab_pages[TAB_LOG]) {
        GetClientRect(app->tab_pages[TAB_LOG], &rc);
        gui_fit_captured(s_log_placed, s_log_placed_n, s_log_placed_scale, rc.right);
    }
}

/* ──── Main Window Procedure ──────────────────────────────────────────────── */

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    AppState *app = g_app;

    switch (msg) {
    case WM_CREATE:
        /* Start auto-refresh timer (60 seconds) */
        /* Multi-user network: refresh every 15s; auto-backup every 4 hours */
        SetTimer(hwnd, IDT_REFRESH, REFRESH_INTERVAL_MS, NULL);
        SetTimer(hwnd, IDT_AUTOBACKUP, AUTOBACKUP_INTERVAL_MS, NULL);
        return 0;

    case WM_ERASEBKGND:
        if (g_brush_bg) {
            RECT rc;
            GetClientRect(hwnd, &rc);
            FillRect((HDC)wParam, &rc, g_brush_bg);
            return 1;
        }
        break;

    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT *di = (const DRAWITEMSTRUCT *)lParam;
        if (di && app && di->hwndItem == app->hwnd_tab) {
            gui_draw_tab_item(di);
            return TRUE;
        }
        break;
    }

    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lParam;
        int minw = dpi_scale(900);
        int minh = dpi_scale(650);
        gui_clamp_to_workarea(hwnd, &minw, &minh);
        mmi->ptMinTrackSize.x = minw;
        mmi->ptMinTrackSize.y = minh;
        return 0;
    }

    case WM_DPICHANGED: {
        /* PerMonitorV2: window moved to a monitor with different DPI.
           Scale tab children, recreate fonts, then reflow fill-area controls. */
        float old_scale = g_dpi_scale;
        int new_dpi = HIWORD(wParam);
        if (new_dpi > 0) {
            g_system_dpi = new_dpi;
            g_dpi = new_dpi;
            g_dpi_scale = ((float)g_system_dpi / 96.0f) * g_ui_zoom;
            chart_set_ui_scale(g_dpi_scale);
            listview_set_ui_scale(g_dpi_scale);
        } else {
            gui_detect_dpi_for(hwnd);
        }
        float ratio = (old_scale > 0.01f) ? (g_dpi_scale / old_scale) : 1.0f;
        gui_recreate_theme_fonts();
        if (app) {
            gui_apply_theme_to_tabs(app);
            if (g_font_metric) {
                if (app->dash_open_label)
                    SendMessageA(app->dash_open_label, WM_SETFONT, (WPARAM)g_font_metric, TRUE);
                if (app->dash_rate_label)
                    SendMessageA(app->dash_rate_label, WM_SETFONT, (WPARAM)g_font_metric, TRUE);
                if (app->dash_crit_label)
                    SendMessageA(app->dash_crit_label, WM_SETFONT, (WPARAM)g_font_metric, TRUE);
                if (app->dash_units_label)
                    SendMessageA(app->dash_units_label, WM_SETFONT, (WPARAM)g_font_metric, TRUE);
            }
            s_settings_scroll = 0;
            s_log_scroll = 0;
            s_anl_scroll = 0;
            s_dash_scroll = 0;
            s_qr_scroll = 0;
            gui_scale_manage_column_memory(ratio);
            for (int i = 0; i < TAB_COUNT; i++) {
                if (app->tab_pages[i])
                    scale_direct_children(app->tab_pages[i], ratio);
            }
            gui_update_statusbar(app);
        }
        RECT *prc = (RECT *)lParam;
        if (prc) {
            SetWindowPos(hwnd, NULL,
                prc->left, prc->top,
                prc->right - prc->left, prc->bottom - prc->top,
                SWP_NOZORDER | SWP_NOACTIVATE);
        }
        if (app && app->hwnd_main) {
            RECT cr;
            GetClientRect(app->hwnd_main, &cr);
            SendMessageA(app->hwnd_main, WM_SIZE, SIZE_RESTORED,
                         MAKELPARAM(cr.right - cr.left, cr.bottom - cr.top));
        }
        return 0;
    }

    case WM_TIMER:
        if (wParam == IDT_REFRESH && app) {
            /* Shared network DB: refresh active operational tabs so users see peers' entries.
               Dashboard/Manage paths preserve scroll and skip chart fade when data is unchanged. */
            int cur = TabCtrl_GetCurSel(app->hwnd_tab);
            if (cur >= 0) {
                int tab_idx = visual_to_tab_index(app, cur);
                if (tab_idx == TAB_MANAGE) fn_refresh_manage_table(app);
                else if (tab_idx == TAB_ANALYZE) fn_update_analysis(app);
                else if (tab_idx == TAB_DASHBOARD) fn_update_dashboard(app);
            }
            /* Status bar only — do not force layout changes that scroll the client area */
            gui_update_statusbar(app);
        } else if (wParam == IDT_AUTOBACKUP && app) {
            set_backup_database_silent(app);
        }
        return 0;

    case WM_SIZE: {
        if (!app || !app->hwnd_tab) break;
        int w = LOWORD(lParam), h = HIWORD(lParam);

        /* Resize status bar and calculate remaining space */
        int sb_height = 0;
        if (app->hwnd_statusbar) {
            SendMessageA(app->hwnd_statusbar, WM_SIZE, 0, 0);
            RECT sbrc;
            GetWindowRect(app->hwnd_statusbar, &sbrc);
            sb_height = sbrc.bottom - sbrc.top;
        }
        MoveWindow(app->hwnd_tab, 0, 0, w, h - sb_height, TRUE);
        gui_size_tab_items(app->hwnd_tab);

        /* Resize tab pages — repaint only the selected page (avoids hidden
           chart pages painting over the active tab during layout). */
        RECT tabrc;
        GetClientRect(app->hwnd_tab, &tabrc);
        SendMessageA(app->hwnd_tab, TCM_ADJUSTRECT, FALSE, (LPARAM)&tabrc);
        int tw = tabrc.right - tabrc.left;
        int th = tabrc.bottom - tabrc.top;
        for (int i = 0; i < TAB_COUNT; i++) {
            if (!app->tab_pages[i]) continue;
            BOOL selected = (GetWindowLongA(app->tab_pages[i], GWL_STYLE) & WS_VISIBLE) != 0;
            MoveWindow(app->tab_pages[i], tabrc.left, tabrc.top, tw, th, selected);
        }

        /* Resize key controls within tabs to fill available space */
        int margin = dpi_scale(10);
        int content_w = tw - margin * 2;

        /* Manage tab: table fills width and height. The action row is fitted below. */
        if (app->mng_table) {
            int table_top = dpi_scale(68);
            int table_h = th - table_top - margin;
            if (table_h < dpi_scale(80)) table_h = dpi_scale(80);
            MoveWindow(app->mng_table, margin, table_top, content_w, table_h, TRUE);
        }

        /* Help text stays under the Change History button. */
        if (app->help_text) {
            int help_top = dpi_scale(40);
            int help_h = th - help_top - margin;
            if (help_h < dpi_scale(40)) help_h = dpi_scale(40);
            MoveWindow(app->help_text, margin, help_top, content_w, help_h, TRUE);
        }

        /* Scroll pages: lay out, then let the scrollbar shrink the width, then again. */
        gui_layout_scroll_pages(app);
        gui_update_page_scrolls(app);
        gui_fit_header_rows(app);
        gui_layout_scroll_pages(app);
        gui_update_page_scrolls(app);
        gui_fit_header_rows(app);

        return 0;
    }

    case WM_NOTIFY: {
        NMHDR *nm = (NMHDR *)lParam;

        if (nm && nm->hwndFrom && nm->code == NM_CUSTOMDRAW) {
            char cls[40];
            cls[0] = '\0';
            GetClassNameA(nm->hwndFrom, cls, (int)sizeof(cls));
            if (_stricmp(cls, "SysHeader32") == 0)
                return gui_draw_header((NMCUSTOMDRAW *)lParam);
        }

        /* Zebra rows + severity cell colors on main data tables */
        if (nm && nm->code == NM_CUSTOMDRAW) {
            bool color_sev = (nm->idFrom == IDC_MNG_TABLE || nm->idFrom == IDC_ANL_TABLE);
            if (nm->idFrom == IDC_MNG_TABLE || nm->idFrom == IDC_ANL_TABLE ||
                nm->idFrom == IDC_DASH_STATS_TABLE || nm->idFrom == IDC_QR_TABLE) {
                return gui_listview_customdraw((NMLVCUSTOMDRAW *)lParam, color_sev);
            }
        }

        if (!s_applying_range && nm->code == DTN_DATETIMECHANGE &&
            (nm->idFrom == IDC_ANL_DATE_FROM || nm->idFrom == IDC_ANL_DATE_TO ||
             nm->idFrom == IDC_QR_DATE_FROM || nm->idFrom == IDC_QR_DATE_TO)) {
            HWND range = (nm->idFrom == IDC_ANL_DATE_FROM || nm->idFrom == IDC_ANL_DATE_TO)
                ? app->anl_range : app->qr_range;
            if (range)
                SendMessageA(range, CB_SETCURSEL, 0, 0);
            if (nm->idFrom == IDC_QR_DATE_FROM || nm->idFrom == IDC_QR_DATE_TO)
                set_generate_quality_report(app);
        }

        if (nm->idFrom == IDC_TAB_CONTROL && nm->code == TCN_SELCHANGE) {
            int sel = (int)SendMessageA(app->hwnd_tab, TCM_GETCURSEL, 0, 0);
            if (sel >= 0) {
                int tab_idx = visual_to_tab_index(app, sel);
                gui_show_tab_page(app, tab_idx);

                /* Refresh data when switching tabs */
                if (tab_idx == TAB_MANAGE) gui_refresh_manage_table(app);
                else if (tab_idx == TAB_ANALYZE) gui_refresh_analysis(app);
                else if (tab_idx == TAB_DASHBOARD) gui_refresh_dashboard(app);
            }
        }

        /* ListView column click to sort */
        if (nm->code == LVN_COLUMNCLICK) {
            NMLISTVIEW *nmlv = (NMLISTVIEW *)lParam;
            HWND lv = nmlv->hdr.hwndFrom;
            lv_handle_column_click(lv, nmlv->iSubItem);
        }

        /* ListView double-click to view defect */
        if (nm->code == NM_DBLCLK && nm->idFrom == IDC_MNG_TABLE) {
            fn_view_defect(app);
        }

        /* Right-click context menu on Manage table */
        if (nm->code == NM_RCLICK && nm->idFrom == IDC_MNG_TABLE) {
            POINT pt;
            GetCursorPos(&pt);
            HMENU menu = CreatePopupMenu();
            int sel = listview_get_selected(app->mng_table);
            UINT en = sel >= 0 ? MF_STRING : (MF_STRING | MF_GRAYED);
            AppendMenuA(menu, en,         9001, "View\tEnter");
            AppendMenuA(menu, en,         9002, "Edit");
            AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
            AppendMenuA(menu, en,         9003, "Copy Defect ID");
            AppendMenuA(menu, en,         9004, "Copy Serial");
            AppendMenuA(menu, en,         9005, "Copy Run #");
            AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
            AppendMenuA(menu, MF_STRING,  9006, "Refresh");
            int cmd = TrackPopupMenu(menu,
                TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_LEFTALIGN,
                pt.x, pt.y, 0, app->hwnd_main, NULL);
            DestroyMenu(menu);
            if (cmd == 9001) fn_view_defect(app);
            else if (cmd == 9002) fn_edit_defect(app);
            else if (cmd == 9006) fn_refresh_manage_table(app);
            else if (cmd >= 9003 && cmd <= 9005 && sel >= 0) {
                /* Manage table columns: 0=ID, 6=Serial, 7=Run */
                int col = (cmd == 9003 ? 0 : (cmd == 9004 ? 6 : 7));
                char val[256] = "";
                listview_get_item_text(app->mng_table, sel, col, val, sizeof(val));
                if (OpenClipboard(app->hwnd_main)) {
                    EmptyClipboard();
                    int len = (int)strlen(val) + 1;
                    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, len);
                    if (h) {
                        char *p = (char *)GlobalLock(h);
                        if (p) { memcpy(p, val, len); GlobalUnlock(h); }
                        SetClipboardData(CF_TEXT, h);
                    }
                    CloseClipboard();
                }
            }
        }
        break;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        int code = HIWORD(wParam);

        /* Accelerator commands */
        if (id == IDM_ACCEL_SEARCH) {
            /* Ctrl+F: Switch to Manage tab and focus search */
            gui_show_tab_page(app, TAB_MANAGE);
            SendMessageA(app->hwnd_tab, TCM_SETCURSEL,
                         tab_to_visual_index(app, TAB_MANAGE), 0);
            SetFocus(app->mng_serial_search);
            return 0;
        }
        if (id == IDM_NEW_DEFECT) {
            /* Ctrl+N: Switch to Log tab */
            gui_show_tab_page(app, TAB_LOG);
            SendMessageA(app->hwnd_tab, TCM_SETCURSEL,
                         tab_to_visual_index(app, TAB_LOG), 0);
            SetFocus(app->log_product);
            return 0;
        }
        if (id == IDM_REFRESH) {
            /* F5: Refresh based on current tab */
            int sel = (int)SendMessageA(app->hwnd_tab, TCM_GETCURSEL, 0, 0);
            if (sel >= 0) {
                int cur = visual_to_tab_index(app, sel);
                if (cur == TAB_MANAGE)         fn_refresh_manage_table(app);
                else if (cur == TAB_ANALYZE)   fn_update_analysis(app);
                else if (cur == TAB_DASHBOARD) fn_update_dashboard(app);
            }
            gui_update_statusbar(app);
            return 0;
        }
        if (id == IDM_BACKUP) {
            /* Ctrl+B: Backup database */
            set_backup_database(app);
            return 0;
        }
        if (id == IDM_UNDO) {
            fn_undo(app);
            return 0;
        }
        if (id == IDM_REDO) {
            fn_redo(app);
            return 0;
        }
        if (id == IDM_TAB_NEXT) {
            /* Ctrl+Tab: Next tab */
            int vis = (int)SendMessageA(app->hwnd_tab, TCM_GETCURSEL, 0, 0);
            int count = (int)SendMessageA(app->hwnd_tab, TCM_GETITEMCOUNT, 0, 0);
            if (count < 1) return 0;
            int next = (vis + 1) % count;
            SendMessageA(app->hwnd_tab, TCM_SETCURSEL, next, 0);
            gui_show_tab_page(app, visual_to_tab_index(app, next));
            return 0;
        }
        if (id == IDM_TAB_PREV) {
            /* Ctrl+Shift+Tab: Previous tab */
            int vis = (int)SendMessageA(app->hwnd_tab, TCM_GETCURSEL, 0, 0);
            int count = (int)SendMessageA(app->hwnd_tab, TCM_GETITEMCOUNT, 0, 0);
            if (count < 1) return 0;
            int prev = (vis - 1 + count) % count;
            SendMessageA(app->hwnd_tab, TCM_SETCURSEL, prev, 0);
            gui_show_tab_page(app, visual_to_tab_index(app, prev));
            return 0;
        }

        /* Log tab */
        if (id == IDC_LOG_SUBMIT) fn_log_defect(app);
        else if (id == IDC_LOG_ATTACH_BROWSE) fn_select_attachment(app, app->log_attach_path);
        else if (id == IDC_LOG_PRODUCT && code == CBN_SELCHANGE) {
            fn_toggle_custom_entry(app->log_product, app->log_custom_product);
            fn_update_log_stages(app);
        }
        else if (id == IDC_LOG_CATEGORY && code == CBN_SELCHANGE)
            fn_toggle_custom_entry(app->log_category, app->log_custom_category);
        else if (id == IDC_LOG_STAGE_FOUND && code == CBN_SELCHANGE)
            fn_toggle_custom_entry(app->log_stage_found, app->log_custom_stage);
        else if (id == IDC_LOG_SUSPECTED && code == CBN_SELCHANGE)
            fn_toggle_custom_entry(app->log_suspected, app->log_custom_suspect);
        else if (id == IDC_LOG_NO_SERIAL) {
            bool no_serial = SendMessageA(app->log_no_serial, BM_GETCHECK, 0, 0) == BST_CHECKED;
            if (no_serial)
                SetWindowTextA(app->log_serial, "");
            EnableWindow(app->log_serial, no_serial ? FALSE : TRUE);
        }

        /* Manage tab */
        else if (id == IDC_MNG_SEARCH_BTN)
            fn_refresh_manage_table_ex(app, true);
        else if (id == IDC_MNG_REFRESH)
            fn_refresh_manage_table(app);
        else if (id == IDC_MNG_CLEAR_BTN)
            fn_clear_manage_filters(app);
        else if (id == IDC_MNG_VIEW)
            fn_view_defect(app);
        else if (id == IDC_MNG_EDIT)
            fn_edit_defect(app);
        else if (id == IDC_MNG_SEARCH_COMMENTS)
            fn_search_comments(app);
        else if (id == IDC_MNG_LINK_QR)
            fn_link_qr(app);
        else if (id == IDC_MNG_CAPA)
            fn_edit_capa(app);
        else if (id == IDC_MNG_REPEATS)
            fn_show_repeat_serials(app);
        else if (id == IDC_MNG_EXPORT)
            fn_export_manage_table(app);
        else if (id == IDC_MNG_COLUMNS)
            gui_toggle_manage_columns(app);
        else if (id == IDC_MNG_BULK_UPDATE)
            fn_bulk_update_status(app);
        else if (id == IDC_LOG_BOARD_REMOVE)
            fn_log_remove_pending_board_code(app);
        else if (id == IDC_LOG_PART_ADD)
            fn_log_add_pending_part(app);
        else if (id == IDC_LOG_PART_REMOVE)
            fn_log_remove_pending_part(app);

        /* Analyze tab */
        else if (id == IDC_ANL_APPLY)
            fn_update_analysis(app);
        else if (id == IDC_ANL_CLEAR)
            fn_clear_analyze_filters(app);
        else if (id == IDC_ANL_EXPORT_CSV)
            fn_export_csv(app);
        else if (id == IDC_ANL_AGING)
            fn_show_aging_report(app);
        else if (id == IDC_ANL_RANGE && code == CBN_SELCHANGE) {
            apply_range_combo(app->anl_range, app->anl_date_from, app->anl_date_to);
            fn_update_analysis(app);
        }

        /* Dashboard tab */
        else if (id == IDC_DASH_REFRESH)
            fn_update_dashboard(app);
        else if (id == IDC_DASH_EXTENDED)
            fn_show_extended_dashboard(app);
        else if (id == IDC_DASH_EXPORT)
            fn_export_dashboard(app);
        else if (id == IDC_DASH_RATE_BY_RUN)
            fn_show_defect_rate_by_run(app);
        else if (id == IDC_DASH_QUALITY_PACK)
            fn_export_quality_pack(app);

        /* Settings tab */
        else if (id == IDC_SET_UI_SCALE_APPLY) {
            if (app->set_ui_scale) {
                int sel = (int)SendMessageA(app->set_ui_scale, CB_GETCURSEL, 0, 0);
                int pct = 100;
                if (sel >= 0)
                    pct = (int)SendMessageA(app->set_ui_scale, CB_GETITEMDATA, (WPARAM)sel, 0);
                if (pct < 75) pct = 75;
                if (pct > 250) pct = 250;
                app->ui_scale_pct = pct;
                gui_apply_ui_scale(app);
            }
        }
        else if (id == IDC_SET_THEME && code == CBN_SELCHANGE) {
            if (app->set_theme) {
                char th[32];
                combo_get_text(app->set_theme, th, sizeof(th));
                str_copy(app->theme, th, sizeof(app->theme));
                gui_apply_color_theme(app);
                char cfg[MAX_PATH_LEN];
                build_path(cfg, MAX_PATH_LEN, app->base_path, CONFIG_FILENAME);
                config_save(cfg, app->window_geometry, app->theme, app->ui_scale_pct);
            }
        }
        else if (id == IDC_SET_ADD_PRODUCT)
            set_add_product(app);
        else if (id == IDC_SET_RENAME_PRODUCT)
            set_rename_product(app);
        else if (id == IDC_SET_DELETE_PRODUCT)
            set_delete_product(app);
        else if (id == IDC_SET_ADD_STAGE)
            set_add_stage(app);
        else if (id == IDC_SET_ADD_CATEGORY)
            set_add_category(app);
        else if (id == IDC_SET_RENAME_CATEGORY)
            set_rename_category(app);
        else if (id == IDC_SET_DELETE_CATEGORY)
            set_delete_category(app);
        else if (id == IDC_SET_MOVE_UP)
            set_move_stage_up(app);
        else if (id == IDC_SET_MOVE_DOWN)
            set_move_stage_down(app);
        else if (id == IDC_SET_RENAME_STAGE)
            set_rename_stage(app);
        else if (id == IDC_SET_DELETE_STAGE)
            set_delete_stage(app);
        else if (id == IDC_SET_MANAGE_STATUS)
            set_manage_statuses(app);
        else if (id == IDC_SET_MANAGE_USERS)
            set_manage_users(app);
        else if (id == IDC_SET_MANAGE_RUNS)
            set_manage_production_runs(app);
        else if (id == IDC_SET_IMPORT_CSV)
            set_bulk_import_csv(app);
        else if (id == IDC_SET_EXPORT_TEMPLATE)
            set_export_import_template(app);
        else if (id == IDC_SET_STAGE_PRODUCT && code == CBN_SELCHANGE)
            set_update_stages_table(app);

        /* Database tab */
        else if (id == IDC_DB_BACKUP)
            set_backup_database(app);
        else if (id == IDC_DB_RESTORE)
            set_restore_database(app);
        else if (id == IDC_DB_IMPORT_PRODUCTS)
            set_import_products_from_old_db(app);
        else if (id == IDC_DB_IMPORT_STAGES)
            set_import_stages_from_old_db(app);
        else if (id == IDC_DB_IMPORT_DEFECTS)
            set_import_defects_from_old_db(app);

        /* Quality Report tab */
        else if (id == IDC_QR_GENERATE)
            set_generate_quality_report(app);
        else if (id == IDC_QR_CLEAR)
            set_clear_quality_filters(app);
        else if (id == IDC_QR_EXPORT_DATA)
            set_export_quality_data(app);
        else if (id == IDC_QR_AUDIT)
            set_show_audit_report(app);
        else if (id == IDC_QR_EXPORT_CHART)
            set_export_quality_chart(app);
        else if (id == IDC_QR_PRINT)
            set_print_quality_report(app);
        else if (id == IDC_QR_PREVIEW)
            set_preview_quality_report(app);
        else if (id == IDC_QR_DATA_FIELD && code == CBN_SELCHANGE) {
            set_update_quality_filters(app);
            set_generate_quality_report(app);
        }
        else if (id == IDC_QR_RANGE && code == CBN_SELCHANGE) {
            apply_range_combo(app->qr_range, app->qr_date_from, app->qr_date_to);
            set_generate_quality_report(app);
        }
        else if ((id == IDC_QR_FILTER_VALUE || id == IDC_QR_SECONDARY_FIELD ||
                  id == IDC_QR_SEVERITY_FILTER || id == IDC_QR_STATUS_FILTER ||
                  id == IDC_QR_CATEGORY_FILTER || id == IDC_QR_GRANULARITY ||
                  id == IDC_QR_CHART_TYPE) && code == CBN_SELCHANGE)
            set_generate_quality_report(app);
        else if ((id == IDC_QR_CHK_MA || id == IDC_QR_CHK_FORECAST ||
                  id == IDC_QR_CHK_PARETO_LINE || id == IDC_QR_CHK_CLOSED_RUNS) &&
                 code == BN_CLICKED)
            set_generate_quality_report(app);

        else if (id == IDC_HELP_HISTORY)
            fn_show_change_history(app);

        break;
    }

    case WM_DESTROY:
        KillTimer(hwnd, IDT_REFRESH);
        KillTimer(hwnd, IDT_AUTOBACKUP);
        gui_cleanup_theme();
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcA(hwnd, msg, wParam, lParam);
}
