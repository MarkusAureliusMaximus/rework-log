/*
 * constants.h - Global constants and configuration for SWQ Rework/Defect Log
 */
#ifndef CONSTANTS_H
#define CONSTANTS_H

/* Application info */
#define APP_NAME            "SWQ Rework/Defect Log"
#define APP_VERSION         "2.10.0"
#define APP_TITLE           APP_NAME " v" APP_VERSION

/* File paths */
#define DATABASE_FILENAME   "defect.db"
#define CONFIG_FILENAME     "defect_tracker_config.json"
#define LOG_FILENAME        "defect_tracker.log"
#define ATTACHMENTS_DIR     "attachments"
#define BACKUPS_DIR         "backups"

/* Database schema version (v16: several component/part pairs per defect) */
#define TARGET_DB_VERSION   16
#define MAX_PASSWORD_LEN    128
#define MAX_HASH_LEN        65      /* SHA-256 hex string (64 chars + null) */

/* Buffer sizes */
#define MAX_PATH_LEN        1024
#define MAX_QUERY_LEN       4096
#define MAX_NAME_LEN        256
#define MAX_INITIALS_LEN    6       /* 5 chars + null */
#define MAX_COMMENT_LEN     4096
#define MAX_SERIAL_LEN      128
#define MAX_BOARD_CODE_LEN        128
#define MAX_PENDING_BOARD_CODES   16
#define MAX_RUN_LEN         128
#define MAX_COMPONENT_LEN   64      /* designator such as R101 or U12, plus null */
#define MAX_PART_NUMBER_LEN 64      /* catalog part number, plus null */
#define MAX_DEFECT_PARTS    8       /* component/part pairs stored on one defect */
#define MAX_DETAIL_LEN      2048
#define MAX_CAPA_LEN        2048
#define MAX_COLUMNS         20
#define MAX_CACHE_ITEMS     512

/* Window dimensions */
#define LOGIN_WIDTH         400
#define LOGIN_HEIGHT        200
#define MAIN_WIDTH          1200
#define MAIN_HEIGHT         800
#define DIALOG_WIDTH        700
#define DIALOG_HEIGHT       600

/* Win32 Control IDs */
#define IDC_TAB_CONTROL         1000

/* Login controls */
#define IDC_LOGIN_LABEL         1100
#define IDC_LOGIN_ENTRY         1101
#define IDC_LOGIN_BUTTON        1102

/* Log Defect tab controls */
#define IDC_LOG_PRODUCT         2000
#define IDC_LOG_CUSTOM_PRODUCT  2001
#define IDC_LOG_STAGE_FOUND     2002
#define IDC_LOG_CUSTOM_STAGE    2003
#define IDC_LOG_SUSPECTED       2004
#define IDC_LOG_CUSTOM_SUSPECT  2005
#define IDC_LOG_CATEGORY        2006
#define IDC_LOG_CUSTOM_CATEGORY 2007
#define IDC_LOG_SEVERITY        2008
#define IDC_LOG_SERIAL          2009
#define IDC_LOG_RUN             2010
#define IDC_LOG_COMMENT         2011
#define IDC_LOG_INITIALS        2012
#define IDC_LOG_STATUS          2013
#define IDC_LOG_ATTACH_PATH     2014
#define IDC_LOG_ATTACH_BROWSE   2015
#define IDC_LOG_SUBMIT          2016
#define IDC_LOG_BOARD_CODE      2017
#define IDC_LOG_BOARD_LIST      2018
#define IDC_LOG_BOARD_REMOVE    2019
#define IDC_LOG_NO_SERIAL       2020
#define IDC_LOG_COMPONENT       2021
#define IDC_LOG_PART            2022
#define IDC_LOG_PARTS_LIST      2023
#define IDC_LOG_PART_ADD        2024
#define IDC_LOG_PART_REMOVE     2025

/* Manage tab controls */
#define IDC_MNG_STATUS_FILTER   2100
#define IDC_MNG_PRODUCT_FILTER  2101
#define IDC_MNG_SERIAL_SEARCH   2102
#define IDC_MNG_SEARCH_BTN      2103
#define IDC_MNG_CLEAR_BTN       2104
#define IDC_MNG_TABLE           2105
#define IDC_MNG_REFRESH         2106
#define IDC_MNG_VIEW            2107
#define IDC_MNG_EDIT            2108
#define IDC_MNG_BULK_UPDATE     2109
#define IDC_MNG_SEARCH_COMMENTS 2110
#define IDC_MNG_LINK_QR         2111
#define IDC_MNG_CAPA            2112
#define IDC_MNG_REPEATS         2113
#define IDC_MNG_EXPORT          2114
#define IDC_MNG_COLUMNS         2115  /* Floor columns / All columns */

/* Analyze tab controls */
#define IDC_ANL_PRODUCT         2200
#define IDC_ANL_STATUS          2201
#define IDC_ANL_SERIAL          2202
#define IDC_ANL_DATE_FROM       2203
#define IDC_ANL_DATE_TO         2204
#define IDC_ANL_GRANULARITY     2205
#define IDC_ANL_APPLY           2206
#define IDC_ANL_CLEAR           2207
#define IDC_ANL_EXPORT_CSV      2208
#define IDC_ANL_AGING           2209
#define IDC_ANL_TABLE           2210
#define IDC_ANL_RANGE           2211

/* Dashboard controls */
#define IDC_DASH_OPEN_LABEL     2300
#define IDC_DASH_RATE_LABEL     2301
#define IDC_DASH_CRIT_LABEL     2302
#define IDC_DASH_REFRESH        2303
#define IDC_DASH_EXTENDED       2304
#define IDC_DASH_EXPORT         2305
#define IDC_DASH_STATS_TABLE    2306
#define IDC_DASH_UNITS_LABEL    2307  /* Units / FPY KPI card */
#define IDC_DASH_RATE_BY_RUN    2308  /* Defect rate by production run */
#define IDC_DASH_QUALITY_PACK   2309  /* Export last-30-day quality pack */
#define IDC_DASH_SUMMARY        2310  /* Top component, MTTR, FPY */

/* Manage / Analyze table: Severity column index (for color coding) */
#define COL_SEVERITY            5
#define COL_STATUS              11

/* Settings controls */
#define IDC_SET_PRODUCT_NAME    2400
#define IDC_SET_ADD_PRODUCT     2401
#define IDC_SET_STAGE_PRODUCT   2402
#define IDC_SET_STAGE_NAME      2403
#define IDC_SET_STAGE_TYPE      2404
#define IDC_SET_STAGE_ORDER     2405
#define IDC_SET_ADD_STAGE       2406
#define IDC_SET_STAGES_TABLE    2407
#define IDC_SET_MOVE_UP         2408
#define IDC_SET_MOVE_DOWN       2409
#define IDC_SET_RENAME_STAGE    2410
#define IDC_SET_DELETE_STAGE    2411
#define IDC_SET_CATEGORY_NAME   2412
#define IDC_SET_ADD_CATEGORY    2413
#define IDC_SET_CATEGORIES_TABLE 2418
#define IDC_SET_MANAGE_STATUS   2414
#define IDC_SET_IMPORT_CSV      2415
#define IDC_SET_MANAGE_USERS    2416
#define IDC_SET_MANAGE_RUNS     2417
#define IDC_SET_EXPORT_TEMPLATE 2419
#define IDC_SET_PRODUCTS_TABLE  2420
#define IDC_SET_RENAME_PRODUCT  2421
#define IDC_SET_DELETE_PRODUCT  2422
#define IDC_SET_RENAME_CATEGORY 2423
#define IDC_SET_DELETE_CATEGORY 2424
#define IDC_SET_UI_SCALE        2425
#define IDC_SET_UI_SCALE_APPLY  2426
#define IDC_SET_THEME           2427

/* Bulk import date dialog (modal; not permanent Settings chrome) */
#define IDC_IMP_DATE_DTP              3201
#define IDC_IMP_DATE_RADIO_SELECTED   3202
#define IDC_IMP_DATE_RADIO_NOW        3203
#define IDC_IMP_DATE_CONTINUE         3204
#define IDC_IMP_DATE_CANCEL           3205

/* Dashboard chart controls */
#define IDC_DASH_CHART_PARETO   2320
#define IDC_DASH_CHART_SEV_PIE  2321
#define IDC_DASH_CHART_STAT_PIE 2322
#define IDC_DASH_CHART_TIMELINE 2323

/* Analyze chart controls */
#define IDC_ANL_CHART_PRODUCT   2250
#define IDC_ANL_CHART_STAGE     2251
#define IDC_ANL_CHART_SOURCE    2252
#define IDC_ANL_CHART_TIMELINE  2253
#define IDC_ANL_CHART_COMPONENT 2254

/* Status bar and timer */
#define IDC_STATUSBAR   2500
#define IDT_REFRESH     3001  /* Timer ID for multi-user auto-refresh */
#define IDT_AUTOBACKUP  3002  /* Timer ID for periodic online backup */

/* Multi-user / network: 30s keeps floor data fresh without thrashing UI */
#define REFRESH_INTERVAL_MS       30000
/* Auto-backup every 4 hours while the app is running */
#define AUTOBACKUP_INTERVAL_MS    (4 * 60 * 60 * 1000)
/* Network SQLite busy wait (ms) — longer than local for share contention */
#define DB_BUSY_TIMEOUT_NETWORK_MS  30000
#define DB_BUSY_TIMEOUT_LOCAL_MS    10000

/* Attachments: share hygiene limits */
#define ATTACH_MAX_BYTES          (10 * 1024 * 1024)  /* 10 MB */
#define QUALITY_PACK_DAYS         30

/* Database tab controls */
#define IDC_DB_BACKUP           2700
#define IDC_DB_RESTORE          2701
#define IDC_DB_IMPORT_PRODUCTS  2702
#define IDC_DB_IMPORT_STAGES    2703
#define IDC_DB_IMPORT_DEFECTS   2704

/* Quality Report tab controls */
#define IDC_QR_DATA_FIELD       2600
#define IDC_QR_FILTER_VALUE     2601
#define IDC_QR_SECONDARY_FIELD  2602
#define IDC_QR_SEVERITY_FILTER  2603
#define IDC_QR_STATUS_FILTER    2604
#define IDC_QR_CATEGORY_FILTER  2605
#define IDC_QR_DATE_FROM        2606
#define IDC_QR_DATE_TO          2607
#define IDC_QR_GRANULARITY      2608
#define IDC_QR_CHART_TYPE       2609
#define IDC_QR_GENERATE         2610
#define IDC_QR_CLEAR            2611
#define IDC_QR_EXPORT_DATA      2612
#define IDC_QR_AUDIT            2613
#define IDC_QR_TABLE            2614
#define IDC_QR_STATS_LABEL      2615
#define IDC_QR_EXPORT_CHART     2616
#define IDC_QR_PRINT            2617
#define IDC_QR_CHK_MA           2618  /* Show Moving Average checkbox */
#define IDC_QR_CHK_FORECAST     2619  /* Show Forecast checkbox */
#define IDC_QR_CHART            2620
#define IDC_QR_CHK_PARETO_LINE  2621  /* Show 80/20 Line checkbox */
#define IDC_QR_CHK_CLOSED_RUNS  2622  /* Show Closed Runs checkbox */
#define IDC_QR_PREVIEW          2623  /* On-screen print preview (no printer) */
#define IDC_QR_RANGE            2624
#define IDC_HELP_HISTORY        2801

/* Accelerator command IDs */
#define IDM_ACCEL_SEARCH        9003
#define IDM_NEW_DEFECT          4001
#define IDM_REFRESH             4002
#define IDM_BACKUP              4003
#define IDM_TAB_NEXT            4004
#define IDM_TAB_PREV            4005
#define IDM_UNDO                4006
#define IDM_REDO                4007

/* Severity levels */
typedef enum {
    SEVERITY_NONE = 0,
    SEVERITY_MINOR,
    SEVERITY_MAJOR,
    SEVERITY_CRITICAL
} Severity;

extern const char *SEVERITY_NAMES[];
extern const int SEVERITY_NAME_COUNT;
#define SEVERITY_COUNT 4

/* Stage types */
typedef enum {
    STAGE_TYPE_ASSEMBLY = 0,
    STAGE_TYPE_TEST,
    STAGE_TYPE_INSPECTION
} StageType;

extern const char *STAGE_TYPE_NAMES[];
extern const int STAGE_TYPE_NAME_COUNT;
#define STAGE_TYPE_COUNT 3

/* User roles */
typedef enum {
    ROLE_ASSEMBLER = 0,
    ROLE_TECHNICIAN,
    ROLE_MANAGER,
    ROLE_ADMIN
} UserRole;

extern const char *ROLE_NAMES[];
extern const int ROLE_NAME_COUNT;
#define ROLE_COUNT 4

/* Default categories */
extern const char *DEFAULT_CATEGORIES[];
extern const int DEFAULT_CATEGORIES_COUNT;
#define DEFAULT_CATEGORY_COUNT 4

/* Default statuses */
extern const char *DEFAULT_STATUSES[];
extern const int DEFAULT_STATUSES_COUNT;
#define DEFAULT_STATUS_COUNT 4

/* Defect table column definitions */
extern const char *DEFECT_COLUMNS[];
extern const int DEFECT_COLUMNS_COUNT;
#define DEFECT_COLUMN_COUNT 18
#define COL_DAYS_OPEN           15
#define COL_COMPONENT           16
#define COL_PART_NUMBER         17

/* Tab indices */
#define TAB_LOG         0
#define TAB_MANAGE      1
#define TAB_ANALYZE     2
#define TAB_DASHBOARD   3
#define TAB_SETTINGS    4
#define TAB_DATABASE    5
#define TAB_QUALITY     6
#define TAB_HELP        7
#define TAB_COUNT       8

extern const char *TAB_NAMES[];
extern const int TAB_NAMES_COUNT;

#endif /* CONSTANTS_H */
