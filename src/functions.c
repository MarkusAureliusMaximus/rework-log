/*
 * functions.c - Core defect tracking operations for SWQ Rework/Defect Log
 */

#include "../include/functions.h"
#include "../include/constants.h"
#include "../include/database.h"
#include "../include/gui.h"
#include "../include/chart.h"
#include "../include/utils.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <stdint.h>

#define UNDO_MAX 20
#define UNDO_EDIT 1
#define UNDO_STATUS 2

typedef struct {
    int kind;
    int defect_id;
    DefectEntry before;
    DefectEntry after;
    char status_before[64];
    char status_after[64];
    char closed_before[64];
    char closed_after[64];
    int parts_valid;
    DefectPart parts_before[MAX_DEFECT_PARTS];
    int parts_before_n;
    DefectPart parts_after[MAX_DEFECT_PARTS];
    int parts_after_n;
} UndoItem;

static UndoItem s_undo[UNDO_MAX];
static int s_undo_len;
static int s_undo_cur;

static void undo_push(const UndoItem *it)
{
    if (s_undo_cur < s_undo_len)
        s_undo_len = s_undo_cur;
    if (s_undo_len >= UNDO_MAX) {
        memmove(&s_undo[0], &s_undo[1], sizeof(UndoItem) * (UNDO_MAX - 1));
        s_undo_len = UNDO_MAX - 1;
        s_undo_cur = s_undo_len;
    }
    s_undo[s_undo_len] = *it;
    s_undo_len++;
    s_undo_cur = s_undo_len;
}

static void undo_copy_parts(DefectPart *dst, int *dn, const DefectPart *src, int sn)
{
    if (sn < 0) sn = 0;
    if (sn > MAX_DEFECT_PARTS) sn = MAX_DEFECT_PARTS;
    memset(dst, 0, sizeof(DefectPart) * MAX_DEFECT_PARTS);
    if (src && sn > 0)
        memcpy(dst, src, sizeof(DefectPart) * (size_t)sn);
    *dn = sn;
}

static void undo_push_edit(int defect_id, const DefectEntry *before, const DefectEntry *after,
                           const DefectPart *parts_before, int parts_before_n,
                           const DefectPart *parts_after, int parts_after_n)
{
    UndoItem it;
    memset(&it, 0, sizeof(it));
    it.kind = UNDO_EDIT;
    it.defect_id = defect_id;
    if (before) it.before = *before;
    if (after) it.after = *after;
    it.parts_valid = 1;
    undo_copy_parts(it.parts_before, &it.parts_before_n, parts_before, parts_before_n);
    undo_copy_parts(it.parts_after, &it.parts_after_n, parts_after, parts_after_n);
    undo_push(&it);
}

static void undo_push_status(int defect_id, const char *before, const char *after,
                             const char *closed_before, const char *closed_after)
{
    UndoItem it;
    memset(&it, 0, sizeof(it));
    it.kind = UNDO_STATUS;
    it.defect_id = defect_id;
    str_copy(it.status_before, before ? before : "", sizeof(it.status_before));
    str_copy(it.status_after, after ? after : "", sizeof(it.status_after));
    str_copy(it.closed_before, closed_before ? closed_before : "", sizeof(it.closed_before));
    str_copy(it.closed_after, closed_after ? closed_after : "", sizeof(it.closed_after));
    undo_push(&it);
}

/* ──── Toggle Custom Entry ────────────────────────────────────────────────── */

void fn_toggle_custom_entry(HWND combo, HWND edit)
{
    char text[MAX_NAME_LEN];
    combo_get_text(combo, text, sizeof(text));
    if (_stricmp(text, "Other") == 0) {
        ShowWindow(edit, SW_SHOW);
        SetFocus(edit);
    } else {
        ShowWindow(edit, SW_HIDE);
        SetWindowTextA(edit, "");
    }
}

/* ──── Stage Cascading Update ─────────────────────────────────────────────── */

/* Show the paired name box when the combo is Other. focus is false when the
   product change must leave the caret in the product name box. */
static void custom_entry_set(HWND combo, HWND edit, bool focus)
{
    char text[MAX_NAME_LEN];
    if (!combo || !edit) return;
    combo_get_text(combo, text, sizeof(text));
    if (_stricmp(text, "Other") == 0) {
        ShowWindow(edit, SW_SHOW);
        if (focus) SetFocus(edit);
    } else {
        ShowWindow(edit, SW_HIDE);
        SetWindowTextA(edit, "");
    }
}

static void combo_only_other(HWND combo)
{
    if (!combo) return;
    SendMessageA(combo, CB_RESETCONTENT, 0, 0);
    SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)"Other");
    SendMessageA(combo, CB_SETCURSEL, 0, 0);
}

void fn_update_log_stages(AppState *app)
{
    char product[MAX_NAME_LEN];
    char keep_stage[MAX_NAME_LEN];
    char keep_source[MAX_NAME_LEN];
    combo_get_text(app->log_product, product, sizeof(product));

    if (str_empty(product)) {
        combo_clear(app->log_stage_found);
        combo_clear(app->log_suspected);
        custom_entry_set(app->log_stage_found, app->log_custom_stage, false);
        custom_entry_set(app->log_suspected, app->log_custom_suspect, false);
        return;
    }

    /* Other is a sentinel, not a catalog product. Keep any name already typed
       and do not move focus off the product name box. */
    if (_stricmp(product, "Other") == 0) {
        combo_only_other(app->log_stage_found);
        combo_only_other(app->log_suspected);
        ShowWindow(app->log_custom_stage, SW_SHOW);
        ShowWindow(app->log_custom_suspect, SW_SHOW);
        return;
    }

    combo_get_text(app->log_stage_found, keep_stage, sizeof(keep_stage));
    combo_get_text(app->log_suspected, keep_source, sizeof(keep_source));

    gui_populate_stages(app, app->log_stage_found, product);
    SendMessageA(app->log_stage_found, CB_ADDSTRING, 0, (LPARAM)"Other");
    gui_populate_stages(app, app->log_suspected, product);
    SendMessageA(app->log_suspected, CB_ADDSTRING, 0, (LPARAM)"Other");

    if (_stricmp(keep_stage, "Other") == 0)
        combo_set_text(app->log_stage_found, "Other");
    if (_stricmp(keep_source, "Other") == 0)
        combo_set_text(app->log_suspected, "Other");

    custom_entry_set(app->log_stage_found, app->log_custom_stage, false);
    custom_entry_set(app->log_suspected, app->log_custom_suspect, false);
}

/* ──── Attachment Selection ───────────────────────────────────────────────── */

void fn_select_attachment(AppState *app, HWND path_edit)
{
    char *file = show_open_file_dialog(app->hwnd_main,
        "Allowed attachments\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.pdf;*.txt;*.csv;*.doc;*.docx;*.xls;*.xlsx;*.msg;*.log\0"
        "All Files\0*.*\0",
        "Select Attachment");
    if (!file) return;

    char err[256];
    if (!attachment_is_allowed(file, err, sizeof(err))) {
        show_error(app->hwnd_main, err);
        return;
    }
    SetWindowTextA(path_edit, file);
}

static bool copy_and_record_attachment(AppState *app, HWND parent, int defect_id,
                                       const char *src)
{
    char att_err[256];
    if (!attachment_is_allowed(src, att_err, sizeof(att_err))) {
        show_error(parent, att_err);
        return false;
    }

    char dest[MAX_PATH_LEN];
    char attachments_dir[MAX_PATH_LEN];
    build_path(attachments_dir, MAX_PATH_LEN, app->base_path, ATTACHMENTS_DIR);
    ensure_directory(attachments_dir);

    char *basename = strrchr(src, '\\');
    if (!basename) basename = strrchr(src, '/');
    basename = basename ? basename + 1 : (char *)src;

    char ts[64];
    get_current_timestamp(ts, sizeof(ts));
    for (char *p = ts; *p; p++) {
        if (*p == ':' || *p == ' ') *p = '_';
    }
    char unique_name[MAX_PATH_LEN + 128];
    snprintf(unique_name, sizeof(unique_name), "%d_%s_%s", defect_id, ts, basename);
    build_path(dest, MAX_PATH_LEN, attachments_dir, unique_name);

    if (!copy_file_safe(src, dest)) {
        show_error(parent, "Attachment copy failed.");
        return false;
    }
    if (!db_add_attachment(app->db, defect_id, dest, app->current_user)) {
        show_error(parent, "Attachment copied but could not be recorded.");
        return false;
    }
    db_add_audit(app->db, defect_id, 0, "ADD_ATTACHMENT", app->current_user, dest);
    return true;
}

void fn_add_attachment_to_defect(AppState *app, HWND parent, int defect_id)
{
    if (!app || defect_id <= 0) return;
    HWND owner = parent ? parent : app->hwnd_main;
    char *file = show_open_file_dialog(owner,
        "Allowed attachments\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.pdf;*.txt;*.csv;*.doc;*.docx;*.xls;*.xlsx;*.msg;*.log\0"
        "All Files\0*.*\0",
        "Select Attachment");
    if (!file) return;
    copy_and_record_attachment(app, owner, defect_id, file);
}

/* ──── Log tab pending board / QR codes ───────────────────────────────────── */

static void log_refresh_board_list(AppState *app)
{
    if (!app->log_board_list) return;
    SendMessageA(app->log_board_list, LB_RESETCONTENT, 0, 0);
    for (int i = 0; i < app->pending_board_count; i++)
        SendMessageA(app->log_board_list, LB_ADDSTRING, 0, (LPARAM)app->pending_board_codes[i]);
}

void fn_log_clear_pending_board_codes(AppState *app)
{
    app->pending_board_count = 0;
    memset(app->pending_board_codes, 0, sizeof(app->pending_board_codes));
    log_refresh_board_list(app);
    if (app->log_board_code)
        SetWindowTextA(app->log_board_code, "");
}

void fn_log_add_pending_board_code(AppState *app)
{
    char code[MAX_BOARD_CODE_LEN];
    if (!app->log_board_code) return;
    GetWindowTextA(app->log_board_code, code, sizeof(code));
    str_trim(code);
    if (str_empty(code)) return;
    if (!validate_board_code(code)) {
        show_error(app->hwnd_main,
            "Board code is empty, too long (max 127), or contains control characters.");
        return;
    }
    for (int i = 0; i < app->pending_board_count; i++) {
        if (_stricmp(app->pending_board_codes[i], code) == 0) {
            SetWindowTextA(app->log_board_code, "");
            return;
        }
    }
    if (app->pending_board_count >= MAX_PENDING_BOARD_CODES) {
        show_error(app->hwnd_main, "Too many board codes on this defect (max 16).");
        return;
    }
    str_copy(app->pending_board_codes[app->pending_board_count], code, MAX_BOARD_CODE_LEN);
    app->pending_board_count++;
    log_refresh_board_list(app);
    SetWindowTextA(app->log_board_code, "");
}

void fn_log_remove_pending_board_code(AppState *app)
{
    if (!app->log_board_list) return;
    int sel = (int)SendMessageA(app->log_board_list, LB_GETCURSEL, 0, 0);
    if (sel < 0 || sel >= app->pending_board_count) return;
    for (int i = sel; i < app->pending_board_count - 1; i++)
        str_copy(app->pending_board_codes[i], app->pending_board_codes[i + 1], MAX_BOARD_CODE_LEN);
    app->pending_board_count--;
    app->pending_board_codes[app->pending_board_count][0] = '\0';
    log_refresh_board_list(app);
}

void fn_log_resolve_serial_field(AppState *app)
{
    char typed[MAX_BOARD_CODE_LEN];
    char canon[MAX_SERIAL_LEN];
    if (!app->log_serial) return;
    GetWindowTextA(app->log_serial, typed, sizeof(typed));
    str_trim(typed);
    if (str_empty(typed)) return;
    if (db_resolve_serial_code(app->db, typed, canon, sizeof(canon)))
        SetWindowTextA(app->log_serial, canon);
}

/* ──── Parts list ─────────────────────────────────────────────────────────── */

static int parts_blank_pair(const char *comp, const char *part)
{
    return (!comp || !comp[0]) && (!part || !part[0]);
}

static int parts_same_pair(const DefectPart *a, const char *comp, const char *part)
{
    if (!a) return 0;
    return _stricmp(a->component, comp ? comp : "") == 0 &&
           _stricmp(a->part_number, part ? part : "") == 0;
}

static void parts_format_row(const DefectPart *p, char *out, int out_len)
{
    if (!out || out_len <= 0) return;
    out[0] = '\0';
    if (!p) return;
    if (p->component[0] && p->part_number[0])
        snprintf(out, (size_t)out_len, "%s | %s", p->component, p->part_number);
    else if (p->component[0])
        snprintf(out, (size_t)out_len, "%s", p->component);
    else
        snprintf(out, (size_t)out_len, "%s", p->part_number);
}

static const char *entry_component_text(const DefectEntry *e)
{
    if (e && e->component_list[0]) return e->component_list;
    return e ? e->component : "";
}

static const char *entry_part_text(const DefectEntry *e)
{
    if (e && e->part_list[0]) return e->part_list;
    return e ? e->part_number : "";
}

static void log_refresh_parts(AppState *app)
{
    int i;
    if (!app || !app->log_parts_list) return;
    SendMessageA(app->log_parts_list, LB_RESETCONTENT, 0, 0);
    for (i = 0; i < app->pending_part_count; i++) {
        char line[MAX_COMPONENT_LEN + MAX_PART_NUMBER_LEN + 8];
        parts_format_row(&app->pending_parts[i], line, (int)sizeof(line));
        SendMessageA(app->log_parts_list, LB_ADDSTRING, 0, (LPARAM)line);
    }
}

/* Read the two boxes. Blank/blank is success with empty strings.
   A bad character fails and writes err. */
static int parts_read_boxes(HWND comp_combo, HWND part_combo,
                            char *comp, int comp_len, char *part, int part_len,
                            char *err, int err_len)
{
    char comp_raw[MAX_COMPONENT_LEN], part_raw[MAX_PART_NUMBER_LEN];
    char comp_key[MAX_COMPONENT_LEN], part_key[MAX_PART_NUMBER_LEN];
    comp_raw[0] = '\0';
    part_raw[0] = '\0';
    if (comp) comp[0] = '\0';
    if (part) part[0] = '\0';
    if (comp_combo) GetWindowTextA(comp_combo, comp_raw, (int)sizeof(comp_raw));
    if (part_combo) GetWindowTextA(part_combo, part_raw, (int)sizeof(part_raw));
    if (!component_canonicalize(comp_raw, comp, comp_len, comp_key, (int)sizeof(comp_key))) {
        if (err && err_len > 0)
            str_copy(err, "Component may use letters, digits, spaces, and - _ / . only.", err_len);
        return 0;
    }
    if (!component_canonicalize(part_raw, part, part_len, part_key, (int)sizeof(part_key))) {
        if (err && err_len > 0)
            str_copy(err, "Part number may use letters, digits, spaces, and - _ / . only.", err_len);
        return 0;
    }
    return 1;
}

/* Append the typed pair unless both sides are blank or it matches the last row. */
static int parts_append_typed(DefectPart *list, int *count,
                              const char *comp, const char *part,
                              char *err, int err_len)
{
    if (!list || !count) return 0;
    if (parts_blank_pair(comp, part)) return 1;
    if (*count > 0 && parts_same_pair(&list[*count - 1], comp, part))
        return 1;
    if (*count >= MAX_DEFECT_PARTS) {
        if (err && err_len > 0)
            str_copy(err, "This defect can hold 8 parts. Remove one to add another.", err_len);
        return 0;
    }
    memset(&list[*count], 0, sizeof(list[*count]));
    str_copy(list[*count].component, comp ? comp : "", MAX_COMPONENT_LEN);
    str_copy(list[*count].part_number, part ? part : "", MAX_PART_NUMBER_LEN);
    (*count)++;
    return 1;
}

static int parts_remember_all(sqlite3 *db, DefectPart *list, int count, char *err, int err_len)
{
    int i;
    for (i = 0; i < count; i++) {
        if (list[i].component[0]) {
            char canon[MAX_COMPONENT_LEN];
            if (!db_remember_component(db, list[i].component, canon, (int)sizeof(canon))) {
                if (err && err_len > 0)
                    str_copy(err, "Could not save that component name.", err_len);
                return 0;
            }
            str_copy(list[i].component, canon, MAX_COMPONENT_LEN);
        }
        if (list[i].part_number[0]) {
            char canon[MAX_PART_NUMBER_LEN];
            if (!db_remember_part_number(db, list[i].part_number, canon, (int)sizeof(canon))) {
                if (err && err_len > 0)
                    str_copy(err, "Could not save that part number.", err_len);
                return 0;
            }
            str_copy(list[i].part_number, canon, MAX_PART_NUMBER_LEN);
        }
    }
    return 1;
}

void fn_log_add_pending_part(AppState *app)
{
    char comp[MAX_COMPONENT_LEN], part[MAX_PART_NUMBER_LEN], err[160];
    if (!app) return;
    err[0] = '\0';
    if (!parts_read_boxes(app->log_component, app->log_part_number,
                          comp, (int)sizeof(comp), part, (int)sizeof(part),
                          err, (int)sizeof(err))) {
        show_error(app->hwnd_main, err);
        return;
    }
    if (parts_blank_pair(comp, part)) {
        show_error(app->hwnd_main, "Enter a component, a part number, or both.");
        return;
    }
    if (!parts_append_typed(app->pending_parts, &app->pending_part_count,
                            comp, part, err, (int)sizeof(err))) {
        show_error(app->hwnd_main, err[0] ? err : "Could not add that part.");
        return;
    }
    if (app->log_component) SetWindowTextA(app->log_component, "");
    if (app->log_part_number) SetWindowTextA(app->log_part_number, "");
    log_refresh_parts(app);
}

void fn_log_remove_pending_part(AppState *app)
{
    int sel, i;
    if (!app || !app->log_parts_list) return;
    sel = (int)SendMessageA(app->log_parts_list, LB_GETCURSEL, 0, 0);
    if (sel < 0 || sel >= app->pending_part_count) {
        show_error(app->hwnd_main, "Select a part to remove.");
        return;
    }
    for (i = sel; i < app->pending_part_count - 1; i++)
        app->pending_parts[i] = app->pending_parts[i + 1];
    app->pending_part_count--;
    memset(&app->pending_parts[app->pending_part_count], 0, sizeof(DefectPart));
    log_refresh_parts(app);
}

/* ──── Log Defect ─────────────────────────────────────────────────────────── */

void fn_log_defect(AppState *app)
{
    DefectEntry entry;
    memset(&entry, 0, sizeof(entry));

    /* Product */
    char product_text[MAX_NAME_LEN];
    combo_get_text(app->log_product, product_text, sizeof(product_text));
    if (str_empty(product_text)) {
        show_error(app->hwnd_main, "Please select a product.");
        return;
    }
    if (_stricmp(product_text, "Other") == 0) {
        GetWindowTextA(app->log_custom_product, entry.custom_product, MAX_NAME_LEN);
        str_trim(entry.custom_product);
        if (str_empty(entry.custom_product)) {
            show_error(app->hwnd_main, "Please enter a custom product name.");
            return;
        }
    } else {
        entry.product_id = db_get_product_id(app->db, product_text);
        if (entry.product_id <= 0) {
            show_error(app->hwnd_main,
                "Selected product was not found in the catalog.\n"
                "Refresh and try again, or choose Other and enter a custom name.");
            return;
        }
    }

    /* Stage Found */
    char stage_text[MAX_NAME_LEN];
    combo_get_text(app->log_stage_found, stage_text, sizeof(stage_text));
    if (_stricmp(stage_text, "Other") == 0) {
        GetWindowTextA(app->log_custom_stage, entry.custom_stage_found, MAX_NAME_LEN);
        str_trim(entry.custom_stage_found);
        if (str_empty(entry.custom_stage_found)) {
            show_error(app->hwnd_main, "Please enter the stage found.");
            return;
        }
    } else if (!str_empty(stage_text) && entry.product_id > 0) {
        entry.stage_found_id = db_get_stage_id(app->db, stage_text, entry.product_id);
        if (entry.stage_found_id <= 0) {
            show_error(app->hwnd_main, "Stage was not found for this product.");
            return;
        }
    }

    /* Suspected Source */
    char suspected_text[MAX_NAME_LEN];
    combo_get_text(app->log_suspected, suspected_text, sizeof(suspected_text));
    if (_stricmp(suspected_text, "Other") == 0) {
        GetWindowTextA(app->log_custom_suspect, entry.custom_suspected_stage, MAX_NAME_LEN);
        str_trim(entry.custom_suspected_stage);
        if (str_empty(entry.custom_suspected_stage)) {
            show_error(app->hwnd_main, "Please enter the suspected source.");
            return;
        }
    } else if (!str_empty(suspected_text) && entry.product_id > 0) {
        entry.suspected_stage_id = db_get_stage_id(app->db, suspected_text, entry.product_id);
        if (entry.suspected_stage_id <= 0) {
            show_error(app->hwnd_main, "Suspected source was not found for this product.");
            return;
        }
    }

    /* Category */
    char category_text[MAX_NAME_LEN];
    combo_get_text(app->log_category, category_text, sizeof(category_text));
    if (_stricmp(category_text, "Other") == 0) {
        GetWindowTextA(app->log_custom_category, entry.custom_suspected_category, MAX_NAME_LEN);
        str_trim(entry.custom_suspected_category);
        if (str_empty(entry.custom_suspected_category)) {
            show_error(app->hwnd_main, "Please enter the category.");
            return;
        }
    } else if (!str_empty(category_text)) {
        entry.suspected_category_id = db_get_category_id(app->db, category_text);
        if (entry.suspected_category_id <= 0) {
            show_error(app->hwnd_main, "Category was not found.");
            return;
        }
    }

    /* The list, plus whatever is still typed in the two boxes. */
    DefectPart parts[MAX_DEFECT_PARTS];
    int part_n = 0;
    char part_err[160];
    char typed_comp[MAX_COMPONENT_LEN], typed_part[MAX_PART_NUMBER_LEN];
    part_err[0] = '\0';
    typed_comp[0] = '\0';
    typed_part[0] = '\0';
    if (app->pending_part_count > 0) {
        part_n = app->pending_part_count;
        if (part_n > MAX_DEFECT_PARTS) part_n = MAX_DEFECT_PARTS;
        memcpy(parts, app->pending_parts, sizeof(DefectPart) * (size_t)part_n);
    }
    if (!parts_read_boxes(app->log_component, app->log_part_number,
                          typed_comp, (int)sizeof(typed_comp),
                          typed_part, (int)sizeof(typed_part),
                          part_err, (int)sizeof(part_err))) {
        show_error(app->hwnd_main, part_err);
        return;
    }
    if (!parts_append_typed(parts, &part_n, typed_comp, typed_part,
                            part_err, (int)sizeof(part_err))) {
        show_error(app->hwnd_main, part_err);
        return;
    }
    if (part_n > 0) {
        str_copy(entry.component, parts[0].component, sizeof(entry.component));
        str_copy(entry.part_number, parts[0].part_number, sizeof(entry.part_number));
    }

    /* Severity */
    char severity[32];
    combo_get_text(app->log_severity, severity, sizeof(severity));
    if (!is_valid_severity(severity)) {
        show_error(app->hwnd_main, "Please select a severity level.");
        return;
    }
    str_copy(entry.severity, severity, sizeof(entry.severity));

    /* Serial / Run. Serial is required unless the operator checks No serial. */
    bool no_serial = app->log_no_serial &&
        SendMessageA(app->log_no_serial, BM_GETCHECK, 0, 0) == BST_CHECKED;
    if (no_serial) {
        entry.serial_number[0] = '\0';
    } else {
        GetWindowTextA(app->log_serial, entry.serial_number, MAX_SERIAL_LEN);
        str_trim(entry.serial_number);
        if (str_empty(entry.serial_number)) {
            show_error(app->hwnd_main, "Enter the unit serial, or check No serial.");
            return;
        }
        if (!validate_serial_number(entry.serial_number)) {
            show_error(app->hwnd_main, "Invalid serial number format.");
            return;
        }
    }
    if (app->pending_board_count > 0 && str_empty(entry.serial_number)) {
        show_error(app->hwnd_main, "Enter the unit serial before linking board codes.");
        return;
    }

    GetWindowTextA(app->log_run, entry.run_number, MAX_RUN_LEN);
    str_trim(entry.run_number);
    if (!validate_run_number(entry.run_number)) {
        show_error(app->hwnd_main, "Invalid run number format.");
        return;
    }

    /* Status */
    char status[64];
    combo_get_text(app->log_status, status, sizeof(status));
    if (str_empty(status)) str_copy(status, "Open", sizeof(status));
    str_copy(entry.status, status, sizeof(entry.status));

    /* Initials */
    str_copy(entry.initials, app->current_user, MAX_INITIALS_LEN);
    str_copy(entry.updated_by, app->current_user, MAX_INITIALS_LEN);
    get_current_timestamp(entry.last_updated, sizeof(entry.last_updated));

    if (!str_empty(entry.serial_number)) {
        int open_n = db_count_open_for_serial(app->db, entry.serial_number);
        if (open_n > 0) {
            char q[384];
            snprintf(q, sizeof(q),
                "Serial %s already has %d open defect%s "
                "(not Resolved or Scrapped).\n\n"
                "Log another defect for this unit?",
                entry.serial_number, open_n, open_n == 1 ? "" : "s");
            if (!show_confirm(app->hwnd_main, q))
                return;
        }
    }

    /* Remember names only after the operator confirms a duplicate serial. */
    if (!parts_remember_all(app->db, parts, part_n, part_err, (int)sizeof(part_err))) {
        show_error(app->hwnd_main, part_err[0] ? part_err : "Could not save that part.");
        return;
    }
    if (part_n > 0) {
        str_copy(entry.component, parts[0].component, sizeof(entry.component));
        str_copy(entry.part_number, parts[0].part_number, sizeof(entry.part_number));
    }

    /* Insert defect */
    int defect_id = db_insert_defect(app->db, &entry);
    int parts_ok = 0;
    if (defect_id < 0) {
        show_error(app->hwnd_main, "Failed to log defect.");
        return;
    }
    parts_ok = db_replace_defect_parts(app->db, defect_id, parts, part_n);

    /* Comment */
    char comment[MAX_COMMENT_LEN];
    GetWindowTextA(app->log_comment, comment, MAX_COMMENT_LEN);
    str_trim(comment);
    if (!str_empty(comment)) {
        db_add_comment(app->db, defect_id, comment, app->current_user);
    }

    /* Attachment */
    char attach_path[MAX_PATH_LEN];
    GetWindowTextA(app->log_attach_path, attach_path, MAX_PATH_LEN);
    str_trim(attach_path);
    if (!str_empty(attach_path) && file_exists(attach_path))
        copy_and_record_attachment(app, app->hwnd_main, defect_id, attach_path);

    /* Audit log */
    char details[MAX_DETAIL_LEN];
    snprintf(details, MAX_DETAIL_LEN, "Defect #%d logged: severity=%s, product=%s",
             defect_id, entry.severity,
             entry.product_id > 0 ? product_text : entry.custom_product);
    db_add_audit(app->db, defect_id, 0, "CREATE", app->current_user, details);

    char reject_buf[1024] = "";
    int reject_pos = 0;
    if (!str_empty(entry.serial_number)) {
        for (int i = 0; i < app->pending_board_count; i++) {
            char owner[MAX_SERIAL_LEN];
            SerialCodeResult lrc = db_add_serial_code(app->db, entry.serial_number,
                app->pending_board_codes[i], app->current_user, defect_id,
                owner, sizeof(owner));
            if (lrc == SERIAL_CODE_OK) {
                char ad[256];
                snprintf(ad, sizeof(ad), "serial=%s code=%s",
                         entry.serial_number, app->pending_board_codes[i]);
                db_add_audit(app->db, defect_id, 0, "LINK_CODE", app->current_user, ad);
            } else if (lrc == SERIAL_CODE_CONFLICT && reject_pos < (int)sizeof(reject_buf) - 80) {
                reject_pos += snprintf(reject_buf + reject_pos, sizeof(reject_buf) - (size_t)reject_pos,
                    "  %s — already linked to serial %s\r\n",
                    app->pending_board_codes[i], owner[0] ? owner : "?");
            }
        }
    }

    /* Clear form */
    SendMessageA(app->log_product, CB_SETCURSEL, (WPARAM)-1, 0);
    SetWindowTextA(app->log_custom_product, "");
    combo_clear(app->log_stage_found);
    combo_clear(app->log_suspected);
    SetWindowTextA(app->log_custom_stage, "");
    SetWindowTextA(app->log_custom_suspect, "");
    SendMessageA(app->log_category, CB_SETCURSEL, (WPARAM)-1, 0);
    SetWindowTextA(app->log_custom_category, "");
    SendMessageA(app->log_severity, CB_SETCURSEL, (WPARAM)-1, 0);
    SetWindowTextA(app->log_serial, "");
    if (app->log_no_serial)
        SendMessageA(app->log_no_serial, BM_SETCHECK, BST_UNCHECKED, 0);
    EnableWindow(app->log_serial, TRUE);
    SetWindowTextA(app->log_run, "");
    SetWindowTextA(app->log_comment, "");
    SetWindowTextA(app->log_attach_path, "");
    SendMessageA(app->log_status, CB_SETCURSEL, 0, 0);
    if (app->log_component) {
        SetWindowTextA(app->log_component, "");
        gui_populate_components(app, app->log_component);
    }
    if (app->log_part_number) {
        SetWindowTextA(app->log_part_number, "");
        gui_populate_part_numbers(app, app->log_part_number);
    }
    app->pending_part_count = 0;
    memset(app->pending_parts, 0, sizeof(app->pending_parts));
    log_refresh_parts(app);
    ShowWindow(app->log_custom_product, SW_HIDE);
    ShowWindow(app->log_custom_stage, SW_HIDE);
    ShowWindow(app->log_custom_suspect, SW_HIDE);
    ShowWindow(app->log_custom_category, SW_HIDE);
    fn_log_clear_pending_board_codes(app);
    gui_add_custom_product_names(app, app->mng_product_filter);
    gui_add_custom_product_names(app, app->anl_product);
    if (app->show_quality_tab) {
        gui_add_custom_product_names(app, app->qr_filter_value);
        gui_add_custom_category_names(app, app->qr_category_filter);
    }

    char msg[1280];
    if (!parts_ok) {
        if (reject_buf[0]) {
            snprintf(msg, sizeof(msg),
                "Defect #%d was logged, but the parts list was not saved.\r\n\r\n"
                "Some board codes were not linked:\r\n%s",
                defect_id, reject_buf);
        } else {
            snprintf(msg, sizeof(msg),
                "Defect #%d was logged, but the parts list was not saved.",
                defect_id);
        }
        show_error(app->hwnd_main, msg);
    } else if (reject_buf[0]) {
        snprintf(msg, sizeof(msg),
                 "Defect #%d logged successfully.\r\n\r\nSome board codes were not linked:\r\n%s",
                 defect_id, reject_buf);
        show_info(app->hwnd_main, msg);
    } else {
        snprintf(msg, sizeof(msg), "Defect #%d logged successfully.", defect_id);
        show_info(app->hwnd_main, msg);
    }
}

/* ──── Manage Table Refresh ───────────────────────────────────────────────── */

void fn_refresh_manage_table(AppState *app)
{
    fn_refresh_manage_table_ex(app, false);
}

void fn_refresh_manage_table_ex(AppState *app, bool user_search)
{
    char status_filter[64], product_filter[MAX_NAME_LEN];
    char serial_filter[MAX_BOARD_CODE_LEN];
    combo_get_text(app->mng_status_filter, status_filter, sizeof(status_filter));
    combo_get_text(app->mng_product_filter, product_filter, sizeof(product_filter));
    GetWindowTextA(app->mng_serial_search, serial_filter, sizeof(serial_filter));
    str_trim(serial_filter);

    char resolved[MAX_SERIAL_LEN] = "";
    bool exact = false;
    bool via_qr = false;
    if (serial_filter[0] &&
        db_resolve_serial_code(app->db, serial_filter, resolved, sizeof(resolved))) {
        exact = true;
        via_qr = true;
    } else if (serial_filter[0] && db_serial_has_defects(app->db, serial_filter)) {
        str_copy(resolved, serial_filter, sizeof(resolved));
        exact = true;
    }
    app->last_search_note[0] = '\0';

    /* Preserve scroll + selection across auto-refresh (network multi-user). */
    int top_idx = listview_get_top_index(app->mng_table);
    char sel_id[32] = "";
    int sel = listview_get_selected(app->mng_table);
    if (sel >= 0)
        listview_get_item_text(app->mng_table, sel, 0, sel_id, sizeof(sel_id));

    DefectList *list = exact
        ? db_fetch_defects(app->db, status_filter, product_filter,
                           resolved, NULL, NULL, false, true)
        : db_fetch_defects(app->db, status_filter, product_filter,
                           serial_filter, NULL, NULL, true, false);
    SendMessageA(app->mng_table, WM_SETREDRAW, FALSE, 0);
    listview_clear(app->mng_table);

    if (list && list->count > 0) {
        for (int i = 0; i < list->count; i++) {
            DefectEntry *e = &list->entries[i];
            char id_str[16];
            snprintf(id_str, sizeof(id_str), "%d", e->id);

            int row = listview_add_row(app->mng_table, i, id_str);
            listview_set_item(app->mng_table, row, 1, e->product_name);
            listview_set_item(app->mng_table, row, 2, e->stage_found_name);
            listview_set_item(app->mng_table, row, 3, e->suspected_source_name);
            listview_set_item(app->mng_table, row, 4, e->category_name);
            listview_set_item(app->mng_table, row, 5, e->severity);
            listview_set_item(app->mng_table, row, 6, e->serial_number);
            listview_set_item(app->mng_table, row, 7, e->run_number);
            /* Comment preview comes from list query (no N+1) */
            listview_set_item(app->mng_table, row, 8, e->comment_preview);
            listview_set_item(app->mng_table, row, 9, e->initials);
            listview_set_item(app->mng_table, row, 10, e->created_at);
            listview_set_item(app->mng_table, row, 11, e->status);
            listview_set_item(app->mng_table, row, 12, e->last_updated);
            listview_set_item(app->mng_table, row, 13, e->updated_by);

            char att_count[8];
            snprintf(att_count, sizeof(att_count), "%d", e->attachment_count);
            listview_set_item(app->mng_table, row, 14, att_count);
            {
                char days[16];
                const char *end = NULL;
                if (status_is_closed(e->status)) {
                    if (e->closed_at[0]) end = e->closed_at;
                    else if (e->last_updated[0]) end = e->last_updated;
                }
                snprintf(days, sizeof(days), "%d", days_between_span(e->created_at, end));
                listview_set_item(app->mng_table, row, COL_DAYS_OPEN, days);
            }
            listview_set_item(app->mng_table, row, COL_COMPONENT, entry_component_text(e));
            listview_set_item(app->mng_table, row, COL_PART_NUMBER, entry_part_text(e));
        }
        if (via_qr)
            snprintf(app->last_search_note, sizeof(app->last_search_note),
                     "QR linked to serial %s — %d defect(s)", resolved, list->count);
        else if (exact)
            snprintf(app->last_search_note, sizeof(app->last_search_note),
                     "Serial %s — %d defect(s)", resolved, list->count);

        int hit_count = list->count;
        defect_list_free(list);

        /* Restore selection by defect ID if still present */
        if (sel_id[0] && strcmp(sel_id, "—") != 0) {
            int n = listview_get_count(app->mng_table);
            for (int i = 0; i < n; i++) {
                char id[32];
                listview_get_item_text(app->mng_table, i, 0, id, sizeof(id));
                if (strcmp(id, sel_id) == 0) {
                    ListView_SetItemState(app->mng_table, i,
                        LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                    break;
                }
            }
        }
        listview_restore_top_index(app->mng_table, top_idx);

        SendMessageA(app->mng_table, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(app->mng_table, NULL, FALSE);

        if (user_search && exact && hit_count == 1) {
            ListView_SetItemState(app->mng_table, 0,
                LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            get_current_time_hmss(app->last_data_refresh, sizeof(app->last_data_refresh));
            gui_update_statusbar(app);
            fn_view_defect(app);
            return;
        }
    } else {
        if (list) defect_list_free(list);
        listview_set_empty_message(app->mng_table,
            "No defects match filters — log a defect or clear filters");
        SendMessageA(app->mng_table, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(app->mng_table, NULL, FALSE);
    }

    get_current_time_hmss(app->last_data_refresh, sizeof(app->last_data_refresh));
    gui_update_statusbar(app);
}

void fn_clear_manage_filters(AppState *app)
{
    SendMessageA(app->mng_status_filter, CB_SETCURSEL, 0, 0);
    SendMessageA(app->mng_product_filter, CB_SETCURSEL, 0, 0);
    SetWindowTextA(app->mng_serial_search, "");
    app->last_search_note[0] = '\0';
    fn_refresh_manage_table(app);
}

#define IDC_LQ_CODE   3301
#define IDC_LQ_ADD    3302
#define IDC_LQ_REMOVE 3303
#define IDC_LQ_LIST   3304

static void lq_reload(HWND lv, sqlite3 *db, const char *serial)
{
    listview_clear(lv);
    SerialCodeEntry *codes = NULL;
    int n = db_fetch_serial_codes(db, serial, &codes);
    for (int i = 0; i < n; i++) {
        char idbuf[16];
        snprintf(idbuf, sizeof(idbuf), "%d", codes[i].id);
        int row = listview_add_row(lv, i, idbuf);
        listview_set_item(lv, row, 1, codes[i].code);
        listview_set_item(lv, row, 2, codes[i].added_by);
        listview_set_item(lv, row, 3, codes[i].added_at);
    }
    if (codes) free(codes);
}

void fn_link_qr(AppState *app)
{
    int sel = listview_get_selected(app->mng_table);
    if (sel < 0) {
        show_error(app->hwnd_main, "Select a defect that has a serial number.");
        return;
    }
    char serial[MAX_SERIAL_LEN];
    listview_get_item_text(app->mng_table, sel, 6, serial, sizeof(serial));
    str_trim(serial);
    if (str_empty(serial) || strcmp(serial, "—") == 0) {
        show_error(app->hwnd_main, "Select a defect that has a serial number.");
        return;
    }

    char title[MAX_SERIAL_LEN + 32];
    snprintf(title, sizeof(title), "Board codes for %s", serial);

    int dw = dpi_scale(520), dh = dpi_scale(360);
    HWND dlg = CreateWindowExA(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
        MODAL_POPUP_CLASS, title,
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, dw, dh,
        app->hwnd_main, NULL, app->hInstance, NULL);
    if (!dlg) {
        show_error(app->hwnd_main, "Failed to open Link QR dialog.");
        return;
    }
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    MoveWindow(dlg, (sw - dw) / 2, (sh - dh) / 2, dw, dh, TRUE);

    CreateWindowExA(0, "STATIC", "Scan or type a board QR, then Enter / Add:",
        WS_CHILD | WS_VISIBLE, dpi_scale(12), dpi_scale(12), dpi_scale(360), dpi_scale(18),
        dlg, NULL, NULL, NULL);
    HWND edit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
        dpi_scale(12), dpi_scale(34), dpi_scale(280), dpi_scale(22),
        dlg, (HMENU)(intptr_t)IDC_LQ_CODE, NULL, NULL);
    SendMessageA(edit, EM_SETLIMITTEXT, MAX_BOARD_CODE_LEN - 1, 0);
    CreateWindowExA(0, "BUTTON", "Add",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
        dpi_scale(300), dpi_scale(32), dpi_scale(70), dpi_scale(26),
        dlg, (HMENU)(intptr_t)IDC_LQ_ADD, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Remove",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        dpi_scale(378), dpi_scale(32), dpi_scale(80), dpi_scale(26),
        dlg, (HMENU)(intptr_t)IDC_LQ_REMOVE, NULL, NULL);

    HWND lv = create_listview(dlg, 12, 68, 490, 220, IDC_LQ_LIST);
    listview_add_column(lv, 0, "ID", 40);
    listview_add_column(lv, 1, "Code", 180);
    listview_add_column(lv, 2, "Added by", 70);
    listview_add_column(lv, 3, "Added at", 150);
    lq_reload(lv, app->db, serial);

    CreateWindowExA(0, "BUTTON", "Close",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        dpi_scale(210), dpi_scale(298), dpi_scale(90), dpi_scale(26),
        dlg, (HMENU)(intptr_t)IDCANCEL, NULL, NULL);

    EnableWindow(app->hwnd_main, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    SetFocus(edit);

    MSG m;
    while (GetMessage(&m, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) break;
        if (m.message == WM_KEYDOWN && m.wParam == VK_RETURN && GetFocus() == edit)
            PostMessageA(dlg, WM_APP, MAKEWPARAM(IDC_LQ_ADD, 0), 0);
        if (m.message == WM_APP) {
            int cmd = LOWORD(m.wParam);
            if (cmd == IDCANCEL) break;
            if (cmd == IDC_LQ_ADD) {
                char code[MAX_BOARD_CODE_LEN], owner[MAX_SERIAL_LEN];
                GetWindowTextA(edit, code, sizeof(code));
                str_trim(code);
                if (str_empty(code)) continue;
                if (!validate_board_code(code)) {
                    show_error(dlg, "Board code is empty, too long, or invalid.");
                    continue;
                }
                SerialCodeResult lrc = db_add_serial_code(app->db, serial, code,
                    app->current_user, 0, owner, sizeof(owner));
                if (lrc == SERIAL_CODE_CONFLICT) {
                    char err[192];
                    snprintf(err, sizeof(err), "Already linked to serial %s",
                             owner[0] ? owner : "?");
                    show_error(dlg, err);
                } else if (lrc != SERIAL_CODE_OK) {
                    show_error(dlg, "Could not link that board code.");
                } else {
                    char ad[256];
                    snprintf(ad, sizeof(ad), "serial=%s code=%s", serial, code);
                    db_add_audit(app->db, 0, 0, "LINK_CODE", app->current_user, ad);
                    SetWindowTextA(edit, "");
                    lq_reload(lv, app->db, serial);
                }
            } else if (cmd == IDC_LQ_REMOVE) {
                if (!role_at_least(app->user_role, "Technician")) {
                    show_error(dlg, "Technician or higher is required to remove a link.");
                    continue;
                }
                int row = listview_get_selected(lv);
                if (row < 0) {
                    show_error(dlg, "Select a board code to remove.");
                    continue;
                }
                char idbuf[16], codebuf[MAX_BOARD_CODE_LEN];
                listview_get_item_text(lv, row, 0, idbuf, sizeof(idbuf));
                listview_get_item_text(lv, row, 1, codebuf, sizeof(codebuf));
                int cid = atoi(idbuf);
                if (cid > 0 && db_delete_serial_code(app->db, cid)) {
                    char ad[256];
                    snprintf(ad, sizeof(ad), "serial=%s code=%s", serial, codebuf);
                    db_add_audit(app->db, 0, 0, "UNLINK_CODE", app->current_user, ad);
                    lq_reload(lv, app->db, serial);
                }
            }
        }
        if (!IsDialogMessageA(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }
    if (IsWindow(dlg)) DestroyWindow(dlg);
    EnableWindow(app->hwnd_main, TRUE);
    SetForegroundWindow(app->hwnd_main);
}

/* ──── View Defect Details ────────────────────────────────────────────────── */

void fn_view_defect(AppState *app)
{
    int sel = listview_get_selected(app->mng_table);
    if (sel < 0) {
        show_error(app->hwnd_main, "Please select a defect to view.");
        return;
    }

    char id_str[16];
    listview_get_item_text(app->mng_table, sel, 0, id_str, sizeof(id_str));
    int defect_id = atoi(id_str);
    if (defect_id <= 0) return;

    DefectEntry *e = db_get_defect(app->db, defect_id);
    if (!e) {
        show_error(app->hwnd_main, "Failed to load defect details.");
        return;
    }

    /* Build detail text */
    char detail[4096];
    snprintf(detail, sizeof(detail),
        "Defect #%d\r\n"
        "==========================\r\n"
        "Product:          %s\r\n"
        "Stage Found:      %s\r\n"
        "Suspected Source: %s\r\n"
        "Category:         %s\r\n"
        "Component:        %s\r\n"
        "Part Number:      %s\r\n"
        "Severity:         %s\r\n"
        "Serial Number:    %s\r\n"
        "Run Number:       %s\r\n"
        "Status:           %s\r\n"
        "Logged By:        %s\r\n"
        "Created:          %s\r\n"
        "Last Updated:     %s\r\n"
        "Updated By:       %s\r\n",
        e->id, e->product_name, e->stage_found_name, e->suspected_source_name,
        e->category_name, e->component[0] ? e->component : "(none)",
        e->part_number[0] ? e->part_number : "(none)",
        e->severity, e->serial_number, e->run_number,
        e->status, e->initials, e->created_at, e->last_updated, e->updated_by);

    {
        DefectPart parts[MAX_DEFECT_PARTS];
        int pn = db_fetch_defect_parts(app->db, defect_id, parts, MAX_DEFECT_PARTS);
        if (pn > 0 && strlen(detail) < sizeof(detail) - 200) {
            strncat(detail, "\r\n== Parts replaced ========\r\n",
                    sizeof(detail) - strlen(detail) - 1);
            for (int i = 0; i < pn && strlen(detail) < sizeof(detail) - 160; i++) {
                char line[MAX_COMPONENT_LEN + MAX_PART_NUMBER_LEN + 16];
                char shown[MAX_COMPONENT_LEN + MAX_PART_NUMBER_LEN + 8];
                parts_format_row(&parts[i], shown, (int)sizeof(shown));
                snprintf(line, sizeof(line), "  %s\r\n", shown[0] ? shown : "(none)");
                strncat(detail, line, sizeof(detail) - strlen(detail) - 1);
            }
        }
    }

    /* Append comments */
    CommentEntry *comments = NULL;
    int cc = db_fetch_comments(app->db, defect_id, &comments);
    if (cc > 0) {
        strncat(detail, "\r\n== Comments ==============\r\n", sizeof(detail) - strlen(detail) - 1);
        for (int i = 0; i < cc && strlen(detail) < sizeof(detail) - 256; i++) {
            char line[MAX_COMMENT_LEN + 128];
            snprintf(line, sizeof(line), "[%s] %s: %s\r\n",
                     comments[i].timestamp, comments[i].user_initials, comments[i].comment);
            strncat(detail, line, sizeof(detail) - strlen(detail) - 1);
        }
    }
    if (comments) free(comments);

    {
        int ac = db_count_attachments(app->db, defect_id);
        char aline[80];
        snprintf(aline, sizeof(aline),
                 "\r\n== Attachments ===========\r\n  %d file(s) — use Open / Delete below.\r\n",
                 ac);
        strncat(detail, aline, sizeof(detail) - strlen(detail) - 1);
    }

    if (!str_empty(e->serial_number)) {
        SerialCodeEntry *scodes = NULL;
        int scn = db_fetch_serial_codes(app->db, e->serial_number, &scodes);
        if (scn > 0) {
            strncat(detail, "\r\n== Board codes ===========\r\n",
                    sizeof(detail) - strlen(detail) - 1);
            for (int i = 0; i < scn && strlen(detail) < sizeof(detail) - 160; i++) {
                char line[MAX_BOARD_CODE_LEN + 96];
                snprintf(line, sizeof(line), "  %s (by %s, %s)\r\n",
                         scodes[i].code,
                         scodes[i].added_by[0] ? scodes[i].added_by : "?",
                         scodes[i].added_at);
                strncat(detail, line, sizeof(detail) - strlen(detail) - 1);
            }
        }
        if (scodes) free(scodes);
    }

    free(e);
    int dw = dpi_scale(580), dh = dpi_scale(580);
    HWND dlg = CreateWindowExA(
        WS_EX_DLGMODALFRAME,
        MODAL_POPUP_CLASS, "Defect Details",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, dw, dh,
        app->hwnd_main, NULL, app->hInstance, NULL);

    if (!dlg) {
        MessageBoxA(app->hwnd_main, detail, "Defect Details", MB_OK);
        return;
    }

    /* Centre on screen */
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    MoveWindow(dlg, (sw - dw) / 2, (sh - dh) / 2, dw, dh, TRUE);

#define IDC_VW_DETAIL  201
#define IDC_VW_ALIST   210
#define IDC_VW_OPEN    211
#define IDC_VW_DEL     212
#define IDC_VW_ADD     213
#define IDC_VW_EMAIL   214
#define IDC_VW_CAPA    215

    CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", detail,
        WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL,
        dpi_scale(10), dpi_scale(10), dpi_scale(550), dpi_scale(300),
        dlg, (HMENU)(intptr_t)IDC_VW_DETAIL, NULL, NULL);

    CreateWindowExA(0, "STATIC", "Attachments:",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(10), dpi_scale(318), dpi_scale(120), dpi_scale(18),
        dlg, NULL, NULL, NULL);

    HWND lv_att = create_listview(dlg, 10, 338, 550, 120, IDC_VW_ALIST);
    listview_add_column(lv_att, 0, "File", 220);
    listview_add_column(lv_att, 1, "By", 60);
    listview_add_column(lv_att, 2, "Added", 120);
    listview_add_column(lv_att, 3, "Path", 140);

    CreateWindowExA(0, "BUTTON", "Open",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(10), dpi_scale(468), dpi_scale(80), dpi_scale(26),
        dlg, (HMENU)(intptr_t)IDC_VW_OPEN, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Add",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(100), dpi_scale(468), dpi_scale(80), dpi_scale(26),
        dlg, (HMENU)(intptr_t)IDC_VW_ADD, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Delete",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(190), dpi_scale(468), dpi_scale(80), dpi_scale(26),
        dlg, (HMENU)(intptr_t)IDC_VW_DEL, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Email",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(280), dpi_scale(468), dpi_scale(80), dpi_scale(26),
        dlg, (HMENU)(intptr_t)IDC_VW_EMAIL, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "8D",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(370), dpi_scale(468), dpi_scale(80), dpi_scale(26),
        dlg, (HMENU)(intptr_t)IDC_VW_CAPA, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Close",
        WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
        dpi_scale(240), dpi_scale(510), dpi_scale(90), dpi_scale(28),
        dlg, (HMENU)(intptr_t)IDCANCEL, NULL, NULL);

    {
        AttachmentEntry *atts = NULL;
        int nac = db_fetch_attachments(app->db, defect_id, &atts);
        for (int i = 0; i < nac; i++) {
            const char *bn = strrchr(atts[i].file_path, '\\');
            if (!bn) bn = strrchr(atts[i].file_path, '/');
            bn = bn ? bn + 1 : atts[i].file_path;
            int row = listview_add_row(lv_att, i, bn);
            listview_set_item(lv_att, row, 1, atts[i].uploaded_by);
            listview_set_item(lv_att, row, 2, atts[i].uploaded_at);
            listview_set_item(lv_att, row, 3, atts[i].file_path);
            char idbuf[16];
            snprintf(idbuf, sizeof(idbuf), "%d", atts[i].id);
            /* stash attachment id in item lParam via first column? keep path col 3; id in col 0 prefix is filename.
               Store id as item data. */
            LVITEMA lvi;
            memset(&lvi, 0, sizeof(lvi));
            lvi.mask = LVIF_PARAM;
            lvi.iItem = row;
            lvi.lParam = (LPARAM)atts[i].id;
            SendMessageA(lv_att, LVM_SETITEM, 0, (LPARAM)&lvi);
        }
        if (atts) free(atts);
    }

    EnableWindow(app->hwnd_main, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    UpdateWindow(dlg);
    SetForegroundWindow(dlg);

    MSG msg;
    while (GetMessage(&msg, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;
        if (msg.message == WM_APP) {
            int cmd_id = LOWORD(msg.wParam);
            if (cmd_id == IDOK || cmd_id == IDCANCEL) break;
            if (cmd_id == IDC_VW_EMAIL) {
                fn_email_defect(app);
                continue;
            }
            if (cmd_id == IDC_VW_CAPA) {
                fn_edit_capa(app);
                continue;
            }
            if (cmd_id == IDC_VW_ADD) {
                fn_add_attachment_to_defect(app, dlg, defect_id);
                listview_clear(lv_att);
                AttachmentEntry *atts = NULL;
                int nac = db_fetch_attachments(app->db, defect_id, &atts);
                for (int i = 0; i < nac; i++) {
                    const char *bn = strrchr(atts[i].file_path, '\\');
                    if (!bn) bn = strrchr(atts[i].file_path, '/');
                    bn = bn ? bn + 1 : atts[i].file_path;
                    int r = listview_add_row(lv_att, i, bn);
                    listview_set_item(lv_att, r, 1, atts[i].uploaded_by);
                    listview_set_item(lv_att, r, 2, atts[i].uploaded_at);
                    listview_set_item(lv_att, r, 3, atts[i].file_path);
                    LVITEMA li;
                    memset(&li, 0, sizeof(li));
                    li.mask = LVIF_PARAM;
                    li.iItem = r;
                    li.lParam = (LPARAM)atts[i].id;
                    SendMessageA(lv_att, LVM_SETITEM, 0, (LPARAM)&li);
                }
                if (atts) free(atts);
                fn_refresh_manage_table(app);
                continue;
            }
            if (cmd_id == IDC_VW_OPEN || cmd_id == IDC_VW_DEL) {
                int row = listview_get_selected(lv_att);
                if (row < 0) {
                    show_error(dlg, "Select an attachment first.");
                    continue;
                }
                char path[MAX_PATH_LEN];
                listview_get_item_text(lv_att, row, 3, path, sizeof(path));
                LVITEMA lvi;
                memset(&lvi, 0, sizeof(lvi));
                lvi.mask = LVIF_PARAM;
                lvi.iItem = row;
                SendMessageA(lv_att, LVM_GETITEM, 0, (LPARAM)&lvi);
                int att_id = (int)lvi.lParam;

                if (cmd_id == IDC_VW_OPEN) {
                    if (!path[0] || !file_exists(path)) {
                        show_error(dlg, "Attachment file was not found on disk.");
                        continue;
                    }
                    HINSTANCE se = ShellExecuteA(dlg, "open", path, NULL, NULL, SW_SHOWNORMAL);
                    if ((INT_PTR)se <= 32)
                        show_error(dlg, "Could not open that file. Check the associated app.");
                } else {
                    fn_delete_attachment(app, dlg, att_id, path, defect_id);
                    listview_clear(lv_att);
                    AttachmentEntry *atts = NULL;
                    int nac = db_fetch_attachments(app->db, defect_id, &atts);
                    for (int i = 0; i < nac; i++) {
                        const char *bn = strrchr(atts[i].file_path, '\\');
                        if (!bn) bn = strrchr(atts[i].file_path, '/');
                        bn = bn ? bn + 1 : atts[i].file_path;
                        int r = listview_add_row(lv_att, i, bn);
                        listview_set_item(lv_att, r, 1, atts[i].uploaded_by);
                        listview_set_item(lv_att, r, 2, atts[i].uploaded_at);
                        listview_set_item(lv_att, r, 3, atts[i].file_path);
                        LVITEMA li;
                        memset(&li, 0, sizeof(li));
                        li.mask = LVIF_PARAM;
                        li.iItem = r;
                        li.lParam = (LPARAM)atts[i].id;
                        SendMessageA(lv_att, LVM_SETITEM, 0, (LPARAM)&li);
                    }
                    if (atts) free(atts);
                    fn_refresh_manage_table(app);
                }
            }
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) break;
        if (!IsDialogMessageA(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }

    if (IsWindow(dlg)) DestroyWindow(dlg);
    EnableWindow(app->hwnd_main, TRUE);
    SetForegroundWindow(app->hwnd_main);
#undef IDC_VW_DETAIL
#undef IDC_VW_ALIST
#undef IDC_VW_OPEN
#undef IDC_VW_DEL
#undef IDC_VW_ADD
#undef IDC_VW_EMAIL
#undef IDC_VW_CAPA
}

/* ──── Edit Defect ────────────────────────────────────────────────────────── */

/* Helper: append a change record if old != new */
static void track_change(char *changes, int max_len, const char *field,
                          const char *old_val, const char *new_val)
{
    if (_stricmp(old_val ? old_val : "", new_val ? new_val : "") != 0) {
        char ch[640];
        snprintf(ch, sizeof(ch), "%s: %.120s -> %.120s; ", field,
                 old_val ? old_val : "", new_val ? new_val : "");
        size_t remaining = (size_t)max_len - strlen(changes) - 1;
        if (remaining > 0)
            strncat(changes, ch, remaining);
    }
}

static bool edit_take_other(HWND parent, const char *empty_prompt,
                            HWND combo, HWND custom, int catalog_id,
                            char *display, int display_len, int *id_out,
                            char *custom_store, int custom_len)
{
    char picked[MAX_NAME_LEN];
    combo_get_text(combo, picked, sizeof(picked));
    str_trim(picked);
    display[0] = '\0';
    *id_out = 0;
    custom_store[0] = '\0';
    if (str_empty(picked))
        return true;
    if (_stricmp(picked, "Other") == 0) {
        if (custom)
            GetWindowTextA(custom, display, display_len);
        str_trim(display);
        if (str_empty(display)) {
            show_error(parent, empty_prompt);
            return false;
        }
        str_copy(custom_store, display, custom_len);
        return true;
    }
    if (catalog_id <= 0) {
        show_error(parent, empty_prompt);
        return false;
    }
    *id_out = catalog_id;
    str_copy(display, picked, display_len);
    return true;
}

static int edit_catalog_stage_id(sqlite3 *db, HWND combo, int product_id, bool *missing)
{
    char picked[MAX_NAME_LEN];
    *missing = false;
    combo_get_text(combo, picked, sizeof(picked));
    str_trim(picked);
    if (str_empty(picked) || _stricmp(picked, "Other") == 0 || product_id <= 0)
        return 0;
    int id = db_get_stage_id(db, picked, product_id);
    if (id <= 0) *missing = true;
    return id;
}

static DefectPart s_edit_parts[MAX_DEFECT_PARTS];
static int s_edit_part_n;
static HWND s_edit_part_list;

static void edit_refresh_parts(void)
{
    int i;
    if (!s_edit_part_list || !IsWindow(s_edit_part_list)) return;
    SendMessageA(s_edit_part_list, LB_RESETCONTENT, 0, 0);
    for (i = 0; i < s_edit_part_n; i++) {
        char line[MAX_COMPONENT_LEN + MAX_PART_NUMBER_LEN + 8];
        parts_format_row(&s_edit_parts[i], line, (int)sizeof(line));
        SendMessageA(s_edit_part_list, LB_ADDSTRING, 0, (LPARAM)line);
    }
}

static void edit_part_add(HWND owner, HWND combo_comp, HWND combo_part)
{
    char comp[MAX_COMPONENT_LEN], part[MAX_PART_NUMBER_LEN], err[160];
    err[0] = '\0';
    if (!parts_read_boxes(combo_comp, combo_part,
                          comp, (int)sizeof(comp), part, (int)sizeof(part),
                          err, (int)sizeof(err))) {
        show_error(owner, err);
        return;
    }
    if (parts_blank_pair(comp, part)) {
        show_error(owner, "Enter a component, a part number, or both.");
        return;
    }
    if (!parts_append_typed(s_edit_parts, &s_edit_part_n, comp, part,
                            err, (int)sizeof(err))) {
        show_error(owner, err[0] ? err : "Could not add that part.");
        return;
    }
    if (combo_comp) SetWindowTextA(combo_comp, "");
    if (combo_part) SetWindowTextA(combo_part, "");
    edit_refresh_parts();
}

static void edit_part_remove(HWND owner)
{
    int sel, i;
    if (!s_edit_part_list) return;
    sel = (int)SendMessageA(s_edit_part_list, LB_GETCURSEL, 0, 0);
    if (sel < 0 || sel >= s_edit_part_n) {
        show_error(owner, "Select a part to remove.");
        return;
    }
    for (i = sel; i < s_edit_part_n - 1; i++)
        s_edit_parts[i] = s_edit_parts[i + 1];
    s_edit_part_n--;
    memset(&s_edit_parts[s_edit_part_n], 0, sizeof(DefectPart));
    edit_refresh_parts();
}

static bool edit_commit(AppState *app, HWND owner, DefectEntry *e, int defect_id,
                        HWND combo_status, HWND combo_sev,
                        HWND combo_product, HWND edit_cprod,
                        HWND combo_stage, HWND edit_cstage,
                        HWND combo_source, HWND edit_csource,
                        HWND combo_cat, HWND edit_ccat,
                        HWND edit_serial, HWND edit_run,
                        HWND edit_comment, HWND dtp_created, HWND combo_comp,
                        HWND combo_part)
{
    char new_status[64], new_sev[32], comment[MAX_COMMENT_LEN];
    char new_product[MAX_NAME_LEN];
    char new_serial[MAX_SERIAL_LEN], new_run[MAX_RUN_LEN];
    char prod_display[MAX_NAME_LEN], stage_display[MAX_NAME_LEN];
    char source_display[MAX_NAME_LEN], cat_display[MAX_NAME_LEN];
    char cat_pick[MAX_NAME_LEN];
    int pid = 0, sfid = 0, ssid = 0, cid = 0;
    bool missing = false;
    DefectEntry before, next;
    DefectPart edit_parts[MAX_DEFECT_PARTS];
    DefectPart before_parts[MAX_DEFECT_PARTS];
    int edit_n = 0;
    int before_n = 0;

    combo_get_text(combo_status, new_status, sizeof(new_status));
    combo_get_text(combo_sev, new_sev, sizeof(new_sev));
    combo_get_text(combo_product, new_product, sizeof(new_product));
    GetWindowTextA(edit_serial, new_serial, sizeof(new_serial));
    GetWindowTextA(edit_run, new_run, sizeof(new_run));
    GetWindowTextA(edit_comment, comment, MAX_COMMENT_LEN);
    str_trim(new_product);
    str_trim(new_serial);
    str_trim(new_run);
    str_trim(comment);

    if (str_empty(new_product)) {
        show_error(owner, "Product cannot be empty.");
        return false;
    }
    if (!validate_serial_number(new_serial)) {
        show_error(owner, "Invalid serial number format.");
        return false;
    }
    if (!validate_run_number(new_run)) {
        show_error(owner, "Invalid run number format.");
        return false;
    }

    prod_display[0] = '\0';
    if (_stricmp(new_product, "Other") == 0) {
        GetWindowTextA(edit_cprod, prod_display, sizeof(prod_display));
        str_trim(prod_display);
        if (str_empty(prod_display)) {
            show_error(owner, "Please enter the product name.");
            return false;
        }
        pid = 0;
    } else {
        pid = db_get_product_id(app->db, new_product);
        if (pid <= 0) {
            show_error(owner,
                "Selected product was not found in the catalog.\n"
                "Choose Other and enter a custom name.");
            return false;
        }
        str_copy(prod_display, new_product, sizeof(prod_display));
    }

    before = *e;
    next = *e;
    missing = false;
    sfid = edit_catalog_stage_id(app->db, combo_stage, pid, &missing);
    if (missing) {
        show_error(owner, "Stage was not found for this product.");
        return false;
    }
    if (!edit_take_other(owner, "Please enter the stage found.",
                         combo_stage, edit_cstage, sfid,
                         stage_display, (int)sizeof(stage_display), &sfid,
                         next.custom_stage_found, MAX_NAME_LEN))
        return false;
    next.stage_found_id = sfid;
    if (sfid > 0) next.custom_stage_found[0] = '\0';

    missing = false;
    ssid = edit_catalog_stage_id(app->db, combo_source, pid, &missing);
    if (missing) {
        show_error(owner, "Suspected source was not found for this product.");
        return false;
    }
    if (!edit_take_other(owner, "Please enter the suspected source.",
                         combo_source, edit_csource, ssid,
                         source_display, (int)sizeof(source_display), &ssid,
                         next.custom_suspected_stage, MAX_NAME_LEN))
        return false;
    next.suspected_stage_id = ssid;
    if (ssid > 0) next.custom_suspected_stage[0] = '\0';

    combo_get_text(combo_cat, cat_pick, sizeof(cat_pick));
    str_trim(cat_pick);
    cid = 0;
    if (cat_pick[0] && _stricmp(cat_pick, "Other") != 0) {
        cid = db_get_category_id(app->db, cat_pick);
        if (cid <= 0) {
            show_error(owner, "Category was not found.");
            return false;
        }
    }
    if (!edit_take_other(owner, "Please enter the category.",
                         combo_cat, edit_ccat, cid,
                         cat_display, (int)sizeof(cat_display), &cid,
                         next.custom_suspected_category, MAX_NAME_LEN))
        return false;
    next.suspected_category_id = cid;
    if (cid > 0) next.custom_suspected_category[0] = '\0';

    {
        char typed_comp[MAX_COMPONENT_LEN], typed_part[MAX_PART_NUMBER_LEN];
        char err[160];
        edit_n = s_edit_part_n;
        if (edit_n < 0) edit_n = 0;
        if (edit_n > MAX_DEFECT_PARTS) edit_n = MAX_DEFECT_PARTS;
        memcpy(edit_parts, s_edit_parts, sizeof(DefectPart) * (size_t)edit_n);
        err[0] = '\0';
        typed_comp[0] = '\0';
        typed_part[0] = '\0';
        if (!parts_read_boxes(combo_comp, combo_part,
                              typed_comp, (int)sizeof(typed_comp),
                              typed_part, (int)sizeof(typed_part),
                              err, (int)sizeof(err))) {
            show_error(owner, err);
            return false;
        }
        if (!parts_append_typed(edit_parts, &edit_n, typed_comp, typed_part,
                                err, (int)sizeof(err))) {
            show_error(owner, err);
            return false;
        }
        if (!parts_remember_all(app->db, edit_parts, edit_n, err, (int)sizeof(err))) {
            show_error(owner, err[0] ? err : "Could not save that part.");
            return false;
        }
    }

    next.product_id = pid;
    if (pid > 0) next.custom_product[0] = '\0';
    else str_copy(next.custom_product, prod_display, MAX_NAME_LEN);
    str_copy(next.status, new_status, sizeof(next.status));
    str_copy(next.severity, new_sev, sizeof(next.severity));
    str_copy(next.serial_number, new_serial, MAX_SERIAL_LEN);
    str_copy(next.run_number, new_run, MAX_RUN_LEN);
    if (edit_n > 0) {
        str_copy(next.component, edit_parts[0].component, sizeof(next.component));
        str_copy(next.part_number, edit_parts[0].part_number, sizeof(next.part_number));
    } else {
        next.component[0] = '\0';
        next.part_number[0] = '\0';
    }
    str_copy(next.updated_by, app->current_user, MAX_INITIALS_LEN);
    get_current_timestamp(next.last_updated, sizeof(next.last_updated));

    {
        char changes[MAX_DETAIL_LEN] = "";
        track_change(changes, MAX_DETAIL_LEN, "Status", before.status, next.status);
        track_change(changes, MAX_DETAIL_LEN, "Severity", before.severity, next.severity);
        track_change(changes, MAX_DETAIL_LEN, "Product", before.product_name, prod_display);
        track_change(changes, MAX_DETAIL_LEN, "Stage Found", before.stage_found_name, stage_display);
        track_change(changes, MAX_DETAIL_LEN, "Suspected Src", before.suspected_source_name, source_display);
        track_change(changes, MAX_DETAIL_LEN, "Category", before.category_name, cat_display);
        track_change(changes, MAX_DETAIL_LEN, "Component", before.component, next.component);
        track_change(changes, MAX_DETAIL_LEN, "Part Number", before.part_number, next.part_number);
        before_n = db_fetch_defect_parts(app->db, defect_id, before_parts, MAX_DEFECT_PARTS);
        if (before_n != edit_n && strlen(changes) + 32 < MAX_DETAIL_LEN) {
            char note[40];
            snprintf(note, sizeof(note), "Parts %d -> %d; ", before_n, edit_n);
            strncat(changes, note, MAX_DETAIL_LEN - strlen(changes) - 1);
        }
        track_change(changes, MAX_DETAIL_LEN, "Serial", before.serial_number, next.serial_number);
        track_change(changes, MAX_DETAIL_LEN, "Run", before.run_number, next.run_number);
        {
            SYSTEMTIME cst;
            if (SendMessageA(dtp_created, DTM_GETSYSTEMTIME, 0, (LPARAM)&cst) == GDT_VALID) {
                char day[32];
                snprintf(day, sizeof(day), "%04d-%02d-%02d", cst.wYear, cst.wMonth, cst.wDay);
                if (strncmp(before.created_at, day, 10) != 0) {
                    char clock[16];
                    str_copy(clock, "00:00:00", sizeof(clock));
                    if (strlen(before.created_at) >= 19)
                        str_copy(clock, before.created_at + 11, sizeof(clock));
                    snprintf(next.created_at, sizeof(next.created_at), "%s %s", day, clock);
                    track_change(changes, MAX_DETAIL_LEN, "Created", before.created_at, next.created_at);
                }
            }
        }
        if (!db_update_defect(app->db, defect_id, &next)) {
            show_error(owner, "Failed to save the defect.");
            return false;
        }
        if (!db_replace_defect_parts(app->db, defect_id, edit_parts, edit_n)) {
            db_update_defect(app->db, defect_id, &before);
            db_replace_defect_parts(app->db, defect_id, before_parts, before_n);
            show_error(owner, "Failed to save the parts list.");
            return false;
        }
        undo_push_edit(defect_id, &before, &next, before_parts, before_n, edit_parts, edit_n);
        if (!str_empty(comment))
            db_add_comment(app->db, defect_id, comment, app->current_user);
        if (!str_empty(changes))
            db_add_audit(app->db, defect_id, 0, "EDIT", app->current_user, changes);
        *e = next;
    }
    fn_refresh_manage_table(app);
    if (app->log_component)
        gui_populate_components(app, app->log_component);
    if (app->log_part_number)
        gui_populate_part_numbers(app, app->log_part_number);
    return true;
}

void fn_edit_defect(AppState *app)
{
    int sel = listview_get_selected(app->mng_table);
    if (sel < 0) {
        show_error(app->hwnd_main, "Please select a defect to edit.");
        return;
    }

    if (!role_at_least(app->user_role, "Technician")) {
        show_error(app->hwnd_main, "You do not have permission to edit defects.");
        return;
    }

    char id_str[16];
    listview_get_item_text(app->mng_table, sel, 0, id_str, sizeof(id_str));
    int defect_id = atoi(id_str);
    if (defect_id <= 0) return;

    DefectEntry *e = db_get_defect(app->db, defect_id);
    if (!e) { show_error(app->hwnd_main, "Failed to load defect."); return; }

    /* Create edit dialog */
    char dlg_title[64];
    snprintf(dlg_title, sizeof(dlg_title), "Edit Defect #%d", defect_id);

    int dlg_w = dpi_scale(740), dlg_h = dpi_scale(700);
    HWND dlg = CreateWindowExA(
        WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
        MODAL_POPUP_CLASS, dlg_title,
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, dlg_w, dlg_h,
        app->hwnd_main, NULL, app->hInstance, NULL);

    if (!dlg) {
        show_error(app->hwnd_main, "Failed to create edit dialog.");
        free(e);
        return;
    }

    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    MoveWindow(dlg, (sw - dlg_w) / 2, (sh - dlg_h) / 2, dlg_w, dlg_h, TRUE);

    int lx = dpi_scale(12), fx = dpi_scale(116), fw = dpi_scale(180);
    int cx = dpi_scale(306), cw = dpi_scale(160);
    int rlx = dpi_scale(480), rfx = dpi_scale(552), rfw = dpi_scale(168);
    int cy = dpi_scale(14), row_h = dpi_scale(36);
    int lbl_h = dpi_scale(20), ctl_h = dpi_scale(22);
    int combo_drop = dpi_scale(140);
    bool product_other = (e->product_id <= 0);

    /* Row 1: Product + custom name | Status */
    CreateWindowExA(0, "STATIC", "Product:", WS_CHILD | WS_VISIBLE,
        lx, cy, dpi_scale(90), lbl_h, dlg, NULL, NULL, NULL);
    HWND combo_product = CreateWindowExA(0, "COMBOBOX", NULL,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        fx, cy - dpi_scale(2), fw, combo_drop, dlg, (HMENU)(intptr_t)3010, NULL, NULL);
    gui_populate_products(app, combo_product, false, true);
    HWND edit_cprod = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        cx, cy, cw, ctl_h, dlg, (HMENU)(intptr_t)3020, NULL, NULL);
    SendMessageA(edit_cprod, EM_SETLIMITTEXT, MAX_NAME_LEN - 1, 0);
    if (!product_other) {
        combo_set_text(combo_product, e->product_name);
        if ((int)SendMessageA(combo_product, CB_GETCURSEL, 0, 0) == CB_ERR) {
            product_other = true;
            combo_set_text(combo_product, "Other");
            SetWindowTextA(edit_cprod, e->product_name[0] ? e->product_name : e->custom_product);
        }
    }
    if (product_other) {
        if ((int)SendMessageA(combo_product, CB_GETCURSEL, 0, 0) == CB_ERR)
            combo_set_text(combo_product, "Other");
        if (!GetWindowTextLengthA(edit_cprod))
            SetWindowTextA(edit_cprod, e->custom_product);
        ShowWindow(edit_cprod, SW_SHOW);
    } else {
        ShowWindow(edit_cprod, SW_HIDE);
    }

    CreateWindowExA(0, "STATIC", "Status:", WS_CHILD | WS_VISIBLE,
        rlx, cy, dpi_scale(60), lbl_h, dlg, NULL, NULL, NULL);
    HWND combo_status = CreateWindowExA(0, "COMBOBOX", NULL,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        rfx, cy - dpi_scale(2), rfw, combo_drop, dlg, (HMENU)(intptr_t)3000, NULL, NULL);
    gui_populate_statuses(app, combo_status, false);
    combo_set_text(combo_status, e->status);
    cy += row_h;

    /* Row 2: Stage Found + custom | Severity */
    CreateWindowExA(0, "STATIC", "Stage Found:", WS_CHILD | WS_VISIBLE,
        lx, cy, dpi_scale(95), lbl_h, dlg, NULL, NULL, NULL);
    HWND combo_stage = CreateWindowExA(0, "COMBOBOX", NULL,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        fx, cy - dpi_scale(2), fw, combo_drop, dlg, (HMENU)(intptr_t)3011, NULL, NULL);
    HWND edit_cstage = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        cx, cy, cw, ctl_h, dlg, (HMENU)(intptr_t)3021, NULL, NULL);
    SendMessageA(edit_cstage, EM_SETLIMITTEXT, MAX_NAME_LEN - 1, 0);
    if (product_other) {
        combo_only_other(combo_stage);
        SetWindowTextA(edit_cstage, e->custom_stage_found);
        ShowWindow(edit_cstage, SW_SHOW);
    } else {
        gui_populate_stages(app, combo_stage, e->product_name);
        SendMessageA(combo_stage, CB_ADDSTRING, 0, (LPARAM)"Other");
        if (e->stage_found_id > 0) {
            combo_set_text(combo_stage, e->stage_found_name);
            ShowWindow(edit_cstage, SW_HIDE);
        } else if (e->custom_stage_found[0]) {
            combo_set_text(combo_stage, "Other");
            SetWindowTextA(edit_cstage, e->custom_stage_found);
            ShowWindow(edit_cstage, SW_SHOW);
        } else {
            ShowWindow(edit_cstage, SW_HIDE);
        }
    }

    CreateWindowExA(0, "STATIC", "Severity:", WS_CHILD | WS_VISIBLE,
        rlx, cy, dpi_scale(60), lbl_h, dlg, NULL, NULL, NULL);
    HWND combo_sev = CreateWindowExA(0, "COMBOBOX", NULL,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        rfx, cy - dpi_scale(2), rfw, combo_drop, dlg, (HMENU)(intptr_t)3001, NULL, NULL);
    combo_populate(combo_sev, SEVERITY_NAMES + 1, SEVERITY_COUNT - 1);
    combo_set_text(combo_sev, e->severity);
    cy += row_h;

    /* Row 3: Suspected Source + custom | Created */
    CreateWindowExA(0, "STATIC", "Suspected Src:", WS_CHILD | WS_VISIBLE,
        lx, cy, dpi_scale(100), lbl_h, dlg, NULL, NULL, NULL);
    HWND combo_source = CreateWindowExA(0, "COMBOBOX", NULL,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        fx, cy - dpi_scale(2), fw, combo_drop, dlg, (HMENU)(intptr_t)3012, NULL, NULL);
    HWND edit_csource = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        cx, cy, cw, ctl_h, dlg, (HMENU)(intptr_t)3022, NULL, NULL);
    SendMessageA(edit_csource, EM_SETLIMITTEXT, MAX_NAME_LEN - 1, 0);
    if (product_other) {
        combo_only_other(combo_source);
        SetWindowTextA(edit_csource, e->custom_suspected_stage);
        ShowWindow(edit_csource, SW_SHOW);
    } else {
        gui_populate_stages(app, combo_source, e->product_name);
        SendMessageA(combo_source, CB_ADDSTRING, 0, (LPARAM)"Other");
        if (e->suspected_stage_id > 0) {
            combo_set_text(combo_source, e->suspected_source_name);
            ShowWindow(edit_csource, SW_HIDE);
        } else if (e->custom_suspected_stage[0]) {
            combo_set_text(combo_source, "Other");
            SetWindowTextA(edit_csource, e->custom_suspected_stage);
            ShowWindow(edit_csource, SW_SHOW);
        } else {
            ShowWindow(edit_csource, SW_HIDE);
        }
    }

    CreateWindowExA(0, "STATIC", "Created:", WS_CHILD | WS_VISIBLE,
        rlx, cy, dpi_scale(60), lbl_h, dlg, NULL, NULL, NULL);
    HWND dtp_created = CreateWindowExA(0, DATETIMEPICK_CLASSA, NULL,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | DTS_SHORTDATEFORMAT,
        rfx, cy - dpi_scale(2), rfw, ctl_h, dlg,
        (HMENU)(intptr_t)3016, NULL, NULL);
    {
        SYSTEMTIME st;
        memset(&st, 0, sizeof(st));
        int y = 0, m = 0, d = 0;
        if (sscanf(e->created_at, "%d-%d-%d", &y, &m, &d) == 3 && y > 1900) {
            st.wYear = (WORD)y;
            st.wMonth = (WORD)m;
            st.wDay = (WORD)d;
            SendMessageA(dtp_created, DTM_SETSYSTEMTIME, GDT_VALID, (LPARAM)&st);
        }
    }
    cy += row_h;

    /* Row 4: Category + custom | Component */
    CreateWindowExA(0, "STATIC", "Category:", WS_CHILD | WS_VISIBLE,
        lx, cy, dpi_scale(90), lbl_h, dlg, NULL, NULL, NULL);
    HWND combo_cat = CreateWindowExA(0, "COMBOBOX", NULL,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        fx, cy - dpi_scale(2), fw, combo_drop, dlg, (HMENU)(intptr_t)3013, NULL, NULL);
    gui_populate_categories(app, combo_cat, false, true);
    HWND edit_ccat = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        cx, cy, cw, ctl_h, dlg, (HMENU)(intptr_t)3023, NULL, NULL);
    SendMessageA(edit_ccat, EM_SETLIMITTEXT, MAX_NAME_LEN - 1, 0);
    if (e->suspected_category_id > 0) {
        combo_set_text(combo_cat, e->category_name);
        ShowWindow(edit_ccat, SW_HIDE);
    } else if (e->custom_suspected_category[0]) {
        combo_set_text(combo_cat, "Other");
        SetWindowTextA(edit_ccat, e->custom_suspected_category);
        ShowWindow(edit_ccat, SW_SHOW);
    } else {
        ShowWindow(edit_ccat, SW_HIDE);
    }

    CreateWindowExA(0, "STATIC", "Component:", WS_CHILD | WS_VISIBLE,
        rlx, cy, dpi_scale(70), lbl_h, dlg, NULL, NULL, NULL);
    HWND combo_comp = CreateWindowExA(0, "COMBOBOX", NULL,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWN | CBS_HASSTRINGS |
        CBS_AUTOHSCROLL | WS_VSCROLL,
        rfx, cy - dpi_scale(2), rfw, combo_drop, dlg, (HMENU)(intptr_t)3024, NULL, NULL);
    SendMessageA(combo_comp, CB_LIMITTEXT, MAX_COMPONENT_LEN - 1, 0);
    gui_populate_components(app, combo_comp);
    cy += row_h;

    /* Row 5: Part number. Designator stays in Component above. */
    CreateWindowExA(0, "STATIC", "Part Number:", WS_CHILD | WS_VISIBLE,
        lx, cy, dpi_scale(100), lbl_h, dlg, NULL, NULL, NULL);
    HWND combo_part = CreateWindowExA(0, "COMBOBOX", NULL,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWN | CBS_HASSTRINGS |
        CBS_AUTOHSCROLL | WS_VSCROLL,
        fx, cy - dpi_scale(2), fw, combo_drop, dlg, (HMENU)(intptr_t)3025, NULL, NULL);
    SendMessageA(combo_part, CB_LIMITTEXT, MAX_PART_NUMBER_LEN - 1, 0);
    gui_populate_part_numbers(app, combo_part);
    cy += row_h;

    /* Several pairs. The boxes above add the next one. Save also keeps a typed pair. */
    s_edit_part_n = db_fetch_defect_parts(app->db, defect_id, s_edit_parts, MAX_DEFECT_PARTS);
    if (s_edit_part_n <= 0 && (e->component[0] || e->part_number[0])) {
        memset(&s_edit_parts[0], 0, sizeof(s_edit_parts[0]));
        str_copy(s_edit_parts[0].component, e->component, MAX_COMPONENT_LEN);
        str_copy(s_edit_parts[0].part_number, e->part_number, MAX_PART_NUMBER_LEN);
        s_edit_part_n = 1;
    }
    s_edit_part_list = CreateWindowExA(WS_EX_CLIENTEDGE, "LISTBOX", NULL,
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY,
        lx, cy, dpi_scale(500), dpi_scale(84), dlg, (HMENU)(intptr_t)3026, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Add",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        lx + dpi_scale(508), cy, dpi_scale(90), dpi_scale(26),
        dlg, (HMENU)(intptr_t)3027, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Remove",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        lx + dpi_scale(508), cy + dpi_scale(32), dpi_scale(90), dpi_scale(26),
        dlg, (HMENU)(intptr_t)3028, NULL, NULL);
    edit_refresh_parts();
    cy += dpi_scale(96);

    /* Row 6: Serial Number + Run Number */
    CreateWindowExA(0, "STATIC", "Serial No:", WS_CHILD | WS_VISIBLE,
        lx, cy, dpi_scale(90), lbl_h, dlg, NULL, NULL, NULL);
    HWND edit_serial = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", e->serial_number,
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        fx, cy, fw, ctl_h, dlg, (HMENU)(intptr_t)3014, NULL, NULL);
    SendMessageA(edit_serial, EM_SETLIMITTEXT, MAX_SERIAL_LEN - 1, 0);

    CreateWindowExA(0, "STATIC", "Run No:", WS_CHILD | WS_VISIBLE,
        rlx, cy, dpi_scale(60), lbl_h, dlg, NULL, NULL, NULL);
    HWND edit_run = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", e->run_number,
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        rfx, cy, rfw, ctl_h, dlg, (HMENU)(intptr_t)3015, NULL, NULL);
    SendMessageA(edit_run, EM_SETLIMITTEXT, MAX_RUN_LEN - 1, 0);
    cy += row_h;

    /* Failure story. This appends a comment; earlier comments stay on View. */
    CreateWindowExA(0, "STATIC", "Comments:", WS_CHILD | WS_VISIBLE,
        lx, cy, dpi_scale(90), lbl_h, dlg, NULL, NULL, NULL);
    HWND edit_comment = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | ES_WANTRETURN,
        fx, cy, dpi_scale(600), dpi_scale(130), dlg, (HMENU)(intptr_t)3002, NULL, NULL);
    SendMessageA(edit_comment, EM_SETLIMITTEXT, MAX_COMMENT_LEN - 1, 0);
    cy += dpi_scale(155);

    /* Buttons */
    CreateWindowExA(0, "BUTTON", "Save",
        WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
        dpi_scale(170), cy, dpi_scale(90), dpi_scale(28), dlg, (HMENU)(intptr_t)IDOK, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Cancel",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(280), cy, dpi_scale(90), dpi_scale(28), dlg, (HMENU)(intptr_t)IDCANCEL, NULL, NULL);

    EnableWindow(app->hwnd_main, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    /* After the dialog themes its children, so the cue is not wiped. */
    gui_set_cue(combo_comp, L"R101, Fil102, or leave blank");
    gui_set_cue(combo_part, L"catalog number, or leave blank");
    gui_set_cue(edit_comment, L"Why this component or unit failed");
    UpdateWindow(dlg);
    SetForegroundWindow(dlg);
    SetFocus(combo_status);

    /* Modal loop */
    bool saved = false;
    MSG msg;
    while (GetMessage(&msg, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;

        if (msg.message == WM_APP) {
            int cmd_id = LOWORD(msg.wParam);
            int cmd_code = HIWORD(msg.wParam);
            if (cmd_id == IDOK) {
                if (edit_commit(app, dlg, e, defect_id,
                                combo_status, combo_sev,
                                combo_product, edit_cprod,
                                combo_stage, edit_cstage,
                                combo_source, edit_csource,
                                combo_cat, edit_ccat,
                                edit_serial, edit_run,
                                edit_comment, dtp_created, combo_comp, combo_part)) {
                    saved = true;
                    break;
                }
            }
            if (cmd_id == IDCANCEL) break;
            if (cmd_id == 3027) {
                edit_part_add(dlg, combo_comp, combo_part);
                continue;
            }
            if (cmd_id == 3028) {
                edit_part_remove(dlg);
                continue;
            }
            if (cmd_id == 3010 && cmd_code == CBN_SELCHANGE) {
                char prod[MAX_NAME_LEN];
                char keep_stage[MAX_NAME_LEN], keep_source[MAX_NAME_LEN];
                combo_get_text(combo_product, prod, sizeof(prod));
                combo_get_text(combo_stage, keep_stage, sizeof(keep_stage));
                combo_get_text(combo_source, keep_source, sizeof(keep_source));
                if (_stricmp(prod, "Other") == 0) {
                    ShowWindow(edit_cprod, SW_SHOW);
                    combo_only_other(combo_stage);
                    combo_only_other(combo_source);
                    ShowWindow(edit_cstage, SW_SHOW);
                    ShowWindow(edit_csource, SW_SHOW);
                    SetFocus(edit_cprod);
                } else if (str_empty(prod)) {
                    custom_entry_set(combo_product, edit_cprod, false);
                    combo_clear(combo_stage);
                    combo_clear(combo_source);
                    custom_entry_set(combo_stage, edit_cstage, false);
                    custom_entry_set(combo_source, edit_csource, false);
                } else {
                    custom_entry_set(combo_product, edit_cprod, false);
                    gui_populate_stages(app, combo_stage, prod);
                    SendMessageA(combo_stage, CB_ADDSTRING, 0, (LPARAM)"Other");
                    gui_populate_stages(app, combo_source, prod);
                    SendMessageA(combo_source, CB_ADDSTRING, 0, (LPARAM)"Other");
                    if (_stricmp(keep_stage, "Other") == 0) {
                        combo_set_text(combo_stage, "Other");
                        ShowWindow(edit_cstage, SW_SHOW);
                    } else {
                        if (keep_stage[0]) combo_set_text(combo_stage, keep_stage);
                        custom_entry_set(combo_stage, edit_cstage, false);
                    }
                    if (_stricmp(keep_source, "Other") == 0) {
                        combo_set_text(combo_source, "Other");
                        ShowWindow(edit_csource, SW_SHOW);
                    } else {
                        if (keep_source[0]) combo_set_text(combo_source, keep_source);
                        custom_entry_set(combo_source, edit_csource, false);
                    }
                }
            } else if (cmd_id == 3011 && cmd_code == CBN_SELCHANGE) {
                custom_entry_set(combo_stage, edit_cstage, true);
            } else if (cmd_id == 3012 && cmd_code == CBN_SELCHANGE) {
                custom_entry_set(combo_source, edit_csource, true);
            } else if (cmd_id == 3013 && cmd_code == CBN_SELCHANGE) {
                custom_entry_set(combo_cat, edit_ccat, true);
            }
        }

        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) break;

        if (!IsDialogMessageA(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }

    free(e);
    s_edit_part_list = NULL;
    if (IsWindow(dlg)) DestroyWindow(dlg);
    EnableWindow(app->hwnd_main, TRUE);
    SetForegroundWindow(app->hwnd_main);

    if (saved) {
        gui_add_custom_product_names(app, app->mng_product_filter);
        gui_add_custom_product_names(app, app->anl_product);
        if (app->show_quality_tab) {
            gui_add_custom_product_names(app, app->qr_filter_value);
            gui_add_custom_category_names(app, app->qr_category_filter);
        }
        show_info(app->hwnd_main, "Defect updated successfully.");
    }
}

/* ──── Bulk Status Update ─────────────────────────────────────────────────── */

void fn_bulk_update_status(AppState *app)
{
    int count = listview_get_selected_count(app->mng_table);
    if (count <= 0) {
        show_error(app->hwnd_main, "Please select one or more defects.");
        return;
    }

    if (!role_at_least(app->user_role, "Technician")) {
        show_error(app->hwnd_main, "You do not have permission for bulk updates.");
        return;
    }

    /* Simple status selection via combo in a small dialog */
    char msg[128];
    snprintf(msg, sizeof(msg), "Update %d defect(s) to which status?", count);

    /* Use a list of statuses */
    StringList *statuses = app->statuses_cache;
    if (!statuses || statuses->count == 0) return;

    /* For simplicity, pick the first non-current status or ask */
    /* Build a simple input box approach */
    int dw = dpi_scale(360), dh = dpi_scale(230);
    HWND dlg = CreateWindowExA(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
        MODAL_POPUP_CLASS, "Bulk Status Update",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, dw, dh,
        app->hwnd_main, NULL, app->hInstance, NULL);

    if (!dlg) {
        show_error(app->hwnd_main, "Failed to create bulk update dialog.");
        return;
    }

    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    MoveWindow(dlg, (sw - dw) / 2, (sh - dh) / 2, dw, dh, TRUE);

    CreateWindowExA(0, "STATIC", msg, WS_CHILD | WS_VISIBLE,
        dpi_scale(20), dpi_scale(15), dpi_scale(320), dpi_scale(20), dlg, NULL, NULL, NULL);
    HWND combo = CreateWindowExA(0, "COMBOBOX", NULL,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        dpi_scale(20), dpi_scale(40), dpi_scale(220), dpi_scale(200), dlg, (HMENU)(intptr_t)3000, NULL, NULL);
    gui_populate_statuses(app, combo, false);
    SendMessageA(combo, CB_SETCURSEL, 0, 0);

    CreateWindowExA(0, "STATIC", "Reason (required):", WS_CHILD | WS_VISIBLE,
        dpi_scale(20), dpi_scale(78), dpi_scale(200), dpi_scale(18), dlg, NULL, NULL, NULL);
    HWND edit_reason = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        dpi_scale(20), dpi_scale(98), dpi_scale(310), dpi_scale(22), dlg, (HMENU)(intptr_t)3001, NULL, NULL);
    SendMessageA(edit_reason, EM_SETLIMITTEXT, 500, 0);

    CreateWindowExA(0, "BUTTON", "Update",
        WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
        dpi_scale(20), dpi_scale(140), dpi_scale(80), dpi_scale(28), dlg, (HMENU)(intptr_t)IDOK, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Cancel",
        WS_CHILD | WS_VISIBLE, dpi_scale(110), dpi_scale(140), dpi_scale(80), dpi_scale(28), dlg, (HMENU)(intptr_t)IDCANCEL, NULL, NULL);

    EnableWindow(app->hwnd_main, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    UpdateWindow(dlg);
    SetForegroundWindow(dlg);

    bool confirmed = false;
    MSG m;
    while (GetMessage(&m, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;
        if (m.message == WM_APP) {
            if (LOWORD(m.wParam) == IDOK) {
                char reason_chk[512];
                GetWindowTextA(edit_reason, reason_chk, sizeof(reason_chk));
                str_trim(reason_chk);
                if (str_empty(reason_chk)) {
                    show_error(dlg, "Enter a reason. It is saved on each defect as a comment.");
                } else {
                    confirmed = true;
                    break;
                }
            }
            if (LOWORD(m.wParam) == IDCANCEL) break;
        }
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) break;
        if (!IsDialogMessageA(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }

    if (confirmed) {
        char new_status[64];
        char reason[512];
        combo_get_text(combo, new_status, sizeof(new_status));
        GetWindowTextA(edit_reason, reason, sizeof(reason));
        str_trim(reason);

        /* Iterate selected items */
        int idx = -1;
        int updated = 0;
        while ((idx = (int)SendMessageA(app->mng_table, LVM_GETNEXTITEM, idx, LVNI_SELECTED)) != -1) {
            char id_str[16];
            listview_get_item_text(app->mng_table, idx, 0, id_str, sizeof(id_str));
            int did = atoi(id_str);
            if (did > 0) {
                char oldst[64] = "";
                char closed_before[64] = "";
                listview_get_item_text(app->mng_table, idx, 11, oldst, sizeof(oldst));
                db_copy_closed_at(app->db, did, closed_before, sizeof(closed_before));
                if (db_update_defect_status(app->db, did, new_status, app->current_user)) {
                    char closed_after[64] = "";
                    db_copy_closed_at(app->db, did, closed_after, sizeof(closed_after));
                    undo_push_status(did, oldst, new_status, closed_before, closed_after);
                    char detail[128];
                    snprintf(detail, sizeof(detail), "Bulk status update to '%s'", new_status);
                    db_add_audit(app->db, did, 0, "BULK_UPDATE", app->current_user, detail);
                    {
                        char note[700];
                        snprintf(note, sizeof(note), "Status -> %s. %s", new_status, reason);
                        db_add_comment(app->db, did, note, app->current_user);
                    }
                    updated++;
                }
            }
        }

        char result[128];
        snprintf(result, sizeof(result), "%d defect(s) updated to '%s'.", updated, new_status);
        show_info(app->hwnd_main, result);
        fn_refresh_manage_table(app);
    }

    if (IsWindow(dlg)) DestroyWindow(dlg);
    EnableWindow(app->hwnd_main, TRUE);
    SetForegroundWindow(app->hwnd_main);
}

/* ──── Search Comments (Trend Analysis) ──────────────────────────────────── */

/* Local control IDs for the search dialog */
#define IDC_SC_KEYWORD   3100
#define IDC_SC_SEARCH    3101
#define IDC_SC_EXPORT    3102
#define IDC_SC_CLOSE     3103
#define IDC_SC_LIST      3104
#define IDC_SC_STATS     3105
#define IDC_SC_VIEW      3106
#define IDC_SC_DATE_FROM 3107
#define IDC_SC_DATE_TO   3108
#define IDC_SC_TOPWORDS  3109

/* Read a DateTimePicker with DTS_SHOWNONE style. Returns true if the user
   has checked the box (i.e. picked a real date), false if blank. On true,
   writes "YYYY-MM-DD" or "YYYY-MM-DD HH:MM:SS" into out. The end_of_day flag
   appends 23:59:59 so a Date-To filter is inclusive of the chosen day. */
static bool sc_read_date(HWND dtp, char *out, int out_len, bool end_of_day)
{
    SYSTEMTIME st;
    LRESULT rc = SendMessageA(dtp, DTM_GETSYSTEMTIME, 0, (LPARAM)&st);
    if (rc != GDT_VALID) { out[0] = '\0'; return false; }
    if (end_of_day) {
        snprintf(out, out_len, "%04d-%02d-%02d 23:59:59",
                 st.wYear, st.wMonth, st.wDay);
    } else {
        snprintf(out, out_len, "%04d-%02d-%02d 00:00:00",
                 st.wYear, st.wMonth, st.wDay);
    }
    return true;
}

/* Re-run the search with current state of keyword + date pickers and refresh
   the listview + stats label. Returns the count for the caller. */
static int sc_run_query(AppState *app, HWND keyword_edit, HWND date_from,
                        HWND date_to, HWND lv, HWND stats_lbl)
{
    char keyword[256];
    GetWindowTextA(keyword_edit, keyword, sizeof(keyword));
    str_trim(keyword);

    listview_clear(lv);
    if (!*keyword) {
        SetWindowTextA(stats_lbl, "Enter a keyword to search comments.");
        return 0;
    }

    char df[32] = "", dt[32] = "";
    sc_read_date(date_from, df, sizeof(df), false);
    sc_read_date(date_to,   dt, sizeof(dt), true);

    CommentSearchResult *rows = NULL;
    int n = db_search_comments(app->db, keyword,
                               df[0] ? df : NULL,
                               dt[0] ? dt : NULL,
                               &rows);

    for (int i = 0; i < n; i++) {
        char id_str[16];
        snprintf(id_str, sizeof(id_str), "%d", rows[i].defect_id);
        int row = listview_add_row(lv, i, id_str);

        /* Date (trim time portion off "YYYY-MM-DD HH:MM:SS") */
        char date_buf[16] = {0};
        memcpy(date_buf, rows[i].timestamp, 10);
        date_buf[10] = '\0';
        listview_set_item(lv, row, 1, date_buf);

        listview_set_item(lv, row, 2, rows[i].product_name);
        listview_set_item(lv, row, 3, rows[i].serial_number);
        listview_set_item(lv, row, 4, rows[i].severity);
        listview_set_item(lv, row, 5, rows[i].status);
        listview_set_item(lv, row, 6, rows[i].user_initials);

        /* Comment excerpt (single-line, truncated) */
        char excerpt[200];
        str_copy(excerpt, rows[i].comment, sizeof(excerpt));
        for (char *p = excerpt; *p; p++) {
            if (*p == '\r' || *p == '\n' || *p == '\t') *p = ' ';
        }
        listview_set_item(lv, row, 7, excerpt);
    }

    /* Build stats text — show count and unique defect/product tallies. */
    int unique_defects = 0, unique_products = 0;
    /* Cheap O(n^2) uniques — fine for the 5000-row LIMIT. */
    for (int i = 0; i < n; i++) {
        bool seen_d = false, seen_p = false;
        for (int j = 0; j < i; j++) {
            if (!seen_d && rows[j].defect_id == rows[i].defect_id) seen_d = true;
            if (!seen_p && strcmp(rows[j].product_name, rows[i].product_name) == 0) seen_p = true;
            if (seen_d && seen_p) break;
        }
        if (!seen_d) unique_defects++;
        if (!seen_p) unique_products++;
    }

    char stats[256];
    if (n >= 5000) {
        snprintf(stats, sizeof(stats),
            "%d comments (capped at 5000), %d unique defects, %d products. Narrow keyword to refine.",
            n, unique_defects, unique_products);
    } else {
        snprintf(stats, sizeof(stats),
            "%d comments matched across %d unique defects and %d products.",
            n, unique_defects, unique_products);
    }
    SetWindowTextA(stats_lbl, stats);

    if (rows) free(rows);
    return n;
}

/* Export the current listview contents to a CSV file. */
static void sc_export_csv(AppState *app, HWND lv)
{
    int n = listview_get_count(lv);
    if (n <= 0) {
        show_info(app->hwnd_main, "No results to export. Run a search first.");
        return;
    }

    char *path = show_save_file_dialog(app->hwnd_main,
        "CSV Files\0*.csv\0All Files\0*.*\0", "Export Comment Search");
    if (!path) return;
    ensure_extension(path, MAX_PATH_LEN, ".csv");

    FILE *f = fopen(path, "w");
    if (!f) { show_error(app->hwnd_main, "Failed to create CSV file."); return; }

    fprintf(f, "Defect ID,Date,Product,Serial,Severity,Status,Initials,Comment\r\n");

    char cells[8][MAX_COMMENT_LEN];
    for (int i = 0; i < n; i++) {
        for (int c = 0; c < 8; c++) {
            cells[c][0] = '\0';
            listview_get_item_text(lv, i, c, cells[c], MAX_COMMENT_LEN);
        }
        /* RFC 4180: quote every field, double embedded quotes. */
        for (int c = 0; c < 8; c++) {
            fputc('"', f);
            for (const char *p = cells[c]; *p; p++) {
                if (*p == '"') fputc('"', f);
                fputc(*p, f);
            }
            fputc('"', f);
            fputc(c == 7 ? '\n' : ',', f);
        }
    }
    fclose(f);

    char msg[MAX_PATH + 64];
    snprintf(msg, sizeof(msg), "Exported %d rows to:\r\n%s", n, path);
    show_info(app->hwnd_main, msg);
}

/* Word-frequency analysis over the matched-comment column of the listview.
   Tokenizes on non-alphanumeric, lowercases, drops very-short tokens and a
   short stopword set, then sorts by frequency descending. Useful for
   trend analysis ("which part name comes up most when units fail?"). */

typedef struct { char word[32]; int count; } WordTally;

static const char *SC_STOPWORDS[] = {
    "the","and","for","with","this","that","was","are","but","not","you","your",
    "from","have","has","had","will","would","could","should","were","its","it's",
    "all","any","can","one","two","than","then","they","them","their","there",
    "when","what","which","who","why","how","into","over","also","been","more"
};
static const int SC_STOPWORDS_N = (int)(sizeof(SC_STOPWORDS) / sizeof(SC_STOPWORDS[0]));

static bool sc_is_stopword(const char *w)
{
    for (int i = 0; i < SC_STOPWORDS_N; i++) {
        if (strcmp(w, SC_STOPWORDS[i]) == 0) return true;
    }
    return false;
}

static int sc_tally_cmp(const void *a, const void *b)
{
    const WordTally *wa = (const WordTally *)a, *wb = (const WordTally *)b;
    if (wb->count != wa->count) return wb->count - wa->count;
    return strcmp(wa->word, wb->word);
}

static void sc_show_top_words(AppState *app, HWND parent, HWND lv)
{
    int n = listview_get_count(lv);
    if (n <= 0) {
        show_info(parent, "Run a search first — the Top Words report works on the current results.");
        return;
    }

    int cap = 1024, tally_n = 0;
    WordTally *tally = (WordTally *)calloc(cap, sizeof(WordTally));
    if (!tally) { show_error(parent, "Out of memory."); return; }

    /* Walk every Comment cell, tokenize, accumulate. */
    char buf[MAX_COMMENT_LEN];
    for (int i = 0; i < n; i++) {
        buf[0] = '\0';
        listview_get_item_text(lv, i, 7, buf, sizeof(buf));
        char *p = buf;
        while (*p) {
            /* skip non-alnum */
            while (*p && !isalnum((unsigned char)*p)) p++;
            if (!*p) break;
            char *start = p;
            while (*p && (isalnum((unsigned char)*p) || *p == '\'')) p++;
            int len = (int)(p - start);
            if (len < 3 || len >= 32) continue;
            char word[32];
            for (int k = 0; k < len; k++) word[k] = (char)tolower((unsigned char)start[k]);
            word[len] = '\0';
            /* drop pure-digit tokens (likely serial/run fragments not useful here) */
            bool any_alpha = false;
            for (int k = 0; k < len; k++) if (isalpha((unsigned char)word[k])) { any_alpha = true; break; }
            if (!any_alpha) continue;
            if (sc_is_stopword(word)) continue;

            /* Linear scan — fine for ~1000 distinct words. Could swap for
               a small hash table if this becomes a bottleneck. */
            int found = -1;
            for (int k = 0; k < tally_n; k++) {
                if (strcmp(tally[k].word, word) == 0) { found = k; break; }
            }
            if (found >= 0) {
                tally[found].count++;
            } else {
                if (tally_n >= cap) {
                    cap *= 2;
                    WordTally *tmp = (WordTally *)realloc(tally, cap * sizeof(WordTally));
                    if (!tmp) break;
                    tally = tmp;
                }
                str_copy(tally[tally_n].word, word, sizeof(tally[tally_n].word));
                tally[tally_n].count = 1;
                tally_n++;
            }
        }
    }

    qsort(tally, tally_n, sizeof(WordTally), sc_tally_cmp);

    /* Build a small popup with a listview showing top 50. Single-shot modal
       — uses MessageBox-style layout because we already have full content. */
    int top = tally_n < 50 ? tally_n : 50;
    int total = 0;
    for (int i = 0; i < tally_n; i++) total += tally[i].count;

    int dw = dpi_scale(380), dh = dpi_scale(500);
    HWND dlg = CreateWindowExA(WS_EX_DLGMODALFRAME,
        MODAL_POPUP_CLASS, "Top Words in Matched Comments",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, dw, dh,
        parent, NULL, app->hInstance, NULL);
    if (!dlg) { free(tally); return; }
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    MoveWindow(dlg, (sw - dw) / 2, (sh - dh) / 2, dw, dh, TRUE);

    char header[128];
    snprintf(header, sizeof(header),
        "Top %d words across %d comments (%d total tokens, %d distinct).",
        top, n, total, tally_n);
    CreateWindowExA(0, "STATIC", header, WS_CHILD | WS_VISIBLE,
        dpi_scale(10), dpi_scale(8), dpi_scale(dw - 20), dpi_scale(34),
        dlg, NULL, NULL, NULL);

    HWND tw_lv = CreateWindowExA(WS_EX_CLIENTEDGE, WC_LISTVIEWA, "",
        WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SHOWSELALWAYS,
        dpi_scale(10), dpi_scale(48), dpi_scale(dw - 20), dpi_scale(dh - 100),
        dlg, NULL, NULL, NULL);
    ListView_SetExtendedListViewStyle(tw_lv, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
    listview_add_column(tw_lv, 0, "#", 30);
    listview_add_column(tw_lv, 1, "Word", 150);
    listview_add_column(tw_lv, 2, "Hits", 60);
    listview_add_column(tw_lv, 3, "% of total", 80);

    for (int i = 0; i < top; i++) {
        char rank[8]; snprintf(rank, sizeof(rank), "%d", i + 1);
        int row = listview_add_row(tw_lv, i, rank);
        listview_set_item(tw_lv, row, 1, tally[i].word);
        char hits[16]; snprintf(hits, sizeof(hits), "%d", tally[i].count);
        listview_set_item(tw_lv, row, 2, hits);
        char pct[16];
        snprintf(pct, sizeof(pct), "%.1f%%",
                 total > 0 ? 100.0 * tally[i].count / total : 0.0);
        listview_set_item(tw_lv, row, 3, pct);
    }

    CreateWindowExA(0, "BUTTON", "Close",
        WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
        dpi_scale((dw - 100) / 2), dpi_scale(dh - 44), dpi_scale(100), dpi_scale(28),
        dlg, (HMENU)(intptr_t)IDCANCEL, NULL, NULL);

    EnableWindow(parent, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    UpdateWindow(dlg);
    SetForegroundWindow(dlg);

    MSG m;
    while (GetMessage(&m, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;
        if (m.message == WM_APP && LOWORD(m.wParam) == IDCANCEL) break;
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) break;
        if (!IsDialogMessageA(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }

    if (IsWindow(dlg)) DestroyWindow(dlg);
    EnableWindow(parent, TRUE);
    SetForegroundWindow(parent);
    free(tally);
}

void fn_search_comments(AppState *app)
{
    int dw = dpi_scale(960), dh = dpi_scale(620);
    HWND dlg = CreateWindowExA(WS_EX_DLGMODALFRAME,
        MODAL_POPUP_CLASS, "Search Comments",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_SIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, dw, dh,
        app->hwnd_main, NULL, app->hInstance, NULL);

    if (!dlg) {
        show_error(app->hwnd_main, "Failed to create search dialog.");
        return;
    }

    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    MoveWindow(dlg, (sw - dw) / 2, (sh - dh) / 2, dw, dh, TRUE);

    /* Row 1: keyword + primary actions */
    CreateWindowExA(0, "STATIC", "Keyword:", WS_CHILD | WS_VISIBLE,
        dpi_scale(10), dpi_scale(14), dpi_scale(60), dpi_scale(20),
        dlg, NULL, NULL, NULL);
    HWND keyword_edit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        dpi_scale(75), dpi_scale(12), dpi_scale(380), dpi_scale(24),
        dlg, (HMENU)(intptr_t)IDC_SC_KEYWORD, NULL, NULL);
    SendMessageA(keyword_edit, EM_SETLIMITTEXT, 255, 0);

    CreateWindowExA(0, "BUTTON", "Search",
        WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
        dpi_scale(465), dpi_scale(11), dpi_scale(80), dpi_scale(26),
        dlg, (HMENU)(intptr_t)IDC_SC_SEARCH, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Top Words", WS_CHILD | WS_VISIBLE,
        dpi_scale(555), dpi_scale(11), dpi_scale(90), dpi_scale(26),
        dlg, (HMENU)(intptr_t)IDC_SC_TOPWORDS, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "View Defect", WS_CHILD | WS_VISIBLE,
        dpi_scale(655), dpi_scale(11), dpi_scale(95), dpi_scale(26),
        dlg, (HMENU)(intptr_t)IDC_SC_VIEW, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Export CSV", WS_CHILD | WS_VISIBLE,
        dpi_scale(760), dpi_scale(11), dpi_scale(95), dpi_scale(26),
        dlg, (HMENU)(intptr_t)IDC_SC_EXPORT, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Close", WS_CHILD | WS_VISIBLE,
        dpi_scale(dw - 100), dpi_scale(11), dpi_scale(80), dpi_scale(26),
        dlg, (HMENU)(intptr_t)IDC_SC_CLOSE, NULL, NULL);

    /* Row 2: date range (DTS_SHOWNONE allows an "unchecked" / empty state) */
    CreateWindowExA(0, "STATIC", "From:", WS_CHILD | WS_VISIBLE,
        dpi_scale(10), dpi_scale(46), dpi_scale(35), dpi_scale(20),
        dlg, NULL, NULL, NULL);
    HWND date_from = CreateWindowExA(0, DATETIMEPICK_CLASSA, "",
        WS_CHILD | WS_VISIBLE | DTS_SHORTDATEFORMAT | DTS_SHOWNONE,
        dpi_scale(48), dpi_scale(44), dpi_scale(130), dpi_scale(22),
        dlg, (HMENU)(intptr_t)IDC_SC_DATE_FROM, NULL, NULL);

    CreateWindowExA(0, "STATIC", "To:", WS_CHILD | WS_VISIBLE,
        dpi_scale(190), dpi_scale(46), dpi_scale(22), dpi_scale(20),
        dlg, NULL, NULL, NULL);
    HWND date_to = CreateWindowExA(0, DATETIMEPICK_CLASSA, "",
        WS_CHILD | WS_VISIBLE | DTS_SHORTDATEFORMAT | DTS_SHOWNONE,
        dpi_scale(215), dpi_scale(44), dpi_scale(130), dpi_scale(22),
        dlg, (HMENU)(intptr_t)IDC_SC_DATE_TO, NULL, NULL);

    /* Start both pickers unchecked (no date filter). */
    SendMessageA(date_from, DTM_SETSYSTEMTIME, GDT_NONE, 0);
    SendMessageA(date_to,   DTM_SETSYSTEMTIME, GDT_NONE, 0);

    /* Stats line below the date row */
    HWND stats_lbl = CreateWindowExA(0, "STATIC",
        "Enter a keyword, optionally pick a date range, then Search. "
        "Top Words shows trending vocabulary across the current results.",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(10), dpi_scale(74), dpi_scale(dw - 20), dpi_scale(18),
        dlg, (HMENU)(intptr_t)IDC_SC_STATS, NULL, NULL);

    /* Results listview */
    HWND lv = CreateWindowExA(WS_EX_CLIENTEDGE, WC_LISTVIEWA, "",
        WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_SINGLESEL,
        dpi_scale(10), dpi_scale(98), dpi_scale(dw - 20), dpi_scale(dh - 140),
        dlg, (HMENU)(intptr_t)IDC_SC_LIST, NULL, NULL);
    ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
    listview_add_column(lv, 0, "Defect", 60);
    listview_add_column(lv, 1, "Date", 90);
    listview_add_column(lv, 2, "Product", 110);
    listview_add_column(lv, 3, "Serial", 110);
    listview_add_column(lv, 4, "Severity", 70);
    listview_add_column(lv, 5, "Status", 80);
    listview_add_column(lv, 6, "By", 50);
    listview_add_column(lv, 7, "Comment", 350);

    EnableWindow(app->hwnd_main, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    UpdateWindow(dlg);
    SetForegroundWindow(dlg);
    SetFocus(keyword_edit);

    /* Modal message loop */
    MSG m;
    while (GetMessage(&m, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;

        if (m.message == WM_APP) {
            int cmd = LOWORD(m.wParam);
            if (cmd == IDC_SC_SEARCH) {
                sc_run_query(app, keyword_edit, date_from, date_to, lv, stats_lbl);
            } else if (cmd == IDC_SC_TOPWORDS) {
                sc_show_top_words(app, dlg, lv);
            } else if (cmd == IDC_SC_EXPORT) {
                sc_export_csv(app, lv);
            } else if (cmd == IDC_SC_VIEW) {
                int sel = listview_get_selected(lv);
                if (sel < 0) {
                    show_info(dlg, "Select a row first.");
                } else {
                    char id_str[16];
                    listview_get_item_text(lv, sel, 0, id_str, sizeof(id_str));
                    int did = atoi(id_str);
                    DefectEntry *e = did > 0 ? db_get_defect(app->db, did) : NULL;
                    if (!e) {
                        show_error(dlg, "Failed to load defect.");
                    } else {
                        CommentEntry *cmts = NULL;
                        int cc = db_fetch_comments(app->db, did, &cmts);
                        char buf[4096];
                        int off = snprintf(buf, sizeof(buf),
                            "Defect #%d\r\nProduct: %s\r\nSerial: %s\r\n"
                            "Run: %s\r\nSeverity: %s   Status: %s\r\n"
                            "Created: %s by %s\r\n\r\n== Comments ==\r\n",
                            e->id, e->product_name, e->serial_number,
                            e->run_number, e->severity, e->status,
                            e->created_at, e->initials);
                        for (int j = 0; j < cc && off < (int)sizeof(buf) - 64; j++) {
                            off += snprintf(buf + off, sizeof(buf) - off,
                                "[%s %s]\r\n%s\r\n\r\n",
                                cmts[j].timestamp, cmts[j].user_initials, cmts[j].comment);
                        }
                        if (cmts) free(cmts);
                        free(e);
                        MessageBoxA(dlg, buf, "Defect Details", MB_OK | MB_ICONINFORMATION);
                    }
                }
            } else if (cmd == IDC_SC_CLOSE || cmd == IDCANCEL) {
                break;
            }
        }
        /* Enter in keyword field triggers search. */
        if (m.message == WM_KEYDOWN && m.wParam == VK_RETURN && GetFocus() == keyword_edit) {
            sc_run_query(app, keyword_edit, date_from, date_to, lv, stats_lbl);
            continue;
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

/* ──── Delete Attachment ──────────────────────────────────────────────────── */

void fn_delete_attachment(AppState *app, HWND parent, int attachment_id,
                          const char *file_path, int defect_id)
{
    HWND owner = parent ? parent : app->hwnd_main;
    if (!role_at_least(app->user_role, "Technician")) {
        show_error(owner, "Technician or higher is required to delete attachments.");
        return;
    }
    if (!show_confirm(owner, "Delete this attachment?")) return;
    db_delete_attachment(app->db, attachment_id);
    /* Optionally delete the file */
    if (file_path && file_exists(file_path)) {
        DeleteFileA(file_path);
    }
    db_add_audit(app->db, defect_id, 0, "DELETE_ATTACHMENT", app->current_user,
                 file_path ? file_path : "(unknown)");
}

/* ──── Analysis ───────────────────────────────────────────────────────────── */

static void chart_note_trunc(char *title, int title_len, int shown, int total, int latest)
{
    char extra[40];
    if (!title || title_len <= 0 || shown <= 0 || total <= shown) return;
    snprintf(extra, sizeof(extra), latest ? " (latest %d of %d)" : " (top %d of %d)",
             shown, total);
    if ((int)strlen(title) + (int)strlen(extra) < title_len)
        strcat(title, extra);
}

static int export_chart_beside(const char *csv_path, HWND chart, const char *suffix)
{
    char bmp[MAX_PATH_LEN];
    if (!csv_path || !chart || !suffix) return 0;
    if (!path_with_suffix(csv_path, suffix, ".bmp", bmp, (int)sizeof(bmp)))
        return 0;
    return chart_export_bitmap(chart, bmp) ? 1 : 0;
}

void fn_update_analysis(AppState *app)
{
    char product[MAX_NAME_LEN], status[64], serial[MAX_SERIAL_LEN];
    combo_get_text(app->anl_product, product, sizeof(product));
    combo_get_text(app->anl_status, status, sizeof(status));
    GetWindowTextA(app->anl_serial, serial, sizeof(serial));
    str_trim(serial);
    {
        char canon[MAX_SERIAL_LEN];
        if (serial[0] && db_resolve_serial_code(app->db, serial, canon, sizeof(canon)))
            str_copy(serial, canon, sizeof(serial));
    }

    /* Get date range from date pickers */
    char date_from[32] = "", date_to[32] = "";
    SYSTEMTIME st;
    if (SendMessageA(app->anl_date_from, DTM_GETSYSTEMTIME, 0, (LPARAM)&st) == GDT_VALID) {
        snprintf(date_from, sizeof(date_from), "%04d-%02d-%02d", st.wYear, st.wMonth, st.wDay);
    }
    if (SendMessageA(app->anl_date_to, DTM_GETSYSTEMTIME, 0, (LPARAM)&st) == GDT_VALID) {
        snprintf(date_to, sizeof(date_to), "%04d-%02d-%02d 23:59:59", st.wYear, st.wMonth, st.wDay);
    }

    int top_idx = listview_get_top_index(app->anl_table);
    char sel_id[32] = "";
    int sel = listview_get_selected(app->anl_table);
    if (sel >= 0)
        listview_get_item_text(app->anl_table, sel, 0, sel_id, sizeof(sel_id));

    /* Always restore standard Analyze columns (Aging Report swaps them) */
    SendMessageA(app->anl_table, WM_SETREDRAW, FALSE, 0);
    listview_clear(app->anl_table);
    while (SendMessageA(app->anl_table, LVM_DELETECOLUMN, 0, 0)) {}
    {
        int widths[] = { 40, 80, 80, 80, 80, 60, 80, 80, 70, 120, 90, 110 };
        const char *cols[] = { "ID", "Product", "Stage", "Source", "Category",
                               "Severity", "Serial", "Run", "Status", "Created",
                               "Component", "Part Number" };
        for (int i = 0; i < 12; i++)
            listview_add_column(app->anl_table, i, cols[i], widths[i]);
    }

    DefectList *list = db_fetch_defects(app->db, status, product, serial, date_from, date_to, false, false);

    if (list && list->count > 0) {
        for (int i = 0; i < list->count; i++) {
            DefectEntry *e = &list->entries[i];
            char id_str[16];
            snprintf(id_str, sizeof(id_str), "%d", e->id);
            int row = listview_add_row(app->anl_table, i, id_str);
            listview_set_item(app->anl_table, row, 1, e->product_name);
            listview_set_item(app->anl_table, row, 2, e->stage_found_name);
            listview_set_item(app->anl_table, row, 3, e->suspected_source_name);
            listview_set_item(app->anl_table, row, 4, e->category_name);
            listview_set_item(app->anl_table, row, 5, e->severity);
            listview_set_item(app->anl_table, row, 6, e->serial_number);
            listview_set_item(app->anl_table, row, 7, e->run_number);
            listview_set_item(app->anl_table, row, 8, e->status);
            listview_set_item(app->anl_table, row, 9, e->created_at);
            listview_set_item(app->anl_table, row, 10, entry_component_text(e));
            listview_set_item(app->anl_table, row, 11, entry_part_text(e));
        }
        defect_list_free(list);

        if (sel_id[0] && strcmp(sel_id, "—") != 0) {
            int n = listview_get_count(app->anl_table);
            for (int i = 0; i < n; i++) {
                char id[32];
                listview_get_item_text(app->anl_table, i, 0, id, sizeof(id));
                if (strcmp(id, sel_id) == 0) {
                    ListView_SetItemState(app->anl_table, i,
                        LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                    break;
                }
            }
        }
        listview_restore_top_index(app->anl_table, top_idx);
    } else {
        if (list) defect_list_free(list);
        listview_set_empty_message(app->anl_table,
            "No defects in this range — adjust filters or date");
    }
    SendMessageA(app->anl_table, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(app->anl_table, NULL, FALSE);

    /* ── Analysis Charts ──────────────────────────────────────────────── */

    /* Get granularity selection */
    char gran[32];
    combo_get_text(app->anl_granularity, gran, sizeof(gran));

    /* Bar chart: Defects per Product */
    {
        AggregateRow *rows = NULL;
        int cnt = db_aggregate_defects(app->db, "product", status, product, serial, date_from, date_to, &rows);
        if (cnt > 0) {
            const char *lbls[MAX_CHART_ITEMS]; double vals[MAX_CHART_ITEMS];
            int n = cnt < MAX_CHART_ITEMS ? cnt : MAX_CHART_ITEMS;
            for (int i = 0; i < n; i++) { lbls[i] = rows[i].label; vals[i] = (double)rows[i].count; }
            char title[128];
            snprintf(title, sizeof(title), "Defects per Product");
            chart_note_trunc(title, (int)sizeof(title), n, cnt, 0);
            chart_set_title(app->anl_chart_product, title);
            chart_set_data(app->anl_chart_product, CHART_BAR, lbls, vals, n);
        } else {
            chart_clear(app->anl_chart_product);
            chart_set_title(app->anl_chart_product, "Defects per Product — no data");
        }
        if (rows) free(rows);
    }

    /* Bar chart: Defects per Component. Blank names stay off the chart. */
    if (app->anl_chart_component) {
        AggregateRow *rows = NULL;
        int cnt = db_aggregate_defects(app->db, "component", status, product, serial, date_from, date_to, &rows);
        if (cnt > 0) {
            const char *lbls[MAX_CHART_ITEMS]; double vals[MAX_CHART_ITEMS];
            int n = cnt < MAX_CHART_ITEMS ? cnt : MAX_CHART_ITEMS;
            for (int i = 0; i < n; i++) { lbls[i] = rows[i].label; vals[i] = (double)rows[i].count; }
            char title[128];
            snprintf(title, sizeof(title), "Defects per Component");
            chart_note_trunc(title, (int)sizeof(title), n, cnt, 0);
            chart_set_title(app->anl_chart_component, title);
            chart_set_data(app->anl_chart_component, CHART_BAR, lbls, vals, n);
        } else {
            chart_clear(app->anl_chart_component);
            chart_set_title(app->anl_chart_component, "Component — no data");
        }
        if (rows) free(rows);
    }

    /* Bar chart: Defects per Stage Found */
    {
        AggregateRow *rows = NULL;
        int cnt = db_aggregate_defects(app->db, "stage", status, product, serial, date_from, date_to, &rows);
        if (cnt > 0) {
            const char *lbls[MAX_CHART_ITEMS]; double vals[MAX_CHART_ITEMS];
            int n = cnt < MAX_CHART_ITEMS ? cnt : MAX_CHART_ITEMS;
            for (int i = 0; i < n; i++) { lbls[i] = rows[i].label; vals[i] = (double)rows[i].count; }
            char title[128];
            snprintf(title, sizeof(title), "Defects per Stage Found");
            chart_note_trunc(title, (int)sizeof(title), n, cnt, 0);
            chart_set_title(app->anl_chart_stage, title);
            chart_set_data(app->anl_chart_stage, CHART_BAR, lbls, vals, n);
        } else {
            chart_clear(app->anl_chart_stage);
            chart_set_title(app->anl_chart_stage, "Stage Found — no data");
        }
        if (rows) free(rows);
    }

    /* Pie chart: Suspected Sources (combines stage + category like Python version) */
    {
        AggregateRow *rows = NULL;
        int cnt = db_aggregate_suspected_sources(app->db, status, product, serial, date_from, date_to, &rows);
        if (cnt > 0) {
            const char *lbls[MAX_CHART_ITEMS]; double vals[MAX_CHART_ITEMS];
            int n = cnt < MAX_CHART_ITEMS ? cnt : MAX_CHART_ITEMS;
            for (int i = 0; i < n; i++) { lbls[i] = rows[i].label; vals[i] = (double)rows[i].count; }
            char title[128];
            snprintf(title, sizeof(title), "Suspected Sources");
            chart_note_trunc(title, (int)sizeof(title), n, cnt, 0);
            chart_set_title(app->anl_chart_source, title);
            chart_set_data(app->anl_chart_source, CHART_PIE, lbls, vals, n);
        } else {
            chart_clear(app->anl_chart_source);
            chart_set_title(app->anl_chart_source, "Suspected Sources — no data");
        }
        if (rows) free(rows);
    }

    /* Line chart: Defects Over Time */
    {
        TimeSeriesRow *rows = NULL;
        int cnt = db_aggregate_defects_by_time(app->db, gran, status, product, serial,
                                               date_from, date_to, NULL, NULL, false, &rows);
        if (cnt > 0) {
            const char *lbls[MAX_CHART_ITEMS]; double vals[MAX_CHART_ITEMS];
            int n = cnt < MAX_CHART_ITEMS ? cnt : MAX_CHART_ITEMS;
            int start = (cnt > n) ? cnt - n : 0;
            for (int i = 0; i < n; i++) {
                lbls[i] = rows[start + i].period;
                vals[i] = (double)rows[start + i].count;
            }
            char title[128];
            if (_stricmp(gran, "Weekly") == 0)
                snprintf(title, sizeof(title), "Defects Over Time (week starting Monday)");
            else
                snprintf(title, sizeof(title), "Defects Over Time (%s)", gran);
            chart_note_trunc(title, (int)sizeof(title), n, cnt, 1);
            chart_set_title(app->anl_chart_timeline, title);
            chart_set_data(app->anl_chart_timeline, CHART_LINE, lbls, vals, n);
        } else {
            chart_clear(app->anl_chart_timeline);
            chart_set_title(app->anl_chart_timeline, "Over Time — no data");
        }
        if (rows) free(rows);
    }

    get_current_time_hmss(app->last_data_refresh, sizeof(app->last_data_refresh));
    gui_update_statusbar(app);
}

void fn_clear_analyze_filters(AppState *app)
{
    SendMessageA(app->anl_product, CB_SETCURSEL, 0, 0);
    SendMessageA(app->anl_status, CB_SETCURSEL, 0, 0);
    SetWindowTextA(app->anl_serial, "");
    /* Reset date pickers to no selection */
    SendMessageA(app->anl_date_from, DTM_SETSYSTEMTIME, GDT_NONE, 0);
    SendMessageA(app->anl_date_to, DTM_SETSYSTEMTIME, GDT_NONE, 0);
    if (app->anl_range)
        SendMessageA(app->anl_range, CB_SETCURSEL, 0, 0);
    fn_update_analysis(app);
}

void fn_show_aging_report(AppState *app)
{
    AgingRow *rows = NULL;
    int count = db_fetch_aging_report(app->db, &rows);

    /* Reuse the analysis table */
    /* Clear and set up aging columns */
    listview_clear(app->anl_table);

    /* Remove existing columns and add aging ones */
    while (SendMessageA(app->anl_table, LVM_DELETECOLUMN, 0, 0)) {}
    listview_add_column(app->anl_table, 0, "ID", 50);
    listview_add_column(app->anl_table, 1, "Product", 120);
    listview_add_column(app->anl_table, 2, "Serial Number", 120);
    listview_add_column(app->anl_table, 3, "Status", 80);
    listview_add_column(app->anl_table, 4, "Created At", 140);
    listview_add_column(app->anl_table, 5, "Age (Days)", 80);

    if (count <= 0) {
        listview_set_empty_message(app->anl_table, "No open aging defects — all clear");
        if (rows) free(rows);
        return;
    }

    for (int i = 0; i < count; i++) {
        char id_str[16], age_str[16];
        snprintf(id_str, sizeof(id_str), "%d", rows[i].id);
        snprintf(age_str, sizeof(age_str), "%d", rows[i].age_days);
        int row = listview_add_row(app->anl_table, i, id_str);
        listview_set_item(app->anl_table, row, 1, rows[i].product);
        listview_set_item(app->anl_table, row, 2, rows[i].serial_number);
        listview_set_item(app->anl_table, row, 3, rows[i].status);
        listview_set_item(app->anl_table, row, 4, rows[i].created_at);
        listview_set_item(app->anl_table, row, 5, age_str);
    }

    if (rows) free(rows);
}

void fn_export_csv(AppState *app)
{
    char *path = show_save_file_dialog(app->hwnd_main,
        "CSV Files\0*.csv\0All Files\0*.*\0", "Export CSV");
    if (!path) return;

    char filepath[MAX_PATH_LEN];
    char msg[MAX_PATH_LEN + 180];
    int csv_rc;
    int charts = 0;
    int aging = 0;
    int c;

    str_copy(filepath, path, MAX_PATH_LEN);
    ensure_extension(filepath, sizeof(filepath), ".csv");

    csv_rc = listview_write_csv(app->anl_table, filepath);
    if (csv_rc < 0) {
        show_error(app->hwnd_main, "No data to export. Run analysis first.");
        return;
    }
    if (csv_rc == 0) {
        show_error(app->hwnd_main, "Failed to create CSV file.");
        return;
    }

    /* Aging Report reuses the table. Its rows are not the four analysis charts. */
    for (c = 0; c < 30; c++) {
        LVCOLUMNA lvc;
        char hdr[128] = "";
        memset(&lvc, 0, sizeof(lvc));
        lvc.mask = LVCF_TEXT;
        lvc.pszText = hdr;
        lvc.cchTextMax = (int)sizeof(hdr);
        if (!SendMessageA(app->anl_table, LVM_GETCOLUMNA, (WPARAM)c, (LPARAM)&lvc)) break;
        if (strcmp(hdr, "Age (Days)") == 0) aging = 1;
    }
    if (!aging) {
        charts += export_chart_beside(filepath, app->anl_chart_product, "_product");
        charts += export_chart_beside(filepath, app->anl_chart_component, "_component");
        charts += export_chart_beside(filepath, app->anl_chart_stage, "_stage");
        charts += export_chart_beside(filepath, app->anl_chart_source, "_source");
        charts += export_chart_beside(filepath, app->anl_chart_timeline, "_time");
        snprintf(msg, sizeof(msg),
                 "Saved the table and %d chart images beside it:\n%s", charts, filepath);
    } else {
        snprintf(msg, sizeof(msg), "Aging table exported to:\n%s", filepath);
    }
    show_info(app->hwnd_main, msg);
}

void fn_export_manage_table(AppState *app)
{
    char *path = show_save_file_dialog(app->hwnd_main,
        "CSV Files\0*.csv\0All Files\0*.*\0", "Export Manage Table");
    if (!path) return;

    char filepath[MAX_PATH_LEN];
    char msg[MAX_PATH_LEN + 64];
    int csv_rc;

    str_copy(filepath, path, MAX_PATH_LEN);
    ensure_extension(filepath, sizeof(filepath), ".csv");
    csv_rc = listview_write_csv(app->mng_table, filepath);
    if (csv_rc < 0) {
        show_error(app->hwnd_main, "The manage table has no columns to export.");
        return;
    }
    if (csv_rc == 0) {
        show_error(app->hwnd_main, "Failed to create CSV file.");
        return;
    }
    snprintf(msg, sizeof(msg), "Manage table exported to:\n%s", filepath);
    show_info(app->hwnd_main, msg);
}

/* ──── Dashboard ──────────────────────────────────────────────────────────── */

void fn_update_dashboard(AppState *app)
{
    DashboardMetrics m;
    db_get_dashboard_metrics(app->db, &m);

    /*
     * Only freeze/force-paint when the Dashboard tab page is the selected page.
     * Use the WS_VISIBLE style bit (not IsWindowVisible): during startup the main
     * window is still hidden so IsWindowVisible is false for every page, but
     * gui_show_tab_page has already marked the active page with WS_VISIBLE.
     *
     * Forcing RedrawWindow(RDW_ALLCHILDREN|RDW_UPDATENOW) on a non-selected tab
     * page paints chart children over the Log tab after login (refresh-fix
     * regression). Data is still updated so the next visit/F5 is current.
     */
    HWND page = app->tab_pages[TAB_DASHBOARD];
    BOOL page_selected = page &&
        (GetWindowLongA(page, GWL_STYLE) & WS_VISIBLE);

    if (page_selected)
        SendMessageA(page, WM_SETREDRAW, FALSE, 0);

    int stats_top = listview_get_top_index(app->dash_stats_table);

    char buf[128];
    snprintf(buf, sizeof(buf), "Open Work: %d", m.open_work_count);
    set_window_text_if_changed(app->dash_open_label, buf);

    snprintf(buf, sizeof(buf), "Critical: %d", m.critical_count);
    set_window_text_if_changed(app->dash_crit_label, buf);

    snprintf(buf, sizeof(buf), "Resolution: %.1f%%", m.resolution_rate);
    set_window_text_if_changed(app->dash_rate_label, buf);

    if (app->dash_units_label) {
        if (m.total_units_produced > 0)
            snprintf(buf, sizeof(buf), "Units: %d  |  FPY: %.0f%%",
                     m.total_units_produced, m.first_pass_yield);
        else
            snprintf(buf, sizeof(buf), "Units / FPY: enter runs");
        set_window_text_if_changed(app->dash_units_label, buf);
    }

    if (app->dash_summary) {
        char comp[80], mttr[40], fpy[48], line[220];
        if (m.top_component[0] && m.top_component_count > 0)
            snprintf(comp, sizeof(comp), "%s (%d)", m.top_component, m.top_component_count);
        else
            snprintf(comp, sizeof(comp), "None yet");
        if (m.mttr_hours > 0) {
            if (m.mttr_hours < 24)
                snprintf(mttr, sizeof(mttr), "%.1f hours", m.mttr_hours);
            else
                snprintf(mttr, sizeof(mttr), "%.1f days", m.mttr_hours / 24.0);
        } else {
            snprintf(mttr, sizeof(mttr), "N/A");
        }
        if (m.total_units_produced > 0)
            snprintf(fpy, sizeof(fpy), "%.0f%%", m.first_pass_yield);
        else
            snprintf(fpy, sizeof(fpy), "N/A");
        snprintf(line, sizeof(line), "Top component: %s    MTTR: %s    FPY: %s",
                 comp, mttr, fpy);
        set_window_text_if_changed(app->dash_summary, line);
    }

    /* Update stats table (preserve scroll if user scrolled the metrics list) */
    SendMessageA(app->dash_stats_table, WM_SETREDRAW, FALSE, 0);
    listview_clear(app->dash_stats_table);

    struct { const char *metric; int value; } int_stats[] = {
        { "Total Defects", m.total_count },
        { "Open Work (not closed)", m.open_work_count },
        { "Open (status=Open)", m.open_count },
        { "Resolved", m.resolved_count },
        { "Critical", m.critical_count },
        { "Manufacturing Defects", m.manufacturing_defects },
        { "Label Defects", m.label_defects },
    };

    int row_idx = 0;
    for (int i = 0; i < 7; i++) {
        int row = listview_add_row(app->dash_stats_table, row_idx++, int_stats[i].metric);
        char val[32];
        snprintf(val, sizeof(val), "%d", int_stats[i].value);
        listview_set_item(app->dash_stats_table, row, 1, val);
    }

    int row = listview_add_row(app->dash_stats_table, row_idx++, "Top component");
    if (m.top_component[0] && m.top_component_count > 0)
        snprintf(buf, sizeof(buf), "%s (%d)", m.top_component, m.top_component_count);
    else
        snprintf(buf, sizeof(buf), "None yet");
    listview_set_item(app->dash_stats_table, row, 1, buf);

    /* Resolution rate */
    row = listview_add_row(app->dash_stats_table, row_idx++, "Resolution Rate");
    snprintf(buf, sizeof(buf), "%.1f%%", m.resolution_rate);
    listview_set_item(app->dash_stats_table, row, 1, buf);

    /* Advanced metrics */
    row = listview_add_row(app->dash_stats_table, row_idx++, "--- Quality / Production ---");
    listview_set_item(app->dash_stats_table, row, 1, "");

    /* MTTR uses closed_at when available */
    row = listview_add_row(app->dash_stats_table, row_idx++, "MTTR (created → closed)");
    if (m.mttr_hours > 0) {
        if (m.mttr_hours < 24)
            snprintf(buf, sizeof(buf), "%.1f hours", m.mttr_hours);
        else
            snprintf(buf, sizeof(buf), "%.1f days", m.mttr_hours / 24.0);
    } else {
        snprintf(buf, sizeof(buf), "N/A");
    }
    listview_set_item(app->dash_stats_table, row, 1, buf);

    /* Unit-based FPY requires production runs */
    row = listview_add_row(app->dash_stats_table, row_idx++, "First Pass Yield (FPY)");
    if (m.total_units_produced > 0)
        snprintf(buf, sizeof(buf), "%.1f%%  (%d units w/ defects on recorded runs)",
                 m.first_pass_yield, m.units_with_defects);
    else
        snprintf(buf, sizeof(buf), "N/A — enter production runs");
    listview_set_item(app->dash_stats_table, row, 1, buf);

    /* DPMO labeled as defects per million units */
    row = listview_add_row(app->dash_stats_table, row_idx++, "DPMU (defects on recorded runs / million units)");
    if (m.total_units_produced > 0)
        snprintf(buf, sizeof(buf), "%.0f  (%d defects on runs)",
                 m.dpmo, m.defects_on_recorded_runs);
    else
        snprintf(buf, sizeof(buf), "N/A (no production data)");
    listview_set_item(app->dash_stats_table, row, 1, buf);

    row = listview_add_row(app->dash_stats_table, row_idx++, "Defects per 1000 units");
    if (m.total_units_produced > 0)
        snprintf(buf, sizeof(buf), "%.2f", m.defects_per_1000);
    else
        snprintf(buf, sizeof(buf), "N/A");
    listview_set_item(app->dash_stats_table, row, 1, buf);

    /* Units produced */
    row = listview_add_row(app->dash_stats_table, row_idx++, "Units Produced");
    snprintf(buf, sizeof(buf), "%d", m.total_units_produced);
    listview_set_item(app->dash_stats_table, row, 1, buf);

    row = listview_add_row(app->dash_stats_table, row_idx++, "Database location");
    listview_set_item(app->dash_stats_table, row, 1,
                      m.network_mode ? "Network share (multi-user)" : "Local disk");

    listview_restore_top_index(app->dash_stats_table, stats_top);
    SendMessageA(app->dash_stats_table, WM_SETREDRAW, TRUE, 0);
    if (page_selected)
        InvalidateRect(app->dash_stats_table, NULL, FALSE);

    /* ── Dashboard Charts (chart_set_data skips redraw if series unchanged) ── */

    /* Pareto by category */
    AggregateRow *cat_rows = NULL;
    int cat_count = db_aggregate_defects(app->db, "category", NULL, NULL, NULL, NULL, NULL, &cat_rows);
    if (cat_count > 0) {
        const char *labels[MAX_CHART_ITEMS];
        double values[MAX_CHART_ITEMS];
        int n = cat_count < MAX_CHART_ITEMS ? cat_count : MAX_CHART_ITEMS;
        for (int i = 0; i < n; i++) {
            labels[i] = cat_rows[i].label;
            values[i] = (double)cat_rows[i].count;
        }
        {
            char title[128];
            snprintf(title, sizeof(title), "Defects by Category (Pareto)");
            chart_note_trunc(title, (int)sizeof(title), n, cat_count, 0);
            chart_set_title(app->dash_chart_pareto, title);
        }
        chart_set_data(app->dash_chart_pareto, CHART_PARETO, labels, values, n);
    } else {
        chart_set_data(app->dash_chart_pareto, CHART_PARETO, NULL, NULL, 0);
        chart_set_title(app->dash_chart_pareto, "Category — no data yet");
    }
    if (cat_rows) free(cat_rows);

    /* Pie by severity */
    AggregateRow *sev_rows = NULL;
    int sev_count = db_aggregate_defects(app->db, "severity", NULL, NULL, NULL, NULL, NULL, &sev_rows);
    if (sev_count > 0) {
        const char *labels[MAX_CHART_ITEMS];
        double values[MAX_CHART_ITEMS];
        int n = sev_count < MAX_CHART_ITEMS ? sev_count : MAX_CHART_ITEMS;
        for (int i = 0; i < n; i++) {
            labels[i] = sev_rows[i].label;
            values[i] = (double)sev_rows[i].count;
        }
        {
            char title[128];
            snprintf(title, sizeof(title), "Defects by Severity");
            chart_note_trunc(title, (int)sizeof(title), n, sev_count, 0);
            chart_set_title(app->dash_chart_sev_pie, title);
        }
        chart_set_data(app->dash_chart_sev_pie, CHART_PIE, labels, values, n);
    } else {
        chart_set_data(app->dash_chart_sev_pie, CHART_PIE, NULL, NULL, 0);
        chart_set_title(app->dash_chart_sev_pie, "Severity — no data yet");
    }
    if (sev_rows) free(sev_rows);

    /* Pie by status */
    AggregateRow *stat_rows = NULL;
    int stat_count = db_aggregate_defects(app->db, "status", NULL, NULL, NULL, NULL, NULL, &stat_rows);
    if (stat_count > 0) {
        const char *labels[MAX_CHART_ITEMS];
        double values[MAX_CHART_ITEMS];
        int n = stat_count < MAX_CHART_ITEMS ? stat_count : MAX_CHART_ITEMS;
        for (int i = 0; i < n; i++) {
            labels[i] = stat_rows[i].label;
            values[i] = (double)stat_rows[i].count;
        }
        {
            char title[128];
            snprintf(title, sizeof(title), "Defects by Status");
            chart_note_trunc(title, (int)sizeof(title), n, stat_count, 0);
            chart_set_title(app->dash_chart_stat_pie, title);
        }
        chart_set_data(app->dash_chart_stat_pie, CHART_PIE, labels, values, n);
    } else {
        chart_set_data(app->dash_chart_stat_pie, CHART_PIE, NULL, NULL, 0);
        chart_set_title(app->dash_chart_stat_pie, "Status — no data yet");
    }
    if (stat_rows) free(stat_rows);

    /* Line over time (monthly) */
    TimeSeriesRow *ts_rows = NULL;
    int ts_count = db_aggregate_defects_by_time(app->db, "monthly", NULL, NULL, NULL, NULL, NULL,
                                                NULL, NULL, false, &ts_rows);
    if (ts_count > 0) {
        const char *labels[MAX_CHART_ITEMS];
        double values[MAX_CHART_ITEMS];
        int n = ts_count < MAX_CHART_ITEMS ? ts_count : MAX_CHART_ITEMS;
        int start = (ts_count > n) ? ts_count - n : 0;
        for (int i = 0; i < n; i++) {
            labels[i] = ts_rows[start + i].period;
            values[i] = (double)ts_rows[start + i].count;
        }
        {
            char title[128];
            snprintf(title, sizeof(title), "Defects Over Time");
            chart_note_trunc(title, (int)sizeof(title), n, ts_count, 1);
            chart_set_title(app->dash_chart_timeline, title);
        }
        chart_set_data(app->dash_chart_timeline, CHART_LINE, labels, values, n);
    } else {
        chart_set_data(app->dash_chart_timeline, CHART_LINE, NULL, NULL, 0);
        chart_set_title(app->dash_chart_timeline, "Timeline — no data yet");
    }
    if (ts_rows) free(ts_rows);

    if (page_selected) {
        SendMessageA(page, WM_SETREDRAW, TRUE, 0);
        /* Invalidate children without erasing the whole page (avoids jump/flash). */
        RedrawWindow(page, NULL, NULL,
                     RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW | RDW_NOERASE);
    }

    get_current_time_hmss(app->last_data_refresh, sizeof(app->last_data_refresh));
    gui_update_statusbar(app);
}

void fn_show_extended_dashboard(AppState *app)
{
    DashboardMetrics m;
    HWND dlg, charts[4];
    HFONT font;
    char values[8][64];
    int i;
    int dw, dh;
    MSG msg;
    if (!app) return;

    memset(&m, 0, sizeof(m));
    db_get_dashboard_metrics(app->db, &m);
    snprintf(values[0], 64, "Total: %d", m.total_count);
    snprintf(values[1], 64, "Open: %d", m.open_count);
    snprintf(values[2], 64, "Critical: %d", m.critical_count);
    snprintf(values[3], 64, "Rate: %.1f%%", m.resolution_rate);
    snprintf(values[4], 64, "Test Failures: %d", m.test_failures);
    snprintf(values[5], 64, "Rework: %d", m.rework_count);
    snprintf(values[6], 64, "Mfg Defects: %d", m.manufacturing_defects);
    snprintf(values[7], 64, "Label Defects: %d", m.label_defects);

    dw = dpi_scale(1100);
    dh = dpi_scale(760);
    dlg = CreateWindowExA(WS_EX_DLGMODALFRAME,
        MODAL_POPUP_CLASS, "Extended Dashboard",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MAXIMIZEBOX | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, dw, dh,
        app->hwnd_main, NULL, app->hInstance, NULL);
    if (!dlg) {
        show_error(app->hwnd_main, "Failed to open the extended dashboard.");
        return;
    }

    font = CreateFontA(dpi_scale(15), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        ANSI_CHARSET, 0, 0, CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    if (font) SetPropA(dlg, "SWQ_EXT_FONT", font);
    for (i = 0; i < 8; i++) {
        HWND lbl = CreateWindowExA(0, "STATIC", values[i],
            WS_CHILD | WS_VISIBLE | SS_LEFT,
            0, 0, 10, 10, dlg, (HMENU)(intptr_t)(5010 + i), NULL, NULL);
        if (font) SendMessageA(lbl, WM_SETFONT, (WPARAM)font, TRUE);
    }

    for (i = 0; i < 4; i++)
        charts[i] = chart_create(dlg, 0, 0, 10, 10, 5001 + i);
    CreateWindowExA(0, "BUTTON", "Close",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        0, 0, 10, 10, dlg, (HMENU)(intptr_t)IDCANCEL, NULL, NULL);

    {
        AggregateRow *rows = NULL;
        int cnt = db_aggregate_defects(app->db, "product", NULL, NULL, NULL, NULL, NULL, &rows);
        const char *title = "Share of Defects by Product (%)";
        chart_set_title(charts[0], title);
        if (cnt > 0) {
            const char *lbls[MAX_CHART_ITEMS];
            double vals[MAX_CHART_ITEMS];
            int n = cnt < MAX_CHART_ITEMS ? cnt : MAX_CHART_ITEMS;
            for (i = 0; i < n; i++) {
                lbls[i] = rows[i].label;
                vals[i] = m.total_count > 0
                    ? (double)rows[i].count / (double)m.total_count * 100.0 : 0;
            }
            chart_set_data(charts[0], CHART_BAR, lbls, vals, n);
        }
        if (rows) free(rows);
    }
    {
        AggregateRow *rows = NULL;
        int cnt = db_aggregate_defects(app->db, "stage", NULL, NULL, NULL, NULL, NULL, &rows);
        int n = cnt < 5 ? cnt : 5;
        chart_set_title(charts[1], n > 0
            ? "Stages Where Defects Were Found (top 5)"
            : "Stages Where Defects Were Found");
        if (n > 0) {
            const char *lbls[8];
            double vals[8];
            for (i = 0; i < n; i++) {
                lbls[i] = rows[i].label;
                vals[i] = (double)rows[i].count;
            }
            chart_set_data(charts[1], CHART_BAR, lbls, vals, n);
        }
        if (rows) free(rows);
    }
    {
        AggregateRow *rows = NULL;
        int cnt = db_aggregate_defects(app->db, "category", NULL, NULL, NULL, NULL, NULL, &rows);
        chart_set_title(charts[2], "Defect Breakdown by Category");
        if (cnt > 0) {
            const char *lbls[MAX_CHART_ITEMS];
            double vals[MAX_CHART_ITEMS];
            int n = cnt < MAX_CHART_ITEMS ? cnt : MAX_CHART_ITEMS;
            for (i = 0; i < n; i++) {
                lbls[i] = rows[i].label;
                vals[i] = (double)rows[i].count;
            }
            chart_set_data(charts[2], CHART_BAR, lbls, vals, n);
        }
        if (rows) free(rows);
    }
    {
        AggregateRow *rows = NULL;
        int cnt = db_aggregate_defects(app->db, "source", NULL, NULL, NULL, NULL, NULL, &rows);
        chart_set_title(charts[3], "Suspected Sources");
        if (cnt > 0) {
            const char *lbls[MAX_CHART_ITEMS];
            double vals[MAX_CHART_ITEMS];
            int n = cnt < MAX_CHART_ITEMS ? cnt : MAX_CHART_ITEMS;
            for (i = 0; i < n; i++) {
                lbls[i] = rows[i].label;
                vals[i] = (double)rows[i].count;
            }
            chart_set_data(charts[3], CHART_PIE, lbls, vals, n);
        }
        if (rows) free(rows);
    }

    EnableWindow(app->hwnd_main, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    if (font) {
        for (i = 0; i < 8; i++) {
            HWND lbl = GetDlgItem(dlg, 5010 + i);
            if (lbl) SendMessageA(lbl, WM_SETFONT, (WPARAM)font, TRUE);
        }
    }
    UpdateWindow(dlg);
    SetForegroundWindow(dlg);

    while (GetMessage(&msg, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;
        if (msg.message == WM_APP && LOWORD(msg.wParam) == IDCANCEL) {
            DestroyWindow(dlg);
            break;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            DestroyWindow(dlg);
            break;
        }
        if (msg.message == WM_CLOSE) {
            DestroyWindow(dlg);
            break;
        }
        TranslateMessage(&msg);
        DispatchMessage(&msg);
        if (!IsWindow(dlg)) break;
    }
    EnableWindow(app->hwnd_main, TRUE);
    SetForegroundWindow(app->hwnd_main);
}

void fn_export_dashboard(AppState *app)
{
    char *path = show_save_file_dialog(app->hwnd_main,
        "CSV Files\0*.csv\0All Files\0*.*\0", "Export Dashboard");
    if (!path) return;

    char filepath[MAX_PATH_LEN];
    char msg[MAX_PATH_LEN + 160];
    int csv_rc;
    int charts = 0;

    str_copy(filepath, path, MAX_PATH_LEN);
    ensure_extension(filepath, sizeof(filepath), ".csv");
    csv_rc = listview_write_csv(app->dash_stats_table, filepath);
    if (csv_rc <= 0) {
        show_error(app->hwnd_main, "Failed to create file.");
        return;
    }

    charts += export_chart_beside(filepath, app->dash_chart_pareto, "_pareto");
    charts += export_chart_beside(filepath, app->dash_chart_sev_pie, "_severity");
    charts += export_chart_beside(filepath, app->dash_chart_stat_pie, "_status");
    charts += export_chart_beside(filepath, app->dash_chart_timeline, "_timeline");
    snprintf(msg, sizeof(msg),
             "Saved the metrics and %d chart images beside it:\n%s", charts, filepath);
    show_info(app->hwnd_main, msg);
}

/* ──── Defect rate by production run ─────────────────────────────────────── */

void fn_show_defect_rate_by_run(AppState *app)
{
    RunRateRow *rows = NULL;
    int count = db_fetch_defect_rates_by_run(app->db, &rows);

    int dw = dpi_scale(980), dh = dpi_scale(680);
    HWND dlg = CreateWindowExA(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
        MODAL_POPUP_CLASS, "Defect Rate by Production Run",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MAXIMIZEBOX | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, dw, dh,
        app->hwnd_main, NULL, app->hInstance, NULL);
    if (!dlg) {
        if (rows) free(rows);
        show_error(app->hwnd_main, "Failed to open rate report.");
        return;
    }

    HWND lv = create_listview(dlg, 12, 12, 740, 280, 9001);
    listview_add_column(lv, 0, "Run", 100);
    listview_add_column(lv, 1, "Product", 140);
    listview_add_column(lv, 2, "Units", 70);
    listview_add_column(lv, 3, "Defects", 70);
    listview_add_column(lv, 4, "Per 1000", 80);
    listview_add_column(lv, 5, "Status", 80);
    listview_add_column(lv, 6, "Prod. Date", 120);

    if (count <= 0) {
        listview_set_empty_message(lv, "No production runs yet — add runs in Settings");
    } else {
        for (int i = 0; i < count; i++) {
            int r = listview_add_row(lv, i, rows[i].run_number);
            listview_set_item(lv, r, 1, rows[i].product_name);
            char buf[64];
            snprintf(buf, sizeof(buf), "%d", rows[i].units_produced);
            listview_set_item(lv, r, 2, buf);
            snprintf(buf, sizeof(buf), "%d", rows[i].defect_count);
            listview_set_item(lv, r, 3, buf);
            if (rows[i].units_produced > 0)
                snprintf(buf, sizeof(buf), "%.2f", rows[i].defects_per_1000);
            else
                str_copy(buf, "N/A", sizeof(buf));
            listview_set_item(lv, r, 4, buf);
            listview_set_item(lv, r, 5, rows[i].status);
            listview_set_item(lv, r, 6, rows[i].production_date);
        }
    }
    {
        HWND chart = chart_create(dlg, 12, 300, 740, 200, 9003);
        int n = 0;
        const char *lbls[MAX_CHART_ITEMS];
        double vals[MAX_CHART_ITEMS];
        char labels_buf[MAX_CHART_ITEMS][MAX_CHART_LABEL];
        for (int i = 0; i < count && n < MAX_CHART_ITEMS; i++) {
            if (rows[i].units_produced <= 0) continue;
            str_copy(labels_buf[n], rows[i].run_number, MAX_CHART_LABEL);
            lbls[n] = labels_buf[n];
            vals[n] = rows[i].defects_per_1000;
            n++;
        }
        chart_set_title(chart, n > 0 ? "Defects per 1000 units" : "Defects per 1000 units — no units yet");
        if (n > 0)
            chart_set_data(chart, CHART_BAR, lbls, vals, n);
    }
    if (rows) free(rows);

    CreateWindowExA(0, "STATIC",
        "Rate = defects logged on that run number / units produced x 1000. "
        "Runs with no units stay in the table as N/A and are left off the chart.",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(12), dpi_scale(510), dpi_scale(740), dpi_scale(36),
        dlg, (HMENU)(intptr_t)9004, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Export",
        WS_CHILD | WS_VISIBLE, dpi_scale(220), dpi_scale(420), dpi_scale(100), dpi_scale(28),
        dlg, (HMENU)(intptr_t)9002, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Close",
        WS_CHILD | WS_VISIBLE, dpi_scale(340), dpi_scale(420), dpi_scale(100), dpi_scale(28),
        dlg, (HMENU)(intptr_t)IDCANCEL, NULL, NULL);

    EnableWindow(app->hwnd_main, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    UpdateWindow(dlg);
    SetForegroundWindow(dlg);

    MSG m;
    while (GetMessage(&m, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;
        if (m.message == WM_APP && LOWORD(m.wParam) == 9002) {
            char *path = show_save_file_dialog(dlg,
                "CSV Files\0*.csv\0All Files\0*.*\0", "Export Rate by Run");
            if (path) {
                char filepath[MAX_PATH_LEN];
                char msg[MAX_PATH_LEN + 64];
                int csv_rc;
                str_copy(filepath, path, MAX_PATH_LEN);
                ensure_extension(filepath, sizeof(filepath), ".csv");
                csv_rc = listview_write_csv(lv, filepath);
                if (csv_rc == 1) {
                    snprintf(msg, sizeof(msg), "Rate table exported to:\n%s", filepath);
                    show_info(dlg, msg);
                } else {
                    show_error(dlg, "Failed to create file.");
                }
            }
            continue;
        }
        if (m.message == WM_APP && LOWORD(m.wParam) == IDCANCEL) {
            DestroyWindow(dlg);
            break;
        }
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) {
            DestroyWindow(dlg);
            break;
        }
        TranslateMessage(&m);
        DispatchMessage(&m);
        if (!IsWindow(dlg)) break;
    }
    EnableWindow(app->hwnd_main, TRUE);
    SetFocus(app->hwnd_main);

    db_add_audit(app->db, 0, 0, "RATE_BY_RUN", app->current_user, "Viewed defect rate by run");
}

/* ──── 30-day quality pack CSV ───────────────────────────────────────────── */

void fn_export_quality_pack(AppState *app)
{
    char *path = show_save_file_dialog(app->hwnd_main,
        "CSV Files\0*.csv\0All Files\0*.*\0", "Export 30-day Quality Pack");
    if (!path) return;

    char filepath[MAX_PATH_LEN];
    str_copy(filepath, path, MAX_PATH_LEN);
    ensure_extension(filepath, sizeof(filepath), ".csv");

    char date_from[32], date_to[64];
    get_date_days_ago(QUALITY_PACK_DAYS, date_from, sizeof(date_from));
    get_current_timestamp(date_to, sizeof(date_to));

    DefectList *list = db_fetch_defects(app->db, "All", "All", NULL, date_from, date_to, false, false);
    DashboardMetrics m;
    db_get_dashboard_metrics_ex(app->db, date_from, date_to, &m);

    FILE *f = fopen(filepath, "w");
    if (!f) {
        if (list) defect_list_free(list);
        show_error(app->hwnd_main, "Failed to create quality pack file.");
        return;
    }

    char now[64];
    get_current_timestamp(now, sizeof(now));
    fprintf(f, "# SWQ Quality Pack — last %d days\n", QUALITY_PACK_DAYS);
    fprintf(f, "# Exported: %s by %s\n", now, app->current_user);
    fprintf(f, "# From created_at >= %s\n", date_from);
    fprintf(f, "# Summary (same %d-day window): defects=%d open_work=%d critical=%d "
            "units_produced=%d fpy=%.1f dpmu=%.0f defects_per_1000=%.2f\n",
            QUALITY_PACK_DAYS,
            m.total_count, m.open_work_count, m.critical_count,
            m.total_units_produced, m.first_pass_yield, m.dpmo, m.defects_per_1000);
    if (m.top_component[0] && m.top_component_count > 0)
        fprintf(f, "# Top component: %s (%d)\n", m.top_component, m.top_component_count);
    else
        fprintf(f, "# Top component: none\n");
    fprintf(f, "#\n");
    fprintf(f,
        "id,product,stage_found,suspected_source,category,component,part_number,severity,"
        "serial,run,status,initials,created_at,last_updated,updated_by,comment\n");

    int n = list ? list->count : 0;
    for (int i = 0; i < n; i++) {
        DefectEntry *e = &list->entries[i];
        /* Escape quotes in text fields */
        char cmt[256];
        str_copy(cmt, e->comment_preview, sizeof(cmt));
        for (char *p = cmt; *p; p++) {
            if (*p == '"') *p = '\'';
            if (*p == '\r' || *p == '\n') *p = ' ';
        }
        fprintf(f,
            "%d,\"%s\",\"%s\",\"%s\",\"%s\",\"%s\",\"%s\",\"%s\",\"%s\",\"%s\","
            "\"%s\",\"%s\",\"%s\",\"%s\",\"%s\",\"%s\"\n",
            e->id, e->product_name, e->stage_found_name, e->suspected_source_name,
            e->category_name, e->component, e->part_number, e->severity, e->serial_number, e->run_number,
            e->status, e->initials, e->created_at, e->last_updated, e->updated_by, cmt);
    }
    fclose(f);
    if (list) defect_list_free(list);

    char details[MAX_DETAIL_LEN];
    snprintf(details, sizeof(details), "rows=%d from=%s", n, date_from);
    db_add_audit(app->db, 0, 0, "QUALITY_PACK", app->current_user, details);

    char msg[MAX_PATH_LEN + 128];
    snprintf(msg, sizeof(msg),
             "Quality pack exported (%d defect rows, last %d days):\n%s",
             n, QUALITY_PACK_DAYS, filepath);
    show_info(app->hwnd_main, msg);
}

void fn_undo(AppState *app)
{
    if (!app || s_undo_cur <= 0) {
        show_info(app ? app->hwnd_main : NULL, "Nothing to undo in this session.");
        return;
    }
    s_undo_cur--;
    UndoItem *it = &s_undo[s_undo_cur];
    if (it->kind == UNDO_EDIT) {
        db_update_defect(app->db, it->defect_id, &it->before);
        if (it->parts_valid)
            db_replace_defect_parts(app->db, it->defect_id, it->parts_before, it->parts_before_n);
        db_add_audit(app->db, it->defect_id, 0, "UNDO_EDIT", app->current_user, "Ctrl+Z");
    } else if (it->kind == UNDO_STATUS) {
        db_update_defect_status_ex(app->db, it->defect_id, it->status_before, app->current_user,
            status_is_closed(it->status_before) ? it->closed_before : NULL);
        db_add_audit(app->db, it->defect_id, 0, "UNDO_STATUS", app->current_user, it->status_before);
    }
    fn_refresh_manage_table(app);
    fn_update_analysis(app);
    fn_update_dashboard(app);
}

void fn_redo(AppState *app)
{
    if (!app || s_undo_cur >= s_undo_len) {
        show_info(app ? app->hwnd_main : NULL, "Nothing to redo.");
        return;
    }
    UndoItem *it = &s_undo[s_undo_cur];
    if (it->kind == UNDO_EDIT) {
        db_update_defect(app->db, it->defect_id, &it->after);
        if (it->parts_valid)
            db_replace_defect_parts(app->db, it->defect_id, it->parts_after, it->parts_after_n);
        db_add_audit(app->db, it->defect_id, 0, "REDO_EDIT", app->current_user, "Ctrl+Y");
    } else if (it->kind == UNDO_STATUS) {
        db_update_defect_status_ex(app->db, it->defect_id, it->status_after, app->current_user,
            status_is_closed(it->status_after) ? it->closed_after : NULL);
        db_add_audit(app->db, it->defect_id, 0, "REDO_STATUS", app->current_user, it->status_after);
    }
    s_undo_cur++;
    fn_refresh_manage_table(app);
    fn_update_analysis(app);
    fn_update_dashboard(app);
}

bool fn_email_compose(HWND parent, const char *subject, const char *body, const char *attachment)
{
    typedef struct {
        unsigned long ulReserved;
        unsigned long flFlags;
        unsigned long nPosition;
        char *lpszPathName;
        char *lpszFileName;
        void *lpFileType;
    } MapiFileDescA;
    typedef struct {
        unsigned long ulReserved;
        char *lpszSubject;
        char *lpszNoteText;
        char *lpszMessageType;
        char *lpszDateReceived;
        char *lpszConversationID;
        unsigned long flFlags;
        void *lpOriginator;
        unsigned long nRecipCount;
        void *lpRecips;
        unsigned long nFileCount;
        MapiFileDescA *lpFiles;
    } MapiMessageA;
    typedef unsigned long (WINAPI *MapiSendMailA_fn)(void *, unsigned long,
        MapiMessageA *, unsigned long, unsigned long);

    HMODULE lib = LoadLibraryA("mapi32.dll");
    if (lib) {
        MapiSendMailA_fn send = (MapiSendMailA_fn)(void *)GetProcAddress(lib, "MAPISendMail");
        if (send) {
            MapiFileDescA file;
            memset(&file, 0, sizeof(file));
            MapiMessageA msg;
            memset(&msg, 0, sizeof(msg));
            msg.lpszSubject = (char *)(subject ? subject : "");
            msg.lpszNoteText = (char *)(body ? body : "");
            if (attachment && attachment[0] && file_exists(attachment)) {
                file.nPosition = (unsigned long)-1;
                file.lpszPathName = (char *)attachment;
                msg.nFileCount = 1;
                msg.lpFiles = &file;
            }
            unsigned long rc = send(NULL, (unsigned long)(ULONG_PTR)parent, &msg,
                                    0x00000008 | 0x00000001, 0);
            FreeLibrary(lib);
            if (rc == 0 || rc == 1)
                return true;
        } else {
            FreeLibrary(lib);
        }
    }

    char url[1024];
    snprintf(url, sizeof(url), "mailto:?subject=%s", subject ? subject : "SWQ defect");
    HINSTANCE se = ShellExecuteA(parent, "open", url, NULL, NULL, SW_SHOWNORMAL);
    if ((INT_PTR)se <= 32) {
        show_error(parent, "Could not open an email draft. Install Outlook or a mail app.");
        return false;
    }
    if (body && body[0])
        show_info(parent, "Mail draft opened. Paste details from the defect view if the body is empty.");
    return true;
}

void fn_email_defect(AppState *app)
{
    int sel = listview_get_selected(app->mng_table);
    if (sel < 0) {
        show_error(app->hwnd_main, "Select a defect first.");
        return;
    }
    char id_str[16];
    listview_get_item_text(app->mng_table, sel, 0, id_str, sizeof(id_str));
    int defect_id = atoi(id_str);
    DefectEntry *e = db_get_defect(app->db, defect_id);
    if (!e) {
        show_error(app->hwnd_main, "Could not load that defect.");
        return;
    }
    char subj[160];
    snprintf(subj, sizeof(subj), "SWQ defect #%d %s %s", e->id, e->product_name, e->serial_number);
    char body[2048];
    snprintf(body, sizeof(body),
             "Defect #%d\r\nProduct: %s\r\nStage found: %s\r\nSource: %s\r\n"
             "Category: %s\r\nSeverity: %s\r\nSerial: %s\r\nRun: %s\r\n"
             "Status: %s\r\nLogged by: %s at %s\r\n",
             e->id, e->product_name, e->stage_found_name, e->suspected_source_name,
             e->category_name, e->severity, e->serial_number, e->run_number,
             e->status, e->initials, e->created_at);
    free(e);
    fn_email_compose(app->hwnd_main, subj, body, NULL);
}

void fn_edit_capa(AppState *app)
{
    if (!role_at_least(app->user_role, "Technician")) {
        show_error(app->hwnd_main, "Technician or higher is required for 8D / CAPA.");
        return;
    }
    int sel = listview_get_selected(app->mng_table);
    if (sel < 0) {
        show_error(app->hwnd_main, "Select a defect first.");
        return;
    }
    char id_str[16];
    listview_get_item_text(app->mng_table, sel, 0, id_str, sizeof(id_str));
    int defect_id = atoi(id_str);
    if (defect_id <= 0) return;

    CapaRecord rec;
    memset(&rec, 0, sizeof(rec));
    rec.defect_id = defect_id;
    str_copy(rec.status, "Open", sizeof(rec.status));
    str_copy(rec.owner, app->current_user, sizeof(rec.owner));
    CapaRecord *list = NULL;
    int n = db_fetch_capa_for_defect(app->db, defect_id, &list);
    if (n > 0 && list)
        rec = list[0];
    if (list) free(list);

    int dw = dpi_scale(780), dh = dpi_scale(620);
    HWND dlg = CreateWindowExA(WS_EX_DLGMODALFRAME, MODAL_POPUP_CLASS, "8D / CAPA",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, dw, dh,
        app->hwnd_main, NULL, app->hInstance, NULL);
    if (!dlg) {
        show_error(app->hwnd_main, "Failed to open 8D dialog.");
        return;
    }
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    MoveWindow(dlg, (sw - dw) / 2, (sh - dh) / 2, dw, dh, TRUE);

    int y = dpi_scale(8);
    char hdr[128];
    snprintf(hdr, sizeof(hdr), "Defect #%d", defect_id);
    CreateWindowExA(0, "STATIC", hdr, WS_CHILD | WS_VISIBLE,
        dpi_scale(10), y, dpi_scale(200), dpi_scale(18), dlg, NULL, NULL, NULL);
    y += dpi_scale(22);
    CreateWindowExA(0, "STATIC", "D1 Team:", WS_CHILD | WS_VISIBLE,
        dpi_scale(10), y, dpi_scale(70), dpi_scale(18), dlg, NULL, NULL, NULL);
    HWND e_d1 = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", rec.d1_team,
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        dpi_scale(80), y, dpi_scale(250), dpi_scale(22), dlg, NULL, NULL, NULL);
    CreateWindowExA(0, "STATIC", "Status:", WS_CHILD | WS_VISIBLE,
        dpi_scale(350), y, dpi_scale(50), dpi_scale(18), dlg, NULL, NULL, NULL);
    HWND e_st = CreateWindowExA(0, "COMBOBOX", NULL,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        dpi_scale(400), y, dpi_scale(120), dpi_scale(200), dlg, NULL, NULL, NULL);
    SendMessageA(e_st, CB_ADDSTRING, 0, (LPARAM)"Open");
    SendMessageA(e_st, CB_ADDSTRING, 0, (LPARAM)"Closed");
    combo_set_text(e_st, rec.status[0] ? rec.status : "Open");
    y += dpi_scale(28);

    const char *labs[] = {
        "D2 Problem:", "D3 Containment:", "D4 Root cause:", "D5 Corrective:",
        "D6 Implement:", "D7 Prevent:", "D8 Congratulate:"
    };
    char *texts[] = {
        rec.d2_problem, rec.d3_containment, rec.d4_root_cause, rec.d5_corrective,
        rec.d6_implement, rec.d7_prevent, rec.d8_congratulate
    };
    HWND edits[7];
    int eh = dpi_scale(52);
    for (int i = 0; i < 7; i++) {
        CreateWindowExA(0, "STATIC", labs[i], WS_CHILD | WS_VISIBLE,
            dpi_scale(10), y, dpi_scale(120), dpi_scale(16), dlg, NULL, NULL, NULL);
        y += dpi_scale(16);
        edits[i] = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", texts[i],
            WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | ES_WANTRETURN,
            dpi_scale(10), y, dpi_scale(740), eh, dlg, NULL, NULL, NULL);
        SendMessageA(edits[i], EM_SETLIMITTEXT, MAX_CAPA_LEN - 1, 0);
        y += eh + dpi_scale(4);
    }

    CreateWindowExA(0, "BUTTON", "Save",
        WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
        dpi_scale(500), y, dpi_scale(90), dpi_scale(28), dlg, (HMENU)(intptr_t)IDOK, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Close",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(600), y, dpi_scale(90), dpi_scale(28), dlg, (HMENU)(intptr_t)IDCANCEL, NULL, NULL);

    BOOL main_was_enabled = IsWindowEnabled(app->hwnd_main);
    EnableWindow(app->hwnd_main, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    SetForegroundWindow(dlg);

    bool saved = false;
    MSG m;
    while (GetMessage(&m, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;
        if (m.message == WM_APP) {
            if (LOWORD(m.wParam) == IDOK) { saved = true; break; }
            if (LOWORD(m.wParam) == IDCANCEL) break;
        }
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) break;
        if (!IsDialogMessageA(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }

    if (saved) {
        GetWindowTextA(e_d1, rec.d1_team, sizeof(rec.d1_team));
        combo_get_text(e_st, rec.status, sizeof(rec.status));
        GetWindowTextA(edits[0], rec.d2_problem, sizeof(rec.d2_problem));
        GetWindowTextA(edits[1], rec.d3_containment, sizeof(rec.d3_containment));
        GetWindowTextA(edits[2], rec.d4_root_cause, sizeof(rec.d4_root_cause));
        GetWindowTextA(edits[3], rec.d5_corrective, sizeof(rec.d5_corrective));
        GetWindowTextA(edits[4], rec.d6_implement, sizeof(rec.d6_implement));
        GetWindowTextA(edits[5], rec.d7_prevent, sizeof(rec.d7_prevent));
        GetWindowTextA(edits[6], rec.d8_congratulate, sizeof(rec.d8_congratulate));
        str_copy(rec.owner, app->current_user, sizeof(rec.owner));
        rec.defect_id = defect_id;
        bool ok;
        int old_id = rec.id;
        if (old_id > 0)
            ok = db_update_capa(app->db, &rec);
        else
            ok = db_insert_capa(app->db, &rec) > 0;
        if (ok) {
            db_add_audit(app->db, defect_id, 0, old_id > 0 ? "CAPA_UPDATE" : "CAPA_CREATE",
                         app->current_user, rec.status);
            show_info(app->hwnd_main, "8D / CAPA saved.");
        } else {
            show_error(app->hwnd_main, "Failed to save 8D / CAPA.");
        }
    }

    if (IsWindow(dlg)) DestroyWindow(dlg);
    EnableWindow(app->hwnd_main, main_was_enabled);
    if (main_was_enabled)
        SetForegroundWindow(app->hwnd_main);
}

/* ──── Repeat serials ─────────────────────────────────────────────────────── */

void fn_show_repeat_serials(AppState *app)
{
    RepeatSerialRow *rows = NULL;
    int count = db_fetch_repeat_serials(app->db, &rows);

    int dw = dpi_scale(760), dh = dpi_scale(460);
    HWND dlg = CreateWindowExA(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
        MODAL_POPUP_CLASS, "Repeat Serials",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, dw, dh,
        app->hwnd_main, NULL, app->hInstance, NULL);
    if (!dlg) {
        if (rows) free(rows);
        show_error(app->hwnd_main, "Failed to open the repeat-serial report.");
        return;
    }
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    MoveWindow(dlg, (sw - dw) / 2, (sh - dh) / 2, dw, dh, TRUE);

    CreateWindowExA(0, "STATIC",
        "Open duplicates, and the same category on a serial within 30 days.",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(10), dpi_scale(8), dpi_scale(720), dpi_scale(18), dlg, NULL, NULL, NULL);

    HWND lv = create_listview(dlg, 10, 32, 730, 340, 3401);
    listview_add_column(lv, 0, "Kind", 130);
    listview_add_column(lv, 1, "Serial", 140);
    listview_add_column(lv, 2, "Category", 140);
    listview_add_column(lv, 3, "Count", 60);
    listview_add_column(lv, 4, "First", 130);
    listview_add_column(lv, 5, "Last", 130);
    if (count <= 0) {
        listview_set_empty_message(lv, "No repeat serials — nothing open twice, no category came back within 30 days");
    } else {
        for (int i = 0; i < count; i++) {
            int r = listview_add_row(lv, i, rows[i].kind);
            listview_set_item(lv, r, 1, rows[i].serial_number);
            listview_set_item(lv, r, 2, rows[i].category);
            char cnt[16];
            snprintf(cnt, sizeof(cnt), "%d", rows[i].count);
            listview_set_item(lv, r, 3, cnt);
            listview_set_item(lv, r, 4, rows[i].first_at);
            listview_set_item(lv, r, 5, rows[i].last_at);
        }
    }
    if (rows) free(rows);

    CreateWindowExA(0, "BUTTON", "Show in Manage",
        WS_CHILD | WS_VISIBLE,
        dpi_scale(10), dpi_scale(384), dpi_scale(130), dpi_scale(28),
        dlg, (HMENU)(intptr_t)IDOK, NULL, NULL);
    CreateWindowExA(0, "BUTTON", "Close",
        WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
        dpi_scale(150), dpi_scale(384), dpi_scale(80), dpi_scale(28),
        dlg, (HMENU)(intptr_t)IDCANCEL, NULL, NULL);

    EnableWindow(app->hwnd_main, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    UpdateWindow(dlg);
    SetForegroundWindow(dlg);

    bool show_manage = false;
    MSG msg;
    while (GetMessage(&msg, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;
        if (msg.message == WM_APP) {
            if (LOWORD(msg.wParam) == IDOK) {
                int sel = listview_get_selected(lv);
                if (sel < 0) {
                    show_info(dlg, "Select a row first.");
                } else {
                    char serial[MAX_SERIAL_LEN];
                    listview_get_item_text(lv, sel, 1, serial, sizeof(serial));
                    SetWindowTextA(app->mng_serial_search, serial);
                    show_manage = true;
                    break;
                }
            }
            if (LOWORD(msg.wParam) == IDCANCEL) break;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) break;
        if (!IsDialogMessageA(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }

    if (show_manage)
        fn_refresh_manage_table(app);

    if (IsWindow(dlg)) DestroyWindow(dlg);
    EnableWindow(app->hwnd_main, TRUE);
    SetForegroundWindow(app->hwnd_main);
}

/* ──── Change history ─────────────────────────────────────────────────────── */

static void history_append(HWND edit, const char *text)
{
    if (!edit || !text) return;
    int len = GetWindowTextLengthA(edit);
    SendMessageA(edit, EM_SETSEL, (WPARAM)len, (LPARAM)len);
    SendMessageA(edit, EM_REPLACESEL, FALSE, (LPARAM)text);
}

void fn_show_change_history(AppState *app)
{
    int dw = dpi_scale(640), dh = dpi_scale(520);
    HWND dlg = CreateWindowExA(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
        MODAL_POPUP_CLASS, "Change History",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, dw, dh,
        app->hwnd_main, NULL, app->hInstance, NULL);
    if (!dlg) return;

    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    MoveWindow(dlg, (sw - dw) / 2, (sh - dh) / 2, dw, dh, TRUE);

    HWND edit = create_multiline_edit(dlg, 10, 10, 610, 430, 3501, true);
    history_append(edit,
        "SWQ Rework/Defect Log — change history\r\n"
        "Versions before 2.4.0 were not all stored in the program.\r\n"
        "The notes below are the ones recorded in the project history.\r\n\r\n"
        "v2.10.0\r\n"
        "  One defect can list up to 8 component and part-number pairs.\r\n"
        "  The first pair stays in the Component and Part Number columns\r\n"
        "  and in CSV indexes 10 and 11. Older files still import.\r\n"
        "  Extra parts show on View, in search, and on the component\r\n"
        "  and part-number charts. Each replaced part is counted.\r\n"
        "  A Quality line chart follows the Data Field. Run is a field.\r\n"
        "  Rate by Run shows defects per 1000 and fits the monitor.\r\n"
        "  Extended Dashboard titles match the numbers and follow DPI.\r\n"
        "  Light, Dark, and High Contrast theme the window. Placeholders stay visible.\r\n\r\n"
        "v2.9.0\r\n"
        "  Edit and Log take a catalog part number beside the component\r\n"
        "  designator (R101, U12). The first spelling is kept. Blank is allowed.\r\n"
        "  Comments are the failure story, up to 4096 characters.\r\n"
        "  Manage, Analyze, search, Quality Report, and CSV include the part number.\r\n"
        "  Older CSV files still import. Date stays index 9. Component stays index 10.\r\n\r\n"
        "v2.8.0\r\n"
        "  Analyze, Dashboard, and Quality scroll when the window is short.\r\n"
        "  Help text stays below Change History. KPI cards stay on one row.\r\n"
        "  The Database tab buttons stay inside a narrow window.\r\n"
        "  Charts follow Light and Dark. Column headers show the sort arrow.\r\n"
        "  Undo and Redo refresh Analyze and Dashboard as well as Manage.\r\n"
        "  Quality category filters include names typed under Other.\r\n"
        "  Weekly charts use the Monday that starts that shop week.\r\n"
        "  Percentage columns sort as numbers. Quality rebuilds when a\r\n"
        "  filter or the chart type changes. Clear still leaves it empty.\r\n"
        "  Log Defect reports a stage, source, or category that is no\r\n"
        "  longer in the catalog instead of saving a blank.\r\n"
        "  Analyze charts components beside products. Dashboard shows\r\n"
        "  Top component, MTTR, and FPY under the cards.\r\n"
        "  Manage can switch between the short floor column set and all columns.\r\n\r\n"
        "v2.7.0\r\n"
        "  Product Other still offers Other for stage and suspected source,\r\n"
        "  and Submit asks for those names when the box is blank.\r\n"
        "  Edit uses the same Other boxes for product, stage, source,\r\n"
        "  and category. A bad save leaves the dialog open.\r\n"
        "  One component per defect. The first spelling is kept.\r\n"
        "  Manage, Analyze, search, the dashboard, Quality Report, and\r\n"
        "  CSV import and export include it. Older CSV files still import.\r\n"
        "  The Log tab scrolls, and dialogs fit the monitor you are on\r\n"
        "  when the DPI or display scale would otherwise clip them.\r\n"
        "  Filter rows shrink so the right-hand buttons stay on screen.\r\n"
        "  Manage Export, Analyze Export CSV, Dashboard Export, Quality\r\n"
        "  Export, and Rate by Run save the table. Chart images are saved\r\n"
        "  beside the Analyze, Dashboard, and Quality files.\r\n"
        "  A Quality line chart counts defects. Data Field is for bar,\r\n"
        "  pie, and Pareto. The 80/20 box controls the dashed line.\r\n"
        "  Logged custom product names show in the product filters.\r\n\r\n"
        "v2.6.0 — 2026-09-21\r\n"
        "  Edit can correct the Created date. Last Updated stays the\r\n"
        "  time of the edit, and the change is written to the audit log.\r\n"
        "  Analyze and Quality Report: Last 7, 30, 90 days and This month.\r\n"
        "  Picking a date by hand sets the range back to Custom.\r\n"
        "  Manage shows Days Open. Open rows count from Created.\r\n"
        "  Resolved and Scrapped freeze at the close date.\r\n"
        "  Seven days and thirty days are highlighted while still open.\r\n"
        "  Repeats lists serials with more than one open defect, and\r\n"
        "  serials whose same category comes back within 30 days.\r\n"
        "  Bulk CSV import asks when some rows are already in the log\r\n"
        "  (same serial, Created day, and comment) and skips those rows.\r\n"
        "  Bulk status update requires a reason and saves it as a comment.\r\n"
        "  Log Defect requires a serial unless No serial is checked.\r\n"
        "  Quality Report labels the product filter as Product.\r\n"
        "  This Change History window.\r\n\r\n");
    history_append(edit,
        "v2.5.0 — 2026-09-21\r\n"
        "  Analyze and Quality Report dates start blank, so history is\r\n"
        "  not hidden as today-only.\r\n"
        "  Quality line charts honor Severity and Category.\r\n"
        "  Logging a serial that already has an open defect asks first.\r\n"
        "  Search treats % and _ as letters, not wildcards.\r\n"
        "  Undo of a reopen keeps the original close time for MTTR.\r\n"
        "  Suspected-source charts count real unassigned defects.\r\n"
        "  A failed database upgrade stops instead of skipping ahead.\r\n"
        "  The 30-day quality pack ends at the export time.\r\n"
        "  Help matches the 30-second refresh timer.\r\n\r\n"
        "v2.4.0\r\n"
        "  8D / CAPA log linked to a defect.\r\n"
        "  Undo and redo for edits and status changes in this login.\r\n"
        "  Email a defect summary (Outlook, or a mail draft).\r\n"
        "  Quality Report print and on-screen preview.\r\n"
        "  Display scale and light/dark theme.\r\n"
        "  Closed-run filter on Quality Report.\r\n"
        "  Defect rate by run and a 30-day quality pack.\r\n\r\n");
    history_append(edit,
        "Earlier — recorded in the project notes, not as app versions\r\n"
        "  2026-08-14  Board QR codes as aliases for a plant serial.\r\n"
        "              One code belongs to one serial. Manage Search\r\n"
        "              resolves a scanned code to that unit.\r\n"
        "  2026-05-27  Run replaced Batch on screen. The database column\r\n"
        "              stayed batch_number. Bulk-import template download.\r\n"
        "              Comment search with dates and Top Words.\r\n"
        "              Manage search across serial, run, product, status,\r\n"
        "              category, and comments. Right-click menu on Manage.\r\n"
        "              Performance indexes for status, severity, and comments.\r\n");

    CreateWindowExA(0, "BUTTON", "Close",
        WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
        dpi_scale(270), dpi_scale(450), dpi_scale(90), dpi_scale(28),
        dlg, (HMENU)(intptr_t)IDCANCEL, NULL, NULL);

    EnableWindow(app->hwnd_main, FALSE);
    ShowWindow(dlg, SW_SHOW);
    gui_apply_font_to_window(dlg);
    UpdateWindow(dlg);
    SetForegroundWindow(dlg);

    MSG msg;
    while (GetMessage(&msg, NULL, 0, 0) > 0) {
        if (!IsWindow(dlg)) break;
        if (msg.message == WM_APP && LOWORD(msg.wParam) == IDCANCEL) break;
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) break;
        if (!IsDialogMessageA(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    if (IsWindow(dlg)) DestroyWindow(dlg);
    EnableWindow(app->hwnd_main, TRUE);
    SetForegroundWindow(app->hwnd_main);
}
