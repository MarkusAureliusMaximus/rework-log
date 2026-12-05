#ifndef UTILS_H
#define UTILS_H

#include <stdlib.h>
#include <string.h>
#include <regex.h>
#include <stdio.h>
#include <gtk/gtk.h>
#include <time.h>

#define BASE_PATH "."
#define DATABASE_PATH "defect.db"
#define CONFIG_FILE "config.json"
#define ATTACHMENTS_DIR "attachments"

#define TARGET_VERSION 8

const char *SEVERITY_LEVELS[] = {"", "Minor", "Major", "Critical", NULL};
const char *STAGE_TYPES[] = {"assembly", "test", "inspection", NULL};
const char *USER_ROLES[] = {"Admin", "Manager", "Technician", "Assembler", NULL};
const char *THEMES[] = {"arc", "clam", "default", "winnative", "xpnative", "vista", NULL};

const char *DEFECT_COLUMNS[] = {"ID", "Product", "Stage Found", "Suspected Source", "Category", "Severity", 
                                "Serial Number", "Batch Number", "Comments", "Initials", "Created At", 
                                "Status", "Last Updated", "Updated By", "Attachments", NULL};

const char *STAGE_COLUMNS[] = {"Stage Name", "Type", "Order", NULL};

const char *AGING_REPORT_COLUMNS[] = {"ID", "Product", "Serial Number", "Status", "Created At", "Age (Days)", NULL};

const char *USER_COLUMNS[] = {"Initials", "Role", NULL};

const char *DEFAULT_CATEGORIES[] = {"Material Issue", "Design Flaw", "Assembly Error", "Test Error", "Unknown", NULL};
const char *DEFAULT_STATUSES[] = {"Open", "In Progress", "Resolved", "Scrapped", NULL};

char *sanitize_input(const char *value);
int validate_serial_number(const char *value);
int validate_batch_number(const char *value);
void handle_error(const char *message);
void log_error(const char *message);
void log_info(const char *message);
char *get_current_timestamp(void);

#endif // UTILS_H