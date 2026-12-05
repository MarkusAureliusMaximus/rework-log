/*
 * database.c - SQLite3 database operations for SWQ Rework/Defect Log
 */

#include "../include/database.h"
#include "../include/constants.h"
#include "../include/utils.h"

#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>

/* ──── StringList ─────────────────────────────────────────────────────────── */

StringList *string_list_create(int initial_capacity)
{
    StringList *list = (StringList *)calloc(1, sizeof(StringList));
    if (!list) return NULL;
    list->capacity = initial_capacity > 0 ? initial_capacity : 16;
    list->items = (char **)calloc(list->capacity, sizeof(char *));
    if (!list->items) { free(list); return NULL; }
    return list;
}

void string_list_add(StringList *list, const char *item)
{
    if (!list || !item) return;
    if (list->count >= list->capacity) {
        int new_cap = list->capacity * 2;
        char **new_items = (char **)realloc(list->items, new_cap * sizeof(char *));
        if (!new_items) return;
        list->items = new_items;
        list->capacity = new_cap;
    }
    char *dup = _strdup(item);
    if (!dup) return;
    list->items[list->count] = dup;
    list->count++;
}

void string_list_clear(StringList *list)
{
    if (!list) return;
    for (int i = 0; i < list->count; i++) {
        free(list->items[i]);
        list->items[i] = NULL;
    }
    list->count = 0;
}

void string_list_free(StringList *list)
{
    if (!list) return;
    string_list_clear(list);
    free(list->items);
    free(list);
}

int string_list_find(const StringList *list, const char *item)
{
    if (!list || !item) return -1;
    for (int i = 0; i < list->count; i++) {
        if (list->items[i] && _stricmp(list->items[i], item) == 0)
            return i;
    }
    return -1;
}

/* ──── DefectList ─────────────────────────────────────────────────────────── */

DefectList *defect_list_create(int initial_capacity)
{
    DefectList *list = (DefectList *)calloc(1, sizeof(DefectList));
    if (!list) return NULL;
    list->capacity = initial_capacity > 0 ? initial_capacity : 64;
    list->entries = (DefectEntry *)calloc(list->capacity, sizeof(DefectEntry));
    if (!list->entries) { free(list); return NULL; }
    return list;
}

void defect_list_add(DefectList *list, const DefectEntry *entry)
{
    if (!list || !entry) return;
    if (list->count >= list->capacity) {
        int new_cap = list->capacity * 2;
        DefectEntry *new_entries = (DefectEntry *)realloc(list->entries,
                                                          new_cap * sizeof(DefectEntry));
        if (!new_entries) return;
        list->entries = new_entries;
        list->capacity = new_cap;
    }
    list->entries[list->count] = *entry;
    list->count++;
}

void defect_list_free(DefectList *list)
{
    if (!list) return;
    free(list->entries);
    free(list);
}

/* ──── Database Connection ────────────────────────────────────────────────── */

/* Process-wide: true when the live app DB path is on a network share.
   WAL + mmap are unsafe over SMB/NFS; we switch to DELETE + FULL sync. */
static bool g_db_network_mode = false;

bool db_is_network_mode(void)
{
    return g_db_network_mode;
}

sqlite3 *db_open(const char *db_path)
{
    sqlite3 *db = NULL;
    int rc = sqlite3_open(db_path, &db);
    if (rc != SQLITE_OK) {
        log_error("Cannot open database: %s", sqlite3_errmsg(db));
        if (db) sqlite3_close(db);
        return NULL;
    }
    sqlite3_exec(db, "PRAGMA foreign_keys = ON", NULL, NULL, NULL);

    g_db_network_mode = path_is_network(db_path);

    if (g_db_network_mode) {
        /* Network multi-user (shared defect.db on a file server):
           - WAL requires shared-memory (-shm) that many SMB shares break.
           - DELETE journal uses standard file locks (still imperfect on bad
             NAS firmware, but the supported plant deployment model).
           - FULL synchronous: survive client crash mid-write better.
           - Long busy_timeout: queue writers instead of failing immediately.
           Official SQLite docs still prefer a single host; this is the
           safest practical mode when the plant insists on a network share. */
        sqlite3_exec(db, "PRAGMA journal_mode = DELETE", NULL, NULL, NULL);
        sqlite3_exec(db, "PRAGMA synchronous = FULL", NULL, NULL, NULL);
        sqlite3_exec(db, "PRAGMA temp_store = MEMORY", NULL, NULL, NULL);
        sqlite3_exec(db, "PRAGMA cache_size = -8000", NULL, NULL, NULL);
        sqlite3_exec(db, "PRAGMA mmap_size = 0", NULL, NULL, NULL);
        sqlite3_busy_timeout(db, DB_BUSY_TIMEOUT_NETWORK_MS);
        log_debug("Database opened in NETWORK multi-user mode: %s", db_path);
    } else {
        /* Local disk: WAL for concurrent readers + single writer. */
        sqlite3_exec(db, "PRAGMA journal_mode = WAL", NULL, NULL, NULL);
        sqlite3_exec(db, "PRAGMA synchronous = NORMAL", NULL, NULL, NULL);
        sqlite3_exec(db, "PRAGMA cache_size = -20000", NULL, NULL, NULL);
        sqlite3_exec(db, "PRAGMA temp_store = MEMORY", NULL, NULL, NULL);
        sqlite3_exec(db, "PRAGMA mmap_size = 268435456", NULL, NULL, NULL);
        sqlite3_exec(db, "PRAGMA wal_autocheckpoint = 1000", NULL, NULL, NULL);
        sqlite3_busy_timeout(db, DB_BUSY_TIMEOUT_LOCAL_MS);
        log_debug("Database opened in LOCAL mode: %s", db_path);
    }
    return db;
}

/* ──── Prepared-Statement Cache ───────────────────────────────────────────────
   Re-preparing SQL on every call is the single biggest avoidable cost in the
   hot write paths (bulk import → defect insert → audit + comment per row).
   This module-private cache prepares each hot statement once per process per
   db connection, then resets+rebinds it on every call. The cache is tied to
   the *current* sqlite3* pointer; if a backup/restore swaps the connection,
   the next access detects the change and tears everything down first. */

typedef enum {
    CSTMT_INSERT_DEFECT = 0,
    CSTMT_ADD_COMMENT,
    CSTMT_ADD_AUDIT,
    CSTMT_UPDATE_STATUS,
    CSTMT__MAX
} CachedStmtId;

static sqlite3_stmt *g_cached_stmts[CSTMT__MAX] = {0};
static sqlite3      *g_cached_db = NULL;

static void cached_stmts_finalize(void)
{
    for (int i = 0; i < CSTMT__MAX; i++) {
        if (g_cached_stmts[i]) {
            sqlite3_finalize(g_cached_stmts[i]);
            g_cached_stmts[i] = NULL;
        }
    }
    g_cached_db = NULL;
}

static sqlite3_stmt *cached_stmt(sqlite3 *db, CachedStmtId id, const char *sql)
{
    if (db != g_cached_db) {
        cached_stmts_finalize();
        g_cached_db = db;
    }
    if (!g_cached_stmts[id]) {
        if (sqlite3_prepare_v2(db, sql, -1, &g_cached_stmts[id], NULL) != SQLITE_OK) {
            g_cached_stmts[id] = NULL;
            return NULL;
        }
    } else {
        sqlite3_reset(g_cached_stmts[id]);
        sqlite3_clear_bindings(g_cached_stmts[id]);
    }
    return g_cached_stmts[id];
}

void db_close(sqlite3 *db)
{
    /* Only finalize the cached statements when we're closing the connection
       they belong to. Otherwise a legacy-import call that opens and closes an
       *unrelated* database (open_old_db) would needlessly wipe the cache
       prepared against the live app database. */
    if (db && db == g_cached_db) {
        cached_stmts_finalize();
    }
    if (db) sqlite3_close_v2(db);
}

/* ──── Schema Management ──────────────────────────────────────────────────── */

/* A failed step must not advance the in-memory version. Later scripts stamp
   their own version row, which would skip the failed step on the next launch. */
static bool migration_apply(sqlite3 *db, const char *sql, const char *label)
{
    char *err = NULL;
    int rc = sqlite3_exec(db, sql, NULL, NULL, &err);
    if (rc != SQLITE_OK) {
        log_error("%s: %s", label, err ? err : sqlite3_errmsg(db));
        if (err) sqlite3_free(err);
        return false;
    }
    return true;
}

int db_get_migration_version(sqlite3 *db)
{
    sqlite3_stmt *stmt = NULL;
    int version = 0;
    /* version is the PK, so each bump is a new row. Always take MAX. */
    int rc = sqlite3_prepare_v2(db, "SELECT MAX(version) FROM Migration", -1, &stmt, NULL);
    if (rc == SQLITE_OK && sqlite3_step(stmt) == SQLITE_ROW) {
        version = sqlite3_column_int(stmt, 0);
    }
    if (stmt) sqlite3_finalize(stmt);
    return version;
}

bool db_create_tables(sqlite3 *db)
{
    char *err = NULL;

    /* Create Migration table first */
    sqlite3_exec(db,
        "CREATE TABLE IF NOT EXISTS Migration (version INTEGER PRIMARY KEY)",
        NULL, NULL, &err);
    if (err) { sqlite3_free(err); err = NULL; }

    int ver = db_get_migration_version(db);

    if (ver < 1) {
        const char *schema =
            "BEGIN TRANSACTION;"

            "CREATE TABLE IF NOT EXISTS Products ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  name TEXT NOT NULL UNIQUE"
            ");"

            "CREATE TABLE IF NOT EXISTS Stages ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  product_id INTEGER NOT NULL,"
            "  name TEXT NOT NULL,"
            "  type TEXT NOT NULL CHECK(type IN ('assembly','test','inspection')),"
            "  stage_order INTEGER NOT NULL,"
            "  FOREIGN KEY (product_id) REFERENCES Products(id) ON DELETE CASCADE,"
            "  UNIQUE(product_id, name)"
            ");"

            "CREATE TABLE IF NOT EXISTS DefectCategories ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  name TEXT NOT NULL UNIQUE"
            ");"

            "CREATE TABLE IF NOT EXISTS Users ("
            "  initials TEXT PRIMARY KEY,"
            "  role TEXT NOT NULL CHECK(role IN ('Admin','Manager','Technician','Assembler'))"
            ");"

            "CREATE TABLE IF NOT EXISTS DefectStatuses ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  name TEXT NOT NULL UNIQUE"
            ");"

            "CREATE TABLE IF NOT EXISTS DefectEntries ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  product_id INTEGER,"
            "  custom_product TEXT,"
            "  stage_found_id INTEGER,"
            "  custom_stage_found TEXT,"
            "  suspected_stage_id INTEGER,"
            "  custom_suspected_stage TEXT,"
            "  suspected_category_id INTEGER,"
            "  custom_suspected_category TEXT,"
            "  severity TEXT NOT NULL CHECK(severity IN ('Minor','Major','Critical')),"
            "  serial_number TEXT,"
            "  batch_number TEXT,"
            "  initials TEXT NOT NULL,"
            "  created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,"
            "  status TEXT NOT NULL,"
            "  last_updated TIMESTAMP,"
            "  updated_by TEXT,"
            "  FOREIGN KEY (product_id) REFERENCES Products(id) ON DELETE SET NULL,"
            "  FOREIGN KEY (stage_found_id) REFERENCES Stages(id) ON DELETE SET NULL,"
            "  FOREIGN KEY (suspected_stage_id) REFERENCES Stages(id) ON DELETE SET NULL,"
            "  FOREIGN KEY (suspected_category_id) REFERENCES DefectCategories(id) ON DELETE SET NULL,"
            "  FOREIGN KEY (initials) REFERENCES Users(initials) ON DELETE SET NULL,"
            "  FOREIGN KEY (updated_by) REFERENCES Users(initials) ON DELETE SET NULL"
            ");"

            "CREATE TABLE IF NOT EXISTS AuditLog ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  defect_id INTEGER,"
            "  stage_id INTEGER,"
            "  action TEXT NOT NULL,"
            "  user TEXT NOT NULL,"
            "  timestamp TIMESTAMP DEFAULT CURRENT_TIMESTAMP,"
            "  details TEXT,"
            "  FOREIGN KEY (defect_id) REFERENCES DefectEntries(id) ON DELETE SET NULL,"
            "  FOREIGN KEY (stage_id) REFERENCES Stages(id) ON DELETE SET NULL,"
            "  FOREIGN KEY (user) REFERENCES Users(initials) ON DELETE SET NULL"
            ");"

            "CREATE TABLE IF NOT EXISTS Attachments ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  defect_id INTEGER NOT NULL,"
            "  file_path TEXT NOT NULL,"
            "  uploaded_by TEXT NOT NULL,"
            "  uploaded_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,"
            "  FOREIGN KEY (defect_id) REFERENCES DefectEntries(id) ON DELETE CASCADE,"
            "  FOREIGN KEY (uploaded_by) REFERENCES Users(initials) ON DELETE SET NULL"
            ");"

            "CREATE TABLE IF NOT EXISTS DefectUpdates ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  defect_id INTEGER NOT NULL,"
            "  comment TEXT NOT NULL,"
            "  user_initials TEXT NOT NULL,"
            "  timestamp TIMESTAMP DEFAULT CURRENT_TIMESTAMP,"
            "  FOREIGN KEY (defect_id) REFERENCES DefectEntries(id) ON DELETE CASCADE,"
            "  FOREIGN KEY (user_initials) REFERENCES Users(initials) ON DELETE SET NULL"
            ");"

            /* Indexes */
            "CREATE INDEX IF NOT EXISTS idx_de_product ON DefectEntries(product_id);"
            "CREATE INDEX IF NOT EXISTS idx_de_stage_found ON DefectEntries(stage_found_id);"
            "CREATE INDEX IF NOT EXISTS idx_de_suspected ON DefectEntries(suspected_stage_id);"
            "CREATE INDEX IF NOT EXISTS idx_de_category ON DefectEntries(suspected_category_id);"
            "CREATE INDEX IF NOT EXISTS idx_de_serial ON DefectEntries(serial_number);"
            "CREATE INDEX IF NOT EXISTS idx_de_created ON DefectEntries(created_at);"
            "CREATE INDEX IF NOT EXISTS idx_al_defect ON AuditLog(defect_id);"
            "CREATE INDEX IF NOT EXISTS idx_al_ts ON AuditLog(timestamp);"
            "CREATE INDEX IF NOT EXISTS idx_att_defect ON Attachments(defect_id);"
            "CREATE INDEX IF NOT EXISTS idx_du_defect ON DefectUpdates(defect_id);"

            "INSERT OR REPLACE INTO Migration (version) VALUES (1);"
            "COMMIT;";

        int rc = sqlite3_exec(db, schema, NULL, NULL, &err);
        if (rc != SQLITE_OK) {
            log_error("Migration v1 failed: %s", err ? err : "unknown");
            if (err) sqlite3_free(err);
            return false;
        }
        ver = 1;
    }

    /* Migrations 2-5 are no-ops (placeholder) */
    if (ver < 5) {
        sqlite3_exec(db, "INSERT OR REPLACE INTO Migration (version) VALUES (5)",
                     NULL, NULL, NULL);
        ver = 5;
    }

    if (ver < 6) {
        const char *m6 =
            "CREATE TABLE IF NOT EXISTS ProductionRecords ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  product_id INTEGER,"
            "  custom_product TEXT,"
            "  batch_number TEXT NOT NULL,"
            "  units_produced INTEGER NOT NULL,"
            "  production_date TIMESTAMP NOT NULL,"
            "  status TEXT DEFAULT 'Open',"
            "  FOREIGN KEY (product_id) REFERENCES Products(id) ON DELETE CASCADE"
            ");"
            "CREATE INDEX IF NOT EXISTS idx_pr_batch ON ProductionRecords(batch_number);"
            "CREATE INDEX IF NOT EXISTS idx_pr_product ON ProductionRecords(product_id);"
            "INSERT OR REPLACE INTO Migration (version) VALUES (6);";

        if (!migration_apply(db, m6, "Migration v6"))
            return false;
        ver = 6;
    }

    if (ver < 7) {
        if (!migration_apply(db,
                "INSERT OR REPLACE INTO Migration (version) VALUES (7)",
                "Migration v7"))
            return false;
        ver = 7;
    }

    if (ver < 8) {
        /* Split ALTER from version bump: duplicate-column must not block the bump. */
        sqlite3_exec(db, "ALTER TABLE Users ADD COLUMN password_hash TEXT;",
                     NULL, NULL, &err);
        if (err) { log_error("Migration v8 ALTER: %s", err); sqlite3_free(err); err = NULL; }
        if (!migration_apply(db,
                "INSERT OR REPLACE INTO Migration (version) VALUES (8)",
                "Migration v8"))
            return false;
        ver = 8;
    }

    if (ver < 9) {
        /* Performance indexes added in v9:
           - idx_du_timestamp: speeds up Comment Search ORDER BY timestamp DESC
           - idx_de_status: speeds up Manage filter and dashboard counts
           - idx_de_severity: speeds up severity aggregation
           These are CREATE INDEX IF NOT EXISTS so the migration is idempotent. */
        const char *m9 =
            "CREATE INDEX IF NOT EXISTS idx_du_timestamp ON DefectUpdates(timestamp);"
            "CREATE INDEX IF NOT EXISTS idx_de_status ON DefectEntries(status);"
            "CREATE INDEX IF NOT EXISTS idx_de_severity ON DefectEntries(severity);"
            "INSERT OR REPLACE INTO Migration (version) VALUES (9);";

        if (!migration_apply(db, m9, "Migration v9"))
            return false;
        ver = 9;
    }

    if (ver < 10) {
        /* v10: closed_at for honest MTTR/aging on status close (not last_updated).
           Split ALTER so a duplicate-column error cannot skip indexes / version bump. */
        sqlite3_exec(db, "ALTER TABLE DefectEntries ADD COLUMN closed_at TIMESTAMP;",
                     NULL, NULL, &err);
        if (err) { log_error("Migration v10 ALTER: %s", err); sqlite3_free(err); err = NULL; }
        const char *m10rest =
            "UPDATE DefectEntries SET closed_at = last_updated "
            "  WHERE status IN ('Resolved','Scrapped') "
            "  AND (closed_at IS NULL OR closed_at = '') "
            "  AND last_updated IS NOT NULL;"
            "CREATE INDEX IF NOT EXISTS idx_de_closed ON DefectEntries(closed_at);"
            "CREATE INDEX IF NOT EXISTS idx_de_batch ON DefectEntries(batch_number);"
            "INSERT OR REPLACE INTO Migration (version) VALUES (10);";
        if (!migration_apply(db, m10rest, "Migration v10"))
            return false;
        ver = 10;
    }

    if (ver < 11) {
        const char *m11 =
            "CREATE TABLE IF NOT EXISTS SerialCodes ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  serial_number TEXT NOT NULL,"
            "  code TEXT NOT NULL COLLATE NOCASE,"
            "  added_by TEXT,"
            "  added_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,"
            "  source_defect_id INTEGER,"
            "  FOREIGN KEY (source_defect_id) REFERENCES DefectEntries(id) ON DELETE SET NULL,"
            "  FOREIGN KEY (added_by) REFERENCES Users(initials) ON DELETE SET NULL,"
            "  UNIQUE(code)"
            ");"
            "CREATE INDEX IF NOT EXISTS idx_sc_serial ON SerialCodes(serial_number);"
            "INSERT OR REPLACE INTO Migration (version) VALUES (11);";
        if (!migration_apply(db, m11, "Migration v11"))
            return false;
        ver = 11;
    }

    if (ver < 12) {
        /* Collapse duplicate production rows (same run + product) before unique index. */
        if (!migration_apply(db,
            "DELETE FROM ProductionRecords WHERE id NOT IN ("
            "  SELECT MAX(id) FROM ProductionRecords "
            "  GROUP BY batch_number COLLATE NOCASE, IFNULL(product_id, 0),"
            "           IFNULL(custom_product, '') COLLATE NOCASE"
            ");",
            "Migration v12 dedupe"))
            return false;

        if (!migration_apply(db,
            "CREATE UNIQUE INDEX IF NOT EXISTS idx_pr_run_product "
            "ON ProductionRecords("
            "  batch_number COLLATE NOCASE,"
            "  IFNULL(product_id, 0),"
            "  IFNULL(custom_product, '') COLLATE NOCASE"
            ");",
            "Migration v12 unique"))
            return false;

        if (!migration_apply(db,
            "UPDATE DefectEntries SET "
            "  stage_found_id = CASE "
            "    WHEN suspected_stage_id IS NOT NULL AND suspected_stage_id != 0 "
            "    THEN suspected_stage_id ELSE stage_found_id END,"
            "  custom_stage_found = CASE "
            "    WHEN suspected_stage_id IS NULL OR suspected_stage_id = 0 "
            "    THEN custom_suspected_stage ELSE custom_stage_found END "
            "WHERE (stage_found_id IS NULL OR stage_found_id = 0) "
            "  AND (custom_stage_found IS NULL OR TRIM(custom_stage_found) = '') "
            "  AND ("
            "    (suspected_stage_id IS NOT NULL AND suspected_stage_id != 0) "
            "    OR (custom_suspected_stage IS NOT NULL AND TRIM(custom_suspected_stage) != '')"
            "  );"
            "INSERT OR REPLACE INTO Migration (version) VALUES (12);",
            "Migration v12 remap"))
            return false;
        ver = 12;
    }

    if (ver < 13) {
        const char *m13 =
            "CREATE TABLE IF NOT EXISTS CapaRecords ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  defect_id INTEGER NOT NULL,"
            "  d1_team TEXT,"
            "  d2_problem TEXT,"
            "  d3_containment TEXT,"
            "  d4_root_cause TEXT,"
            "  d5_corrective TEXT,"
            "  d6_implement TEXT,"
            "  d7_prevent TEXT,"
            "  d8_congratulate TEXT,"
            "  status TEXT DEFAULT 'Open',"
            "  owner TEXT,"
            "  created_at TIMESTAMP,"
            "  updated_at TIMESTAMP,"
            "  FOREIGN KEY (defect_id) REFERENCES DefectEntries(id) ON DELETE CASCADE"
            ");"
            "CREATE INDEX IF NOT EXISTS idx_capa_defect ON CapaRecords(defect_id);"
            "INSERT OR REPLACE INTO Migration (version) VALUES (13);";
        if (!migration_apply(db, m13, "Migration v13"))
            return false;
        ver = 13;
    }

    if (ver < 14) {
        const char *m14 =
            "ALTER TABLE DefectEntries ADD COLUMN component TEXT;"
            "CREATE TABLE IF NOT EXISTS Components ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  name TEXT NOT NULL,"
            "  name_key TEXT NOT NULL UNIQUE"
            ");"
            "CREATE INDEX IF NOT EXISTS idx_de_component ON DefectEntries(component);"
            "INSERT OR REPLACE INTO Migration (version) VALUES (14);";
        if (!migration_apply(db, m14, "Migration v14"))
            return false;
        ver = 14;
    }

    if (ver < 15) {
        const char *m15 =
            "ALTER TABLE DefectEntries ADD COLUMN part_number TEXT;"
            "CREATE TABLE IF NOT EXISTS PartNumbers ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  name TEXT NOT NULL,"
            "  name_key TEXT NOT NULL UNIQUE"
            ");"
            "CREATE INDEX IF NOT EXISTS idx_de_part_number ON DefectEntries(part_number);"
            "INSERT OR REPLACE INTO Migration (version) VALUES (15);";
        if (!migration_apply(db, m15, "Migration v15"))
            return false;
        ver = 15;
    }

    if (ver < 16) {
        const char *m16 =
            "CREATE TABLE IF NOT EXISTS DefectParts ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  defect_id INTEGER NOT NULL,"
            "  component TEXT,"
            "  part_number TEXT,"
            "  sort_order INTEGER NOT NULL DEFAULT 0,"
            "  FOREIGN KEY (defect_id) REFERENCES DefectEntries(id) ON DELETE CASCADE"
            ");"
            "CREATE INDEX IF NOT EXISTS idx_dp_defect ON DefectParts(defect_id);"
            "CREATE INDEX IF NOT EXISTS idx_dp_component ON DefectParts(component);"
            "INSERT INTO DefectParts (defect_id, component, part_number, sort_order) "
            "SELECT id, component, part_number, 0 FROM DefectEntries "
            "WHERE TRIM(COALESCE(component, '')) != '' "
            "   OR TRIM(COALESCE(part_number, '')) != '';"
            "INSERT OR REPLACE INTO Migration (version) VALUES (16);";
        if (!migration_apply(db, m16, "Migration v16"))
            return false;
        ver = 16;
    }

    log_debug("Database at migration version %d", ver);
    return true;
}

bool db_initialize_data(sqlite3 *db)
{
    sqlite3_exec(db, "BEGIN TRANSACTION", NULL, NULL, NULL);

    /* Default user */
    sqlite3_exec(db,
        "INSERT OR IGNORE INTO Users (initials, role) VALUES ('QCM', 'Admin')",
        NULL, NULL, NULL);

    /* Default statuses */
    for (int i = 0; i < DEFAULT_STATUS_COUNT; i++) {
        sqlite3_stmt *stmt;
        if (sqlite3_prepare_v2(db, "INSERT OR IGNORE INTO DefectStatuses (name) VALUES (?)",
                          -1, &stmt, NULL) == SQLITE_OK) {
            sqlite3_bind_text(stmt, 1, DEFAULT_STATUSES[i], -1, SQLITE_STATIC);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
    }

    /* Default categories */
    for (int i = 0; i < DEFAULT_CATEGORY_COUNT; i++) {
        sqlite3_stmt *stmt;
        if (sqlite3_prepare_v2(db, "INSERT OR IGNORE INTO DefectCategories (name) VALUES (?)",
                          -1, &stmt, NULL) == SQLITE_OK) {
            sqlite3_bind_text(stmt, 1, DEFAULT_CATEGORIES[i], -1, SQLITE_STATIC);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
    }

    sqlite3_exec(db, "COMMIT", NULL, NULL, NULL);
    return true;
}

bool db_clean_duplicate_stages(sqlite3 *db)
{
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db,
        "SELECT product_id, name, MIN(id) FROM Stages "
        "GROUP BY product_id, name HAVING COUNT(*) > 1",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;

    sqlite3_exec(db, "BEGIN TRANSACTION", NULL, NULL, NULL);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        int product_id = sqlite3_column_int(stmt, 0);
        const char *raw_name = (const char *)sqlite3_column_text(stmt, 1);
        int keep_id = sqlite3_column_int(stmt, 2);

        /* Copy name - the pointer from sqlite3_column_text is invalidated by
         * subsequent sqlite3_prepare_v2/step calls on the same connection */
        char name_buf[MAX_NAME_LEN];
        if (raw_name) strncpy(name_buf, raw_name, MAX_NAME_LEN - 1);
        else name_buf[0] = '\0';
        name_buf[MAX_NAME_LEN - 1] = '\0';
        const char *name = name_buf;

        sqlite3_stmt *upd = NULL;
        /* Update stage_found_id references */
        if (sqlite3_prepare_v2(db,
            "UPDATE DefectEntries SET stage_found_id = ? "
            "WHERE stage_found_id IN (SELECT id FROM Stages WHERE product_id = ? AND name = ? AND id != ?)",
            -1, &upd, NULL) == SQLITE_OK) {
            sqlite3_bind_int(upd, 1, keep_id);
            sqlite3_bind_int(upd, 2, product_id);
            sqlite3_bind_text(upd, 3, name, -1, SQLITE_STATIC);
            sqlite3_bind_int(upd, 4, keep_id);
            sqlite3_step(upd);
            sqlite3_finalize(upd);
        }

        /* Update suspected_stage_id references */
        if (sqlite3_prepare_v2(db,
            "UPDATE DefectEntries SET suspected_stage_id = ? "
            "WHERE suspected_stage_id IN (SELECT id FROM Stages WHERE product_id = ? AND name = ? AND id != ?)",
            -1, &upd, NULL) == SQLITE_OK) {
            sqlite3_bind_int(upd, 1, keep_id);
            sqlite3_bind_int(upd, 2, product_id);
            sqlite3_bind_text(upd, 3, name, -1, SQLITE_STATIC);
            sqlite3_bind_int(upd, 4, keep_id);
            sqlite3_step(upd);
            sqlite3_finalize(upd);
        }

        /* Delete duplicates */
        if (sqlite3_prepare_v2(db,
            "DELETE FROM Stages WHERE product_id = ? AND name = ? AND id != ?",
            -1, &upd, NULL) == SQLITE_OK) {
            sqlite3_bind_int(upd, 1, product_id);
            sqlite3_bind_text(upd, 2, name, -1, SQLITE_STATIC);
            sqlite3_bind_int(upd, 3, keep_id);
            sqlite3_step(upd);
            sqlite3_finalize(upd);
        }
    }
    sqlite3_finalize(stmt);
    sqlite3_exec(db, "COMMIT", NULL, NULL, NULL);
    return true;
}

/* ──── User Operations ────────────────────────────────────────────────────── */

bool db_get_user_role(sqlite3 *db, const char *initials, char *role_out, int role_len)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "SELECT role FROM Users WHERE initials = ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, initials, -1, SQLITE_STATIC);
    bool found = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        str_copy(role_out, (const char *)sqlite3_column_text(stmt, 0), role_len);
        found = true;
    }
    sqlite3_finalize(stmt);
    return found;
}

bool db_resolve_user_initials(sqlite3 *db, const char *initials, char *out, int out_len)
{
    if (!db || !initials || !initials[0] || !out || out_len <= 0) return false;
    out[0] = '\0';
    sqlite3_stmt *stmt;
    /* COLLATE NOCASE: floor sheets often mix case; FK still needs exact Users row. */
    int rc = sqlite3_prepare_v2(db,
        "SELECT initials FROM Users WHERE initials = ? COLLATE NOCASE LIMIT 1",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, initials, -1, SQLITE_STATIC);
    bool found = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *canon = (const char *)sqlite3_column_text(stmt, 0);
        str_copy(out, canon ? canon : "", out_len);
        found = out[0] != '\0';
    }
    sqlite3_finalize(stmt);
    return found;
}

bool db_create_user(sqlite3 *db, const char *initials, const char *role)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "INSERT OR IGNORE INTO Users (initials, role) VALUES (?, ?)",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, initials, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, role, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool db_update_user_role(sqlite3 *db, const char *initials, const char *new_role)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "UPDATE Users SET role = ? WHERE initials = ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, new_role, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, initials, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool db_delete_user(sqlite3 *db, const char *initials)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "DELETE FROM Users WHERE initials = ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, initials, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool db_fetch_users(sqlite3 *db, void (*callback)(const char *, const char *, void *), void *ctx)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "SELECT initials, role FROM Users ORDER BY initials", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *ini = (const char *)sqlite3_column_text(stmt, 0);
        const char *role = (const char *)sqlite3_column_text(stmt, 1);
        if (ini) callback(ini, role ? role : "", ctx);
    }
    sqlite3_finalize(stmt);
    return true;
}

/* ──── Password Operations ────────────────────────────────────────────────── */

bool db_user_has_password(sqlite3 *db, const char *initials)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "SELECT password_hash FROM Users WHERE initials = ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, initials, -1, SQLITE_STATIC);
    bool has_pw = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *hash = (const char *)sqlite3_column_text(stmt, 0);
        has_pw = (hash && hash[0] != '\0');
    }
    sqlite3_finalize(stmt);
    return has_pw;
}

bool db_set_password(sqlite3 *db, const char *initials, const char *password)
{
    char hash[MAX_HASH_LEN];
    if (!hash_password(password, initials, hash, sizeof(hash))) return false;

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "UPDATE Users SET password_hash = ? WHERE initials = ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, hash, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, initials, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool db_clear_password(sqlite3 *db, const char *initials)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "UPDATE Users SET password_hash = NULL WHERE initials = ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, initials, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool db_verify_password(sqlite3 *db, const char *initials, const char *password)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "SELECT password_hash FROM Users WHERE initials = ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, initials, -1, SQLITE_STATIC);

    bool ok = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *stored_hash = (const char *)sqlite3_column_text(stmt, 0);
        if (!stored_hash || stored_hash[0] == '\0') {
            ok = true;  /* No password set - allow login */
        } else {
            char computed[MAX_HASH_LEN];
            if (hash_password(password, initials, computed, sizeof(computed))) {
                ok = (strcmp(stored_hash, computed) == 0);
            }
        }
    }
    sqlite3_finalize(stmt);
    return ok;
}

/* ──── Product Operations ─────────────────────────────────────────────────── */

StringList *db_fetch_products(sqlite3 *db)
{
    StringList *list = string_list_create(32);
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "SELECT name FROM Products ORDER BY name", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return list;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        string_list_add(list, (const char *)sqlite3_column_text(stmt, 0));
    }
    sqlite3_finalize(stmt);
    return list;
}

StringList *db_fetch_custom_product_names(sqlite3 *db)
{
    StringList *list = string_list_create(16);
    sqlite3_stmt *stmt;
    if (!db || !list) return list;
    if (sqlite3_prepare_v2(db,
            "SELECT DISTINCT TRIM(custom_product) "
            "FROM DefectEntries "
            "WHERE (product_id IS NULL OR product_id = 0) "
            "AND custom_product IS NOT NULL "
            "AND TRIM(custom_product) != '' "
            "AND TRIM(custom_product) COLLATE NOCASE != 'Other' "
            "AND TRIM(custom_product) COLLATE NOCASE != 'All' "
            "ORDER BY 1 COLLATE NOCASE",
            -1, &stmt, NULL) != SQLITE_OK)
        return list;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *name = (const char *)sqlite3_column_text(stmt, 0);
        if (name && name[0])
            string_list_add(list, name);
    }
    sqlite3_finalize(stmt);
    return list;
}

StringList *db_fetch_custom_category_names(sqlite3 *db)
{
    StringList *list = string_list_create(16);
    sqlite3_stmt *stmt;
    if (!db || !list) return list;
    if (sqlite3_prepare_v2(db,
            "SELECT DISTINCT TRIM(custom_suspected_category) "
            "FROM DefectEntries "
            "WHERE (suspected_category_id IS NULL OR suspected_category_id = 0) "
            "AND custom_suspected_category IS NOT NULL "
            "AND TRIM(custom_suspected_category) != '' "
            "AND TRIM(custom_suspected_category) COLLATE NOCASE != 'Other' "
            "AND TRIM(custom_suspected_category) COLLATE NOCASE != 'All' "
            "ORDER BY 1 COLLATE NOCASE",
            -1, &stmt, NULL) != SQLITE_OK)
        return list;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *name = (const char *)sqlite3_column_text(stmt, 0);
        if (name && name[0])
            string_list_add(list, name);
    }
    sqlite3_finalize(stmt);
    return list;
}

int db_get_product_id(sqlite3 *db, const char *name)
{
    sqlite3_stmt *stmt;
    int id = -1;
    int rc = sqlite3_prepare_v2(db, "SELECT id FROM Products WHERE name = ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return -1;
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
    if (sqlite3_step(stmt) == SQLITE_ROW) id = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return id;
}

bool db_add_product(sqlite3 *db, const char *name)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "INSERT OR IGNORE INTO Products (name) VALUES (?)", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE && sqlite3_changes(db) > 0;
}

/* Usage count = defects + stages + production records that reference this
   product. Callers refuse to delete if > 0 to preserve referential history. */
int db_get_product_usage_count(sqlite3 *db, int product_id)
{
    int total = 0;
    sqlite3_stmt *stmt;
    const char *sql =
        "SELECT "
        "  (SELECT COUNT(*) FROM DefectEntries WHERE product_id = ?1) + "
        "  (SELECT COUNT(*) FROM Stages WHERE product_id = ?1) + "
        "  (SELECT COUNT(*) FROM ProductionRecords WHERE product_id = ?1)";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(stmt, 1, product_id);
    if (sqlite3_step(stmt) == SQLITE_ROW) total = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return total;
}

bool db_rename_product(sqlite3 *db, int product_id, const char *new_name)
{
    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(db,
        "UPDATE Products SET name = ? WHERE id = ?", -1, &stmt, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_text(stmt, 1, new_name, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 2, product_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE && sqlite3_changes(db) > 0;
}

bool db_delete_product(sqlite3 *db, int product_id)
{
    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(db,
        "DELETE FROM Products WHERE id = ?", -1, &stmt, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_int(stmt, 1, product_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE && sqlite3_changes(db) > 0;
}

/* ──── Category Operations ────────────────────────────────────────────────── */

StringList *db_fetch_categories(sqlite3 *db)
{
    StringList *list = string_list_create(32);
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, "SELECT name FROM DefectCategories ORDER BY name",
                       -1, &stmt, NULL);
    if (rc != SQLITE_OK) return list;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        string_list_add(list, (const char *)sqlite3_column_text(stmt, 0));
    }
    sqlite3_finalize(stmt);
    return list;
}

int db_get_category_id(sqlite3 *db, const char *name)
{
    sqlite3_stmt *stmt;
    int id = -1;
    int rc = sqlite3_prepare_v2(db, "SELECT id FROM DefectCategories WHERE name = ?",
                       -1, &stmt, NULL);
    if (rc != SQLITE_OK) return -1;
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
    if (sqlite3_step(stmt) == SQLITE_ROW) id = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return id;
}

bool db_add_category(sqlite3 *db, const char *name)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "INSERT OR IGNORE INTO DefectCategories (name) VALUES (?)", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE && sqlite3_changes(db) > 0;
}

int db_get_category_usage_count(sqlite3 *db, int category_id)
{
    int total = 0;
    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(db,
        "SELECT COUNT(*) FROM DefectEntries WHERE suspected_category_id = ?",
        -1, &stmt, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(stmt, 1, category_id);
    if (sqlite3_step(stmt) == SQLITE_ROW) total = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return total;
}

bool db_rename_category(sqlite3 *db, int category_id, const char *new_name)
{
    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(db,
        "UPDATE DefectCategories SET name = ? WHERE id = ?",
        -1, &stmt, NULL) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, new_name, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 2, category_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE && sqlite3_changes(db) > 0;
}

bool db_delete_category(sqlite3 *db, int category_id)
{
    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(db,
        "DELETE FROM DefectCategories WHERE id = ?",
        -1, &stmt, NULL) != SQLITE_OK) return false;
    sqlite3_bind_int(stmt, 1, category_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE && sqlite3_changes(db) > 0;
}

/* ──── Status Operations ──────────────────────────────────────────────────── */

StringList *db_fetch_statuses(sqlite3 *db)
{
    StringList *list = string_list_create(16);
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, "SELECT name FROM DefectStatuses ORDER BY name",
                       -1, &stmt, NULL);
    if (rc != SQLITE_OK) return list;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        string_list_add(list, (const char *)sqlite3_column_text(stmt, 0));
    }
    sqlite3_finalize(stmt);
    return list;
}

bool db_add_status(sqlite3 *db, const char *name)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "INSERT OR IGNORE INTO DefectStatuses (name) VALUES (?)", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool db_status_is_builtin(const char *name)
{
    if (!name || !*name) return false;
    for (int i = 0; i < DEFAULT_STATUS_COUNT; i++) {
        if (_stricmp(name, DEFAULT_STATUSES[i]) == 0)
            return true;
    }
    return false;
}

int db_get_status_usage_count(sqlite3 *db, const char *name)
{
    if (!db || !name) return -1;
    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(db,
        "SELECT COUNT(*) FROM DefectEntries WHERE status = ? COLLATE NOCASE",
        -1, &stmt, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
    int n = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW)
        n = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return n;
}

bool db_rename_status(sqlite3 *db, const char *old_name, const char *new_name)
{
    if (!db || !old_name || !new_name || !*old_name || !*new_name) return false;
    if (db_status_is_builtin(old_name)) return false;
    if (_stricmp(old_name, new_name) == 0) return true;

    sqlite3_stmt *chk;
    if (sqlite3_prepare_v2(db,
        "SELECT 1 FROM DefectStatuses WHERE name = ? COLLATE NOCASE LIMIT 1",
        -1, &chk, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_text(chk, 1, new_name, -1, SQLITE_STATIC);
    bool taken = (sqlite3_step(chk) == SQLITE_ROW);
    sqlite3_finalize(chk);
    if (taken) return false;

    sqlite3_exec(db, "BEGIN", NULL, NULL, NULL);
    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(db,
        "UPDATE DefectStatuses SET name = ? WHERE name = ? COLLATE NOCASE",
        -1, &stmt, NULL) != SQLITE_OK) {
        sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
        return false;
    }
    sqlite3_bind_text(stmt, 1, new_name, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, old_name, -1, SQLITE_STATIC);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE || sqlite3_changes(db) <= 0) {
        sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
        return false;
    }
    if (sqlite3_prepare_v2(db,
        "UPDATE DefectEntries SET status = ? WHERE status = ? COLLATE NOCASE",
        -1, &stmt, NULL) != SQLITE_OK) {
        sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
        return false;
    }
    sqlite3_bind_text(stmt, 1, new_name, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, old_name, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
        return false;
    }
    sqlite3_exec(db, "COMMIT", NULL, NULL, NULL);
    return true;
}

bool db_delete_status(sqlite3 *db, const char *name)
{
    if (!db || !name || !*name) return false;
    if (db_status_is_builtin(name)) return false;
    if (db_get_status_usage_count(db, name) != 0) return false;

    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(db,
        "DELETE FROM DefectStatuses WHERE name = ? COLLATE NOCASE",
        -1, &stmt, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE && sqlite3_changes(db) > 0;
}

int db_remap_blank_stage_found(sqlite3 *db)
{
    if (!db) return 0;
    char *err = NULL;
    int rc = sqlite3_exec(db,
        "UPDATE DefectEntries SET "
        "  stage_found_id = CASE "
        "    WHEN suspected_stage_id IS NOT NULL AND suspected_stage_id != 0 "
        "    THEN suspected_stage_id ELSE stage_found_id END,"
        "  custom_stage_found = CASE "
        "    WHEN suspected_stage_id IS NULL OR suspected_stage_id = 0 "
        "    THEN custom_suspected_stage ELSE custom_stage_found END "
        "WHERE (stage_found_id IS NULL OR stage_found_id = 0) "
        "  AND (custom_stage_found IS NULL OR TRIM(custom_stage_found) = '') "
        "  AND ("
        "    (suspected_stage_id IS NOT NULL AND suspected_stage_id != 0) "
        "    OR (custom_suspected_stage IS NOT NULL AND TRIM(custom_suspected_stage) != '')"
        "  );",
        NULL, NULL, &err);
    if (rc != SQLITE_OK) {
        log_error("db_remap_blank_stage_found: %s", err ? err : "unknown");
        if (err) sqlite3_free(err);
        return 0;
    }
    return sqlite3_changes(db);
}

/* ──── Stage Operations ───────────────────────────────────────────────────── */

StringList *db_fetch_stages(sqlite3 *db, const char *product_name)
{
    StringList *list = string_list_create(16);
    int pid = db_get_product_id(db, product_name);
    if (pid < 0) return list;
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "SELECT name FROM Stages WHERE product_id = ? ORDER BY stage_order",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) return list;
    sqlite3_bind_int(stmt, 1, pid);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        string_list_add(list, (const char *)sqlite3_column_text(stmt, 0));
    }
    sqlite3_finalize(stmt);
    return list;
}

int db_get_stage_id(sqlite3 *db, const char *name, int product_id)
{
    sqlite3_stmt *stmt;
    int id = -1;
    int rc = sqlite3_prepare_v2(db,
        "SELECT id FROM Stages WHERE name = ? AND product_id = ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return -1;
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 2, product_id);
    if (sqlite3_step(stmt) == SQLITE_ROW) id = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return id;
}

bool db_add_stage(sqlite3 *db, int product_id, const char *name, const char *type, int order)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "INSERT INTO Stages (product_id, name, type, stage_order) VALUES (?, ?, ?, ?)",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_int(stmt, 1, product_id);
    sqlite3_bind_text(stmt, 2, name, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 3, type, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 4, order);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool db_delete_stage(sqlite3 *db, int stage_id)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, "DELETE FROM Stages WHERE id = ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_int(stmt, 1, stage_id);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool db_rename_stage(sqlite3 *db, int stage_id, const char *new_name)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, "UPDATE Stages SET name = ? WHERE id = ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, new_name, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 2, stage_id);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool db_swap_stage_order(sqlite3 *db, int stage_id_a, int order_a, int stage_id_b, int order_b)
{
    sqlite3_exec(db, "BEGIN TRANSACTION", NULL, NULL, NULL);
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, "UPDATE Stages SET stage_order = ? WHERE id = ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) { sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL); return false; }
    sqlite3_bind_int(stmt, 1, order_b);
    sqlite3_bind_int(stmt, 2, stage_id_a);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) { sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL); return false; }

    rc = sqlite3_prepare_v2(db, "UPDATE Stages SET stage_order = ? WHERE id = ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) { sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL); return false; }
    sqlite3_bind_int(stmt, 1, order_a);
    sqlite3_bind_int(stmt, 2, stage_id_b);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) { sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL); return false; }

    sqlite3_exec(db, "COMMIT", NULL, NULL, NULL);
    return true;
}

bool db_shift_stages_up(sqlite3 *db, int product_id, int from_order)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "UPDATE Stages SET stage_order = stage_order - 1 "
        "WHERE product_id = ? AND stage_order > ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_int(stmt, 1, product_id);
    sqlite3_bind_int(stmt, 2, from_order);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool db_shift_stages_down(sqlite3 *db, int product_id, int from_order)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "UPDATE Stages SET stage_order = stage_order + 1 "
        "WHERE product_id = ? AND stage_order >= ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_int(stmt, 1, product_id);
    sqlite3_bind_int(stmt, 2, from_order);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

int db_get_max_stage_order(sqlite3 *db, int product_id)
{
    sqlite3_stmt *stmt;
    int max_order = 0;
    int rc = sqlite3_prepare_v2(db,
        "SELECT MAX(stage_order) FROM Stages WHERE product_id = ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return 0;
    sqlite3_bind_int(stmt, 1, product_id);
    if (sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_type(stmt, 0) != SQLITE_NULL)
        max_order = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return max_order;
}

bool db_stage_name_exists(sqlite3 *db, int product_id, const char *name)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "SELECT 1 FROM Stages WHERE product_id = ? AND name = ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_int(stmt, 1, product_id);
    sqlite3_bind_text(stmt, 2, name, -1, SQLITE_STATIC);
    bool exists = (sqlite3_step(stmt) == SQLITE_ROW);
    sqlite3_finalize(stmt);
    return exists;
}

bool db_stage_order_exists(sqlite3 *db, int product_id, int order, char *existing_name, int name_len)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "SELECT name FROM Stages WHERE product_id = ? AND stage_order = ?",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_int(stmt, 1, product_id);
    sqlite3_bind_int(stmt, 2, order);
    bool exists = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        exists = true;
        if (existing_name)
            str_copy(existing_name, (const char *)sqlite3_column_text(stmt, 0), name_len);
    }
    sqlite3_finalize(stmt);
    return exists;
}

int db_get_stage_usage_count(sqlite3 *db, int stage_id)
{
    sqlite3_stmt *stmt;
    int count = 0;
    int rc = sqlite3_prepare_v2(db,
        "SELECT COUNT(*) FROM DefectEntries WHERE stage_found_id = ? OR suspected_stage_id = ?",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) return 0;
    sqlite3_bind_int(stmt, 1, stage_id);
    sqlite3_bind_int(stmt, 2, stage_id);
    if (sqlite3_step(stmt) == SQLITE_ROW) count = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return count;
}

/* ──── Defect Operations ──────────────────────────────────────────────────── */

static int text_has_token(const char *s)
{
    if (!s) return 0;
    while (*s == ' ' || *s == '\t') s++;
    return *s != '\0';
}

static int defect_part_count(sqlite3 *db, int defect_id)
{
    sqlite3_stmt *stmt = NULL;
    int n = -1;
    if (!db || defect_id <= 0) return -1;
    if (sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM DefectParts WHERE defect_id = ?",
                           -1, &stmt, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int(stmt, 1, defect_id);
    if (sqlite3_step(stmt) == SQLITE_ROW)
        n = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return n;
}

/* Keep a one-row list in step with the denormalized columns.
   Zero rows: insert the pair when either side has text.
   One row: rewrite it, or delete it when both sides are blank.
   Two or more rows: leave the list alone. The columns stay the first pair. */
static void db_sync_columns_to_parts(sqlite3 *db, int defect_id,
                                     const char *comp, const char *part)
{
    sqlite3_stmt *stmt = NULL;
    int n;
    if (!db || defect_id <= 0) return;
    n = defect_part_count(db, defect_id);
    if (n < 0 || n >= 2) return;
    if (!text_has_token(comp) && !text_has_token(part)) {
        if (n == 1 &&
            sqlite3_prepare_v2(db, "DELETE FROM DefectParts WHERE defect_id = ?",
                               -1, &stmt, NULL) == SQLITE_OK) {
            sqlite3_bind_int(stmt, 1, defect_id);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
        return;
    }
    if (n == 0) {
        if (sqlite3_prepare_v2(db,
                "INSERT INTO DefectParts (defect_id, component, part_number, sort_order) "
                "VALUES (?, ?, ?, 0)",
                -1, &stmt, NULL) == SQLITE_OK) {
            sqlite3_bind_int(stmt, 1, defect_id);
            sqlite3_bind_text(stmt, 2, comp ? comp : "", -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 3, part ? part : "", -1, SQLITE_TRANSIENT);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
        return;
    }
    if (sqlite3_prepare_v2(db,
            "UPDATE DefectParts SET component = ?, part_number = ? WHERE defect_id = ?",
            -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, comp ? comp : "", -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, part ? part : "", -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 3, defect_id);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }
}

int db_insert_defect(sqlite3 *db, const DefectEntry *e)
{
    sqlite3_stmt *stmt = cached_stmt(db, CSTMT_INSERT_DEFECT,
        "INSERT INTO DefectEntries "
        "(product_id, custom_product, stage_found_id, custom_stage_found, "
        " suspected_stage_id, custom_suspected_stage, suspected_category_id, "
        " custom_suspected_category, severity, serial_number, batch_number, "
        " initials, created_at, status, last_updated, updated_by, component, "
        " part_number) "
        "VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)");
    if (!stmt) return -1;

    if (e->product_id > 0) sqlite3_bind_int(stmt, 1, e->product_id);
    else sqlite3_bind_null(stmt, 1);
    sqlite3_bind_text(stmt, 2, e->custom_product, -1, SQLITE_STATIC);
    if (e->stage_found_id > 0) sqlite3_bind_int(stmt, 3, e->stage_found_id);
    else sqlite3_bind_null(stmt, 3);
    sqlite3_bind_text(stmt, 4, e->custom_stage_found, -1, SQLITE_STATIC);
    if (e->suspected_stage_id > 0) sqlite3_bind_int(stmt, 5, e->suspected_stage_id);
    else sqlite3_bind_null(stmt, 5);
    sqlite3_bind_text(stmt, 6, e->custom_suspected_stage, -1, SQLITE_STATIC);
    if (e->suspected_category_id > 0) sqlite3_bind_int(stmt, 7, e->suspected_category_id);
    else sqlite3_bind_null(stmt, 7);
    sqlite3_bind_text(stmt, 8, e->custom_suspected_category, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 9, e->severity, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 10, e->serial_number, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 11, e->run_number, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 12, e->initials, -1, SQLITE_STATIC);
    /* Always write created_at in local wall time (same clock as last_updated).
       SQLite DEFAULT CURRENT_TIMESTAMP is UTC and would skew aging/MTTR. */
    {
        char created_buf[64];
        const char *created = (e->created_at[0] != '\0') ? e->created_at : NULL;
        if (!created) {
            get_current_timestamp(created_buf, sizeof(created_buf));
            created = created_buf;
        }
        sqlite3_bind_text(stmt, 13, created, -1, SQLITE_TRANSIENT);
    }
    sqlite3_bind_text(stmt, 14, e->status, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 15, e->last_updated, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 16, e->updated_by, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 17, e->component, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 18, e->part_number, -1, SQLITE_STATIC);

    int rc = sqlite3_step(stmt);
    /* NOTE: do NOT finalize — cached_stmt() owns the handle. */
    if (rc != SQLITE_DONE) return -1;
    int new_id = (int)sqlite3_last_insert_rowid(db);
    /* Stamp closed_at when logging already-closed defects (imports / quick close). */
    if (new_id > 0 && status_is_closed(e->status)) {
        sqlite3_stmt *cstmt = NULL;
        if (sqlite3_prepare_v2(db,
                "UPDATE DefectEntries SET closed_at = COALESCE(?, last_updated) WHERE id = ?",
                -1, &cstmt, NULL) == SQLITE_OK) {
            const char *cts = (e->closed_at[0] != '\0') ? e->closed_at
                             : (e->last_updated[0] != '\0') ? e->last_updated : NULL;
            if (cts) sqlite3_bind_text(cstmt, 1, cts, -1, SQLITE_STATIC);
            else sqlite3_bind_null(cstmt, 1);
            sqlite3_bind_int(cstmt, 2, new_id);
            sqlite3_step(cstmt);
            sqlite3_finalize(cstmt);
        }
    }
    if (new_id > 0)
        db_sync_columns_to_parts(db, new_id, e->component, e->part_number);
    return new_id;
}

bool db_update_defect(sqlite3 *db, int defect_id, const DefectEntry *e)
{
    sqlite3_stmt *stmt;
    /* closed_at: set on first close, clear if reopened, leave alone if already closed */
    const char *sql = status_is_closed(e->status)
        ? "UPDATE DefectEntries SET "
          "product_id=?, custom_product=?, stage_found_id=?, custom_stage_found=?, "
          "suspected_stage_id=?, custom_suspected_stage=?, suspected_category_id=?, "
          "custom_suspected_category=?, severity=?, serial_number=?, batch_number=?, "
          "status=?, last_updated=?, updated_by=?, component=?, part_number=?, "
          "created_at=COALESCE(NULLIF(?, ''), created_at), "
          "closed_at=COALESCE(closed_at, ?) WHERE id=?"
        : "UPDATE DefectEntries SET "
          "product_id=?, custom_product=?, stage_found_id=?, custom_stage_found=?, "
          "suspected_stage_id=?, custom_suspected_stage=?, suspected_category_id=?, "
          "custom_suspected_category=?, severity=?, serial_number=?, batch_number=?, "
          "status=?, last_updated=?, updated_by=?, component=?, part_number=?, "
          "created_at=COALESCE(NULLIF(?, ''), created_at), closed_at=NULL WHERE id=?";

    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;

    if (e->product_id > 0) sqlite3_bind_int(stmt, 1, e->product_id);
    else sqlite3_bind_null(stmt, 1);
    sqlite3_bind_text(stmt, 2, e->custom_product, -1, SQLITE_STATIC);
    if (e->stage_found_id > 0) sqlite3_bind_int(stmt, 3, e->stage_found_id);
    else sqlite3_bind_null(stmt, 3);
    sqlite3_bind_text(stmt, 4, e->custom_stage_found, -1, SQLITE_STATIC);
    if (e->suspected_stage_id > 0) sqlite3_bind_int(stmt, 5, e->suspected_stage_id);
    else sqlite3_bind_null(stmt, 5);
    sqlite3_bind_text(stmt, 6, e->custom_suspected_stage, -1, SQLITE_STATIC);
    if (e->suspected_category_id > 0) sqlite3_bind_int(stmt, 7, e->suspected_category_id);
    else sqlite3_bind_null(stmt, 7);
    sqlite3_bind_text(stmt, 8, e->custom_suspected_category, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 9, e->severity, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 10, e->serial_number, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 11, e->run_number, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 12, e->status, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 13, e->last_updated, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 14, e->updated_by, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 15, e->component, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 16, e->part_number, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 17, e->created_at, -1, SQLITE_STATIC);
    if (status_is_closed(e->status)) {
        const char *close_ts = (e->closed_at[0] != '\0') ? e->closed_at : e->last_updated;
        sqlite3_bind_text(stmt, 18, close_ts, -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 19, defect_id);
    } else {
        sqlite3_bind_int(stmt, 18, defect_id);
    }

    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc == SQLITE_DONE)
        db_sync_columns_to_parts(db, defect_id, e->component, e->part_number);
    return rc == SQLITE_DONE;
}

bool db_update_defect_status_ex(sqlite3 *db, int defect_id, const char *status,
                                const char *updated_by, const char *closed_at_exact)
{
    char ts[64];
    get_current_timestamp(ts, sizeof(ts));
    bool closed = status_is_closed(status);
    bool exact = closed && closed_at_exact && closed_at_exact[0] != '\0';
    /* Terminal statuses stamp closed_at once; reopening clears it.
       An explicit close time restores the original stamp (undo / redo). */
    const char *sql = exact
        ? "UPDATE DefectEntries SET status=?, last_updated=?, updated_by=?,"
          " closed_at=? WHERE id=?"
        : closed
        ? "UPDATE DefectEntries SET status=?, last_updated=?, updated_by=?,"
          " closed_at=COALESCE(closed_at, ?) WHERE id=?"
        : "UPDATE DefectEntries SET status=?, last_updated=?, updated_by=?,"
          " closed_at=NULL WHERE id=?";

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_text(stmt, 1, status, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, ts, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, updated_by ? updated_by : "", -1, SQLITE_STATIC);
    int rc;
    if (closed) {
        sqlite3_bind_text(stmt, 4, exact ? closed_at_exact : ts, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 5, defect_id);
    } else {
        sqlite3_bind_int(stmt, 4, defect_id);
    }
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool db_update_defect_status(sqlite3 *db, int defect_id, const char *status, const char *updated_by)
{
    return db_update_defect_status_ex(db, defect_id, status, updated_by, NULL);
}

void db_copy_closed_at(sqlite3 *db, int defect_id, char *out, int out_len)
{
    if (out && out_len > 0) out[0] = '\0';
    if (!db || !out || out_len <= 0 || defect_id <= 0) return;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, "SELECT closed_at FROM DefectEntries WHERE id = ?",
                           -1, &stmt, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int(stmt, 1, defect_id);
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *val = (const char *)sqlite3_column_text(stmt, 0);
        str_copy(out, val ? val : "", out_len);
    }
    sqlite3_finalize(stmt);
}

int db_count_open_for_serial(sqlite3 *db, const char *serial)
{
    if (!db || !serial || !*serial) return 0;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "SELECT COUNT(*) FROM DefectEntries "
            "WHERE serial_number = ? COLLATE NOCASE "
            "AND IFNULL(status, '') COLLATE NOCASE NOT IN ('Resolved', 'Scrapped')",
            -1, &stmt, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_text(stmt, 1, serial, -1, SQLITE_STATIC);
    int n = -1;
    if (sqlite3_step(stmt) == SQLITE_ROW)
        n = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return n;
}

bool db_import_row_exists(sqlite3 *db, const char *serial, const char *created_ts,
                          const char *comment)
{
    if (!db || !serial || !*serial || !created_ts || !*created_ts) return false;
    char day[16];
    snprintf(day, sizeof(day), "%.10s", created_ts);
    const char *cmt = comment ? comment : "";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "SELECT 1 FROM DefectEntries de "
            "WHERE de.serial_number = ? COLLATE NOCASE "
            "AND substr(de.created_at, 1, 10) = ? "
            "AND ("
            "  (? != '' AND EXISTS (SELECT 1 FROM DefectUpdates du "
            "     WHERE du.defect_id = de.id AND du.comment = ?)) "
            "  OR (? = '' AND NOT EXISTS (SELECT 1 FROM DefectUpdates du "
            "     WHERE du.defect_id = de.id AND TRIM(IFNULL(du.comment, '')) != ''))"
            ") LIMIT 1",
            -1, &stmt, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_text(stmt, 1, serial, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, day, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, cmt, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, cmt, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, cmt, -1, SQLITE_TRANSIENT);
    bool found = (sqlite3_step(stmt) == SQLITE_ROW);
    sqlite3_finalize(stmt);
    return found;
}

static int repeat_push(RepeatSerialRow **arr, int *count, int *cap,
                       const char *kind, const char *serial, const char *category,
                       int n, const char *first_at, const char *last_at)
{
    if (*count >= *cap) {
        int ncap = (*cap) * 2;
        RepeatSerialRow *tmp = (RepeatSerialRow *)realloc(*arr, (size_t)ncap * sizeof(RepeatSerialRow));
        if (!tmp) return -1;
        *arr = tmp;
        *cap = ncap;
    }
    RepeatSerialRow *row = &(*arr)[*count];
    memset(row, 0, sizeof(*row));
    str_copy(row->kind, kind, sizeof(row->kind));
    str_copy(row->serial_number, serial ? serial : "", sizeof(row->serial_number));
    str_copy(row->category, category ? category : "", sizeof(row->category));
    row->count = n;
    str_copy(row->first_at, first_at ? first_at : "", sizeof(row->first_at));
    str_copy(row->last_at, last_at ? last_at : "", sizeof(row->last_at));
    (*count)++;
    return 0;
}

int db_fetch_repeat_serials(sqlite3 *db, RepeatSerialRow **rows_out)
{
    if (rows_out) *rows_out = NULL;
    if (!db || !rows_out) return 0;
    int count = 0, cap = 32;
    RepeatSerialRow *arr = (RepeatSerialRow *)calloc((size_t)cap, sizeof(RepeatSerialRow));
    if (!arr) return 0;

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "SELECT serial_number, COUNT(*), MIN(created_at), MAX(created_at) "
            "FROM DefectEntries "
            "WHERE serial_number IS NOT NULL AND TRIM(serial_number) != '' "
            "AND IFNULL(status, '') COLLATE NOCASE NOT IN ('Resolved', 'Scrapped') "
            "GROUP BY serial_number COLLATE NOCASE "
            "HAVING COUNT(*) > 1 "
            "ORDER BY COUNT(*) DESC, serial_number COLLATE NOCASE",
            -1, &stmt, NULL) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            const char *serial = (const char *)sqlite3_column_text(stmt, 0);
            const char *first_at = (const char *)sqlite3_column_text(stmt, 2);
            const char *last_at = (const char *)sqlite3_column_text(stmt, 3);
            if (repeat_push(&arr, &count, &cap, "Open duplicates", serial, "",
                            sqlite3_column_int(stmt, 1), first_at, last_at) != 0)
                break;
        }
        sqlite3_finalize(stmt);
    }

    if (sqlite3_prepare_v2(db,
            "SELECT c1.serial, c1.cat, COUNT(DISTINCT c1.id), "
            "MIN(c1.created_at), MAX(c1.created_at) "
            "FROM ("
            "  SELECT de.id, de.serial_number AS serial, de.created_at, "
            "         TRIM(COALESCE(dc.name, de.custom_suspected_category, '')) AS cat "
            "  FROM DefectEntries de "
            "  LEFT JOIN DefectCategories dc ON de.suspected_category_id = dc.id "
            "  WHERE de.serial_number IS NOT NULL AND TRIM(de.serial_number) != '' "
            "    AND TRIM(COALESCE(dc.name, de.custom_suspected_category, '')) != ''"
            ") c1 "
            "JOIN ("
            "  SELECT de.id, de.serial_number AS serial, de.created_at, "
            "         TRIM(COALESCE(dc.name, de.custom_suspected_category, '')) AS cat "
            "  FROM DefectEntries de "
            "  LEFT JOIN DefectCategories dc ON de.suspected_category_id = dc.id "
            "  WHERE de.serial_number IS NOT NULL AND TRIM(de.serial_number) != '' "
            "    AND TRIM(COALESCE(dc.name, de.custom_suspected_category, '')) != ''"
            ") c2 "
            "ON c1.serial = c2.serial COLLATE NOCASE "
            "AND c1.cat = c2.cat COLLATE NOCASE "
            "AND c1.id != c2.id "
            "AND ABS(julianday(c1.created_at) - julianday(c2.created_at)) <= 30 "
            "GROUP BY c1.serial COLLATE NOCASE, c1.cat COLLATE NOCASE "
            "ORDER BY COUNT(DISTINCT c1.id) DESC, c1.serial COLLATE NOCASE",
            -1, &stmt, NULL) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            const char *serial = (const char *)sqlite3_column_text(stmt, 0);
            const char *cat = (const char *)sqlite3_column_text(stmt, 1);
            const char *first_at = (const char *)sqlite3_column_text(stmt, 3);
            const char *last_at = (const char *)sqlite3_column_text(stmt, 4);
            if (repeat_push(&arr, &count, &cap, "Same category", serial, cat,
                            sqlite3_column_int(stmt, 2), first_at, last_at) != 0)
                break;
        }
        sqlite3_finalize(stmt);
    }

    if (count == 0) {
        free(arr);
        *rows_out = NULL;
        return 0;
    }
    *rows_out = arr;
    return count;
}

bool db_remember_component(sqlite3 *db, const char *typed,
                           char *canonical_out, int out_len)
{
    if (canonical_out && out_len > 0) canonical_out[0] = '\0';
    if (!db || !canonical_out || out_len <= 1) return false;

    char display[MAX_COMPONENT_LEN];
    char key[MAX_COMPONENT_LEN];
    if (!component_canonicalize(typed ? typed : "", display, sizeof(display),
                                key, sizeof(key)))
        return false;
    if (display[0] == '\0') return true;

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, "SELECT name FROM Components WHERE name_key = ?",
                           -1, &stmt, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_text(stmt, 1, key, -1, SQLITE_STATIC);
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *name = (const char *)sqlite3_column_text(stmt, 0);
        str_copy(canonical_out, name ? name : display, out_len);
        sqlite3_finalize(stmt);
        return true;
    }
    sqlite3_finalize(stmt);

    if (sqlite3_prepare_v2(db,
            "INSERT INTO Components (name, name_key) VALUES (?, ?)",
            -1, &stmt, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_text(stmt, 1, display, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, key, -1, SQLITE_STATIC);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc == SQLITE_DONE) {
        str_copy(canonical_out, display, out_len);
        return true;
    }

    /* Another writer stored this key first. Use their spelling. */
    if (sqlite3_prepare_v2(db, "SELECT name FROM Components WHERE name_key = ?",
                           -1, &stmt, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_text(stmt, 1, key, -1, SQLITE_STATIC);
    bool ok = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *name = (const char *)sqlite3_column_text(stmt, 0);
        str_copy(canonical_out, name ? name : display, out_len);
        ok = true;
    }
    sqlite3_finalize(stmt);
    return ok;
}

StringList *db_fetch_components(sqlite3 *db)
{
    StringList *list = string_list_create(16);
    if (!db || !list) return list;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "SELECT name FROM Components ORDER BY name COLLATE NOCASE",
            -1, &stmt, NULL) != SQLITE_OK)
        return list;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *name = (const char *)sqlite3_column_text(stmt, 0);
        if (name && *name) string_list_add(list, name);
    }
    sqlite3_finalize(stmt);
    return list;
}

bool db_remember_part_number(sqlite3 *db, const char *typed,
                             char *canonical_out, int out_len)
{
    if (canonical_out && out_len > 0) canonical_out[0] = '\0';
    if (!db || !canonical_out || out_len <= 1) return false;

    char display[MAX_PART_NUMBER_LEN];
    char key[MAX_PART_NUMBER_LEN];
    if (!component_canonicalize(typed ? typed : "", display, sizeof(display),
                                key, sizeof(key)))
        return false;
    if (display[0] == '\0') return true;

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, "SELECT name FROM PartNumbers WHERE name_key = ?",
                           -1, &stmt, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_text(stmt, 1, key, -1, SQLITE_STATIC);
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *name = (const char *)sqlite3_column_text(stmt, 0);
        str_copy(canonical_out, name ? name : display, out_len);
        sqlite3_finalize(stmt);
        return true;
    }
    sqlite3_finalize(stmt);

    if (sqlite3_prepare_v2(db,
            "INSERT INTO PartNumbers (name, name_key) VALUES (?, ?)",
            -1, &stmt, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_text(stmt, 1, display, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, key, -1, SQLITE_STATIC);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc == SQLITE_DONE) {
        str_copy(canonical_out, display, out_len);
        return true;
    }

    if (sqlite3_prepare_v2(db, "SELECT name FROM PartNumbers WHERE name_key = ?",
                           -1, &stmt, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_text(stmt, 1, key, -1, SQLITE_STATIC);
    bool ok = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *name = (const char *)sqlite3_column_text(stmt, 0);
        str_copy(canonical_out, name ? name : display, out_len);
        ok = true;
    }
    sqlite3_finalize(stmt);
    return ok;
}

StringList *db_fetch_part_numbers(sqlite3 *db)
{
    StringList *list = string_list_create(16);
    if (!db || !list) return list;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "SELECT name FROM PartNumbers ORDER BY name COLLATE NOCASE",
            -1, &stmt, NULL) != SQLITE_OK)
        return list;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *name = (const char *)sqlite3_column_text(stmt, 0);
        if (name && *name) string_list_add(list, name);
    }
    sqlite3_finalize(stmt);
    return list;
}

int db_fetch_defect_parts(sqlite3 *db, int defect_id, DefectPart *out, int max_out)
{
    sqlite3_stmt *stmt = NULL;
    int n = 0;
    if (!db || defect_id <= 0 || !out || max_out <= 0) return 0;
    if (sqlite3_prepare_v2(db,
            "SELECT component, part_number FROM DefectParts "
            "WHERE defect_id = ? ORDER BY sort_order, id",
            -1, &stmt, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int(stmt, 1, defect_id);
    while (sqlite3_step(stmt) == SQLITE_ROW && n < max_out) {
        const char *comp = (const char *)sqlite3_column_text(stmt, 0);
        const char *part = (const char *)sqlite3_column_text(stmt, 1);
        memset(&out[n], 0, sizeof(out[n]));
        str_copy(out[n].component, comp ? comp : "", MAX_COMPONENT_LEN);
        str_copy(out[n].part_number, part ? part : "", MAX_PART_NUMBER_LEN);
        n++;
    }
    sqlite3_finalize(stmt);
    return n;
}

bool db_replace_defect_parts(sqlite3 *db, int defect_id,
                             const DefectPart *parts, int count)
{
    sqlite3_stmt *stmt = NULL;
    int i, written = 0;
    const char *first_comp = "";
    const char *first_part = "";
    if (!db || defect_id <= 0 || count < 0 || count > MAX_DEFECT_PARTS)
        return false;
    if (count > 0 && !parts) return false;
    if (sqlite3_exec(db, "BEGIN", NULL, NULL, NULL) != SQLITE_OK)
        return false;
    if (sqlite3_prepare_v2(db, "DELETE FROM DefectParts WHERE defect_id = ?",
                           -1, &stmt, NULL) != SQLITE_OK) {
        sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
        return false;
    }
    sqlite3_bind_int(stmt, 1, defect_id);
    if (sqlite3_step(stmt) != SQLITE_DONE) {
        sqlite3_finalize(stmt);
        sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
        return false;
    }
    sqlite3_finalize(stmt);
    stmt = NULL;
    for (i = 0; i < count; i++) {
        if (!text_has_token(parts[i].component) && !text_has_token(parts[i].part_number))
            continue;
        if (written == 0) {
            first_comp = parts[i].component;
            first_part = parts[i].part_number;
        }
        if (sqlite3_prepare_v2(db,
                "INSERT INTO DefectParts (defect_id, component, part_number, sort_order) "
                "VALUES (?, ?, ?, ?)",
                -1, &stmt, NULL) != SQLITE_OK) {
            sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
            return false;
        }
        sqlite3_bind_int(stmt, 1, defect_id);
        sqlite3_bind_text(stmt, 2, parts[i].component, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, parts[i].part_number, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 4, written);
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            sqlite3_finalize(stmt);
            sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
            return false;
        }
        sqlite3_finalize(stmt);
        stmt = NULL;
        written++;
    }
    if (sqlite3_prepare_v2(db,
            "UPDATE DefectEntries SET component = ?, part_number = ? WHERE id = ?",
            -1, &stmt, NULL) != SQLITE_OK) {
        sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
        return false;
    }
    sqlite3_bind_text(stmt, 1, first_comp, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, first_part, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, defect_id);
    if (sqlite3_step(stmt) != SQLITE_DONE) {
        sqlite3_finalize(stmt);
        sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
        return false;
    }
    sqlite3_finalize(stmt);
    if (sqlite3_exec(db, "COMMIT", NULL, NULL, NULL) != SQLITE_OK) {
        sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
        return false;
    }
    return true;
}

/* Helper to safely copy a column text */
static void col_text(sqlite3_stmt *stmt, int col, char *dest, int max_len)
{
    const char *val = (const char *)sqlite3_column_text(stmt, col);
    str_copy(dest, val ? val : "", max_len);
}

static void copy_part_display(sqlite3_stmt *stmt, int list_comp, int list_part,
                              DefectEntry *e)
{
    col_text(stmt, list_comp, e->component_list, (int)sizeof(e->component_list));
    col_text(stmt, list_part, e->part_list, (int)sizeof(e->part_list));
    if (!e->component_list[0] && e->component[0])
        str_copy(e->component_list, e->component, (int)sizeof(e->component_list));
    if (!e->part_list[0] && e->part_number[0])
        str_copy(e->part_list, e->part_number, (int)sizeof(e->part_list));
}

/* Joined names for list views. Ordered by the pair the operator added. */
#define SQL_PART_LISTS \
    "(SELECT group_concat(x.component, ', ') FROM (" \
    " SELECT dp.component AS component FROM DefectParts dp" \
    " WHERE dp.defect_id = de.id AND TRIM(COALESCE(dp.component, '')) != ''" \
    " ORDER BY dp.sort_order, dp.id LIMIT -1) x), " \
    "(SELECT group_concat(x.part_number, ', ') FROM (" \
    " SELECT dp.part_number AS part_number FROM DefectParts dp" \
    " WHERE dp.defect_id = de.id AND TRIM(COALESCE(dp.part_number, '')) != ''" \
    " ORDER BY dp.sort_order, dp.id LIMIT -1) x) "

DefectEntry *db_get_defect(sqlite3 *db, int defect_id)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "SELECT de.id, de.product_id, de.custom_product, de.stage_found_id, "
        "de.custom_stage_found, de.suspected_stage_id, de.custom_suspected_stage, "
        "de.suspected_category_id, de.custom_suspected_category, de.severity, "
        "de.serial_number, de.batch_number, de.initials, de.created_at, "
        "de.status, de.last_updated, de.updated_by, "
        "COALESCE(p.name, de.custom_product) AS product_name, "
        "COALESCE(sf.name, de.custom_stage_found) AS stage_found_name, "
        "COALESCE(ss.name, de.custom_suspected_stage) AS suspected_name, "
        "COALESCE(dc.name, de.custom_suspected_category) AS category_name, "
        "de.closed_at, de.component, de.part_number, "
        SQL_PART_LISTS
        "FROM DefectEntries de "
        "LEFT JOIN Products p ON de.product_id = p.id "
        "LEFT JOIN Stages sf ON de.stage_found_id = sf.id "
        "LEFT JOIN Stages ss ON de.suspected_stage_id = ss.id "
        "LEFT JOIN DefectCategories dc ON de.suspected_category_id = dc.id "
        "WHERE de.id = ?",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) return NULL;
    sqlite3_bind_int(stmt, 1, defect_id);

    DefectEntry *e = NULL;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        e = (DefectEntry *)calloc(1, sizeof(DefectEntry));
        if (!e) { sqlite3_finalize(stmt); return NULL; }
        e->id = sqlite3_column_int(stmt, 0);
        e->product_id = sqlite3_column_int(stmt, 1);
        col_text(stmt, 2, e->custom_product, MAX_NAME_LEN);
        e->stage_found_id = sqlite3_column_int(stmt, 3);
        col_text(stmt, 4, e->custom_stage_found, MAX_NAME_LEN);
        e->suspected_stage_id = sqlite3_column_int(stmt, 5);
        col_text(stmt, 6, e->custom_suspected_stage, MAX_NAME_LEN);
        e->suspected_category_id = sqlite3_column_int(stmt, 7);
        col_text(stmt, 8, e->custom_suspected_category, MAX_NAME_LEN);
        col_text(stmt, 9, e->severity, sizeof(e->severity));
        col_text(stmt, 10, e->serial_number, MAX_SERIAL_LEN);
        col_text(stmt, 11, e->run_number, MAX_RUN_LEN);
        col_text(stmt, 12, e->initials, MAX_INITIALS_LEN);
        col_text(stmt, 13, e->created_at, sizeof(e->created_at));
        col_text(stmt, 14, e->status, sizeof(e->status));
        col_text(stmt, 15, e->last_updated, sizeof(e->last_updated));
        col_text(stmt, 16, e->updated_by, MAX_INITIALS_LEN);
        col_text(stmt, 17, e->product_name, MAX_NAME_LEN);
        col_text(stmt, 18, e->stage_found_name, MAX_NAME_LEN);
        col_text(stmt, 19, e->suspected_source_name, MAX_NAME_LEN);
        col_text(stmt, 20, e->category_name, MAX_NAME_LEN);
        col_text(stmt, 21, e->closed_at, sizeof(e->closed_at));
        col_text(stmt, 22, e->component, MAX_COMPONENT_LEN);
        col_text(stmt, 23, e->part_number, MAX_PART_NUMBER_LEN);
        copy_part_display(stmt, 24, 25, e);
        e->attachment_count = db_count_attachments(db, e->id);
    }
    sqlite3_finalize(stmt);
    return e;
}

DefectList *db_fetch_defects(sqlite3 *db, const char *status_filter,
                              const char *product_filter, const char *serial_filter,
                              const char *date_from, const char *date_to,
                              bool unified_search, bool exact_serial)
{
    DefectList *list = defect_list_create(128);
    char query[MAX_QUERY_LEN];
    snprintf(query, MAX_QUERY_LEN,
        "SELECT de.id, de.product_id, de.custom_product, de.stage_found_id, "
        "de.custom_stage_found, de.suspected_stage_id, de.custom_suspected_stage, "
        "de.suspected_category_id, de.custom_suspected_category, de.severity, "
        "de.serial_number, de.batch_number, de.initials, de.created_at, "
        "de.status, de.last_updated, de.updated_by, "
        "COALESCE(p.name, de.custom_product), "
        "COALESCE(sf.name, de.custom_stage_found), "
        "COALESCE(ss.name, de.custom_suspected_stage), "
        "COALESCE(dc.name, de.custom_suspected_category), "
        "(SELECT COUNT(*) FROM Attachments a WHERE a.defect_id = de.id), "
        "(SELECT du.comment FROM DefectUpdates du WHERE du.defect_id = de.id "
        " ORDER BY du.timestamp DESC LIMIT 1), "
        "de.closed_at, de.component, de.part_number, "
        SQL_PART_LISTS
        "FROM DefectEntries de "
        "LEFT JOIN Products p ON de.product_id = p.id "
        "LEFT JOIN Stages sf ON de.stage_found_id = sf.id "
        "LEFT JOIN Stages ss ON de.suspected_stage_id = ss.id "
        "LEFT JOIN DefectCategories dc ON de.suspected_category_id = dc.id "
        "WHERE 1=1 ");

    /* Build dynamic WHERE clause with parameterized approach */
    int param_count = 0;
    const char *params[5] = {0};

    if (status_filter && *status_filter && _stricmp(status_filter, "All") != 0) {
        strncat(query, "AND de.status = ? ", MAX_QUERY_LEN - strlen(query) - 1);
        params[param_count++] = status_filter;
    }
    if (product_filter && *product_filter && _stricmp(product_filter, "All") != 0) {
        strncat(query, "AND COALESCE(p.name, de.custom_product) = ? ", MAX_QUERY_LEN - strlen(query) - 1);
        params[param_count++] = product_filter;
    }
    /* exact_serial: QR/serial resolve (equality). Else Manage unified LIKE
       or Analyze serial-only LIKE. */
    if (serial_filter && *serial_filter) {
        if (exact_serial) {
            strncat(query, "AND de.serial_number = ? COLLATE NOCASE ",
                    MAX_QUERY_LEN - strlen(query) - 1);
        } else if (unified_search) {
            strncat(query,
                "AND ("
                "  de.serial_number LIKE ? ESCAPE '\\' COLLATE NOCASE OR "
                "  de.batch_number LIKE ? ESCAPE '\\' COLLATE NOCASE OR "
                "  COALESCE(p.name, de.custom_product) LIKE ? ESCAPE '\\' COLLATE NOCASE OR "
                "  de.status LIKE ? ESCAPE '\\' COLLATE NOCASE OR "
                "  COALESCE(dc.name, de.custom_suspected_category) LIKE ? ESCAPE '\\' COLLATE NOCASE OR "
                "  COALESCE(de.component, '') LIKE ? ESCAPE '\\' COLLATE NOCASE OR "
                "  COALESCE(de.part_number, '') LIKE ? ESCAPE '\\' COLLATE NOCASE OR "
                "  EXISTS (SELECT 1 FROM DefectParts dp WHERE dp.defect_id = de.id "
                "          AND COALESCE(dp.component, '') LIKE ? ESCAPE '\\' COLLATE NOCASE) OR "
                "  EXISTS (SELECT 1 FROM DefectParts dp2 WHERE dp2.defect_id = de.id "
                "          AND COALESCE(dp2.part_number, '') LIKE ? ESCAPE '\\' COLLATE NOCASE) OR "
                "  EXISTS (SELECT 1 FROM DefectUpdates du WHERE du.defect_id = de.id "
                "          AND du.comment LIKE ? ESCAPE '\\' COLLATE NOCASE)"
                ") ",
                MAX_QUERY_LEN - strlen(query) - 1);
        } else {
            strncat(query, "AND de.serial_number LIKE ? ESCAPE '\\' COLLATE NOCASE ",
                    MAX_QUERY_LEN - strlen(query) - 1);
        }
        params[param_count++] = serial_filter;
    }
    if (date_from && *date_from) {
        strncat(query, "AND de.created_at >= ? ", MAX_QUERY_LEN - strlen(query) - 1);
        params[param_count++] = date_from;
    }
    if (date_to && *date_to) {
        strncat(query, "AND de.created_at <= ? ", MAX_QUERY_LEN - strlen(query) - 1);
        params[param_count++] = date_to;
    }
    strncat(query, "ORDER BY de.id DESC", MAX_QUERY_LEN - strlen(query) - 1);

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, query, -1, &stmt, NULL);
    if (rc != SQLITE_OK) return list;

    int bind_idx = 1;
    char like_buf[MAX_BOARD_CODE_LEN * 2 + 4];  /* lifetime spans every LIKE bind */
    like_buf[0] = '\0';
    if (serial_filter && *serial_filter) {
        if (!sql_like_contains(serial_filter, like_buf, (int)sizeof(like_buf))) {
            sqlite3_finalize(stmt);
            return list;
        }
    }
    for (int i = 0; i < param_count; i++) {
        if (params[i] == serial_filter && serial_filter) {
            if (exact_serial) {
                sqlite3_bind_text(stmt, bind_idx++, serial_filter, -1, SQLITE_STATIC);
            } else {
                /* Unified search has ten LIKE sites; serial-only has one. */
                int like_sites = unified_search ? 10 : 1;
                for (int k = 0; k < like_sites; k++) {
                    sqlite3_bind_text(stmt, bind_idx++, like_buf, -1, SQLITE_STATIC);
                }
            }
        } else {
            sqlite3_bind_text(stmt, bind_idx++, params[i], -1, SQLITE_STATIC);
        }
    }

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        DefectEntry e = {0};
        e.id = sqlite3_column_int(stmt, 0);
        e.product_id = sqlite3_column_int(stmt, 1);
        col_text(stmt, 2, e.custom_product, MAX_NAME_LEN);
        e.stage_found_id = sqlite3_column_int(stmt, 3);
        col_text(stmt, 4, e.custom_stage_found, MAX_NAME_LEN);
        e.suspected_stage_id = sqlite3_column_int(stmt, 5);
        col_text(stmt, 6, e.custom_suspected_stage, MAX_NAME_LEN);
        e.suspected_category_id = sqlite3_column_int(stmt, 7);
        col_text(stmt, 8, e.custom_suspected_category, MAX_NAME_LEN);
        col_text(stmt, 9, e.severity, sizeof(e.severity));
        col_text(stmt, 10, e.serial_number, MAX_SERIAL_LEN);
        col_text(stmt, 11, e.run_number, MAX_RUN_LEN);
        col_text(stmt, 12, e.initials, MAX_INITIALS_LEN);
        col_text(stmt, 13, e.created_at, sizeof(e.created_at));
        col_text(stmt, 14, e.status, sizeof(e.status));
        col_text(stmt, 15, e.last_updated, sizeof(e.last_updated));
        col_text(stmt, 16, e.updated_by, MAX_INITIALS_LEN);
        col_text(stmt, 17, e.product_name, MAX_NAME_LEN);
        col_text(stmt, 18, e.stage_found_name, MAX_NAME_LEN);
        col_text(stmt, 19, e.suspected_source_name, MAX_NAME_LEN);
        col_text(stmt, 20, e.category_name, MAX_NAME_LEN);
        e.attachment_count = sqlite3_column_int(stmt, 21);
        {
            const char *cprev = (const char *)sqlite3_column_text(stmt, 22);
            if (cprev && *cprev) {
                str_copy(e.comment_preview, cprev, sizeof(e.comment_preview));
                if (strlen(cprev) >= sizeof(e.comment_preview) - 1) {
                    size_t n = sizeof(e.comment_preview);
                    if (n > 4) {
                        e.comment_preview[n - 4] = '.';
                        e.comment_preview[n - 3] = '.';
                        e.comment_preview[n - 2] = '.';
                        e.comment_preview[n - 1] = '\0';
                    }
                }
            } else {
                e.comment_preview[0] = '\0';
            }
        }
        col_text(stmt, 23, e.closed_at, sizeof(e.closed_at));
        col_text(stmt, 24, e.component, MAX_COMPONENT_LEN);
        col_text(stmt, 25, e.part_number, MAX_PART_NUMBER_LEN);
        copy_part_display(stmt, 26, 27, &e);
        defect_list_add(list, &e);
    }
    sqlite3_finalize(stmt);
    return list;
}

/* ──── Serial / QR aliases ─────────────────────────────────────────────────── */

SerialCodeResult db_add_serial_code(sqlite3 *db, const char *serial, const char *code,
                                    const char *added_by, int source_defect_id,
                                    char *owner_out, int owner_len)
{
    if (owner_out && owner_len > 0) owner_out[0] = '\0';
    if (!db || !serial || !*serial || !validate_board_code(code))
        return SERIAL_CODE_INVALID;

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "SELECT serial_number FROM SerialCodes WHERE code = ? COLLATE NOCASE",
            -1, &stmt, NULL) != SQLITE_OK)
        return SERIAL_CODE_DBERR;
    sqlite3_bind_text(stmt, 1, code, -1, SQLITE_STATIC);
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *owner = (const char *)sqlite3_column_text(stmt, 0);
        if (owner && owner_out && owner_len > 0)
            str_copy(owner_out, owner, owner_len);
        int same = (owner && _stricmp(owner, serial) == 0);
        sqlite3_finalize(stmt);
        return same ? SERIAL_CODE_OK : SERIAL_CODE_CONFLICT;
    }
    sqlite3_finalize(stmt);

    if (sqlite3_prepare_v2(db,
            "INSERT INTO SerialCodes (serial_number, code, added_by, source_defect_id) "
            "VALUES (?, ?, ?, ?)",
            -1, &stmt, NULL) != SQLITE_OK)
        return SERIAL_CODE_DBERR;
    sqlite3_bind_text(stmt, 1, serial, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, code, -1, SQLITE_STATIC);
    if (added_by && *added_by)
        sqlite3_bind_text(stmt, 3, added_by, -1, SQLITE_STATIC);
    else
        sqlite3_bind_null(stmt, 3);
    if (source_defect_id > 0)
        sqlite3_bind_int(stmt, 4, source_defect_id);
    else
        sqlite3_bind_null(stmt, 4);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc == SQLITE_DONE) return SERIAL_CODE_OK;

    /* Race: unique hit after our SELECT. Re-read owner. */
    if (sqlite3_prepare_v2(db,
            "SELECT serial_number FROM SerialCodes WHERE code = ? COLLATE NOCASE",
            -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, code, -1, SQLITE_STATIC);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            const char *owner = (const char *)sqlite3_column_text(stmt, 0);
            if (owner && owner_out && owner_len > 0)
                str_copy(owner_out, owner, owner_len);
            int same = (owner && _stricmp(owner, serial) == 0);
            sqlite3_finalize(stmt);
            return same ? SERIAL_CODE_OK : SERIAL_CODE_CONFLICT;
        }
        sqlite3_finalize(stmt);
    }
    return SERIAL_CODE_DBERR;
}

bool db_delete_serial_code(sqlite3 *db, int code_id)
{
    if (!db || code_id <= 0) return false;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, "DELETE FROM SerialCodes WHERE id = ?", -1, &stmt, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_int(stmt, 1, code_id);
    int rc = sqlite3_step(stmt);
    int changes = sqlite3_changes(db);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE && changes > 0;
}

bool db_resolve_serial_code(sqlite3 *db, const char *code, char *serial_out, int serial_len)
{
    if (!db || !code || !*code || !serial_out || serial_len <= 0) return false;
    serial_out[0] = '\0';
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "SELECT serial_number FROM SerialCodes WHERE code = ? COLLATE NOCASE",
            -1, &stmt, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_text(stmt, 1, code, -1, SQLITE_STATIC);
    bool hit = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *s = (const char *)sqlite3_column_text(stmt, 0);
        if (s && *s) {
            str_copy(serial_out, s, serial_len);
            hit = true;
        }
    }
    sqlite3_finalize(stmt);
    return hit;
}

int db_fetch_serial_codes(sqlite3 *db, const char *serial, SerialCodeEntry **out)
{
    if (out) *out = NULL;
    if (!db || !serial || !*serial || !out) return 0;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "SELECT id, serial_number, code, COALESCE(added_by,''), "
            "COALESCE(added_at,''), COALESCE(source_defect_id,0) "
            "FROM SerialCodes WHERE serial_number = ? COLLATE NOCASE "
            "ORDER BY added_at DESC, id DESC",
            -1, &stmt, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_text(stmt, 1, serial, -1, SQLITE_STATIC);

    int count = 0, cap = 8;
    SerialCodeEntry *arr = (SerialCodeEntry *)calloc(cap, sizeof(SerialCodeEntry));
    if (!arr) { sqlite3_finalize(stmt); return 0; }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (count >= cap) {
            cap *= 2;
            SerialCodeEntry *tmp = (SerialCodeEntry *)realloc(arr, cap * sizeof(SerialCodeEntry));
            if (!tmp) break;
            arr = tmp;
        }
        arr[count].id = sqlite3_column_int(stmt, 0);
        col_text(stmt, 1, arr[count].serial_number, MAX_SERIAL_LEN);
        col_text(stmt, 2, arr[count].code, MAX_BOARD_CODE_LEN);
        col_text(stmt, 3, arr[count].added_by, MAX_INITIALS_LEN);
        col_text(stmt, 4, arr[count].added_at, sizeof(arr[count].added_at));
        arr[count].source_defect_id = sqlite3_column_int(stmt, 5);
        count++;
    }
    sqlite3_finalize(stmt);
    if (count == 0) { free(arr); *out = NULL; return 0; }
    *out = arr;
    return count;
}

bool db_serial_has_defects(sqlite3 *db, const char *serial)
{
    if (!db || !serial || !*serial) return false;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "SELECT 1 FROM DefectEntries WHERE serial_number = ? COLLATE NOCASE LIMIT 1",
            -1, &stmt, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_text(stmt, 1, serial, -1, SQLITE_STATIC);
    bool hit = (sqlite3_step(stmt) == SQLITE_ROW);
    sqlite3_finalize(stmt);
    return hit;
}

/* ──── Comment Operations ─────────────────────────────────────────────────── */

bool db_add_comment(sqlite3 *db, int defect_id, const char *comment, const char *user_initials)
{
    sqlite3_stmt *stmt = cached_stmt(db, CSTMT_ADD_COMMENT,
        "INSERT INTO DefectUpdates (defect_id, comment, user_initials) VALUES (?, ?, ?)");
    if (!stmt) return false;
    sqlite3_bind_int(stmt, 1, defect_id);
    sqlite3_bind_text(stmt, 2, comment, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 3, user_initials, -1, SQLITE_STATIC);
    return sqlite3_step(stmt) == SQLITE_DONE;
}

int db_fetch_comments(sqlite3 *db, int defect_id, CommentEntry **comments_out)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "SELECT comment, user_initials, timestamp FROM DefectUpdates "
        "WHERE defect_id = ? ORDER BY timestamp DESC",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) { *comments_out = NULL; return 0; }
    sqlite3_bind_int(stmt, 1, defect_id);

    int count = 0, cap = 32;
    CommentEntry *arr = (CommentEntry *)calloc(cap, sizeof(CommentEntry));
    if (!arr) { sqlite3_finalize(stmt); *comments_out = NULL; return 0; }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (count >= cap) {
            cap *= 2;
            CommentEntry *tmp = (CommentEntry *)realloc(arr, cap * sizeof(CommentEntry));
            if (!tmp) break;
            arr = tmp;
        }
        col_text(stmt, 0, arr[count].comment, MAX_COMMENT_LEN);
        col_text(stmt, 1, arr[count].user_initials, MAX_INITIALS_LEN);
        col_text(stmt, 2, arr[count].timestamp, sizeof(arr[count].timestamp));
        count++;
    }
    sqlite3_finalize(stmt);
    *comments_out = arr;
    return count;
}

/* Search comments across all defects. Returns a heap-allocated array of
   CommentSearchResult; caller must free(*results_out). Performs a case-insensitive
   substring match against DefectUpdates.comment and joins to DefectEntries +
   Products for context. */
int db_search_comments(sqlite3 *db, const char *keyword,
                       const char *date_from, const char *date_to,
                       CommentSearchResult **results_out)
{
    *results_out = NULL;
    if (!keyword || !*keyword) return 0;

    char query[MAX_QUERY_LEN];
    snprintf(query, MAX_QUERY_LEN,
        "SELECT du.defect_id, du.comment, du.user_initials, du.timestamp, "
        "COALESCE(p.name, de.custom_product, ''), "
        "COALESCE(de.serial_number, ''), "
        "COALESCE(de.status, ''), "
        "COALESCE(de.severity, '') "
        "FROM DefectUpdates du "
        "JOIN DefectEntries de ON du.defect_id = de.id "
        "LEFT JOIN Products p ON de.product_id = p.id "
        "WHERE du.comment LIKE ? ESCAPE '\\' COLLATE NOCASE ");

    const char *params[3] = {0};
    int param_count = 1; /* keyword always first */

    if (date_from && *date_from) {
        strncat(query, "AND du.timestamp >= ? ", MAX_QUERY_LEN - strlen(query) - 1);
        params[param_count++] = date_from;
    }
    if (date_to && *date_to) {
        strncat(query, "AND du.timestamp <= ? ", MAX_QUERY_LEN - strlen(query) - 1);
        params[param_count++] = date_to;
    }
    strncat(query, "ORDER BY du.timestamp DESC LIMIT 5000",
            MAX_QUERY_LEN - strlen(query) - 1);

    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(db, query, -1, &stmt, NULL) != SQLITE_OK) return 0;

    /* Bind keyword wrapped in % wildcards, with LIKE metacharacters escaped. */
    size_t like_cap = strlen(keyword) * 2 + 3;
    char *like_buf = (char *)malloc(like_cap);
    if (!like_buf || !sql_like_contains(keyword, like_buf, (int)like_cap)) {
        free(like_buf);
        sqlite3_finalize(stmt);
        return 0;
    }
    sqlite3_bind_text(stmt, 1, like_buf, -1, SQLITE_TRANSIENT);
    free(like_buf);
    for (int i = 1; i < param_count; i++) {
        sqlite3_bind_text(stmt, i + 1, params[i], -1, SQLITE_STATIC);
    }

    int count = 0, cap = 64;
    CommentSearchResult *arr = (CommentSearchResult *)calloc(cap, sizeof(CommentSearchResult));
    if (!arr) { sqlite3_finalize(stmt); return 0; }

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (count >= cap) {
            cap *= 2;
            CommentSearchResult *tmp = (CommentSearchResult *)realloc(arr, cap * sizeof(CommentSearchResult));
            if (!tmp) break;
            arr = tmp;
        }
        arr[count].defect_id = sqlite3_column_int(stmt, 0);
        col_text(stmt, 1, arr[count].comment, MAX_COMMENT_LEN);
        col_text(stmt, 2, arr[count].user_initials, MAX_INITIALS_LEN);
        col_text(stmt, 3, arr[count].timestamp, sizeof(arr[count].timestamp));
        col_text(stmt, 4, arr[count].product_name, MAX_NAME_LEN);
        col_text(stmt, 5, arr[count].serial_number, MAX_SERIAL_LEN);
        col_text(stmt, 6, arr[count].status, sizeof(arr[count].status));
        col_text(stmt, 7, arr[count].severity, sizeof(arr[count].severity));
        count++;
    }
    sqlite3_finalize(stmt);
    *results_out = arr;
    return count;
}

/* ──── CAPA / 8D ──────────────────────────────────────────────────────────── */

static void capa_from_row(sqlite3_stmt *stmt, CapaRecord *r)
{
    memset(r, 0, sizeof(*r));
    r->id = sqlite3_column_int(stmt, 0);
    r->defect_id = sqlite3_column_int(stmt, 1);
    col_text(stmt, 2, r->d1_team, sizeof(r->d1_team));
    col_text(stmt, 3, r->d2_problem, sizeof(r->d2_problem));
    col_text(stmt, 4, r->d3_containment, sizeof(r->d3_containment));
    col_text(stmt, 5, r->d4_root_cause, sizeof(r->d4_root_cause));
    col_text(stmt, 6, r->d5_corrective, sizeof(r->d5_corrective));
    col_text(stmt, 7, r->d6_implement, sizeof(r->d6_implement));
    col_text(stmt, 8, r->d7_prevent, sizeof(r->d7_prevent));
    col_text(stmt, 9, r->d8_congratulate, sizeof(r->d8_congratulate));
    col_text(stmt, 10, r->status, sizeof(r->status));
    col_text(stmt, 11, r->owner, sizeof(r->owner));
    col_text(stmt, 12, r->created_at, sizeof(r->created_at));
    col_text(stmt, 13, r->updated_at, sizeof(r->updated_at));
}

int db_insert_capa(sqlite3 *db, const CapaRecord *rec)
{
    if (!db || !rec || rec->defect_id <= 0) return -1;
    char ts[64];
    get_current_timestamp(ts, sizeof(ts));
    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(db,
        "INSERT INTO CapaRecords (defect_id, d1_team, d2_problem, d3_containment,"
        " d4_root_cause, d5_corrective, d6_implement, d7_prevent, d8_congratulate,"
        " status, owner, created_at, updated_at)"
        " VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?)",
        -1, &stmt, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int(stmt, 1, rec->defect_id);
    sqlite3_bind_text(stmt, 2, rec->d1_team, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 3, rec->d2_problem, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 4, rec->d3_containment, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 5, rec->d4_root_cause, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 6, rec->d5_corrective, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 7, rec->d6_implement, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 8, rec->d7_prevent, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 9, rec->d8_congratulate, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 10, rec->status[0] ? rec->status : "Open", -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 11, rec->owner, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 12, rec->created_at[0] ? rec->created_at : ts, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 13, ts, -1, SQLITE_STATIC);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) return -1;
    return (int)sqlite3_last_insert_rowid(db);
}

bool db_update_capa(sqlite3 *db, const CapaRecord *rec)
{
    if (!db || !rec || rec->id <= 0) return false;
    char ts[64];
    get_current_timestamp(ts, sizeof(ts));
    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(db,
        "UPDATE CapaRecords SET d1_team=?, d2_problem=?, d3_containment=?,"
        " d4_root_cause=?, d5_corrective=?, d6_implement=?, d7_prevent=?,"
        " d8_congratulate=?, status=?, owner=?, updated_at=? WHERE id=?",
        -1, &stmt, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_text(stmt, 1, rec->d1_team, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, rec->d2_problem, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 3, rec->d3_containment, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 4, rec->d4_root_cause, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 5, rec->d5_corrective, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 6, rec->d6_implement, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 7, rec->d7_prevent, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 8, rec->d8_congratulate, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 9, rec->status[0] ? rec->status : "Open", -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 10, rec->owner, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 11, ts, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 12, rec->id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE && sqlite3_changes(db) > 0;
}

bool db_delete_capa(sqlite3 *db, int capa_id)
{
    if (!db || capa_id <= 0) return false;
    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(db, "DELETE FROM CapaRecords WHERE id = ?",
                           -1, &stmt, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_int(stmt, 1, capa_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE && sqlite3_changes(db) > 0;
}

CapaRecord *db_get_capa(sqlite3 *db, int capa_id)
{
    if (!db || capa_id <= 0) return NULL;
    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(db,
        "SELECT id, defect_id, d1_team, d2_problem, d3_containment, d4_root_cause,"
        " d5_corrective, d6_implement, d7_prevent, d8_congratulate, status, owner,"
        " created_at, updated_at FROM CapaRecords WHERE id = ?",
        -1, &stmt, NULL) != SQLITE_OK)
        return NULL;
    sqlite3_bind_int(stmt, 1, capa_id);
    CapaRecord *r = NULL;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        r = (CapaRecord *)calloc(1, sizeof(CapaRecord));
        if (r) capa_from_row(stmt, r);
    }
    sqlite3_finalize(stmt);
    return r;
}

int db_fetch_capa_for_defect(sqlite3 *db, int defect_id, CapaRecord **out)
{
    *out = NULL;
    if (!db || defect_id <= 0) return 0;
    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(db,
        "SELECT id, defect_id, d1_team, d2_problem, d3_containment, d4_root_cause,"
        " d5_corrective, d6_implement, d7_prevent, d8_congratulate, status, owner,"
        " created_at, updated_at FROM CapaRecords WHERE defect_id = ? ORDER BY id DESC",
        -1, &stmt, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int(stmt, 1, defect_id);
    int count = 0, cap = 8;
    CapaRecord *arr = (CapaRecord *)calloc(cap, sizeof(CapaRecord));
    if (!arr) { sqlite3_finalize(stmt); return 0; }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (count >= cap) {
            cap *= 2;
            CapaRecord *tmp = (CapaRecord *)realloc(arr, cap * sizeof(CapaRecord));
            if (!tmp) break;
            arr = tmp;
        }
        capa_from_row(stmt, &arr[count]);
        count++;
    }
    sqlite3_finalize(stmt);
    *out = arr;
    return count;
}

int db_count_capa_for_defect(sqlite3 *db, int defect_id)
{
    if (!db || defect_id <= 0) return 0;
    sqlite3_stmt *stmt;
    int n = 0;
    if (sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM CapaRecords WHERE defect_id = ?",
                           -1, &stmt, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int(stmt, 1, defect_id);
    if (sqlite3_step(stmt) == SQLITE_ROW)
        n = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return n;
}

/* ──── Attachment Operations ──────────────────────────────────────────────── */

bool db_add_attachment(sqlite3 *db, int defect_id, const char *file_path, const char *uploaded_by)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "INSERT INTO Attachments (defect_id, file_path, uploaded_by) VALUES (?, ?, ?)",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_int(stmt, 1, defect_id);
    sqlite3_bind_text(stmt, 2, file_path, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 3, uploaded_by, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool db_delete_attachment(sqlite3 *db, int attachment_id)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, "DELETE FROM Attachments WHERE id = ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_int(stmt, 1, attachment_id);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

int db_fetch_attachments(sqlite3 *db, int defect_id, AttachmentEntry **attachments_out)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "SELECT id, defect_id, file_path, uploaded_by, uploaded_at FROM Attachments "
        "WHERE defect_id = ? ORDER BY uploaded_at DESC",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) { *attachments_out = NULL; return 0; }
    sqlite3_bind_int(stmt, 1, defect_id);

    int count = 0, cap = 16;
    AttachmentEntry *arr = (AttachmentEntry *)calloc(cap, sizeof(AttachmentEntry));
    if (!arr) { sqlite3_finalize(stmt); *attachments_out = NULL; return 0; }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (count >= cap) {
            cap *= 2;
            AttachmentEntry *tmp = (AttachmentEntry *)realloc(arr, cap * sizeof(AttachmentEntry));
            if (!tmp) break;
            arr = tmp;
        }
        arr[count].id = sqlite3_column_int(stmt, 0);
        arr[count].defect_id = sqlite3_column_int(stmt, 1);
        col_text(stmt, 2, arr[count].file_path, MAX_PATH_LEN);
        col_text(stmt, 3, arr[count].uploaded_by, MAX_INITIALS_LEN);
        col_text(stmt, 4, arr[count].uploaded_at, sizeof(arr[count].uploaded_at));
        count++;
    }
    sqlite3_finalize(stmt);
    *attachments_out = arr;
    return count;
}

int db_count_attachments(sqlite3 *db, int defect_id)
{
    sqlite3_stmt *stmt;
    int count = 0;
    int rc = sqlite3_prepare_v2(db,
        "SELECT COUNT(*) FROM Attachments WHERE defect_id = ?", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return 0;
    sqlite3_bind_int(stmt, 1, defect_id);
    if (sqlite3_step(stmt) == SQLITE_ROW) count = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return count;
}

/* ──── Audit Log ──────────────────────────────────────────────────────────── */

bool db_add_audit(sqlite3 *db, int defect_id, int stage_id, const char *action,
                  const char *user, const char *details)
{
    sqlite3_stmt *stmt = cached_stmt(db, CSTMT_ADD_AUDIT,
        "INSERT INTO AuditLog (defect_id, stage_id, action, user, details) VALUES (?,?,?,?,?)");
    if (!stmt) return false;
    if (defect_id > 0) sqlite3_bind_int(stmt, 1, defect_id);
    else sqlite3_bind_null(stmt, 1);
    if (stage_id > 0) sqlite3_bind_int(stmt, 2, stage_id);
    else sqlite3_bind_null(stmt, 2);
    sqlite3_bind_text(stmt, 3, action, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 4, user, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 5, details, -1, SQLITE_STATIC);
    /* Cached stmt: do NOT finalize. */
    return sqlite3_step(stmt) == SQLITE_DONE;
}

int db_fetch_audit_log(sqlite3 *db, AuditEntry **entries_out)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "SELECT id, defect_id, action, user, timestamp, details "
        "FROM AuditLog ORDER BY timestamp DESC",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) { *entries_out = NULL; return 0; }

    int count = 0, cap = 128;
    AuditEntry *arr = (AuditEntry *)calloc(cap, sizeof(AuditEntry));
    if (!arr) { sqlite3_finalize(stmt); *entries_out = NULL; return 0; }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (count >= cap) {
            cap *= 2;
            AuditEntry *tmp = (AuditEntry *)realloc(arr, cap * sizeof(AuditEntry));
            if (!tmp) break;
            arr = tmp;
        }
        arr[count].id = sqlite3_column_int(stmt, 0);
        arr[count].defect_id = sqlite3_column_int(stmt, 1);
        col_text(stmt, 2, arr[count].action, sizeof(arr[count].action));
        col_text(stmt, 3, arr[count].user, MAX_INITIALS_LEN);
        col_text(stmt, 4, arr[count].timestamp, sizeof(arr[count].timestamp));
        col_text(stmt, 5, arr[count].details, MAX_DETAIL_LEN);
        count++;
    }
    sqlite3_finalize(stmt);
    *entries_out = arr;
    return count;
}

/* ──── Production Records ─────────────────────────────────────────────────── */

int db_find_production_id(sqlite3 *db, int product_id, const char *custom_product,
                          const char *run_number)
{
    if (!db || !run_number || !*run_number) return 0;
    sqlite3_stmt *stmt = NULL;
    int id = 0;
    if (product_id > 0) {
        if (sqlite3_prepare_v2(db,
            "SELECT id FROM ProductionRecords "
            "WHERE batch_number = ? COLLATE NOCASE AND product_id = ? LIMIT 1",
            -1, &stmt, NULL) != SQLITE_OK)
            return 0;
        sqlite3_bind_text(stmt, 1, run_number, -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 2, product_id);
    } else {
        if (sqlite3_prepare_v2(db,
            "SELECT id FROM ProductionRecords "
            "WHERE batch_number = ? COLLATE NOCASE "
            "AND IFNULL(product_id, 0) = 0 "
            "AND IFNULL(custom_product, '') = ? COLLATE NOCASE LIMIT 1",
            -1, &stmt, NULL) != SQLITE_OK)
            return 0;
        sqlite3_bind_text(stmt, 1, run_number, -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 2, custom_product ? custom_product : "", -1, SQLITE_STATIC);
    }
    if (sqlite3_step(stmt) == SQLITE_ROW)
        id = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return id;
}

bool db_update_production_units(sqlite3 *db, int record_id, int units_produced)
{
    if (!db || record_id <= 0 || units_produced <= 0) return false;
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "UPDATE ProductionRecords SET units_produced = ? WHERE id = ?",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_int(stmt, 1, units_produced);
    sqlite3_bind_int(stmt, 2, record_id);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE && sqlite3_changes(db) > 0;
}

bool db_close_production_run(sqlite3 *db, int record_id)
{
    if (!db || record_id <= 0) return false;
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "UPDATE ProductionRecords SET status = 'Closed' WHERE id = ?",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    sqlite3_bind_int(stmt, 1, record_id);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE && sqlite3_changes(db) > 0;
}

bool db_add_production_record(sqlite3 *db, int product_id, const char *custom_product,
                               const char *run_number, int units_produced)
{
    if (!run_number || !*run_number || units_produced <= 0) return false;

    int existing = db_find_production_id(db, product_id, custom_product, run_number);
    if (existing > 0)
        return db_update_production_units(db, existing, units_produced);

    char ts[64];
    get_current_timestamp(ts, sizeof(ts));
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "INSERT INTO ProductionRecords (product_id, custom_product, batch_number, "
        "units_produced, production_date) VALUES (?,?,?,?,?)",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    if (product_id > 0) sqlite3_bind_int(stmt, 1, product_id);
    else sqlite3_bind_null(stmt, 1);
    sqlite3_bind_text(stmt, 2, custom_product, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 3, run_number, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 4, units_produced);
    sqlite3_bind_text(stmt, 5, ts, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

int db_fetch_production_records(sqlite3 *db, ProductionRecord **records_out)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "SELECT pr.id, pr.product_id, pr.custom_product, pr.batch_number, "
        "pr.units_produced, pr.production_date, COALESCE(pr.status, 'Open'), "
        "COALESCE(p.name, pr.custom_product) "
        "FROM ProductionRecords pr "
        "LEFT JOIN Products p ON pr.product_id = p.id "
        "ORDER BY pr.production_date DESC",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) { *records_out = NULL; return 0; }

    int count = 0, cap = 64;
    ProductionRecord *arr = (ProductionRecord *)calloc(cap, sizeof(ProductionRecord));
    if (!arr) { sqlite3_finalize(stmt); *records_out = NULL; return 0; }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (count >= cap) {
            cap *= 2;
            ProductionRecord *tmp = (ProductionRecord *)realloc(arr, cap * sizeof(ProductionRecord));
            if (!tmp) break;
            arr = tmp;
        }
        arr[count].id = sqlite3_column_int(stmt, 0);
        arr[count].product_id = sqlite3_column_int(stmt, 1);
        col_text(stmt, 2, arr[count].custom_product, MAX_NAME_LEN);
        col_text(stmt, 3, arr[count].run_number, MAX_RUN_LEN);
        arr[count].units_produced = sqlite3_column_int(stmt, 4);
        col_text(stmt, 5, arr[count].production_date, sizeof(arr[count].production_date));
        col_text(stmt, 6, arr[count].status, sizeof(arr[count].status));
        col_text(stmt, 7, arr[count].product_name, MAX_NAME_LEN);
        count++;
    }
    sqlite3_finalize(stmt);
    *records_out = arr;
    return count;
}

/* ──── Dashboard Metrics ──────────────────────────────────────────────────── */

/* Defect de matches production pr. pp/dp are Products joins on pr/de. */
#define SQL_RUN_PRODUCT_MATCH \
    "pr.batch_number = de.batch_number COLLATE NOCASE " \
    "AND de.batch_number IS NOT NULL AND TRIM(de.batch_number) != '' " \
    "AND (" \
    "  TRIM(COALESCE(dp.name, de.custom_product, '')) = '' " \
    "  OR TRIM(COALESCE(pp.name, pr.custom_product, '')) = '' " \
    "  OR COALESCE(pp.name, pr.custom_product, '') " \
    "     = COALESCE(dp.name, de.custom_product, '') COLLATE NOCASE" \
    ")"

#define SQL_EXISTS_RECORDED_RUN \
    "EXISTS (SELECT 1 FROM ProductionRecords pr " \
    " LEFT JOIN Products pp ON pr.product_id = pp.id " \
    " LEFT JOIN Products dp ON de.product_id = dp.id " \
    " WHERE " SQL_RUN_PRODUCT_MATCH ")"

static void append_date_clause(char *sql, size_t sql_sz, const char *col,
                               const char *date_from, const char *date_to)
{
    if (date_from && *date_from) {
        char buf[96];
        snprintf(buf, sizeof(buf), " AND %s >= ?", col);
        strncat(sql, buf, sql_sz - strlen(sql) - 1);
    }
    if (date_to && *date_to) {
        char buf[96];
        snprintf(buf, sizeof(buf), " AND %s <= ?", col);
        strncat(sql, buf, sql_sz - strlen(sql) - 1);
    }
}

static int query_int_repeat_dates(sqlite3 *db, const char *sql,
                                  const char *date_from, const char *date_to,
                                  int n_pairs)
{
    sqlite3_stmt *stmt;
    int v = 0;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK)
        return 0;
    int idx = 1;
    for (int i = 0; i < n_pairs; i++) {
        if (date_from && *date_from)
            sqlite3_bind_text(stmt, idx++, date_from, -1, SQLITE_STATIC);
        if (date_to && *date_to)
            sqlite3_bind_text(stmt, idx++, date_to, -1, SQLITE_STATIC);
    }
    if (sqlite3_step(stmt) == SQLITE_ROW)
        v = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return v;
}

static int query_int_bind_dates(sqlite3 *db, const char *sql,
                                const char *date_from, const char *date_to)
{
    return query_int_repeat_dates(db, sql, date_from, date_to, 1);
}

bool db_get_dashboard_metrics_ex(sqlite3 *db, const char *date_from, const char *date_to,
                                 DashboardMetrics *m)
{
    memset(m, 0, sizeof(DashboardMetrics));
    m->network_mode = g_db_network_mode;
    sqlite3_stmt *stmt;
    const char *df = (date_from && *date_from) ? date_from : NULL;
    const char *dt = (date_to && *date_to) ? date_to : NULL;

    char sql[MAX_QUERY_LEN];

    snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM DefectEntries de WHERE 1=1");
    append_date_clause(sql, sizeof(sql), "de.created_at", df, dt);
    m->total_count = query_int_bind_dates(db, sql, df, dt);

    snprintf(sql, sizeof(sql),
             "SELECT COUNT(*) FROM DefectEntries de WHERE de.status = 'Open'");
    append_date_clause(sql, sizeof(sql), "de.created_at", df, dt);
    m->open_count = query_int_bind_dates(db, sql, df, dt);

    snprintf(sql, sizeof(sql),
             "SELECT COUNT(*) FROM DefectEntries de "
             "WHERE de.status NOT IN ('Resolved','Scrapped')");
    append_date_clause(sql, sizeof(sql), "de.created_at", df, dt);
    m->open_work_count = query_int_bind_dates(db, sql, df, dt);

    snprintf(sql, sizeof(sql),
             "SELECT COUNT(*) FROM DefectEntries de WHERE de.status = 'Resolved'");
    append_date_clause(sql, sizeof(sql), "de.created_at", df, dt);
    m->resolved_count = query_int_bind_dates(db, sql, df, dt);

    snprintf(sql, sizeof(sql),
             "SELECT COUNT(*) FROM DefectEntries de WHERE de.severity = 'Critical'");
    append_date_clause(sql, sizeof(sql), "de.created_at", df, dt);
    m->critical_count = query_int_bind_dates(db, sql, df, dt);

    if (m->total_count > 0)
        m->resolution_rate = (double)m->resolved_count / m->total_count * 100.0;

    snprintf(sql, sizeof(sql),
        "SELECT COUNT(*) FROM DefectEntries de "
        "LEFT JOIN DefectCategories dc ON de.suspected_category_id = dc.id "
        "WHERE dc.name = 'Manufacturing Defect'");
    append_date_clause(sql, sizeof(sql), "de.created_at", df, dt);
    m->manufacturing_defects = query_int_bind_dates(db, sql, df, dt);

    snprintf(sql, sizeof(sql),
        "SELECT COUNT(*) FROM DefectEntries de "
        "LEFT JOIN DefectCategories dc ON de.suspected_category_id = dc.id "
        "WHERE dc.name = 'Label Defect'");
    append_date_clause(sql, sizeof(sql), "de.created_at", df, dt);
    m->label_defects = query_int_bind_dates(db, sql, df, dt);

    snprintf(sql, sizeof(sql),
        "SELECT COUNT(*) FROM DefectEntries de "
        "JOIN Stages sf ON de.stage_found_id = sf.id "
        "WHERE sf.type = 'test'");
    append_date_clause(sql, sizeof(sql), "de.created_at", df, dt);
    m->test_failures = query_int_bind_dates(db, sql, df, dt);

    snprintf(sql, sizeof(sql),
        "SELECT COUNT(*) FROM DefectEntries de WHERE de.status = 'In Progress'");
    append_date_clause(sql, sizeof(sql), "de.created_at", df, dt);
    m->rework_count = query_int_bind_dates(db, sql, df, dt);

    snprintf(sql, sizeof(sql),
        "SELECT AVG((julianday(COALESCE(closed_at, last_updated)) - julianday(created_at)) * 24.0) "
        "FROM DefectEntries de WHERE de.status = 'Resolved' "
        "AND de.created_at IS NOT NULL "
        "AND COALESCE(de.closed_at, de.last_updated) IS NOT NULL");
    append_date_clause(sql, sizeof(sql), "de.created_at", df, dt);
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        int idx = 1;
        if (df) sqlite3_bind_text(stmt, idx++, df, -1, SQLITE_STATIC);
        if (dt) sqlite3_bind_text(stmt, idx++, dt, -1, SQLITE_STATIC);
        if (sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_type(stmt, 0) != SQLITE_NULL)
            m->mttr_hours = sqlite3_column_double(stmt, 0);
        sqlite3_finalize(stmt);
    }

    snprintf(sql, sizeof(sql),
             "SELECT COALESCE(SUM(units_produced), 0) FROM ProductionRecords pr WHERE 1=1");
    append_date_clause(sql, sizeof(sql), "pr.production_date", df, dt);
    m->total_units_produced = query_int_bind_dates(db, sql, df, dt);

    /* Distinct serials on recorded runs, plus one failed unit per (run, product)
       that has no-serial defects. */
    char exists_run[1024];
    snprintf(exists_run, sizeof(exists_run),
        "EXISTS (SELECT 1 FROM ProductionRecords pr "
        " LEFT JOIN Products pp ON pr.product_id = pp.id "
        " LEFT JOIN Products dp ON de.product_id = dp.id "
        " WHERE " SQL_RUN_PRODUCT_MATCH);
    append_date_clause(exists_run, sizeof(exists_run), "pr.production_date", df, dt);
    strncat(exists_run, ")", sizeof(exists_run) - strlen(exists_run) - 1);

    int date_clauses = (df || dt) ? 1 : 0;

    snprintf(sql, sizeof(sql),
        "SELECT "
        " (SELECT COUNT(DISTINCT de.serial_number) FROM DefectEntries de "
        "   WHERE de.serial_number IS NOT NULL AND TRIM(de.serial_number) != '' "
        "     AND %s", exists_run);
    append_date_clause(sql, sizeof(sql), "de.created_at", df, dt);
    {
        char tail[1200];
        snprintf(tail, sizeof(tail),
            ") + "
            "(SELECT COUNT(*) FROM ("
            "  SELECT DISTINCT de.batch_number, COALESCE(dp.name, de.custom_product, '') "
            "  FROM DefectEntries de "
            "  LEFT JOIN Products dp ON de.product_id = dp.id "
            "  WHERE (de.serial_number IS NULL OR TRIM(de.serial_number) = '') "
            "    AND %s", exists_run);
        strncat(sql, tail, sizeof(sql) - strlen(sql) - 1);
    }
    append_date_clause(sql, sizeof(sql), "de.created_at", df, dt);
    strncat(sql, "))", sizeof(sql) - strlen(sql) - 1);
    /* 2 EXISTS + 2 created_at clauses when dates are set */
    m->units_with_defects = query_int_repeat_dates(db, sql, df, dt, date_clauses * 4);

    snprintf(sql, sizeof(sql),
        "SELECT COUNT(*) FROM DefectEntries de WHERE %s", exists_run);
    append_date_clause(sql, sizeof(sql), "de.created_at", df, dt);
    m->defects_on_recorded_runs = query_int_repeat_dates(db, sql, df, dt, date_clauses * 2);

    snprintf(sql, sizeof(sql),
        "SELECT COUNT(DISTINCT COALESCE(p.name, de.custom_product)) "
        "FROM DefectEntries de LEFT JOIN Products p ON de.product_id = p.id WHERE 1=1");
    append_date_clause(sql, sizeof(sql), "de.created_at", df, dt);
    m->unique_products_with_defects = query_int_bind_dates(db, sql, df, dt);

    {
        sqlite3_stmt *st2;
        if (sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM Products", -1, &st2, NULL) == SQLITE_OK) {
            if (sqlite3_step(st2) == SQLITE_ROW)
                m->unique_products_total = sqlite3_column_int(st2, 0);
            sqlite3_finalize(st2);
        }
    }

    if (m->total_units_produced > 0) {
        int good = m->total_units_produced - m->units_with_defects;
        if (good < 0) good = 0;
        m->first_pass_yield = (double)good / (double)m->total_units_produced * 100.0;
        m->dpmo = (double)m->defects_on_recorded_runs /
                  (double)m->total_units_produced * 1000000.0;
        m->defects_per_1000 = (double)m->defects_on_recorded_runs /
                              (double)m->total_units_produced * 1000.0;
    }

    snprintf(sql, sizeof(sql),
        "SELECT dp.component, COUNT(*) FROM DefectParts dp "
        "JOIN DefectEntries de ON de.id = dp.defect_id "
        "WHERE TRIM(COALESCE(dp.component, '')) != ''");
    append_date_clause(sql, sizeof(sql), "de.created_at", df, dt);
    strncat(sql, " GROUP BY dp.component COLLATE NOCASE "
                 "ORDER BY COUNT(*) DESC, dp.component COLLATE NOCASE LIMIT 1",
            sizeof(sql) - strlen(sql) - 1);
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        int idx = 1;
        if (df) sqlite3_bind_text(stmt, idx++, df, -1, SQLITE_STATIC);
        if (dt) sqlite3_bind_text(stmt, idx++, dt, -1, SQLITE_STATIC);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            const char *name = (const char *)sqlite3_column_text(stmt, 0);
            str_copy(m->top_component, name ? name : "", MAX_COMPONENT_LEN);
            m->top_component_count = sqlite3_column_int(stmt, 1);
        }
        sqlite3_finalize(stmt);
    }

    return true;
}

bool db_get_dashboard_metrics(sqlite3 *db, DashboardMetrics *m)
{
    return db_get_dashboard_metrics_ex(db, NULL, NULL, m);
}

/* ──── Analysis Aggregation ───────────────────────────────────────────────── */

static int field_is(const char *field, const char *name)
{
    return field && name && _stricmp(field, name) == 0;
}

static int field_is_part_row(const char *field)
{
    return field_is(field, "component") || field_is(field, "part_number");
}

int db_aggregate_defects(sqlite3 *db, const char *group_field,
                          const char *status_filter, const char *product_filter,
                          const char *serial_filter,
                          const char *date_from, const char *date_to,
                          AggregateRow **rows_out)
{
    char query[MAX_QUERY_LEN];
    const char *group_col;

    if (group_field && _stricmp(group_field, "severity") == 0)
        group_col = "de.severity";
    else if (group_field && _stricmp(group_field, "status") == 0)
        group_col = "de.status";
    else if (group_field && _stricmp(group_field, "category") == 0)
        group_col = "COALESCE(dc.name, de.custom_suspected_category)";
    else if (group_field && _stricmp(group_field, "stage") == 0)
        group_col = "COALESCE(sf.name, de.custom_stage_found)";
    else if (group_field && _stricmp(group_field, "source") == 0)
        group_col = "COALESCE(ss.name, de.custom_suspected_stage)";
    else if (field_is(group_field, "component"))
        group_col = "dp.component";
    else if (field_is(group_field, "part_number"))
        group_col = "dp.part_number";
    else if (field_is(group_field, "run"))
        group_col = "de.batch_number";
    else
        group_col = "COALESCE(p.name, de.custom_product)";

    snprintf(query, MAX_QUERY_LEN,
        "SELECT %s AS grp, COUNT(*) AS cnt FROM DefectEntries de "
        "%s"
        "LEFT JOIN Products p ON de.product_id = p.id "
        "LEFT JOIN DefectCategories dc ON de.suspected_category_id = dc.id "
        "LEFT JOIN Stages sf ON de.stage_found_id = sf.id "
        "LEFT JOIN Stages ss ON de.suspected_stage_id = ss.id "
        "WHERE 1=1 ",
        group_col,
        field_is_part_row(group_field)
            ? "JOIN DefectParts dp ON dp.defect_id = de.id "
            : "");

    if (field_is(group_field, "component")) {
        strncat(query, "AND TRIM(COALESCE(dp.component, '')) != '' ",
                MAX_QUERY_LEN - strlen(query) - 1);
    }
    if (field_is(group_field, "part_number")) {
        strncat(query, "AND TRIM(COALESCE(dp.part_number, '')) != '' ",
                MAX_QUERY_LEN - strlen(query) - 1);
    }
    if (field_is(group_field, "run")) {
        strncat(query, "AND TRIM(COALESCE(de.batch_number, '')) != '' ",
                MAX_QUERY_LEN - strlen(query) - 1);
    }

    int pc = 0;
    const char *pv[8] = {0};
    char serial_like[MAX_SERIAL_LEN * 2 + 4] = "";
    if (status_filter && *status_filter && _stricmp(status_filter, "All") != 0) {
        strncat(query, "AND de.status = ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = status_filter;
    }
    if (product_filter && *product_filter && _stricmp(product_filter, "All") != 0) {
        strncat(query, "AND COALESCE(p.name, de.custom_product) = ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = product_filter;
    }
    if (serial_filter && *serial_filter) {
        strncat(query, "AND de.serial_number LIKE ? ESCAPE '\\' COLLATE NOCASE ",
                MAX_QUERY_LEN - strlen(query) - 1);
        if (!sql_like_contains(serial_filter, serial_like, (int)sizeof(serial_like))) {
            *rows_out = NULL;
            return 0;
        }
        pv[pc++] = serial_like;
    }
    if (date_from && *date_from) {
        strncat(query, "AND de.created_at >= ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = date_from;
    }
    if (date_to && *date_to) {
        strncat(query, "AND de.created_at <= ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = date_to;
    }
    if (field_is(group_field, "component"))
        strncat(query, "GROUP BY dp.component COLLATE NOCASE ORDER BY cnt DESC",
                MAX_QUERY_LEN - strlen(query) - 1);
    else if (field_is(group_field, "part_number"))
        strncat(query, "GROUP BY dp.part_number COLLATE NOCASE ORDER BY cnt DESC",
                MAX_QUERY_LEN - strlen(query) - 1);
    else if (field_is(group_field, "run"))
        strncat(query, "GROUP BY de.batch_number COLLATE NOCASE ORDER BY cnt DESC",
                MAX_QUERY_LEN - strlen(query) - 1);
    else
        strncat(query, "GROUP BY grp ORDER BY cnt DESC", MAX_QUERY_LEN - strlen(query) - 1);

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, query, -1, &stmt, NULL);
    if (rc != SQLITE_OK) { *rows_out = NULL; return 0; }
    for (int i = 0; i < pc; i++)
        sqlite3_bind_text(stmt, i + 1, pv[i], -1, SQLITE_STATIC);

    int count = 0, cap = 64;
    AggregateRow *arr = (AggregateRow *)calloc(cap, sizeof(AggregateRow));
    if (!arr) { sqlite3_finalize(stmt); *rows_out = NULL; return 0; }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (count >= cap) {
            cap *= 2;
            AggregateRow *tmp = (AggregateRow *)realloc(arr, cap * sizeof(AggregateRow));
            if (!tmp) break;
            arr = tmp;
        }
        col_text(stmt, 0, arr[count].label, MAX_NAME_LEN);
        arr[count].count = sqlite3_column_int(stmt, 1);
        count++;
    }
    sqlite3_finalize(stmt);
    *rows_out = arr;
    return count;
}

/* Aggregate suspected sources combining both stage and category (matches Python behavior) */
int db_aggregate_suspected_sources(sqlite3 *db,
                                    const char *status_filter, const char *product_filter,
                                    const char *serial_filter,
                                    const char *date_from, const char *date_to,
                                    AggregateRow **rows_out)
{
    /* Query fetches both suspected stage and category for each defect,
     * then we combine them client-side with "Stage:" and "Category:" prefixes */
    char query[MAX_QUERY_LEN];
    snprintf(query, MAX_QUERY_LEN,
        "SELECT COALESCE(ss.name, de.custom_suspected_stage) AS stage_name, "
        "       COALESCE(dc.name, de.custom_suspected_category) AS category_name "
        "FROM DefectEntries de "
        "LEFT JOIN Products p ON de.product_id = p.id "
        "LEFT JOIN Stages ss ON de.suspected_stage_id = ss.id "
        "LEFT JOIN DefectCategories dc ON de.suspected_category_id = dc.id "
        "WHERE 1=1 ");

    int pc = 0;
    const char *pv[8] = {0};
    char serial_like[MAX_SERIAL_LEN * 2 + 4] = "";
    if (status_filter && *status_filter && _stricmp(status_filter, "All") != 0) {
        strncat(query, "AND de.status = ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = status_filter;
    }
    if (product_filter && *product_filter && _stricmp(product_filter, "All") != 0) {
        strncat(query, "AND COALESCE(p.name, de.custom_product) = ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = product_filter;
    }
    if (serial_filter && *serial_filter) {
        strncat(query, "AND de.serial_number LIKE ? ESCAPE '\\' COLLATE NOCASE ",
                MAX_QUERY_LEN - strlen(query) - 1);
        if (!sql_like_contains(serial_filter, serial_like, (int)sizeof(serial_like))) {
            *rows_out = NULL;
            return 0;
        }
        pv[pc++] = serial_like;
    }
    if (date_from && *date_from) {
        strncat(query, "AND de.created_at >= ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = date_from;
    }
    if (date_to && *date_to) {
        strncat(query, "AND de.created_at <= ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = date_to;
    }

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, query, -1, &stmt, NULL);
    if (rc != SQLITE_OK) { *rows_out = NULL; return 0; }
    for (int i = 0; i < pc; i++)
        sqlite3_bind_text(stmt, i + 1, pv[i], -1, SQLITE_STATIC);

    /* Tally counts client-side, combining stage and category with prefixes */
    typedef struct { char label[MAX_NAME_LEN]; int count; } TallyEntry;
    int tally_count = 0, tally_cap = 64;
    TallyEntry *tally = (TallyEntry *)calloc(tally_cap, sizeof(TallyEntry));
    if (!tally) { sqlite3_finalize(stmt); *rows_out = NULL; return 0; }

    int blank = 0;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *stage = (const char *)sqlite3_column_text(stmt, 0);
        const char *category = (const char *)sqlite3_column_text(stmt, 1);
        bool tagged = false;

        /* Add stage entry if non-null and non-"Unknown" */
        if (stage && *stage && _stricmp(stage, "Unknown") != 0) {
            tagged = true;
            char key[MAX_NAME_LEN];
            snprintf(key, sizeof(key), "Stage: %s", stage);
            int found = -1;
            for (int j = 0; j < tally_count; j++) {
                if (_stricmp(tally[j].label, key) == 0) { found = j; break; }
            }
            if (found >= 0) {
                tally[found].count++;
            } else {
                if (tally_count >= tally_cap) {
                    tally_cap *= 2;
                    TallyEntry *tmp = (TallyEntry *)realloc(tally, tally_cap * sizeof(TallyEntry));
                    if (!tmp) break;
                    tally = tmp;
                }
                strncpy(tally[tally_count].label, key, MAX_NAME_LEN - 1);
                tally[tally_count].label[MAX_NAME_LEN - 1] = '\0';
                tally[tally_count].count = 1;
                tally_count++;
            }
        }

        /* Add category entry if non-null and non-"Unknown" */
        if (category && *category && _stricmp(category, "Unknown") != 0) {
            tagged = true;
            char key[MAX_NAME_LEN];
            snprintf(key, sizeof(key), "Category: %s", category);
            int found = -1;
            for (int j = 0; j < tally_count; j++) {
                if (_stricmp(tally[j].label, key) == 0) { found = j; break; }
            }
            if (found >= 0) {
                tally[found].count++;
            } else {
                if (tally_count >= tally_cap) {
                    tally_cap *= 2;
                    TallyEntry *tmp = (TallyEntry *)realloc(tally, tally_cap * sizeof(TallyEntry));
                    if (!tmp) break;
                    tally = tmp;
                }
                strncpy(tally[tally_count].label, key, MAX_NAME_LEN - 1);
                tally[tally_count].label[MAX_NAME_LEN - 1] = '\0';
                tally[tally_count].count = 1;
                tally_count++;
            }
        }
        if (!tagged) blank++;
    }
    sqlite3_finalize(stmt);

    /* Unassigned defects are a real bucket. An empty result stays empty
       (a fake "None" of 1 used to inflate the pie when nothing matched). */
    if (blank > 0) {
        if (tally_count >= tally_cap) {
            tally_cap += 1;
            TallyEntry *tmp = (TallyEntry *)realloc(tally, tally_cap * sizeof(TallyEntry));
            if (tmp) tally = tmp;
        }
        if (tally && tally_count < tally_cap) {
            strncpy(tally[tally_count].label, "None", MAX_NAME_LEN - 1);
            tally[tally_count].label[MAX_NAME_LEN - 1] = '\0';
            tally[tally_count].count = blank;
            tally_count++;
        }
    }
    if (tally_count == 0) {
        free(tally);
        *rows_out = NULL;
        return 0;
    }

    /* Largest slices first so a 32-item pie is the head of the list, not insertion order. */
    for (int i = 0; i < tally_count; i++) {
        int best = i;
        for (int j = i + 1; j < tally_count; j++) {
            if (tally[j].count > tally[best].count)
                best = j;
        }
        if (best != i) {
            TallyEntry swap = tally[i];
            tally[i] = tally[best];
            tally[best] = swap;
        }
    }

    /* Convert tally to AggregateRow output */
    AggregateRow *arr = (AggregateRow *)calloc(tally_count, sizeof(AggregateRow));
    if (!arr) { free(tally); *rows_out = NULL; return 0; }
    for (int i = 0; i < tally_count; i++) {
        strncpy(arr[i].label, tally[i].label, MAX_NAME_LEN - 1);
        arr[i].label[MAX_NAME_LEN - 1] = '\0';
        arr[i].count = tally[i].count;
    }
    free(tally);
    *rows_out = arr;
    return tally_count;
}

static const char *field_to_sql_col(const char *field)
{
    if (!field) return NULL;
    if (_stricmp(field, "severity") == 0) return "de.severity";
    if (_stricmp(field, "status") == 0) return "de.status";
    if (_stricmp(field, "category") == 0) return "COALESCE(dc.name, de.custom_suspected_category)";
    if (_stricmp(field, "stage") == 0) return "COALESCE(sf.name, de.custom_stage_found)";
    if (_stricmp(field, "source") == 0) return "COALESCE(ss.name, de.custom_suspected_stage)";
    if (_stricmp(field, "component") == 0) return "dp.component";
    if (_stricmp(field, "part_number") == 0) return "dp.part_number";
    if (_stricmp(field, "run") == 0) return "de.batch_number";
    return "COALESCE(p.name, de.custom_product)";
}

int db_aggregate_defects_ex(sqlite3 *db, const char *group_field,
                             const char *secondary_field,
                             const char *status_filter, const char *product_filter,
                             const char *severity_filter, const char *category_filter,
                             const char *date_from, const char *date_to,
                             bool closed_runs_only,
                             AggregateRow **rows_out)
{
    char query[MAX_QUERY_LEN];
    const char *group_col = field_to_sql_col(group_field);
    bool has_secondary = (secondary_field && *secondary_field);
    const char *sec_col = has_secondary ? field_to_sql_col(secondary_field) : NULL;
    int use_parts = field_is_part_row(group_field) ||
                    (has_secondary && field_is_part_row(secondary_field));
    const char *parts_join = use_parts
        ? "JOIN DefectParts dp ON dp.defect_id = de.id "
        : "";

    if (has_secondary) {
        snprintf(query, MAX_QUERY_LEN,
            "SELECT %s || ' / ' || %s AS grp, COUNT(*) AS cnt FROM DefectEntries de "
            "%s"
            "LEFT JOIN Products p ON de.product_id = p.id "
            "LEFT JOIN DefectCategories dc ON de.suspected_category_id = dc.id "
            "LEFT JOIN Stages sf ON de.stage_found_id = sf.id "
            "LEFT JOIN Stages ss ON de.suspected_stage_id = ss.id "
            "WHERE 1=1 ", group_col, sec_col, parts_join);
    } else {
        snprintf(query, MAX_QUERY_LEN,
            "SELECT %s AS grp, COUNT(*) AS cnt FROM DefectEntries de "
            "%s"
            "LEFT JOIN Products p ON de.product_id = p.id "
            "LEFT JOIN DefectCategories dc ON de.suspected_category_id = dc.id "
            "LEFT JOIN Stages sf ON de.stage_found_id = sf.id "
            "LEFT JOIN Stages ss ON de.suspected_stage_id = ss.id "
            "WHERE 1=1 ", group_col, parts_join);
    }

    if (field_is(group_field, "component") ||
        (has_secondary && field_is(secondary_field, "component"))) {
        strncat(query, "AND TRIM(COALESCE(dp.component, '')) != '' ",
                MAX_QUERY_LEN - strlen(query) - 1);
    }
    if (field_is(group_field, "part_number") ||
        (has_secondary && field_is(secondary_field, "part_number"))) {
        strncat(query, "AND TRIM(COALESCE(dp.part_number, '')) != '' ",
                MAX_QUERY_LEN - strlen(query) - 1);
    }
    if (field_is(group_field, "run") ||
        (has_secondary && field_is(secondary_field, "run"))) {
        strncat(query, "AND TRIM(COALESCE(de.batch_number, '')) != '' ",
                MAX_QUERY_LEN - strlen(query) - 1);
    }

    int pc = 0;
    const char *pv[8] = {0};
    if (status_filter && *status_filter && _stricmp(status_filter, "All") != 0) {
        strncat(query, "AND de.status = ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = status_filter;
    }
    if (product_filter && *product_filter && _stricmp(product_filter, "All") != 0) {
        strncat(query, "AND COALESCE(p.name, de.custom_product) = ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = product_filter;
    }
    if (severity_filter && *severity_filter && _stricmp(severity_filter, "All") != 0) {
        strncat(query, "AND de.severity = ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = severity_filter;
    }
    if (closed_runs_only) {
        strncat(query,
            "AND EXISTS (SELECT 1 FROM ProductionRecords pr "
            " LEFT JOIN Products pp ON pr.product_id = pp.id "
            " LEFT JOIN Products dp ON de.product_id = dp.id "
            " WHERE pr.status = 'Closed' AND " SQL_RUN_PRODUCT_MATCH ") ",
            MAX_QUERY_LEN - strlen(query) - 1);
    }
    if (category_filter && *category_filter && _stricmp(category_filter, "All") != 0) {
        strncat(query, "AND COALESCE(dc.name, de.custom_suspected_category) = ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = category_filter;
    }
    if (date_from && *date_from) {
        strncat(query, "AND de.created_at >= ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = date_from;
    }
    if (date_to && *date_to) {
        strncat(query, "AND de.created_at <= ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = date_to;
    }
    strncat(query, "GROUP BY grp ORDER BY cnt DESC", MAX_QUERY_LEN - strlen(query) - 1);

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, query, -1, &stmt, NULL);
    if (rc != SQLITE_OK) { *rows_out = NULL; return 0; }
    for (int i = 0; i < pc; i++)
        sqlite3_bind_text(stmt, i + 1, pv[i], -1, SQLITE_STATIC);

    int count = 0, cap = 64;
    AggregateRow *arr = (AggregateRow *)calloc(cap, sizeof(AggregateRow));
    if (!arr) { sqlite3_finalize(stmt); *rows_out = NULL; return 0; }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (count >= cap) {
            cap *= 2;
            AggregateRow *tmp = (AggregateRow *)realloc(arr, cap * sizeof(AggregateRow));
            if (!tmp) break;
            arr = tmp;
        }
        col_text(stmt, 0, arr[count].label, MAX_NAME_LEN);
        arr[count].count = sqlite3_column_int(stmt, 1);
        count++;
    }
    sqlite3_finalize(stmt);
    *rows_out = arr;
    return count;
}

/* ──── Time-Series Aggregation ────────────────────────────────────────────── */

int db_aggregate_defects_by_time(sqlite3 *db, const char *granularity,
                                  const char *status_filter, const char *product_filter,
                                  const char *serial_filter,
                                  const char *date_from, const char *date_to,
                                  const char *severity_filter, const char *category_filter,
                                  bool closed_runs_only,
                                  TimeSeriesRow **rows_out)
{
    const char *time_fmt;
    int weekly = 0;
    if (granularity && _stricmp(granularity, "monthly") == 0)
        time_fmt = "%Y-%m";
    else if (granularity && _stricmp(granularity, "weekly") == 0) {
        time_fmt = "";
        weekly = 1;
    } else
        time_fmt = "%Y-%m-%d";

    /* Shop week starts Monday. %w is 0=Sunday, so days back to Monday
       is (wday + 6) % 7. The label sorts as text because the date is padded. */
    const char *week_expr =
        "'Wk ' || date(de.created_at, '-' || "
        "((cast(strftime('%w', de.created_at) as integer) + 6) % 7) || ' days')";
    char period_buf[64];
    const char *period_sql;
    if (weekly)
        period_sql = week_expr;
    else {
        snprintf(period_buf, sizeof(period_buf), "strftime('%s', de.created_at)", time_fmt);
        period_sql = period_buf;
    }

    char query[MAX_QUERY_LEN];
    snprintf(query, MAX_QUERY_LEN,
        "SELECT %s AS period, COUNT(*) AS cnt "
        "FROM DefectEntries de "
        "LEFT JOIN Products p ON de.product_id = p.id "
        "LEFT JOIN DefectCategories dc ON de.suspected_category_id = dc.id "
        "WHERE 1=1 ", period_sql);

    int pc = 0;
    const char *pv[8] = {0};
    char serial_like[MAX_SERIAL_LEN * 2 + 4] = "";
    if (status_filter && *status_filter && _stricmp(status_filter, "All") != 0) {
        strncat(query, "AND de.status = ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = status_filter;
    }
    if (product_filter && *product_filter && _stricmp(product_filter, "All") != 0) {
        strncat(query, "AND COALESCE(p.name, de.custom_product) = ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = product_filter;
    }
    if (severity_filter && *severity_filter && _stricmp(severity_filter, "All") != 0) {
        strncat(query, "AND de.severity = ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = severity_filter;
    }
    if (category_filter && *category_filter && _stricmp(category_filter, "All") != 0) {
        strncat(query, "AND COALESCE(dc.name, de.custom_suspected_category) = ? ",
                MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = category_filter;
    }
    if (serial_filter && *serial_filter) {
        strncat(query, "AND de.serial_number LIKE ? ESCAPE '\\' COLLATE NOCASE ",
                MAX_QUERY_LEN - strlen(query) - 1);
        if (!sql_like_contains(serial_filter, serial_like, (int)sizeof(serial_like))) {
            *rows_out = NULL;
            return 0;
        }
        pv[pc++] = serial_like;
    }
    if (date_from && *date_from) {
        strncat(query, "AND de.created_at >= ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = date_from;
    }
    if (date_to && *date_to) {
        strncat(query, "AND de.created_at <= ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = date_to;
    }
    if (closed_runs_only) {
        strncat(query,
            "AND EXISTS (SELECT 1 FROM ProductionRecords pr "
            " LEFT JOIN Products pp ON pr.product_id = pp.id "
            " LEFT JOIN Products dp ON de.product_id = dp.id "
            " WHERE pr.status = 'Closed' AND " SQL_RUN_PRODUCT_MATCH ") ",
            MAX_QUERY_LEN - strlen(query) - 1);
    }
    strncat(query, "GROUP BY period ORDER BY period ASC", MAX_QUERY_LEN - strlen(query) - 1);

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, query, -1, &stmt, NULL);
    if (rc != SQLITE_OK) { *rows_out = NULL; return 0; }
    for (int i = 0; i < pc; i++)
        sqlite3_bind_text(stmt, i + 1, pv[i], -1, SQLITE_STATIC);

    int count = 0, cap = 64;
    TimeSeriesRow *arr = (TimeSeriesRow *)calloc(cap, sizeof(TimeSeriesRow));
    if (!arr) { sqlite3_finalize(stmt); *rows_out = NULL; return 0; }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (count >= cap) {
            cap *= 2;
            TimeSeriesRow *tmp = (TimeSeriesRow *)realloc(arr, cap * sizeof(TimeSeriesRow));
            if (!tmp) break;
            arr = tmp;
        }
        col_text(stmt, 0, arr[count].period, sizeof(arr[count].period));
        arr[count].count = sqlite3_column_int(stmt, 1);
        count++;
    }
    sqlite3_finalize(stmt);
    *rows_out = arr;
    return count;
}

static const char *time_group_label_sql(const char *field, int *use_parts)
{
    if (use_parts) *use_parts = 0;
    if (field_is(field, "component")) {
        if (use_parts) *use_parts = 1;
        return "dp.component";
    }
    if (field_is(field, "part_number")) {
        if (use_parts) *use_parts = 1;
        return "dp.part_number";
    }
    if (field_is(field, "run")) return "de.batch_number";
    if (field_is(field, "severity")) return "de.severity";
    if (field_is(field, "status")) return "de.status";
    if (field_is(field, "category"))
        return "COALESCE(dc.name, de.custom_suspected_category)";
    if (field_is(field, "stage"))
        return "COALESCE(sf.name, de.custom_stage_found)";
    if (field_is(field, "source"))
        return "COALESCE(ss.name, de.custom_suspected_stage)";
    return "COALESCE(p.name, de.custom_product)";
}

int db_aggregate_time_by_group(sqlite3 *db, const char *granularity,
                               const char *status_filter, const char *product_filter,
                               const char *serial_filter,
                               const char *date_from, const char *date_to,
                               const char *severity_filter, const char *category_filter,
                               bool closed_runs_only, const char *group_field,
                               TimeGroupRow **rows_out)
{
    const char *time_fmt;
    int weekly = 0;
    int use_parts = 0;
    const char *label_sql;
    const char *week_expr =
        "'Wk ' || date(de.created_at, '-' || "
        "((cast(strftime('%w', de.created_at) as integer) + 6) % 7) || ' days')";
    char period_buf[64];
    const char *period_sql;
    char query[MAX_QUERY_LEN];
    int pc = 0;
    const char *pv[8] = {0};
    char serial_like[MAX_SERIAL_LEN * 2 + 4] = "";
    sqlite3_stmt *stmt;
    int rc, count = 0, cap = 64;
    TimeGroupRow *arr;

    if (rows_out) *rows_out = NULL;
    if (!db || !rows_out) return 0;

    if (granularity && _stricmp(granularity, "monthly") == 0)
        time_fmt = "%Y-%m";
    else if (granularity && _stricmp(granularity, "weekly") == 0) {
        time_fmt = "";
        weekly = 1;
    } else
        time_fmt = "%Y-%m-%d";

    if (weekly)
        period_sql = week_expr;
    else {
        snprintf(period_buf, sizeof(period_buf), "strftime('%s', de.created_at)", time_fmt);
        period_sql = period_buf;
    }
    label_sql = time_group_label_sql(group_field, &use_parts);

    snprintf(query, MAX_QUERY_LEN,
        "SELECT %s AS period, %s AS label, COUNT(*) AS cnt "
        "FROM DefectEntries de "
        "%s"
        "LEFT JOIN Products p ON de.product_id = p.id "
        "LEFT JOIN DefectCategories dc ON de.suspected_category_id = dc.id "
        "LEFT JOIN Stages sf ON de.stage_found_id = sf.id "
        "LEFT JOIN Stages ss ON de.suspected_stage_id = ss.id "
        "WHERE TRIM(COALESCE(%s, '')) != '' ",
        period_sql, label_sql,
        use_parts ? "JOIN DefectParts dp ON dp.defect_id = de.id " : "",
        label_sql);

    if (status_filter && *status_filter && _stricmp(status_filter, "All") != 0) {
        strncat(query, "AND de.status = ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = status_filter;
    }
    if (product_filter && *product_filter && _stricmp(product_filter, "All") != 0) {
        strncat(query, "AND COALESCE(p.name, de.custom_product) = ? ",
                MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = product_filter;
    }
    if (severity_filter && *severity_filter && _stricmp(severity_filter, "All") != 0) {
        strncat(query, "AND de.severity = ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = severity_filter;
    }
    if (category_filter && *category_filter && _stricmp(category_filter, "All") != 0) {
        strncat(query, "AND COALESCE(dc.name, de.custom_suspected_category) = ? ",
                MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = category_filter;
    }
    if (serial_filter && *serial_filter) {
        strncat(query, "AND de.serial_number LIKE ? ESCAPE '\\' COLLATE NOCASE ",
                MAX_QUERY_LEN - strlen(query) - 1);
        if (!sql_like_contains(serial_filter, serial_like, (int)sizeof(serial_like)))
            return 0;
        pv[pc++] = serial_like;
    }
    if (date_from && *date_from) {
        strncat(query, "AND de.created_at >= ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = date_from;
    }
    if (date_to && *date_to) {
        strncat(query, "AND de.created_at <= ? ", MAX_QUERY_LEN - strlen(query) - 1);
        pv[pc++] = date_to;
    }
    if (closed_runs_only) {
        strncat(query,
            "AND EXISTS (SELECT 1 FROM ProductionRecords pr "
            " LEFT JOIN Products pp ON pr.product_id = pp.id "
            " LEFT JOIN Products dp2 ON de.product_id = dp2.id "
            " WHERE pr.status = 'Closed' AND "
            "pr.batch_number = de.batch_number COLLATE NOCASE "
            "AND de.batch_number IS NOT NULL AND TRIM(de.batch_number) != '' "
            "AND ("
            "  TRIM(COALESCE(dp2.name, de.custom_product, '')) = '' "
            "  OR TRIM(COALESCE(pp.name, pr.custom_product, '')) = '' "
            "  OR COALESCE(pp.name, pr.custom_product, '') "
            "     = COALESCE(dp2.name, de.custom_product, '') COLLATE NOCASE"
            ")) ",
            MAX_QUERY_LEN - strlen(query) - 1);
    }
    strncat(query, "GROUP BY period, label COLLATE NOCASE ORDER BY period ASC, cnt DESC",
            MAX_QUERY_LEN - strlen(query) - 1);

    rc = sqlite3_prepare_v2(db, query, -1, &stmt, NULL);
    if (rc != SQLITE_OK) return 0;
    for (int i = 0; i < pc; i++)
        sqlite3_bind_text(stmt, i + 1, pv[i], -1, SQLITE_STATIC);

    arr = (TimeGroupRow *)calloc((size_t)cap, sizeof(TimeGroupRow));
    if (!arr) { sqlite3_finalize(stmt); return 0; }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (count >= cap) {
            TimeGroupRow *tmp;
            cap *= 2;
            tmp = (TimeGroupRow *)realloc(arr, (size_t)cap * sizeof(TimeGroupRow));
            if (!tmp) break;
            arr = tmp;
        }
        col_text(stmt, 0, arr[count].period, (int)sizeof(arr[count].period));
        col_text(stmt, 1, arr[count].label, (int)sizeof(arr[count].label));
        arr[count].count = sqlite3_column_int(stmt, 2);
        count++;
    }
    sqlite3_finalize(stmt);
    *rows_out = arr;
    return count;
}

/* ──── Aging Report ───────────────────────────────────────────────────────── */

int db_fetch_aging_report(sqlite3 *db, AgingRow **rows_out)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "SELECT de.id, COALESCE(p.name, de.custom_product), de.serial_number, "
        "de.status, de.created_at "
        "FROM DefectEntries de "
        "LEFT JOIN Products p ON de.product_id = p.id "
        "WHERE de.status != 'Resolved' AND de.status != 'Scrapped' "
        "ORDER BY de.created_at ASC",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) { *rows_out = NULL; return 0; }

    int count = 0, cap = 128;
    AgingRow *arr = (AgingRow *)calloc(cap, sizeof(AgingRow));
    if (!arr) { sqlite3_finalize(stmt); *rows_out = NULL; return 0; }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (count >= cap) {
            cap *= 2;
            AgingRow *tmp = (AgingRow *)realloc(arr, cap * sizeof(AgingRow));
            if (!tmp) break;
            arr = tmp;
        }
        arr[count].id = sqlite3_column_int(stmt, 0);
        col_text(stmt, 1, arr[count].product, MAX_NAME_LEN);
        col_text(stmt, 2, arr[count].serial_number, MAX_SERIAL_LEN);
        col_text(stmt, 3, arr[count].status, sizeof(arr[count].status));
        col_text(stmt, 4, arr[count].created_at, sizeof(arr[count].created_at));
        arr[count].age_days = days_between(arr[count].created_at);
        count++;
    }
    sqlite3_finalize(stmt);
    *rows_out = arr;
    return count;
}

/* ──── Backup/Restore ─────────────────────────────────────────────────────── */

bool db_backup_online(sqlite3 *db, const char *backup_path)
{
    if (!db || !backup_path || !*backup_path) return false;

    sqlite3 *dest = NULL;
    if (sqlite3_open(backup_path, &dest) != SQLITE_OK) {
        if (dest) sqlite3_close(dest);
        log_error("db_backup_online: cannot create %s", backup_path);
        return false;
    }

    sqlite3_backup *bak = sqlite3_backup_init(dest, "main", db, "main");
    if (!bak) {
        log_error("db_backup_online: init failed: %s", sqlite3_errmsg(dest));
        sqlite3_close(dest);
        return false;
    }

    int rc;
    do {
        rc = sqlite3_backup_step(bak, 100);
        if (rc == SQLITE_BUSY || rc == SQLITE_LOCKED)
            Sleep(50);
    } while (rc == SQLITE_OK || rc == SQLITE_BUSY || rc == SQLITE_LOCKED);

    sqlite3_backup_finish(bak);
    bool ok = (rc == SQLITE_DONE);
    if (!ok)
        log_error("db_backup_online: step failed rc=%d: %s", rc, sqlite3_errmsg(dest));
    sqlite3_close(dest);
    return ok;
}

bool db_backup(const char *db_path, const char *backup_path)
{
    /* Legacy file-copy path — prefer db_backup_online when a live handle exists. */
    return copy_file_safe(db_path, backup_path);
}

bool db_integrity_check(sqlite3 *db)
{
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, "PRAGMA integrity_check", -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    bool ok = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *result = (const char *)sqlite3_column_text(stmt, 0);
        ok = (result && _stricmp(result, "ok") == 0);
    }
    sqlite3_finalize(stmt);
    return ok;
}

int db_fetch_defect_rates_by_run(sqlite3 *db, RunRateRow **rows_out)
{
    *rows_out = NULL;
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db,
        "SELECT pr.batch_number, "
        "COALESCE(p.name, pr.custom_product, ''), "
        "pr.units_produced, pr.status, pr.production_date, "
        "(SELECT COUNT(*) FROM DefectEntries de "
        " LEFT JOIN Products dp ON de.product_id = dp.id "
        " WHERE de.batch_number = pr.batch_number COLLATE NOCASE "
        "   AND pr.batch_number IS NOT NULL AND TRIM(pr.batch_number) != '' "
        "   AND (TRIM(COALESCE(dp.name, de.custom_product, '')) = '' "
        "        OR TRIM(COALESCE(p.name, pr.custom_product, '')) = '' "
        "        OR COALESCE(p.name, pr.custom_product, '') "
        "           = COALESCE(dp.name, de.custom_product, '') COLLATE NOCASE)) "
        "FROM ProductionRecords pr "
        "LEFT JOIN Products p ON pr.product_id = p.id "
        "ORDER BY pr.production_date DESC, pr.id DESC",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) return 0;

    int count = 0, cap = 64;
    RunRateRow *arr = (RunRateRow *)calloc(cap, sizeof(RunRateRow));
    if (!arr) { sqlite3_finalize(stmt); return 0; }

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (count >= cap) {
            cap *= 2;
            RunRateRow *tmp = (RunRateRow *)realloc(arr, cap * sizeof(RunRateRow));
            if (!tmp) break;
            arr = tmp;
        }
        memset(&arr[count], 0, sizeof(RunRateRow));
        col_text(stmt, 0, arr[count].run_number, MAX_RUN_LEN);
        col_text(stmt, 1, arr[count].product_name, MAX_NAME_LEN);
        arr[count].units_produced = sqlite3_column_int(stmt, 2);
        col_text(stmt, 3, arr[count].status, sizeof(arr[count].status));
        col_text(stmt, 4, arr[count].production_date, sizeof(arr[count].production_date));
        arr[count].defect_count = sqlite3_column_int(stmt, 5);
        if (arr[count].units_produced > 0)
            arr[count].defects_per_1000 =
                (double)arr[count].defect_count / (double)arr[count].units_produced * 1000.0;
        else
            arr[count].defects_per_1000 = 0.0;
        count++;
    }
    sqlite3_finalize(stmt);
    *rows_out = arr;
    return count;
}

/* Busy handler: retry while posting a status-bar toast (ctx = HWND status bar). */
static int db_busy_notify_cb(void *ptr, int count)
{
    HWND statusbar = (HWND)ptr;
    if (statusbar && IsWindow(statusbar) && (count == 1 || (count % 10) == 0)) {
        char msg[96];
        snprintf(msg, sizeof(msg), " Waiting for another user… (try %d)", count);
        SendMessageA(statusbar, SB_SETTEXTA, 2, (LPARAM)msg);
    }
    /* ~30s max at 50ms steps */
    if (count > 600)
        return 0;
    Sleep(50);
    return 1;
}

void db_install_busy_notify(sqlite3 *db, void *statusbar_hwnd)
{
    if (!db) return;
    /* Interactive retries + status bar toast (ctx = status bar HWND) */
    sqlite3_busy_handler(db, db_busy_notify_cb, statusbar_hwnd);
}
