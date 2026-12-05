/*
 * utils.h - Utility functions for SWQ Rework/Defect Log
 */
#ifndef UTILS_H
#define UTILS_H

#include <stdbool.h>
#include <stdio.h>
#include <windows.h>

/* Forward declaration for StringList (defined in database.h) */
typedef struct StringList StringList;

/* Input sanitization - removes special characters, keeps alphanum/space/hyphen */
void sanitize_input(const char *input, char *output, int output_len);

/* Validation */
bool validate_initials(const char *initials);
bool validate_serial_number(const char *serial);
bool validate_run_number(const char *run);
bool validate_board_code(const char *code); /* trimmed, 1..127 chars, no ASCII controls */
bool validate_name(const char *name);  /* alphanumeric + spaces + hyphens */
/* Trim, collapse spaces, keep the first spelling. Key is the lowercase form.
   Blank input is valid and writes empty strings. False if a character is not
   a letter, digit, space, or one of - _ / . or if the name does not fit. */
bool component_canonicalize(const char *in, char *display, int display_len,
                            char *key, int key_len);

/* Severity helpers */
bool is_valid_severity(const char *severity);
int severity_index(const char *severity);

/* Role helpers */
int role_level(const char *role);   /* Admin=3, Manager=2, Technician=1, Assembler=0 */
bool role_at_least(const char *role, const char *minimum);

/* String helpers */
void str_upper(char *str);
void str_trim(char *str);
void str_copy(char *dest, const char *src, int max_len);
bool str_empty(const char *str);
/* LIKE substring pattern: wraps raw in % and escapes \, %, _.
   out_len must be at least 2*strlen(raw)+3. False if it would truncate. */
bool sql_like_contains(const char *raw, char *out, int out_len);

/* Path helpers */
void get_exe_directory(char *dir, int dir_len);
void build_path(char *out, int out_len, const char *dir, const char *filename);
void ensure_directory(const char *path);
/* True for UNC paths (\\server\share\...) or mapped network drive letters */
bool path_is_network(const char *path);
/* Terminal defect statuses: Resolved / Scrapped (case-insensitive) */
bool status_is_closed(const char *status);

/* Date/time helpers */
void get_current_timestamp(char *buf, int buf_len);         /* YYYY-MM-DD HH:MM:SS */
void get_current_date(char *buf, int buf_len);               /* YYYY-MM-DD */
int days_between(const char *date_str);                       /* days from date to now */
/* Whole days from `from` to `to`. to NULL or empty means now. Negative spans return 0. */
int days_between_span(const char *from, const char *to);
/* preset: 1 last 7 days, 2 last 30, 3 last 90, 4 this month (inclusive through today).
   from = YYYY-MM-DD, to = YYYY-MM-DD 23:59:59. */
#define DATE_RANGE_LAST_7      1
#define DATE_RANGE_LAST_30     2
#define DATE_RANGE_LAST_90     3
#define DATE_RANGE_THIS_MONTH  4
bool date_range_preset(int preset, char *from, int from_len, char *to, int to_len);

/* Win32 message helpers */
void show_error(HWND parent, const char *message);
void show_info(HWND parent, const char *message);
bool show_confirm(HWND parent, const char *message);
/* File-dialog helpers. Each function owns its own MAX_PATH static buffer,
   so an open->save sequence is safe; calling the SAME helper twice before
   consuming the first result, however, will overwrite it. Caller must not
   free() the returned pointer. */
char *show_open_file_dialog(HWND parent, const char *filter, const char *title);
char *show_save_file_dialog(HWND parent, const char *filter, const char *title);

/* File operations */
bool copy_file_safe(const char *src, const char *dest);
bool file_exists(const char *path);

/* Logging */
void log_error(const char *fmt, ...);
void log_debug(const char *fmt, ...);

/* JSON config */
bool config_load(const char *path, char *geometry, int geo_len, char *theme, int theme_len,
                 int *ui_scale_pct);
bool config_save(const char *path, const char *geometry, const char *theme, int ui_scale_pct);

/* Combined OS-DPI + user zoom for column widths (1.0 = 96 DPI, 100%). */
void listview_set_ui_scale(float scale);

/* ListView helpers (for Win32 ListView controls) */
void listview_add_column(HWND lv, int index, const char *text, int width);
int listview_add_row(HWND lv, int row, const char *first_col);
void listview_set_item(HWND lv, int row, int col, const char *text);
int listview_get_selected(HWND lv);
int listview_get_selected_count(HWND lv);
void listview_get_item_text(HWND lv, int row, int col, char *buf, int buf_len);
void listview_clear(HWND lv);
int listview_get_count(HWND lv);
/* Single placeholder row when a table has no data (col0 + optional col1 message) */
void listview_set_empty_message(HWND lv, const char *message);
/* Auto-refresh helpers: avoid scroll jumps when tables rebuild */
int listview_get_top_index(HWND lv);
void listview_restore_top_index(HWND lv, int top_index);
/* SetWindowText only when content actually changed (reduces flicker / jump) */
void set_window_text_if_changed(HWND hwnd, const char *text);

/* ComboBox helpers */
void combo_populate(HWND combo, const char **items, int count);
void combo_populate_stringlist(HWND combo, const StringList *list, bool add_all, bool add_other);
void combo_set_text(HWND combo, const char *text);
/* Like combo_set_text, but if the value is not already in a DROPDOWNLIST,
   add it so custom/catalog-orphaned names are not lost on save. */
void combo_set_or_add_text(HWND combo, const char *text);
void combo_get_text(HWND combo, char *buf, int buf_len);
void combo_clear(HWND combo);

/* CSV parsing (RFC 4180 compliant) - field_size is the size of each field buffer */
int csv_parse_line(FILE *f, char *fields, int field_size, int max_fields);

/* Password hashing (SHA-256 via Windows CryptoAPI) */
bool hash_password(const char *password, const char *salt, char *hash_out, int hash_out_len);

/* String suffix check */
bool str_ends_with(const char *str, const char *suffix);

/* Ensure filepath has given extension (append if missing) */
void ensure_extension(char *filepath, int filepath_size, const char *ext);

/* june.csv + "_product" + ".bmp" -> june_product.bmp. The dot in a directory is kept. */
bool path_with_suffix(const char *src, const char *suffix, const char *ext,
                      char *out, int out_len);

/* Write listview headers and rows as CSV. 1 = written, 0 = could not create the file,
   -1 = the list has no columns. A lone placeholder row ("—") is omitted. */
int listview_write_csv(HWND lv, const char *filepath);

/* Attachment policy: size + extension check (err_out may be NULL) */
bool attachment_is_allowed(const char *path, char *err_out, int err_len);

/* Time of day HH:MM:SS into buf */
void get_current_time_hmss(char *buf, int buf_len);

/* Date N days ago YYYY-MM-DD */
void get_date_days_ago(int days_ago, char *buf, int buf_len);

#endif /* UTILS_H */
