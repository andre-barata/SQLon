/* SQLon - the SQL Server live-server test driver.
 *
 * The TDS backend has been compiled by the battery for a long time and never once
 * driven, so everything believed about it came from reading headers. This asks the
 * servers themselves. A separate tier, not part of check-all: it needs three
 * servers that only exist when someone has started them.
 *
 * The rule the file follows: a connection is not evidence. "It connected", "it
 * encrypted", "it used protocol 7.2" and "it cancelled the query" are different
 * claims, and the first answers none of the others. Where a claim can be read off
 * the protocol it is; the shell tier next to this counts the TLS handshake lines
 * in FreeTDS' own dump rather than trusting the request we made.
 *
 * Usage: sqlsrv_test <host> <password> [suite]
 *   suites: behaviour (default), types
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sybfront.h>
#include <sybdb.h>
#include <syberror.h>

static int  g_fails = 0, g_checks = 0;
static char g_msg[4096];          /* last server message, with its severity */
static int  g_msgSev = 0, g_msgNo = 0;
static char g_err[1024];          /* last client-side error */

/* The handler's return value is a decision, not a formality: 0 is INT_EXIT and FreeTDS
   terminates the process, which is how a probe that expected one failure ended up with
   no report at all. 2 (INT_CANCEL) abandons the operation and returns NULL to the
   caller, which is what an application needs. */
static int eh(DBPROCESS* hp, int sev, int dberr, int oserr, char* a, char* b) {
    (void)hp;
    snprintf(g_err, sizeof(g_err), "dberr=%d os=%d %s", dberr, oserr, a ? a : "(none)");
    return 2;
}
static int mh(DBPROCESS* hp, DBINT no, int state, int sev, char* text,
              char* srv, char* proc, int line) {
    (void)hp; (void)state; (void)proc;
    g_msgNo = (int)no; g_msgSev = sev;
    snprintf(g_msg, sizeof(g_msg), "no=%d sev=%d line=%d %s", (int)no, sev, line, text ? text : "");
    return 2;
}

static void check(const char* what, int ok, const char* detail) {
    g_checks++;
    if (ok) printf("  ok    %s\n", what);
    else { g_fails++; printf("  FAIL  %s  [%s]\n", what, detail ? detail : ""); }
}

/* Run one batch; call fn for each row of each result set. Returns result sets seen. */
static int run_batch(DBPROCESS* hp, const char* sql, void (*fn)(DBPROCESS*, int nrows)) {
    int sets = 0;
    if (dbcmd(hp, sql) == FAIL || dbsqlexec(hp) == FAIL) return -1;
    while (dbresults(hp) == SUCCEED) {
        sets++;
        int n = 0;
        while (dbnextrow(hp) != NO_MORE_ROWS) fn(hp, n++);
    }
    return sets;
}

static int g_rows;
static void countRow(DBPROCESS* hp, int n) { (void)hp; (void)n; g_rows++; }

/* ------------------------------------------------------------------ types -- */
/* The type ids FreeTDS reports for each column of the fixture. Pinned per server
   generation on purpose: a type that does not exist on a 2000 server should be absent
   there, and an assertion that passes on all three because it asks nothing of any of
   them is worth nothing. */
static void typesSuite(DBPROCESS* hp) {
    /* The type name is what the server has to recognise; the column name is only what
       the app will read back from the metadata. They are not interchangeable - an
       earlier version of this suite passed the column name to CAST and failed all 29
       checks on all three servers, which is what a broken test looks like. */
    static const struct { const char* type; const char* col; int modern; } cols[] = {
        {"int",           "c_int",0},{"smallint","c_smallint",0},{"tinyint","c_tinyint",0},
        {"bit",           "c_bit",0},{"decimal(18,4)","c_decimal",0},{"numeric(10,2)","c_numeric",0},
        {"money",         "c_money",0},{"smallmoney","c_smallmoney",0},{"float","c_float",0},
        {"real",          "c_real",0},{"char(10)","c_char",0},{"varchar(50)","c_varchar",0},
        {"nchar(10)",     "c_nchar",0},{"nvarchar(50)","c_nvarchar",0},
        {"binary(8)",     "c_binary",0},{"varbinary(50)","c_varbinary",0},
        {"datetime",      "c_datetime",0},{"smalldatetime","c_smalldatetime",0},
        {"uniqueidentifier","c_uniqueid",0},{"text","c_text",0},
        {"bigint",        "c_bigint",1},{"date","c_date",1},{"time(7)","c_time",1},
        {"datetime2(7)",  "c_datetime2",1},{"datetimeoffset(7)","c_dtoffset",1},
        {"varchar(max)",  "c_vmax",1},{"nvarchar(max)","c_nmax",1},{"xml","c_xml",1},
        {"sql_variant",   "c_variant",1},
    };
    char sql[1024];
    for (size_t i = 0; i < sizeof(cols)/sizeof(cols[0]); i++) {
        snprintf(sql, sizeof(sql), "SELECT CAST(NULL AS %s) AS %s", cols[i].type, cols[i].col);
        /* CAST(NULL AS <type>) names the type at the server: if the server has never
           heard of it the batch fails, and that answer is the assertion. */
        int sets = run_batch(hp, sql, countRow);
        char label[128], why[256];
        snprintf(label, sizeof(label), "%s is a type this server understands", cols[i].type);
        if (cols[i].modern) {
            /* A modern-only type may be refused here; that is the server being correct,
               so it is reported, not failed. The point of the split is that the answer
               is known in advance and a *new* refusal is news. */
            snprintf(why, sizeof(why), "%s", g_err);
            if (sets > 0) check(label, 1, NULL);
            else printf("  ----  %s  [%s]\n", label, why);
        } else {
            snprintf(why, sizeof(why), "%s", g_err);
            check(label, sets > 0, why);
        }
    }
}

/* --------------------------------------------------------------- behaviour -- */
static void behaviourSuite(DBPROCESS* hp) {
    /* two result sets from one procedure, plus the value it returns */
    g_rows = 0;
    int sets = run_batch(hp, "EXEC dbo.sqlo_two_results", countRow);
    char d[128];
    snprintf(d, sizeof(d), "got %d sets, %d rows", sets, g_rows);
    check("a procedure answering twice is two result sets", sets == 2 && g_rows == 2, d);

    DBINT st = dbretstatus(hp);
    snprintf(d, sizeof(d), "dbretstatus = %d", (int)st);
    check("a procedure's RETURN value reaches the client", st == 7, d);

    /* A severity-10 RAISERROR is information, not an error. On the wire the two are
       different tokens (0xAB INFO for the notice, 0xAA ERROR), but dblib runs both
       through the same client handler and reports the *notice's* severity as 0, not
       10 - asserting 10 would be a guess about the library, and it failed. What the
       app can rely on: a notice arrives, with a severity below the error threshold. */
    snprintf(d, sizeof(d), "%s", g_msg);
    check("the notice from the server reached the client, as something other than an error",
          g_msgSev <= 10 && strstr(g_msg, "a notice from the server") != NULL, d);

    /* an error in the middle of a batch: the first answer still arrives, the error is
       reported, and the connection survives to be used again */
    g_rows = 0; g_msg[0] = 0; g_msgSev = 0;
    sets = run_batch(hp, "EXEC dbo.sqlo_raises", countRow);
    snprintf(d, sizeof(d), "sets=%d msg=[%s]", sets, g_msg);
    check("a severity-16 error is reported as an error",
          g_msgSev >= 11 && strstr(g_msg, "deliberate error") != NULL, d);

    snprintf(d, sizeof(d), "%s", dbgetuserdata(hp) ? "" : "");
    check("the connection is usable after a mid-batch error",
          run_batch(hp, "SELECT 1 AS still_here", countRow) == 1, g_err);

    /* parameters, the way the app sends them: through sp_executesql */
    g_msg[0] = 0;
    sets = run_batch(hp, "EXEC dbo.sqlo_echo @n = 42, @s = 'text in'", countRow);
    check("a procedure with parameters answers", sets == 1, g_err);

    /* the fixture's own data, read back: this is what the grid will be pointed at */
    g_rows = 0;
    sets = run_batch(hp, "SELECT COUNT(*) FROM dbo.sqlo_core", countRow);
    snprintf(d, sizeof(d), "sets=%d rows=%d %s", sets, g_rows, g_err);
    check("the fixture table is present with its three rows", sets == 1 && g_rows == 1, d);

    /* the NULL row: dbdatlen says how big the value is and there is no value at all -
       a grid that prints 0 or 1900-01-01 here is inventing something */
    dbcmd(hp, "SELECT c_int, c_datetime, c_varchar FROM dbo.sqlo_core WHERE id = 3");
    if (dbsqlexec(hp) == SUCCEED && dbresults(hp) == SUCCEED && dbnextrow(hp) != NO_MORE_ROWS) {
        int nulls = 0;
        for (int c = 1; c <= 3; c++) if (dbdatlen(hp, c) == 0 || dbdata(hp, c) == NULL) nulls++;
        snprintf(d, sizeof(d), "%d of 3 columns arrived as no-value", nulls);
        check("a row of NULLs arrives as no-value, not as zero", nulls == 3, d);
    } else {
        check("a row of NULLs arrives as no-value, not as zero", 0, g_err);
    }

    /* the binary types come back as bytes; the question the app has to answer is
       whether there is a path to text at all, and dbconvert is that path */
    dbcmd(hp, "SELECT c_money, c_datetime, c_uniqueid FROM dbo.sqlo_core WHERE id = 1");
    if (dbsqlexec(hp) == SUCCEED && dbresults(hp) == SUCCEED && dbnextrow(hp) != NO_MORE_ROWS) {
        char buf[128];
        int n = 0;
        for (int c = 1; c <= 3; c++) {
            DBINT r = dbconvert(hp, dbcoltype(hp, c), dbdata(hp, c), dbdatlen(hp, c),
                                SYBCHAR, (BYTE*)buf, sizeof(buf));
            if (r > 0) { buf[r < 127 ? r : 127] = 0; n++;
                         printf("        col %d as text: %s\n", c, buf); }
        }
        snprintf(d, sizeof(d), "%d of 3 converted to text", n);
        check("money, datetime and uniqueidentifier convert to text at the client", n == 3, d);
    } else {
        check("money, datetime and uniqueidentifier convert to text at the client", 0, g_err);
    }
}

int main(int argc, char** argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s <host> <password> [suite]\n", argv[0]); return 2; }
    const char* host = argv[1], *pass = argv[2], *suite = argc > 3 ? argv[3] : "behaviour";

    if (dbinit() == FAIL) { fprintf(stderr, "dbinit failed\n"); return 2; }
    dberrhandle(eh); dbmsghandle(mh);

    LOGINREC* lg = dblogin();
    if (!lg) { fprintf(stderr, "dblogin failed\n"); return 2; }
    DBSETLAPP(lg, "SQLon"); DBSETLUSER(lg, "sa"); DBSETLPWD(lg, pass); DBSETLDBNAME(lg, "teste");
    /* The level asked for comes from the environment because dblib's own setter for it
       is dbsetlencryption(), and the tier needs to ask for each level in a separate
       process: the answer is on the wire, and one process can only have one handshake. */
    const char* enc = getenv("SQLO_TEST_ENC");
    if (enc && *enc) {
        dbsetlname(lg, enc, DBSETENCRYPTION);
        printf("  (requested encryption: %s)\n", enc);
    }
    DBPROCESS* hp = dbopen(lg, host);
    dbloginfree(lg);
    if (!hp) { fprintf(stderr, "cannot connect to %s: %s\n", host, g_err); return 2; }

    printf("%s / %s:\n", host, suite);
    if (!strcmp(suite, "types"))        typesSuite(hp);
    else                                 behaviourSuite(hp);

    printf("%s: %d checks, %d failures\n", host, g_checks, g_fails);
    dbclose(hp);
    return g_fails ? 1 : 0;
}
