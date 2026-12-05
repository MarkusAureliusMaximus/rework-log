/*
 * settings.c - Settings, admin, and quality report operations
 */

#include "../include/settings.h"
#include "../include/constants.h"
#include "../include/database.h"
#include "../include/gui.h"
#include "../include/chart.h"
#include "../include/utils.h"
#include "../include/functions.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>

/* ──── Cache Refresh ──────────────────────────────────────────────────────── */

void set_refresh_all_caches(AppState *app)
{
    if (app->products_cache) string_list_free(app->products_cache);
    if (app->categories_cache) string_list_free(app->categories_cache);
    if (app->statuses_cache) string_list_free(app->statuses_cache);

    app->products_cache = db_fetch_products(app->db);
    app->categories_cache = db_fetch_categories(app->db);
    app->statuses_cache = db_fetch_statuses(app->db);

    /* Ensure caches are valid (create empty lists on allocation failure) */
    if (!app->products_cache) app->products_cache = string_list_create(4);
    if (!app->categories_cache) app->categories_cache = string_list_create(4);
    if (!app->statuses_cache) app->statuses_cache = string_list_create(4);

    /* Refresh combo boxes throughout the UI */
    gui_populate_products(app, app->log_product, false, true);
    gui_populate_categories(app, app->log_category, false, true);
    gui_populate_statuses(app, app->log_status, false);
    gui_populate_statuses(app, app->mng_status_filter, true);
    gui_populate_products(app, app->mng_product_filter, true, false);
    gui_add_custom_product_names(app, app->mng_product_filter);
    gui_populate_products(app, app->anl_product, true, false);
    gui_add_custom_product_names(app, app->anl_product);
    gui_populate_statuses(app, app->anl_status, true);
    gui_populate_products(app, app->set_stage_product, false, false);

    if (app->show_quality_tab) {
        char keep_cat[MAX_NAME_LEN];
        LRESULT cat_idx = 0;
        keep_cat[0] = '\0';
        if (app->qr_category_filter)
            combo_get_text(app->qr_category_filter, keep_cat, sizeof(keep_cat));
        gui_populate_statuses(app, app->qr_status_filter, true);
        gui_populate_categories(app, app->qr_category_filter, true, false);
        gui_add_custom_category_names(app, app->qr_category_filter);
        if (app->qr_category_filter) {
            cat_idx = CB_ERR;
            if (keep_cat[0])
                cat_idx = SendMessageA(app->qr_category_filter, CB_FINDSTRINGEXACT,
                                       (WPARAM)-1, (LPARAM)keep_cat);
            if (cat_idx == CB_ERR) cat_idx = 0;
            SendMessageA(app->qr_category_filter, CB_SETCURSEL, (WPARAM)cat_idx, 0);
        }
        set_update_quality_filters(app);
    }

    /* Refresh both Settings-tab tables. */
    set_update_categories_table(app);
    set_update_products_table(app);
}

/* ──── Product Management ─────────────────────────────────────────────────── */

/* All product mutations require Manager+. This is enforced both here (so the
   server-side path is correct even if the UI is wrong) and in the GUI button
   enable/disable logic. */
#define REQUIRE_MANAGER(app, msg) do { \
    if (!role_at_least((app)->user_role, "Manager")) { \
        show_error((app)->hwnd_main, msg); return; \
    } } while (0)

#define REQUIRE_ADMIN(app, msg) do { \
    if (!role_at_least((app)->user_role, "Admin")) { \
        show_error((app)->hwnd_main, msg); return; \
    } } while (0)

void set_update_products_table(AppState *app)
{
    if (!app->set_products_table) return;
    listview_clear(app->set_products_table);
    if (app->products_cache) {
        for (int i = 0; i < app->products_cache->count; i++) {
            listview_add_row(app->set_products_table, i, app->products_cache->items[i]);
        }
    }
}

void set_add_product(AppState *app)
{
    REQUIRE_MANAGER(app, "Only Managers or Admins can add products.");

    char name[MAX_NAME_LEN];
    GetWindowTextA(app->set_product_name, name, MAX_NAME_LEN);
    str_trim(name);

    if (str_empty(name)) {
        show_error(app->hwnd_main, "Please enter a product name.");
        return;
    }
    if (!validate_name(name)) {
        show_error(app->hwnd_main, "Invalid product name (alphanumeric, spaces, hyphens only).");
        return;
    }

    if (db_add_product(app->db, name)) {
        db_add_audit(app->db, 0, 0, "ADD_PRODUCT", app->current_user, name);
        SetWindowTextA(app->set_product_name, "");
        set_refresh_all_caches(app);
        set_update_products_table(app);
        show_info(app->hwnd_main, "Product added successfully.");
    } else {
        show_error(app->hwnd_main, "Failed to add product (may already exist).");
    }
}

/* Prompt for new text via a tiny modal — mirrors set_rename_stage's pattern.
   Returns true if user supplied non-empty text. Trims, validates as a name. */
static bool prompt_text(HWND parent, HINSTANCE inst, const char *title,
                        const char *prompt, const char *initial,
                        char *out, int out_len)
{
    int dw = dpi_scale(380), dh = dpi_scale(140);
    HWND dlg = CreateWindowExA(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
        MODAL_POPUP_CLASS, title,
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, dw, dh, parent, NULL, inst, NULL);
    if (!dlg) return false;
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    MoveWindow(dlg, (sw - dw) / 2, (sh - dh) / 2, dw, dh, TRUE);

    CreateWindowExA(0, "STATIC", prompt, WS_CHILD | WS_VISIBLE,
        dpi_scale(10), dpi_scale(10), dpi_scale(dw - 20), dpi_scale(20),
        dlg, NULL, NULL, NULL);
    HWND edit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", initial ? initial : "",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        dpi_scale(10), dpi_scale(34), dpi_scale(dw - 20), dpi_scale(24),
        dlg, NULL, NULL, NULL);
    SendMessageA(edit, EM_SETLIMITTEXT, MAX_NAME_LEN - 1, 0);
    SendMessageA(edit, EM_SETSEL, 0, -1);
    CreateWindowExA(0, "BUTTON", "OK",
        WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
        dpi_scale(dw - 190), dpi_scale(70), dpi_scale(80), dpi_scale(26),
        dlg, (HMENU)(intptr_t)IDOK, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Cancel",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(dw - 100), dpi_scale(70), dpi_scale(80), dpi_scale(26),
        dlg, (HMENU)(intptr_t)IDCANCEL, NULL, NULL);

    EnableWindow(parent, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    SetForegroundWindow(dlg);
    SetFocus(edit);

    bool ok = false;
    MSG m;
    while (GetMessage(&m, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;
        if (m.message == WM_APP) {
            int cmd = LOWORD(m.wParam);
            if (cmd == IDOK)     { ok = true; break; }
            if (cmd == IDCANCEL) { break; }
        }
        if (m.message == WM_KEYDOWN) {
            if (m.wParam == VK_RETURN) { ok = true; break; }
            if (m.wParam == VK_ESCAPE) break;
        }
        if (!IsDialogMessageA(dlg, &m)) {
            TranslateMessage(&m); DispatchMessageA(&m);
        }
    }
    if (ok) GetWindowTextA(edit, out, out_len);
    if (IsWindow(dlg)) DestroyWindow(dlg);
    EnableWindow(parent, TRUE);
    SetForegroundWindow(parent);
    if (ok) { str_trim(out); if (!*out) ok = false; }
    return ok;
}

void set_rename_product(AppState *app)
{
    REQUIRE_MANAGER(app, "Only Managers or Admins can rename products.");
    int sel = listview_get_selected(app->set_products_table);
    if (sel < 0) { show_info(app->hwnd_main, "Select a product to rename."); return; }

    char old_name[MAX_NAME_LEN] = "";
    listview_get_item_text(app->set_products_table, sel, 0, old_name, sizeof(old_name));
    int pid = db_get_product_id(app->db, old_name);
    if (pid <= 0) { show_error(app->hwnd_main, "Product not found."); return; }

    char new_name[MAX_NAME_LEN] = "";
    if (!prompt_text(app->hwnd_main, app->hInstance, "Rename Product",
                     "New product name:", old_name, new_name, sizeof(new_name)))
        return;
    if (!validate_name(new_name)) {
        show_error(app->hwnd_main, "Invalid name (alphanumeric, spaces, hyphens only).");
        return;
    }
    if (_stricmp(old_name, new_name) == 0) return;

    if (db_rename_product(app->db, pid, new_name)) {
        char detail[MAX_NAME_LEN * 2 + 8];
        snprintf(detail, sizeof(detail), "%s -> %s", old_name, new_name);
        db_add_audit(app->db, 0, 0, "RENAME_PRODUCT", app->current_user, detail);
        set_refresh_all_caches(app);
        set_update_products_table(app);
        show_info(app->hwnd_main, "Product renamed.");
    } else {
        show_error(app->hwnd_main, "Failed to rename (name may already exist).");
    }
}

void set_delete_product(AppState *app)
{
    REQUIRE_MANAGER(app, "Only Managers or Admins can delete products.");
    int sel = listview_get_selected(app->set_products_table);
    if (sel < 0) { show_info(app->hwnd_main, "Select a product to delete."); return; }

    char name[MAX_NAME_LEN] = "";
    listview_get_item_text(app->set_products_table, sel, 0, name, sizeof(name));
    int pid = db_get_product_id(app->db, name);
    if (pid <= 0) { show_error(app->hwnd_main, "Product not found."); return; }

    int usage = db_get_product_usage_count(app->db, pid);
    if (usage < 0) { show_error(app->hwnd_main, "Failed to check product usage."); return; }
    if (usage > 0) {
        char msg[256];
        snprintf(msg, sizeof(msg),
            "Cannot delete '%s' because it is referenced by %d defects, stages, or "
            "production records. Reassign or remove those records first.", name, usage);
        show_error(app->hwnd_main, msg);
        return;
    }

    char confirm_msg[256];
    snprintf(confirm_msg, sizeof(confirm_msg), "Delete product '%s'?", name);
    if (!show_confirm(app->hwnd_main, confirm_msg)) return;

    if (db_delete_product(app->db, pid)) {
        db_add_audit(app->db, 0, 0, "DELETE_PRODUCT", app->current_user, name);
        set_refresh_all_caches(app);
        set_update_products_table(app);
        show_info(app->hwnd_main, "Product deleted.");
    } else {
        show_error(app->hwnd_main, "Failed to delete product.");
    }
}

/* ──── Stage Management ───────────────────────────────────────────────────── */

void set_update_stages_table(AppState *app)
{
    listview_clear(app->set_stages_table);

    char product_name[MAX_NAME_LEN];
    combo_get_text(app->set_stage_product, product_name, sizeof(product_name));
    if (str_empty(product_name)) return;

    int pid = db_get_product_id(app->db, product_name);
    if (pid < 0) return;

    /* Fetch stages with full details */
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(app->db,
        "SELECT id, name, type, stage_order FROM Stages "
        "WHERE product_id = ? ORDER BY stage_order",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) return;
    sqlite3_bind_int(stmt, 1, pid);

    int row = 0;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *name = (const char *)sqlite3_column_text(stmt, 1);
        const char *type = (const char *)sqlite3_column_text(stmt, 2);
        int order = sqlite3_column_int(stmt, 3);
        if (!name) continue;

        int r = listview_add_row(app->set_stages_table, row, name);
        listview_set_item(app->set_stages_table, r, 1, type ? type : "");
        char order_str[16];
        snprintf(order_str, sizeof(order_str), "%d", order);
        listview_set_item(app->set_stages_table, r, 2, order_str);
        row++;
    }
    sqlite3_finalize(stmt);
}

void set_add_stage(AppState *app)
{
    REQUIRE_ADMIN(app, "Admin access required to manage stages.");
    char product_name[MAX_NAME_LEN], stage_name[MAX_NAME_LEN];
    char stage_type[32], order_str[16];

    combo_get_text(app->set_stage_product, product_name, sizeof(product_name));
    GetWindowTextA(app->set_stage_name, stage_name, MAX_NAME_LEN);
    combo_get_text(app->set_stage_type, stage_type, sizeof(stage_type));
    GetWindowTextA(app->set_stage_order, order_str, sizeof(order_str));

    str_trim(stage_name);
    str_trim(order_str);

    if (str_empty(product_name)) {
        show_error(app->hwnd_main, "Please select a product.");
        return;
    }
    if (str_empty(stage_name) || !validate_name(stage_name)) {
        show_error(app->hwnd_main, "Please enter a valid stage name.");
        return;
    }
    if (str_empty(stage_type)) {
        show_error(app->hwnd_main, "Please select a stage type.");
        return;
    }

    int pid = db_get_product_id(app->db, product_name);
    if (pid < 0) { show_error(app->hwnd_main, "Product not found."); return; }

    if (db_stage_name_exists(app->db, pid, stage_name)) {
        show_error(app->hwnd_main, "A stage with this name already exists for this product.");
        return;
    }

    int order = str_empty(order_str) ? db_get_max_stage_order(app->db, pid) + 1 : atoi(order_str);

    if (db_add_stage(app->db, pid, stage_name, stage_type, order)) {
        char detail[MAX_DETAIL_LEN];
        snprintf(detail, sizeof(detail), "Stage '%s' added to product '%s'", stage_name, product_name);
        db_add_audit(app->db, 0, 0, "ADD_STAGE", app->current_user, detail);
        SetWindowTextA(app->set_stage_name, "");
        SetWindowTextA(app->set_stage_order, "");
        set_update_stages_table(app);
        show_info(app->hwnd_main, "Stage added successfully.");
    } else {
        show_error(app->hwnd_main, "Failed to add stage.");
    }
}

/* Helper to get selected stage info from the stages table */
static bool get_selected_stage(AppState *app, int *out_stage_id, char *name, int name_len, int *out_order)
{
    int sel = listview_get_selected(app->set_stages_table);
    if (sel < 0) return false;

    char stage_name[MAX_NAME_LEN], order_str[16];
    listview_get_item_text(app->set_stages_table, sel, 0, stage_name, sizeof(stage_name));
    listview_get_item_text(app->set_stages_table, sel, 2, order_str, sizeof(order_str));

    char product_name[MAX_NAME_LEN];
    combo_get_text(app->set_stage_product, product_name, sizeof(product_name));
    int pid = db_get_product_id(app->db, product_name);
    if (pid < 0) return false;

    int sid = db_get_stage_id(app->db, stage_name, pid);
    if (sid < 0) return false;

    if (out_stage_id) *out_stage_id = sid;
    if (name) str_copy(name, stage_name, name_len);
    if (out_order) *out_order = atoi(order_str);
    return true;
}

void set_delete_stage(AppState *app)
{
    REQUIRE_ADMIN(app, "Admin access required to manage stages.");
    int stage_id, order;
    char name[MAX_NAME_LEN];
    if (!get_selected_stage(app, &stage_id, name, sizeof(name), &order)) {
        show_error(app->hwnd_main, "Please select a stage to delete.");
        return;
    }

    int usage = db_get_stage_usage_count(app->db, stage_id);
    if (usage > 0) {
        char msg[512];
        snprintf(msg, sizeof(msg),
                 "Stage '%s' is used by %d defect(s). Delete anyway?", name, usage);
        if (!show_confirm(app->hwnd_main, msg)) return;
    } else {
        char msg[512];
        snprintf(msg, sizeof(msg), "Delete stage '%s'?", name);
        if (!show_confirm(app->hwnd_main, msg)) return;
    }

    char product_name[MAX_NAME_LEN];
    combo_get_text(app->set_stage_product, product_name, sizeof(product_name));
    int pid = db_get_product_id(app->db, product_name);

    if (db_delete_stage(app->db, stage_id)) {
        db_shift_stages_up(app->db, pid, order);
        char detail[MAX_DETAIL_LEN];
        snprintf(detail, sizeof(detail), "Stage '%s' deleted from '%s'", name, product_name);
        db_add_audit(app->db, 0, stage_id, "DELETE_STAGE", app->current_user, detail);
        set_update_stages_table(app);
    }
}

void set_move_stage_up(AppState *app)
{
    REQUIRE_ADMIN(app, "Admin access required to manage stages.");
    int stage_id, order;
    if (!get_selected_stage(app, &stage_id, NULL, 0, &order)) {
        show_error(app->hwnd_main, "Please select a stage.");
        return;
    }
    if (order <= 1) return;

    char product_name[MAX_NAME_LEN];
    combo_get_text(app->set_stage_product, product_name, sizeof(product_name));
    int pid = db_get_product_id(app->db, product_name);

    /* Find the stage above */
    char above_name[MAX_NAME_LEN];
    if (db_stage_order_exists(app->db, pid, order - 1, above_name, sizeof(above_name))) {
        int above_id = db_get_stage_id(app->db, above_name, pid);
        if (above_id >= 0) {
            db_swap_stage_order(app->db, stage_id, order, above_id, order - 1);
            set_update_stages_table(app);
        }
    }
}

void set_move_stage_down(AppState *app)
{
    REQUIRE_ADMIN(app, "Admin access required to manage stages.");
    int stage_id, order;
    if (!get_selected_stage(app, &stage_id, NULL, 0, &order)) {
        show_error(app->hwnd_main, "Please select a stage.");
        return;
    }

    char product_name[MAX_NAME_LEN];
    combo_get_text(app->set_stage_product, product_name, sizeof(product_name));
    int pid = db_get_product_id(app->db, product_name);
    int max_order = db_get_max_stage_order(app->db, pid);
    if (order >= max_order) return;

    char below_name[MAX_NAME_LEN];
    if (db_stage_order_exists(app->db, pid, order + 1, below_name, sizeof(below_name))) {
        int below_id = db_get_stage_id(app->db, below_name, pid);
        if (below_id >= 0) {
            db_swap_stage_order(app->db, stage_id, order, below_id, order + 1);
            set_update_stages_table(app);
        }
    }
}

void set_rename_stage(AppState *app)
{
    REQUIRE_ADMIN(app, "Admin access required to manage stages.");
    int stage_id;
    char old_name[MAX_NAME_LEN];
    if (!get_selected_stage(app, &stage_id, old_name, sizeof(old_name), NULL)) {
        show_error(app->hwnd_main, "Please select a stage to rename.");
        return;
    }

    /* Use stage name edit field for the new name */
    char new_name[MAX_NAME_LEN];
    GetWindowTextA(app->set_stage_name, new_name, MAX_NAME_LEN);
    str_trim(new_name);

    if (str_empty(new_name) || !validate_name(new_name)) {
        show_error(app->hwnd_main, "Enter a valid new name in the Stage Name field.");
        return;
    }

    if (db_rename_stage(app->db, stage_id, new_name)) {
        char detail[MAX_DETAIL_LEN];
        snprintf(detail, sizeof(detail), "Stage renamed: '%s' -> '%s'", old_name, new_name);
        db_add_audit(app->db, 0, stage_id, "RENAME_STAGE", app->current_user, detail);
        SetWindowTextA(app->set_stage_name, "");
        set_update_stages_table(app);
    }
}

/* ──── Category Management ────────────────────────────────────────────────── */

void set_add_category(AppState *app)
{
    REQUIRE_MANAGER(app, "Only Managers or Admins can add categories.");

    char name[MAX_NAME_LEN];
    GetWindowTextA(app->set_category_name, name, MAX_NAME_LEN);
    str_trim(name);

    if (str_empty(name) || !validate_name(name)) {
        show_error(app->hwnd_main, "Please enter a valid category name.");
        return;
    }

    if (db_add_category(app->db, name)) {
        db_add_audit(app->db, 0, 0, "ADD_CATEGORY", app->current_user, name);
        SetWindowTextA(app->set_category_name, "");
        set_refresh_all_caches(app);
        set_update_categories_table(app);
        show_info(app->hwnd_main, "Category added successfully.");
    } else {
        show_error(app->hwnd_main, "Failed to add category (may already exist).");
    }
}

void set_update_categories_table(AppState *app)
{
    if (!app->set_categories_table) return;
    listview_clear(app->set_categories_table);

    if (app->categories_cache) {
        for (int i = 0; i < app->categories_cache->count; i++) {
            listview_add_row(app->set_categories_table, i, app->categories_cache->items[i]);
        }
    }
}

void set_rename_category(AppState *app)
{
    REQUIRE_MANAGER(app, "Only Managers or Admins can rename categories.");
    int sel = listview_get_selected(app->set_categories_table);
    if (sel < 0) { show_info(app->hwnd_main, "Select a category to rename."); return; }

    char old_name[MAX_NAME_LEN] = "";
    listview_get_item_text(app->set_categories_table, sel, 0, old_name, sizeof(old_name));
    int cid = db_get_category_id(app->db, old_name);
    if (cid <= 0) { show_error(app->hwnd_main, "Category not found."); return; }

    char new_name[MAX_NAME_LEN] = "";
    if (!prompt_text(app->hwnd_main, app->hInstance, "Rename Category",
                     "New category name:", old_name, new_name, sizeof(new_name)))
        return;
    if (!validate_name(new_name)) {
        show_error(app->hwnd_main, "Invalid name (alphanumeric, spaces, hyphens only).");
        return;
    }
    if (_stricmp(old_name, new_name) == 0) return;

    if (db_rename_category(app->db, cid, new_name)) {
        char detail[MAX_NAME_LEN * 2 + 8];
        snprintf(detail, sizeof(detail), "%s -> %s", old_name, new_name);
        db_add_audit(app->db, 0, 0, "RENAME_CATEGORY", app->current_user, detail);
        set_refresh_all_caches(app);
        show_info(app->hwnd_main, "Category renamed.");
    } else {
        show_error(app->hwnd_main, "Failed to rename (name may already exist).");
    }
}

void set_delete_category(AppState *app)
{
    REQUIRE_MANAGER(app, "Only Managers or Admins can delete categories.");
    int sel = listview_get_selected(app->set_categories_table);
    if (sel < 0) { show_info(app->hwnd_main, "Select a category to delete."); return; }

    char name[MAX_NAME_LEN] = "";
    listview_get_item_text(app->set_categories_table, sel, 0, name, sizeof(name));
    int cid = db_get_category_id(app->db, name);
    if (cid <= 0) { show_error(app->hwnd_main, "Category not found."); return; }

    int usage = db_get_category_usage_count(app->db, cid);
    if (usage < 0) { show_error(app->hwnd_main, "Failed to check category usage."); return; }
    if (usage > 0) {
        char msg[256];
        snprintf(msg, sizeof(msg),
            "Cannot delete '%s' because %d defects are still classified under it. "
            "Reassign those defects to another category first.", name, usage);
        show_error(app->hwnd_main, msg);
        return;
    }

    char confirm_msg[256];
    snprintf(confirm_msg, sizeof(confirm_msg), "Delete category '%s'?", name);
    if (!show_confirm(app->hwnd_main, confirm_msg)) return;

    if (db_delete_category(app->db, cid)) {
        db_add_audit(app->db, 0, 0, "DELETE_CATEGORY", app->current_user, name);
        set_refresh_all_caches(app);
        show_info(app->hwnd_main, "Category deleted.");
    } else {
        show_error(app->hwnd_main, "Failed to delete category.");
    }
}

/* ──── Status Management ──────────────────────────────────────────────────── */

void set_manage_statuses(AppState *app)
{
    if (!role_at_least(app->user_role, "Manager")) {
        show_error(app->hwnd_main, "Insufficient permissions.");
        return;
    }

    int dw = dpi_scale(420), dh = dpi_scale(280);
    HWND dlg = CreateWindowExA(WS_EX_DLGMODALFRAME,
        MODAL_POPUP_CLASS, "Manage Statuses",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, dw, dh,
        app->hwnd_main, NULL, app->hInstance, NULL);

    if (!dlg) {
        show_error(app->hwnd_main, "Failed to create manage statuses dialog.");
        return;
    }

    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    MoveWindow(dlg, (sw - dw) / 2, (sh - dh) / 2, dw, dh, TRUE);

    CreateWindowExA(0, "STATIC", "Current statuses:", WS_CHILD | WS_VISIBLE,
        dpi_scale(10), dpi_scale(10), dpi_scale(180), dpi_scale(20), dlg, NULL, NULL, NULL);

    HWND list = CreateWindowExA(WS_EX_CLIENTEDGE, "LISTBOX", NULL,
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY,
        dpi_scale(10), dpi_scale(35), dpi_scale(240), dpi_scale(120), dlg, (HMENU)(intptr_t)3000, NULL, NULL);

    if (app->statuses_cache) {
        for (int i = 0; i < app->statuses_cache->count; i++) {
            SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)app->statuses_cache->items[i]);
        }
    }

    CreateWindowExA(0, "STATIC", "Name:", WS_CHILD | WS_VISIBLE,
        dpi_scale(10), dpi_scale(165), dpi_scale(50), dpi_scale(20), dlg, NULL, NULL, NULL);
    HWND edit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        dpi_scale(60), dpi_scale(163), dpi_scale(190), dpi_scale(22), dlg, (HMENU)(intptr_t)3001, NULL, NULL);

    CreateWindowExA(0, "BUTTON", "Add",
        WS_CHILD | WS_VISIBLE, dpi_scale(270), dpi_scale(35), dpi_scale(120), dpi_scale(24), dlg, (HMENU)(intptr_t)3002, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Rename",
        WS_CHILD | WS_VISIBLE, dpi_scale(270), dpi_scale(65), dpi_scale(120), dpi_scale(24), dlg, (HMENU)(intptr_t)3003, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Delete",
        WS_CHILD | WS_VISIBLE, dpi_scale(270), dpi_scale(95), dpi_scale(120), dpi_scale(24), dlg, (HMENU)(intptr_t)3004, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Close",
        WS_CHILD | WS_VISIBLE, dpi_scale(270), dpi_scale(210), dpi_scale(120), dpi_scale(24), dlg, (HMENU)(intptr_t)IDCANCEL, NULL, NULL);
    CreateWindowExA(0, "STATIC", "Open / In Progress / Resolved / Scrapped cannot be renamed or deleted.",
        WS_CHILD | WS_VISIBLE, dpi_scale(10), dpi_scale(195), dpi_scale(250), dpi_scale(36), dlg, NULL, NULL, NULL);

    EnableWindow(app->hwnd_main, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    UpdateWindow(dlg);
    SetForegroundWindow(dlg);

    MSG m;
    while (GetMessage(&m, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;
        if (m.message == WM_APP) {
            int cmd = LOWORD(m.wParam);
            if (cmd == 3002) { /* Add */
                char name[MAX_NAME_LEN];
                GetWindowTextA(edit, name, MAX_NAME_LEN);
                str_trim(name);
                if (!str_empty(name) && validate_name(name)) {
                    db_add_status(app->db, name);
                    SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)name);
                    SetWindowTextA(edit, "");
                    set_refresh_all_caches(app);
                }
            } else if (cmd == 3003 || cmd == 3004) {
                int sel = (int)SendMessageA(list, LB_GETCURSEL, 0, 0);
                if (sel < 0) {
                    show_error(dlg, "Select a status first.");
                } else {
                    char old_name[MAX_NAME_LEN];
                    SendMessageA(list, LB_GETTEXT, (WPARAM)sel, (LPARAM)old_name);
                    if (cmd == 3003) {
                        char new_name[MAX_NAME_LEN];
                        GetWindowTextA(edit, new_name, MAX_NAME_LEN);
                        str_trim(new_name);
                        if (str_empty(new_name) || !validate_name(new_name)) {
                            show_error(dlg, "Enter a valid new name.");
                        } else if (!db_rename_status(app->db, old_name, new_name)) {
                            show_error(dlg, "Cannot rename that status (built-in, or name already exists).");
                        } else {
                            SendMessageA(list, LB_DELETESTRING, (WPARAM)sel, 0);
                            SendMessageA(list, LB_INSERTSTRING, (WPARAM)sel, (LPARAM)new_name);
                            SendMessageA(list, LB_SETCURSEL, (WPARAM)sel, 0);
                            set_refresh_all_caches(app);
                        }
                    } else {
                        if (db_status_is_builtin(old_name)) {
                            show_error(dlg, "Built-in statuses cannot be deleted.");
                        } else if (db_get_status_usage_count(app->db, old_name) > 0) {
                            show_error(dlg, "That status is in use by one or more defects.");
                        } else if (show_confirm(dlg, "Delete this status?")) {
                            if (db_delete_status(app->db, old_name)) {
                                SendMessageA(list, LB_DELETESTRING, (WPARAM)sel, 0);
                                set_refresh_all_caches(app);
                            } else {
                                show_error(dlg, "Failed to delete status.");
                            }
                        }
                    }
                }
            } else if (cmd == IDCANCEL) {
                break;
            }
        }
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) break;
        if (!IsDialogMessageA(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }
    if (IsWindow(dlg)) DestroyWindow(dlg);
    EnableWindow(app->hwnd_main, TRUE);
    SetForegroundWindow(app->hwnd_main);
}

/* ──── User Management ────────────────────────────────────────────────────── */

struct UserListCtx {
    HWND listview;
    int row;
};

static void user_list_callback(const char *initials, const char *role, void *ctx)
{
    struct UserListCtx *c = (struct UserListCtx *)ctx;
    int r = listview_add_row(c->listview, c->row, initials);
    listview_set_item(c->listview, r, 1, role);
    c->row++;
}

/* Helper: show a dialog to enter a new password, returns true if user confirmed */
static bool show_set_password_dialog(HWND parent, char *pw_out, int pw_out_len)
{
    int dw = dpi_scale(350), dh = dpi_scale(200);
    HWND dlg = CreateWindowExA(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
        MODAL_POPUP_CLASS, "Set Password",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, dw, dh,
        parent, NULL, NULL, NULL);
    if (!dlg) return false;

    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    MoveWindow(dlg, (sw - dw) / 2, (sh - dh) / 2, dw, dh, TRUE);

    CreateWindowExA(0, "STATIC", "New Password:", WS_CHILD | WS_VISIBLE,
        dpi_scale(10), dpi_scale(15), dpi_scale(100), dpi_scale(20), dlg, NULL, NULL, NULL);
    HWND edit_pw = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_PASSWORD | WS_TABSTOP,
        dpi_scale(115), dpi_scale(13), dpi_scale(210), dpi_scale(22), dlg, (HMENU)(intptr_t)3010, NULL, NULL);

    CreateWindowExA(0, "STATIC", "Confirm Password:", WS_CHILD | WS_VISIBLE,
        dpi_scale(10), dpi_scale(45), dpi_scale(105), dpi_scale(20), dlg, NULL, NULL, NULL);
    HWND edit_pw2 = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_PASSWORD | WS_TABSTOP,
        dpi_scale(115), dpi_scale(43), dpi_scale(210), dpi_scale(22), dlg, (HMENU)(intptr_t)3011, NULL, NULL);

    CreateWindowExA(0, "STATIC",
        "Leave blank to remove password.",
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        dpi_scale(10), dpi_scale(75), dpi_scale(315), dpi_scale(20), dlg, NULL, NULL, NULL);

    CreateWindowExA(0, "BUTTON", "OK",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
        dpi_scale(160), dpi_scale(105), dpi_scale(80), dpi_scale(28), dlg, (HMENU)(intptr_t)3012, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Cancel",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        dpi_scale(250), dpi_scale(105), dpi_scale(80), dpi_scale(28), dlg, (HMENU)(intptr_t)IDCANCEL, NULL, NULL);

    SendMessageA(edit_pw, EM_SETLIMITTEXT, MAX_PASSWORD_LEN - 1, 0);
    SendMessageA(edit_pw2, EM_SETLIMITTEXT, MAX_PASSWORD_LEN - 1, 0);

    EnableWindow(parent, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    SetFocus(edit_pw);

    bool result = false;
    MSG m;
    while (GetMessage(&m, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;
        if (m.message == WM_APP) {
            int cmd = LOWORD(m.wParam);
            if (cmd == 3012) { /* OK */
                char pw1[MAX_PASSWORD_LEN], pw2[MAX_PASSWORD_LEN];
                GetWindowTextA(edit_pw, pw1, MAX_PASSWORD_LEN);
                GetWindowTextA(edit_pw2, pw2, MAX_PASSWORD_LEN);
                if (strcmp(pw1, pw2) != 0) {
                    show_error(dlg, "Passwords do not match.");
                } else {
                    str_copy(pw_out, pw1, pw_out_len);
                    SecureZeroMemory(pw1, sizeof(pw1));
                    SecureZeroMemory(pw2, sizeof(pw2));
                    result = true;
                    break;
                }
                SecureZeroMemory(pw1, sizeof(pw1));
                SecureZeroMemory(pw2, sizeof(pw2));
            }
            else if (cmd == IDCANCEL) break;
        }
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) break;
        if (!IsDialogMessageA(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }
    if (IsWindow(dlg)) DestroyWindow(dlg);
    EnableWindow(parent, TRUE);
    SetForegroundWindow(parent);
    return result;
}

void set_manage_users(AppState *app)
{
    if (!role_at_least(app->user_role, "Admin")) {
        show_error(app->hwnd_main, "Admin access required.");
        return;
    }

    int dw = dpi_scale(500), dh = dpi_scale(430);
    HWND dlg = CreateWindowExA(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
        MODAL_POPUP_CLASS, "Manage Users",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, dw, dh,
        app->hwnd_main, NULL, app->hInstance, NULL);

    if (!dlg) {
        show_error(app->hwnd_main, "Failed to create manage users dialog.");
        return;
    }

    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    MoveWindow(dlg, (sw - dw) / 2, (sh - dh) / 2, dw, dh, TRUE);

    HWND lv = create_listview(dlg, 10, 10, 470, 200, 3000);
    listview_add_column(lv, 0, "Initials", 120);
    listview_add_column(lv, 1, "Role", 120);
    listview_add_column(lv, 2, "Password", 100);

    struct UserListCtx ctx = { lv, 0 };
    db_fetch_users(app->db, user_list_callback, &ctx);

    /* Show password status in the third column */
    for (int i = 0; i < listview_get_count(lv); i++) {
        char ini[MAX_INITIALS_LEN];
        listview_get_item_text(lv, i, 0, ini, sizeof(ini));
        listview_set_item(lv, i, 2, db_user_has_password(app->db, ini) ? "Set" : "None");
    }

    /* Add user section */
    CreateWindowExA(0, "STATIC", "Initials:", WS_CHILD | WS_VISIBLE,
        dpi_scale(10), dpi_scale(220), dpi_scale(60), dpi_scale(20), dlg, NULL, NULL, NULL);
    HWND edit_ini = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_UPPERCASE,
        dpi_scale(75), dpi_scale(218), dpi_scale(80), dpi_scale(22), dlg, (HMENU)(intptr_t)3001, NULL, NULL);

    CreateWindowExA(0, "STATIC", "Role:", WS_CHILD | WS_VISIBLE,
        dpi_scale(165), dpi_scale(220), dpi_scale(40), dpi_scale(20), dlg, NULL, NULL, NULL);
    HWND combo_role = CreateWindowExA(0, "COMBOBOX", NULL,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        dpi_scale(210), dpi_scale(218), dpi_scale(120), dpi_scale(200), dlg, (HMENU)(intptr_t)3002, NULL, NULL);
    combo_populate(combo_role, ROLE_NAMES, ROLE_COUNT);
    SendMessageA(combo_role, CB_SETCURSEL, 0, 0);

    CreateWindowExA(0, "BUTTON", "Add User",
        WS_CHILD | WS_VISIBLE, dpi_scale(340), dpi_scale(217), dpi_scale(90), dpi_scale(24), dlg, (HMENU)(intptr_t)3003, NULL, NULL);

    /* Change role / delete */
    CreateWindowExA(0, "BUTTON", "Change Role",
        WS_CHILD | WS_VISIBLE, dpi_scale(10), dpi_scale(255), dpi_scale(100), dpi_scale(24), dlg, (HMENU)(intptr_t)3004, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Delete User",
        WS_CHILD | WS_VISIBLE, dpi_scale(120), dpi_scale(255), dpi_scale(100), dpi_scale(24), dlg, (HMENU)(intptr_t)3005, NULL, NULL);

    /* Password management */
    CreateWindowExA(0, "BUTTON", "Set Password",
        WS_CHILD | WS_VISIBLE, dpi_scale(10), dpi_scale(290), dpi_scale(110), dpi_scale(24), dlg, (HMENU)(intptr_t)3006, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Clear Password",
        WS_CHILD | WS_VISIBLE, dpi_scale(130), dpi_scale(290), dpi_scale(110), dpi_scale(24), dlg, (HMENU)(intptr_t)3007, NULL, NULL);

    CreateWindowExA(0, "BUTTON", "Close",
        WS_CHILD | WS_VISIBLE, dpi_scale(390), dpi_scale(360), dpi_scale(80), dpi_scale(28), dlg, (HMENU)(intptr_t)IDCANCEL, NULL, NULL);

    EnableWindow(app->hwnd_main, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    UpdateWindow(dlg);
    SetForegroundWindow(dlg);

    /* Helper macro to refresh the listview with password status */
    #define REFRESH_USER_LIST() do { \
        listview_clear(lv); \
        ctx.row = 0; \
        db_fetch_users(app->db, user_list_callback, &ctx); \
        for (int _i = 0; _i < listview_get_count(lv); _i++) { \
            char _ini[MAX_INITIALS_LEN]; \
            listview_get_item_text(lv, _i, 0, _ini, sizeof(_ini)); \
            listview_set_item(lv, _i, 2, db_user_has_password(app->db, _ini) ? "Set" : "None"); \
        } \
    } while(0)

    MSG m;
    while (GetMessage(&m, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;
        if (m.message == WM_APP) {
            int cmd = LOWORD(m.wParam);
            if (cmd == 3003) { /* Add User */
                char ini[MAX_INITIALS_LEN], role[32];
                GetWindowTextA(edit_ini, ini, MAX_INITIALS_LEN);
                combo_get_text(combo_role, role, sizeof(role));
                str_trim(ini);
                str_upper(ini);
                if (!validate_initials(ini)) {
                    show_error(dlg, "Enter valid initials (2-5 alphanumeric characters).");
                } else if (str_empty(role)) {
                    show_error(dlg, "Select a role.");
                } else {
                    db_create_user(app->db, ini, role);
                    REFRESH_USER_LIST();
                    SetWindowTextA(edit_ini, "");
                    db_add_audit(app->db, 0, 0, "ADD_USER", app->current_user, ini);
                }
            }
            else if (cmd == 3004) { /* Change Role */
                int sel = listview_get_selected(lv);
                if (sel >= 0) {
                    char ini[MAX_INITIALS_LEN], role[32];
                    listview_get_item_text(lv, sel, 0, ini, sizeof(ini));
                    combo_get_text(combo_role, role, sizeof(role));
                    if (!str_empty(role)) {
                        db_update_user_role(app->db, ini, role);
                        REFRESH_USER_LIST();
                        db_add_audit(app->db, 0, 0, "CHANGE_ROLE", app->current_user, ini);
                    }
                } else {
                    show_error(dlg, "Select a user first.");
                }
            }
            else if (cmd == 3005) { /* Delete User */
                int sel = listview_get_selected(lv);
                if (sel >= 0) {
                    char ini[MAX_INITIALS_LEN];
                    listview_get_item_text(lv, sel, 0, ini, sizeof(ini));
                    if (_stricmp(ini, app->current_user) == 0) {
                        show_error(dlg, "Cannot delete yourself.");
                    } else if (show_confirm(dlg, "Delete this user?")) {
                        db_delete_user(app->db, ini);
                        REFRESH_USER_LIST();
                        db_add_audit(app->db, 0, 0, "DELETE_USER", app->current_user, ini);
                    }
                } else {
                    show_error(dlg, "Select a user first.");
                }
            }
            else if (cmd == 3006) { /* Set Password */
                int sel = listview_get_selected(lv);
                if (sel >= 0) {
                    char ini[MAX_INITIALS_LEN];
                    listview_get_item_text(lv, sel, 0, ini, sizeof(ini));
                    char pw[MAX_PASSWORD_LEN] = {0};
                    if (show_set_password_dialog(dlg, pw, sizeof(pw))) {
                        if (pw[0] == '\0') {
                            db_clear_password(app->db, ini);
                            show_info(dlg, "Password cleared.");
                            db_add_audit(app->db, 0, 0, "CLEAR_PASSWORD", app->current_user, ini);
                        } else {
                            if (db_set_password(app->db, ini, pw)) {
                                show_info(dlg, "Password set successfully.");
                                db_add_audit(app->db, 0, 0, "SET_PASSWORD", app->current_user, ini);
                            } else {
                                show_error(dlg, "Failed to set password.");
                            }
                        }
                        SecureZeroMemory(pw, sizeof(pw));
                        REFRESH_USER_LIST();
                    }
                } else {
                    show_error(dlg, "Select a user first.");
                }
            }
            else if (cmd == 3007) { /* Clear Password */
                int sel = listview_get_selected(lv);
                if (sel >= 0) {
                    char ini[MAX_INITIALS_LEN];
                    listview_get_item_text(lv, sel, 0, ini, sizeof(ini));
                    if (!db_user_has_password(app->db, ini)) {
                        show_info(dlg, "This user has no password set.");
                    } else if (show_confirm(dlg, "Remove password for this user?")) {
                        db_clear_password(app->db, ini);
                        REFRESH_USER_LIST();
                        db_add_audit(app->db, 0, 0, "CLEAR_PASSWORD", app->current_user, ini);
                    }
                } else {
                    show_error(dlg, "Select a user first.");
                }
            }
            else if (cmd == IDCANCEL) break;
        }
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) break;
        if (!IsDialogMessageA(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }
    #undef REFRESH_USER_LIST
    if (IsWindow(dlg)) DestroyWindow(dlg);
    EnableWindow(app->hwnd_main, TRUE);
    SetForegroundWindow(app->hwnd_main);
}

/* ──── Production Run Management ──────────────────────────────────────────── */

void set_manage_production_runs(AppState *app)
{
    if (!role_at_least(app->user_role, "Manager")) {
        show_error(app->hwnd_main, "Insufficient permissions.");
        return;
    }

    int dw = dpi_scale(600), dh = dpi_scale(450);
    HWND dlg = CreateWindowExA(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
        MODAL_POPUP_CLASS, "Production Runs",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, dw, dh,
        app->hwnd_main, NULL, app->hInstance, NULL);

    if (!dlg) {
        show_error(app->hwnd_main, "Failed to create production runs dialog.");
        return;
    }

    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    MoveWindow(dlg, (sw - dw) / 2, (sh - dh) / 2, dw, dh, TRUE);

    /* List of production records */
    HWND lv = create_listview(dlg, 10, 10, 570, 200, 3000);
    listview_add_column(lv, 0, "Run", 100);
    listview_add_column(lv, 1, "Product", 120);
    listview_add_column(lv, 2, "Units", 60);
    listview_add_column(lv, 3, "Date", 130);
    listview_add_column(lv, 4, "Status", 70);

    ProductionRecord *records = NULL;
    int rec_count = db_fetch_production_records(app->db, &records);
    for (int i = 0; i < rec_count; i++) {
        int r = listview_add_row(lv, i, records[i].run_number);
        listview_set_item(lv, r, 1, records[i].product_name);
        char units[16];
        snprintf(units, sizeof(units), "%d", records[i].units_produced);
        listview_set_item(lv, r, 2, units);
        listview_set_item(lv, r, 3, records[i].production_date);
        listview_set_item(lv, r, 4, records[i].status);
        LVITEMA li;
        memset(&li, 0, sizeof(li));
        li.mask = LVIF_PARAM;
        li.iItem = r;
        li.lParam = (LPARAM)records[i].id;
        SendMessageA(lv, LVM_SETITEM, 0, (LPARAM)&li);
    }
    if (records) free(records);

    /* Add new record */
    CreateWindowExA(0, "STATIC", "Product:", WS_CHILD | WS_VISIBLE,
        dpi_scale(10), dpi_scale(225), dpi_scale(55), dpi_scale(20), dlg, NULL, NULL, NULL);
    HWND combo_prod = create_combo(dlg, 70, 223, 150, 200, 3001);
    gui_populate_products(app, combo_prod, false, false);

    CreateWindowExA(0, "STATIC", "Run:", WS_CHILD | WS_VISIBLE,
        dpi_scale(230), dpi_scale(225), dpi_scale(40), dpi_scale(20), dlg, NULL, NULL, NULL);
    HWND edit_run = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        dpi_scale(275), dpi_scale(223), dpi_scale(100), dpi_scale(22), dlg, (HMENU)(intptr_t)3002, NULL, NULL);

    CreateWindowExA(0, "STATIC", "Units:", WS_CHILD | WS_VISIBLE,
        dpi_scale(385), dpi_scale(225), dpi_scale(40), dpi_scale(20), dlg, NULL, NULL, NULL);
    HWND edit_units = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_NUMBER,
        dpi_scale(430), dpi_scale(223), dpi_scale(60), dpi_scale(22), dlg, (HMENU)(intptr_t)3003, NULL, NULL);

    CreateWindowExA(0, "BUTTON", "Add / Update",
        WS_CHILD | WS_VISIBLE, dpi_scale(500), dpi_scale(222), dpi_scale(90), dpi_scale(24), dlg, (HMENU)(intptr_t)3004, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Close Run",
        WS_CHILD | WS_VISIBLE, dpi_scale(10), dpi_scale(260), dpi_scale(90), dpi_scale(24), dlg, (HMENU)(intptr_t)3005, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Edit Units",
        WS_CHILD | WS_VISIBLE, dpi_scale(110), dpi_scale(260), dpi_scale(90), dpi_scale(24), dlg, (HMENU)(intptr_t)3006, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Close",
        WS_CHILD | WS_VISIBLE, dpi_scale(500), dpi_scale(380), dpi_scale(80), dpi_scale(28), dlg, (HMENU)(intptr_t)IDCANCEL, NULL, NULL);

    EnableWindow(app->hwnd_main, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    UpdateWindow(dlg);
    SetForegroundWindow(dlg);

    MSG m;
    while (GetMessage(&m, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;
        if (m.message == WM_APP) {
            int cmd = LOWORD(m.wParam);
            if (cmd == 3004) { /* Add / Update Run */
                char prod[MAX_NAME_LEN], run[MAX_RUN_LEN], units_str[16];
                combo_get_text(combo_prod, prod, sizeof(prod));
                GetWindowTextA(edit_run, run, sizeof(run));
                GetWindowTextA(edit_units, units_str, sizeof(units_str));
                str_trim(run);
                int units = atoi(units_str);
                if (str_empty(prod) || str_empty(run) || units <= 0) {
                    show_error(dlg, "Please fill in product, run number, and units.");
                } else {
                    int pid = db_get_product_id(app->db, prod);
                    int existed = db_find_production_id(app->db, pid, pid > 0 ? NULL : prod, run);
                    db_add_production_record(app->db, pid, pid > 0 ? NULL : prod, run, units);

                    listview_clear(lv);
                    ProductionRecord *recs = NULL;
                    int cnt = db_fetch_production_records(app->db, &recs);
                    for (int i = 0; i < cnt; i++) {
                        int r = listview_add_row(lv, i, recs[i].run_number);
                        listview_set_item(lv, r, 1, recs[i].product_name);
                        char u[16]; snprintf(u, sizeof(u), "%d", recs[i].units_produced);
                        listview_set_item(lv, r, 2, u);
                        listview_set_item(lv, r, 3, recs[i].production_date);
                        listview_set_item(lv, r, 4, recs[i].status);
                        LVITEMA li;
                        memset(&li, 0, sizeof(li));
                        li.mask = LVIF_PARAM;
                        li.iItem = r;
                        li.lParam = (LPARAM)recs[i].id;
                        SendMessageA(lv, LVM_SETITEM, 0, (LPARAM)&li);
                    }
                    if (recs) free(recs);
                    SetWindowTextA(edit_run, "");
                    SetWindowTextA(edit_units, "");
                    show_info(dlg, existed > 0
                        ? "That run already existed — units were updated."
                        : "Production run added.");
                }
            }
            else if (cmd == 3005 || cmd == 3006) { /* Close Run / Edit Units */
                int sel = listview_get_selected(lv);
                if (sel < 0) {
                    show_error(dlg, "Select a production run first.");
                } else {
                    LVITEMA li;
                    memset(&li, 0, sizeof(li));
                    li.mask = LVIF_PARAM;
                    li.iItem = sel;
                    SendMessageA(lv, LVM_GETITEM, 0, (LPARAM)&li);
                    int rec_id = (int)li.lParam;
                    if (cmd == 3005) {
                        char status[16];
                        listview_get_item_text(lv, sel, 4, status, sizeof(status));
                        if (_stricmp(status, "Closed") == 0) {
                            show_info(dlg, "This run is already closed.");
                        } else if (db_close_production_run(app->db, rec_id)) {
                            listview_set_item(lv, sel, 4, "Closed");
                        } else {
                            show_error(dlg, "Failed to close that run.");
                        }
                    } else {
                        char units_str[16];
                        GetWindowTextA(edit_units, units_str, sizeof(units_str));
                        int units = atoi(units_str);
                        if (units <= 0) {
                            show_error(dlg, "Enter the new unit count, then click Edit Units.");
                        } else if (db_update_production_units(app->db, rec_id, units)) {
                            char u[16];
                            snprintf(u, sizeof(u), "%d", units);
                            listview_set_item(lv, sel, 2, u);
                            SetWindowTextA(edit_units, "");
                        } else {
                            show_error(dlg, "Failed to update units.");
                        }
                    }
                }
            }
            else if (cmd == IDCANCEL) break;
        }
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) break;
        if (!IsDialogMessageA(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }
    if (IsWindow(dlg)) DestroyWindow(dlg);
    EnableWindow(app->hwnd_main, TRUE);
    SetForegroundWindow(app->hwnd_main);
}

/* ──── Bulk CSV Import date helpers (A1–A7) ───────────────────────────────── */

/* Light calendar check — reject impossible months/days. */
static bool imp_ymd_plausible(int y, int m, int d)
{
    if (y < 1970 || y > 2100) return false;
    if (m < 1 || m > 12) return false;
    if (d < 1 || d > 31) return false;
    static const int mdays[] = { 0, 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (d > mdays[m]) return false;
    if (m == 2 && d == 29) {
        bool leap = (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
        if (!leap) return false;
    }
    return true;
}

/* Parse CSV/dialog date into "YYYY-MM-DD HH:MM:SS". Returns false if invalid. */
static bool parse_import_date(const char *in, char *out, int out_len)
{
    if (!in || !out || out_len < 20) return false;
    char buf[64];
    str_copy(buf, in, sizeof(buf));
    str_trim(buf);
    if (!buf[0]) return false;

    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    /* Full timestamp first */
    if (sscanf(buf, "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &s) == 6) {
        if (!imp_ymd_plausible(y, mo, d)) return false;
        if (h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s > 59) return false;
        snprintf(out, out_len, "%04d-%02d-%02d %02d:%02d:%02d", y, mo, d, h, mi, s);
        return true;
    }
    /* ISO date-only → local midnight */
    if (sscanf(buf, "%d-%d-%d", &y, &mo, &d) == 3) {
        /* Reject if extra non-space junk after date (e.g. "2024-01-01x") */
        const char *p = buf;
        while (*p && (*p == '-' || (*p >= '0' && *p <= '9'))) p++;
        while (*p == ' ' || *p == '\t') p++;
        if (*p) return false;
        if (!imp_ymd_plausible(y, mo, d)) return false;
        snprintf(out, out_len, "%04d-%02d-%02d 00:00:00", y, mo, d);
        return true;
    }
    /* US floor sheets: M/D/YYYY or MM/DD/YYYY */
    if (sscanf(buf, "%d/%d/%d", &mo, &d, &y) == 3) {
        const char *p = buf;
        while (*p && (*p == '/' || (*p >= '0' && *p <= '9'))) p++;
        while (*p == ' ' || *p == '\t') p++;
        if (*p) return false;
        if (!imp_ymd_plausible(y, mo, d)) return false;
        snprintf(out, out_len, "%04d-%02d-%02d 00:00:00", y, mo, d);
        return true;
    }
    return false;
}

/*
 * Dialog-before-file: pick default Created date for rows without a CSV date.
 * Returns false on Cancel. batch_ts is "YYYY-MM-DD HH:MM:SS" (selected day 00:00:00
 * or wall-clock when "Use current date and time").
 */
static bool prompt_import_date(HWND parent, HINSTANCE inst, char *batch_ts, int batch_ts_len)
{
    if (!batch_ts || batch_ts_len < 20) return false;

    int dw = dpi_scale(400), dh = dpi_scale(270);
    HWND dlg = CreateWindowExA(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
        MODAL_POPUP_CLASS, "Import date",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, dw, dh, parent, NULL, inst, NULL);
    if (!dlg) return false;
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    MoveWindow(dlg, (sw - dw) / 2, (sh - dh) / 2, dw, dh, TRUE);

    CreateWindowExA(0, "STATIC",
        "This date is stored as the defect Created date. It is used by Analyze date filters.",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(12), dpi_scale(10), dpi_scale(dw - 24), dpi_scale(36),
        dlg, NULL, NULL, NULL);

    CreateWindowExA(0, "STATIC", "Default date for this import:",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(12), dpi_scale(52), dpi_scale(dw - 24), dpi_scale(18),
        dlg, NULL, NULL, NULL);

    HWND dtp = CreateWindowExA(0, DATETIMEPICK_CLASSA, "",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | DTS_SHORTDATEFORMAT,
        dpi_scale(12), dpi_scale(74), dpi_scale(160), dpi_scale(24),
        dlg, (HMENU)(intptr_t)IDC_IMP_DATE_DTP, inst, NULL);

    HWND radio_sel = CreateWindowExA(0, "BUTTON", "Use selected date",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTORADIOBUTTON | WS_GROUP,
        dpi_scale(12), dpi_scale(110), dpi_scale(dw - 24), dpi_scale(20),
        dlg, (HMENU)(intptr_t)IDC_IMP_DATE_RADIO_SELECTED, inst, NULL);
    CreateWindowExA(0, "BUTTON", "Use current date and time",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTORADIOBUTTON,
        dpi_scale(12), dpi_scale(132), dpi_scale(dw - 24), dpi_scale(20),
        dlg, (HMENU)(intptr_t)IDC_IMP_DATE_RADIO_NOW, inst, NULL);
    SendMessageA(radio_sel, BM_SETCHECK, BST_CHECKED, 0);

    CreateWindowExA(0, "STATIC",
        "Rows may override with a \"date\" or \"created_at\" column in the CSV.\r\n"
        "Last Updated is always set to the time of import.",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(12), dpi_scale(158), dpi_scale(dw - 24), dpi_scale(36),
        dlg, NULL, NULL, NULL);

    CreateWindowExA(0, "BUTTON", "Cancel",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        dpi_scale(dw - 190), dpi_scale(210), dpi_scale(80), dpi_scale(26),
        dlg, (HMENU)(intptr_t)IDCANCEL, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Continue...",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
        dpi_scale(dw - 100), dpi_scale(210), dpi_scale(88), dpi_scale(26),
        dlg, (HMENU)(intptr_t)IDOK, NULL, NULL);

    EnableWindow(parent, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    SetForegroundWindow(dlg);
    if (dtp) SetFocus(dtp);

    bool ok = false;
    bool use_now = false;
    MSG m;
    while (GetMessage(&m, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;
        if (m.message == WM_APP) {
            int cmd = LOWORD(m.wParam);
            if (cmd == IDC_IMP_DATE_RADIO_SELECTED) {
                use_now = false;
                if (dtp) EnableWindow(dtp, TRUE);
            } else if (cmd == IDC_IMP_DATE_RADIO_NOW) {
                use_now = true;
                if (dtp) EnableWindow(dtp, FALSE);
            } else if (cmd == IDOK || cmd == IDC_IMP_DATE_CONTINUE) {
                ok = true;
                break;
            } else if (cmd == IDCANCEL || cmd == IDC_IMP_DATE_CANCEL) {
                break;
            }
        }
        if (m.message == WM_KEYDOWN) {
            if (m.wParam == VK_RETURN) { ok = true; break; }
            if (m.wParam == VK_ESCAPE) break;
        }
        if (!IsDialogMessageA(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }

    if (ok) {
        /* Re-read radio state in case Enter pressed without WM_APP for radio */
        if (IsDlgButtonChecked(dlg, IDC_IMP_DATE_RADIO_NOW) == BST_CHECKED)
            use_now = true;
        if (use_now) {
            get_current_timestamp(batch_ts, batch_ts_len);
        } else {
            SYSTEMTIME st;
            if (!dtp || SendMessageA(dtp, DTM_GETSYSTEMTIME, 0, (LPARAM)&st) != GDT_VALID) {
                show_error(parent, "Please select a valid import date.");
                ok = false;
            } else {
                snprintf(batch_ts, batch_ts_len, "%04d-%02d-%02d 00:00:00",
                         st.wYear, st.wMonth, st.wDay);
            }
        }
    }

    if (IsWindow(dlg)) DestroyWindow(dlg);
    EnableWindow(parent, TRUE);
    SetForegroundWindow(parent);
    return ok;
}

/* ──── Bulk CSV Import ────────────────────────────────────────────────────── */

/* G-IMP-02: ring of operator-facing error lines for MessageBox. */
#define IMPORT_ERR_SHOW_MAX  15
#define IMPORT_ERR_LINE_LEN  96

static void import_err_push(char err_detail[][IMPORT_ERR_LINE_LEN], int *err_stored,
                            int line_no, const char *reason)
{
    if (!err_detail || !err_stored || !reason) return;
    if (*err_stored >= IMPORT_ERR_SHOW_MAX) return;
    snprintf(err_detail[*err_stored], IMPORT_ERR_LINE_LEN, "  L%d: %s", line_no, reason);
    (*err_stored)++;
}

typedef struct ImpSeen {
    char serial[MAX_SERIAL_LEN];
    char day[16];
    char *comment;
    struct ImpSeen *next;
} ImpSeen;

static bool imp_seen_has(const ImpSeen *head, const char *serial, const char *day,
                         const char *comment)
{
    for (const ImpSeen *n = head; n; n = n->next) {
        if (_stricmp(n->serial, serial) == 0 && strcmp(n->day, day) == 0 &&
            strcmp(n->comment ? n->comment : "", comment ? comment : "") == 0)
            return true;
    }
    return false;
}

static void imp_seen_add(ImpSeen **head, const char *serial, const char *day,
                         const char *comment)
{
    ImpSeen *n = (ImpSeen *)calloc(1, sizeof(ImpSeen));
    if (!n) return;
    str_copy(n->serial, serial, sizeof(n->serial));
    str_copy(n->day, day, sizeof(n->day));
    n->comment = _strdup(comment ? comment : "");
    n->next = *head;
    *head = n;
}

static void imp_seen_free(ImpSeen *head)
{
    while (head) {
        ImpSeen *next = head->next;
        free(head->comment);
        free(head);
        head = next;
    }
}

/* Optional 11th column. Blank is fine. Does not write the Components table;
   the insert path remembers the first spelling after this check passes. */
static bool import_component_ok(char fields[][MAX_COMMENT_LEN], int nfields,
                                DefectEntry *entry, char *reason, int reason_len)
{
    char display[MAX_COMPONENT_LEN];
    char key[MAX_COMPONENT_LEN];
    if (entry) entry->component[0] = '\0';
    if (nfields <= 10 || !fields[10][0]) return true;
    if (!component_canonicalize(fields[10], display, (int)sizeof(display),
                                key, (int)sizeof(key))) {
        if (reason && reason_len > 0)
            snprintf(reason, (size_t)reason_len, "invalid component \"%.40s\"", fields[10]);
        return false;
    }
    if (entry && display[0])
        str_copy(entry->component, display, MAX_COMPONENT_LEN);
    return true;
}

/* Optional 12th column. Blank is fine. Does not write the PartNumbers table. */
static bool import_part_ok(char fields[][MAX_COMMENT_LEN], int nfields,
                           DefectEntry *entry, char *reason, int reason_len)
{
    char display[MAX_PART_NUMBER_LEN];
    char key[MAX_PART_NUMBER_LEN];
    if (entry) entry->part_number[0] = '\0';
    if (nfields <= 11 || !fields[11][0]) return true;
    if (!component_canonicalize(fields[11], display, (int)sizeof(display),
                                key, (int)sizeof(key))) {
        if (reason && reason_len > 0)
            snprintf(reason, (size_t)reason_len, "invalid part number \"%.40s\"", fields[11]);
        return false;
    }
    if (entry && display[0])
        str_copy(entry->part_number, display, MAX_PART_NUMBER_LEN);
    return true;
}

/* 0 = blank/# line, -1 = error (reason set), 1 = ready to insert.
   comment_buf is the text that will be stored, including an initials remap note. */
static int import_prepare(AppState *app, char fields[][MAX_COMMENT_LEN], int nfields,
                          const char *batch_ts, DefectEntry *entry,
                          char *comment_buf, int comment_len,
                          char *reason, int reason_len, bool *remapped)
{
    if (remapped) *remapped = false;
    if (comment_buf && comment_len > 0) comment_buf[0] = '\0';
    if (reason && reason_len > 0) reason[0] = '\0';
    if (!entry) return -1;
    memset(entry, 0, sizeof(*entry));

    if (nfields > 0 && fields[0][0] == '#') return 0;
    bool blank = true;
    for (int k = 0; k < nfields; k++) {
        if (fields[k][0]) { blank = false; break; }
    }
    if (blank) return 0;

    if (nfields < 4) {
        snprintf(reason, (size_t)reason_len, "need >=4 fields (product,stage,category,severity)");
        return -1;
    }

    char created_ts[64];
    if (nfields >= 10 && fields[9][0]) {
        char cell[MAX_NAME_LEN];
        str_copy(cell, fields[9], sizeof(cell));
        str_trim(cell);
        if (cell[0]) {
            if (!parse_import_date(cell, created_ts, sizeof(created_ts))) {
                snprintf(reason, (size_t)reason_len, "invalid date \"%.40s\"", cell);
                return -1;
            }
        } else {
            str_copy(created_ts, batch_ts, sizeof(created_ts));
        }
    } else {
        str_copy(created_ts, batch_ts, sizeof(created_ts));
    }

    if (fields[0][0]) {
        int pid = db_get_product_id(app->db, fields[0]);
        if (pid > 0) entry->product_id = pid;
        else str_copy(entry->custom_product, fields[0], MAX_NAME_LEN);
    }
    if (fields[1][0]) {
        int sid = db_get_stage_id(app->db, fields[1], entry->product_id);
        if (sid > 0) entry->stage_found_id = sid;
        else str_copy(entry->custom_stage_found, fields[1], MAX_NAME_LEN);
    }
    if (fields[2][0]) {
        int cid = db_get_category_id(app->db, fields[2]);
        if (cid > 0) entry->suspected_category_id = cid;
        else str_copy(entry->custom_suspected_category, fields[2], MAX_NAME_LEN);
    }
    if (fields[3][0] && is_valid_severity(fields[3])) {
        bool sev_set = false;
        for (int si = 1; si < SEVERITY_COUNT; si++) {
            if (_stricmp(fields[3], SEVERITY_NAMES[si]) == 0) {
                str_copy(entry->severity, SEVERITY_NAMES[si], sizeof(entry->severity));
                sev_set = true;
                break;
            }
        }
        if (!sev_set)
            str_copy(entry->severity, "Minor", sizeof(entry->severity));
    } else {
        str_copy(entry->severity, "Minor", sizeof(entry->severity));
    }
    if (nfields > 4 && fields[4][0]) str_copy(entry->serial_number, fields[4], MAX_SERIAL_LEN);
    if (nfields > 5 && fields[5][0]) str_copy(entry->run_number, fields[5], MAX_RUN_LEN);
    str_trim(entry->serial_number);
    str_trim(entry->run_number);
    if (nfields > 6 && fields[6][0])
        str_copy(entry->status, fields[6], sizeof(entry->status));
    else
        str_copy(entry->status, "Open", sizeof(entry->status));

    char csv_initials[MAX_INITIALS_LEN];
    csv_initials[0] = '\0';
    bool remapped_initials = false;
    if (nfields > 7 && fields[7][0]) {
        char trimmed[MAX_INITIALS_LEN];
        str_copy(trimmed, fields[7], sizeof(trimmed));
        str_trim(trimmed);
        str_copy(csv_initials, trimmed, sizeof(csv_initials));
        char canon[MAX_INITIALS_LEN];
        if (trimmed[0] && db_resolve_user_initials(app->db, trimmed, canon, sizeof(canon))) {
            str_copy(entry->initials, canon, MAX_INITIALS_LEN);
        } else if (trimmed[0]) {
            str_copy(entry->initials, app->current_user, MAX_INITIALS_LEN);
            remapped_initials = true;
        } else {
            str_copy(entry->initials, app->current_user, MAX_INITIALS_LEN);
        }
    } else {
        str_copy(entry->initials, app->current_user, MAX_INITIALS_LEN);
    }
    if (remapped) *remapped = remapped_initials;

    str_copy(entry->created_at, created_ts, sizeof(entry->created_at));
    get_current_timestamp(entry->last_updated, sizeof(entry->last_updated));
    str_copy(entry->updated_by, app->current_user, MAX_INITIALS_LEN);
    if (status_is_closed(entry->status))
        str_copy(entry->closed_at, created_ts, sizeof(entry->closed_at));

    const char *csv_comment = (nfields > 8 && fields[8][0]) ? fields[8] : "";
    if (remapped_initials && csv_initials[0]) {
        if (csv_comment[0])
            snprintf(comment_buf, (size_t)comment_len, "[Orig initials: %s] %s", csv_initials, csv_comment);
        else
            snprintf(comment_buf, (size_t)comment_len, "[Orig initials: %s]", csv_initials);
    } else if (csv_comment[0]) {
        str_copy(comment_buf, csv_comment, comment_len);
    }
    if (!import_component_ok(fields, nfields, entry, reason, reason_len))
        return -1;
    if (!import_part_ok(fields, nfields, entry, reason, reason_len))
        return -1;
    return 1;
}

void set_bulk_import_csv(AppState *app)
{
    if (!role_at_least(app->user_role, "Technician")) {
        show_error(app->hwnd_main, "Insufficient permissions.");
        return;
    }

    /* A: dialog-before-file — Cancel aborts with no file pick. */
    char batch_ts[64];
    if (!prompt_import_date(app->hwnd_main, app->hInstance, batch_ts, sizeof(batch_ts)))
        return;

    char *path = show_open_file_dialog(app->hwnd_main,
        "CSV Files\0*.csv\0All Files\0*.*\0", "Import CSV");
    if (!path) return;

    FILE *f = fopen(path, "r");
    if (!f) { show_error(app->hwnd_main, "Failed to open CSV file."); return; }

    /* Header: 9 to 12 columns. date is index 9; component 10; part number 11. */
    char hdr[12][MAX_NAME_LEN];
    int hdr_lines = 0; /* physical lines consumed before the body (comments + header) */
    for (;;) {
        if (csv_parse_line(f, (char *)hdr, MAX_NAME_LEN, 12) <= 0) {
            fclose(f);
            show_error(app->hwnd_main, "CSV file is empty or has an invalid header.");
            return;
        }
        hdr_lines++;
        /* Excel UTF-8 CSV often prefixes the first header cell with a BOM. */
        if ((unsigned char)hdr[0][0] == 0xEF &&
            (unsigned char)hdr[0][1] == 0xBB &&
            (unsigned char)hdr[0][2] == 0xBF) {
            memmove(hdr[0], hdr[0] + 3, strlen(hdr[0] + 3) + 1);
        }
        /* Leading '#' comment lines (e.g. an EXAMPLE DATA banner) come before
           the real header row and are skipped. */
        if (hdr[0][0] == '#') continue;
        break;
    }

    /* Post-insert backfill for created_at (same pattern as legacy DB import). */
    sqlite3_stmt *backfill = NULL;
    sqlite3_prepare_v2(app->db,
        "UPDATE DefectEntries SET created_at = ? WHERE id = ?",
        -1, &backfill, NULL);

    int imported = 0, errors = 0, attempted = 0, initials_remapped = 0, skipped = 0;
    int line_no = hdr_lines; /* leading comments + header already consumed */
    char err_detail[IMPORT_ERR_SHOW_MAX][IMPORT_ERR_LINE_LEN];
    int err_stored = 0;

    /* Preview: count rows already in the log before writing anything. */
    long body_at = ftell(f);
    int preview_new = 0, preview_dup = 0, preview_err = 0;
    {
        ImpSeen *seen = NULL;
        char pfields[12][MAX_COMMENT_LEN];
        int pn;
        while ((pn = csv_parse_line(f, (char *)pfields, MAX_COMMENT_LEN, 12)) > 0) {
            DefectEntry preview_entry;
            char preview_comment[MAX_COMMENT_LEN];
            char preview_reason[96];
            bool preview_remapped = false;
            int prc = import_prepare(app, pfields, pn, batch_ts, &preview_entry,
                                     preview_comment, (int)sizeof(preview_comment),
                                     preview_reason, (int)sizeof(preview_reason),
                                     &preview_remapped);
            if (prc == 0) continue;
            if (prc < 0) { preview_err++; continue; }
            char day[16];
            snprintf(day, sizeof(day), "%.10s", preview_entry.created_at);
            if (preview_entry.serial_number[0] &&
                (db_import_row_exists(app->db, preview_entry.serial_number,
                                      preview_entry.created_at, preview_comment) ||
                 imp_seen_has(seen, preview_entry.serial_number, day, preview_comment))) {
                preview_dup++;
            } else {
                preview_new++;
                if (preview_entry.serial_number[0])
                    imp_seen_add(&seen, preview_entry.serial_number, day, preview_comment);
            }
        }
        imp_seen_free(seen);
    }
    if (preview_new == 0 && preview_dup > 0 && preview_err == 0) {
        if (backfill) sqlite3_finalize(backfill);
        fclose(f);
        char already[320];
        snprintf(already, sizeof(already),
                 "%d row(s) are already in the log\n"
                 "(same serial, Created day, and comment).\n"
                 "Nothing new to import.", preview_dup);
        show_info(app->hwnd_main, already);
        return;
    }
    if (preview_dup > 0 && preview_new > 0) {
        char ask[420];
        snprintf(ask, sizeof(ask),
                 "%d row(s) are already in the log\n"
                 "(same serial, Created day, and comment).\n"
                 "%d row(s) are new.\n\n"
                 "Import the new rows and skip the ones already in the log?",
                 preview_dup, preview_new);
        if (!show_confirm(app->hwnd_main, ask)) {
            if (backfill) sqlite3_finalize(backfill);
            fclose(f);
            return;
        }
    }
    if (fseek(f, body_at, SEEK_SET) != 0) {
        if (backfill) sqlite3_finalize(backfill);
        fclose(f);
        show_error(app->hwnd_main, "Could not re-read the CSV for import.");
        return;
    }

    sqlite3_exec(app->db, "BEGIN TRANSACTION", NULL, NULL, NULL);

    /* Use MAX_COMMENT_LEN stride so long comments are not truncated at 256. */
    char fields[12][MAX_COMMENT_LEN];
    int nfields;
    while ((nfields = csv_parse_line(f, (char *)fields, MAX_COMMENT_LEN, 12)) > 0) {
        line_no++; /* physical file line (matches Notepad) */
        /* Expect: product,stage,category,severity,serial,run,status,initials,comment[,date] */

        /* Skip reference/comment lines (begin with '#') and fully blank lines.
           This lets the template's reference block stay in the file safely.
           Line counter still advanced above. */
        if (fields[0][0] == '#') continue;
        bool blank = true;
        for (int k = 0; k < nfields; k++) {
            if (fields[k][0]) { blank = false; break; }
        }
        if (blank) continue;

        attempted++;

        if (nfields < 4) {
            errors++;
            import_err_push(err_detail, &err_stored, line_no,
                            "need >=4 fields (product,stage,category,severity)");
            continue;
        }

        /* Resolve Created date: CSV cell > batch dialog (A1). Invalid = error row (A5). */
        char created_ts[64];
        if (nfields >= 10 && fields[9][0]) {
            char cell[MAX_NAME_LEN];
            str_copy(cell, fields[9], sizeof(cell));
            str_trim(cell);
            if (cell[0]) {
                if (!parse_import_date(cell, created_ts, sizeof(created_ts))) {
                    char reason[80];
                    snprintf(reason, sizeof(reason), "invalid date \"%.40s\"", cell);
                    errors++;
                    import_err_push(err_detail, &err_stored, line_no, reason);
                    continue;
                }
            } else {
                str_copy(created_ts, batch_ts, sizeof(created_ts));
            }
        } else {
            str_copy(created_ts, batch_ts, sizeof(created_ts));
        }

        DefectEntry entry;
        memset(&entry, 0, sizeof(entry));

        /* Product */
        if (fields[0][0]) {
            int pid = db_get_product_id(app->db, fields[0]);
            if (pid > 0) entry.product_id = pid;
            else str_copy(entry.custom_product, fields[0], MAX_NAME_LEN);
        }

        /* Stage (field 1) → Stage Found (where it was seen). Analyze "Defects
           per Stage Found" then includes imported history. */
        if (fields[1][0]) {
            int sid = db_get_stage_id(app->db, fields[1], entry.product_id);
            if (sid > 0) entry.stage_found_id = sid;
            else str_copy(entry.custom_stage_found, fields[1], MAX_NAME_LEN);
        }

        /* Category */
        if (fields[2][0]) {
            int cid = db_get_category_id(app->db, fields[2]);
            if (cid > 0) entry.suspected_category_id = cid;
            else str_copy(entry.custom_suspected_category, fields[2], MAX_NAME_LEN);
        }

        /* Severity — is_valid_severity is case-insensitive but SQL CHECK is
           exact Minor|Major|Critical. Canonicalize to SEVERITY_NAMES. */
        if (fields[3][0] && is_valid_severity(fields[3])) {
            bool sev_set = false;
            for (int si = 1; si < SEVERITY_COUNT; si++) {
                if (_stricmp(fields[3], SEVERITY_NAMES[si]) == 0) {
                    str_copy(entry.severity, SEVERITY_NAMES[si], sizeof(entry.severity));
                    sev_set = true;
                    break;
                }
            }
            if (!sev_set)
                str_copy(entry.severity, "Minor", sizeof(entry.severity));
        } else {
            str_copy(entry.severity, "Minor", sizeof(entry.severity));
        }

        /* Serial, Run */
        if (nfields > 4 && fields[4][0]) str_copy(entry.serial_number, fields[4], MAX_SERIAL_LEN);
        if (nfields > 5 && fields[5][0]) str_copy(entry.run_number, fields[5], MAX_RUN_LEN);
        str_trim(entry.serial_number);
        str_trim(entry.run_number);

        /* Status */
        if (nfields > 6 && fields[6][0])
            str_copy(entry.status, fields[6], sizeof(entry.status));
        else
            str_copy(entry.status, "Open", sizeof(entry.status));

        /* Initials — DefectEntries.initials has FK → Users. Historical CSV
           often uses tech initials that were never added as app users (e.g.
           JD, AB). Blank → importer (template default). Unknown non-empty →
           importer + [Orig initials:] on comment. Lookup is case-insensitive;
           bind uses canonical Users.initials when found. */
        char csv_initials[MAX_INITIALS_LEN];
        csv_initials[0] = '\0';
        bool remapped_initials = false;
        if (nfields > 7 && fields[7][0]) {
            char trimmed[MAX_INITIALS_LEN];
            str_copy(trimmed, fields[7], sizeof(trimmed));
            str_trim(trimmed);
            str_copy(csv_initials, trimmed, sizeof(csv_initials));
            char canon[MAX_INITIALS_LEN];
            if (trimmed[0] &&
                db_resolve_user_initials(app->db, trimmed, canon, sizeof(canon))) {
                str_copy(entry.initials, canon, MAX_INITIALS_LEN);
            } else if (trimmed[0]) {
                str_copy(entry.initials, app->current_user, MAX_INITIALS_LEN);
                remapped_initials = true;
            } else {
                str_copy(entry.initials, app->current_user, MAX_INITIALS_LEN);
            }
        } else {
            str_copy(entry.initials, app->current_user, MAX_INITIALS_LEN);
        }
        if (remapped_initials) initials_remapped++;

        /* A3: last_updated is always system now — never historical import date.
           created_at is the business/import date (written by INSERT, not UTC default). */
        str_copy(entry.created_at, created_ts, sizeof(entry.created_at));
        get_current_timestamp(entry.last_updated, sizeof(entry.last_updated));
        str_copy(entry.updated_by, app->current_user, MAX_INITIALS_LEN);
        /* Historical closed rows must not get closed_at = import-now (that
           inflates MTTR to years). Use the business/created date instead. */
        if (status_is_closed(entry.status))
            str_copy(entry.closed_at, created_ts, sizeof(entry.closed_at));

        /* Comment text is part of the duplicate key, so build it before insert. */
        char comment_buf[MAX_COMMENT_LEN];
        comment_buf[0] = '\0';
        {
            const char *csv_comment = (nfields > 8 && fields[8][0]) ? fields[8] : "";
            if (remapped_initials && csv_initials[0]) {
                if (csv_comment[0])
                    snprintf(comment_buf, sizeof(comment_buf),
                             "[Orig initials: %s] %s", csv_initials, csv_comment);
                else
                    snprintf(comment_buf, sizeof(comment_buf),
                             "[Orig initials: %s]", csv_initials);
            } else if (csv_comment[0]) {
                str_copy(comment_buf, csv_comment, sizeof(comment_buf));
            }
        }
        {
            char creason[96];
            creason[0] = '\0';
            if (!import_component_ok(fields, nfields, &entry, creason, (int)sizeof(creason)) ||
                !import_part_ok(fields, nfields, &entry, creason, (int)sizeof(creason))) {
                errors++;
                import_err_push(err_detail, &err_stored, line_no,
                                creason[0] ? creason : "invalid component or part number");
                continue;
            }
            if (entry.component[0]) {
                char canon[MAX_COMPONENT_LEN];
                if (!db_remember_component(app->db, entry.component, canon, (int)sizeof(canon))) {
                    errors++;
                    import_err_push(err_detail, &err_stored, line_no, "invalid component");
                    continue;
                }
                str_copy(entry.component, canon, sizeof(entry.component));
            }
            if (entry.part_number[0]) {
                char canon[MAX_PART_NUMBER_LEN];
                if (!db_remember_part_number(app->db, entry.part_number, canon, (int)sizeof(canon))) {
                    errors++;
                    import_err_push(err_detail, &err_stored, line_no, "invalid part number");
                    continue;
                }
                str_copy(entry.part_number, canon, sizeof(entry.part_number));
            }
        }
        if (entry.serial_number[0] &&
            db_import_row_exists(app->db, entry.serial_number, entry.created_at, comment_buf)) {
            skipped++;
            continue;
        }

        int new_id = db_insert_defect(app->db, &entry);
        if (new_id > 0) {
            /* R-3: INSERT + created_at backfill; failed backfill = error (delete row). */
            bool bf_ok = false;
            if (backfill) {
                sqlite3_reset(backfill);
                sqlite3_clear_bindings(backfill);
                sqlite3_bind_text(backfill, 1, created_ts, -1, SQLITE_TRANSIENT);
                sqlite3_bind_int(backfill, 2, new_id);
                bf_ok = (sqlite3_step(backfill) == SQLITE_DONE);
            }
            if (bf_ok) {
                imported++;
                if (comment_buf[0])
                    db_add_comment(app->db, new_id, comment_buf, entry.initials);
            } else {
                char del[80];
                snprintf(del, sizeof(del), "DELETE FROM DefectEntries WHERE id=%d", new_id);
                sqlite3_exec(app->db, del, NULL, NULL, NULL);
                errors++;
                import_err_push(err_detail, &err_stored, line_no, "created_at backfill failed");
            }
        } else {
            errors++;
            const char *sqlerr = sqlite3_errmsg(app->db);
            char reason[80];
            if (sqlerr && sqlerr[0])
                snprintf(reason, sizeof(reason), "insert failed: %.50s", sqlerr);
            else
                snprintf(reason, sizeof(reason), "database insert failed");
            import_err_push(err_detail, &err_stored, line_no, reason);
        }
    }

    /* R-1 partial commit: keep good rows; all-fail → ROLLBACK. */
    if (imported > 0)
        sqlite3_exec(app->db, "COMMIT", NULL, NULL, NULL);
    else
        sqlite3_exec(app->db, "ROLLBACK", NULL, NULL, NULL);
    if (backfill) sqlite3_finalize(backfill);
    fclose(f);

    /* G-IMP-02: summary + up to 15 L#: reason lines (buffer >= 2048). */
    char msg[4096];
    if (errors == 0) {
        if (initials_remapped > 0) {
            snprintf(msg, sizeof(msg),
                     "Imported %d defects (Created date default: %s). 0 errors. %d already in the log, skipped.\r\n"
                     "%d row(s): Initials set to your login because that code is not in Manage Users.\r\n"
                     "Original codes are on each defect comment as [Orig initials: XX].",
                     imported, batch_ts, skipped, initials_remapped);
        } else {
            snprintf(msg, sizeof(msg),
                     "Imported %d defects (Created date default: %s). 0 errors. %d already in the log, skipped.",
                     imported, batch_ts, skipped);
        }
    } else if (imported == 0) {
        int pos = snprintf(msg, sizeof(msg),
                           "Import failed — 0 rows saved (rolled back).\r\n"
                           "Created date default: %s\r\n"
                           "%d error(s):\r\n",
                           batch_ts, errors);
        for (int i = 0; i < err_stored && pos > 0 && pos < (int)sizeof(msg) - 4; i++)
            pos += snprintf(msg + pos, sizeof(msg) - (size_t)pos, "%s\r\n", err_detail[i]);
        /* Full fail: do NOT claim good rows saved — transaction rolled back. */
        if (errors > IMPORT_ERR_SHOW_MAX && pos > 0 && pos < (int)sizeof(msg) - 4)
            snprintf(msg + pos, sizeof(msg) - (size_t)pos,
                     "  ...and %d more. Fix CSV and re-import (0 rows saved, rolled back).\r\n",
                     errors - IMPORT_ERR_SHOW_MAX);
    } else {
        int pos = snprintf(msg, sizeof(msg),
                           "Imported %d of %d data rows.\r\n"
                           "Created date default: %s\r\n"
                           "%d saved · %d errors · %d already in the log.\r\n"
                           "Partial commit keeps the good rows.\r\n\r\n"
                           "Errors:\r\n",
                           imported, attempted, batch_ts, imported, errors, skipped);
        for (int i = 0; i < err_stored && pos > 0 && pos < (int)sizeof(msg) - 4; i++)
            pos += snprintf(msg + pos, sizeof(msg) - (size_t)pos, "%s\r\n", err_detail[i]);
        /* Partial success: good rows already committed. */
        if (errors > IMPORT_ERR_SHOW_MAX && pos > 0 && pos < (int)sizeof(msg) - 4)
            snprintf(msg + pos, sizeof(msg) - (size_t)pos,
                     "  ...and %d more. Fix CSV and re-import (good rows already saved).\r\n",
                     errors - IMPORT_ERR_SHOW_MAX);
    }
    show_info(app->hwnd_main, msg);

    /* Audit stays short (no per-row dump). */
    char audit_msg[160];
    snprintf(audit_msg, sizeof(audit_msg),
             "BULK_IMPORT: imported=%d errors=%d skipped_dup=%d default_created=%s",
             imported, errors, skipped, batch_ts);
    db_add_audit(app->db, 0, 0, "BULK_IMPORT", app->current_user, audit_msg);

    /* Refresh visible tables so the user doesn't have to flip tabs. */
    if (imported > 0) {
        fn_refresh_manage_table(app);
        fn_update_analysis(app);
        fn_update_dashboard(app);
        /* E-09 REGEN-PRESERVE: only when QR tab is live and a report is already warm.
           Preserve filter controls; never clear-then-regen; no tab auto-switch. */
        if (app->show_quality_tab && app->qr_table &&
            (int)SendMessageA(app->qr_table, LVM_GETITEMCOUNT, 0, 0) > 0) {
            set_generate_quality_report(app);
        }
    }
}

/* ──── Bulk Import Template Export ────────────────────────────────────────── */

void set_export_import_template(AppState *app)
{
    char *path = show_save_file_dialog(app->hwnd_main,
        "CSV Files\0*.csv\0All Files\0*.*\0", "Save Bulk Import Template");
    if (!path) return;

    ensure_extension(path, MAX_PATH_LEN, ".csv");

    FILE *f = fopen(path, "w");
    if (!f) {
        show_error(app->hwnd_main, "Failed to create template file.");
        return;
    }

    /* Header: date stays index 9. component is index 10. part_number is index 11. */
    fprintf(f, "product,stage,category,severity,serial,run,status,initials,comment,date,component,part_number\r\n");

    /* Example rows. Severity: Minor | Major | Critical. Status defaults to Open.
       Run numbers: A..Z, A2..Z2, A3..Z3. Comment: quote if it contains commas.
       Second example leaves date empty → uses dialog default Created date. */
    fprintf(f, "Product A,Assembly,Component Failure,Major,SN-001-A,A,Open,JD,\"Cracked solder joint on J3, replaced connector\",2026-01-15,R101,ERJ-6ENF1001V\r\n");
    fprintf(f, "Product B,Test,Human Error,Minor,SN-002-B2,B2,In Progress,AB,Operator missed torque spec,,Fil102,\r\n");

    /* ── Reference block ──────────────────────────────────────────────────
       Lines starting with '#' are ignored on import. */
    fprintf(f, "#\r\n");
    fprintf(f, "# ===================================================================\r\n");
    fprintf(f, "# REFERENCE - valid values currently in the database\r\n");
    fprintf(f, "# Lines starting with '#' are ignored on import. Delete the two\r\n");
    fprintf(f, "# example rows above and add your own defect rows.\r\n");
    fprintf(f, "# ===================================================================\r\n");
    fprintf(f, "#\r\n");
    fprintf(f, "# DATE (index 9; header: date | created_at | created | import_date)\r\n");
    fprintf(f, "#   Formats: YYYY-MM-DD  |  YYYY-MM-DD HH:MM:SS  |  MM/DD/YYYY\r\n");
    fprintf(f, "#   Empty cell → uses Default date from the Import date dialog.\r\n");
    fprintf(f, "#   Invalid non-empty date → that row is skipped (error count).\r\n");
    fprintf(f, "#   Stored as Created (created_at) for Analyze / aging day filters.\r\n");
    fprintf(f, "#   Last Updated is set to the import time (not this column).\r\n");
    fprintf(f, "#   9-column files without this column remain valid.\r\n");
    fprintf(f, "#   component (optional, after date): designator such as R101 or U12.\r\n");
    fprintf(f, "#   part_number (optional, after component): catalog number such as ERJ-6ENF1001V.\r\n");
    fprintf(f, "#   Blank is allowed. Letters, digits, spaces, and - _ / . only.\r\n");
    fprintf(f, "#   The first spelling is kept (later r101 counts as R101).\r\n");
    fprintf(f, "#   Files without a component or part_number column still import.\r\n");
    fprintf(f, "#\r\n");
    fprintf(f, "# STAGE column maps to Stage Found (where the defect was seen).\r\n");
    fprintf(f, "# Suspected Source is blank on CSV import; set it later in Edit if needed.\r\n");
    fprintf(f, "#\r\n");
    fprintf(f, "# INITIALS: use codes from Settings -> Manage Users when possible.\r\n");
    fprintf(f, "#   Blank -> your login. Unknown code -> still imports; row uses your login;\r\n");
    fprintf(f, "#   original is saved on the comment as [Orig initials: XX].\r\n");
    fprintf(f, "#\r\n");
    fprintf(f, "# SEVERITY (defaults to Minor if blank): Minor | Major | Critical\r\n");
    fprintf(f, "#   (case-insensitive; stored as exact Minor/Major/Critical)\r\n");

    /* Statuses */
    {
        StringList *statuses = db_fetch_statuses(app->db);
        fprintf(f, "# STATUS (defaults to Open if blank): ");
        if (statuses && statuses->count > 0) {
            for (int i = 0; i < statuses->count; i++)
                fprintf(f, "%s%s", statuses->items[i], (i + 1 < statuses->count) ? " | " : "");
        } else {
            fprintf(f, "Open | In Progress | Closed");
        }
        fprintf(f, "\r\n");
        string_list_free(statuses);
    }

    /* Categories */
    {
        StringList *cats = db_fetch_categories(app->db);
        fprintf(f, "#\r\n# CATEGORIES:\r\n");
        if (cats && cats->count > 0) {
            for (int i = 0; i < cats->count; i++)
                fprintf(f, "#   %s\r\n", cats->items[i]);
        } else {
            fprintf(f, "#   (none defined yet)\r\n");
        }
        string_list_free(cats);
    }

    /* Products and their stages */
    {
        StringList *prods = db_fetch_products(app->db);
        fprintf(f, "#\r\n# PRODUCTS and their valid STAGES:\r\n");
        if (prods && prods->count > 0) {
            for (int i = 0; i < prods->count; i++) {
                fprintf(f, "#   %s:\r\n", prods->items[i]);
                StringList *stages = db_fetch_stages(app->db, prods->items[i]);
                if (stages && stages->count > 0) {
                    fprintf(f, "#       stages: ");
                    for (int s = 0; s < stages->count; s++)
                        fprintf(f, "%s%s", stages->items[s],
                                (s + 1 < stages->count) ? " | " : "");
                    fprintf(f, "\r\n");
                } else {
                    fprintf(f, "#       (no stages defined)\r\n");
                }
                string_list_free(stages);
            }
        } else {
            fprintf(f, "#   (none defined yet)\r\n");
        }
        string_list_free(prods);
    }

    fclose(f);

    char msg[MAX_PATH_LEN + 256];
    snprintf(msg, sizeof(msg),
        "Template saved to:\r\n%s\r\n\r\n"
        "Columns (in order):\r\n"
        "  product, stage, category, severity, serial, run, status, initials, comment\r\n\r\n"
        "Severity: Minor / Major / Critical\r\n"
        "Run numbers: A-Z, then A2-Z2, then A3-Z3, etc.\r\n"
        "Comment is optional; wrap it in \"quotes\" if it contains commas.\r\n"
        "Blank status -> Open. Blank initials -> your login.\r\n"
        "Unknown initials still import (row uses your login; comment gets [Orig initials: XX]).\r\n\r\n"
        "A REFERENCE section at the bottom of the file lists the products,\r\n"
        "stages, categories and statuses already in the database. Those lines\r\n"
        "start with '#' and are ignored on import. Unknown values still import\r\n"
        "fine (saved as custom text) and can be edited on the defect afterward.",
        path);
    show_info(app->hwnd_main, msg);
}

/* ──── Database Backup/Restore ────────────────────────────────────────────── */

void set_backup_database(AppState *app)
{
    char backup_dir[MAX_PATH_LEN];
    build_path(backup_dir, MAX_PATH_LEN, app->base_path, BACKUPS_DIR);
    ensure_directory(backup_dir);

    char ts[64];
    time_t now = time(NULL);
    struct tm tm_storage;
    if (localtime_s(&tm_storage, &now) == 0)
        strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", &tm_storage);
    else
        str_copy(ts, "19700101_000000", sizeof(ts));
    char backup_name[128];
    snprintf(backup_name, sizeof(backup_name), "defect_backup_%s.db", ts);

    char backup_path[MAX_PATH_LEN];
    build_path(backup_path, MAX_PATH_LEN, backup_dir, backup_name);

    /* Prefer online backup through the live connection (consistent snapshot). */
    bool ok = false;
    if (app->db)
        ok = db_backup_online(app->db, backup_path);
    if (!ok)
        ok = db_backup(app->db_path, backup_path);

    if (ok) {
        char msg[MAX_PATH_LEN + 64];
        snprintf(msg, sizeof(msg), "Database backed up to:\n%s", backup_path);
        show_info(app->hwnd_main, msg);
        db_add_audit(app->db, 0, 0, "BACKUP", app->current_user, backup_path);
    } else {
        show_error(app->hwnd_main, "Backup failed.");
    }
}

/* Silent auto-backup for multi-user / network redundancy (no dialog on success). */
void set_backup_database_silent(AppState *app)
{
    if (!app || !app->db) return;

    char backup_dir[MAX_PATH_LEN];
    build_path(backup_dir, MAX_PATH_LEN, app->base_path, BACKUPS_DIR);
    ensure_directory(backup_dir);

    char ts[64];
    time_t now = time(NULL);
    struct tm tm_storage;
    if (localtime_s(&tm_storage, &now) == 0)
        strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", &tm_storage);
    else
        str_copy(ts, "19700101_000000", sizeof(ts));

    char backup_name[128];
    snprintf(backup_name, sizeof(backup_name), "defect_autobackup_%s.db", ts);
    char backup_path[MAX_PATH_LEN];
    build_path(backup_path, MAX_PATH_LEN, backup_dir, backup_name);

    if (db_backup_online(app->db, backup_path)) {
        log_debug("Auto-backup OK: %s", backup_path);
        db_add_audit(app->db, 0, 0, "AUTO_BACKUP", app->current_user, backup_path);
        if (app->hwnd_statusbar)
            SendMessageA(app->hwnd_statusbar, SB_SETTEXTA, 2,
                         (LPARAM)" Auto-backup completed");
    } else {
        log_error("Auto-backup failed: %s", backup_path);
    }
}

void set_restore_database(AppState *app)
{
    if (!role_at_least(app->user_role, "Manager")) {
        show_error(app->hwnd_main, "Insufficient permissions.");
        return;
    }
    if (!show_confirm(app->hwnd_main,
        "This will replace the current database. Continue?")) return;

    char *path = show_open_file_dialog(app->hwnd_main,
        "Database Files\0*.db\0All Files\0*.*\0", "Select Backup to Restore");
    if (!path) return;

    /* Make a safety backup before restore */
    char safety_path[MAX_PATH_LEN + 16];
    snprintf(safety_path, sizeof(safety_path), "%s.pre-restore", app->db_path);
    copy_file_safe(app->db_path, safety_path);

    /* Close current DB, copy backup over, reopen */
    db_close(app->db);
    app->db = NULL;

    if (copy_file_safe(path, app->db_path)) {
        app->db = db_open(app->db_path);
        if (app->db) {
            db_create_tables(app->db);
            set_refresh_all_caches(app);
            show_info(app->hwnd_main, "Database restored successfully.");
            db_add_audit(app->db, 0, 0, "RESTORE", app->current_user, path);
        } else {
            /* Restore failed to open - try the safety backup */
            log_error("Failed to open restored DB, reverting to safety backup");
            copy_file_safe(safety_path, app->db_path);
            app->db = db_open(app->db_path);
            if (!app->db) {
                show_error(app->hwnd_main,
                    "CRITICAL: Database restore failed and recovery failed.\n"
                    "Please restart the application.");
            } else {
                set_refresh_all_caches(app);
                show_error(app->hwnd_main,
                    "Restore failed - database was reverted to previous state.");
            }
        }
    } else {
        /* Copy failed - reopen original */
        app->db = db_open(app->db_path);
        if (!app->db) {
            /* Last resort: try safety backup */
            copy_file_safe(safety_path, app->db_path);
            app->db = db_open(app->db_path);
        }
        show_error(app->hwnd_main, "Restore failed - file copy error.");
    }
}

/* ──── Legacy DB Import ───────────────────────────────────────────────────── */

static sqlite3 *open_old_db(AppState *app)
{
    char *path = show_open_file_dialog(app->hwnd_main,
        "Database Files\0*.db\0All Files\0*.*\0", "Select Legacy Database");
    if (!path) return NULL;
    sqlite3 *old_db = db_open(path);
    if (!old_db) show_error(app->hwnd_main, "Failed to open legacy database.");
    return old_db;
}

void set_import_products_from_old_db(AppState *app)
{
    sqlite3 *old_db = open_old_db(app);
    if (!old_db) return;

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(old_db, "SELECT name FROM Products ORDER BY name", -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        show_error(app->hwnd_main, "Failed to read products from legacy database.");
        db_close(old_db);
        return;
    }
    int imported = 0;
    sqlite3_exec(app->db, "BEGIN TRANSACTION", NULL, NULL, NULL);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *name = (const char *)sqlite3_column_text(stmt, 0);
        if (name && db_add_product(app->db, name)) imported++;
    }
    sqlite3_exec(app->db, "COMMIT", NULL, NULL, NULL);
    sqlite3_finalize(stmt);
    db_close(old_db);

    set_refresh_all_caches(app);
    char msg[128];
    snprintf(msg, sizeof(msg), "Imported %d products.", imported);
    show_info(app->hwnd_main, msg);
    db_add_audit(app->db, 0, 0, "IMPORT_PRODUCTS", app->current_user, msg);
}

void set_import_stages_from_old_db(AppState *app)
{
    sqlite3 *old_db = open_old_db(app);
    if (!old_db) return;

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(old_db,
        "SELECT s.name, s.type, s.stage_order, p.name "
        "FROM Stages s JOIN Products p ON s.product_id = p.id "
        "ORDER BY p.name, s.stage_order",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        show_error(app->hwnd_main, "Failed to read stages from legacy database.");
        db_close(old_db);
        return;
    }

    int imported = 0;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *sname = (const char *)sqlite3_column_text(stmt, 0);
        const char *stype_raw = (const char *)sqlite3_column_text(stmt, 1);
        int order = sqlite3_column_int(stmt, 2);
        const char *pname = (const char *)sqlite3_column_text(stmt, 3);
        if (!sname || !pname) continue;

        /* The Stages.type column has a CHECK constraint allowing only
           'assembly', 'test', or 'inspection'. The previous default of
           "Manufacturing" caused every NULL-type legacy stage to silently
           fail the INSERT. Normalize to a valid value. */
        const char *stype = "assembly";
        if (stype_raw) {
            if (_stricmp(stype_raw, "test") == 0)            stype = "test";
            else if (_stricmp(stype_raw, "inspection") == 0) stype = "inspection";
            else if (_stricmp(stype_raw, "assembly") == 0)   stype = "assembly";
            /* anything else (including "Manufacturing") falls back to assembly */
        }

        int pid = db_get_product_id(app->db, pname);
        if (pid > 0 && !db_stage_name_exists(app->db, pid, sname)) {
            if (db_add_stage(app->db, pid, sname, stype, order)) imported++;
        }
    }
    sqlite3_finalize(stmt);
    db_close(old_db);

    set_refresh_all_caches(app);
    char msg[128];
    snprintf(msg, sizeof(msg), "Imported %d stages.", imported);
    show_info(app->hwnd_main, msg);
    db_add_audit(app->db, 0, 0, "IMPORT_STAGES", app->current_user, msg);
}

void set_import_defects_from_old_db(AppState *app)
{
    sqlite3 *old_db = open_old_db(app);
    if (!old_db) return;

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(old_db,
        "SELECT de.severity, de.serial_number, de.batch_number, de.initials, "
        "de.created_at, de.status, de.last_updated, de.updated_by, "
        "de.custom_product, de.custom_stage_found, de.custom_suspected_stage, "
        "de.custom_suspected_category, "
        "p.name, sf.name, ss.name, dc.name "
        "FROM DefectEntries de "
        "LEFT JOIN Products p ON de.product_id = p.id "
        "LEFT JOIN Stages sf ON de.stage_found_id = sf.id "
        "LEFT JOIN Stages ss ON de.suspected_stage_id = ss.id "
        "LEFT JOIN DefectCategories dc ON de.suspected_category_id = dc.id",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        show_error(app->hwnd_main, "Failed to read defects from legacy database.");
        db_close(old_db);
        return;
    }

    /* Backfill created_at after insert so legacy timestamps survive. */
    sqlite3_stmt *backfill = NULL;
    sqlite3_prepare_v2(app->db,
        "UPDATE DefectEntries SET created_at = ? WHERE id = ?",
        -1, &backfill, NULL);

    int imported = 0, skipped = 0;
    sqlite3_exec(app->db, "BEGIN TRANSACTION", NULL, NULL, NULL);

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        DefectEntry e;
        memset(&e, 0, sizeof(e));

        /* Product: prefer resolved name → ID in new DB; fall back to custom_product. */
        const char *pname = (const char *)sqlite3_column_text(stmt, 12);
        if (pname) {
            int pid = db_get_product_id(app->db, pname);
            if (pid > 0) e.product_id = pid;
        }
        if (e.product_id <= 0) {
            const char *cp = (const char *)sqlite3_column_text(stmt, 8);
            if (cp) str_copy(e.custom_product, cp, MAX_NAME_LEN);
        }

        /* Stage Found: resolve name+product to current stage_id; otherwise keep
           the legacy custom_stage_found text. Without this mapping the
           per-stage Pareto and aging reports lose all historical context. */
        const char *sf_name = (const char *)sqlite3_column_text(stmt, 13);
        if (sf_name && e.product_id > 0) {
            int sid = db_get_stage_id(app->db, sf_name, e.product_id);
            if (sid > 0) e.stage_found_id = sid;
        }
        if (e.stage_found_id <= 0) {
            const char *csf = (const char *)sqlite3_column_text(stmt, 9);
            if (csf) str_copy(e.custom_stage_found, csf, MAX_NAME_LEN);
        }

        /* Suspected Stage: same treatment. */
        const char *ss_name = (const char *)sqlite3_column_text(stmt, 14);
        if (ss_name && e.product_id > 0) {
            int sid = db_get_stage_id(app->db, ss_name, e.product_id);
            if (sid > 0) e.suspected_stage_id = sid;
        }
        if (e.suspected_stage_id <= 0) {
            const char *css = (const char *)sqlite3_column_text(stmt, 10);
            if (css) str_copy(e.custom_suspected_stage, css, MAX_NAME_LEN);
        }

        /* Category: same. */
        const char *cname = (const char *)sqlite3_column_text(stmt, 15);
        if (cname) {
            int cid = db_get_category_id(app->db, cname);
            if (cid > 0) e.suspected_category_id = cid;
        }
        if (e.suspected_category_id <= 0) {
            const char *cc = (const char *)sqlite3_column_text(stmt, 11);
            if (cc) str_copy(e.custom_suspected_category, cc, MAX_NAME_LEN);
        }

        const char *sev = (const char *)sqlite3_column_text(stmt, 0);
        str_copy(e.severity, sev ? sev : "Minor", sizeof(e.severity));

        const char *serial = (const char *)sqlite3_column_text(stmt, 1);
        if (serial) str_copy(e.serial_number, serial, MAX_SERIAL_LEN);

        const char *run = (const char *)sqlite3_column_text(stmt, 2);
        if (run) str_copy(e.run_number, run, MAX_RUN_LEN);

        const char *ini = (const char *)sqlite3_column_text(stmt, 3);
        str_copy(e.initials, ini ? ini : app->current_user, MAX_INITIALS_LEN);

        /* Ensure user exists in new DB (legacy initials may not have a Users row). */
        char role[32];
        if (!db_get_user_role(app->db, e.initials, role, sizeof(role))) {
            db_create_user(app->db, e.initials, "Assembler");
        }

        const char *status = (const char *)sqlite3_column_text(stmt, 5);
        str_copy(e.status, status ? status : "Open", sizeof(e.status));

        const char *created = (const char *)sqlite3_column_text(stmt, 4);
        if (created) str_copy(e.created_at, created, sizeof(e.created_at));

        const char *updated = (const char *)sqlite3_column_text(stmt, 6);
        if (updated) str_copy(e.last_updated, updated, sizeof(e.last_updated));

        const char *updby = (const char *)sqlite3_column_text(stmt, 7);
        if (updby) str_copy(e.updated_by, updby, MAX_INITIALS_LEN);

        int new_id = db_insert_defect(app->db, &e);
        if (new_id > 0) {
            imported++;
            /* Backfill the legacy created_at over the auto-DEFAULT value. */
            if (backfill && e.created_at[0]) {
                sqlite3_reset(backfill);
                sqlite3_clear_bindings(backfill);
                sqlite3_bind_text(backfill, 1, e.created_at, -1, SQLITE_STATIC);
                sqlite3_bind_int(backfill, 2, new_id);
                sqlite3_step(backfill);
            }
        } else {
            skipped++;
        }
    }

    sqlite3_exec(app->db, "COMMIT", NULL, NULL, NULL);
    if (backfill) sqlite3_finalize(backfill);
    sqlite3_finalize(stmt);
    db_close(old_db);

    char msg[160];
    if (skipped > 0) {
        snprintf(msg, sizeof(msg),
            "Imported %d defects (%d skipped due to insert error).",
            imported, skipped);
    } else {
        snprintf(msg, sizeof(msg), "Imported %d defects.", imported);
    }
    show_info(app->hwnd_main, msg);
    db_add_audit(app->db, 0, 0, "IMPORT_DEFECTS", app->current_user, msg);

    /* Refresh the user-visible surfaces so the imported rows show up
       immediately without requiring a manual refresh. */
    fn_refresh_manage_table(app);
    fn_update_analysis(app);
    fn_update_dashboard(app);
    db_add_audit(app->db, 0, 0, "IMPORT_DEFECTS", app->current_user, msg);
}

/* ──── Quality Report ─────────────────────────────────────────────────────── */

void set_update_quality_filters(AppState *app)
{
    char keep[MAX_NAME_LEN];
    LRESULT idx;

    if (!app->show_quality_tab || !app->qr_filter_value) return;

    /* Changing Data Field used to jump the product filter back to All. */
    keep[0] = '\0';
    combo_get_text(app->qr_filter_value, keep, sizeof(keep));

    SendMessageA(app->qr_filter_value, CB_RESETCONTENT, 0, 0);
    SendMessageA(app->qr_filter_value, CB_ADDSTRING, 0, (LPARAM)"All");
    if (app->products_cache) {
        for (int i = 0; i < app->products_cache->count; i++)
            SendMessageA(app->qr_filter_value, CB_ADDSTRING, 0, (LPARAM)app->products_cache->items[i]);
    }
    gui_add_custom_product_names(app, app->qr_filter_value);

    idx = CB_ERR;
    if (keep[0])
        idx = SendMessageA(app->qr_filter_value, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)keep);
    if (idx == CB_ERR) idx = 0;
    SendMessageA(app->qr_filter_value, CB_SETCURSEL, (WPARAM)idx, 0);
}

/* Helper: compute simple moving average */
static void calc_moving_average(const double *data, int count, int window,
                                 double *ma_out, int *ma_count_out, int *ma_start_out)
{
    *ma_count_out = 0;
    *ma_start_out = 0;
    if (count < window) return;

    *ma_start_out = window - 1;
    int n = count - window + 1;
    for (int i = 0; i < n && i < MAX_OVERLAY_POINTS; i++) {
        double sum = 0;
        for (int j = 0; j < window; j++)
            sum += data[i + j];
        ma_out[i] = sum / window;
        (*ma_count_out)++;
    }
}

/* Helper: simple linear forecast */
static void calc_forecast(const double *data, int count, int periods,
                           double *fc_out, int *fc_count_out)
{
    *fc_count_out = 0;
    if (count < 2 || periods <= 0) return;

    double trend = data[count - 1] - data[count - 2];
    for (int i = 0; i < periods && i < MAX_OVERLAY_POINTS; i++) {
        fc_out[i] = data[count - 1] + trend * (i + 1);
        if (fc_out[i] < 0) fc_out[i] = 0;
        (*fc_count_out)++;
    }
}

void set_generate_quality_report(AppState *app)
{
    char data_field[64], filter_value[MAX_NAME_LEN];
    char severity_filter[32], status_filter[64], category_filter[MAX_NAME_LEN];
    char date_from[32] = "", date_to[32] = "";
    char chart_type_str[32], granularity[32];

    combo_get_text(app->qr_data_field, data_field, sizeof(data_field));
    combo_get_text(app->qr_filter_value, filter_value, sizeof(filter_value));
    combo_get_text(app->qr_severity_filter, severity_filter, sizeof(severity_filter));
    combo_get_text(app->qr_status_filter, status_filter, sizeof(status_filter));
    combo_get_text(app->qr_category_filter, category_filter, sizeof(category_filter));
    char secondary_str[64];
    combo_get_text(app->qr_secondary_field, secondary_str, sizeof(secondary_str));
    combo_get_text(app->qr_chart_type, chart_type_str, sizeof(chart_type_str));
    combo_get_text(app->qr_granularity, granularity, sizeof(granularity));

    /* Read checkbox states */
    bool show_ma = SendMessageA(app->qr_chk_moving_avg, BM_GETCHECK, 0, 0) == BST_CHECKED;
    bool show_forecast = SendMessageA(app->qr_chk_forecast, BM_GETCHECK, 0, 0) == BST_CHECKED;
    bool show_pareto_line = SendMessageA(app->qr_chk_pareto_line, BM_GETCHECK, 0, 0) == BST_CHECKED;
    bool show_closed_runs = app->qr_chk_closed_runs &&
        SendMessageA(app->qr_chk_closed_runs, BM_GETCHECK, 0, 0) == BST_CHECKED;

    SYSTEMTIME st;
    if (SendMessageA(app->qr_date_from, DTM_GETSYSTEMTIME, 0, (LPARAM)&st) == GDT_VALID)
        snprintf(date_from, sizeof(date_from), "%04d-%02d-%02d", st.wYear, st.wMonth, st.wDay);
    if (SendMessageA(app->qr_date_to, DTM_GETSYSTEMTIME, 0, (LPARAM)&st) == GDT_VALID)
        snprintf(date_to, sizeof(date_to), "%04d-%02d-%02d 23:59:59", st.wYear, st.wMonth, st.wDay);

    /* Determine chart type */
    ChartType ct = CHART_BAR;
    if (_stricmp(chart_type_str, "Pie") == 0) ct = CHART_PIE;
    else if (_stricmp(chart_type_str, "Line") == 0) ct = CHART_LINE;
    else if (_stricmp(chart_type_str, "Pareto") == 0) ct = CHART_PARETO;

    /* Determine group_by field mapping */
    const char *group_field = NULL;
    if (_stricmp(data_field, "Product") == 0) group_field = "product";
    else if (_stricmp(data_field, "Category") == 0) group_field = "category";
    else if (_stricmp(data_field, "Severity") == 0) group_field = "severity";
    else if (_stricmp(data_field, "Status") == 0) group_field = "status";
    else if (_stricmp(data_field, "Stage Found") == 0) group_field = "stage";
    else if (_stricmp(data_field, "Suspected Source") == 0) group_field = "source";
    else if (_stricmp(data_field, "Component") == 0) group_field = "component";
    else if (_stricmp(data_field, "Part Number") == 0) group_field = "part_number";
    else if (_stricmp(data_field, "Run") == 0) group_field = "run";
    else group_field = "product";

    /* Determine secondary group_by field mapping */
    const char *sec_field = NULL;
    if (_stricmp(secondary_str, "None") != 0 && *secondary_str) {
        if (_stricmp(secondary_str, "Product") == 0) sec_field = "product";
        else if (_stricmp(secondary_str, "Category") == 0) sec_field = "category";
        else if (_stricmp(secondary_str, "Severity") == 0) sec_field = "severity";
        else if (_stricmp(secondary_str, "Status") == 0) sec_field = "status";
        else if (_stricmp(secondary_str, "Stage Found") == 0) sec_field = "stage";
        else if (_stricmp(secondary_str, "Suspected Source") == 0) sec_field = "source";
        else if (_stricmp(secondary_str, "Component") == 0) sec_field = "component";
        else if (_stricmp(secondary_str, "Part Number") == 0) sec_field = "part_number";
        else if (_stricmp(secondary_str, "Run") == 0) sec_field = "run";
    }
    if (sec_field && group_field && _stricmp(sec_field, group_field) == 0)
        sec_field = NULL;

    /* Build filters - filter_value is always a product filter */
    const char *pf = (_stricmp(filter_value, "All") != 0 && *filter_value) ? filter_value : NULL;
    const char *sf = (_stricmp(status_filter, "All") != 0 && *status_filter) ? status_filter : NULL;
    const char *sevf = (_stricmp(severity_filter, "All") != 0 && *severity_filter) ? severity_filter : NULL;
    const char *catf = (_stricmp(category_filter, "All") != 0 && *category_filter) ? category_filter : NULL;

    /* Clear and set up quality report table */
    listview_clear(app->qr_table);
    while (SendMessageA(app->qr_table, LVM_DELETECOLUMN, 0, 0)) {}

    /* Line chart follows Data Field: top groups over the same periods.
       Secondary stays on bar, pie, and Pareto. */
    if (ct == CHART_LINE) {
        typedef struct { char name[MAX_CHART_LABEL]; int total; } GTot;
        TimeGroupRow *grow = NULL;
        GTot *gt = NULL;
        char (*periods)[32] = NULL;
        int gcount, ng = 0, ngcap = 0, np = 0, npcap = 0;
        int total = 0, ns, n, start;
        char col_name[64];

        listview_add_column(app->qr_table, 0, "Period", 140);
        str_copy(col_name, data_field[0] ? data_field : "Group", sizeof(col_name));
        listview_add_column(app->qr_table, 1, col_name, 180);
        listview_add_column(app->qr_table, 2, "Count", 80);

        gcount = db_aggregate_time_by_group(app->db, granularity, sf, pf, NULL,
                                             str_empty(date_from) ? NULL : date_from,
                                             str_empty(date_to) ? NULL : date_to,
                                             sevf, catf, show_closed_runs,
                                             group_field, &grow);
        for (int i = 0; i < gcount; i++) {
            int found = 0;
            total += grow[i].count;
            for (int p = 0; p < np; p++) {
                if (strcmp(periods[p], grow[i].period) == 0) { found = 1; break; }
            }
            if (!found) {
                if (np >= npcap) {
                    int ncap = npcap ? npcap * 2 : 32;
                    char (*tmp)[32] = (char (*)[32])realloc(periods, (size_t)ncap * 32);
                    if (!tmp) break;
                    periods = tmp;
                    npcap = ncap;
                }
                str_copy(periods[np], grow[i].period, 32);
                np++;
            }
            found = -1;
            for (int g = 0; g < ng; g++) {
                if (_stricmp(gt[g].name, grow[i].label) == 0) { found = g; break; }
            }
            if (found < 0) {
                if (ng >= ngcap) {
                    int ncap = ngcap ? ngcap * 2 : 16;
                    GTot *tmp = (GTot *)realloc(gt, (size_t)ncap * sizeof(GTot));
                    if (!tmp) break;
                    gt = tmp;
                    ngcap = ncap;
                }
                memset(&gt[ng], 0, sizeof(gt[ng]));
                str_copy(gt[ng].name, grow[i].label, MAX_CHART_LABEL);
                gt[ng].total = grow[i].count;
                ng++;
            } else {
                gt[found].total += grow[i].count;
            }
        }
        for (int a = 0; a < ng; a++) {
            int best = a;
            for (int b = a + 1; b < ng; b++) {
                if (gt[b].total > gt[best].total) best = b;
            }
            if (best != a) {
                GTot swap = gt[a];
                gt[a] = gt[best];
                gt[best] = swap;
            }
        }
        for (int i = 0; i < gcount; i++) {
            char cnt[16];
            int r = listview_add_row(app->qr_table, i, grow[i].period);
            listview_set_item(app->qr_table, r, 1, grow[i].label);
            snprintf(cnt, sizeof(cnt), "%d", grow[i].count);
            listview_set_item(app->qr_table, r, 2, cnt);
        }

        ns = ng < MAX_CHART_SERIES ? ng : MAX_CHART_SERIES;
        n = np < MAX_CHART_ITEMS ? np : MAX_CHART_ITEMS;
        start = np - n;
        if (start < 0) start = 0;
        {
            char stats[512];
            snprintf(stats, sizeof(stats),
                     "Total: %d | Periods: %d | Groups: %d | Chart: top %d %s",
                     total, np, ng, ns, data_field);
            if (np > n && strlen(stats) + 28 < sizeof(stats)) {
                char extra[40];
                snprintf(extra, sizeof(extra), " | chart latest %d", n);
                strcat(stats, extra);
            }
            if (_stricmp(granularity, "Weekly") == 0 && strlen(stats) + 28 < sizeof(stats))
                strcat(stats, " | week starting Monday");
            if (sec_field && strlen(stats) + 48 < sizeof(stats))
                strcat(stats, " | Secondary applies to bar, pie, and Pareto");
            if (show_ma && ns > 1 && strlen(stats) + 48 < sizeof(stats))
                strcat(stats, " | Moving average follows the largest group");
            SetWindowTextA(app->qr_stats_label, stats);
        }

        if (ns > 0 && n > 0) {
            const char *labels[MAX_CHART_ITEMS];
            const char *snames[MAX_CHART_SERIES];
            const double *sp[MAX_CHART_SERIES];
            double series[MAX_CHART_SERIES][MAX_CHART_ITEMS];
            double line0[MAX_CHART_ITEMS];
            char title[128];
            memset(series, 0, sizeof(series));
            for (int i = 0; i < n; i++)
                labels[i] = periods[start + i];
            for (int s = 0; s < ns; s++) {
                snames[s] = gt[s].name;
                sp[s] = series[s];
                for (int i = 0; i < n; i++) {
                    int c = 0;
                    for (int r = 0; r < gcount; r++) {
                        if (strcmp(grow[r].period, periods[start + i]) == 0 &&
                            _stricmp(grow[r].label, gt[s].name) == 0) {
                            c = grow[r].count;
                            break;
                        }
                    }
                    series[s][i] = (double)c;
                }
            }
            if (ns <= 1)
                snprintf(title, sizeof(title), "%s over time", data_field);
            else
                snprintf(title, sizeof(title), "Top %d %s over time", ns, data_field);
            if (_stricmp(granularity, "Weekly") == 0) {
                if (strlen(title) + 26 < sizeof(title))
                    strcat(title, " (week starting Monday)");
            } else {
                char extra[40];
                snprintf(extra, sizeof(extra), " (%s)", granularity);
                if (strlen(title) + strlen(extra) < sizeof(title))
                    strcat(title, extra);
            }
            if (np > n) {
                char extra[40];
                snprintf(extra, sizeof(extra), " (latest %d of %d)", n, np);
                if (strlen(title) + strlen(extra) < sizeof(title))
                    strcat(title, extra);
            }
            chart_set_title(app->qr_chart, title);
            if (ns <= 1) {
                for (int i = 0; i < n; i++) line0[i] = series[0][i];
                chart_set_data(app->qr_chart, CHART_LINE, labels, line0, n);
            } else {
                chart_set_series(app->qr_chart, CHART_LINE, labels, n, snames, sp, ns);
                for (int i = 0; i < n; i++) line0[i] = series[0][i];
            }
            if (show_ma || show_forecast) {
                ChartOverlay ov;
                memset(&ov, 0, sizeof(ov));
                if (show_ma && n >= 3)
                    calc_moving_average(line0, n, 3, ov.ma_values, &ov.ma_count, &ov.ma_start_index);
                if (show_forecast && n >= 2)
                    calc_forecast(line0, n, 3, ov.forecast_values, &ov.forecast_count);
                if (ov.ma_count > 0 || ov.forecast_count > 0)
                    chart_set_overlay(app->qr_chart, &ov);
                else
                    chart_clear_overlay(app->qr_chart);
            } else {
                chart_clear_overlay(app->qr_chart);
            }
        } else {
            chart_clear(app->qr_chart);
            chart_set_title(app->qr_chart, "Quality Report — no data");
            if (gcount <= 0)
                listview_set_empty_message(app->qr_table,
                    "No data for these filters — try All or widen dates");
        }
        free(grow);
        free(gt);
        free(periods);
        return;
    }

    /* ── Non-line chart modes (Bar, Pie, Pareto) ────────────────────── */
    {
        char col_header[128];
        if (sec_field)
            snprintf(col_header, sizeof(col_header), "%.60s / %.60s", data_field, secondary_str);
        else
            str_copy(col_header, data_field, sizeof(col_header));
        listview_add_column(app->qr_table, 0, col_header, sec_field ? 300 : 200);
    }
    listview_add_column(app->qr_table, 1, "Count", 100);
    listview_add_column(app->qr_table, 2, "Percentage", 100);

    AggregateRow *rows = NULL;
    int count = db_aggregate_defects_ex(app->db, group_field, sec_field, sf, pf, sevf, catf,
                                         str_empty(date_from) ? NULL : date_from,
                                         str_empty(date_to) ? NULL : date_to,
                                         show_closed_runs, &rows);

    int total = 0;
    for (int i = 0; i < count; i++) total += rows[i].count;

    if (count <= 0) {
        listview_set_empty_message(app->qr_table,
            "No data for these filters — try All or widen dates");
        if (rows) free(rows);
        SetWindowTextA(app->qr_stats_label, "Total: 0 | No matching defects");
        chart_clear(app->qr_chart);
        chart_set_title(app->qr_chart, "Quality Report — no data");
        return;
    }

    for (int i = 0; i < count; i++) {
        int r = listview_add_row(app->qr_table, i, rows[i].label);
        char cnt[16], pct[16];
        snprintf(cnt, sizeof(cnt), "%d", rows[i].count);
        double p = total > 0 ? (double)rows[i].count / total * 100.0 : 0.0;
        snprintf(pct, sizeof(pct), "%.1f%%", p);
        listview_set_item(app->qr_table, r, 1, cnt);
        listview_set_item(app->qr_table, r, 2, pct);
    }

    /* Stats */
    char stats[256];
    double mean = count > 0 ? (double)total / count : 0;
    snprintf(stats, sizeof(stats), "Total: %d | Groups: %d | Mean: %.1f/group",
             total, count, mean);

    /* Pareto 80/20 analysis */
    if (ct == CHART_PARETO && show_pareto_line && count > 0 && total > 0) {
        /* Find the 80% threshold item count */
        double cum = 0;
        int idx80 = count - 1;
        for (int i = 0; i < count; i++) {
            cum += rows[i].count;
            if (cum / total * 100.0 >= 80.0) { idx80 = i; break; }
        }
        char extra[128];
        snprintf(extra, sizeof(extra), " | 80%%: top %d of %d %s(s)",
                 idx80 + 1, count, data_field);
        strncat(stats, extra, sizeof(stats) - strlen(stats) - 1);
    }
    SetWindowTextA(app->qr_stats_label, stats);

    /* Chart */
    if (count > 0) {
        const char *labels[MAX_CHART_ITEMS];
        double values[MAX_CHART_ITEMS];
        int n = count < MAX_CHART_ITEMS ? count : MAX_CHART_ITEMS;
        for (int i = 0; i < n; i++) {
            labels[i] = rows[i].label;
            values[i] = (double)rows[i].count;
        }
        {
            char title[128];
            if (sec_field)
                snprintf(title, sizeof(title), "%.40s by %.40s", data_field, secondary_str);
            else
                snprintf(title, sizeof(title), "%.80s", data_field);
            if (count > n) {
                char extra[40];
                snprintf(extra, sizeof(extra), " (top %d of %d)", n, count);
                if (strlen(title) + strlen(extra) < sizeof(title))
                    strcat(title, extra);
            }
            chart_set_title(app->qr_chart, title);
        }
        chart_clear_overlay(app->qr_chart);
        chart_set_data(app->qr_chart, ct, labels, values, n);
        if (ct == CHART_PARETO)
            chart_set_threshold_line(app->qr_chart, show_pareto_line);
    } else {
        chart_clear(app->qr_chart);
    }

    if (rows) free(rows);
}

void set_clear_quality_filters(AppState *app)
{
    SendMessageA(app->qr_data_field, CB_SETCURSEL, 0, 0);
    SendMessageA(app->qr_filter_value, CB_SETCURSEL, 0, 0);
    SendMessageA(app->qr_secondary_field, CB_SETCURSEL, 0, 0);
    SendMessageA(app->qr_severity_filter, CB_SETCURSEL, 0, 0);
    SendMessageA(app->qr_status_filter, CB_SETCURSEL, 0, 0);
    SendMessageA(app->qr_category_filter, CB_SETCURSEL, 0, 0);
    SendMessageA(app->qr_date_from, DTM_SETSYSTEMTIME, GDT_NONE, 0);
    SendMessageA(app->qr_date_to, DTM_SETSYSTEMTIME, GDT_NONE, 0);
    if (app->qr_range)
        SendMessageA(app->qr_range, CB_SETCURSEL, 0, 0);
    SendMessageA(app->qr_chk_moving_avg, BM_SETCHECK, BST_UNCHECKED, 0);
    SendMessageA(app->qr_chk_forecast, BM_SETCHECK, BST_UNCHECKED, 0);
    SendMessageA(app->qr_chk_pareto_line, BM_SETCHECK, BST_CHECKED, 0);
    /* Null-safe: Quality Report tab is hidden for non-QCM Admin. */
    if (app->qr_chk_closed_runs)
        SendMessageA(app->qr_chk_closed_runs, BM_SETCHECK, BST_UNCHECKED, 0);
    listview_clear(app->qr_table);
    SetWindowTextA(app->qr_stats_label, "");
    chart_clear(app->qr_chart);
}

void set_export_quality_chart(AppState *app)
{
    char *path = show_save_file_dialog(app->hwnd_main,
        "BMP Images\0*.bmp\0All Files\0*.*\0", "Export Chart Image");
    if (!path) return;

    char filepath[MAX_PATH_LEN];
    str_copy(filepath, path, MAX_PATH_LEN);
    ensure_extension(filepath, sizeof(filepath), ".bmp");

    if (!chart_export_bitmap(app->qr_chart, filepath)) {
        show_error(app->hwnd_main, "Failed to export chart. Generate a report first.");
        return;
    }

    {
        char csv_path[MAX_PATH_LEN];
        char msg[MAX_PATH_LEN * 2 + 160];
        int csv_rc = -1;
        if (path_with_suffix(filepath, "_data", ".csv", csv_path, (int)sizeof(csv_path)))
            csv_rc = listview_write_csv(app->qr_table, csv_path);
        if (csv_rc == 1) {
            snprintf(msg, sizeof(msg),
                     "Chart image:\n%s\n\nData table:\n%s", filepath, csv_path);
        } else {
            snprintf(msg, sizeof(msg),
                     "Chart image:\n%s\n\nThe data table was not saved. Generate a report first.",
                     filepath);
        }
        show_info(app->hwnd_main, msg);
    }
}

/* Draw text that wraps inside max_w. Returns the height used. */
static int print_wrapped(HDC hdc, int x, int y, int max_w, const char *text)
{
    RECT rc;
    int h;
    if (!text || !text[0] || max_w < 8) return 0;
    rc.left = x;
    rc.top = y;
    rc.right = x + max_w;
    rc.bottom = y + 1;
    h = DrawTextA(hdc, text, -1, &rc, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
    if (h < 1) h = 1;
    rc.bottom = y + h;
    DrawTextA(hdc, text, -1, &rc, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    return h;
}

void set_print_quality_report(AppState *app)
{
    if (!app->qr_table || listview_get_count(app->qr_table) < 0) {
        show_error(app->hwnd_main, "Generate a report first.");
        return;
    }

    PRINTDLGA pd;
    memset(&pd, 0, sizeof(pd));
    pd.lStructSize = sizeof(pd);
    pd.hwndOwner = app->hwnd_main;
    pd.Flags = PD_RETURNDC | PD_NOSELECTION | PD_NOPAGENUMS | PD_HIDEPRINTTOFILE;
    if (!PrintDlgA(&pd) || !pd.hDC)
        return;

    HDC hdc = pd.hDC;
    DOCINFOA di;
    memset(&di, 0, sizeof(di));
    di.cbSize = sizeof(di);
    di.lpszDocName = "SWQ Quality Report";

    if (StartDocA(hdc, &di) <= 0) {
        DeleteDC(hdc);
        show_error(app->hwnd_main, "Could not start the print job.");
        return;
    }

    int page_w = GetDeviceCaps(hdc, HORZRES);
    int page_h = GetDeviceCaps(hdc, VERTRES);
    int dpi_y = GetDeviceCaps(hdc, LOGPIXELSY);
    int margin = dpi_y / 5;
    int line_h = MulDiv(14, dpi_y, 72);
    int y = margin;

    HFONT title_font = CreateFontA(-MulDiv(16, dpi_y, 72), 0, 0, 0, FW_BOLD,
        FALSE, FALSE, FALSE, ANSI_CHARSET, 0, 0, CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    HFONT body_font = CreateFontA(-MulDiv(10, dpi_y, 72), 0, 0, 0, FW_NORMAL,
        FALSE, FALSE, FALSE, ANSI_CHARSET, 0, 0, CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");

    char temp_path[MAX_PATH_LEN];
    bool have_chart = false;
    if (GetTempPathA(MAX_PATH_LEN, temp_path)) {
        strncat(temp_path, "swq_qr_chart.bmp", sizeof(temp_path) - strlen(temp_path) - 1);
        have_chart = chart_export_bitmap(app->qr_chart, temp_path);
    }

    int rows = listview_get_count(app->qr_table);
    HWND hdr = ListView_GetHeader(app->qr_table);
    int cols = hdr ? Header_GetItemCount(hdr) : 0;
    if (cols > 8) cols = 8;
    if (cols < 1) cols = 1;
    int col_w = (page_w - 2 * margin) / cols;

    StartPage(hdc);
    HFONT oldf = (HFONT)SelectObject(hdc, title_font);
    SetBkMode(hdc, TRANSPARENT);
    TextOutA(hdc, margin, y, "SWQ Quality Report", 18);
    y += line_h + line_h / 2;

    SelectObject(hdc, body_font);
    char stats[512] = "";
    if (app->qr_stats_label)
        GetWindowTextA(app->qr_stats_label, stats, sizeof(stats));
    if (stats[0])
        y += print_wrapped(hdc, margin, y, page_w - 2 * margin, stats);
    y += line_h / 2;

    /* Header row */
    for (int c = 0; c < cols; c++) {
        char htxt[64] = "";
        HDITEMA hdi;
        memset(&hdi, 0, sizeof(hdi));
        hdi.mask = HDI_TEXT;
        hdi.pszText = htxt;
        hdi.cchTextMax = (int)sizeof(htxt);
        SendMessageA(hdr, HDM_GETITEMA, c, (LPARAM)&hdi);
        TextOutA(hdc, margin + c * col_w, y, htxt, (int)strlen(htxt));
    }
    y += line_h;

    int chart_h = have_chart ? page_h / 3 : 0;
    int footer = margin + (have_chart ? chart_h + line_h : 0);

    for (int r = 0; r < rows; r++) {
        if (y + line_h > page_h - footer) {
            if (have_chart) {
                HBITMAP bmp = (HBITMAP)LoadImageA(NULL, temp_path, IMAGE_BITMAP, 0, 0,
                    LR_LOADFROMFILE | LR_CREATEDIBSECTION);
                if (bmp) {
                    HDC mem = CreateCompatibleDC(hdc);
                    HBITMAP oldb = (HBITMAP)SelectObject(mem, bmp);
                    BITMAP bm;
                    GetObject(bmp, sizeof(bm), &bm);
                    int cw = page_w - 2 * margin;
                    int ch = chart_h;
                    StretchBlt(hdc, margin, page_h - margin - ch, cw, ch,
                               mem, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);
                    SelectObject(mem, oldb);
                    DeleteDC(mem);
                    DeleteObject(bmp);
                }
            }
            EndPage(hdc);
            StartPage(hdc);
            SelectObject(hdc, body_font);
            SetBkMode(hdc, TRANSPARENT);
            y = margin;
        }
        for (int c = 0; c < cols; c++) {
            char cell[128];
            listview_get_item_text(app->qr_table, r, c, cell, sizeof(cell));
            TextOutA(hdc, margin + c * col_w, y, cell, (int)strlen(cell));
        }
        y += line_h;
    }

    if (have_chart) {
        HBITMAP bmp = (HBITMAP)LoadImageA(NULL, temp_path, IMAGE_BITMAP, 0, 0,
            LR_LOADFROMFILE | LR_CREATEDIBSECTION);
        if (bmp) {
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP oldb = (HBITMAP)SelectObject(mem, bmp);
            BITMAP bm;
            GetObject(bmp, sizeof(bm), &bm);
            int cw = page_w - 2 * margin;
            int ch = chart_h;
            int cy = page_h - margin - ch;
            if (cy < y + line_h) {
                EndPage(hdc);
                StartPage(hdc);
                SetBkMode(hdc, TRANSPARENT);
                cy = margin;
            }
            StretchBlt(hdc, margin, cy, cw, ch, mem, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);
            SelectObject(mem, oldb);
            DeleteDC(mem);
            DeleteObject(bmp);
        }
    }

    EndPage(hdc);
    EndDoc(hdc);
    SelectObject(hdc, oldf);
    DeleteObject(title_font);
    DeleteObject(body_font);
    DeleteDC(hdc);
    if (pd.hDevMode) GlobalFree(pd.hDevMode);
    if (pd.hDevNames) GlobalFree(pd.hDevNames);
}

void set_preview_quality_report(AppState *app)
{
    if (!app->qr_table) {
        show_error(app->hwnd_main, "Generate a report first.");
        return;
    }
    int rows = listview_get_count(app->qr_table);
    int dw = dpi_scale(720), dh = dpi_scale(500);
    HWND dlg = CreateWindowExA(WS_EX_DLGMODALFRAME, MODAL_POPUP_CLASS,
        "Quality Report Preview",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, dw, dh,
        app->hwnd_main, NULL, app->hInstance, NULL);
    if (!dlg) {
        show_error(app->hwnd_main, "Failed to open preview.");
        return;
    }
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    MoveWindow(dlg, (sw - dw) / 2, (sh - dh) / 2, dw, dh, TRUE);

    CreateWindowExA(0, "STATIC",
        "On-screen preview (no printer required). Print opens the Windows dialog — "
        "choose Microsoft Print to PDF if you have no paper printer.",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(10), dpi_scale(8), dpi_scale(700), dpi_scale(36), dlg, NULL, NULL, NULL);

    HWND lv = create_listview(dlg, 10, 50, 690, 360, 3000);
    HWND hdr = ListView_GetHeader(app->qr_table);
    int cols = hdr ? Header_GetItemCount(hdr) : 0;
    if (cols > 8) cols = 8;
    for (int c = 0; c < cols; c++) {
        char htxt[64] = "";
        HDITEMA hdi;
        memset(&hdi, 0, sizeof(hdi));
        hdi.mask = HDI_TEXT;
        hdi.pszText = htxt;
        hdi.cchTextMax = (int)sizeof(htxt);
        SendMessageA(hdr, HDM_GETITEMA, c, (LPARAM)&hdi);
        listview_add_column(lv, c, htxt, 80);
    }
    for (int r = 0; r < rows; r++) {
        char cell[128];
        listview_get_item_text(app->qr_table, r, 0, cell, sizeof(cell));
        int row = listview_add_row(lv, r, cell);
        for (int c = 1; c < cols; c++) {
            listview_get_item_text(app->qr_table, r, c, cell, sizeof(cell));
            listview_set_item(lv, row, c, cell);
        }
    }

    CreateWindowExA(0, "BUTTON", "Print...",
        WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
        dpi_scale(220), dpi_scale(430), dpi_scale(100), dpi_scale(28),
        dlg, (HMENU)(intptr_t)IDOK, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Close",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(340), dpi_scale(430), dpi_scale(100), dpi_scale(28),
        dlg, (HMENU)(intptr_t)IDCANCEL, NULL, NULL);

    EnableWindow(app->hwnd_main, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    SetForegroundWindow(dlg);

    MSG m;
    while (GetMessage(&m, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;
        if (m.message == WM_APP) {
            if (LOWORD(m.wParam) == IDOK) {
                if (IsWindow(dlg)) DestroyWindow(dlg);
                EnableWindow(app->hwnd_main, TRUE);
                set_print_quality_report(app);
                return;
            }
            if (LOWORD(m.wParam) == IDCANCEL) break;
        }
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) break;
        if (!IsDialogMessageA(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }
    if (IsWindow(dlg)) DestroyWindow(dlg);
    EnableWindow(app->hwnd_main, TRUE);
    SetForegroundWindow(app->hwnd_main);
}

void set_export_quality_data(AppState *app)
{
    char *path = show_save_file_dialog(app->hwnd_main,
        "CSV Files\0*.csv\0All Files\0*.*\0", "Export Quality Data");
    if (!path) return;

    char filepath[MAX_PATH_LEN];
    char bmp_path[MAX_PATH_LEN];
    char msg[MAX_PATH_LEN * 2 + 180];
    int csv_rc;
    bool have_chart = false;

    str_copy(filepath, path, MAX_PATH_LEN);
    ensure_extension(filepath, sizeof(filepath), ".csv");

    csv_rc = listview_write_csv(app->qr_table, filepath);
    if (csv_rc < 0) {
        show_error(app->hwnd_main, "Generate a report first.");
        return;
    }
    if (csv_rc == 0) {
        show_error(app->hwnd_main, "Failed to create file.");
        return;
    }

    if (path_with_suffix(filepath, "_chart", ".bmp", bmp_path, (int)sizeof(bmp_path)))
        have_chart = chart_export_bitmap(app->qr_chart, bmp_path);

    if (have_chart) {
        snprintf(msg, sizeof(msg),
                 "Data table:\n%s\n\nChart image:\n%s", filepath, bmp_path);
    } else {
        snprintf(msg, sizeof(msg),
                 "Data table:\n%s\n\nThe chart image was not saved. Generate a report first.",
                 filepath);
    }
    show_info(app->hwnd_main, msg);
}

void set_show_audit_report(AppState *app)
{
    AuditEntry *entries = NULL;
    int count = db_fetch_audit_log(app->db, &entries);

    /* Display in quality report table */
    listview_clear(app->qr_table);
    while (SendMessageA(app->qr_table, LVM_DELETECOLUMN, 0, 0)) {}
    listview_add_column(app->qr_table, 0, "ID", 50);
    listview_add_column(app->qr_table, 1, "Defect", 60);
    listview_add_column(app->qr_table, 2, "Action", 120);
    listview_add_column(app->qr_table, 3, "User", 60);
    listview_add_column(app->qr_table, 4, "Timestamp", 140);
    listview_add_column(app->qr_table, 5, "Details", 350);

    for (int i = 0; i < count; i++) {
        char id_str[16], did_str[16];
        snprintf(id_str, sizeof(id_str), "%d", entries[i].id);
        snprintf(did_str, sizeof(did_str), "%d", entries[i].defect_id);
        int r = listview_add_row(app->qr_table, i, id_str);
        listview_set_item(app->qr_table, r, 1, did_str);
        listview_set_item(app->qr_table, r, 2, entries[i].action);
        listview_set_item(app->qr_table, r, 3, entries[i].user);
        listview_set_item(app->qr_table, r, 4, entries[i].timestamp);
        listview_set_item(app->qr_table, r, 5, entries[i].details);
    }

    char stats[64];
    snprintf(stats, sizeof(stats), "Audit log: %d entries", count);
    SetWindowTextA(app->qr_stats_label, stats);

    if (entries) free(entries);
}
