#include "database.h"

// db_init: Open DB, set FK, init caches to 0/NULL, call create/initialize/clean

void db_close(DefectTrackerDB *db_ctx) {
    // Free caches
    for (int i = 0; i < db_ctx->products_count; i++) free(db_ctx->products_cache[i]);
    free(db_ctx->products_cache);
    // ... categories, statuses
    free(db_ctx->current_user);
    free(db_ctx->user_role);
    sqlite3_close(db_ctx->db);
    free(db_ctx);
}

int get_migration_version(sqlite3 *db) {
    // Full as in earlier
}

// create_tables: Full SQL array for v1, then loop for v2-8 with specific SQL (e.g., for v7: check column, migrate comments to DefectUpdates, recreate table without comments column)
void create_tables(DefectTrackerDB *db_ctx) {
    int version = get_migration_version(db_ctx->db);
    if (version < 1) {
        const char *sql_v1[] = {
            "CREATE TABLE IF NOT EXISTS Products (id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL UNIQUE)",
            "CREATE TABLE IF NOT EXISTS Stages (id INTEGER PRIMARY KEY AUTOINCREMENT, product_id INTEGER NOT NULL, name TEXT NOT NULL, type TEXT NOT NULL CHECK(type IN ('assembly', 'test', 'inspection')), stage_order INTEGER NOT NULL, FOREIGN KEY (product_id) REFERENCES Products(id) ON DELETE CASCADE, UNIQUE(product_id, name))",
            "CREATE TABLE IF NOT EXISTS DefectCategories (id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL UNIQUE)",
            "CREATE TABLE IF NOT EXISTS Users (initials TEXT PRIMARY KEY, role TEXT NOT NULL CHECK(role IN ('Admin', 'Manager', 'Technician', 'Assembler')))",
            "CREATE TABLE IF NOT EXISTS DefectStatuses (id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL UNIQUE)",
            "CREATE TABLE IF NOT EXISTS DefectEntries (id INTEGER PRIMARY KEY AUTOINCREMENT, product_id INTEGER, custom_product TEXT, stage_found_id INTEGER, custom_stage_found TEXT, suspected_stage_id INTEGER, custom_suspected_stage TEXT, suspected_category_id INTEGER, custom_suspected_category TEXT, severity TEXT NOT NULL CHECK(severity IN ('Minor', 'Major', 'Critical')), serial_number TEXT, batch_number TEXT, initials TEXT NOT NULL, created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP, status TEXT NOT NULL, last_updated TIMESTAMP, updated_by TEXT, FOREIGN KEY (product_id) REFERENCES Products(id) ON DELETE SET NULL, FOREIGN KEY (stage_found_id) REFERENCES Stages(id) ON DELETE SET NULL, FOREIGN KEY (suspected_stage_id) REFERENCES Stages(id) ON DELETE SET NULL, FOREIGN KEY (suspected_category_id) REFERENCES DefectCategories(id) ON DELETE SET NULL, FOREIGN KEY (initials) REFERENCES Users(initials) ON DELETE SET NULL, FOREIGN KEY (updated_by) REFERENCES Users(initials) ON DELETE SET NULL)",
            "CREATE TABLE IF NOT EXISTS AuditLog (id INTEGER PRIMARY KEY AUTOINCREMENT, defect_id INTEGER, stage_id INTEGER, action TEXT NOT NULL, user TEXT NOT NULL, timestamp TIMESTAMP DEFAULT CURRENT_TIMESTAMP, details TEXT, FOREIGN KEY (defect_id) REFERENCES DefectEntries(id) ON DELETE SET NULL, FOREIGN KEY (stage_id) REFERENCES Stages(id) ON DELETE SET NULL, FOREIGN KEY (user) REFERENCES Users(initials) ON DELETE SET NULL)",
            "CREATE TABLE IF NOT EXISTS Attachments (id INTEGER PRIMARY KEY AUTOINCREMENT, defect_id INTEGER NOT NULL, file_path TEXT NOT NULL, uploaded_by TEXT NOT NULL, uploaded_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP, FOREIGN KEY (defect_id) REFERENCES DefectEntries(id) ON DELETE CASCADE, FOREIGN KEY (uploaded_by) REFERENCES Users(initials) ON DELETE SET NULL)",
            "CREATE TABLE IF NOT EXISTS DefectUpdates (id INTEGER PRIMARY KEY AUTOINCREMENT, defect_id INTEGER NOT NULL, comment TEXT NOT NULL, user_initials TEXT NOT NULL, timestamp TIMESTAMP DEFAULT CURRENT_TIMESTAMP, FOREIGN KEY (defect_id) REFERENCES DefectEntries(id) ON DELETE CASCADE, FOREIGN KEY (user_initials) REFERENCES Users(initials) ON DELETE SET NULL)",
            "CREATE TABLE IF NOT EXISTS ProductionRecords (id INTEGER PRIMARY KEY AUTOINCREMENT, product_id INTEGER, custom_product TEXT, batch_number TEXT NOT NULL, units_produced INTEGER NOT NULL, production_date TIMESTAMP NOT NULL, FOREIGN KEY (product_id) REFERENCES Products(id) ON DELETE CASCADE)",
            // Indexes
            "CREATE INDEX IF NOT EXISTS idx_defectentries_productid ON DefectEntries(product_id)",
            "CREATE INDEX IF NOT EXISTS idx_defectentries_stagefoundid ON DefectEntries(stage_found_id)",
            "CREATE INDEX IF NOT EXISTS idx_defectentries_suspectedstageid ON DefectEntries(suspected_stage_id)",
            "CREATE INDEX IF NOT EXISTS idx_defectentries_categoryid ON DefectEntries(suspected_category_id)",
            "CREATE INDEX IF NOT EXISTS idx_defectentries_serialnumber ON DefectEntries(serial_number)",
            "CREATE INDEX IF NOT EXISTS idx_defectentries_createdat ON DefectEntries(created_at)",
            "CREATE INDEX IF NOT EXISTS idx_auditlog_defectid ON AuditLog(defect_id)",
            "CREATE INDEX IF NOT EXISTS idx_auditlog_timestamp ON AuditLog(timestamp)",
            "CREATE INDEX IF NOT EXISTS idx_attachments_defectid ON Attachments(defect_id)",
            "CREATE INDEX IF NOT EXISTS idx_defectupdates_defectid ON DefectUpdates(defect_id)",
            NULL
        };
        for (int i = 0; sql_v1[i]; i++) {
            if (sqlite3_exec(db_ctx->db, sql_v1[i], NULL, NULL, NULL) != SQLITE_OK) {
                log_error(sqlite3_errmsg(db_ctx->db));
            }
        }
        sqlite3_exec(db_ctx->db, "INSERT OR REPLACE INTO Migration (version) VALUES (1)", NULL, NULL, NULL);
        version = 1;
    }
    // v2 to 8: Add specific SQL, e.g., for v6: CREATE ProductionRecords if not exists
    // for v7: Check if 'comments' in DefectEntries (PRAGMA table_info), migrate to DefectUpdates, recreate table without comments
    // Example for v7:
    if (version < 7) {
        sqlite3_stmt *stmt;
        sqlite3_prepare_v2(db_ctx->db, "PRAGMA table_info(DefectEntries)", -1, &stmt, NULL);
        int has_comments = 0;
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            if (strcmp((const char *)sqlite3_column_text(stmt, 1), "comments") == 0) {
                has_comments = 1;
                break;
            }
        }
        sqlite3_finalize(stmt);
        if (has_comments) {
            // Migrate comments
            sqlite3_exec(db_ctx->db, "CREATE TABLE DefectEntries_New (id INTEGER PRIMARY KEY AUTOINCREMENT, /* all fields without comments */ )", NULL, NULL, NULL);
            // INSERT SELECT from old to new, skipping comments
            // But insert comments into DefectUpdates
            sqlite3_exec(db_ctx->db, "DROP TABLE DefectEntries", NULL, NULL, NULL);
            sqlite3_exec(db_ctx->db, "ALTER TABLE DefectEntries_New RENAME TO DefectEntries", NULL, NULL, NULL);
        }
        sqlite3_exec(db_ctx->db, "INSERT OR REPLACE INTO Migration (version) VALUES (7)", NULL, NULL, NULL);
        version = 7;
    }
    // ... for other versions
    // v8: UPDATE DefectEntries SET custom_product = COALESCE(p.name, 'Unknown') FROM Products p WHERE ...
}

void initialize_data(DefectTrackerDB *db_ctx) {
    const char *sql_users = "INSERT OR IGNORE INTO Users (initials, role) VALUES ('QCM', 'Admin')";
    sqlite3_exec(db_ctx->db, sql_users, NULL, NULL, NULL);
    // INSERT OR IGNORE for DefectStatuses: "Open", "Resolved", "Scrapped"
    // For DefectCategories: "Human Error", "Component Failure", "Manufacturing Defect", "Label Defect"
}

// clean_duplicate_stages: SELECT GROUP BY HAVING COUNT(*) > 1, MIN(id), then UPDATE DefectEntries stage_found_id/suspected_stage_id to keep_id, DELETE duplicates

char **fetch_products(DefectTrackerDB *db_ctx, int *count) {
    if (db_ctx->products_cache) {
        *count = db_ctx->products_count;
        return db_ctx->products_cache;
    }
    sqlite3_stmt *stmt;
    sqlite3_prepare_v2(db_ctx->db, "SELECT name FROM Products ORDER BY name", -1, &stmt, NULL);
    *count = 0;
    char **products = NULL;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        products = realloc(products, (*count + 1) * sizeof(char *));
        products[(*count)++] = strdup((const char *)sqlite3_column_text(stmt, 0));
    }
    sqlite3_finalize(stmt);
    db_ctx->products_cache = products;
    db_ctx->products_count = *count;
    return products;
}

// Similar for categories, statuses, stages (for stages, no cache; fetch fresh)

void insert_production_record(DefectTrackerDB *db_ctx, int product_id, const char *custom_product, const char *batch_number, int units_produced, const char *production_date) {
    sqlite3_stmt *stmt;
    sqlite3_prepare_v2(db_ctx->db, "INSERT INTO ProductionRecords (product_id, custom_product, batch_number, units_produced, production_date) VALUES (?, ?, ?, ?, ?)", -1, &stmt, NULL);
    sqlite3_bind_int(stmt, 1, product_id);
    sqlite3_bind_text(stmt, 2, custom_product, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, batch_number, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 4, units_produced);
    sqlite3_bind_text(stmt, 5, production_date, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt) != SQLITE_DONE) log_error(sqlite3_errmsg(db_ctx->db));
    sqlite3_finalize(stmt);
}

// fetch_all_production_records: Prepare SELECT, step, call callback with row values

// ... full for all DB funcs, including add_product (INSERT, update cache), add_stage (INSERT, shift orders if conflict), delete_stage (DELETE, shift orders, set FK to NULL), move_up/down (UPDATE orders), rename_stage (UPDATE name), add_category (INSERT, update cache), insert_defect (INSERT, add update if comments, add audit), update_defect (UPDATE, add update/comment, add audit), fetch_defects (SELECT JOIN, callback per row), backup (file copy), restore (close, copy, reopen, integrity check), import_* (SELECT from old DB, map IDs, INSERT to new)