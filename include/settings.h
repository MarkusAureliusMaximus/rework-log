/*
 * settings.h - Settings and admin operations
 */
#ifndef SETTINGS_H
#define SETTINGS_H

#include "gui.h"

/* Product management (Manager+) */
void set_add_product(AppState *app);
void set_rename_product(AppState *app);
void set_delete_product(AppState *app);
void set_update_products_table(AppState *app);

/* Stage management */
void set_add_stage(AppState *app);
void set_delete_stage(AppState *app);
void set_move_stage_up(AppState *app);
void set_move_stage_down(AppState *app);
void set_rename_stage(AppState *app);
void set_update_stages_table(AppState *app);

/* Category management (Manager+) */
void set_add_category(AppState *app);
void set_rename_category(AppState *app);
void set_delete_category(AppState *app);
void set_update_categories_table(AppState *app);

/* Status management */
void set_manage_statuses(AppState *app);

/* User management */
void set_manage_users(AppState *app);

/* Production run management */
void set_manage_production_runs(AppState *app);

/* Bulk import */
void set_bulk_import_csv(AppState *app);
void set_export_import_template(AppState *app);

/* Database operations */
void set_backup_database(AppState *app);
void set_backup_database_silent(AppState *app);  /* timed auto-backup, no MessageBox */
void set_restore_database(AppState *app);
void set_import_products_from_old_db(AppState *app);
void set_import_stages_from_old_db(AppState *app);
void set_import_defects_from_old_db(AppState *app);

/* Quality report operations */
void set_generate_quality_report(AppState *app);
void set_clear_quality_filters(AppState *app);
void set_export_quality_data(AppState *app);
void set_export_quality_chart(AppState *app);
void set_print_quality_report(AppState *app);
void set_preview_quality_report(AppState *app);
void set_show_audit_report(AppState *app);
void set_update_quality_filters(AppState *app);

/* Refresh all caches and UI after data changes */
void set_refresh_all_caches(AppState *app);

#endif /* SETTINGS_H */
