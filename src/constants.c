/*
 * constants.c - Definitions for global constant arrays declared in constants.h
 */
#include "../include/constants.h"

/* Severity level names */
const char *SEVERITY_NAMES[] = { "", "Minor", "Major", "Critical" };
const int SEVERITY_NAME_COUNT = sizeof(SEVERITY_NAMES) / sizeof(SEVERITY_NAMES[0]);

/* Stage type names */
const char *STAGE_TYPE_NAMES[] = { "assembly", "test", "inspection" };
const int STAGE_TYPE_NAME_COUNT = sizeof(STAGE_TYPE_NAMES) / sizeof(STAGE_TYPE_NAMES[0]);

/* User role names */
const char *ROLE_NAMES[] = { "Assembler", "Technician", "Manager", "Admin" };
const int ROLE_NAME_COUNT = sizeof(ROLE_NAMES) / sizeof(ROLE_NAMES[0]);

/* Default categories */
const char *DEFAULT_CATEGORIES[] = {
    "Human Error", "Component Failure", "Manufacturing Defect", "Label Defect"
};
const int DEFAULT_CATEGORIES_COUNT = sizeof(DEFAULT_CATEGORIES) / sizeof(DEFAULT_CATEGORIES[0]);

/* Default statuses */
const char *DEFAULT_STATUSES[] = { "Open", "In Progress", "Resolved", "Scrapped" };
const int DEFAULT_STATUSES_COUNT = sizeof(DEFAULT_STATUSES) / sizeof(DEFAULT_STATUSES[0]);

/* Defect table column definitions */
const char *DEFECT_COLUMNS[] = {
    "ID", "Product", "Stage Found", "Suspected Source", "Category", "Severity",
    "Serial Number", "Run Number", "Comments", "Initials", "Created At",
    "Status", "Last Updated", "Updated By", "Attachments", "Days Open",
    "Component", "Part Number"
};
const int DEFECT_COLUMNS_COUNT = sizeof(DEFECT_COLUMNS) / sizeof(DEFECT_COLUMNS[0]);

/* Tab names */
const char *TAB_NAMES[] = {
    "Log Defect", "Manage Defects", "Analyze Data", "Dashboard",
    "Settings", "Database", "Quality Report", "Help"
};
const int TAB_NAMES_COUNT = sizeof(TAB_NAMES) / sizeof(TAB_NAMES[0]);
