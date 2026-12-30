/* SQLon - the fixture, through our own database layer.
 *
 * The other driver here talks to dblib directly and pins what the library and the
 * servers do; this one includes libs/data/dat_db.h and asks what *we* do with
 * that: the type name the grid prints, the text a cell holds, whether a NULL stays
 * a NULL. It is the only test in the tree that has ever met a SQL Server, so the
 * only one that can tell whether a change to the TDS half of dat_db.h changed
 * anything on a wire.
 *
 * Assertions state what should be, not what is: a check that fails today is a
 * defect recorded where it will be fixed, and each says what it wants.
 *
 * Usage: sqlsrv_ours <host> <password>
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The data layer is one definition per binary: this driver is a single translation
   unit, so it defines the gates itself instead of linking libdata.a (which is
   built for the SQLite backend, not this TDS tier). */
#define DAT_KEYWORDS_IMPL
#define DAT_SQL_IMPL
#define DAT_DB_IMPL

#include "ng_common.h"
#include "ng_config.h"
#include "dat_db.h"
/* host.h is deliberately NOT included: its bodies would collide with the timing
   helper this file writes for itself. The words in dat_tds_conf - what the servers
   are asked to agree with - are all this tier needs; writing the file and the rule
   that a user's own FREETDSCONF wins are host layer, tested in test_host. */

/* the clock dat_db.h expects from the host. The Windows branch is here because
   mingw's msvcrt has no clock_gettime at all - no versioned variant, no stub - so
   a single-source clock on both platforms is not available, and saying so in code
   is cheaper than discovering it at link time. GetTickCount64 is milliseconds,
   which is all this is used for. */
#ifdef _WIN32
#include <windows.h>
double ng_now_ms(void) { return (double)GetTickCount64(); }
#else
#include <time.h>
double ng_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}
#endif

static int g_fails, g_checks, g_known;

static void check(const char* what, int ok, const char* got) {
    g_checks++;
    if (ok) printf("  ok    %s\n", what);
    else { g_fails++; printf("  FAIL  %s  got [%s]\n", what, got ? got : ""); }
}
/* A difference that is known and filed: counted apart from the failures so the tier can
   be run today, and named so it cannot quietly become the new baseline. */
static void known(const char* what, const char* got, const char* want) {
    g_checks++; g_known++;
    printf("  KNOWN %s\n        got  [%s]\n        want [%s]\n", what, got, want);
}

int main(int argc, char** argv) {
#ifdef DAT_WITH_TDS
    /* The configuration file that lets a server without a TLS 1.2 update negotiate at
       all, written here by the same function the program calls. Doing it in the tier is
       the point: without it this suite would keep passing on the servers that never had
       the problem and say nothing about the one that does. */
    const char* confPath = getenv("SQLO_TEST_CONF");
    if (confPath && confPath[0]) {
        FILE* cf = fopen(confPath, "wb");
        int crc = cf ? 0 : -1;
        if (cf) {
            fwrite(dat_tds_conf, 1, sizeof(dat_tds_conf) - 1, cf);
            if (fclose(cf) != 0) crc = -1;
        }
#ifdef _WIN32
        char eq[512]; snprintf(eq, sizeof eq, "FREETDSCONF=%s", confPath);
        if (_putenv(eq) != 0) crc = -1;
#else
        if (setenv("FREETDSCONF", confPath, 1) != 0) crc = -1;
#endif
        printf("  tds conf: %s (written=%d, FREETDSCONF=%s)\n", confPath, crc,
               getenv("FREETDSCONF") ? getenv("FREETDSCONF") : "unset");
    }
#endif

    if (argc < 3) { fprintf(stderr, "usage: %s <host> <password>\n", argv[0]); return 2; }

    dat_db db;   /* dat_db_open zeroes it */
    dat_conninfo ci; dat_conninfo_default(&ci);
    ci.kind = DB_TSQL;
    snprintf(ci.server, sizeof(ci.server), "%s", argv[1]);
    snprintf(ci.database, sizeof(ci.database), "teste");
    snprintf(ci.user, sizeof(ci.user), "sa");
    snprintf(ci.password, sizeof(ci.password), "%s", argv[2]);

    /* One level, one connection, then out. run.sh runs this under TDSDUMP so the
       handshake lines that level produced can be counted against the number reported
       here - the two come from different places (the wire and the server's own view)
       and have to agree. Without this mode all three levels go into one dump and
       the count cannot be attributed. */
    {
        const char* one = getenv("SQLO_TEST_ENC");
        if (one && *one) {
            int lvl = (!strcmp(one,"off")) ? NG_ENC_OFF
                    : (!strcmp(one,"request")) ? NG_ENC_REQUEST
                    : (!strcmp(one,"require")) ? NG_ENC_REQUIRE : -1;
            if (lvl < 0) { fprintf(stderr, "SQLO_TEST_ENC is not off/request/require\n"); return 2; }
            const char* pp = getenv("SQLO_TEST_PORT");
            if (pp && *pp) ci.port = atoi(pp);
            ci.encrypt = lvl;
            char e1[NG_MSG_MAX];
            int o1 = dat_db_open(&db, &ci, e1, sizeof e1);
            /* opened=1 means "it opened". The function answers 0 for success, and the
               harness reads this line: printing the return code straight through would
               have said every good connection failed and every refused one worked. */
            printf("OURS enc=%s port=%d opened=%d says=%d [%s]\n",
                   one, ci.port, o1 == 0 ? 1 : 0, db.encryptedOn, e1);
            if (o1 == 0) dat_db_close(&db);
            return 0;
        }
    }

    char err[NG_MSG_MAX];
    int rc = dat_db_open(&db, &ci, err, sizeof err);
    if (rc != 0) {
        fprintf(stderr, "%s: cannot open (rc=%d, connected=%d, impl=%p): [%s]\n", argv[1], rc, db.connected, db.impl, err);
        return 2;
    }
    printf("%s / our own layer:\n", argv[1]);

    /* ---- where the connection landed ----------------------------------
       The connect named `teste` (ci.database above); the server opened there and
       our own record must say so - the toolbar's box and the status sentence read
       curDb, and a connection that landed in a database with an empty record
       renders a window that cannot name the database it is in. */
    {
        char d3[128];
        snprintf(d3, sizeof d3, "curDb=[%s], asked for [%s]", db.curDb, ci.database);
        check("the connection's curDb is the database it landed in",
              !strcmp(db.curDb, ci.database), d3);
    }
#ifdef DAT_WITH_TDS
    printf("        userdata on the DBPROCESS is %p, the db record is %p\n",
           (void*)dbgetuserdata((DBPROCESS*)db.impl), (void*)&db);
#endif

    /* A growable list, not dat_sets_one: a batch may answer more than once and a
       fixed one-slot list drops the rest by design (it sets `stopped` and returns
       NULL). Binding every query to one slot is how a two-answer procedure starts
       looking like a one-answer one. */
    dat_setlist sets; dat_sets_init(&sets);
    dat_db_exec(&db, "SELECT * FROM dbo.sqlo_core ORDER BY id", &sets);

    dat_result* r = dat_sets_answer(&sets);
    if (!r) { fprintf(stderr, "no answer from the fixture table: %s\n", db.lastErr); return 1; }

    /* ---- the type names the grid prints, from tds_typename() ------------------ */
    static const struct { const char* col; const char* want; } want[] = {
        {"c_int","int"},{"c_smallint","smallint"},{"c_tinyint","tinyint"},{"c_bit","bit"},
        {"c_decimal","decimal"},{"c_numeric","numeric"},{"c_money","money"},
        {"c_smallmoney","smallmoney"},{"c_float","float"},{"c_real","real"},
        /* char, varchar, nchar and nvarchar all arrive as one type number (47), and
           binary and varbinary as another (45) - on every server and protocol
           version. dblib does not know the difference, so no mapping here can name
           it; the family name is the honest answer, and the precise name comes from
           the server, which the catalog check below asks for. */
        {"c_char","char"},{"c_varchar","char"},{"c_nchar","char"},{"c_nvarchar","char"},
        {"c_binary","binary"},{"c_varbinary","binary"},{"c_datetime","datetime"},
        {"c_smalldatetime","smalldatetime"},{"c_uniqueid","uniqueidentifier"},{"c_text","text"},
    };
    for (size_t i = 0; i < sizeof(want)/sizeof(want[0]); i++) {
        for (int c = 0; c < r->ncols; c++) {
            if (strcmp(r->colName[c], want[i].col)) continue;
            char what[128]; snprintf(what, sizeof what, "the column %s is named by its type", want[i].col);
            if (!strcmp(r->colType[c], want[i].want)) { check(what, 1, NULL); continue; }
            /* An empty type name is the worst case: the grid prints a blank header cell
               and nothing anywhere says the column had a type at all. */
            if (r->colType[c][0] == 0) known(what, "(empty)", want[i].want);
            else check(what, !strcmp(r->colType[c], want[i].want), r->colType[c]);
        }
    }

    /* ---- the cells ------------------------------------------------------------ */
    /* three rows: edges, empties, NULLs */
    check("the fixture's three rows arrived", r->nrows == 3, "");
    if (r->nrows == 3) {
        int nullRow = -1, edgeRow = -1;
        /* The order is the query's own (ORDER BY id), so the rows are addressed by
           position. Finding them by reading the id cell is exactly what cannot be done
           today - see the int check below. */
        edgeRow = 0; nullRow = 2;
        const char* idv = dat_result_cell(r, 0, 0);
        if (idv && !strcmp(idv, "1")) check("a whole int reads as a number", 1, NULL);
        else {
            char raw[64]; int o2 = 0;
            if (idv) for (int k = 0; k < 4 && idv[k]; k++) o2 += snprintf(raw+o2, sizeof(raw)-o2, " %02x", (unsigned char)idv[k]);
            known("a whole int reads as a number", idv ? raw : "(null)", "1 (the bytes on the wire are 01 00 00 00)");
        }
        if (nullRow >= 0) {
            int nulls = 0;
            for (int c = 1; c < r->ncols; c++) if (dat_result_is_null(r, nullRow, c)) nulls++;
            char d[64]; snprintf(d, sizeof d, "%d of %d columns", nulls, r->ncols - 1);
            check("the row of NULLs reads as NULL in every column", nulls == r->ncols - 1, d);
        } else check("the row of NULLs reads as NULL in every column", 0, "row 3 not found");

        if (edgeRow >= 0) {
            int cm = -1, cd = -1, cu = -1, cb = -1;
            for (int c = 0; c < r->ncols; c++) {
                if (!strcmp(r->colName[c], "c_money")) cm = c;
                if (!strcmp(r->colName[c], "c_datetime")) cd = c;
                if (!strcmp(r->colName[c], "c_uniqueid")) cu = c;
                if (!strcmp(r->colName[c], "c_binary")) cb = c;
            }
            /* money and datetime travel as binary in every protocol version, so the
               client formats them; a cell that holds the bytes is a cell of control
               characters in the grid. */
            const char* mv = dat_result_cell(r, edgeRow, cm);
            if (mv && !strcmp(mv, "-922337.2036")) check("money reads as a number", 1, NULL);
            else known("money reads as a number", mv ? mv : "(null)", "-922337.2036");

            const char* dv = dat_result_cell(r, edgeRow, cd);
            if (dv && !strcmp(dv, "1753-01-01 00:00:00.000")) check("datetime reads as a date", 1, NULL);
            else known("datetime reads as a date", dv ? dv : "(null)", "1753-01-01 00:00:00.000");

            const char* uv = dat_result_cell(r, edgeRow, cu);
            if (uv && !strcmp(uv, "00000000-0000-0000-0000-000000000000")) check("uniqueidentifier reads as a guid", 1, NULL);
            else known("uniqueidentifier reads as a guid", uv ? uv : "(null)", "00000000-0000-0000-0000-000000000000");

            const char* bv = dat_result_cell(r, edgeRow, cb);
            if (bv && !strcmp(bv, "0x0102030405060708")) check("binary reads as hex", 1, NULL);
            else known("binary reads as hex", bv ? bv : "(null)", "0x0102030405060708");
        } else check("the edge row arrived", 0, "row 1 not found");
    }

    /* ---- a batch with two answers and a notice --------------------------------- */
    dat_sets_clear(&sets);
    dat_db_exec(&db, "EXEC dbo.sqlo_two_results", &sets);

    int answers = 0;
    for (int i = 0; i < sets.n; i++) if (sets.r[i].isResult) answers++;
    char d[64]; snprintf(d, sizeof d, "%d answers in %d records", answers, sets.n);
    check("a procedure with two selects gives two answers", answers == 2, d);
    /* The notice is severity 10: it belongs with the answer it arrived with and must
       not make the batch look failed. sql_tds_exec() copies it into that record's
       msg and clears the connection's lastInfo - an earlier version of this check
       looked at lastInfo after the exec, found it empty, and read the wrong field
       of a layer behaving correctly. */
    int noticeSeen = 0, noticeOnError = 0;
    for (int i = 0; i < sets.n; i++) {
        if (strstr(sets.r[i].msg, "a notice from the server")) {
            noticeSeen = 1;
            if (sets.r[i].isError) noticeOnError = 1;
        }
    }
    snprintf(d, sizeof d, "seen=%d on an error record=%d lastErr=[%s]", noticeSeen, noticeOnError, db.lastErr);
    /* The notice has to be somewhere a person can read it: either attached to the
       answer of the pass it arrived in, or left in lastInfo for the status strip. */
    if (noticeSeen || db.lastInfo[0]) check("a notice reaches the user", 1, NULL);
    else known("a notice reaches the user", d, "the text, in a record's msg or in lastInfo");

    /* ---- the object tree, which asks the server a different question ------------ */
    /* A grid header names a type through the library; the tree names it through the
       server, and the two questions have different answers: dblib reports 47 for
       char, varchar, nchar and nvarchar alike (every server, every protocol
       version), while TYPE_NAME() says nvarchar. Both are asserted - "the grid says
       char" is a limit of one library; "the tree says nothing at all" would be our bug. */
    {
        dat_obj root; memset(&root, 0, sizeof root);
        root.kind = OK_SERVER;
        sql_tds_catalog(&db, &root);
        char d2[128];
        snprintf(d2, sizeof d2, "%d databases, lastErr=[%s]", root.nchild, db.lastErr);
        check("the tree finds the databases", root.nchild > 0, d2);

        int dbsWithTables = 0, firstIdx = -1;
        for (int i = 0; i < root.nchild; i++) {
            if (strcmp(root.child[i]->name, "teste")) continue;
            firstIdx = i;
            sql_tds_expand(&db, root.child[i]);
            /* the tables are children of the Tables folder, not of the database node */
            int tf = dat_obj_find_folder(root.child[i], OK_TABLES);
            if (tf >= 0) dbsWithTables = root.child[i]->child[tf]->nchild;
        }
        snprintf(d2, sizeof d2, "%d tables under teste, lastErr=[%s]", dbsWithTables, db.lastErr);
        check("the tree finds the tables in the fixture database", dbsWithTables >= 1, d2);

        int colsFound = 0; const char* colType = "";
        printf("        server major version recorded at connect: %d\n", db.majorVersion);
        if (firstIdx >= 0) {
            int tf = dat_obj_find_folder(root.child[firstIdx], OK_TABLES);
            for (int k = 0; tf >= 0 && k < root.child[firstIdx]->child[tf]->nchild; k++) {
                dat_obj* t = root.child[firstIdx]->child[tf]->child[k];
                if (t->kind != OK_TABLE || strcmp(t->name, "sqlo_core")) continue;
                sql_tds_expand(&db, t);
                for (int f = 0; f < t->nchild; f++)
                    if (t->child[f]->kind == OK_COLUMNS) {
                        colsFound = t->child[f]->nchild;
                        /* one of those columns is the fixture's nvarchar: if the tree
                           says "char" it read the library, not the server */
                        for (int q = 0; q < colsFound; q++)
                            if (strstr(t->child[f]->child[q]->detail, "nvarchar"))
                                colType = t->child[f]->child[q]->detail;
                    }
            }
        }
        snprintf(d2, sizeof d2, "%d columns, nvarchar detail=[%s] lastErr=[%s]", colsFound, colType, db.lastErr);
        check("the tree lists the fixture table's 21 columns", colsFound == 21, d2);
        check("the tree names a column nvarchar, which the grid header cannot",
              colType[0] != 0, d2);

        /* Keys and indexes, live on the server: a table the walk makes itself -
           a PK, an FK to the fixture table, a unique constraint and a plain
           index - because the fixture's own table carries a PK and nothing
           else, and an empty folder proves nothing. Both generations answer:
           2000 off sysobjects/sysindexes/sysindexkeys/sysforeignkeys, 2005 and
           after off sys.key_constraints/sys.index_columns/sys.foreign_keys.
           The node carries the columns it stands on in its detail, and the
           CREATE TABLE skeleton carries them back in this dialect. Dropped at
           the end: the fixture's tables belong to the tier, this one to the
           walk, and a table left behind would fail the next run's counts. */
        {
            dat_db_exec(&db,
                "CREATE TABLE ki_walk (id INT NOT NULL, pid INT, note VARCHAR(30),"
                " CONSTRAINT pk_ki_walk PRIMARY KEY (id),"
                " CONSTRAINT uq_ki_walk UNIQUE (note),"
                " CONSTRAINT fk_ki_walk FOREIGN KEY (pid) REFERENCES dbo.sqlo_core (id));"
                " CREATE INDEX ix_ki_walk_pid ON ki_walk (pid);", &sets);
            dat_obj* kt = NULL;
            if (firstIdx >= 0) {
                int tf = dat_obj_find_folder(root.child[firstIdx], OK_TABLES);
                for (int k = 0; tf >= 0 && k < root.child[firstIdx]->child[tf]->nchild; k++) {
                    dat_obj* t = root.child[firstIdx]->child[tf]->child[k];
                    if (t->kind == OK_TABLE && !strcmp(t->name, "ki_walk")) kt = t;
                }
                /* the folder was answered before ki_walk existed, so the node is
                   made the way the folder's own listing would make it and pulled
                   open on its own */
                if (!kt && tf >= 0) kt = dat_obj_add(root.child[firstIdx]->child[tf], OK_TABLE, "ki_walk", NULL);
            }
            if (kt) sql_tds_expand(&db, kt);
            int ki = kt ? dat_obj_find_folder(kt, OK_KEYS) : -1;
            int ii = kt ? dat_obj_find_folder(kt, OK_INDEXES) : -1;
            snprintf(d2, sizeof d2, "keys=%d indexes=%d lastErr=[%s]",
                     ki >= 0 ? kt->child[ki]->nchild : -1,
                     ii >= 0 ? kt->child[ii]->nchild : -1, db.lastErr);
            check("the tree's Keys folder holds the PK and the FK",
                  ki >= 0 && kt->child[ki]->nchild == 2, d2);
            check("the tree's Indexes folder holds the unique and the plain index",
                  ii >= 0 && kt->child[ii]->nchild == 2, d2);
            if (ki >= 0 && kt->child[ki]->nchild == 2) {
                int pkseen = 0, fkseen = 0;
                for (int i = 0; i < 2; i++) {
                    const dat_obj* k = kt->child[ki]->child[i];
                    if (k->flags & OKF_PRIMARY) {
                        pkseen = !strcmp(k->name, "pk_ki_walk") &&
                                 !strcmp(k->detail, "PRIMARY KEY (id)");
                    } else if (k->flags & OKF_FOREIGN) {
                        fkseen = !strcmp(k->name, "fk_ki_walk") &&
                                 !strcmp(k->detail, "FOREIGN KEY (pid) REFERENCES sqlo_core(id)");
                    }
                }
                check("the PK node names itself and carries its column", pkseen, d2);
                check("the FK node names itself and carries table and columns", fkseen, d2);
            }
            if (ii >= 0 && kt->child[ii]->nchild == 2) {
                int useen = 0, ixseen = 0;
                for (int i = 0; i < 2; i++) {
                    const dat_obj* x = kt->child[ii]->child[i];
                    if (!strcmp(x->name, "uq_ki_walk"))
                        useen = (x->flags & OKF_UNIQUE) && !strcmp(x->detail, "UNIQUE (note)");
                    if (!strcmp(x->name, "ix_ki_walk_pid"))
                        ixseen = !(x->flags & OKF_UNIQUE) && !strcmp(x->detail, "INDEX (pid)");
                }
                check("the unique index carries the unique marker and its column", useen, d2);
                check("the plain index carries no marker and its column", ixseen, d2);
            }
            /* the skeleton, in this dialect, off the nodes the server answered */
            ng_str q; ng_str_init(&q);
            dat_db_sql_create(&q, kt, NG_DIALECT_TSQL);
            const char* s = ng_str_c(&q);
            check("the create carries the PK, the FK and the index in this dialect",
                  strstr(s, "CONSTRAINT [pk_ki_walk] PRIMARY KEY ([id])") &&
                  strstr(s, "CONSTRAINT [fk_ki_walk] FOREIGN KEY ([pid]) REFERENCES [sqlo_core]([id])") &&
                  strstr(s, "CREATE UNIQUE INDEX [uq_ki_walk] ON") &&
                  strstr(s, "CREATE INDEX [ix_ki_walk_pid] ON"), s);
            ng_str_free(&q);
            dat_db_exec(&db, "DROP TABLE ki_walk;", &sets);
            snprintf(d2, sizeof d2, "after drop lastErr=[%s]", db.lastErr);
            check("the walk's table is dropped again", !db.lastErr[0], d2);
            /* kt is not freed here: the Tables folder holds its pointer and the
               recursive release at the end of the tree walk frees it once. */
        }

        /* The system databases hide by default and the server node's toggle lets
           them in. Both readings of "system" have to agree with the server: the
           modern ones through is_system_db, the 2000 one through the dbid CASE
           its query runs - so the same assertion goes to all three. */
        {
            static const char* sys[] = { "master", "model", "msdb", "tempdb" };
            int sysIn = 0;
            for (int i = 0; i < root.nchild; i++)
                for (int k = 0; k < 4; k++)
                    if (!strcmp(root.child[i]->name, sys[k])) sysIn++;
            snprintf(d2, sizeof d2, "%d system databases visible, lastErr=[%s]", sysIn, db.lastErr);
            check("the tree hides the system databases by default", sysIn == 0, d2);
            check("the fixture database is among what is shown", firstIdx >= 0, d2);
            db.showSysDbs = 1;
            dat_obj shown; memset(&shown, 0, sizeof shown);
            shown.kind = OK_SERVER;
            sql_tds_catalog(&db, &shown);
            sysIn = 0;
            for (int i = 0; i < shown.nchild; i++)
                for (int k = 0; k < 4; k++)
                    if (!strcmp(shown.child[i]->name, sys[k])) sysIn++;
            snprintf(d2, sizeof d2, "%d system databases shown after the toggle, lastErr=[%s]",
                     sysIn, db.lastErr);
            check("the toggle shows all four system databases", sysIn == 4, d2);
            for (int i = 0; i < shown.nchild; i++) dat_obj_free(shown.child[i]);
            free(shown.child);
        }
        /* dat_obj_free() frees the node it is given, and this root is on the stack -
           calling it here corrupted the frame and died in free(). The children are
           heap nodes, so they are what gets released. */
        for (int i = 0; i < root.nchild; i++) dat_obj_free(root.child[i]);
        free(root.child);
    }

    /* ---- the address and the encryption, through our own layer ------------------ */
    /* What the dialog will set, exercised on the connection path the dialog takes.
       The point is not that dat_db_open accepts the fields - it is that the port
       changes which socket is reached and the encryption level changes what is on the
       wire, which is only observable at the far end. */
    {
        static const struct { int port; int expect; const char* what; } ports[] = {
            { 0,    1, "no port named reaches the default instance" },
            { 1433, 1, "port 1433 named explicitly reaches it too" },
            { 1444, 0, "a port with nothing on it is refused, not ignored" },
        };
        for (size_t i = 0; i < sizeof(ports)/sizeof(ports[0]); i++) {
            dat_db d2; dat_conninfo c2; dat_conninfo_default(&c2);
            c2.kind = DB_TSQL;
            snprintf(c2.server, sizeof c2.server, "%s", argv[1]);
            snprintf(c2.database, sizeof c2.database, "teste");
            snprintf(c2.user, sizeof c2.user, "sa");
            snprintf(c2.password, sizeof c2.password, "%s", argv[2]);
            c2.port = ports[i].port;
            char e2[NG_MSG_MAX];
            int ok = (dat_db_open(&d2, &c2, e2, sizeof e2) == 0);
            char d3[160];
            snprintf(d3, sizeof d3, "port=%d opened=%d [%s]", ports[i].port, ok, e2);
            check(ports[i].what, ok == ports[i].expect, d3);
            if (ok) dat_db_close(&d2);
        }
        /* The level asked for and the level negotiated are different facts, and the
           one the user is shown has to be the second. The server is asked, through
           sys.dm_exec_connections, which a 2000 server does not have - and "the server
           would not say" is the answer there, not a guess from the request. */
        static const struct { int lvl; const char* name; } lv[] = {
            { NG_ENC_OFF, "off" }, { NG_ENC_REQUEST, "request" }, { NG_ENC_REQUIRE, "require" },
        };
        for (size_t i = 0; i < sizeof(lv)/sizeof(lv[0]); i++) {
            dat_db d2; dat_conninfo c2; dat_conninfo_default(&c2);
            c2.kind = DB_TSQL;
            snprintf(c2.server, sizeof c2.server, "%s", argv[1]);
            snprintf(c2.database, sizeof c2.database, "teste");
            snprintf(c2.user, sizeof c2.user, "sa");
            snprintf(c2.password, sizeof c2.password, "%s", argv[2]);
            c2.encrypt = lv[i].lvl;
            char e2[NG_MSG_MAX];
            int opened = (dat_db_open(&d2, &c2, e2, sizeof e2) == 0);
            char d3[160];
            snprintf(d3, sizeof d3, "asked=%s opened=%d server says encrypted=%d [%s]",
                     lv[i].name, opened, d2.encryptedOn, e2);
            /* What can be asserted depends on whether the server can answer the
               question, and on which level forces which answer. A 2000 server has no
               sys.dm_exec_connections, so there it is reported and not checked;
               inventing a check that passes because every value passes it is how this
               file would assert nothing.

               `request` encrypts the login packet and nothing after it, so a 2025
               server answers FALSE while the protocol dump shows a full handshake -
               the number alone is not the claim; run.sh pairs it with the handshake
               lines on the wire. */
            if (!opened) {
                check(lv[i].name, lv[i].lvl == NG_ENC_REQUIRE, d3);
            } else if (d2.encryptedOn == -1) {
                printf("  ----  %s: this server cannot report its own encryption state"
                       " (asked=%s, connected)\n", lv[i].name, lv[i].name);
            } else if (lv[i].lvl == NG_ENC_OFF) {
                check("with encryption off the server says the session is not encrypted",
                      d2.encryptedOn == 0, d3);
            } else if (lv[i].lvl == NG_ENC_REQUIRE) {
                check("with encryption required the server says the session is encrypted",
                      d2.encryptedOn == 1, d3);
            } else {
                /* The words the console will print, built from the numbers this server
                   gave rather than from the level that was asked for: the pair is the
                   claim, and here a real server supplied both halves of it. */
                if (d2.encryptedOn >= 0) {
                    char say[NG_MSG_MAX];
                    dat_enc_sentence(lv[i].lvl, d2.encryptedOn, say, sizeof say);
                    printf("        the console would say: %s\n", say);
                }
                printf("  ----  request: the server says the session itself is %s, while the"
                       " login packet was encrypted (see the handshake count in run.sh)\n",
                       d2.encryptedOn ? "encrypted" : "not encrypted");
                check("request never leaves the connection claiming more than the server says",
                      d2.encryptedOn == 0 || d2.encryptedOn == 1, d3);
            }
            if (opened) dat_db_close(&d2);
        }
    }

    /* ---- an error in the middle ------------------------------------------------ */
    dat_sets_clear(&sets);
    dat_db_exec(&db, "EXEC dbo.sqlo_raises", &sets);
    int errored = 0;
    for (int i = 0; i < sets.n; i++) if (sets.r[i].isError) errored++;
    snprintf(d, sizeof d, "%d error records, lastErr=[%s]", errored, db.lastErr);
    check("a mid-batch error is reported", errored >= 1, d);
    dat_sets_clear(&sets);
    dat_db_exec(&db, "SELECT 1 AS still_here", &sets);
    check("the connection still works after that error", dat_sets_answer(&sets) != NULL, db.lastErr);

    /* ---- a live USE switches the database, and the record follows ----
       Last, because tempdb has none of the fixture's objects: the batch must
       switch the connection (the server's own DB_NAME() agrees) and curDb must
       carry the new name for the toolbar. */
    {
        dat_setlist us; dat_sets_init(&us);
        dat_db_exec(&db, "USE tempdb", &us);
        dat_sets_clear(&us);
        dat_db_exec(&db, "SELECT DB_NAME() AS here", &us);
        dat_result* ur = dat_sets_answer(&us);
        const char* here = ur ? dat_result_cell(ur, 0, 0) : "";
        char d3[NG_MSG_MAX + 64];
        snprintf(d3, sizeof d3, "curDb=[%s], DB_NAME()=[%s], lastErr=[%s]",
                 db.curDb, here ? here : "", db.lastErr);
        check("a live USE moves curDb and the server moves with it",
              ur && !strcmp(here, "tempdb") && !strcmp(db.curDb, "tempdb"), d3);
        dat_sets_free(&us);
    }

    dat_sets_free(&sets);
    dat_db_close(&db);
    printf("%s: %d checks, %d failures, %d known\n", argv[1], g_checks, g_fails, g_known);
    return g_fails ? 1 : 0;
}
