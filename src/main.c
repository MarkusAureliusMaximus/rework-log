/*
 * main.c - Entry point for SWQ Rework/Defect Log 2.10.0
 *
 * Native Win32 C implementation of the defect tracking tool.
 * Uses SQLite3 for persistence and Win32 API for the GUI.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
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

/* Global application state */
AppState *g_app = NULL;

/*
 * Initialize the application: set up paths, open database, load config.
 */
static bool app_initialize(AppState *app, HINSTANCE hInst)
{
    memset(app, 0, sizeof(AppState));
    app->hInstance = hInst;

    /* Determine base path (directory containing the executable) */
    get_exe_directory(app->base_path, MAX_PATH_LEN);

    /* Build database path */
    build_path(app->db_path, MAX_PATH_LEN, app->base_path, DATABASE_FILENAME);

    /* Ensure attachments and backups directories exist */
    char attachments_dir[MAX_PATH_LEN];
    char backups_dir[MAX_PATH_LEN];
    build_path(attachments_dir, MAX_PATH_LEN, app->base_path, ATTACHMENTS_DIR);
    build_path(backups_dir, MAX_PATH_LEN, app->base_path, BACKUPS_DIR);
    ensure_directory(attachments_dir);
    ensure_directory(backups_dir);

    /* Open database (network-share safe pragmas when path is UNC/mapped drive) */
    app->db = db_open(app->db_path);
    if (!app->db) {
        log_error("Failed to open database at %s", app->db_path);
        return false;
    }
    app->network_db = db_is_network_mode();
    if (app->network_db) {
        log_debug("Multi-user network mode enabled for shared defect.db");
    }

    /* Create/migrate schema */
    if (!db_create_tables(app->db)) {
        log_error("Failed to create/migrate database tables");
        db_close(app->db);
        return false;
    }

    /* Initialize default data */
    if (!db_initialize_data(app->db)) {
        log_error("Failed to initialize default data");
        db_close(app->db);
        return false;
    }

    /* Run database integrity check */
    if (!db_integrity_check(app->db)) {
        log_error("Database integrity check failed!");
        MessageBoxA(NULL,
            "Warning: Database integrity check failed.\n"
            "The database may be corrupted. Consider restoring from a backup.",
            APP_TITLE, MB_ICONWARNING | MB_OK);
    }

    /* Clean duplicate stages */
    db_clean_duplicate_stages(app->db);

    /* Load caches */
    app->products_cache = db_fetch_products(app->db);
    app->categories_cache = db_fetch_categories(app->db);
    app->statuses_cache = db_fetch_statuses(app->db);

    /* Ensure caches are valid (create empty lists on failure) */
    if (!app->products_cache) app->products_cache = string_list_create(4);
    if (!app->categories_cache) app->categories_cache = string_list_create(4);
    if (!app->statuses_cache) app->statuses_cache = string_list_create(4);

    /* Load configuration */
    char config_path[MAX_PATH_LEN];
    build_path(config_path, MAX_PATH_LEN, app->base_path, CONFIG_FILENAME);
    app->ui_scale_pct = 100;
    config_load(config_path, app->window_geometry, sizeof(app->window_geometry),
                app->theme, sizeof(app->theme), &app->ui_scale_pct);
    if (str_empty(app->theme))
        str_copy(app->theme, "Light", sizeof(app->theme));
    gui_set_ui_zoom((float)app->ui_scale_pct / 100.0f);

    log_debug("Application initialized successfully");
    return true;
}

/*
 * Shut down the application: save config, close database, free caches.
 */
static void app_shutdown(AppState *app)
{
    if (!app) return;

    /* Save window geometry */
    if (app->hwnd_main && IsWindow(app->hwnd_main)) {
        RECT rc;
        if (GetWindowRect(app->hwnd_main, &rc)) {
            snprintf(app->window_geometry, sizeof(app->window_geometry),
                     "%dx%d+%d+%d",
                     (int)(rc.right - rc.left), (int)(rc.bottom - rc.top),
                     (int)rc.left, (int)rc.top);
        }
    }

    /* Save configuration */
    char config_path[MAX_PATH_LEN];
    build_path(config_path, MAX_PATH_LEN, app->base_path, CONFIG_FILENAME);
    config_save(config_path, app->window_geometry, app->theme, app->ui_scale_pct);

    /* Cleanup theme (safety net in case WM_DESTROY didn't fire) */
    gui_cleanup_theme();

    /* Free caches */
    if (app->products_cache) string_list_free(app->products_cache);
    if (app->categories_cache) string_list_free(app->categories_cache);
    if (app->statuses_cache) string_list_free(app->statuses_cache);

    /* Close database */
    if (app->db) {
        db_close(app->db);
        app->db = NULL;
    }

    log_debug("Application shut down cleanly");
}

/*
 * WinMain - Application entry point
 */
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance,
                   LPSTR lpCmdLine, int nCmdShow)
{
    (void)hPrevInstance;
    (void)lpCmdLine;

    /* Initialize common controls (Tab, ListView, DateTimePicker) */
    INITCOMMONCONTROLSEX icex;
    icex.dwSize = sizeof(icex);
    icex.dwICC = ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES | ICC_DATE_CLASSES
               | ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES;
    if (!InitCommonControlsEx(&icex)) {
        MessageBoxA(NULL, "Failed to initialize common controls.",
                    APP_TITLE, MB_ICONERROR | MB_OK);
        return 1;
    }

    /* Allocate application state */
    AppState app;
    g_app = &app;

    /* Initialize application */
    if (!app_initialize(&app, hInstance)) {
        MessageBoxA(NULL, "Failed to initialize application.\n"
                    "Check that the database is accessible.",
                    APP_TITLE, MB_ICONERROR | MB_OK);
        return 1;
    }

    /* Register window classes */
    chart_register_class(hInstance);

    if (!gui_register_class(hInstance)) {
        MessageBoxA(NULL, "Failed to register window class.",
                    APP_TITLE, MB_ICONERROR | MB_OK);
        app_shutdown(&app);
        return 1;
    }

    /* Create main window (hidden initially) */
    app.hwnd_main = gui_create_main_window(hInstance, &app);
    if (!app.hwnd_main) {
        MessageBoxA(NULL, "Failed to create main window.",
                    APP_TITLE, MB_ICONERROR | MB_OK);
        app_shutdown(&app);
        return 1;
    }

    /* Saved theme before login so the dialog matches the rest of the window. */
    gui_apply_color_theme(&app);

    /* Show login dialog */
    if (!gui_show_login_dialog(app.hwnd_main, &app)) {
        /* User cancelled login */
        app_shutdown(&app);
        return 0;
    }

    /* Determine if Quality Report tab should be shown */
    app.show_quality_tab = (strcmp(app.current_user, "QCM") == 0 &&
                            strcmp(app.user_role, "Admin") == 0);

    /* Set up the main window with tabs */
    SetWindowTextA(app.hwnd_main, APP_TITLE);
    gui_create_tabs(&app);

    /* Create tab content */
    gui_create_log_tab(&app);
    gui_create_manage_tab(&app);
    gui_create_analyze_tab(&app);
    gui_create_dashboard_tab(&app);
    gui_create_settings_tab(&app);
    gui_create_database_tab(&app);
    if (app.show_quality_tab) {
        gui_create_quality_tab(&app);
    }
    gui_create_help_tab(&app);

    /* Apply modern font, then style every child for the saved theme */
    gui_apply_theme_to_tabs(&app);
    gui_apply_color_theme(&app);

    /* Update button states based on role */
    gui_update_button_states(&app);

    /* Show first tab (Log Defect) before any data refresh that may paint charts */
    gui_show_tab_page(&app, TAB_LOG);

    /* Initial data load — dashboard/analyze updates must not force-paint hidden tabs */
    fn_refresh_manage_table(&app);
    fn_update_analysis(&app);
    fn_update_dashboard(&app);
    set_update_categories_table(&app);
    set_update_products_table(&app);

    if (app.show_quality_tab) {
        set_update_quality_filters(&app);
    }

    /* Busy toast on status bar when network DB is locked by another user */
    db_install_busy_notify(app.db, (void *)app.hwnd_statusbar);

    get_current_time_hmss(app.last_data_refresh, sizeof(app.last_data_refresh));
    gui_update_statusbar(&app);

    /* Re-assert Log tab after data load (defensive: refresh paths must not leave
       Dashboard/Analyze content stacked over the first tab). */
    gui_show_tab_page(&app, TAB_LOG);
    if (app.hwnd_tab)
        SendMessageA(app.hwnd_tab, TCM_SETCURSEL, 0, 0); /* Log is always visual index 0 */

    /* Show the main window */
    ShowWindow(app.hwnd_main, nCmdShow);
    UpdateWindow(app.hwnd_main);

    /* WM_SIZE moves all tab pages; re-assert visibility after first layout */
    gui_show_tab_page(&app, TAB_LOG);

    /* Parse saved geometry if available, with sanity checks */
    if (!str_empty(app.window_geometry)) {
        int w, h, x, y;
        if (sscanf(app.window_geometry, "%dx%d+%d+%d", &w, &h, &x, &y) == 4) {
            /* Validate: window must be a reasonable size and at least partially on-screen */
            int sw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
            int sh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
            int sx = GetSystemMetrics(SM_XVIRTUALSCREEN);
            int sy = GetSystemMetrics(SM_YVIRTUALSCREEN);
            if (w >= 200 && w <= sw * 2 && h >= 150 && h <= sh * 2 &&
                x >= sx - w + 100 && x <= sx + sw - 100 &&
                y >= sy - h + 50  && y <= sy + sh - 50) {
                int minw = dpi_scale(MAIN_WIDTH);
                int minh = dpi_scale(MAIN_HEIGHT);
                if (w < minw) w = minw;
                if (h < minh) h = minh;
                if (w > sw) w = sw;
                if (h > sh) h = sh;
                MoveWindow(app.hwnd_main, x, y, w, h, TRUE);
            }
        }
    }

    /* Create keyboard accelerator table */
    HACCEL hAccel = gui_create_accelerators();

    /* Message loop */
    MSG msg;
    while (GetMessage(&msg, NULL, 0, 0) > 0) {
        if (hAccel && TranslateAcceleratorA(app.hwnd_main, hAccel, &msg))
            continue;
        if (!IsDialogMessageA(app.hwnd_main, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }

    /* Clean up */
    if (hAccel) DestroyAcceleratorTable(hAccel);
    app_shutdown(&app);
    g_app = NULL;

    return (int)msg.wParam;
}
