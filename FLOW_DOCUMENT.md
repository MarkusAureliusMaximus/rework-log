# SWQ Rework/Defect Log 2.0.0 - Application Flow Document

**Version:** 2.7.0
**Date:** 2026-09-21 (revised)
**Architecture:** Native Win32 C with SQLite3

> **Revision history**
> - v2.7.0: Product Other keeps stage and suspected-source Other boxes.
>   Edit uses the same Other fields. One remembered component per defect
>   shows in Manage, Analyze, search, the dashboard, Quality Report, and
>   CSV. The Log tab scrolls, and dialogs fit the work area at high DPI.
> - 2026-09-21 (v2.6.0): Edit can correct Created (Last Updated stays the
>   edit time; the change is audited). Analyze and Quality Report gained
>   Last 7 / 30 / 90 days and This month. Manage shows Days Open, frozen
>   once Resolved or Scrapped. Repeats lists open duplicate serials and
>   the same category within 30 days. CSV import warns and skips rows
>   that match an existing serial, Created day, and comment. Bulk status
>   requires a reason comment. Log Defect requires a serial unless
>   No serial is checked. Quality Report's product filter is labeled
>   Product. Help → Change History lists recorded versions. The in-app
>   history starts at the notes that were actually kept; versions before
>   2.4.0 were not all stored in the program.
> - 2026-09-21 (v2.5.0): Logic fixes from a floor review. Analyze and Quality
>   Report date pickers start blank so the first analysis is not stuck on
>   today. Quality line charts apply Severity and Category filters. Log
>   Defect confirms when the serial already has an open defect (not
>   Resolved or Scrapped). Search escapes LIKE metacharacters `%` and `_`.
>   Undo/redo of a status change restores the original `closed_at` so MTTR
>   does not restart. Suspected-source charts count real unassigned defects
>   and stay empty when nothing matches. Schema migrations stop on a failed
>   step instead of stamping a later version. The 30-day quality pack uses
>   the export timestamp as the end of the range. Help refresh text matches
>   the 30-second timer.
> - 2026-05-27 AM: Renamed Batch → Run across UI/internals (DB column kept as
>   `batch_number` to avoid migration); added Download Template button for
>   bulk import; added comment search (new dialog launched from Manage tab,
>   backed by `db_search_comments`); migration v9 adds performance indexes
>   (`idx_du_timestamp`, `idx_de_status`, `idx_de_severity`).
> - 2026-05-27 PM (P8 stress-test prep): SQLite tuning pragmas
>   (`synchronous=NORMAL`, 20MB cache, 256MB mmap, `wal_autocheckpoint`);
>   prepared-statement cache on hot write paths (`db_insert_defect`,
>   `db_add_comment`, `db_add_audit`, `db_update_defect_status`); Comment
>   Search gained From/To date pickers and a Top Words frequency report;
>   Manage tab "Serial" filter expanded to "Search" (any of serial / run /
>   product / status / category / comment); right-click context menu on
>   Manage table (View / Edit / Copy ID-Serial-Run / Refresh);
>   `WM_DPICHANGED` handler for multi-monitor; file-dialog static buffers
>   split per-function for safer open→save flows.
> - 2026-08-14: SerialCodes (migration v11) — USB/Bluetooth QR aliases.
>   One code maps to one plant serial; Manage Search resolves exact QR
>   then exact serial before LIKE search. Log Board codes + Manage Link QR.

---

## 1. Application Startup Flow

```
WinMain()
  |
  +-> InitCommonControlsEx()       # Tab, ListView, DateTimePicker
  +-> HeapAlloc(AppState)           # Allocate global app state
  +-> app_initialize()
  |     +-> get_exe_directory()     # Locate .exe path
  |     +-> build_path()            # Set DB, config, log, attachments, backups paths
  |     +-> ensure_directory()      # Create attachments/ and backups/ if missing
  |     +-> db_open()               # Open SQLite (WAL mode, FK enforcement)
  |     +-> db_create_tables()      # Schema migration v1-v8
  |     +-> db_initialize_data()    # Seed default users, statuses, categories
  |     +-> db_clean_duplicate_stages()
  |     +-> db_fetch_products()     # Cache products in StringList
  |     +-> db_fetch_categories()   # Cache categories in StringList
  |     +-> db_fetch_statuses()     # Cache statuses in StringList
  |     +-> config_load()           # Load window geometry + theme from JSON
  |
  +-> chart_register_class()        # Register custom ChartControl window class
  +-> gui_register_class()          # Register main window class
  +-> gui_create_main_window()      # Create main WS_OVERLAPPEDWINDOW
  +-> gui_show_login_dialog()       # Modal login dialog
  |     +-> Validate initials (2-5 alphanumeric)
  |     +-> db_get_user_role() or db_create_user("Assembler")
  |     +-> If db_user_has_password(): show_password_dialog()
  |     |     +-> User enters password (ES_PASSWORD masked field)
  |     |     +-> db_verify_password() (SHA-256 hash comparison)
  |     +-> db_add_audit("LOGIN")
  |
  +-> gui_create_tabs()             # Create tab control + 8 tab pages
  |     +-> gui_create_log_tab()
  |     +-> gui_create_manage_tab()
  |     +-> gui_create_analyze_tab()
  |     +-> gui_create_dashboard_tab()
  |     +-> gui_create_settings_tab()
  |     +-> gui_create_database_tab()
  |     +-> gui_create_quality_tab()    # Only if user = "QCM" + Admin role
  |     +-> gui_create_help_tab()
  |
  +-> gui_update_button_states()    # Role-based enable/disable
  +-> gui_show_tab_page(0)          # Show Log Defect tab
  +-> fn_refresh_manage_table()     # Pre-populate manage table
  +-> fn_update_analysis()          # Pre-populate analysis
  +-> fn_update_dashboard()         # Pre-populate dashboard
  +-> Restore window geometry       # Apply saved position/size
  +-> ShowWindow() + UpdateWindow()
  +-> MessageLoop { GetMessage -> TranslateMessage -> DispatchMessage }
```

---

## 2. Message Routing (MainWndProc)

```
MainWndProc(hwnd, msg, wParam, lParam)
  |
  +-> WM_CREATE:   Store AppState in GWLP_USERDATA
  |
  +-> WM_SIZE:     Resize tab control and all tab pages to fill window
  |
  +-> WM_NOTIFY:
  |     +-> TCN_SELCHANGE:   gui_show_tab_page(visual_to_tab_index)
  |     +-> NM_DBLCLK on Manage ListView:  fn_view_defect()
  |     +-> NM_DBLCLK on Analyze ListView: (no-op currently)
  |
  +-> WM_COMMAND:  Route by control ID ->
  |     |
  |     +--- LOG TAB ---
  |     | IDC_LOG_PRODUCT_COMBO     -> fn_update_log_stages() + fn_toggle_custom_entry()
  |     | IDC_LOG_STAGE_COMBO       -> fn_toggle_custom_entry()
  |     | IDC_LOG_SOURCE_COMBO      -> fn_toggle_custom_entry()
  |     | IDC_LOG_CATEGORY_COMBO    -> fn_toggle_custom_entry()
  |     | IDC_LOG_BROWSE_BTN        -> fn_select_attachment()
  |     | IDC_LOG_SUBMIT_BTN        -> fn_log_defect()
  |     |
  |     +--- MANAGE TAB ---
  |     | IDC_MNG_SEARCH_BTN        -> fn_refresh_manage_table()
  |     | IDC_MNG_CLEAR_BTN         -> fn_clear_manage_filters()
  |     | IDC_MNG_REFRESH_BTN       -> fn_refresh_manage_table()
  |     | IDC_MNG_VIEW_BTN          -> fn_view_defect()
  |     | IDC_MNG_EDIT_BTN          -> fn_edit_defect()
  |     | IDC_MNG_BULK_BTN          -> fn_bulk_update_status()
  |     | IDC_MNG_SEARCH_COMMENTS   -> fn_search_comments()    # NEW v9
  |     |
  |     +--- ANALYZE TAB ---
  |     | IDC_ANL_APPLY_BTN         -> fn_update_analysis()
  |     | IDC_ANL_CLEAR_BTN         -> fn_clear_analyze_filters()
  |     | IDC_ANL_EXPORT_BTN        -> fn_export_csv()
  |     | IDC_ANL_AGING_BTN         -> fn_show_aging_report()
  |     |
  |     +--- DASHBOARD TAB ---
  |     | IDC_DASH_REFRESH_BTN      -> fn_update_dashboard()
  |     | IDC_DASH_EXTENDED_BTN     -> fn_show_extended_dashboard()
  |     | IDC_DASH_EXPORT_BTN       -> fn_export_dashboard()
  |     |
  |     +--- SETTINGS TAB ---
  |     | IDC_SET_ADD_PROD_BTN      -> set_add_product()
  |     | IDC_SET_PROD_COMBO        -> set_update_stages_table()
  |     | IDC_SET_ADD_STAGE_BTN     -> set_add_stage()
  |     | IDC_SET_STAGE_UP_BTN      -> set_move_stage_up()
  |     | IDC_SET_STAGE_DOWN_BTN    -> set_move_stage_down()
  |     | IDC_SET_STAGE_RENAME_BTN  -> set_rename_stage()
  |     | IDC_SET_STAGE_DELETE_BTN  -> set_delete_stage()
  |     | IDC_SET_ADD_CAT_BTN       -> set_add_category()
  |     | IDC_SET_STATUS_BTN        -> set_manage_statuses()
  |     | IDC_SET_USERS_BTN         -> set_manage_users()  (+ Set/Clear Password)
  |     | IDC_SET_PRODUCTION_BTN    -> set_manage_production_runs()
  |     | IDC_SET_IMPORT_CSV_BTN    -> set_bulk_import_csv()
  |     | IDC_SET_EXPORT_TEMPLATE   -> set_export_import_template()  # NEW v9
  |     |
  |     +--- DATABASE TAB ---
  |     | IDC_DB_BACKUP_BTN         -> set_backup_database()
  |     | IDC_DB_RESTORE_BTN        -> set_restore_database()
  |     | IDC_DB_IMP_PROD_BTN       -> set_import_products_from_old_db()
  |     | IDC_DB_IMP_STAGES_BTN     -> set_import_stages_from_old_db()
  |     | IDC_DB_IMP_DEFECTS_BTN    -> set_import_defects_from_old_db()
  |     |
  |     +--- QUALITY TAB ---
  |     | IDC_QR_FIELD_COMBO (etc)  -> set_update_quality_filters()
  |     | IDC_QR_GENERATE_BTN       -> set_generate_quality_report()
  |     | IDC_QR_CLEAR_BTN          -> set_clear_quality_filters()
  |     | IDC_QR_EXPORT_DATA_BTN    -> set_export_quality_data()
  |     | IDC_QR_EXPORT_CHART_BTN   -> set_export_quality_chart()
  |     | IDC_QR_PRINT_BTN          -> set_print_quality_report()
  |     | IDC_QR_AUDIT_BTN          -> set_show_audit_report()
  |
  +-> WM_DESTROY:  PostQuitMessage(0)
  +-> WM_DPICHANGED:  Update g_dpi/g_dpi_scale from HIWORD(wParam);
                      SetWindowPos to suggested rect from lParam (P8.7)
  +-> WM_NOTIFY + NM_RCLICK on IDC_MNG_TABLE:
        Build popup (View/Edit/Copy ID/Copy Serial/Copy Run/Refresh) via
        TrackPopupMenu(TPM_RETURNCMD); dispatch to handlers (P8.6)
```

### Database connection tuning (`db_open`, P8.1)

On every connection open the following runtime PRAGMAs are applied:

| Pragma | Value | Effect |
|--------|-------|--------|
| `foreign_keys` | ON | Enforce FK constraints |
| `journal_mode` | WAL | Reader/writer concurrency |
| `synchronous` | NORMAL | ~10× faster commits, durable across app crashes |
| `cache_size` | -20000 | 20 MB page cache (KB, negative) |
| `temp_store` | MEMORY | Temp tables/indices in RAM |
| `mmap_size` | 268435456 | 256 MB mmap for warm reads |
| `wal_autocheckpoint` | 1000 | Caps `-wal` file growth under stress |
| `busy_timeout` | 10000 ms | Block briefly instead of returning BUSY |

### Prepared-statement cache (P8.2)

```
cached_stmt(db, slot_id, sql):
  if db != g_cached_db:
    finalize every g_cached_stmts[*]; g_cached_db = db
  if g_cached_stmts[slot_id] is NULL:
    sqlite3_prepare_v2(db, sql, &g_cached_stmts[slot_id])
  else:
    sqlite3_reset(g_cached_stmts[slot_id])
    sqlite3_clear_bindings(g_cached_stmts[slot_id])
  return g_cached_stmts[slot_id]

Slots: CSTMT_INSERT_DEFECT, CSTMT_ADD_COMMENT,
       CSTMT_ADD_AUDIT,     CSTMT_UPDATE_STATUS

db_close finalizes all cached stmts before sqlite3_close_v2.
```

---

## 3. Core Data Flows

### 3.1 Log Defect Flow

```
User fills form on Log Tab
  |
  +-> fn_log_defect(app)
        +-> Read product (combo or custom text)
        +-> Read stage found (combo or custom)
        +-> Read suspected source (combo or custom)
        +-> Read category (combo or custom)
        +-> Validate severity (must be Minor/Major/Critical)
        +-> validate_serial_number() and validate_run_number()
        +-> Read comments, status
        +-> Handle attachment:
        |     +-> copy_file_safe(source, attachments/timestamp_filename)
        |     +-> db_add_attachment(defect_id, dest_path, user)
        +-> db_insert_defect() -> returns new defect ID
        +-> db_add_comment(defect_id, comment, user)
        +-> db_add_audit("CREATE", user, details)
        +-> Clear form fields
        +-> Show success message
```

### 3.2 View/Edit Defect Flow

```
User selects row in Manage ListView, clicks View/Edit (or double-click)
  |
  +-> fn_view_defect(app)          OR   fn_edit_defect(app)
        +-> Get selected row ID             +-> Get selected row ID
        +-> db_get_defect(id)               +-> db_get_defect(id)
        +-> Build modal dialog              +-> Build modal dialog with editable fields
        +-> Display all fields (read-only)  +-> Populate combos with current values
        +-> Show comments list              +-> On save:
        +-> Show attachments list           |     +-> Validate all fields
        +-> Allow open attachment           |     +-> db_update_defect()
        +-> Allow delete attachment         |     +-> db_add_audit("UPDATE", details)
                                            |     +-> Refresh manage table
                                            +-> On cancel: discard changes
```

### 3.3 Analysis Flow

```
User sets filters on Analyze Tab, clicks Apply
  |
  +-> fn_update_analysis(app)
        +-> Read filters (product, status, serial, date range, granularity)
        +-> db_aggregate_defects("severity", filters)   -> Chart 1 (bar)
        +-> db_aggregate_defects("status", filters)     -> (data for table)
        +-> db_aggregate_defects("category", filters)   -> Chart 2 (pie)
        +-> db_aggregate_defects("stage", filters)      -> Chart 3 (bar)
        +-> db_aggregate_defects("source", filters)     -> Chart 4 (pie)
        +-> db_aggregate_defects_by_time(granularity)   -> Timeline chart (line)
        +-> db_fetch_defects(filters)                   -> Populate results table
        +-> chart_set_data() x4                         -> Render charts
```

### 3.4 Dashboard Flow

```
fn_update_dashboard(app)
  |
  +-> db_get_dashboard_metrics()
  |     Returns: total, open, critical, resolution_rate,
  |              test_failures, rework_count, mfg_defects, label_defects,
  |              first_pass_yield, dpmo
  |
  +-> Update metric labels (Open Defects, Resolution Rate, Critical)
  +-> Populate stats breakdown table
  +-> db_aggregate_defects("severity") -> Pie chart
  +-> db_aggregate_defects("status")   -> Pie chart
  +-> db_aggregate_defects("product")  -> Pareto chart
  +-> db_aggregate_defects_by_time()   -> Timeline line chart
```

### 3.5 Quality Report Flow (QCM Admin Only)

```
User selects data field, filters, chart type, clicks Generate
  |
  +-> set_generate_quality_report(app)
        +-> Read all filter combos and checkboxes
        +-> db_aggregate_defects_ex(field, filters, severity, category)
        +-> Calculate statistics (total, mean, max, min, std_dev)
        +-> Populate results table
        +-> Determine chart type (Bar, Pie, Line, Pareto)
        +-> If Line chart + Moving Average checked:
        |     +-> Calculate moving average overlay
        |     +-> If Forecast checked: calculate linear forecast
        |     +-> chart_set_overlay()
        +-> chart_set_data() -> Render chart
        +-> Update stats label
```

---

### 3.6 Comment Search Flow (Trend Analysis)

```
User clicks "Search Comments" on Manage tab
  |
  +-> fn_search_comments(app)
        +-> Build modal dialog:
        |     Row 1: [Keyword: ____] [Search] [Top Words] [View] [Export] [Close]
        |     Row 2: [From: date▼  ] [To: date▼  ]   (DTS_SHOWNONE, blank = no filter)
        |     Row 3: stats line
        |     Row 4: results listview
        +-> On Search:
        |     +-> sc_read_date(date_from) -> "YYYY-MM-DD 00:00:00" or NULL
        |     +-> sc_read_date(date_to,   end_of_day=true) -> "...23:59:59" or NULL
        |     +-> db_search_comments(keyword, date_from, date_to)
        |     |     - SELECT du.defect_id, du.comment, du.timestamp, p.name,
        |     |              de.serial_number, de.status, de.severity, ...
        |     |       FROM DefectUpdates du
        |     |       JOIN DefectEntries de ON du.defect_id = de.id
        |     |       LEFT JOIN Products p ON de.product_id = p.id
        |     |       WHERE du.comment LIKE ? COLLATE NOCASE
        |     |         [AND du.timestamp >= ?]  [AND du.timestamp <= ?]
        |     |       ORDER BY du.timestamp DESC LIMIT 5000
        |     +-> Populate listview, unique-defect/product tallies, stats line
        +-> On Top Words:
        |     +-> sc_show_top_words(listview)
        |           - Walk every row's Comment cell
        |           - Tokenize (alnum + apostrophe), lowercase
        |           - Drop tokens <3 chars, drop pure-digit, drop stopwords
        |           - Tally (linear scan, ~1k distinct words)
        |           - qsort by count desc
        |           - Show top 50 in modal popup (rank/word/hits/% of total)
        +-> On View Defect: defect summary + full comment thread (MessageBox)
        +-> On Export CSV: write all current rows as RFC 4180 CSV
```

> **Index support (v9):** `idx_du_timestamp` accelerates the `ORDER BY` step.
> The `LIKE '%kw%'` predicate itself is still a full scan of `DefectUpdates`;
> for very large datasets (>100k comments) consider migrating to SQLite FTS5.

---

## 4. Database Schema (11 Tables, Migration v9)

```
Migration (version INTEGER PK)
  |
Users (initials TEXT PK, role TEXT, password_hash TEXT)
  |
Products (id INTEGER PK, name TEXT UNIQUE)
  |
  +-> Stages (id PK, product_id FK, name, type, stage_order)
  |     UNIQUE(product_id, name)
  |
  +-> ProductionRecords (id PK, product_id FK, batch_number*, units, date, status)
  |   * DB column still named batch_number; surfaced as "Run Number" in UI
  |
DefectCategories (id PK, name TEXT UNIQUE)
  |
DefectStatuses (id PK, name TEXT UNIQUE)
  |
DefectEntries (id PK)
  +-> product_id FK -> Products
  +-> stage_found_id FK -> Stages
  +-> suspected_stage_id FK -> Stages
  +-> suspected_category_id FK -> DefectCategories
  +-> initials FK -> Users
  +-> updated_by FK -> Users
  +-> severity, serial_number, batch_number (surfaced as "Run Number"), status
  +-> custom_product, custom_stage_found, custom_suspected_stage, custom_suspected_category
  +-> created_at, last_updated
  |
  +-> DefectUpdates (id PK, defect_id FK, comment, user_initials FK, timestamp)
  |
  +-> Attachments (id PK, defect_id FK, file_path, uploaded_by FK, uploaded_at)
  |
AuditLog (id PK, defect_id FK, stage_id FK, action, user FK, timestamp, details)
```

**Indexes:**
- DefectEntries: product_id, stage_found_id, suspected_stage_id, category_id, serial_number, created_at, status (v9), severity (v9)
- AuditLog: defect_id, timestamp
- Attachments: defect_id
- DefectUpdates: defect_id, timestamp (v9)
- ProductionRecords: batch_number, product_id

---

## 5. Role-Based Access Control

```
Role Hierarchy: Assembler < Technician < Manager < Admin
                                                    + QCM Admin (user="QCM" + Admin)

Feature Access Matrix:
+---------------------------+----------+------------+---------+-------+
| Feature                   | Assembler| Technician | Manager | Admin |
+---------------------------+----------+------------+---------+-------+
| Log Defect                |    Y     |     Y      |    Y    |   Y   |
| View Defects              |    Y     |     Y      |    Y    |   Y   |
| Edit Defect               |    -     |     -      |    Y    |   Y   |
| Bulk Update Status        |    -     |     Y      |    Y    |   Y   |
| Analysis & Dashboard      |    Y     |     Y      |    Y    |   Y   |
| Export CSV                |    Y     |     Y      |    Y    |   Y   |
| Bulk CSV Import           |    -     |     Y      |    Y    |   Y   |
| Download Import Template  |    Y     |     Y      |    Y    |   Y   |
| Search Comments           |    Y     |     Y      |    Y    |   Y   |
| Add Product/Category      |    -     |     -      |    Y    |   Y   |
| Stage Management          |    -     |     -      |    -    |   Y   |
| Status Management         |    -     |     -      |    Y    |   Y   |
| User Management           |    -     |     -      |    -    |   Y   |
| Set/Clear Passwords       |    -     |     -      |    -    |   Y   |
| Production Runs           |    -     |     -      |    Y    |   Y   |
| Database Backup/Restore   |    -     |     -      |    Y    |   Y   |
| Legacy DB Import          |    -     |     -      |    Y    |   Y   |
| Quality Reports (QCM)     |    -     |     -      |    -    | QCM+A |
+---------------------------+----------+------------+---------+-------+
```

---

## 6. Chart Rendering Pipeline

```
chart_set_data(hwnd, type, labels, values, count)
  |
  +-> Store data in ChartData (window extra bytes)
  +-> InvalidateRect() -> triggers WM_PAINT
  |
  ChartWndProc -> WM_PAINT:
    +-> BeginPaint()
    +-> CreateCompatibleDC() + CreateCompatibleBitmap()  # Double buffer
    +-> FillRect(white background)
    +-> draw_title()
    +-> Switch on ChartType:
    |     CHART_BAR    -> draw_bar()     # Vertical bars + grid + labels
    |     CHART_PIE    -> draw_pie()     # Slices + legend + percentages
    |     CHART_LINE   -> draw_line()    # Line + area fill + overlay
    |     CHART_PARETO -> draw_pareto()  # Bars + cumulative % line
    +-> BitBlt() to screen DC           # Flip double buffer
    +-> Cleanup GDI objects
    +-> EndPaint()

  chart_export_bitmap(hwnd, filepath):
    +-> Render to memory bitmap (same pipeline)
    +-> Write BMP file header (BITMAPFILEHEADER + BITMAPINFOHEADER)
    +-> Write 24-bit RGB pixel data
```

---

## 7. Configuration Persistence

```
config_load(path)                     config_save(path)
  +-> Read JSON file                    +-> Create cJSON object
  +-> Parse with cJSON                  +-> Add "geometry" string
  +-> Extract "geometry" string         +-> Add "theme" string
  +-> Extract "theme" string            +-> cJSON_Print()
  +-> Return values                     +-> Write to file

Geometry format: "x,y,width,height"
Loaded on startup, saved on shutdown (WM_DESTROY)
Validated against screen bounds to prevent off-screen windows
```

---

## 8. Shutdown Flow

```
MainWndProc -> WM_DESTROY
  +-> PostQuitMessage(0)

MessageLoop exits
  |
  +-> app_shutdown(app)
        +-> Get window rect -> format geometry string
        +-> config_save(geometry, theme)
        +-> string_list_free(products, categories, statuses)
        +-> db_close()
  +-> HeapFree(AppState)
  +-> return 0
```

---

## 9. File Structure Summary

```
rework-log-c/
  CMakeLists.txt              # Build configuration
  build.bat                   # MinGW build script
  STATEMENT_OF_WORK.md        # Project specification
  FLOW_DOCUMENT.md            # This document
  include/
    constants.h               # Enums, IDs, buffer sizes, defaults
    database.h                # DB structs + 49 function declarations
    gui.h                     # AppState struct + 20 GUI functions
    functions.h               # 17 core operation functions
    settings.h                # 19 admin/settings functions
    utils.h                   # 34 utility functions
    chart.h                   # ChartType enum + 7 chart functions
  src/
    main.c         (280 LOC)  # WinMain, init, shutdown
    gui.c        (1,650 LOC)  # Window creation, tabs, login, message routing
    database.c   (1,880 LOC)  # SQLite schema, migrations, CRUD, passwords
    functions.c  (1,410 LOC)  # Defect CRUD, analysis, dashboard
    settings.c   (1,540 LOC)  # Admin operations, quality reports, user mgmt
    utils.c        (650 LOC)  # Validation, file ops, UI helpers, hashing
    chart.cpp    (1,240 LOC)  # GDI+ chart rendering (bar/pie/line/pareto)
    app.manifest              # Common controls v6 manifest
  lib/
    sqlite3.c / sqlite3.h    # SQLite3 amalgamation
    cJSON.c / cJSON.h         # JSON library
  build/
    bin/SWQ_RQDF_LOG.exe      # Built executable
```

**Total: ~8,700 lines of application code across 8 source files + 7 headers**
**153 public functions, 0 TODOs, 0 stubs**
