#include "gui.h"
#include "database.h"
#include "core.h"

int main(int argc, char **argv) {
    gtk_init(&argc, &argv);

    DefectTrackerDB *db_ctx = db_init(DATABASE_PATH);
    if (!db_ctx) return 1;

    DefectTrackerCore *core = core_init(db_ctx);

    MainAppGUI *gui = gui_init(core);

    gtk_main();

    gui_close(gui);
    core_close(core);
    db_close(db_ctx);
    return 0;
}