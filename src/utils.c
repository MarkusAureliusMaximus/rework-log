/*
 * utils.c - Utility functions for SWQ Rework/Defect Log
 */

#include "../include/utils.h"
#include "../include/constants.h"
#include "../include/database.h"
#include "../lib/cJSON.h"

#include <windows.h>
#include <wincrypt.h>
#include <commdlg.h>
#include <commctrl.h>
#include <shlwapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
#include <time.h>

/* ──── Input Sanitization & Validation ────────────────────────────────────────
   Buffers are UTF-8 throughout (process ACP forced to UTF-8 by app.manifest
   on Windows 10 1903+). Any byte >= 0x80 is part of a UTF-8 multi-byte
   sequence representing a non-ASCII character; we accept those bytes
   wholesale so users can type accented characters, smart quotes,
   em-dashes, etc. in free-text fields like comments, custom product names,
   and category names.
   ASCII control bytes (< 0x20 and 0x7F) are still rejected — they're never
   valid in any field. */

/* True if c is a byte safely usable in a free-text "name" field:
   - printable ASCII letter/digit, or
   - one of the explicit ASCII punctuators each caller allows, or
   - any byte with the high bit set (UTF-8 continuation/leading byte).
   The caller passes the list of acceptable ASCII punctuators. */
static bool is_name_byte(unsigned char c, const char *extra_ascii)
{
    if (c >= 0x80) return true;                  /* UTF-8 multi-byte */
    if (c < 0x20 || c == 0x7F) return false;     /* ASCII control */
    if (isalnum(c)) return true;
    if (extra_ascii) {
        for (const char *p = extra_ascii; *p; p++) {
            if (c == (unsigned char)*p) return true;
        }
    }
    return false;
}

void sanitize_input(const char *input, char *output, int output_len)
{
    if (!input || !output || output_len <= 0) return;
    int j = 0;
    for (int i = 0; input[i] && j < output_len - 1; i++) {
        unsigned char c = (unsigned char)input[i];
        if (is_name_byte(c, " -_.,()/:#")) {
            output[j++] = (char)c;
        }
    }
    output[j] = '\0';
}

bool validate_initials(const char *initials)
{
    /* Initials remain strict ASCII — they're a login key, used as a FK,
       and the role table assumes case-folded matching. Allowing UTF-8
       here would let two visually identical logins collide. */
    if (!initials || *initials == '\0') return false;
    int len = (int)strlen(initials);
    if (len < 2 || len > MAX_INITIALS_LEN - 1) return false;
    for (int i = 0; i < len; i++) {
        if (!isalnum((unsigned char)initials[i])) return false;
    }
    return true;
}

bool validate_serial_number(const char *serial)
{
    /* Serial / run numbers are also a controlled identifier space; keep
       ASCII-only to prevent visually-similar duplicates. */
    if (!serial || *serial == '\0') return true; /* optional field */
    int len = (int)strlen(serial);
    if (len > MAX_SERIAL_LEN - 1) return false;
    for (int i = 0; i < len; i++) {
        char c = serial[i];
        if (!isalnum((unsigned char)c) && c != '-' && c != '_') return false;
    }
    return true;
}

bool validate_run_number(const char *run)
{
    if (!run || *run == '\0') return true; /* optional field */
    int len = (int)strlen(run);
    if (len > MAX_RUN_LEN - 1) return false;
    for (int i = 0; i < len; i++) {
        char c = run[i];
        if (!isalnum((unsigned char)c) && c != '-' && c != '_') return false;
    }
    return true;
}

bool validate_board_code(const char *code)
{
    if (!code || *code == '\0') return false;
    int len = (int)strlen(code);
    if (len > MAX_BOARD_CODE_LEN - 1) return false;
    for (int i = 0; i < len; i++) {
        unsigned char c = (unsigned char)code[i];
        if (c < 0x20 || c == 0x7F) return false;
    }
    return true;
}

bool validate_name(const char *name)
{
    /* Display names (products, categories, stages) are free-form and
       UTF-8-friendly. Length is measured in bytes — a 256-char limit at
       MAX_NAME_LEN bytes covers ~80 CJK chars or ~120 accented Latin
       chars, which is plenty for a product/category label. */
    if (!name || *name == '\0') return false;
    int len = (int)strlen(name);
    if (len > MAX_NAME_LEN - 1) return false;
    for (int i = 0; i < len; i++) {
        if (!is_name_byte((unsigned char)name[i], " -_")) return false;
    }
    return true;
}

bool component_canonicalize(const char *in, char *display, int display_len,
                            char *key, int key_len)
{
    if (display && display_len > 0) display[0] = '\0';
    if (key && key_len > 0) key[0] = '\0';
    if (!display || display_len <= 1 || !key || key_len <= 1) return false;
    if (!in) return true;

    char tmp[MAX_COMPONENT_LEN];
    int n = 0;
    const char *p = in;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    bool pending_space = false;
    for (; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            pending_space = true;
            continue;
        }
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                  c == '/' || c == '.';
        if (!ok) return false;
        if (pending_space && n > 0) {
            if (n + 1 >= MAX_COMPONENT_LEN) return false;
            tmp[n++] = ' ';
        }
        pending_space = false;
        if (n + 1 >= MAX_COMPONENT_LEN) return false;
        tmp[n++] = (char)c;
    }
    tmp[n] = '\0';
    if (n == 0) return true;
    if (n >= display_len || n >= key_len) return false;
    memcpy(display, tmp, (size_t)n + 1);
    for (int i = 0; i < n; i++) {
        char c = tmp[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        key[i] = c;
    }
    key[n] = '\0';
    return true;
}

/* ──── Severity Helpers ───────────────────────────────────────────────────── */

bool is_valid_severity(const char *severity)
{
    if (!severity) return false;
    for (int i = 1; i < SEVERITY_COUNT; i++) {
        if (_stricmp(severity, SEVERITY_NAMES[i]) == 0) return true;
    }
    return false;
}

int severity_index(const char *severity)
{
    if (!severity) return 0;
    for (int i = 0; i < SEVERITY_COUNT; i++) {
        if (_stricmp(severity, SEVERITY_NAMES[i]) == 0) return i;
    }
    return 0;
}

/* ──── Role Helpers ───────────────────────────────────────────────────────── */

int role_level(const char *role)
{
    if (!role) return 0;
    for (int i = 0; i < ROLE_COUNT; i++) {
        if (_stricmp(role, ROLE_NAMES[i]) == 0) return i;
    }
    return 0;
}

bool role_at_least(const char *role, const char *minimum)
{
    return role_level(role) >= role_level(minimum);
}

/* ──── String Helpers ─────────────────────────────────────────────────────── */

void str_upper(char *str)
{
    if (!str) return;
    for (int i = 0; str[i]; i++) {
        str[i] = (char)toupper((unsigned char)str[i]);
    }
}

void str_trim(char *str)
{
    if (!str || *str == '\0') return;
    /* Trim leading */
    char *start = str;
    while (isspace((unsigned char)*start)) start++;
    /* Trim trailing */
    char *end = str + strlen(str) - 1;
    while (end > start && isspace((unsigned char)*end)) end--;
    int len = (int)(end - start + 1);
    if (start != str) memmove(str, start, len);
    str[len] = '\0';
}

void str_copy(char *dest, const char *src, int max_len)
{
    if (!dest || max_len <= 0) return;
    if (!src) { dest[0] = '\0'; return; }
    strncpy(dest, src, max_len - 1);
    dest[max_len - 1] = '\0';
}

bool str_empty(const char *str)
{
    return (!str || *str == '\0');
}

bool sql_like_contains(const char *raw, char *out, int out_len)
{
    if (!out || out_len < 3) return false;
    if (!raw) raw = "";
    int n = 0;
    out[n++] = '%';
    for (const char *p = raw; *p; p++) {
        if (*p == '\\' || *p == '%' || *p == '_') {
            if (n >= out_len - 2) {
                out[0] = '\0';
                return false;
            }
            out[n++] = '\\';
        }
        if (n >= out_len - 2) {
            out[0] = '\0';
            return false;
        }
        out[n++] = *p;
    }
    out[n++] = '%';
    out[n] = '\0';
    return true;
}

/* ──── Path Helpers ───────────────────────────────────────────────────────── */

void get_exe_directory(char *dir, int dir_len)
{
    if (!dir || dir_len <= 0) return;
    char path[MAX_PATH];
    GetModuleFileNameA(NULL, path, MAX_PATH);
    /* Remove filename, keep directory */
    char *last_slash = strrchr(path, '\\');
    if (!last_slash) last_slash = strrchr(path, '/');
    if (last_slash) *last_slash = '\0';
    str_copy(dir, path, dir_len);
}

void build_path(char *out, int out_len, const char *dir, const char *filename)
{
    if (!out || out_len <= 0) return;
    int needed = snprintf(out, (size_t)out_len, "%s\\%s", dir ? dir : ".", filename ? filename : "");
    if (needed >= out_len) out[out_len - 1] = '\0'; /* truncated but safe */
    (void)needed;
}

void ensure_directory(const char *path)
{
    if (!path) return;
    CreateDirectoryA(path, NULL);
}

bool path_is_network(const char *path)
{
    if (!path || !*path) return false;

    /* UNC: \\server\share\... */
    if ((path[0] == '\\' && path[1] == '\\') ||
        (path[0] == '/' && path[1] == '/'))
        return true;

    /* Drive letter — treat remote / unknown mapped drives as network */
    if (((path[0] >= 'A' && path[0] <= 'Z') ||
         (path[0] >= 'a' && path[0] <= 'z')) && path[1] == ':') {
        char root[4] = { path[0], ':', '\\', '\0' };
        UINT dtype = GetDriveTypeA(root);
        return (dtype == DRIVE_REMOTE || dtype == DRIVE_UNKNOWN);
    }
    return false;
}

bool status_is_closed(const char *status)
{
    if (!status || !*status) return false;
    return (_stricmp(status, "Resolved") == 0 ||
            _stricmp(status, "Scrapped") == 0);
}

/* ──── Date/Time Helpers ──────────────────────────────────────────────────── */

void get_current_timestamp(char *buf, int buf_len)
{
    if (!buf || buf_len <= 0) return;
    time_t now = time(NULL);
    struct tm tm_storage;
    if (localtime_s(&tm_storage, &now) != 0) {
        str_copy(buf, "1970-01-01 00:00:00", buf_len);
        return;
    }
    strftime(buf, buf_len, "%Y-%m-%d %H:%M:%S", &tm_storage);
}

void get_current_date(char *buf, int buf_len)
{
    if (!buf || buf_len <= 0) return;
    time_t now = time(NULL);
    struct tm tm_storage;
    if (localtime_s(&tm_storage, &now) != 0) {
        str_copy(buf, "1970-01-01", buf_len);
        return;
    }
    strftime(buf, buf_len, "%Y-%m-%d", &tm_storage);
}

static time_t ymd_to_time(const char *date_str)
{
    if (!date_str || !*date_str) return (time_t)-1;
    struct tm tm_date = {0};
    int y, m, d;
    if (sscanf(date_str, "%d-%d-%d", &y, &m, &d) != 3) return (time_t)-1;
    tm_date.tm_year = y - 1900;
    tm_date.tm_mon = m - 1;
    tm_date.tm_mday = d;
    tm_date.tm_isdst = -1;
    return mktime(&tm_date);
}

int days_between_span(const char *from, const char *to)
{
    time_t a = ymd_to_time(from);
    time_t b = (to && *to) ? ymd_to_time(to) : time(NULL);
    if (a == (time_t)-1 || b == (time_t)-1) return 0;
    double diff = difftime(b, a) / 86400.0;
    if (diff < 0) return 0;
    return (int)diff;
}

int days_between(const char *date_str)
{
    return days_between_span(date_str, NULL);
}

bool date_range_preset(int preset, char *from, int from_len, char *to, int to_len)
{
    if (!from || !to || from_len < 11 || to_len < 20) return false;
    int back = 0;
    bool month = false;
    if (preset == DATE_RANGE_LAST_7) back = 6;
    else if (preset == DATE_RANGE_LAST_30) back = 29;
    else if (preset == DATE_RANGE_LAST_90) back = 89;
    else if (preset == DATE_RANGE_THIS_MONTH) month = true;
    else return false;

    time_t now = time(NULL);
    struct tm tm_now;
    if (localtime_s(&tm_now, &now) != 0) return false;
    struct tm tm_from = tm_now;
    if (month)
        tm_from.tm_mday = 1;
    else
        tm_from.tm_mday -= back;
    tm_from.tm_isdst = -1;
    if (mktime(&tm_from) == (time_t)-1) return false;

    if (strftime(from, (size_t)from_len, "%Y-%m-%d", &tm_from) == 0) return false;
    char day[16];
    if (strftime(day, sizeof(day), "%Y-%m-%d", &tm_now) == 0) return false;
    snprintf(to, (size_t)to_len, "%s 23:59:59", day);
    return true;
}

/* ──── Win32 Message Helpers ──────────────────────────────────────────────── */

void show_error(HWND parent, const char *message)
{
    MessageBoxA(parent, message, APP_TITLE, MB_ICONERROR | MB_OK);
}

void show_info(HWND parent, const char *message)
{
    MessageBoxA(parent, message, APP_TITLE, MB_ICONINFORMATION | MB_OK);
}

bool show_confirm(HWND parent, const char *message)
{
    return MessageBoxA(parent, message, APP_TITLE,
                       MB_ICONQUESTION | MB_YESNO) == IDYES;
}

/* The file-dialog helpers each return a pointer to their own static buffer.
   The buffers are deliberately separate (one per function) so that a common
   open-then-save flow does not clobber the open dialog's result before the
   caller has consumed it. Callers must NOT free the returned pointer, and
   must NOT call the same function twice before finishing with the first
   result. Long-lived storage requires the caller to copy the string. */

/* File-dialog buffers are MAX_PATH_LEN (1024) bytes rather than the
   classic MAX_PATH (260). With the UTF-8 manifest a single non-ASCII
   character can take 2-4 bytes, so a deep path with accented folder
   names could exceed MAX_PATH bytes well before exceeding Windows'
   per-component limit. 1024 bytes ≈ 256 UTF-8 chars worst case. */

char *show_open_file_dialog(HWND parent, const char *filter, const char *title)
{
    static char open_filename[MAX_PATH_LEN];
    open_filename[0] = '\0';
    OPENFILENAMEA ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = parent;
    ofn.lpstrFilter = filter ? filter : "All Files\0*.*\0";
    ofn.lpstrFile = open_filename;
    ofn.nMaxFile = MAX_PATH_LEN;
    ofn.lpstrTitle = title ? title : "Open File";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameA(&ofn)) return open_filename;
    return NULL;
}

char *show_save_file_dialog(HWND parent, const char *filter, const char *title)
{
    static char save_filename[MAX_PATH_LEN];
    save_filename[0] = '\0';
    OPENFILENAMEA ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = parent;
    ofn.lpstrFilter = filter ? filter : "All Files\0*.*\0";
    ofn.lpstrFile = save_filename;
    ofn.nMaxFile = MAX_PATH_LEN;
    ofn.lpstrTitle = title ? title : "Save File";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
    if (GetSaveFileNameA(&ofn)) return save_filename;
    return NULL;
}

/* ──── File Operations ────────────────────────────────────────────────────── */

bool copy_file_safe(const char *src, const char *dest)
{
    if (!src || !dest) return false;
    return CopyFileA(src, dest, FALSE) != 0;
}

bool file_exists(const char *path)
{
    if (!path) return false;
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY));
}

/* ──── Logging ────────────────────────────────────────────────────────────── */

static void rotate_log_if_needed(const char *path)
{
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &fad)) return;
    ULARGE_INTEGER sz;
    sz.LowPart = fad.nFileSizeLow;
    sz.HighPart = fad.nFileSizeHigh;
    if (sz.QuadPart < 5 * 1024 * 1024) return; /* <5MB, no rotation */

    char old_path[MAX_PATH_LEN + 8];
    snprintf(old_path, sizeof(old_path), "%s.old", path);
    DeleteFileA(old_path);
    MoveFileA(path, old_path);
}

static FILE *open_log_file(void)
{
    char dir[MAX_PATH_LEN];
    get_exe_directory(dir, MAX_PATH_LEN);
    char path[MAX_PATH_LEN];
    build_path(path, MAX_PATH_LEN, dir, LOG_FILENAME);
    rotate_log_if_needed(path);
    return fopen(path, "a");
}

void log_error(const char *fmt, ...)
{
    FILE *f = open_log_file();
    if (!f) return;
    char ts[64];
    get_current_timestamp(ts, sizeof(ts));
    fprintf(f, "[%s] ERROR: ", ts);
    va_list args;
    va_start(args, fmt);
    vfprintf(f, fmt, args);
    va_end(args);
    fprintf(f, "\n");
    fclose(f);
}

void log_debug(const char *fmt, ...)
{
    FILE *f = open_log_file();
    if (!f) return;
    char ts[64];
    get_current_timestamp(ts, sizeof(ts));
    fprintf(f, "[%s] DEBUG: ", ts);
    va_list args;
    va_start(args, fmt);
    vfprintf(f, fmt, args);
    va_end(args);
    fprintf(f, "\n");
    fclose(f);
}

/* ──── JSON Config ────────────────────────────────────────────────────────── */

bool config_load(const char *path, char *geometry, int geo_len, char *theme, int theme_len,
                 int *ui_scale_pct)
{
    if (!path) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 0 || size > 65536) { fclose(f); return false; }

    char *buf = (char *)malloc(size + 1);
    if (!buf) { fclose(f); return false; }
    size_t bytes_read = fread(buf, 1, size, f);
    buf[bytes_read] = '\0';
    fclose(f);
    if ((long)bytes_read < size) {
        /* Partial read -- buffer is null-terminated, proceed with what we got */
    }

    cJSON *json = cJSON_Parse(buf);
    free(buf);
    if (!json) return false;

    cJSON *geo_item = cJSON_GetObjectItemCaseSensitive(json, "geometry");
    if (cJSON_IsString(geo_item) && geo_item->valuestring)
        str_copy(geometry, geo_item->valuestring, geo_len);

    cJSON *theme_item = cJSON_GetObjectItemCaseSensitive(json, "theme");
    if (cJSON_IsString(theme_item) && theme_item->valuestring)
        str_copy(theme, theme_item->valuestring, theme_len);

    if (ui_scale_pct) {
        cJSON *sc = cJSON_GetObjectItemCaseSensitive(json, "ui_scale");
        if (cJSON_IsNumber(sc)) {
            int v = (int)sc->valuedouble;
            if (v < 75) v = 75;
            if (v > 250) v = 250;
            *ui_scale_pct = v;
        }
    }

    cJSON_Delete(json);
    return true;
}

bool config_save(const char *path, const char *geometry, const char *theme, int ui_scale_pct)
{
    if (!path) return false;
    cJSON *json = cJSON_CreateObject();
    if (!json) return false;

    if (geometry) cJSON_AddStringToObject(json, "geometry", geometry);
    if (theme) cJSON_AddStringToObject(json, "theme", theme);
    if (ui_scale_pct < 75) ui_scale_pct = 75;
    if (ui_scale_pct > 250) ui_scale_pct = 250;
    cJSON_AddNumberToObject(json, "ui_scale", ui_scale_pct);

    char *str = cJSON_Print(json);
    cJSON_Delete(json);
    if (!str) return false;

    FILE *f = fopen(path, "w");
    if (!f) { free(str); return false; }
    fputs(str, f);
    fclose(f);
    free(str);
    return true;
}

/* ──── ListView Helpers ───────────────────────────────────────────────────── */

static float g_listview_ui_scale = 1.0f;

void listview_set_ui_scale(float scale)
{
    if (scale < 0.5f) scale = 0.5f;
    if (scale > 4.0f) scale = 4.0f;
    g_listview_ui_scale = scale;
}

void listview_add_column(HWND lv, int index, const char *text, int width)
{
    LVCOLUMNA lvc;
    memset(&lvc, 0, sizeof(lvc));
    lvc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    lvc.iSubItem = index;
    lvc.pszText = (LPSTR)text;
    lvc.cx = (int)(width * g_listview_ui_scale + 0.5f);
    if (lvc.cx < 8) lvc.cx = 8;
    SendMessageA(lv, LVM_INSERTCOLUMNA, index, (LPARAM)&lvc);
}

int listview_add_row(HWND lv, int row, const char *first_col)
{
    LVITEMA lvi;
    memset(&lvi, 0, sizeof(lvi));
    lvi.mask = LVIF_TEXT;
    lvi.iItem = row;
    lvi.iSubItem = 0;
    lvi.pszText = (LPSTR)(first_col ? first_col : "");
    return (int)SendMessageA(lv, LVM_INSERTITEMA, 0, (LPARAM)&lvi);
}

void listview_set_item(HWND lv, int row, int col, const char *text)
{
    LVITEMA lvi;
    memset(&lvi, 0, sizeof(lvi));
    lvi.mask = LVIF_TEXT;
    lvi.iItem = row;
    lvi.iSubItem = col;
    lvi.pszText = (LPSTR)(text ? text : "");
    SendMessageA(lv, LVM_SETITEMTEXTA, row, (LPARAM)&lvi);
}

int listview_get_selected(HWND lv)
{
    return (int)SendMessageA(lv, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
}

int listview_get_selected_count(HWND lv)
{
    return (int)SendMessageA(lv, LVM_GETSELECTEDCOUNT, 0, 0);
}

void listview_get_item_text(HWND lv, int row, int col, char *buf, int buf_len)
{
    if (!buf || buf_len <= 0) return;
    buf[0] = '\0';
    LVITEMA lvi;
    memset(&lvi, 0, sizeof(lvi));
    lvi.mask = LVIF_TEXT;
    lvi.iItem = row;
    lvi.iSubItem = col;
    lvi.pszText = buf;
    lvi.cchTextMax = buf_len;
    SendMessageA(lv, LVM_GETITEMTEXTA, row, (LPARAM)&lvi);
}

void listview_clear(HWND lv)
{
    SendMessageA(lv, LVM_DELETEALLITEMS, 0, 0);
}

int listview_get_count(HWND lv)
{
    return (int)SendMessageA(lv, LVM_GETITEMCOUNT, 0, 0);
}

void listview_set_empty_message(HWND lv, const char *message)
{
    if (!lv) return;
    const char *msg = (message && *message) ? message : "No data";
    int row = listview_add_row(lv, 0, "—");
    if (row >= 0)
        listview_set_item(lv, row, 1, msg);
}

int listview_get_top_index(HWND lv)
{
    if (!lv) return 0;
    return (int)SendMessageA(lv, LVM_GETTOPINDEX, 0, 0);
}

void listview_restore_top_index(HWND lv, int top_index)
{
    if (!lv || top_index <= 0) return;
    int count = listview_get_count(lv);
    if (count <= 0) return;
    if (top_index >= count) top_index = count - 1;

    /* After a full rebuild the view is at row 0; scroll down by item height * top. */
    RECT rc;
    memset(&rc, 0, sizeof(rc));
    if (!ListView_GetItemRect(lv, 0, &rc, LVIR_BOUNDS))
        return;
    int item_h = rc.bottom - rc.top;
    if (item_h <= 0) return;
    ListView_Scroll(lv, 0, top_index * item_h);
}

void set_window_text_if_changed(HWND hwnd, const char *text)
{
    if (!hwnd) return;
    const char *t = text ? text : "";
    char cur[256];
    int n = GetWindowTextA(hwnd, cur, (int)sizeof(cur));
    if (n < 0) n = 0;
    cur[sizeof(cur) - 1] = '\0';
    if (strcmp(cur, t) == 0) return;
    SetWindowTextA(hwnd, t);
}

void get_current_time_hmss(char *buf, int buf_len)
{
    if (!buf || buf_len <= 0) return;
    time_t now = time(NULL);
    struct tm tm_storage;
    if (localtime_s(&tm_storage, &now) != 0) {
        str_copy(buf, "--:--:--", buf_len);
        return;
    }
    strftime(buf, (size_t)buf_len, "%H:%M:%S", &tm_storage);
}

void get_date_days_ago(int days_ago, char *buf, int buf_len)
{
    if (!buf || buf_len <= 0) return;
    time_t now = time(NULL);
    now -= (time_t)days_ago * 86400;
    struct tm tm_storage;
    if (localtime_s(&tm_storage, &now) != 0) {
        str_copy(buf, "1970-01-01", buf_len);
        return;
    }
    strftime(buf, (size_t)buf_len, "%Y-%m-%d", &tm_storage);
}

bool attachment_is_allowed(const char *path, char *err_out, int err_len)
{
    if (err_out && err_len > 0) err_out[0] = '\0';
    if (!path || !*path) {
        if (err_out) str_copy(err_out, "No file selected.", err_len);
        return false;
    }

    static const char *allowed[] = {
        ".png", ".jpg", ".jpeg", ".bmp", ".gif",
        ".pdf", ".txt", ".csv", ".doc", ".docx",
        ".xls", ".xlsx", ".msg", ".log"
    };
    bool ext_ok = false;
    for (int i = 0; i < (int)(sizeof(allowed) / sizeof(allowed[0])); i++) {
        if (str_ends_with(path, allowed[i])) {
            /* case-insensitive: check upper variants for common ones */
            ext_ok = true;
            break;
        }
    }
    if (!ext_ok) {
        /* Manual case-insensitive suffix check */
        size_t plen = strlen(path);
        for (int i = 0; i < (int)(sizeof(allowed) / sizeof(allowed[0])); i++) {
            size_t elen = strlen(allowed[i]);
            if (plen >= elen) {
                const char *suf = path + plen - elen;
                bool match = true;
                for (size_t k = 0; k < elen; k++) {
                    char a = (char)tolower((unsigned char)suf[k]);
                    char b = (char)tolower((unsigned char)allowed[i][k]);
                    if (a != b) { match = false; break; }
                }
                if (match) { ext_ok = true; break; }
            }
        }
    }
    if (!ext_ok) {
        if (err_out)
            str_copy(err_out,
                "Attachment type not allowed.\n"
                "Use: png, jpg, bmp, gif, pdf, txt, csv, doc(x), xls(x), msg, log",
                err_len);
        return false;
    }

    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        if (err_out) str_copy(err_out, "Cannot open attachment file.", err_len);
        return false;
    }
    LARGE_INTEGER sz;
    BOOL ok = GetFileSizeEx(h, &sz);
    CloseHandle(h);
    if (!ok) {
        if (err_out) str_copy(err_out, "Cannot read attachment size.", err_len);
        return false;
    }
    if (sz.QuadPart > (LONGLONG)ATTACH_MAX_BYTES) {
        if (err_out)
            snprintf(err_out, (size_t)err_len,
                     "Attachment too large (max %d MB).",
                     ATTACH_MAX_BYTES / (1024 * 1024));
        return false;
    }
    if (sz.QuadPart <= 0) {
        if (err_out) str_copy(err_out, "Attachment file is empty.", err_len);
        return false;
    }
    return true;
}

/* ──── ComboBox Helpers ───────────────────────────────────────────────────── */

void combo_populate(HWND combo, const char **items, int count)
{
    SendMessageA(combo, CB_RESETCONTENT, 0, 0);
    for (int i = 0; i < count; i++) {
        SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)items[i]);
    }
}

void combo_populate_stringlist(HWND combo, const StringList *list, bool add_all, bool add_other)
{
    SendMessageA(combo, CB_RESETCONTENT, 0, 0);
    if (add_all) {
        SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)"All");
    }
    if (list) {
        for (int i = 0; i < list->count; i++) {
            SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)list->items[i]);
        }
    }
    if (add_other) {
        SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)"Other");
    }
}

void combo_set_text(HWND combo, const char *text)
{
    if (text) {
        int idx = (int)SendMessageA(combo, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)text);
        if (idx != CB_ERR) {
            SendMessageA(combo, CB_SETCURSEL, idx, 0);
        } else {
            SetWindowTextA(combo, text);
        }
    }
}

void combo_set_or_add_text(HWND combo, const char *text)
{
    if (!combo || !text || !*text) return;
    int idx = (int)SendMessageA(combo, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)text);
    if (idx == CB_ERR)
        idx = (int)SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)text);
    if (idx != CB_ERR)
        SendMessageA(combo, CB_SETCURSEL, (WPARAM)idx, 0);
}

void combo_get_text(HWND combo, char *buf, int buf_len)
{
    if (!buf || buf_len <= 0) return;
    buf[0] = '\0';
    GetWindowTextA(combo, buf, buf_len);
}

void combo_clear(HWND combo)
{
    SendMessageA(combo, CB_RESETCONTENT, 0, 0);
}

/* ──── CSV Parsing (RFC 4180) ─────────────────────────────────────────────── */

/* Access helper: field i in flat buffer with stride field_size */
#define CSV_FIELD(base, i, sz) ((base) + (i) * (sz))

int csv_parse_line(FILE *f, char *fields, int field_size, int max_fields)
{
    if (!f || !fields || max_fields <= 0 || field_size <= 0) return -1;

    int fi = 0;     /* field index */
    int pos = 0;    /* position within current field */
    bool in_quotes = false;
    bool field_started = false;

    for (int i = 0; i < max_fields; i++) CSV_FIELD(fields, i, field_size)[0] = '\0';

    int ch;
    while ((ch = fgetc(f)) != EOF) {
        if (!field_started) {
            field_started = true;
            pos = 0;
        }

        if (in_quotes) {
            if (ch == '"') {
                int next = fgetc(f);
                if (next == '"') {
                    if (pos < field_size - 1) CSV_FIELD(fields, fi, field_size)[pos++] = '"';
                } else {
                    in_quotes = false;
                    if (next != EOF) ungetc(next, f);
                }
            } else {
                if (pos < field_size - 1) CSV_FIELD(fields, fi, field_size)[pos++] = (char)ch;
            }
        } else {
            if (ch == '"' && pos == 0) {
                in_quotes = true;
            } else if (ch == ',') {
                CSV_FIELD(fields, fi, field_size)[pos] = '\0';
                fi++;
                if (fi >= max_fields) {
                    /* More columns than we can hold. Consume the rest of this
                       line (respecting quotes) so the leftover text is NOT
                       parsed as a spurious next row. Common when a comment
                       contains un-quoted commas. */
                    int extra;
                    bool q = false;
                    while ((extra = fgetc(f)) != EOF) {
                        if (extra == '"') q = !q;
                        else if (!q && extra == '\n') break;
                        else if (!q && extra == '\r') {
                            int nx = fgetc(f);
                            if (nx != '\n' && nx != EOF) ungetc(nx, f);
                            break;
                        }
                    }
                    return max_fields;
                }
                pos = 0;
                field_started = true;
            } else if (ch == '\n' || ch == '\r') {
                if (ch == '\r') {
                    int next = fgetc(f);
                    if (next != '\n' && next != EOF) ungetc(next, f);
                }
                CSV_FIELD(fields, fi, field_size)[pos] = '\0';
                return fi + 1;
            } else {
                if (pos < field_size - 1) CSV_FIELD(fields, fi, field_size)[pos++] = (char)ch;
            }
        }
    }

    /* If no character was read at all, we hit true end-of-file: signal the
       caller's read loop to stop. Without this, a row that is the final line
       (or any file end) causes the NEXT call to return 1 (a phantom empty
       field), making while((n = csv_parse_line(...)) > 0) spin forever and
       freeze the GUI thread. */
    if (!field_started) return 0; /* EOF, nothing consumed */
    /* Ensure current field is null-terminated (including EOF mid-quote) */
    if (pos >= field_size) pos = field_size - 1;
    CSV_FIELD(fields, fi, field_size)[pos] = '\0';
    return fi + 1;
}

#undef CSV_FIELD

bool str_ends_with(const char *str, const char *suffix)
{
    if (!str || !suffix) return false;
    size_t str_len = strlen(str);
    size_t suf_len = strlen(suffix);
    if (suf_len > str_len) return false;
    return _stricmp(str + str_len - suf_len, suffix) == 0;
}

void ensure_extension(char *filepath, int filepath_size, const char *ext)
{
    if (!filepath || !ext) return;
    if (!str_ends_with(filepath, ext)) {
        strncat(filepath, ext, filepath_size - strlen(filepath) - 1);
    }
}

bool path_with_suffix(const char *src, const char *suffix, const char *ext,
                      char *out, int out_len)
{
    const char *slash;
    const char *dot;
    const char *name;
    int stem;

    if (!src || !out || out_len < 2) return false;
    out[0] = '\0';
    slash = strrchr(src, '\\');
    {
        const char *fwd = strrchr(src, '/');
        if (fwd && (!slash || fwd > slash)) slash = fwd;
    }
    name = slash ? slash + 1 : src;
    dot = strrchr(name, '.');
    if (dot && dot != name)
        stem = (int)(dot - src);
    else
        stem = (int)strlen(src);
    if (stem < 0 || stem >= out_len) return false;
    memcpy(out, src, (size_t)stem);
    out[stem] = '\0';
    if (suffix && suffix[0]) {
        if ((int)strlen(out) + (int)strlen(suffix) >= out_len) return false;
        strcat(out, suffix);
    }
    if (ext && ext[0]) {
        if ((int)strlen(out) + (int)strlen(ext) >= out_len) return false;
        strcat(out, ext);
    }
    return out[0] != '\0';
}

static void csv_write_quoted(FILE *f, const char *text)
{
    const char *p;
    fputc('"', f);
    for (p = text ? text : ""; *p; p++) {
        if (*p == '"') fputc('"', f);
        fputc(*p, f);
    }
    fputc('"', f);
}

int listview_write_csv(HWND lv, const char *filepath)
{
    char headers[30][128];
    int cols = 0;
    int rows;
    int r, c;
    FILE *f;

    if (!lv || !filepath || !filepath[0]) return 0;
    memset(headers, 0, sizeof(headers));
    for (c = 0; c < 30; c++) {
        LVCOLUMNA lvc;
        memset(&lvc, 0, sizeof(lvc));
        lvc.mask = LVCF_TEXT;
        lvc.pszText = headers[c];
        lvc.cchTextMax = (int)sizeof(headers[c]);
        if (!SendMessageA(lv, LVM_GETCOLUMNA, (WPARAM)c, (LPARAM)&lvc)) break;
        cols = c + 1;
    }
    if (cols == 0) return -1;

    f = fopen(filepath, "w");
    if (!f) return 0;

    for (c = 0; c < cols; c++) {
        if (c > 0) fputc(',', f);
        csv_write_quoted(f, headers[c]);
    }
    fputc('\n', f);

    rows = listview_get_count(lv);
    if (rows == 1) {
        char first[8];
        listview_get_item_text(lv, 0, 0, first, (int)sizeof(first));
        if (strcmp(first, "—") == 0)
            rows = 0;
    }
    for (r = 0; r < rows; r++) {
        for (c = 0; c < cols; c++) {
            char buf[1024];
            listview_get_item_text(lv, r, c, buf, (int)sizeof(buf));
            if (c > 0) fputc(',', f);
            csv_write_quoted(f, buf);
        }
        fputc('\n', f);
    }
    fclose(f);
    return 1;
}

/* ──── Password Hashing (SHA-256 via Windows CryptoAPI) ──────────────────── */

bool hash_password(const char *password, const char *salt, char *hash_out, int hash_out_len)
{
    if (!password || !salt || !hash_out || hash_out_len < MAX_HASH_LEN) return false;

    HCRYPTPROV hProv = 0;
    HCRYPTHASH hHash = 0;
    bool ok = false;

    if (!CryptAcquireContextA(&hProv, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT))
        return false;

    if (!CryptCreateHash(hProv, CALG_SHA_256, 0, 0, &hHash))
        goto cleanup;

    /* Hash the salt (initials) first, then the password */
    if (!CryptHashData(hHash, (const BYTE *)salt, (DWORD)strlen(salt), 0))
        goto cleanup;
    if (!CryptHashData(hHash, (const BYTE *)password, (DWORD)strlen(password), 0))
        goto cleanup;

    /* Get the hash value (32 bytes for SHA-256) */
    BYTE hash_bytes[32];
    DWORD hash_len = 32;
    if (!CryptGetHashParam(hHash, HP_HASHVAL, hash_bytes, &hash_len, 0))
        goto cleanup;

    /* Convert to hex string (with bounds check against output buffer) */
    for (DWORD i = 0; i < hash_len && (int)(i * 2 + 2) < hash_out_len; i++)
        snprintf(hash_out + i * 2, 3, "%02x", hash_bytes[i]);
    hash_out[hash_len * 2] = '\0';
    ok = true;

cleanup:
    if (hHash) CryptDestroyHash(hHash);
    if (hProv) CryptReleaseContext(hProv, 0);
    return ok;
}
