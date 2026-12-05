/*
 * gui.h - Win32 GUI declarations for SWQ Rework/Defect Log
 */
#ifndef GUI_H
#define GUI_H

#include <windows.h>
#include <commctrl.h>
#include <stdbool.h>
#include "../lib/sqlite3.h"
#include "constants.h"
#include "database.h"

/* Forward declare */
typedef struct AppState AppState;

/* Application state - central structure holding all runtime data */
struct AppState {
    /* Database */
    sqlite3 *db;
    char db_path[MAX_PATH_LEN];
    char base_path[MAX_PATH_LEN];

    /* Current user */
    char current_user[MAX_INITIALS_LEN];
    char user_role[32];

    /* Cached data */
    StringList *products_cache;
    StringList *categories_cache;
    StringList *statuses_cache;

    /* Config */
    char window_geometry[64];
    char theme[32];
    int  ui_scale_pct;          /* 75..250 user zoom; 100 = OS DPI only */

    /* Deployment: true when defect.db is on UNC/network drive (shared multi-user) */
    bool network_db;

    /* Last successful data refresh time (HH:MM:SS) for status bar "As of" */
    char last_data_refresh[16];
    /* Optional Manage Search resolve note (QR -> serial) */
    char last_search_note[160];

    /* Windows */
    HWND hwnd_main;
    HWND hwnd_tab;
    HINSTANCE hInstance;

    /* Tab page panels (child windows) */
    HWND tab_pages[TAB_COUNT];

    /* Log Defect controls */
    HWND log_product;
    HWND log_custom_product;
    HWND log_stage_found;
    HWND log_custom_stage;
    HWND log_suspected;
    HWND log_custom_suspect;
    HWND log_category;
    HWND log_custom_category;
    HWND log_component;
    HWND log_part_number;
    HWND log_parts_list;
    HWND log_part_add;
    HWND log_part_remove;
    DefectPart pending_parts[MAX_DEFECT_PARTS];
    int pending_part_count;
    HWND log_severity;
    HWND log_serial;
    HWND log_no_serial;
    HWND log_board_code;
    HWND log_board_list;
    HWND log_board_remove;
    char pending_board_codes[MAX_PENDING_BOARD_CODES][MAX_BOARD_CODE_LEN];
    int  pending_board_count;
    HWND log_run;
    HWND log_comment;
    HWND log_initials;
    HWND log_status;
    HWND log_attach_path;

    /* Manage tab controls */
    HWND mng_status_filter;
    HWND mng_product_filter;
    HWND mng_serial_search;
    HWND mng_table;

    /* Analyze tab controls */
    HWND anl_product;
    HWND anl_status;
    HWND anl_serial;
    HWND anl_date_from;
    HWND anl_date_to;
    HWND anl_range;
    HWND anl_granularity;
    HWND anl_table;

    /* Dashboard controls (colored KPI cards) */
    HWND dash_open_label;
    HWND dash_rate_label;
    HWND dash_crit_label;
    HWND dash_units_label;
    HWND dash_summary;
    HWND dash_stats_table;
    HWND dash_canvas;

    /* Dashboard chart controls */
    HWND dash_chart_pareto;
    HWND dash_chart_sev_pie;
    HWND dash_chart_stat_pie;
    HWND dash_chart_timeline;

    /* Analyze chart controls */
    HWND anl_chart_product;
    HWND anl_chart_component;
    HWND anl_chart_stage;
    HWND anl_chart_source;
    HWND anl_chart_timeline;
    HWND anl_canvas;

    /* Settings controls */
    HWND set_product_name;
    HWND set_stage_product;
    HWND set_stage_name;
    HWND set_stage_type;
    HWND set_stage_order;
    HWND set_stages_table;
    HWND set_products_table;
    HWND set_rename_product_btn;
    HWND set_delete_product_btn;
    HWND set_category_name;
    HWND set_categories_table;
    HWND set_rename_category_btn;
    HWND set_delete_category_btn;
    HWND set_move_up;
    HWND set_move_down;
    HWND set_rename;
    HWND set_delete;
    HWND set_import_csv;
    HWND set_export_template;
    HWND set_manage_users;
    HWND set_manage_runs;
    HWND set_ui_scale;
    HWND set_ui_scale_apply;
    HWND set_theme;
    HWND set_add_product_btn;
    HWND set_add_category_btn;
    HWND set_manage_status;
    HWND settings_canvas;       /* scrollable inner panel on Settings */
    HWND log_canvas;            /* scrollable inner panel on Log Defect */

    /* Database tab controls */
    HWND db_backup;
    HWND db_restore;
    HWND db_import_products;
    HWND db_import_stages;
    HWND db_import_defects;

    /* Quality Report controls */
    HWND qr_data_field;
    HWND qr_filter_value;
    HWND qr_secondary_field;
    HWND qr_severity_filter;
    HWND qr_status_filter;
    HWND qr_category_filter;
    HWND qr_date_from;
    HWND qr_date_to;
    HWND qr_range;
    HWND qr_granularity;
    HWND qr_chart_type;
    HWND qr_table;
    HWND qr_stats_label;

    /* Quality Report chart */
    HWND qr_chart;
    HWND qr_canvas;
    HWND qr_chk_moving_avg;
    HWND qr_chk_forecast;
    HWND qr_chk_pareto_line;
    HWND qr_chk_closed_runs;

    /* Help tab */
    HWND help_text;

    /* Status bar */
    HWND hwnd_statusbar;

    /* Quality Report tab visible flag */
    bool show_quality_tab;
    int tab_count;
};

/* Global app state */
extern AppState *g_app;

/* Modal popup window class name (registered by gui_register_class) */
extern const char *MODAL_POPUP_CLASS;

/* GUI initialization */
bool gui_register_class(HINSTANCE hInst);
HWND gui_create_main_window(HINSTANCE hInst, AppState *app);

/* Login dialog */
bool gui_show_login_dialog(HWND parent, AppState *app);

/* Tab creation */
void gui_create_tabs(AppState *app);
void gui_create_log_tab(AppState *app);
void gui_create_manage_tab(AppState *app);
void gui_create_analyze_tab(AppState *app);
void gui_create_dashboard_tab(AppState *app);
void gui_create_settings_tab(AppState *app);
void gui_create_database_tab(AppState *app);
void gui_create_quality_tab(AppState *app);
void gui_create_help_tab(AppState *app);

/* Tab visibility management */
void gui_show_tab_page(AppState *app, int tab_index);

/* Refresh operations */
void gui_refresh_manage_table(AppState *app);
void gui_refresh_analysis(AppState *app);
void gui_refresh_dashboard(AppState *app);
void gui_refresh_stages_table(AppState *app);
void gui_update_log_stages(AppState *app);
void gui_update_button_states(AppState *app);
void gui_apply_theme_to_tabs(AppState *app);
void gui_apply_color_theme(AppState *app);
void gui_update_statusbar(AppState *app);
/* User zoom (1.0 = 100%). Combined with OS DPI inside dpi_scale(). */
void gui_set_ui_zoom(float zoom);
float gui_get_dpi_scale(void);
void gui_apply_ui_scale(AppState *app);
HACCEL gui_create_accelerators(void);

/* ComboBox population helpers */
void gui_populate_products(AppState *app, HWND combo, bool add_all, bool add_other);
/* Append logged custom product names that are not already in the combo. */
void gui_add_custom_product_names(AppState *app, HWND combo);
/* Append logged custom category names. Does not change the current selection. */
void gui_add_custom_category_names(AppState *app, HWND combo);
void gui_populate_categories(AppState *app, HWND combo, bool add_all, bool add_other);
void gui_populate_statuses(AppState *app, HWND combo, bool add_all);
void gui_populate_stages(AppState *app, HWND combo, const char *product_name);
void gui_populate_components(AppState *app, HWND combo);
void gui_populate_part_numbers(AppState *app, HWND combo);

/* Window procedure */
LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

/* Theme cleanup (safe to call multiple times) */
void gui_cleanup_theme(void);

/* Apply Segoe UI font to a window and all its children */
void gui_apply_font_to_window(HWND hwnd);

/* Placeholder text that stays visible on a themed edit or drop-down combo.
   The system cue is erased by our background brush until the mouse moves. */
void gui_set_cue(HWND hwnd, const wchar_t *cue);

/* DPI scaling */
int dpi_scale(int value);

/* Helper to create standard controls */
HWND create_label(HWND parent, const char *text, int x, int y, int w, int h, int id);
HWND create_edit(HWND parent, const char *text, int x, int y, int w, int h, int id, DWORD style);
HWND create_combo(HWND parent, int x, int y, int w, int h, int id);
HWND create_button(HWND parent, const char *text, int x, int y, int w, int h, int id);
HWND create_checkbox(HWND parent, const char *text, int x, int y, int w, int h, int id);
HWND create_listview(HWND parent, int x, int y, int w, int h, int id);
HWND create_multiline_edit(HWND parent, int x, int y, int w, int h, int id, bool readonly);
HWND create_date_picker(HWND parent, int x, int y, int w, int h, int id);

#endif /* GUI_H */
