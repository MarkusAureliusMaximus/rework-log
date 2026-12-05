# Network multi-user deployment (v2.2.0)

## How the plant runs this app

1. Place the full folder (exe + `defect.db` + `attachments/` + `backups/`) on a **network share**.
2. Each user opens `SWQ_RQDF_LOG.exe` from that share (shortcut is fine).
3. All users share **one** `defect.db` on that share.
4. Login initials are for **audit only** (who logged, updated, or commented).

## What v2.1 does for network safety

| Setting | Local disk | Network share (UNC / mapped drive) |
|---------|------------|-------------------------------------|
| Journal | WAL | **DELETE** (WAL is unsafe over SMB) |
| Synchronous | NORMAL | **FULL** |
| Busy timeout | 10 s | **30 s** (writers queue) |
| mmap | 256 MB | **off** |
| Status bar | Local | **Network multi-user** + DPI % |

Also:

- Auto-refresh every **15 seconds** on Manage / Analyze / Dashboard (see peers’ entries).
- Online backup API (`sqlite3_backup`) for consistent copies.
- Auto-backup every **4 hours** while the app runs → `backups/defect_autobackup_*.db`.

## Ops checklist

- Give the share folder **read/write** to production/quality AD groups.
- Prefer a single logical share path for everyone (same UNC).
- Schedule an IT-level **server-side copy** of `defect.db` + `backups/` nightly (app auto-backup is not a full disaster-recovery plan).
- If two people write at the same instant, one waits (busy timeout); they do not corrupt each other under normal Windows file locking. Avoid opening the DB with external tools while the floor is busy.
- After upgrading the exe, launch once so migration **v10** (`closed_at`) applies for everyone.

## Login policy (audit tracking)

- Users enter initials (2–5 alphanumeric).
- Unknown initials still create an Assembler (floor-friendly).
- Optional passwords remain available for Admin accounts if you want them; not required for multi-user.

## Quality metrics (honest labels)

- **FPY** and **DPMU / defects per 1000** need **production runs** with units produced.
- **MTTR** uses **closed_at** (set when status becomes Resolved/Scrapped), not “last edit time.”
- Quality Report **Closed Runs Only** filters to defects whose run is Closed in Manage Production Runs.
