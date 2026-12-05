#ifndef GUI_H
#define GUI_H

#include <gtk/gtk.h>
#include "core.h"

typedef struct {
    GtkWidget *window;
    GtkWidget *notebook;
    GtkWidget *log_tab;
    GtkWidget *manage_tab;
    GtkWidget *analyze_tab;
    GtkWidget *dashboard_tab;
    GtkWidget *settings_tab;
    GtkWidget *database_tab;
    GtkWidget *help_tab;
    GtkWidget *quality_report_tab;  // Conditional
    DefectTrackerCore *core;
} MainAppGUI;

MainAppGUI *gui_init(DefectTrackerCore *core);
void gui_close(MainAppGUI *gui);
void setup_login(MainAppGUI *gui);  // Initial login window

#endif // GUI_H