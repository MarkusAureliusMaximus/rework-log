#ifndef DATABASE_H
#define DATABASE_H

#include "sqlite3.h"
#include "utils.h"

typedef struct {
    sqlite3 *db;
    char *current_user;
    char *user_role;
    char **products_cache;
    int products_count;
    char **categories_cache;
    int categories_count;
    char **statuses_cache;
    int statuses_count;
    // Stage cache: simple array per product (use fetch when needed for simplicity)
} DefectTrackerDB;

DefectTrackerDB *db_init(const char *db_path);
void db_close(DefectTrackerDB *db_ctx);
void create_tables(DefectTrackerDB *db_ctx);
void initialize_data(DefectTrackerDB *db_ctx);
void clean_duplicate_stages(DefectTrackerDB *db_ctx);
char **fetch_products(DefectTrackerDB *db_ctx, int *count);
char **fetch_categories(DefectTrackerDB *db_ctx, int *count);
char **fetch_statuses(DefectTrackerDB *db_ctx, int *count);
char **fetch_stages(DefectTrackerDB *db_ctx, const char *product_name, int *count);
void insert_production_record(DefectTrackerDB *db_ctx, int product_id, const char *custom_product, const char *batch_number, int units_produced, const char *production_date);
void fetch_all_production_records(DefectTrackerDB *db_ctx, void (*callback)(const char *batch, const char *product, int units, const char *date, const char *status));
void update_production_units(DefectTrackerDB *db_ctx, const char *batch_number, int units_produced);
void fetch_production_data(DefectTrackerDB *db_ctx, const char *batch_number, int product_id, const char *custom_product, void (*callback)(const char *batch, int units, const char *date));
int add_product(DefectTrackerDB *db_ctx, const char *name);
int add_stage(DefectTrackerDB *db_ctx, const char *product_name, const char *name, const char *type, int order);
void delete_stage(DefectTrackerDB *db_ctx, const char *product_name, const char *name);
void move_stage_up(DefectTrackerDB *db_ctx, const char *product_name, const char *name);
void move_stage_down(DefectTrackerDB *db_ctx, const char *product_name, const char *name);
void rename_stage(DefectTrackerDB *db_ctx, const char *product_name, const char *old_name, const char *new_name);
int add_category(DefectTrackerDB *db_ctx, const char *name);
void insert_defect(DefectTrackerDB *db_ctx, /* params for defect fields */);
void update_defect(DefectTrackerDB *db_ctx, int id, /* params */);
void fetch_defects(DefectTrackerDB *db_ctx, void (*callback)(int id, const char *product, /* all fields */));
void backup_database(DefectTrackerDB *db_ctx);
void restore_database(DefectTrackerDB *db_ctx, const char *backup_file);
// ... add all other DB funcs like import_*, close_production_run, etc.

#endif // DATABASE_H