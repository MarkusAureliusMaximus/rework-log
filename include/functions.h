/*
 * functions.h - Core defect tracking operations
 */
#ifndef FUNCTIONS_H
#define FUNCTIONS_H

#include "gui.h"

/* Defect logging */
void fn_log_defect(AppState *app);
void fn_select_attachment(AppState *app, HWND path_edit);

/* Defect management */
void fn_view_defect(AppState *app);
void fn_edit_defect(AppState *app);
void fn_bulk_update_status(AppState *app);
void fn_show_repeat_serials(AppState *app);
void fn_show_change_history(AppState *app);
void fn_search_comments(AppState *app);
void fn_link_qr(AppState *app);
void fn_log_add_pending_board_code(AppState *app);
void fn_log_remove_pending_board_code(AppState *app);
void fn_log_add_pending_part(AppState *app);
void fn_log_remove_pending_part(AppState *app);
void fn_log_clear_pending_board_codes(AppState *app);
void fn_log_resolve_serial_field(AppState *app);
void fn_refresh_manage_table_ex(AppState *app, bool user_search);
void fn_delete_attachment(AppState *app, HWND parent, int attachment_id,
                          const char *file_path, int defect_id);
void fn_add_attachment_to_defect(AppState *app, HWND parent, int defect_id);

/* Analysis */
void fn_update_analysis(AppState *app);
void fn_show_aging_report(AppState *app);
void fn_export_csv(AppState *app);
void fn_export_manage_table(AppState *app);
void fn_clear_analyze_filters(AppState *app);

/* Dashboard */
void fn_update_dashboard(AppState *app);
void fn_show_extended_dashboard(AppState *app);
void fn_export_dashboard(AppState *app);
void fn_show_defect_rate_by_run(AppState *app);
void fn_export_quality_pack(AppState *app);

/* Manage table */
void fn_refresh_manage_table(AppState *app);
void fn_clear_manage_filters(AppState *app);

/* Toggle custom entry fields */
void fn_toggle_custom_entry(HWND combo, HWND edit);

/* Stage cascading update */
void fn_update_log_stages(AppState *app);

/* CAPA / 8D */
void fn_edit_capa(AppState *app);

/* Session undo / redo (this login only) */
void fn_undo(AppState *app);
void fn_redo(AppState *app);

/* Email via Outlook/MAPI when present, otherwise mailto: */
void fn_email_defect(AppState *app);
bool fn_email_compose(HWND parent, const char *subject, const char *body, const char *attachment);

#endif /* FUNCTIONS_H */
