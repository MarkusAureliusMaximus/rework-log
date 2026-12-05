/*
 * database.h - Database operations for SWQ Rework/Defect Log
 */
#ifndef DATABASE_H
#define DATABASE_H

#include "../lib/sqlite3.h"
#include <stdbool.h>
#include "constants.h"

/* String list for cached data */
typedef struct StringList {
    char **items;
    int count;
    int capacity;
} StringList;

StringList *string_list_create(int initial_capacity);
void string_list_add(StringList *list, const char *item);
void string_list_clear(StringList *list);
void string_list_free(StringList *list);
int string_list_find(const StringList *list, const char *item);

/* Defect entry structure */
typedef struct {
    int id;
    int product_id;
    char custom_product[MAX_NAME_LEN];
    int stage_found_id;
    char custom_stage_found[MAX_NAME_LEN];
    int suspected_stage_id;
    char custom_suspected_stage[MAX_NAME_LEN];
    int suspected_category_id;
    char custom_suspected_category[MAX_NAME_LEN];
    char severity[32];
    char serial_number[MAX_SERIAL_LEN];
    char run_number[MAX_RUN_LEN];
    char initials[MAX_INITIALS_LEN];
    char created_at[64];
    char status[64];
    char last_updated[64];
    char closed_at[64];          /* set when status becomes Resolved/Scrapped */
    char updated_by[MAX_INITIALS_LEN];
    /* Resolved display names */
    char product_name[MAX_NAME_LEN];
    char stage_found_name[MAX_NAME_LEN];
    char suspected_source_name[MAX_NAME_LEN];
    char category_name[MAX_NAME_LEN];
    int attachment_count;
    char comment_preview[128];   /* latest comment snippet (list views) */
    char component[MAX_COMPONENT_LEN]; /* first designator, or empty */
    char part_number[MAX_PART_NUMBER_LEN]; /* first catalog number, or empty */
    /* Display only. Several names joined for lists. Do not write these back. */
    char component_list[256];
    char part_list[256];
} DefectEntry;

/* One replaced part on a defect. The first pair is also stored on DefectEntry. */
typedef struct {
    char component[MAX_COMPONENT_LEN];
    char part_number[MAX_PART_NUMBER_LEN];
} DefectPart;

/* Defect list */
typedef struct {
    DefectEntry *entries;
    int count;
    int capacity;
} DefectList;

DefectList *defect_list_create(int initial_capacity);
void defect_list_add(DefectList *list, const DefectEntry *entry);
void defect_list_free(DefectList *list);

/* Comment entry */
typedef struct {
    char comment[MAX_COMMENT_LEN];
    char user_initials[MAX_INITIALS_LEN];
    char timestamp[64];
} CommentEntry;

/* Attachment entry */
typedef struct {
    int id;
    int defect_id;
    char file_path[MAX_PATH_LEN];
    char uploaded_by[MAX_INITIALS_LEN];
    char uploaded_at[64];
} AttachmentEntry;

/* Audit log entry */
typedef struct {
    int id;
    int defect_id;
    char action[128];
    char user[MAX_INITIALS_LEN];
    char timestamp[64];
    char details[MAX_DETAIL_LEN];
} AuditEntry;

/* Production record */
typedef struct {
    int id;
    int product_id;
    char custom_product[MAX_NAME_LEN];
    char run_number[MAX_RUN_LEN];
    int units_produced;
    char production_date[64];
    char status[32];
    char product_name[MAX_NAME_LEN];
} ProductionRecord;

/* Database connection management */
sqlite3 *db_open(const char *db_path);
void db_close(sqlite3 *db);

/* Schema management */
int db_get_migration_version(sqlite3 *db);
bool db_create_tables(sqlite3 *db);
bool db_initialize_data(sqlite3 *db);
bool db_clean_duplicate_stages(sqlite3 *db);

/* User operations */
bool db_get_user_role(sqlite3 *db, const char *initials, char *role_out, int role_len);
/* Case-insensitive lookup; copies canonical Users.initials into out (for FK-safe binds). */
bool db_resolve_user_initials(sqlite3 *db, const char *initials, char *out, int out_len);
bool db_create_user(sqlite3 *db, const char *initials, const char *role);
bool db_update_user_role(sqlite3 *db, const char *initials, const char *new_role);
bool db_delete_user(sqlite3 *db, const char *initials);
bool db_fetch_users(sqlite3 *db, void (*callback)(const char *initials, const char *role, void *ctx), void *ctx);

/* Password operations */
bool db_user_has_password(sqlite3 *db, const char *initials);
bool db_set_password(sqlite3 *db, const char *initials, const char *password);
bool db_clear_password(sqlite3 *db, const char *initials);
bool db_verify_password(sqlite3 *db, const char *initials, const char *password);

/* Product operations */
StringList *db_fetch_products(sqlite3 *db);
/* Distinct custom product names already logged. Skips blank and the Other sentinel. */
StringList *db_fetch_custom_product_names(sqlite3 *db);
/* Distinct custom category names already logged. Skips blank, Other, and All. */
StringList *db_fetch_custom_category_names(sqlite3 *db);
int db_get_product_id(sqlite3 *db, const char *name);
bool db_add_product(sqlite3 *db, const char *name);
int  db_get_product_usage_count(sqlite3 *db, int product_id);  /* -1 on error */
bool db_rename_product(sqlite3 *db, int product_id, const char *new_name);
bool db_delete_product(sqlite3 *db, int product_id);

/* Category operations */
StringList *db_fetch_categories(sqlite3 *db);
int db_get_category_id(sqlite3 *db, const char *name);
bool db_add_category(sqlite3 *db, const char *name);
int  db_get_category_usage_count(sqlite3 *db, int category_id);
bool db_rename_category(sqlite3 *db, int category_id, const char *new_name);
bool db_delete_category(sqlite3 *db, int category_id);

/* Status operations */
StringList *db_fetch_statuses(sqlite3 *db);
bool db_add_status(sqlite3 *db, const char *name);
int  db_get_status_usage_count(sqlite3 *db, const char *name);  /* -1 on error */
bool db_rename_status(sqlite3 *db, const char *old_name, const char *new_name);
bool db_delete_status(sqlite3 *db, const char *name);
bool db_status_is_builtin(const char *name);

/* Stage operations */
StringList *db_fetch_stages(sqlite3 *db, const char *product_name);
int db_get_stage_id(sqlite3 *db, const char *name, int product_id);
bool db_add_stage(sqlite3 *db, int product_id, const char *name, const char *type, int order);
bool db_delete_stage(sqlite3 *db, int stage_id);
bool db_rename_stage(sqlite3 *db, int stage_id, const char *new_name);
bool db_swap_stage_order(sqlite3 *db, int stage_id_a, int order_a, int stage_id_b, int order_b);
bool db_shift_stages_up(sqlite3 *db, int product_id, int from_order);
bool db_shift_stages_down(sqlite3 *db, int product_id, int from_order);
int db_get_max_stage_order(sqlite3 *db, int product_id);
bool db_stage_name_exists(sqlite3 *db, int product_id, const char *name);
bool db_stage_order_exists(sqlite3 *db, int product_id, int order, char *existing_name, int name_len);
int db_get_stage_usage_count(sqlite3 *db, int stage_id);

/* Defect operations */
int db_insert_defect(sqlite3 *db, const DefectEntry *entry);
bool db_update_defect(sqlite3 *db, int defect_id, const DefectEntry *entry);
bool db_update_defect_status(sqlite3 *db, int defect_id, const char *status, const char *updated_by);
/* closed_at_exact: NULL or "" stamps now on first close (same as db_update_defect_status).
   A non-empty value is written as-is so undo can restore the original close time. */
bool db_update_defect_status_ex(sqlite3 *db, int defect_id, const char *status,
                                const char *updated_by, const char *closed_at_exact);
void db_copy_closed_at(sqlite3 *db, int defect_id, char *out, int out_len);
/* Open = not Resolved and not Scrapped. -1 on database error. */
int db_count_open_for_serial(sqlite3 *db, const char *serial);
/* True when a defect already has this serial, Created day, and comment.
   Empty serial never matches. Empty comment matches a row with no comment text. */
bool db_import_row_exists(sqlite3 *db, const char *serial, const char *created_ts,
                          const char *comment);

typedef struct {
    char kind[24];
    char serial_number[MAX_SERIAL_LEN];
    char category[MAX_NAME_LEN];
    int count;
    char first_at[64];
    char last_at[64];
} RepeatSerialRow;

/* Open duplicates, then same serial+category coming back within 30 days. */
int db_fetch_repeat_serials(sqlite3 *db, RepeatSerialRow **rows_out);

/* Remember the first spelling of a component. Blank input clears canonical_out
   and returns true. False on invalid characters or a database error. */
bool db_remember_component(sqlite3 *db, const char *typed,
                           char *canonical_out, int out_len);
StringList *db_fetch_components(sqlite3 *db);
/* Same rules as a component: first spelling kept, blank is valid. */
bool db_remember_part_number(sqlite3 *db, const char *typed,
                             char *canonical_out, int out_len);
StringList *db_fetch_part_numbers(sqlite3 *db);
/* Parts on one defect, ordered by sort_order. Returns the count, or 0. */
int db_fetch_defect_parts(sqlite3 *db, int defect_id, DefectPart *out, int max_out);
/* Replace every pair. The first pair is copied into DefectEntries columns.
   count 0 clears the list and the columns. */
bool db_replace_defect_parts(sqlite3 *db, int defect_id,
                             const DefectPart *parts, int count);
DefectEntry *db_get_defect(sqlite3 *db, int defect_id);
DefectList *db_fetch_defects(sqlite3 *db, const char *status_filter, const char *product_filter,
                              const char *serial_filter, const char *date_from, const char *date_to,
                              bool unified_search, bool exact_serial);

/* Serial / QR aliases (one code -> one serial; one serial -> many codes) */
typedef enum {
    SERIAL_CODE_OK = 0,
    SERIAL_CODE_CONFLICT = -1,
    SERIAL_CODE_INVALID = -2,
    SERIAL_CODE_DBERR = -3
} SerialCodeResult;

typedef struct {
    int id;
    char serial_number[MAX_SERIAL_LEN];
    char code[MAX_BOARD_CODE_LEN];
    char added_by[MAX_INITIALS_LEN];
    char added_at[64];
    int source_defect_id;
} SerialCodeEntry;

SerialCodeResult db_add_serial_code(sqlite3 *db, const char *serial, const char *code,
                                    const char *added_by, int source_defect_id,
                                    char *owner_out, int owner_len);
bool db_delete_serial_code(sqlite3 *db, int code_id);
bool db_resolve_serial_code(sqlite3 *db, const char *code, char *serial_out, int serial_len);
int  db_fetch_serial_codes(sqlite3 *db, const char *serial, SerialCodeEntry **out);
bool db_serial_has_defects(sqlite3 *db, const char *serial);

/* Comment operations */
bool db_add_comment(sqlite3 *db, int defect_id, const char *comment, const char *user_initials);
int db_fetch_comments(sqlite3 *db, int defect_id, CommentEntry **comments_out);

/* Comment search across all defects (trend analysis) */
typedef struct {
    int defect_id;
    char comment[MAX_COMMENT_LEN];
    char user_initials[MAX_INITIALS_LEN];
    char timestamp[64];
    char product_name[MAX_NAME_LEN];
    char serial_number[MAX_SERIAL_LEN];
    char status[64];
    char severity[32];
} CommentSearchResult;

int db_search_comments(sqlite3 *db, const char *keyword,
                       const char *date_from, const char *date_to,
                       CommentSearchResult **results_out);

/* CAPA / 8D (one record per defect; additional rows allowed for history) */
typedef struct {
    int id;
    int defect_id;
    char d1_team[MAX_NAME_LEN];
    char d2_problem[MAX_CAPA_LEN];
    char d3_containment[MAX_CAPA_LEN];
    char d4_root_cause[MAX_CAPA_LEN];
    char d5_corrective[MAX_CAPA_LEN];
    char d6_implement[MAX_CAPA_LEN];
    char d7_prevent[MAX_CAPA_LEN];
    char d8_congratulate[MAX_CAPA_LEN];
    char status[32];
    char owner[MAX_INITIALS_LEN];
    char created_at[64];
    char updated_at[64];
} CapaRecord;

int  db_insert_capa(sqlite3 *db, const CapaRecord *rec);
bool db_update_capa(sqlite3 *db, const CapaRecord *rec);
bool db_delete_capa(sqlite3 *db, int capa_id);
CapaRecord *db_get_capa(sqlite3 *db, int capa_id);
int  db_fetch_capa_for_defect(sqlite3 *db, int defect_id, CapaRecord **out);
int  db_count_capa_for_defect(sqlite3 *db, int defect_id);

/* Attachment operations */
bool db_add_attachment(sqlite3 *db, int defect_id, const char *file_path, const char *uploaded_by);
bool db_delete_attachment(sqlite3 *db, int attachment_id);
int db_fetch_attachments(sqlite3 *db, int defect_id, AttachmentEntry **attachments_out);
int db_count_attachments(sqlite3 *db, int defect_id);

/* Audit log operations */
bool db_add_audit(sqlite3 *db, int defect_id, int stage_id, const char *action,
                  const char *user, const char *details);
int db_fetch_audit_log(sqlite3 *db, AuditEntry **entries_out);

/* Production record operations */
bool db_add_production_record(sqlite3 *db, int product_id, const char *custom_product,
                               const char *run_number, int units_produced);
int  db_find_production_id(sqlite3 *db, int product_id, const char *custom_product,
                           const char *run_number);
bool db_update_production_units(sqlite3 *db, int record_id, int units_produced);
bool db_close_production_run(sqlite3 *db, int record_id);
int db_fetch_production_records(sqlite3 *db, ProductionRecord **records_out);

/* Copy suspected source into blank Stage Found (legacy CSV STAGE mapping). */
int db_remap_blank_stage_found(sqlite3 *db);

/* Dashboard metrics */
typedef struct {
    int open_count;                 /* status = Open only */
    int open_work_count;            /* not Resolved and not Scrapped */
    int total_count;
    int resolved_count;
    int critical_count;
    int test_failures;
    int rework_count;
    int manufacturing_defects;
    int label_defects;
    double resolution_rate;
    /* Advanced metrics */
    double mttr_hours;              /* Mean Time To Resolution via closed_at */
    double first_pass_yield;        /* unit-based FPY when production data exists */
    double dpmo;                    /* Defects per million units (1 opp/unit) */
    double defects_per_1000;        /* Defects per 1000 units produced */
    int total_units_produced;       /* From production records */
    int units_with_defects;         /* Distinct serials on recorded production runs */
    int defects_on_recorded_runs;   /* Defects whose run number is in ProductionRecords */
    int unique_products_with_defects;
    int unique_products_total;
    bool network_mode;              /* DB opened on network path */
    char top_component[MAX_COMPONENT_LEN];
    int top_component_count;
} DashboardMetrics;

bool db_get_dashboard_metrics(sqlite3 *db, DashboardMetrics *metrics);
/* Same KPIs restricted to created_at / production_date in [date_from, date_to].
 * NULL/empty dates mean no bound on that side. */
bool db_get_dashboard_metrics_ex(sqlite3 *db, const char *date_from, const char *date_to,
                                 DashboardMetrics *metrics);

/* Analysis aggregation */
typedef struct {
    char label[MAX_NAME_LEN];
    int count;
} AggregateRow;

int db_aggregate_defects(sqlite3 *db, const char *group_field, const char *status_filter,
                          const char *product_filter, const char *serial_filter,
                          const char *date_from, const char *date_to,
                          AggregateRow **rows_out);

/* Aggregate suspected sources combining stage + category (matches Python behavior) */
int db_aggregate_suspected_sources(sqlite3 *db,
                                    const char *status_filter, const char *product_filter,
                                    const char *serial_filter,
                                    const char *date_from, const char *date_to,
                                    AggregateRow **rows_out);

/* Extended aggregation with severity + category filters and optional secondary grouping.
 * closed_runs_only: restrict to batch_number in Closed production runs. */
int db_aggregate_defects_ex(sqlite3 *db, const char *group_field,
                             const char *secondary_field,
                             const char *status_filter, const char *product_filter,
                             const char *severity_filter, const char *category_filter,
                             const char *date_from, const char *date_to,
                             bool closed_runs_only,
                             AggregateRow **rows_out);

/* Time-series aggregation for charts */
typedef struct {
    char period[32];
    int count;
} TimeSeriesRow;

int db_aggregate_defects_by_time(sqlite3 *db, const char *granularity,
                                  const char *status_filter, const char *product_filter,
                                  const char *serial_filter,
                                  const char *date_from, const char *date_to,
                                  const char *severity_filter, const char *category_filter,
                                  bool closed_runs_only,
                                  TimeSeriesRow **rows_out);

/* Period plus one group label. Component and part number count each
   DefectParts row. Other fields count each defect once.
   64 matches the chart legend width so names stay aligned with the picture. */
#define MAX_TIME_GROUP_LABEL 64
typedef struct {
    char period[32];
    char label[MAX_TIME_GROUP_LABEL];
    int count;
} TimeGroupRow;

int db_aggregate_time_by_group(sqlite3 *db, const char *granularity,
                               const char *status_filter, const char *product_filter,
                               const char *serial_filter,
                               const char *date_from, const char *date_to,
                               const char *severity_filter, const char *category_filter,
                               bool closed_runs_only, const char *group_field,
                               TimeGroupRow **rows_out);

/* Aging report */
typedef struct {
    int id;
    char product[MAX_NAME_LEN];
    char serial_number[MAX_SERIAL_LEN];
    char status[64];
    char created_at[64];
    int age_days;
} AgingRow;

int db_fetch_aging_report(sqlite3 *db, AgingRow **rows_out);

/* Production run defect rates (units vs defects on same run number) */
typedef struct {
    char run_number[MAX_RUN_LEN];
    char product_name[MAX_NAME_LEN];
    int units_produced;
    int defect_count;
    double defects_per_1000;
    char status[32];
    char production_date[64];
} RunRateRow;

int db_fetch_defect_rates_by_run(sqlite3 *db, RunRateRow **rows_out);

/* Backup/Restore — online backup uses the live connection (safe with WAL/network) */
bool db_backup_online(sqlite3 *db, const char *backup_path);
/* File copy fallback when no live handle (legacy path) */
bool db_backup(const char *db_path, const char *backup_path);
bool db_integrity_check(sqlite3 *db);
/* True if path was opened in network-safe pragma mode this process */
bool db_is_network_mode(void);
/* Install busy handler with status-bar toast (pass HWND of status bar) */
void db_install_busy_notify(sqlite3 *db, void *statusbar_hwnd);

#endif /* DATABASE_H */
