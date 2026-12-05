# Statement of Work: SWQ Rework/Defect Log 2.0.0 - C Native Rewrite

**Project:** SWQ-RQDF-LOG 2.0.0 Native C Implementation
**Date:** 2026-03-27 (last revised 2026-05-27)
**Version:** 2.0.0

> **2026-05-27 revision:** "Batch" terminology replaced with "Run" everywhere in the
> UI and in C internals; the underlying SQLite column name `batch_number` is retained
> for backward compatibility (no destructive schema change). Added bulk-import
> template export and comment search across all defects. Schema bumped to v9 for
> performance indexes on `DefectUpdates.timestamp`, `DefectEntries.status`,
> `DefectEntries.severity`.
>
> **2026-05-27 PM — production stress-test prep (Priority 8):** SQLite tuned
> (`synchronous=NORMAL`, 20MB page cache, 256MB mmap, WAL autocheckpoint);
> prepared-statement cache on hot write paths; Comment Search gained date-range
> pickers and a Top Words frequency report; Manage tab "Serial" filter expanded
> to unified "Search" across serial / run / product / status / category / comments;
> right-click context menu on Manage table; `WM_DPICHANGED` handler for
> multi-monitor moves; file-dialog static buffers split per-function.

---

## 1. Project Overview

Rewrite the existing Python/PyQt6-based Defect Tracking Tool as a native C application
targeting Windows, using the Win32 API for the GUI and SQLite3 for data persistence.
The new application will replicate all core functionality of the original while delivering
improved startup time, reduced memory footprint, zero Python/runtime dependencies, and
single-binary deployment.

---

## 2. Scope of Work

### 2.1 Core Modules (Direct Port)

| Module | Description | Source Reference |
|--------|-------------|-----------------|
| **Database Layer** | SQLite3 schema creation, migrations (v1-v7), CRUD operations, index management, foreign key enforcement | `database.py` (331 lines) |
| **Authentication** | Initials-based login, auto-creation of Assembler role, role lookup | `main.py:submit_login()` |
| **Defect Logging** | Full defect entry form with product/stage/category/severity/serial/**run**/comment/attachment fields, custom "Other" entries, validation, audit trail | `functions.py:log_defect()` |
| **Defect Management** | Filtered table view, view details dialog, edit dialog with change tracking, bulk status update, attachment management | `functions.py` (view/edit/bulk/delete) |
| **Data Analysis** | Filtered queries by product/status/serial/date range, time granularity (daily/weekly/monthly), CSV export, aging report | `functions.py:update_analysis()` |
| **Dashboard** | Key metrics (open count, resolution rate, critical count), extended dashboard with per-product/per-stage breakdowns | `functions.py:update_dashboard()` |
| **Settings & Admin** | Add product/stage/category, stage reorder/rename/delete, status management, theme selection, user management, production run management | `settings_functions.py` (1,397 lines) |
| **Database Admin** | Backup/restore, legacy DB import (products, stages, defects), CSV bulk import | `settings_functions.py` |
| **Quality Reports** | Multi-field aggregation, secondary data fields, bar/line/pareto charts, moving average, linear forecast, audit report | `quality_functions.py` (530 lines) |
| **Input Validation** | Sanitize input, validate serial/run numbers, schema validation | `utils.py` |
| **Comment Search** | Cross-defect keyword search of `DefectUpdates.comment` (case-insensitive, optional date range), with View Defect + CSV export | new in v9 (no Python equivalent) |
| **Import Template Export** | Generate a CSV template with proper headers and example rows so users can prepare bulk imports correctly | new in v9 (no Python equivalent) |
| **Configuration** | JSON config persistence (window geometry, theme) | `main.py:load_config()` |

### 2.2 Database Schema (11 Tables)

All tables from the Python implementation will be recreated identically:

1. **Migration** - Schema version tracking
2. **Users** - Initials (PK), role (Admin/Manager/Technician/Assembler)
3. **Products** - Auto-increment ID, unique name
4. **Stages** - Product-linked, typed (assembly/test/inspection), ordered
5. **DefectCategories** - Unique category names
6. **DefectStatuses** - Unique status names
7. **DefectEntries** - Main defect records with FK relationships, dual custom fields
8. **DefectUpdates** - Comment history per defect
9. **Attachments** - File references per defect
10. **AuditLog** - Complete audit trail of all operations
11. **ProductionRecords** - Run tracking with status (DB column name `batch_number` retained)

### 2.3 Role-Based Access Control

| Role | Permissions |
|------|-------------|
| **Admin** | All features, stage CRUD, DB management, status management |
| **Manager** | Most Admin features, DB backup/restore, no stage management |
| **Technician** | Bulk import, all view/analysis, no admin functions |
| **Assembler** | Log defects, view defects, limited analytics |
| **QCM Admin** | Quality Report tab (user="QCM" AND role="Admin") |

### 2.4 GUI Tabs (Win32 Tab Control)

1. **Log Defect** - Form with combo boxes, text entries, file browser
2. **Manage Defects** - List view with filters, action buttons
3. **Analyze Data** - Filtered data table with date range pickers
4. **Dashboard** - Metric labels, summary statistics
5. **Settings** - Admin forms, stage table, user management
6. **Database** - Backup/restore/import buttons
7. **Quality Report** - Advanced filtering, chart type selection (QCM Admin only)
8. **Help** - Static help text display

---

## 3. Technical Architecture

### 3.1 Technology Stack

| Component | Technology |
|-----------|-----------|
| Language | C11 (ISO/IEC 9899:2011) |
| GUI Framework | Win32 API (native Windows controls) |
| Database | SQLite 3.x (amalgamation, statically linked) |
| JSON Config | cJSON (lightweight, MIT licensed) |
| Build System | CMake 3.16+ |
| Compiler | MSVC (cl.exe) or MinGW-w64 (gcc) |
| Target OS | Windows 10/11 (x64) |

### 3.2 File Structure

```
rework-log-c/
  CMakeLists.txt
  include/
    constants.h        - Global constants, enums, column definitions
    database.h         - Database API declarations
    gui.h              - Window/control creation declarations
    functions.h        - Core defect operations declarations
    settings.h         - Settings/admin operations declarations
    utils.h            - Utility function declarations
  src/
    main.c             - Entry point, WinMain, message loop
    database.c         - SQLite3 schema, migrations, CRUD
    gui.c              - Win32 window creation, tab setup, controls
    functions.c        - Defect log/view/edit/bulk/analysis/dashboard
    settings.c         - Products/stages/categories/users/production
    utils.c            - Input validation, error handling, helpers
  lib/
    sqlite3.c          - SQLite3 amalgamation
    sqlite3.h          - SQLite3 header
    cJSON.c            - cJSON library
    cJSON.h            - cJSON header
  STATEMENT_OF_WORK.md
```

### 3.3 Data Flow

```
WinMain() -> CreateMainWindow() -> ShowLoginDialog()
  -> ValidateLogin() -> db_get_or_create_user()
  -> CreateTabControl() -> PopulateAllTabs()
  -> MessageLoop { WndProc -> HandleTabEvents() }
```

### 3.4 Key Design Decisions

- **Single-threaded GUI** with Win32 message pump (no background threads for simplicity)
- **SQLite3 amalgamation** compiled directly into the binary (zero external DLLs)
- **Parameterized queries** throughout to prevent SQL injection
- **UTF-8 internally**, wide-char at Win32 API boundary
- **In-memory caches** for products, categories, statuses, stages (same as Python version)
- **Transaction-wrapped writes** with rollback on failure
- **Audit logging** on every mutating operation

---

## 4. Feature Parity Matrix

| Feature | Python Original | C Native | Notes |
|---------|:-:|:-:|-------|
| Login (initials) | Y | Y | Modal dialog |
| Role-based access | Y | Y | 4 roles + QCM Admin |
| Log defect | Y | Y | Full form with validation |
| Custom "Other" entries | Y | Y | Toggle-enabled text fields |
| View defect details | Y | Y | Modal dialog with history |
| Edit defect | Y | Y | Change tracking + audit |
| Bulk status update | Y | Y | Multi-select in list view |
| File attachments | Y | Y | Copy to attachments dir |
| Comment history | Y | Y | Timestamped per-defect |
| Audit log | Y | Y | All operations tracked |
| Manage table filters | Y | Y | Status/product/serial |
| Analysis with date range | Y | Y | Daily/weekly/monthly |
| Dashboard metrics | Y | Y | Open/resolution/critical |
| Matplotlib charts | Y | N | Replaced with GDI+ drawing or data tables |
| Pareto/trend/forecast | Y | Partial | Data computation preserved; visual via data tables |
| CSV export | Y | Y | Standard file I/O |
| PNG chart export | Y | N | Charts rendered as data tables instead |
| Add product/stage/category | Y | Y | |
| Stage reorder/rename/delete | Y | Y | Admin only |
| Status management | Y | Y | Admin/Manager |
| Theme selection | Y | N | Native Win32 look |
| Bulk CSV import | Y | Y | Full validation |
| Legacy DB import | Y | Y | Products/stages/defects |
| Database backup/restore | Y | Y | File copy operations |
| User management | Y | Y | CRUD with roles |
| Production run management | Y | Y | Add/edit/close |
| Quality reports | Y | Y | Data aggregation preserved |
| Schema migration | Y | Y | Version 1-9 |
| Comment search (trends) | N | Y | New in v9 — modal dialog from Manage tab |
| Import template export | N | Y | New in v9 — Download Template button in Settings |
| Window geometry save | Y | Y | JSON config |

---

## 5. Deliverables

1. **Complete C source code** - All `.c` and `.h` files
2. **CMakeLists.txt** - Cross-compiler build configuration
3. **SQLite3 amalgamation** - Bundled in `lib/`
4. **cJSON library** - Bundled in `lib/`
5. **This Statement of Work** - Project documentation
6. **Compatible database** - Same SQLite schema, interoperable with Python version

---

## 6. Build & Deployment

### Build Requirements
- CMake 3.16+
- C compiler: MSVC 2019+ or MinGW-w64 8+
- Windows SDK (for Win32 API headers)

### Build Commands
```bash
cd rework-log-c
mkdir build && cd build
cmake .. -G "Visual Studio 17 2022"
cmake --build . --config Release
```

### Deployment
- Single executable + `defect.db` + `attachments/` directory
- No runtime dependencies (SQLite3 statically linked)
- Config file auto-created on first run

---

## 7. Constraints & Assumptions

1. Charts are replaced with tabular data presentation (no native C charting library)
2. The application targets Windows only (Win32 API)
3. The database schema is 100% compatible with the Python version
4. File attachment viewing delegates to the OS default handler (`ShellExecute`)
5. Print functionality delegates to the OS print dialog where applicable
6. Theme support is omitted (native Windows controls provide consistent look)

---

## 8. Risk Mitigation

| Risk | Mitigation |
|------|-----------|
| Win32 API complexity | Modular code with clear separation of GUI/logic/data |
| Memory management | Consistent malloc/free patterns, buffer size constants |
| SQL injection | Parameterized queries exclusively |
| Data corruption | Transaction-wrapped writes with rollback |
| Schema drift | Version-gated migration system |
| Binary size | SQLite amalgamation adds ~1MB; total binary ~2MB |
