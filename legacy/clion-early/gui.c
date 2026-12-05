#include "gui.h"

// Global widgets for access (or struct with all)
GtkWidget *gui_log_product_combo;
// ... all others

// setup_login: gtk_window_new small, label, entry, button, on click: get initials, db check/add user, set core->db_ctx->current_user, destroy, call setup_main_gui

// setup_main_gui: Add notebook to main window, create tabs
// Log tab: GtkGrid, add label/combo/entry/button, connect button to log_defect_callback (calls core->log_defect)

// For treeviews: Create model GtkListStore, view, columns, populate from DB on refresh

// For drawing: GtkDrawingArea, g_signal_connect("draw", draw_chart_callback, core)

// Quality tab: Form with combos/entries/checks, paned, drawing area, tree, stats label

// Full callbacks: e.g., void on_log_defect(GtkWidget *b, gpointer data) { DefectTrackerCore *core = data; log_defect(core); }

// Help tab: GtkTextView with buffer, insert help text