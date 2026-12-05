/*
 * chart.h - GDI-based chart control for SWQ Rework/Defect Log
 *
 * Custom Win32 control that renders bar, pie, line, and pareto charts
 * using double-buffered GDI drawing.
 */
#ifndef CHART_H
#define CHART_H

#include <windows.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CHART_WND_CLASS  "ChartControl"
#define MAX_CHART_ITEMS  32
#define MAX_CHART_LABEL  64
#define MAX_CHART_SERIES 5
#define MAX_OVERLAY_POINTS 64

/* Chart types */
typedef enum {
    CHART_BAR = 0,
    CHART_PIE,
    CHART_LINE,
    CHART_PARETO
} ChartType;

/* Forward declare overlay (full definition below) */
struct ChartOverlay;

/* Chart data (stored per-control via GWLP_USERDATA) */
typedef struct ChartData {
    ChartType type;
    char title[128];
    char labels[MAX_CHART_ITEMS][MAX_CHART_LABEL];
    double values[MAX_CHART_ITEMS];
    double cumulative_pct[MAX_CHART_ITEMS]; /* used by Pareto */
    int count;
    /* series_count <= 1 draws values[]. Above that, line charts draw one
       polyline per series on the same X labels. values[] still holds series 0
       so the moving-average overlay stays aligned with the largest group. */
    int series_count;
    char series_names[MAX_CHART_SERIES][MAX_CHART_LABEL];
    double series_values[MAX_CHART_SERIES][MAX_CHART_ITEMS];
    /* Optional overlay for line/pareto charts */
    bool has_overlay;
    double ma_values[MAX_OVERLAY_POINTS];
    int ma_count;
    int ma_start_index;
    double forecast_values[MAX_OVERLAY_POINTS];
    int forecast_count;
    char forecast_labels[MAX_OVERLAY_POINTS][MAX_CHART_LABEL];
    bool show_80_20_line;
} ChartData;

/* Combined OS-DPI + user zoom. Chart labels use this so TV scale is readable. */
void chart_set_ui_scale(float scale);

/* Paint and BMP export follow the app theme.
   0 Light, 1 Dark, 2 High Contrast. */
void chart_set_theme_mode(int mode);
void chart_set_dark_theme(bool dark);

/* Register the ChartControl window class (call once at startup) */
bool chart_register_class(HINSTANCE hInst);

/* Create a chart control as a child window */
HWND chart_create(HWND parent, int x, int y, int w, int h, int id);

/* Set chart data - copies labels and values into the control */
void chart_set_data(HWND hwnd, ChartType type,
                    const char *labels[], const double values[], int count);

/* Several lines that share one period axis. series_count of 0 or 1 uses the
   single-series path. The first series is also copied into values[]. */
void chart_set_series(HWND hwnd, ChartType type,
                      const char *labels[], int count,
                      const char *const series_names[],
                      const double *const series_values[],
                      int series_count);

/* Set chart title text */
void chart_set_title(HWND hwnd, const char *title);

/* Clear all chart data */
void chart_clear(HWND hwnd);

/* Export chart to BMP file */
bool chart_export_bitmap(HWND hwnd, const char *filepath);

/* Overlay data for line chart (moving average + forecast) */
typedef struct ChartOverlay {
    double ma_values[MAX_OVERLAY_POINTS];   /* Moving average values */
    int ma_count;                           /* Number of MA points */
    int ma_start_index;                     /* Start index in main data */
    double forecast_values[MAX_OVERLAY_POINTS]; /* Forecast values */
    int forecast_count;                     /* Number of forecast points */
    char forecast_labels[MAX_OVERLAY_POINTS][MAX_CHART_LABEL];
    bool show_80_20_line;                   /* For Pareto charts */
} ChartOverlay;

/* Set overlay data for line chart (moving avg, forecast) */
void chart_set_overlay(HWND hwnd, const ChartOverlay *overlay);

/* Drop moving average and forecast. Leaves the Pareto 80% line as it is. */
void chart_clear_overlay(HWND hwnd);

/* Dashed 80% line on a Pareto chart. The cumulative line always draws. */
void chart_set_threshold_line(HWND hwnd, bool show);

#ifdef __cplusplus
}
#endif

#endif /* CHART_H */
