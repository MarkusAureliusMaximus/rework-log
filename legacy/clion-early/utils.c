#include "utils.h"

char *sanitize_input(const char *value) {
    if (!value) return NULL;
    char *sanitized = strdup(value);
    char *p = sanitized;
    while (*p) {
        if (!isalnum(*p) && *p != ' ' && *p != '-') *p = '_';
        p++;
    }
    return sanitized;
}

int validate_serial_number(const char *value) {
    regex_t regex;
    regcomp(&regex, "^[a-zA-Z0-9-]+$", REG_EXTENDED);
    int ret = regexec(&regex, value, 0, NULL, 0) == 0;
    regfree(&regex);
    return ret;
}

int validate_batch_number(const char *value) {
    return strlen(value) > 0 && strspn(value, "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") == strlen(value);
}

void handle_error(const char *message) {
    fprintf(stderr, "%s\n", message);
    log_error(message);
    GtkWidget *dialog = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_OK, "%s", message);
    gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
}

void log_error(const char *message) {
    FILE *fp = fopen("defect_tracker.log", "a");
    if (fp) {
        fprintf(fp, "[%s] ERROR: %s\n", get_current_timestamp(), message);
        fclose(fp);
    }
}

void log_info(const char *message) {
    FILE *fp = fopen("defect_tracker.log", "a");
    if (fp) {
        fprintf(fp, "[%s] INFO: %s\n", get_current_timestamp(), message);
        fclose(fp);
    }
}

char *get_current_timestamp(void) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    static char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", t);
    return buf;
}