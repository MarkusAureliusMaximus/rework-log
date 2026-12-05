/*
 * test_serial_codes.c — SerialCodes / QR alias behavior (in-memory SQLite)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../include/database.h"
#include "../include/utils.h"
#include "../include/constants.h"

static int g_fail = 0;

static void expect_true(const char *name, int cond)
{
    if (cond) {
        printf("  PASS  %s\n", name);
    } else {
        printf("  FAIL  %s\n", name);
        g_fail++;
    }
}

int main(void)
{
    printf("validate_board_code\n");
    expect_true("accepts 7", validate_board_code("7"));
    expect_true("accepts zero-padded", validate_board_code("000000123"));
    expect_true("rejects empty", !validate_board_code(""));
    expect_true("rejects NULL", !validate_board_code(NULL));
    {
        char longc[MAX_BOARD_CODE_LEN + 8];
        memset(longc, 'x', sizeof(longc) - 1);
        longc[sizeof(longc) - 1] = '\0';
        expect_true("rejects 128+ chars", !validate_board_code(longc));
    }

    sqlite3 *db = db_open(":memory:");
    expect_true("db_open memory", db != NULL);
    if (!db) return 1;
    expect_true("db_create_tables", db_create_tables(db));
    expect_true("db_initialize_data", db_initialize_data(db));
    expect_true("migration is 16", db_get_migration_version(db) == 16);

    {
        sqlite3_stmt *st = NULL;
        int rc = sqlite3_prepare_v2(db,
            "SELECT name FROM sqlite_master WHERE type='table' AND name='SerialCodes'",
            -1, &st, NULL);
        expect_true("SerialCodes table prepare", rc == SQLITE_OK);
        expect_true("SerialCodes table exists",
                    rc == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW);
        if (st) sqlite3_finalize(st);
    }

    printf("add / resolve / uniqueness\n");
    char owner[MAX_SERIAL_LEN];
    expect_true("add 000000123 to SN-A",
        db_add_serial_code(db, "SN-A", "000000123", "QCM", 0, owner, sizeof(owner))
            == SERIAL_CODE_OK);
    expect_true("add 7 to SN-A",
        db_add_serial_code(db, "SN-A", "7", "QCM", 0, owner, sizeof(owner))
            == SERIAL_CODE_OK);

    SerialCodeEntry *codes = NULL;
    int n = db_fetch_serial_codes(db, "SN-A", &codes);
    expect_true("fetch count is 2", n == 2);
    free(codes);

    char serial[MAX_SERIAL_LEN];
    expect_true("resolve 7",
        db_resolve_serial_code(db, "7", serial, sizeof(serial))
        && _stricmp(serial, "SN-A") == 0);
    expect_true("resolve 000000123",
        db_resolve_serial_code(db, "000000123", serial, sizeof(serial))
        && _stricmp(serial, "SN-A") == 0);
    expect_true("unlinked 123 does not resolve",
        !db_resolve_serial_code(db, "123", serial, sizeof(serial)));

    expect_true("idempotent add 7 to SN-A",
        db_add_serial_code(db, "SN-A", "7", "QCM", 0, owner, sizeof(owner))
            == SERIAL_CODE_OK);
    n = db_fetch_serial_codes(db, "SN-A", &codes);
    expect_true("still 2 rows after idempotent add", n == 2);
    free(codes);

    owner[0] = '\0';
    expect_true("conflict add 7 to SN-B",
        db_add_serial_code(db, "SN-B", "7", "QCM", 0, owner, sizeof(owner))
            == SERIAL_CODE_CONFLICT);
    expect_true("conflict owner is SN-A", _stricmp(owner, "SN-A") == 0);

    expect_true("add ABC to SN-A",
        db_add_serial_code(db, "SN-A", "ABC", "QCM", 0, owner, sizeof(owner))
            == SERIAL_CODE_OK);
    expect_true("abc conflicts (NOCASE)",
        db_add_serial_code(db, "SN-B", "abc", "QCM", 0, owner, sizeof(owner))
            == SERIAL_CODE_CONFLICT);

    expect_true("empty code invalid",
        db_add_serial_code(db, "SN-A", "", "QCM", 0, owner, sizeof(owner))
            == SERIAL_CODE_INVALID);
    expect_true("empty serial invalid",
        db_add_serial_code(db, "", "ZZ", "QCM", 0, owner, sizeof(owner))
            == SERIAL_CODE_INVALID);

    n = db_fetch_serial_codes(db, "SN-A", &codes);
    int id7 = 0;
    for (int i = 0; i < n; i++) {
        if (strcmp(codes[i].code, "7") == 0)
            id7 = codes[i].id;
    }
    free(codes);
    expect_true("found id for 7", id7 > 0);
    expect_true("delete 7", db_delete_serial_code(db, id7));
    expect_true("7 no longer resolves",
        !db_resolve_serial_code(db, "7", serial, sizeof(serial)));

    expect_true("no defects yet", !db_serial_has_defects(db, "SN-A"));

    printf("FPY joins production runs\n");
    {
        DashboardMetrics m0;
        db_get_dashboard_metrics(db, &m0);
        expect_true("FPY N/A without production",
                    m0.total_units_produced == 0 && m0.first_pass_yield == 0.0);

        expect_true("add production run R1 100 units",
                    db_add_production_record(db, 0, "Widget", "R1", 100));

        DefectEntry e;
        memset(&e, 0, sizeof(e));
        str_copy(e.severity, "Minor", sizeof(e.severity));
        str_copy(e.status, "Open", sizeof(e.status));
        str_copy(e.initials, "QCM", MAX_INITIALS_LEN);
        str_copy(e.updated_by, "QCM", MAX_INITIALS_LEN);
        get_current_timestamp(e.last_updated, sizeof(e.last_updated));

        str_copy(e.serial_number, "SN-1", MAX_SERIAL_LEN);
        str_copy(e.run_number, "R1", MAX_RUN_LEN);
        expect_true("defect SN-1 on R1", db_insert_defect(db, &e) > 0);

        str_copy(e.serial_number, "SN-2", MAX_SERIAL_LEN);
        expect_true("defect SN-2 on R1", db_insert_defect(db, &e) > 0);

        str_copy(e.serial_number, "SN-ORPHAN", MAX_SERIAL_LEN);
        str_copy(e.run_number, "", MAX_RUN_LEN);
        expect_true("orphan defect no run", db_insert_defect(db, &e) > 0);

        DashboardMetrics m;
        db_get_dashboard_metrics(db, &m);
        expect_true("units produced 100", m.total_units_produced == 100);
        expect_true("units with defects = 2 (run-matched serials only)",
                    m.units_with_defects == 2);
        expect_true("defects on recorded runs = 2",
                    m.defects_on_recorded_runs == 2);
        expect_true("FPY 98%", m.first_pass_yield > 97.9 && m.first_pass_yield < 98.1);
        expect_true("DPMO uses run-matched defects not all defects",
                    m.dpmo > 19999.0 && m.dpmo < 20001.0);
    }

    printf("production upsert / FPY matching\n");
    {
        expect_true("duplicate R1 upserts instead of inserting",
                    db_add_production_record(db, 0, "Widget", "R1", 100));
        DashboardMetrics mdup;
        db_get_dashboard_metrics(db, &mdup);
        expect_true("duplicate add does not double units",
                    mdup.total_units_produced == 100);

        expect_true("add production V2 50 units",
                    db_add_production_record(db, 0, "Widget", "V2", 50));

        DefectEntry e2;
        memset(&e2, 0, sizeof(e2));
        str_copy(e2.severity, "Minor", sizeof(e2.severity));
        str_copy(e2.status, "Open", sizeof(e2.status));
        str_copy(e2.initials, "QCM", MAX_INITIALS_LEN);
        str_copy(e2.updated_by, "QCM", MAX_INITIALS_LEN);
        get_current_timestamp(e2.last_updated, sizeof(e2.last_updated));
        str_copy(e2.custom_product, "Widget", MAX_NAME_LEN);
        str_copy(e2.serial_number, "SN-CASE", MAX_SERIAL_LEN);
        str_copy(e2.run_number, "v2", MAX_RUN_LEN);
        expect_true("defect on v2 vs production V2", db_insert_defect(db, &e2) > 0);

        DashboardMetrics mcase;
        db_get_dashboard_metrics(db, &mcase);
        expect_true("case-insensitive run match counts the v2 defect",
                    mcase.defects_on_recorded_runs == 3); /* SN-1, SN-2, SN-CASE */

        RunRateRow *rates = NULL;
        int nrate = db_fetch_defect_rates_by_run(db, &rates);
        int v2_defects = -1;
        for (int i = 0; i < nrate; i++) {
            if (_stricmp(rates[i].run_number, "V2") == 0)
                v2_defects = rates[i].defect_count;
        }
        if (rates) free(rates);
        expect_true("rate-by-run counts v2 against V2", v2_defects == 1);

        expect_true("add Gadget run V2 80 units",
                    db_add_production_record(db, 0, "Gadget", "V2", 80));
        str_copy(e2.custom_product, "Gadget", MAX_NAME_LEN);
        str_copy(e2.serial_number, "SN-GADGET", MAX_SERIAL_LEN);
        str_copy(e2.run_number, "V2", MAX_RUN_LEN);
        expect_true("gadget defect on V2", db_insert_defect(db, &e2) > 0);

        RunRateRow *rates2 = NULL;
        int nrate2 = db_fetch_defect_rates_by_run(db, &rates2);
        int widget_v2 = -1, gadget_v2 = -1;
        for (int i = 0; i < nrate2; i++) {
            if (_stricmp(rates2[i].run_number, "V2") == 0 &&
                _stricmp(rates2[i].product_name, "Widget") == 0)
                widget_v2 = rates2[i].defect_count;
            if (_stricmp(rates2[i].run_number, "V2") == 0 &&
                _stricmp(rates2[i].product_name, "Gadget") == 0)
                gadget_v2 = rates2[i].defect_count;
        }
        if (rates2) free(rates2);
        expect_true("Widget V2 not contaminated by Gadget defect", widget_v2 == 1);
        expect_true("Gadget V2 counts its own defect", gadget_v2 == 1);

        str_copy(e2.custom_product, "Widget", MAX_NAME_LEN);
        str_copy(e2.run_number, "R1", MAX_RUN_LEN);
        e2.serial_number[0] = '\0';
        expect_true("no-serial defect 1", db_insert_defect(db, &e2) > 0);
        expect_true("no-serial defect 2", db_insert_defect(db, &e2) > 0);
        expect_true("no-serial defect 3", db_insert_defect(db, &e2) > 0);
        expect_true("no-serial defect 4", db_insert_defect(db, &e2) > 0);
        expect_true("no-serial defect 5", db_insert_defect(db, &e2) > 0);

        DashboardMetrics mns;
        db_get_dashboard_metrics(db, &mns);
        /* SN-1, SN-2 on R1; SN-CASE on Widget V2; SN-GADGET on Gadget V2; plus 1 no-serial unit on R1 */
        expect_true("five no-serial defects count as one failed unit",
                    mns.units_with_defects == 5);
    }

    printf("status catalog rename/delete\n");
    {
        expect_true("Open is builtin", db_status_is_builtin("Open"));
        expect_true("Hold is not builtin", !db_status_is_builtin("Hold"));
        expect_true("add Hold", db_add_status(db, "Hold"));
        expect_true("cannot rename Open", !db_rename_status(db, "Open", "Opened"));
        expect_true("cannot delete Open", !db_delete_status(db, "Open"));
        expect_true("rename Hold -> On Hold", db_rename_status(db, "Hold", "On Hold"));
        expect_true("Hold gone after rename",
                    db_get_status_usage_count(db, "Hold") == 0);
        expect_true("delete On Hold", db_delete_status(db, "On Hold"));
        expect_true("On Hold gone", db_get_status_usage_count(db, "On Hold") == 0);
    }

    printf("STAGE remap + date-window metrics\n");
    {
        DefectEntry er;
        memset(&er, 0, sizeof(er));
        str_copy(er.severity, "Minor", sizeof(er.severity));
        str_copy(er.status, "Open", sizeof(er.status));
        str_copy(er.initials, "QCM", MAX_INITIALS_LEN);
        str_copy(er.updated_by, "QCM", MAX_INITIALS_LEN);
        get_current_timestamp(er.last_updated, sizeof(er.last_updated));
        str_copy(er.custom_product, "Widget", MAX_NAME_LEN);
        str_copy(er.custom_suspected_stage, "Wave Solder", MAX_NAME_LEN);
        str_copy(er.serial_number, "SN-REMAP", MAX_SERIAL_LEN);
        int rid = db_insert_defect(db, &er);
        expect_true("legacy-style defect inserted", rid > 0);

        DefectEntry *got = db_get_defect(db, rid);
        expect_true("stage found empty before remap",
                    got && got->stage_found_name[0] == '\0');
        if (got) free(got);

        int nremap = db_remap_blank_stage_found(db);
        expect_true("remap updated at least one row", nremap >= 1);

        got = db_get_defect(db, rid);
        expect_true("stage found filled from suspected source",
                    got && _stricmp(got->stage_found_name, "Wave Solder") == 0);
        if (got) free(got);

        DashboardMetrics mall, mwin;
        db_get_dashboard_metrics(db, &mall);
        db_get_dashboard_metrics_ex(db, "2099-01-01", "2099-12-31", &mwin);
        expect_true("future window has no defects", mwin.total_count == 0);
        expect_true("all-time still has defects", mall.total_count > 0);
    }

    printf("CAPA / 8D\n");
    {
        DefectEntry e;
        memset(&e, 0, sizeof(e));
        str_copy(e.severity, "Critical", sizeof(e.severity));
        str_copy(e.status, "Open", sizeof(e.status));
        str_copy(e.initials, "QCM", MAX_INITIALS_LEN);
        str_copy(e.updated_by, "QCM", MAX_INITIALS_LEN);
        get_current_timestamp(e.last_updated, sizeof(e.last_updated));
        str_copy(e.serial_number, "SN-8D", MAX_SERIAL_LEN);
        int did = db_insert_defect(db, &e);
        expect_true("8D defect inserted", did > 0);
        expect_true("no CAPA yet", db_count_capa_for_defect(db, did) == 0);

        CapaRecord rec;
        memset(&rec, 0, sizeof(rec));
        rec.defect_id = did;
        str_copy(rec.d1_team, "QCM, SMT", sizeof(rec.d1_team));
        str_copy(rec.d2_problem, "Solder bridge on J2", sizeof(rec.d2_problem));
        str_copy(rec.d4_root_cause, "Stencil wear", sizeof(rec.d4_root_cause));
        str_copy(rec.status, "Open", sizeof(rec.status));
        str_copy(rec.owner, "QCM", sizeof(rec.owner));
        int cid = db_insert_capa(db, &rec);
        expect_true("insert CAPA", cid > 0);
        expect_true("one CAPA for defect", db_count_capa_for_defect(db, did) == 1);

        CapaRecord *got = db_get_capa(db, cid);
        expect_true("get CAPA problem text",
                    got && strcmp(got->d2_problem, "Solder bridge on J2") == 0);
        if (got) {
            str_copy(got->d5_corrective, "Replace stencil", sizeof(got->d5_corrective));
            str_copy(got->status, "Closed", sizeof(got->status));
            expect_true("update CAPA", db_update_capa(db, got));
            free(got);
        }
        got = db_get_capa(db, cid);
        expect_true("status Closed after update",
                    got && _stricmp(got->status, "Closed") == 0);
        expect_true("corrective stored",
                    got && strstr(got->d5_corrective, "stencil") != NULL);
        if (got) free(got);

        CapaRecord *list = NULL;
        int n = db_fetch_capa_for_defect(db, did, &list);
        expect_true("fetch count 1", n == 1);
        if (list) free(list);

        expect_true("delete CAPA", db_delete_capa(db, cid));
        expect_true("count 0 after delete", db_count_capa_for_defect(db, did) == 0);
        expect_true("get deleted is NULL", db_get_capa(db, cid) == NULL);
    }

    printf("v2.5.0 search, dates, close time, charts\n");
    {
        char pat[64];
        expect_true("like escapes percent",
                    sql_like_contains("100%", pat, (int)sizeof(pat))
                    && strcmp(pat, "%100\\%%") == 0);
        expect_true("like escapes underscore",
                    sql_like_contains("A_B", pat, (int)sizeof(pat))
                    && strcmp(pat, "%A\\_B%") == 0);
        expect_true("like escapes backslash",
                    sql_like_contains("a\\b", pat, (int)sizeof(pat))
                    && strcmp(pat, "%a\\\\b%") == 0);
        expect_true("like rejects tiny buffer",
                    !sql_like_contains("toolong", pat, 4));

        DefectEntry e;
        memset(&e, 0, sizeof(e));
        str_copy(e.severity, "Minor", sizeof(e.severity));
        str_copy(e.status, "Open", sizeof(e.status));
        str_copy(e.initials, "QCM", MAX_INITIALS_LEN);
        str_copy(e.updated_by, "QCM", MAX_INITIALS_LEN);
        str_copy(e.last_updated, "2024-06-01 12:00:00", sizeof(e.last_updated));
        str_copy(e.created_at, "2024-06-01 12:00:00", sizeof(e.created_at));
        str_copy(e.serial_number, "SN_1", MAX_SERIAL_LEN);
        expect_true("insert SN_1", db_insert_defect(db, &e) > 0);
        str_copy(e.serial_number, "SNX1", MAX_SERIAL_LEN);
        expect_true("insert SNX1", db_insert_defect(db, &e) > 0);

        DefectList *hit = db_fetch_defects(db, NULL, NULL, "SN_1", NULL, NULL, false, false);
        expect_true("underscore is literal in serial search",
                    hit && hit->count == 1 && strcmp(hit->entries[0].serial_number, "SN_1") == 0);
        if (hit) defect_list_free(hit);
        hit = db_fetch_defects(db, NULL, NULL, "sn_1", NULL, NULL, true, false);
        expect_true("search is case-insensitive",
                    hit && hit->count == 1 && _stricmp(hit->entries[0].serial_number, "SN_1") == 0);
        if (hit) defect_list_free(hit);

        str_copy(e.serial_number, "OLD-DATE", MAX_SERIAL_LEN);
        str_copy(e.created_at, "2020-01-01 08:00:00", sizeof(e.created_at));
        str_copy(e.last_updated, "2020-01-01 08:00:00", sizeof(e.last_updated));
        expect_true("insert old date", db_insert_defect(db, &e) > 0);
        str_copy(e.serial_number, "NEW-DATE", MAX_SERIAL_LEN);
        str_copy(e.created_at, "2024-06-01 08:00:00", sizeof(e.created_at));
        str_copy(e.last_updated, "2024-06-01 08:00:00", sizeof(e.last_updated));
        expect_true("insert new date", db_insert_defect(db, &e) > 0);
        hit = db_fetch_defects(db, NULL, NULL, "NEW-DATE",
                               "2024-01-01", "2024-12-31 23:59:59", false, false);
        expect_true("date window includes June 2024", hit && hit->count == 1);
        if (hit) defect_list_free(hit);
        hit = db_fetch_defects(db, NULL, NULL, "OLD-DATE",
                               "2024-01-01", "2024-12-31 23:59:59", false, false);
        expect_true("date window excludes 2020", hit && hit->count == 0);
        if (hit) defect_list_free(hit);

        str_copy(e.serial_number, "OPEN-UNIT", MAX_SERIAL_LEN);
        str_copy(e.status, "Open", sizeof(e.status));
        str_copy(e.created_at, "2024-06-02 08:00:00", sizeof(e.created_at));
        expect_true("open 1", db_insert_defect(db, &e) > 0);
        expect_true("open 2", db_insert_defect(db, &e) > 0);
        str_copy(e.status, "Resolved", sizeof(e.status));
        str_copy(e.closed_at, "2024-06-03 09:00:00", sizeof(e.closed_at));
        int closed_id = db_insert_defect(db, &e);
        expect_true("resolved sibling", closed_id > 0);
        expect_true("open count ignores resolved",
                    db_count_open_for_serial(db, "OPEN-UNIT") == 2);
        expect_true("open count is case-insensitive",
                    db_count_open_for_serial(db, "open-unit") == 2);

        char stamped[64] = "";
        expect_true("close stamps closed_at",
                    db_update_defect_status(db, closed_id, "Resolved", "QCM"));
        db_copy_closed_at(db, closed_id, stamped, (int)sizeof(stamped));
        expect_true("closed_at loaded", stamped[0] != '\0');
        DefectEntry *loaded = db_get_defect(db, closed_id);
        expect_true("get_defect returns closed_at",
                    loaded && strcmp(loaded->closed_at, stamped) == 0);
        if (loaded) free(loaded);
        expect_true("reopen clears closed_at",
                    db_update_defect_status(db, closed_id, "Open", "QCM"));
        char cleared[64] = "x";
        db_copy_closed_at(db, closed_id, cleared, (int)sizeof(cleared));
        expect_true("closed_at empty after reopen", cleared[0] == '\0');
        expect_true("restore original close time",
                    db_update_defect_status_ex(db, closed_id, "Resolved", "QCM", stamped));
        char restored[64] = "";
        db_copy_closed_at(db, closed_id, restored, (int)sizeof(restored));
        expect_true("restored closed_at matches stamp", strcmp(restored, stamped) == 0);

        str_copy(e.serial_number, "TS-CRIT", MAX_SERIAL_LEN);
        str_copy(e.status, "Open", sizeof(e.status));
        e.closed_at[0] = '\0';
        str_copy(e.severity, "Critical", sizeof(e.severity));
        str_copy(e.created_at, "2024-03-15 08:00:00", sizeof(e.created_at));
        str_copy(e.custom_suspected_category, "", MAX_NAME_LEN);
        expect_true("critical march", db_insert_defect(db, &e) > 0);
        str_copy(e.serial_number, "TS-MIN", MAX_SERIAL_LEN);
        str_copy(e.severity, "Minor", sizeof(e.severity));
        expect_true("minor march", db_insert_defect(db, &e) > 0);

        TimeSeriesRow *ts = NULL;
        int nts = db_aggregate_defects_by_time(db, "monthly", NULL, NULL, NULL,
                                               NULL, NULL, "Critical", NULL, false, &ts);
        int march = 0;
        for (int i = 0; i < nts; i++) {
            if (strcmp(ts[i].period, "2024-03") == 0)
                march = ts[i].count;
        }
        if (ts) free(ts);
        expect_true("line chart severity filter keeps Critical only", march == 1);

        AggregateRow *src = NULL;
        int nsrc = db_aggregate_suspected_sources(db, NULL, NULL, "TS-CRIT",
                                                  NULL, NULL, &src);
        int none = 0, solder = 0;
        for (int i = 0; i < nsrc; i++) {
            if (strcmp(src[i].label, "None") == 0) none = src[i].count;
            if (strcmp(src[i].label, "Category: Solder") == 0) solder = src[i].count;
        }
        if (src) free(src);
        expect_true("unassigned source counts as None, not a fake 1", none == 1);
        expect_true("no solder yet", solder == 0);

        str_copy(e.serial_number, "TS-SOLDER", MAX_SERIAL_LEN);
        str_copy(e.custom_suspected_category, "Solder", MAX_NAME_LEN);
        expect_true("solder defect", db_insert_defect(db, &e) > 0);
        src = NULL;
        nsrc = db_aggregate_suspected_sources(db, NULL, NULL, "TS-",
                                              NULL, NULL, &src);
        none = 0;
        solder = 0;
        for (int i = 0; i < nsrc; i++) {
            if (strcmp(src[i].label, "None") == 0) none = src[i].count;
            if (strcmp(src[i].label, "Category: Solder") == 0) solder = src[i].count;
        }
        if (src) free(src);
        expect_true("serial LIKE still finds the three TS rows' sources",
                    none == 2 && solder == 1);
    }

    printf("v2.6.0 dates, import duplicates, repeats\n");
    {
        expect_true("span is 7 days",
                    days_between_span("2024-01-01", "2024-01-08") == 7);
        expect_true("future span is 0",
                    days_between_span("2024-01-08", "2024-01-01") == 0);
        char from[32], to[40];
        expect_true("last 7 preset",
                    date_range_preset(DATE_RANGE_LAST_7, from, (int)sizeof(from), to, (int)sizeof(to)));
        expect_true("preset from is a day", strlen(from) == 10 && from[4] == '-');
        expect_true("preset to is end of day", strstr(to, " 23:59:59") != NULL);
        expect_true("preset from is not after to", strncmp(from, to, 10) <= 0);
        expect_true("this month starts on the 1st",
                    date_range_preset(DATE_RANGE_THIS_MONTH, from, (int)sizeof(from), to, (int)sizeof(to))
                    && strcmp(from + 8, "01") == 0);

        DefectEntry e;
        memset(&e, 0, sizeof(e));
        str_copy(e.severity, "Major", sizeof(e.severity));
        str_copy(e.status, "Open", sizeof(e.status));
        str_copy(e.initials, "QCM", MAX_INITIALS_LEN);
        str_copy(e.updated_by, "QCM", MAX_INITIALS_LEN);
        str_copy(e.serial_number, "EDIT-DATE", MAX_SERIAL_LEN);
        str_copy(e.created_at, "2020-01-01 08:30:00", sizeof(e.created_at));
        str_copy(e.last_updated, "2020-01-01 08:30:00", sizeof(e.last_updated));
        int eid = db_insert_defect(db, &e);
        expect_true("insert for created edit", eid > 0);
        DefectEntry *loaded = db_get_defect(db, eid);
        expect_true("loaded for edit", loaded != NULL);
        if (loaded) {
            str_copy(loaded->created_at, "2021-06-15 08:30:00", sizeof(loaded->created_at));
            str_copy(loaded->last_updated, "2026-09-21 10:00:00", sizeof(loaded->last_updated));
            expect_true("update created date", db_update_defect(db, eid, loaded));
            free(loaded);
        }
        loaded = db_get_defect(db, eid);
        expect_true("created date stored",
                    loaded && strncmp(loaded->created_at, "2021-06-15", 10) == 0);
        if (loaded) free(loaded);

        str_copy(e.serial_number, "DUP-UNIT", MAX_SERIAL_LEN);
        str_copy(e.created_at, "2024-05-01 09:00:00", sizeof(e.created_at));
        str_copy(e.last_updated, "2024-05-01 09:00:00", sizeof(e.last_updated));
        str_copy(e.custom_suspected_category, "Solder", MAX_NAME_LEN);
        int d1 = db_insert_defect(db, &e);
        expect_true("dup row 1", d1 > 0);
        expect_true("comment saved", db_add_comment(db, d1, "bridge", "QCM"));
        expect_true("same serial day comment exists",
                    db_import_row_exists(db, "dup-unit", "2024-05-01 00:00:00", "bridge"));
        expect_true("different comment is new",
                    !db_import_row_exists(db, "DUP-UNIT", "2024-05-01", "other"));
        expect_true("different day is new",
                    !db_import_row_exists(db, "DUP-UNIT", "2024-05-02", "bridge"));
        expect_true("blank serial is never a duplicate",
                    !db_import_row_exists(db, "", "2024-05-01", "bridge"));

        str_copy(e.created_at, "2024-05-10 09:00:00", sizeof(e.created_at));
        expect_true("dup row 2 open", db_insert_defect(db, &e) > 0);
        RepeatSerialRow *reps = NULL;
        int nr = db_fetch_repeat_serials(db, &reps);
        int open_dups = 0, cat_back = 0;
        for (int i = 0; i < nr; i++) {
            if (_stricmp(reps[i].serial_number, "DUP-UNIT") != 0) continue;
            if (strcmp(reps[i].kind, "Open duplicates") == 0 && reps[i].count >= 2)
                open_dups = reps[i].count;
            if (strcmp(reps[i].kind, "Same category") == 0 &&
                _stricmp(reps[i].category, "Solder") == 0)
                cat_back = reps[i].count;
        }
        if (reps) free(reps);
        expect_true("two open defects on one serial", open_dups >= 2);
        expect_true("same category within 30 days", cat_back >= 2);
    }

    printf("components\n");
    {
        char display[MAX_COMPONENT_LEN], key[MAX_COMPONENT_LEN];
        expect_true("blank component is allowed",
                    component_canonicalize("   ", display, sizeof(display), key, sizeof(key))
                    && display[0] == '\0');
        expect_true("keeps first spelling and collapses space",
                    component_canonicalize("  Fil   102 ", display, sizeof(display),
                                           key, sizeof(key))
                    && strcmp(display, "Fil 102") == 0
                    && strcmp(key, "fil 102") == 0);
        expect_true("rejects punctuation",
                    !component_canonicalize("R101!", display, sizeof(display),
                                            key, sizeof(key)));

        char canon[MAX_COMPONENT_LEN];
        expect_true("remember R101",
                    db_remember_component(db, "R101", canon, sizeof(canon))
                    && strcmp(canon, "R101") == 0);
        expect_true("r101 reuses R101",
                    db_remember_component(db, "  r101 ", canon, sizeof(canon))
                    && strcmp(canon, "R101") == 0);
        expect_true("remember Fil102",
                    db_remember_component(db, "Fil102", canon, sizeof(canon))
                    && strcmp(canon, "Fil102") == 0);
        expect_true("blank remember clears",
                    db_remember_component(db, "", canon, sizeof(canon))
                    && canon[0] == '\0');
        expect_true("bang is rejected",
                    !db_remember_component(db, "R101!", canon, sizeof(canon)));
        expect_true("remember part number",
                    db_remember_part_number(db, "ERJ-6ENF1001V", canon, sizeof(canon))
                    && strcmp(canon, "ERJ-6ENF1001V") == 0);
        expect_true("part number spelling reused",
                    db_remember_part_number(db, "  erj-6enf1001v ", canon, sizeof(canon))
                    && strcmp(canon, "ERJ-6ENF1001V") == 0);
        expect_true("part number bang rejected",
                    !db_remember_part_number(db, "ERJ!", canon, sizeof(canon)));

        StringList *names = db_fetch_components(db);
        expect_true("two remembered names", names && names->count == 2);
        if (names) string_list_free(names);

        DefectEntry e;
        memset(&e, 0, sizeof(e));
        str_copy(e.severity, "Major", sizeof(e.severity));
        str_copy(e.status, "Open", sizeof(e.status));
        str_copy(e.initials, "QCM", MAX_INITIALS_LEN);
        str_copy(e.updated_by, "QCM", MAX_INITIALS_LEN);
        get_current_timestamp(e.last_updated, sizeof(e.last_updated));
        str_copy(e.custom_product, "Special Widget", MAX_NAME_LEN);
        str_copy(e.custom_stage_found, "Incoming", MAX_NAME_LEN);
        str_copy(e.custom_suspected_stage, "Rework bench", MAX_NAME_LEN);
        str_copy(e.custom_suspected_category, "Solder splash", MAX_NAME_LEN);
        str_copy(e.serial_number, "OTHER-1", MAX_SERIAL_LEN);
        str_copy(e.component, "R101", MAX_COMPONENT_LEN);
        int id1 = db_insert_defect(db, &e);
        expect_true("other-product defect stored", id1 > 0);
        str_copy(e.serial_number, "OTHER-2", MAX_SERIAL_LEN);
        str_copy(e.component, "R101", MAX_COMPONENT_LEN);
        expect_true("second R101 defect", db_insert_defect(db, &e) > 0);
        str_copy(e.serial_number, "OTHER-3", MAX_SERIAL_LEN);
        str_copy(e.component, "Fil102", MAX_COMPONENT_LEN);
        expect_true("Fil102 defect", db_insert_defect(db, &e) > 0);
        str_copy(e.serial_number, "OTHER-4", MAX_SERIAL_LEN);
        e.component[0] = '\0';
        expect_true("blank component defect", db_insert_defect(db, &e) > 0);

        DefectEntry *loaded = db_get_defect(db, id1);
        expect_true("custom stage kept",
                    loaded && strcmp(loaded->custom_stage_found, "Incoming") == 0);
        expect_true("custom source kept",
                    loaded && strcmp(loaded->custom_suspected_stage, "Rework bench") == 0);
        expect_true("component loaded",
                    loaded && strcmp(loaded->component, "R101") == 0);
        if (loaded) {
            str_copy(loaded->component, "Fil102", MAX_COMPONENT_LEN);
            expect_true("component update", db_update_defect(db, id1, loaded));
            free(loaded);
        }
        loaded = db_get_defect(db, id1);
        expect_true("component updated to Fil102",
                    loaded && strcmp(loaded->component, "Fil102") == 0);
        if (loaded) {
            str_copy(loaded->component, "R101", MAX_COMPONENT_LEN);
            str_copy(loaded->part_number, "ERJ-6ENF1001V", MAX_PART_NUMBER_LEN);
            expect_true("part number update", db_update_defect(db, id1, loaded));
            free(loaded);
        }
        loaded = db_get_defect(db, id1);
        expect_true("part number stored",
                    loaded && strcmp(loaded->part_number, "ERJ-6ENF1001V") == 0);
        if (loaded) free(loaded);

        DefectList *found = db_fetch_defects(db, "All", "All", "fil102", NULL, NULL, true, false);
        expect_true("search finds Fil102", found && found->count == 1);
        if (found) defect_list_free(found);

        found = db_fetch_defects(db, "All", "All", "erj-6enf", NULL, NULL, true, false);
        expect_true("search finds part number", found && found->count == 1);
        if (found) defect_list_free(found);

        AggregateRow *rows = NULL;
        int n = db_aggregate_defects_ex(db, "component", NULL, NULL, NULL, NULL, NULL,
                                        NULL, NULL, false, &rows);
        int r101 = 0, fil = 0, blank_labels = 0;
        for (int i = 0; i < n; i++) {
            if (rows[i].label[0] == '\0') blank_labels++;
            if (strcmp(rows[i].label, "R101") == 0) r101 = rows[i].count;
            if (strcmp(rows[i].label, "Fil102") == 0) fil = rows[i].count;
        }
        if (rows) free(rows);
        expect_true("R101 counted twice", r101 == 2);
        expect_true("Fil102 counted once", fil == 1);
        expect_true("blank component is not a chart row", blank_labels == 0 && n == 2);

        rows = NULL;
        n = db_aggregate_defects(db, "component", NULL, NULL, NULL, NULL, NULL, &rows);
        r101 = 0;
        fil = 0;
        blank_labels = 0;
        for (int i = 0; i < n; i++) {
            if (rows[i].label[0] == '\0') blank_labels++;
            if (strcmp(rows[i].label, "R101") == 0) r101 = rows[i].count;
            if (strcmp(rows[i].label, "Fil102") == 0) fil = rows[i].count;
        }
        if (rows) free(rows);
        expect_true("analyze component chart counts R101", r101 == 2);
        expect_true("analyze component chart counts Fil102", fil == 1);
        expect_true("analyze component chart skips blanks", blank_labels == 0 && n == 2);

        rows = NULL;
        n = db_aggregate_defects(db, "part_number", NULL, NULL, NULL, NULL, NULL, &rows);
        {
            int erj = 0;
            blank_labels = 0;
            for (int i = 0; i < n; i++) {
                if (rows[i].label[0] == '\0') blank_labels++;
                if (strcmp(rows[i].label, "ERJ-6ENF1001V") == 0) erj = rows[i].count;
            }
            if (rows) free(rows);
            expect_true("part number chart counts ERJ-6ENF1001V", erj == 1);
            expect_true("blank part number is not a chart row", blank_labels == 0 && n == 1);
        }

        DashboardMetrics m;
        db_get_dashboard_metrics(db, &m);
        expect_true("top component is R101",
                    strcmp(m.top_component, "R101") == 0 && m.top_component_count == 2);

        {
            DefectPart two[2];
            DefectPart got[MAX_DEFECT_PARTS];
            int mid, gn, saw_u12 = 0, saw_c3 = 0;
            TimeGroupRow *tg = NULL;
            int tn;
            memset(two, 0, sizeof(two));
            str_copy(two[0].component, "U12", MAX_COMPONENT_LEN);
            str_copy(two[0].part_number, "RC0805", MAX_PART_NUMBER_LEN);
            str_copy(two[1].component, "C3", MAX_COMPONENT_LEN);
            str_copy(e.serial_number, "OTHER-MULTI", MAX_SERIAL_LEN);
            e.component[0] = '\0';
            e.part_number[0] = '\0';
            mid = db_insert_defect(db, &e);
            expect_true("multi-part defect stored", mid > 0);
            expect_true("two parts saved", db_replace_defect_parts(db, mid, two, 2));
            loaded = db_get_defect(db, mid);
            expect_true("first pair stays in the columns",
                        loaded && strcmp(loaded->component, "U12") == 0
                        && strcmp(loaded->part_number, "RC0805") == 0);
            if (loaded) {
                str_copy(loaded->severity, "Minor", sizeof(loaded->severity));
                expect_true("update leaves a multi-part list alone",
                            db_update_defect(db, mid, loaded));
                free(loaded);
            }
            gn = db_fetch_defect_parts(db, mid, got, MAX_DEFECT_PARTS);
            expect_true("both parts still stored",
                        gn == 2 && strcmp(got[0].component, "U12") == 0
                        && strcmp(got[1].component, "C3") == 0);
            found = db_fetch_defects(db, "All", "All", "RC0805", NULL, NULL, true, false);
            expect_true("search finds the second part number", found && found->count == 1);
            if (found) defect_list_free(found);
            found = db_fetch_defects(db, "All", "All", "C3", NULL, NULL, true, false);
            expect_true("search finds the second designator", found && found->count == 1);
            if (found) defect_list_free(found);
            rows = NULL;
            n = db_aggregate_defects(db, "component", NULL, NULL, NULL, NULL, NULL, &rows);
            for (int i = 0; i < n; i++) {
                if (strcmp(rows[i].label, "U12") == 0) saw_u12 = rows[i].count;
                if (strcmp(rows[i].label, "C3") == 0) saw_c3 = rows[i].count;
            }
            if (rows) free(rows);
            expect_true("component chart counts each replaced part",
                        saw_u12 == 1 && saw_c3 == 1);
            tn = db_aggregate_time_by_group(db, "daily", NULL, NULL, NULL, NULL, NULL,
                                            NULL, NULL, false, "component", &tg);
            saw_u12 = 0;
            for (int i = 0; i < tn; i++) {
                if (strcmp(tg[i].label, "U12") == 0 && tg[i].count >= 1)
                    saw_u12 = 1;
            }
            if (tg) free(tg);
            expect_true("time chart can follow component", saw_u12 == 1);
        }

        str_copy(e.serial_number, "OTHER-SENTINEL", MAX_SERIAL_LEN);
        str_copy(e.custom_product, "Other", MAX_NAME_LEN);
        e.component[0] = '\0';
        expect_true("sentinel other row stored", db_insert_defect(db, &e) > 0);

        StringList *customs = db_fetch_custom_product_names(db);
        int saw_widget = 0, saw_other = 0;
        if (customs) {
            for (int i = 0; i < customs->count; i++) {
                if (strcmp(customs->items[i], "Special Widget") == 0) saw_widget = 1;
                if (_stricmp(customs->items[i], "Other") == 0) saw_other = 1;
            }
        }
        expect_true("custom product name is listed", saw_widget == 1);
        expect_true("Other is not a custom product name", customs && saw_other == 0);
        if (customs) string_list_free(customs);

        StringList *cats = db_fetch_custom_category_names(db);
        int saw_splash = 0, saw_cat_other = 0, saw_all = 0;
        if (cats) {
            for (int i = 0; i < cats->count; i++) {
                if (strcmp(cats->items[i], "Solder splash") == 0) saw_splash = 1;
                if (_stricmp(cats->items[i], "Other") == 0) saw_cat_other = 1;
                if (_stricmp(cats->items[i], "All") == 0) saw_all = 1;
            }
        }
        expect_true("custom category name is listed", saw_splash == 1);
        expect_true("Other is not a custom category name", cats && saw_cat_other == 0);
        expect_true("All is not a custom category name", saw_all == 0);
        if (cats) string_list_free(cats);

        str_copy(e.serial_number, "CAT-OTHER", MAX_SERIAL_LEN);
        str_copy(e.custom_suspected_category, "Other", MAX_NAME_LEN);
        expect_true("sentinel category row stored", db_insert_defect(db, &e) > 0);
        cats = db_fetch_custom_category_names(db);
        saw_cat_other = 0;
        saw_splash = 0;
        if (cats) {
            for (int i = 0; i < cats->count; i++) {
                if (_stricmp(cats->items[i], "Other") == 0) saw_cat_other = 1;
                if (strcmp(cats->items[i], "Solder splash") == 0) saw_splash = 1;
            }
            string_list_free(cats);
        }
        expect_true("stored Other category stays out of the filter", saw_cat_other == 0);
        expect_true("typed category remains after the sentinel row", saw_splash == 1);
    }

    printf("shop weeks\n");
    {
        /* Same Monday rule as the SQL: %w 0=Sunday, days back = (wday + 6) % 7. */
        const char *stamps[] = {
            "2025-12-28 12:00:00",
            "2025-12-29 12:00:00",
            "2026-01-01 12:00:00"
        };
        char labels[3][32];
        int i;
        for (i = 0; i < 3; i++) {
            int y, m, d;
            struct tm t;
            memset(&t, 0, sizeof(t));
            sscanf(stamps[i], "%d-%d-%d", &y, &m, &d);
            t.tm_year = y - 1900;
            t.tm_mon = m - 1;
            t.tm_mday = d;
            t.tm_hour = 12;
            t.tm_isdst = -1;
            mktime(&t);
            t.tm_mday -= (t.tm_wday + 6) % 7;
            t.tm_isdst = -1;
            mktime(&t);
            snprintf(labels[i], sizeof(labels[i]), "Wk %04d-%02d-%02d",
                     t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
        }
        expect_true("Sunday and the next Monday are different weeks",
                    strcmp(labels[0], labels[1]) != 0);
        expect_true("Thursday shares the Monday week",
                    strcmp(labels[1], labels[2]) == 0);
        expect_true("week label is not a single day stamp",
                    strncmp(labels[1], "Wk ", 3) == 0 && strlen(labels[1]) == 13);

        DefectEntry w;
        memset(&w, 0, sizeof(w));
        str_copy(w.severity, "Minor", sizeof(w.severity));
        str_copy(w.status, "Open", sizeof(w.status));
        str_copy(w.initials, "QCM", MAX_INITIALS_LEN);
        str_copy(w.updated_by, "QCM", MAX_INITIALS_LEN);
        get_current_timestamp(w.last_updated, sizeof(w.last_updated));
        str_copy(w.custom_product, "Week Widget", MAX_NAME_LEN);
        for (i = 0; i < 3; i++) {
            char serial[32];
            snprintf(serial, sizeof(serial), "WEEK-%d", i);
            str_copy(w.serial_number, serial, MAX_SERIAL_LEN);
            str_copy(w.created_at, stamps[i], sizeof(w.created_at));
            expect_true("week row stored", db_insert_defect(db, &w) > 0);
        }
        TimeSeriesRow *ts = NULL;
        int nts = db_aggregate_defects_by_time(db, "Weekly", NULL, "Week Widget",
                                               NULL, NULL, NULL, NULL, NULL, false, &ts);
        int sun = 0, mon = 0, old_style = 0;
        for (i = 0; i < nts; i++) {
            if (strncmp(ts[i].period, "Wk ", 3) != 0 || strstr(ts[i].period, "-W") != NULL)
                old_style++;
            if (strcmp(ts[i].period, labels[0]) == 0) sun = ts[i].count;
            if (strcmp(ts[i].period, labels[1]) == 0) mon = ts[i].count;
        }
        if (ts) free(ts);
        expect_true("weekly label is Wk plus the Monday", old_style == 0 && nts == 2);
        expect_true("Sunday stands in its own shop week", sun == 1);
        expect_true("New Year stays with the Monday week", mon == 2);
    }

    printf("export paths\n");
    {
        char out[MAX_PATH_LEN];
        expect_true("chart path beside csv",
                    path_with_suffix("C:\\reviews\\june.csv", "_product", ".bmp",
                                     out, (int)sizeof(out))
                    && strcmp(out, "C:\\reviews\\june_product.bmp") == 0);
        expect_true("data path beside bmp",
                    path_with_suffix("C:\\reviews\\june.bmp", "_data", ".csv",
                                     out, (int)sizeof(out))
                    && strcmp(out, "C:\\reviews\\june_data.csv") == 0);
        expect_true("dot in a folder is kept",
                    path_with_suffix("C:\\reviews.old\\june.csv", "_time", ".bmp",
                                     out, (int)sizeof(out))
                    && strcmp(out, "C:\\reviews.old\\june_time.bmp") == 0);
    }

    db_close(db);
    printf("\n%d failure(s)\n", g_fail);
    return g_fail ? 1 : 0;
}
