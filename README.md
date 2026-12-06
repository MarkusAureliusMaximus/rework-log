# Rework Log

A generic **rework / defect log for electronics production floors**.

Rework Log is a native Windows desktop application written in **C (C11) with the Win32 API and SQLite**. It records defects found during assembly and test, tracks them through to resolution, and turns the history into quality metrics and charts. It builds to a single, statically linked executable with no runtime dependencies.

> **No real data is included.** This repository contains source code only. Product names, serial numbers, initials and part numbers in the sample file `Template_EXAMPLE_DATA.csv` are invented. The app starts with an empty database, and your records stay in a local `defect.db` file that is git-ignored.

## Features

- **Defect logging**: product, stage found, category, severity, serial number, run number, component / part number, comments, attachments, and initials-based login
- **Manage and edit**: filterable list, detail view, change tracking, bulk status updates, undo, multi-part defects
- **Serial / QR code aliases** for scanned labels
- **Analysis**: date-range filters, daily, weekly and monthly grouping, aging report, comment search with top-word frequency, CSV export
- **Quality reports and charts** (GDI+): bar, line and Pareto charts, FPY, defects per 1000, MTTR, moving average and linear forecast
- **8D report** helper, print preview, and email summary (Outlook/MAPI or `mailto:`)
- **Bulk CSV import** with preview, duplicate detection and per-row error reporting. "Download Template" in Settings generates a blank template
- **Settings and admin**: products, stages, categories, statuses, users and roles (Admin / Manager / Technician / Assembler), optional salted SHA-256 passwords, themes
- **Database tools**: schema migrations, online backup / restore, auto-backup, legacy database import
- **Multi-user mode on a network share**: SQLite journal and sync settings switch automatically (see [NETWORK_DEPLOY.md](NETWORK_DEPLOY.md))
- Full audit log, per-monitor DPI awareness and UTF-8 throughout

## Build

Requirements: Windows 10/11 x64, [CMake](https://cmake.org/) 3.16+, and either MinGW-w64 (GCC) or MSVC. The first CMake configure needs internet access: it downloads the official SQLite 3.51.3 amalgamation (`lib/sqlite3.c`, about 9 MB, checksum-verified), which is not stored in this repository. The application icon is stored as base64 text (`src/app.ico.b64`) and decoded on first configure (Windows `certutil`, or `base64 -d` on Linux/macOS).

**MinGW-w64 (MSYS2):**

```bat
build.bat
```

`build.bat` builds from the folder it lives in and prints the path of the resulting executable (`build\bin\SWQ_RQDF_LOG.exe`). Edit the `PATH` line at the top if your tools are installed elsewhere.

**Manually, or with MSVC:**

```bat
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

The CMake project also builds a `test_serial_codes` executable from `tests/test_serial_codes.c`.

## Running and trying it out

1. Run the executable. On first launch it creates `defect.db` next to it.
2. Log in with your initials (2-5 letters or digits).
3. Optionally try the bulk import with the sample data: **Settings -> Bulk Import CSV**, choose `Template_EXAMPLE_DATA.csv`. Lines starting with `#` are ignored.

## Repository layout

| Path | Contents |
|------|----------|
| `src/`, `include/` | Application source (C, plus one C++ file for GDI+ charts) |
| `lib/` | cJSON and the SQLite header. `sqlite3.c` is downloaded by CMake on first configure |
| `tests/` | Unit tests |
| `legacy/clion-early/` | An early prototype of the C port, kept for history |
| `FLOW_DOCUMENT.md`, `STATEMENT_OF_WORK.md` | Design and architecture notes |

## License

MIT, see [LICENSE](LICENSE). Bundled third-party code is covered in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
