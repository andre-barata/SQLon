/* SQLon - tests for the database layer. SQLite runs here; SQL Server is
asserted against a live server by the tier in test/sqlserver. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>       /* close/unlink for the scratch database files */
#endif
#include "ng_common.h"
#include "ng_config.h"
#include "dat_db.h"

/* platform clock (normally provided by main_*.c). The Windows half is the rule host.h
   already uses, and it is here because the language layer's own tests are run as a
   Windows binary by checkwin: a test that will not link over there is a test of the
   reading of a script that only the unused binary gets. */
double ng_now_ms(void) {
#ifdef _WIN32
    static LARGE_INTEGER freq;
    static int inited = 0;
    LARGE_INTEGER t;
    if (!inited) { QueryPerformanceFrequency(&freq); inited = 1; }
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
#endif
}

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void count_rows(dat_result* r, int* rows) { *rows = r->nrows; }

/* Every SQLite test opens a file of its own: SQLite needs a path, and a path two
   tests share is a test reading somebody else's table. The file is made here
   (empty, which SQLite opens without complaint) under a name no other test takes,
   and removed once the suite is done with all of them. */
static int tmp_n = 0;
static char tmp_names[24][NG_PATH_MAX];
static void tmp_db(char* buf, size_t n) {
#ifdef _WIN32
    char dir[MAX_PATH];
    if (GetTempPathA(sizeof dir, dir)) snprintf(buf, n, "%ssqlo_dbtest%d.db", dir, tmp_n);
    else snprintf(buf, n, "sqlo_dbtest%d.db", tmp_n);
#else
    char tpl[] = "/tmp/sqlo_dbtest_XXXXXX";
    int fd = mkstemp(tpl);
    if (fd >= 0) { close(fd); snprintf(buf, n, "%s", tpl); }
    else snprintf(buf, n, "/tmp/sqlo_dbtest%d.db", tmp_n);
#endif
    if (tmp_n < 24) snprintf(tmp_names[tmp_n], sizeof tmp_names[tmp_n], "%s", buf);
    tmp_n++;
}
static void tmp_drop_all(void) {
    for (int i = 0; i < tmp_n && i < 24; i++) {
        if (!tmp_names[i][0]) continue;
#ifdef _WIN32
        DeleteFileA(tmp_names[i]);
#else
        unlink(tmp_names[i]);
#endif
    }
}

/* ---------------------------------------------------- a window onto an answer */
static void test_page(void) {
    dat_db db;
    dat_conninfo ci; dat_conninfo_default(&ci);
    ci.kind = DB_SQLITE;
    tmp_db(ci.file, sizeof(ci.file));
    char err[256];
    CHECK(dat_db_open(&db, &ci, err, sizeof(err)) == 0, "page open: %s", err);
    CHECK(db.ci.rowsLimit == NG_MAX_RESULT_ROWS, "the shipped row limit is above the window");

    dat_setlist mk; dat_sets_init(&mk);
    dat_db_exec(&db,
        "CREATE TABLE big (i INTEGER PRIMARY KEY, s TEXT);"
        "INSERT INTO big SELECT i, 'v' || i FROM (WITH RECURSIVE q(i) AS (SELECT 1"
        " UNION ALL SELECT i+1 FROM q WHERE i < 5000) SELECT i FROM q);", &mk);
    dat_sets_free(&mk);

    dat_setlist s; dat_sets_init(&s);
    dat_db_exec(&db, "SELECT i, s FROM big;", &s);
    CHECK(s.n == 1, "one answer: %d", s.n);
    CHECK(s.r[0].nrows == NG_RESULT_PAGE, "one window held, however big the table is: %d", s.r[0].nrows);
    CHECK(s.r[0].pageFirst == 0, "the first window starts at the start: %d", s.r[0].pageFirst);
    CHECK(s.r[0].pageTotal == 5000, "and the answer says how big it is: %d", s.r[0].pageTotal);
    CHECK(!s.r[0].truncated, "a window is not a truncation: nothing was cut short");
    CHECK(s.r[0].stmt && strstr(s.r[0].stmt, "big") != NULL, "the answer remembers where it came from: %s",
          s.r[0].stmt ? s.r[0].stmt : "(nothing)");
    CHECK(!strcmp(dat_result_cell(&s.r[0], NG_RESULT_PAGE - 1, 0), "1000"),
          "the window ends at the row it ends at: %s", dat_result_cell(&s.r[0], NG_RESULT_PAGE - 1, 0));

    /* another window onto the same answer */
    CHECK(dat_db_page(&db, &s.r[0], 4000, NG_RESULT_PAGE, -1, 0) == 1, "ask for the last window");
    CHECK(s.r[0].pageFirst == 4000, "it starts where it was asked to: %d", s.r[0].pageFirst);
    CHECK(s.r[0].nrows == NG_RESULT_PAGE, "and holds a window: %d", s.r[0].nrows);
    CHECK(!strcmp(dat_result_cell(&s.r[0], 0, 0), "4001"), "first row of the window: %s",
          dat_result_cell(&s.r[0], 0, 0));
    CHECK(!strcmp(dat_result_cell(&s.r[0], 999, 1), "v5000"), "last row of the window: %s",
          dat_result_cell(&s.r[0], 999, 1));
    CHECK(s.r[0].pageTotal == 5000, "the count is a snapshot, not a re-ask: %d", s.r[0].pageTotal);

    /* a window that runs off the end of the answer holds what there is */
    CHECK(dat_db_page(&db, &s.r[0], 4500, 1000, -1, 0) == 1, "a window past the end");
    CHECK(s.r[0].nrows == 500, "holds the rows that exist: %d", s.r[0].nrows);

    /* ordering re-asks the answer, not the rows in hand. Sorting what is held would
       be sorting a page and calling it sorted, which is the lie this prevents. */
    CHECK(dat_db_page(&db, &s.r[0], 0, NG_RESULT_PAGE, 0, 1) == 1, "an ordered window");
    CHECK(!strcmp(dat_result_cell(&s.r[0], 0, 0), "5000"), "the answer's last row is first: %s",
          dat_result_cell(&s.r[0], 0, 0));
    CHECK(!strcmp(dat_result_cell(&s.r[0], 999, 0), "4001"), "and its 1000th: %s",
          dat_result_cell(&s.r[0], 999, 0));

    /* an answer that cannot be re-asked keeps the page it has - an old page beats an
       empty grid, and both beat a grid that lost its rows on the way to an error */
    dat_setlist cat; dat_sets_init(&cat);
    dat_db_exec(&db, "PRAGMA database_list;", &cat);
    CHECK(cat.n == 1 && cat.r[0].isResult, "the pragma answered");
    CHECK(cat.r[0].stmt == NULL, "a pragma does not wrap, so it is not remembered as a statement");
    CHECK(cat.r[0].nrows >= 1, "it is still answered: %d rows", cat.r[0].nrows);
    CHECK(cat.r[0].pageTotal == 0,
          "and an answer that is not windowed carries no window: %d", cat.r[0].pageTotal);
    CHECK(dat_db_page(&db, &cat.r[0], 100, 100, -1, 0) == 0, "and it cannot be paged");
    dat_sets_free(&cat);

    /* the objects the answer came from can go away under it */
    dat_db_page(&db, &s.r[0], 0, NG_RESULT_PAGE, -1, 0);
    int held = s.r[0].nrows;
    dat_setlist drop; dat_sets_init(&drop);
    dat_db_exec(&db, "DROP TABLE big;", &drop);
    dat_sets_free(&drop);
    CHECK(dat_db_page(&db, &s.r[0], 3000, NG_RESULT_PAGE, -1, 0) == 0, "the window the engine refused");
    CHECK(s.r[0].nrows == held, "the rows still there are the rows still there: %d", s.r[0].nrows);
    dat_sets_free(&s);
    dat_db_close(&db);
}

static void test_sqlite(void) {
    dat_db db;
    dat_conninfo ci; dat_conninfo_default(&ci);
    ci.kind = DB_SQLITE;
    tmp_db(ci.file, sizeof(ci.file));
    char err[256];
    CHECK(dat_db_open(&db, &ci, err, sizeof(err)) == 0, "open: %s", err);
    CHECK(db.connected, "connected");
    CHECK(dat_db_dialect(&db) == NG_DIALECT_SQLITE, "dialect sqlite");

    dat_setlist res; dat_sets_init(&res);
    int n = dat_db_exec(&db,
        "CREATE TABLE t (id INTEGER PRIMARY KEY, name TEXT, score REAL, data BLOB);\n"
        "INSERT INTO t (name, score, data) VALUES ('alpha', 1.5, x'010f');\n"
        "INSERT INTO t (name, score, data) VALUES ('beta', 2.5, NULL);\n"
        "INSERT INTO t (name, score) VALUES (NULL, 3.5);\n", &res);
    CHECK(n == 4, "4 statements: %d", n);
    for (int i = 0; i < n; i++) {
        CHECK(!res.r[i].isError, "statement %d error: %s", i, res.r[i].msg);
        if (i > 0) CHECK(res.r[i].affectedKnown && res.r[i].rowsAffected == 1, "affected %d: %d", i, res.r[i].rowsAffected);
    }
    dat_sets_free(&res);

    /* NULLs, blobs, numbers come back correctly */
    n = dat_db_exec(&db, "SELECT id, name, score, data FROM t ORDER BY id;", &res);
    CHECK(n == 1, "one result set: %d", n);
    CHECK(res.r[0].isResult, "is a result set");
    CHECK(res.r[0].ncols == 4, "4 columns: %d", res.r[0].ncols);
    CHECK(res.r[0].nrows == 3, "3 rows: %d", res.r[0].nrows);
    CHECK(!strcmp(dat_result_cell(&res.r[0], 0, 1), "alpha"), "row0 name: %s", dat_result_cell(&res.r[0], 0, 1));
    CHECK(!strcmp(dat_result_cell(&res.r[0], 0, 2), "1.5"), "row0 score: %s", dat_result_cell(&res.r[0], 0, 2));
    CHECK(!strcmp(dat_result_cell(&res.r[0], 0, 3), "0x010F"), "blob hex: %s", dat_result_cell(&res.r[0], 0, 3));
    CHECK(dat_result_is_null(&res.r[0], 2, 1), "row2 name is NULL");
    CHECK(!dat_result_is_null(&res.r[0], 2, 2), "row2 score is not NULL");
    CHECK(!strcmp(res.r[0].colName[1], "name"), "column name");
    CHECK(!strcmp(res.r[0].colType[1], "TEXT"), "column decltype: %s", res.r[0].colType[1]);
    int rows; count_rows(&res.r[0], &rows);
    CHECK(rows == 3, "count helper");
    CHECK(res.r[0].elapsedMs >= 0.0, "elapsed measured");
    dat_sets_free(&res);

    /* multiple result sets */
    n = dat_db_exec(&db, "SELECT 1 AS a; SELECT 2 AS b, 3 AS c;", &res);
    CHECK(n == 2, "two result sets: %d", n);
    if (n == 2) {
        CHECK(res.r[0].ncols == 1 && !strcmp(dat_result_cell(&res.r[0], 0, 0), "1"), "first set");
        CHECK(res.r[1].ncols == 2 && !strcmp(dat_result_cell(&res.r[1], 0, 1), "3"), "second set");
    }
    dat_sets_free(&res);

    /* syntax error is reported as an error record, not a crash */
    n = dat_db_exec(&db, "SELECT * FROM nope;", &res);
    CHECK(n >= 1, "error record produced: %d", n);
    CHECK(res.r[0].isError, "is error");
    CHECK(strstr(res.r[0].msg, "nope") != NULL, "message mentions the object: %s", res.r[0].msg);
    dat_sets_free(&res);
    /* the connection still works afterwards */
    n = dat_db_exec(&db, "SELECT 42;", &res);
    CHECK(n == 1 && !res.r[0].isError, "still usable after error");
    dat_sets_free(&res);

    /* row limit truncation */
    dat_db_exec(&db, "CREATE TABLE big(i INTEGER);", &res);
    dat_db_exec(&db, "WITH RECURSIVE s(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM s WHERE i < 500)"
                      " INSERT INTO big SELECT i FROM s;", &res);
    dat_sets_free(&res);
    db.ci.rowsLimit = 100;
    n = dat_db_exec(&db, "SELECT i FROM big ORDER BY i;", &res);
    CHECK(n == 1 && res.r[0].nrows == 100 && res.r[0].truncated, "truncated at limit: rows %d trunc %d", res.r[0].nrows, res.r[0].truncated);
    dat_sets_free(&res);
    db.ci.rowsLimit = NG_MAX_RESULT_ROWS;

    /* A batch is not asked to fit in a number somebody wrote down: this one answers
       nine SELECTs and then does something with a side effect. A capped answer
       list would hide the ninth answer and the statements after it: they never
       ran, and the only complaint would be about a result nobody had asked to
       keep. */
    dat_db_exec(&db, "CREATE TABLE late (i INTEGER);", &res);
    dat_sets_free(&res);
    n = dat_db_exec(&db,
        "SELECT 1 AS a; SELECT 2; SELECT 3; SELECT 4; SELECT 5;"
        "SELECT 6; SELECT 7; SELECT 8; SELECT 9;"
        "INSERT INTO late VALUES (42); SELECT i FROM late;", &res);
    CHECK(n == 11, "every statement answered: %d", n);
    CHECK(!res.stopped, "and the list never had to refuse one");
    CHECK(res.n == n, "the list and the count agree: %d", res.n);
    int results = 0;
    for (int i = 0; i < res.n; i++) if (res.r[i].isResult) results++;
    CHECK(results == 10, "ten of them were row sets: %d", results);
    CHECK(res.r[10].nrows == 1 && !strcmp(dat_result_cell(&res.r[10], 0, 0), "42"),
          "the statement past the old wall ran: %s", dat_result_cell(&res.r[10], 0, 0));
    dat_sets_free(&res);

    /* ... and the list keeps growing: 40 answers is 40 answers, not 40 - cap. */
    char many[4096];
    int at = 0;
    for (int i = 1; i <= 40; i++) at += snprintf(many + at, sizeof(many) - (size_t)at, "SELECT %d;", i);
    n = dat_db_exec(&db, many, &res);
    CHECK(n == 40, "forty answers: %d", n);
    CHECK(!strcmp(dat_result_cell(&res.r[39], 0, 0), "40"), "the last one is the last one: %s",
          dat_result_cell(&res.r[39], 0, 0));
    dat_sets_free(&res);

    /* object explorer */
    dat_obj* root = dat_obj_new(OK_SERVER, "server", NULL);
    CHECK(dat_db_catalog(&db, root) == 3, "catalog folders created");
    /* a SQLite file IS the database: the three folders hang straight off the
       connection node, and no "main" database row sits between them */
    for (int i = 0; i < root->nchild; i++)
        CHECK(root->child[i]->kind != OK_DATABASE, "no database level under the file");
    int ti = dat_obj_find_folder(root, OK_TABLES);
    CHECK(ti >= 0, "Tables folder hangs off the connection");
    if (ti >= 0) {
        dat_obj* tables = root->child[ti];
        dat_db_expand(&db, tables);
        CHECK(tables->loaded, "folder marked loaded");
        int found = 0;
        for (int i = 0; i < tables->nchild; i++) if (!strcmp(tables->child[i]->name, "t")) found = 1;
        CHECK(found, "table 't' listed");
        int tableIdx = -1;
        for (int i = 0; i < tables->nchild; i++) if (!strcmp(tables->child[i]->name, "t")) tableIdx = i;
        if (tableIdx >= 0) {
            dat_obj* t = tables->child[tableIdx];
            dat_db_expand(&db, t);
            int ci2 = dat_obj_find_folder(t, OK_COLUMNS);
            CHECK(ci2 >= 0 && t->child[ci2]->nchild == 4, "4 columns listed: %d", ci2 >= 0 ? t->child[ci2]->nchild : -1);
            if (ci2 >= 0) {
                CHECK(strstr(t->child[ci2]->child[0]->detail, "INTEGER") != NULL, "column type: %s", t->child[ci2]->child[0]->detail);
                CHECK(t->child[ci2]->child[0]->flags & OKF_PRIMARY, "id is PK");
            }
            int ki = dat_obj_find_folder(t, OK_KEYS);
            CHECK(ki >= 0, "Keys folder");
            /* scripting */
            ng_str q; ng_str_init(&q);
            dat_db_sql_create(&q, t, NG_DIALECT_SQLITE);
            CHECK(strstr(ng_str_c(&q), "CREATE TABLE \"t\"") != NULL, "create script: %s", ng_str_c(&q));
            CHECK(strstr(ng_str_c(&q), "\"id\"") != NULL, "create script quotes identifiers");
            ng_str_free(&q);
        }
        /* Keys, indexes, foreign keys - and a view that must have none of them.
           The table-level PRIMARY KEYs and the UNIQUE constraint make
           autoindexes (a single-column INTEGER PRIMARY KEY is a rowid alias and
           makes none, so these keys are TEXT); the constraints and indexes
           arrive through pragma_index_list and pragma_foreign_key_list. Each
           node carries the columns it stands on in its detail, and the CREATE
           TABLE carries the constraints and the index statements back. */
        dat_db_exec(&db,
            "CREATE TABLE p (id TEXT NOT NULL, note TEXT, CONSTRAINT pk_p PRIMARY KEY (id));\n"
            "CREATE TABLE c (cid TEXT NOT NULL, pid INTEGER, n TEXT,\n"
            "    CONSTRAINT pk_c PRIMARY KEY (cid),\n"
            "    CONSTRAINT fk_c_p FOREIGN KEY (pid) REFERENCES p (id),\n"
            "    CONSTRAINT uq_c_n UNIQUE (n));\n"
            "CREATE INDEX ix_c_pid ON c (pid);\n"
            "CREATE VIEW v_p AS SELECT id FROM p;", &res);
        dat_sets_free(&res);
        dat_obj* p = dat_obj_add(tables, OK_TABLE, "p", NULL);
        dat_obj* c = dat_obj_add(tables, OK_TABLE, "c", NULL);
        dat_obj* v = dat_obj_add(tables, OK_VIEW, "v_p", NULL);
        CHECK(p && c && v, "probe nodes made");
        if (p) {
            dat_db_expand(&db, p);
            int ki = dat_obj_find_folder(p, OK_KEYS);
            int ii = dat_obj_find_folder(p, OK_INDEXES);
            CHECK(ki >= 0 && p->child[ki]->nchild == 1, "p's Keys: the PK autoindex: %d", ki >= 0 ? p->child[ki]->nchild : -1);
            CHECK(ii >= 0 && p->child[ii]->nchild == 0, "p's Indexes: empty: %d", ii >= 0 ? p->child[ii]->nchild : -1);
            if (ki >= 0 && p->child[ki]->nchild == 1) {
                const dat_obj* k = p->child[ki]->child[0];
                CHECK(k->flags & OKF_PRIMARY, "the PK node carries the primary flag");
                CHECK(!strcmp(k->detail, "PRIMARY KEY (id)"), "PK detail: %s", k->detail);
            }
        }
        if (c) {
            dat_db_expand(&db, c);
            int ki = dat_obj_find_folder(c, OK_KEYS);
            int ii = dat_obj_find_folder(c, OK_INDEXES);
            CHECK(ki >= 0 && c->child[ki]->nchild == 3, "c's Keys: PK + UNIQUE + FK: %d", ki >= 0 ? c->child[ki]->nchild : -1);
            CHECK(ii >= 0 && c->child[ii]->nchild == 1, "c's Indexes: the CREATE INDEX: %d", ii >= 0 ? c->child[ii]->nchild : -1);
            if (ki >= 0 && c->child[ki]->nchild == 3) {
                const dat_obj* fk = NULL;
                int pkseen = 0, useen = 0;
                for (int i = 0; i < 3; i++) {
                    const dat_obj* k = c->child[ki]->child[i];
                    if (k->flags & OKF_FOREIGN) fk = k;
                    else if (k->flags & OKF_PRIMARY) pkseen = 1;
                    else if (k->flags & OKF_UNIQUE) useen = 1;
                }
                CHECK(pkseen && useen, "the PK and UNIQUE nodes carry their flags");
                CHECK(fk && !strcmp(fk->name, "fk_pid_p"), "the FK node's name: %s", fk ? fk->name : "(none)");
                CHECK(fk && !strcmp(fk->detail, "FOREIGN KEY (pid) REFERENCES p(id)"),
                      "FK detail: %s", fk ? fk->detail : "(none)");
            }
            if (ii >= 0 && c->child[ii]->nchild == 1) {
                const dat_obj* x = c->child[ii]->child[0];
                CHECK(!strcmp(x->name, "ix_c_pid") && !strcmp(x->detail, "INDEX (pid)"),
                      "index node: %s / %s", x->name, x->detail);
            }
            /* the CREATE TABLE carries the constraints and the index back */
            ng_str q; ng_str_init(&q);
            dat_db_sql_create(&q, c, NG_DIALECT_SQLITE);
            const char* s = ng_str_c(&q);
            CHECK(strstr(s, "PRIMARY KEY (\"cid\")") != NULL, "create carries the PK: %s", s);
            CHECK(strstr(s, "UNIQUE (\"n\")") != NULL, "create carries the UNIQUE: %s", s);
            CHECK(strstr(s, "FOREIGN KEY (\"pid\") REFERENCES \"p\"(\"id\")") != NULL,
                  "create carries the FK: %s", s);
            CHECK(strstr(s, "CREATE INDEX \"ix_c_pid\" ON \"c\" (\"pid\");") != NULL,
                  "create carries the index: %s", s);
            ng_str_free(&q);
        }
        if (v) {
            dat_db_expand(&db, v);
            CHECK(dat_obj_find_folder(v, OK_KEYS) < 0, "a view has no Keys folder");
            CHECK(dat_obj_find_folder(v, OK_INDEXES) < 0, "a view has no Indexes folder");
        }
        /* the TSQL shape of the same skeleton, built from nodes by hand: the
           constraint lines carry the server's own names in brackets, the
           CREATE INDEX statements trail the table, the target is [db].[schema].[name] */
        {
            dat_obj* ft = dat_obj_new(OK_TABLE, "ki", "dbo");
            snprintf(ft->database, sizeof(ft->database), "teste");
            dat_obj* fcols = dat_obj_add(ft, OK_COLUMNS, "Columns", NULL);
            dat_obj* fc = dat_obj_add(fcols, OK_COLUMN, "oid", "dbo");
            snprintf(fc->detail, sizeof(fc->detail), "int, not null");
            dat_obj* fkeys = dat_obj_add(ft, OK_KEYS, "Keys", NULL);
            dat_obj* fpk = dat_obj_add(fkeys, OK_KEY, "PK__ki__2022C2A6", "dbo");
            fpk->flags |= OKF_PRIMARY;
            snprintf(fpk->detail, sizeof(fpk->detail), "PRIMARY KEY (oid)");
            dat_obj* ffk = dat_obj_add(fkeys, OK_KEY, "fk_ki_pid", "dbo");
            ffk->flags |= OKF_FOREIGN;
            snprintf(ffk->detail, sizeof(ffk->detail), "FOREIGN KEY (pid) REFERENCES parent(id)");
            dat_obj* fidx = dat_obj_add(ft, OK_INDEXES, "Indexes", NULL);
            dat_obj* fux = dat_obj_add(fidx, OK_INDEX, "ux_ki_note", "dbo");
            fux->flags |= OKF_UNIQUE;
            snprintf(fux->detail, sizeof(fux->detail), "UNIQUE (note)");
            ng_str q; ng_str_init(&q);
            dat_db_sql_create(&q, ft, NG_DIALECT_TSQL);
            const char* s = ng_str_c(&q);
            CHECK(strstr(s, "CREATE TABLE [teste].[dbo].[ki]") != NULL, "tsql target: %s", s);
            CHECK(strstr(s, "CONSTRAINT [PK__ki__2022C2A6] PRIMARY KEY ([oid])") != NULL,
                  "tsql PK line: %s", s);
            CHECK(strstr(s, "CONSTRAINT [fk_ki_pid] FOREIGN KEY ([pid]) REFERENCES [parent]([id])") != NULL,
                  "tsql FK line: %s", s);
            CHECK(strstr(s, "CREATE UNIQUE INDEX [ux_ki_note] ON [teste].[dbo].[ki] ([note]);") != NULL,
                  "tsql index statement: %s", s);
            ng_str_free(&q);
            dat_obj_free(ft);
        }
    }
    dat_obj_free(root);

    /* quoting helpers */
    ng_str q; ng_str_init(&q);
    dat_quote_ident(&q, "my table", NG_DIALECT_TSQL);
    CHECK(!strcmp(ng_str_c(&q), "[my table]"), "tsql quote: %s", ng_str_c(&q));
    ng_str_free(&q);
    ng_str_init(&q);
    dat_quote_ident(&q, "a\"b", NG_DIALECT_SQLITE);
    CHECK(!strcmp(ng_str_c(&q), "\"a\"\"b\""), "sqlite quote: %s", ng_str_c(&q));
    ng_str_free(&q);
    ng_str_init(&q);
    dat_db_sql_select_top(&q, "Northwind", "dbo", "Person", NG_DIALECT_TSQL, 200);
    CHECK(!strcmp(ng_str_c(&q), "SELECT TOP 200 * FROM [Northwind].[dbo].[Person];"), "top tsql: %s", ng_str_c(&q));
    ng_str_free(&q);
    ng_str_init(&q);
    /* the name from the goal: a database, a schema and a table with spaces in
       them, each part bracketed on its own */
    dat_db_sql_select_top(&q, "Northwind", "dbo", "Category Sales for 1997", NG_DIALECT_TSQL, 1000);
    CHECK(!strcmp(ng_str_c(&q), "SELECT TOP 1000 * FROM [Northwind].[dbo].[Category Sales for 1997];"),
          "top tsql spaces: %s", ng_str_c(&q));
    ng_str_free(&q);
    ng_str_init(&q);
    /* empty parts are skipped, never bracketed as [] */
    dat_db_sql_select_top(&q, "", "", "my]table", NG_DIALECT_TSQL, 10);
    CHECK(!strcmp(ng_str_c(&q), "SELECT TOP 10 * FROM [my]]table];"), "top tsql escapes ]: %s", ng_str_c(&q));
    ng_str_free(&q);
    ng_str_init(&q);
    dat_db_sql_select_top(&q, "", "dbo", "t", NG_DIALECT_TSQL, 5);
    CHECK(!strcmp(ng_str_c(&q), "SELECT TOP 5 * FROM [dbo].[t];"), "top tsql no database: %s", ng_str_c(&q));
    ng_str_free(&q);
    ng_str_init(&q);
    dat_db_sql_select_top(&q, "", "", "t", NG_DIALECT_SQLITE, 50);
    CHECK(!strcmp(ng_str_c(&q), "SELECT * FROM t LIMIT 50;"), "top sqlite: %s", ng_str_c(&q));
    ng_str_free(&q);

    dat_db_close(&db);
    CHECK(!db.connected, "closed");
    n = dat_db_exec(&db, "SELECT 1;", &res);
    CHECK(n == 1 && res.r[0].isError, "exec after close reports not connected");
    dat_sets_free(&res);
}

static void test_sorting(void) {
    dat_obj* root = dat_obj_new(OK_SERVER, "root", NULL);
    dat_obj_add(root, OK_TABLE, "zebra", NULL);
    dat_obj_add(root, OK_TABLE, "Apple", NULL);
    dat_obj_add(root, OK_TABLE, "banana", NULL);
    dat_obj_sort_children(root);
    CHECK(!strcmp(root->child[0]->name, "Apple"), "sorted 0: %s", root->child[0]->name);
    CHECK(!strcmp(root->child[1]->name, "banana"), "sorted 1: %s", root->child[1]->name);
    CHECK(!strcmp(root->child[2]->name, "zebra"), "sorted 2: %s", root->child[2]->name);
    CHECK(root->child[0]->depth == 1, "depth set by parent");
    dat_obj_free(root);
}

/* the cell array is allocated in blocks: freeing must stop at nrows and the
   spare cells must be NULL, otherwise free() sees uninitialised memory. */
static void test_result_ownership(void) {
    dat_conninfo ci; dat_conninfo_default(&ci);
    tmp_db(ci.file, sizeof ci.file);
    dat_db db; char err[256] = "";
    CHECK(dat_db_open(&db, &ci, err, sizeof(err)) == 0, "a file connection opens: %s", err);
    dat_setlist res; dat_sets_init(&res);
    dat_db_exec(&db, "CREATE TABLE ten (i INTEGER);", &res);
    dat_sets_free(&res);
    dat_sets_init(&res);
    int n = dat_db_exec(&db,
        "INSERT INTO ten VALUES (1);INSERT INTO ten VALUES (2);INSERT INTO ten VALUES (3);"
        "INSERT INTO ten VALUES (4);INSERT INTO ten VALUES (5);INSERT INTO ten VALUES (6);"
        "INSERT INTO ten VALUES (7);INSERT INTO ten VALUES (8);INSERT INTO ten VALUES (9);"
        "INSERT INTO ten VALUES (10);SELECT * FROM ten;", &res);
    CHECK(n == 11, "eleven answers: %d", n);
    CHECK(n == 11 && res.r[10].nrows == 10 && res.r[10].capacity >= 10,
          "10 rows in a %d-row block", n == 11 ? res.r[10].capacity : 0);
    int ncols = ng_max(n == 11 ? res.r[10].ncols : 1, 1);
    for (int i = 10; i < res.r[10].capacity; i++)
        CHECK(res.r[10].cell[(size_t)i * (size_t)ncols] == NULL, "spare row %d is NULL", i);
    dat_result_free(&res.r[10]);          /* the spare row frees cleanly */
    CHECK(res.r[10].cell == NULL && res.r[10].nrows == 0, "free clears the record");
    dat_sets_free(&res);
    dat_db_close(&db);
}

/* "Script Table as": what the object explorer writes into a new query window.
   The fill-in prompts are part of the contract - the console does not know the
   value, so it leaves a blank rather than inventing one. The spelling is ours:
   one word between underscores, so a double-click takes the whole prompt and one
   paste replaces it (the angle brackets it started with, <PersonId,int,>, only
   ever selected the name and left the type behind). */
static void test_script_as(void) {
    dat_conninfo ci; dat_conninfo_default(&ci);
    tmp_db(ci.file, sizeof ci.file);
    dat_db db; char err[256] = "";
    CHECK(dat_db_open(&db, &ci, err, sizeof(err)) == 0, "script: open: %s", err);
    dat_setlist mk; dat_sets_init(&mk);
    dat_db_exec(&db, "CREATE TABLE Person (BusinessEntityID int, FirstName nvarchar(50),"
                     " LastName nvarchar(50));", &mk);
    dat_sets_free(&mk);
    dat_obj* root = dat_obj_new(OK_SERVER, "server", NULL);
    dat_db_catalog(&db, root);
    /* the file catalog hangs Tables straight off the server node */
    int ti = dat_obj_find_folder(root, OK_TABLES);
    CHECK(ti >= 0, "script: Tables folder");
    dat_db_expand(&db, root);
    dat_obj* tables = root->child[ti];
    dat_db_expand(&db, tables);
    dat_obj* person = NULL;
    for (int i = 0; i < tables->nchild; i++) if (!strcmp(tables->child[i]->name, "Person")) person = tables->child[i];
    CHECK(person != NULL, "script: Person listed");
    /* A file connection's tables name no schema, which is a fact about the
       connection rather than an omission: `schema` is quoted into every statement
       the explorer generates, so it has to name a level this connection has. A
       SQLite file has no schemas, and a "dbo" here would make the generated
       statements name a table that cannot be found. */
    CHECK(person->schema[0] == 0, "script: the file's table names no schema");
    if (!person) { dat_obj_free(root); dat_db_close(&db); return; }
    dat_db_expand(&db, person);

    ng_str q;
    ng_str_init(&q);
    dat_db_sql_script_as(&q, person, SQL_SCRIPT_TOP100, NG_DIALECT_TSQL);
    CHECK(!strcmp(ng_str_c(&q), "SELECT TOP 100 * FROM [Person];\n"), "top100 tsql: %s", ng_str_c(&q));
    ng_str_free(&q);

    ng_str_init(&q);
    dat_db_sql_script_as(&q, person, SQL_SCRIPT_ALL, NG_DIALECT_SQLITE);
    CHECK(!strcmp(ng_str_c(&q), "SELECT * FROM \"Person\";\n"), "all sqlite: %s", ng_str_c(&q));
    ng_str_free(&q);

    ng_str_init(&q);
    dat_db_sql_script_as(&q, person, SQL_SCRIPT_SELECT, NG_DIALECT_TSQL);
    CHECK(strstr(ng_str_c(&q), "SELECT [BusinessEntityID], [FirstName]") != NULL, "select list: %s", ng_str_c(&q));
    CHECK(strstr(ng_str_c(&q), "FROM [Person]") != NULL, "select target");
    ng_str_free(&q);

    ng_str_init(&q);
    dat_db_sql_script_as(&q, person, SQL_SCRIPT_INSERT, NG_DIALECT_TSQL);
    CHECK(strstr(ng_str_c(&q), "INSERT INTO [Person] ([BusinessEntityID], [FirstName]") != NULL,
          "insert list: %s", ng_str_c(&q));
    /* The placeholder carries the declared type (SQLite normalises `int` to
       `INT`) and the column's nullability suffix; the type's parentheses never
       leak into it. */
    CHECK(strstr(ng_str_c(&q), "_BusinessEntityID_INT") != NULL, "insert placeholder carries type: %s", ng_str_c(&q));
    CHECK(strstr(ng_str_c(&q), "_FirstName_nvarchar_50_") != NULL, "insert placeholder type is the column type: %s", ng_str_c(&q));
    ng_str_free(&q);

    ng_str_init(&q);
    dat_db_sql_script_as(&q, person, SQL_SCRIPT_UPDATE, NG_DIALECT_TSQL);
    CHECK(strstr(ng_str_c(&q), "UPDATE [Person]") != NULL, "update target");
    CHECK(strstr(ng_str_c(&q), "[LastName] = _LastName_nvarchar_50_") != NULL, "update set: %s", ng_str_c(&q));
    CHECK(strstr(ng_str_c(&q), "_BusinessEntityID_INT") != NULL && strstr(ng_str_c(&q), "= @BusinessEntityID") != NULL, "update where placeholder: %s", ng_str_c(&q));
    ng_str_free(&q);

    ng_str_init(&q);
    dat_db_sql_script_as(&q, person, SQL_SCRIPT_DELETE, NG_DIALECT_TSQL);
    CHECK(strstr(ng_str_c(&q), "DELETE FROM [Person]") != NULL, "delete target");
    CHECK(strstr(ng_str_c(&q), "WHERE") != NULL, "delete is not unconditional");
    ng_str_free(&q);

    /* a table whose columns were never read still scripts a SELECT of *, and says
       so rather than inventing a column list */
    dat_obj* bare = dat_obj_new(OK_TABLE, "Nowhere", "dbo");
    ng_str_init(&q);
    dat_db_sql_script_as(&q, bare, SQL_SCRIPT_INSERT, NG_DIALECT_TSQL);
    CHECK(strstr(ng_str_c(&q), "Expand the table node") != NULL, "no columns: %s", ng_str_c(&q));
    ng_str_free(&q);
    ng_str_init(&q);
    dat_db_sql_script_as(&q, bare, SQL_SCRIPT_SELECT, NG_DIALECT_TSQL);
    CHECK(!strcmp(ng_str_c(&q), "SELECT * FROM [dbo].[Nowhere];\n"), "no columns select: %s", ng_str_c(&q));
    ng_str_free(&q);
    /* a node that carries a database names it: [db].[schema].[table], matching
       what the tree's SELECT TOP scripts read */
    snprintf(bare->database, sizeof bare->database, "%s", "Sales DB");
    ng_str_init(&q);
    dat_db_sql_script_as(&q, bare, SQL_SCRIPT_SELECT, NG_DIALECT_TSQL);
    CHECK(!strcmp(ng_str_c(&q), "SELECT * FROM [Sales DB].[dbo].[Nowhere];\n"), "database qualified: %s", ng_str_c(&q));
    ng_str_free(&q);
    ng_str_init(&q);
    dat_db_sql_script_as(&q, bare, SQL_SCRIPT_TOP100, NG_DIALECT_TSQL);
    CHECK(!strcmp(ng_str_c(&q), "SELECT TOP 100 * FROM [Sales DB].[dbo].[Nowhere];\n"), "top100 qualified: %s", ng_str_c(&q));
    ng_str_free(&q);
    /* SQLite keeps its bare target even when a database is on the node */
    ng_str_init(&q);
    dat_db_sql_script_as(&q, bare, SQL_SCRIPT_SELECT, NG_DIALECT_SQLITE);
    CHECK(!strcmp(ng_str_c(&q), "SELECT * FROM \"dbo\".\"Nowhere\";\n"), "sqlite unqualified: %s", ng_str_c(&q));
    ng_str_free(&q);
    dat_obj_free(bare);

    /* and the property the whole spelling was chosen for: a prompt is one word, so
       a double-click selects all of it and one paste replaces it. The editor's word
       rule is ng_word_is - letters, digits, underscore - so any other character
       splits a prompt in half; a bracketed length arriving from the server
       would split `nvarchar(50)` in two. */
    {
        const char* s;
        ng_str_init(&q);
        dat_db_sql_script_as(&q, person, SQL_SCRIPT_INSERT, NG_DIALECT_TSQL);
        s = ng_str_c(&q);
        CHECK(strstr(s, "nvarchar(50)") == NULL, "a bracketed type is spelled without brackets: %s", s);
        CHECK(strstr(s, "<") == NULL && strstr(s, ">") == NULL, "no angle brackets in the template: %s", s);
        ng_str_free(&q);
    }

    dat_obj_free(root);
    dat_db_close(&db);
}

/* The ALTER door's offline half: the table skeleton in both spellings (the
   catalogue's trailing note stripped from each column's type), the view's
   definition fetched from sqlite_master and rewritten ALTER VIEW, the head
   rewrite's CREATE VIEW case, and the skeleton that stands in when a server has
   nothing to give. */
static void test_alter_table_view(void) {
    dat_conninfo ci; dat_conninfo_default(&ci);
    tmp_db(ci.file, sizeof ci.file);
    dat_db db; char err[256] = "";
    CHECK(dat_db_open(&db, &ci, err, sizeof(err)) == 0, "alter: open: %s", err);
    dat_setlist mk; dat_sets_init(&mk);
    dat_db_exec(&db, "CREATE TABLE Person (BusinessEntityID int, FirstName nvarchar(50),"
                     " Email nvarchar(100) NOT NULL);"
                     "CREATE VIEW vPeople AS SELECT BusinessEntityID, FirstName FROM Person;", &mk);
    dat_sets_free(&mk);
    dat_obj* root = dat_obj_new(OK_SERVER, "server", NULL);
    dat_db_catalog(&db, root);
    /* the file catalog hangs Tables and Views straight off the server node */
    int ti = dat_obj_find_folder(root, OK_TABLES);
    int vi = dat_obj_find_folder(root, OK_VIEWS);
    CHECK(ti >= 0 && vi >= 0, "alter: Tables and Views folders");
    dat_db_expand(&db, root);
    dat_obj* tables = root->child[ti];
    dat_db_expand(&db, tables);
    dat_obj* person = NULL;
    for (int i = 0; i < tables->nchild; i++) if (!strcmp(tables->child[i]->name, "Person")) person = tables->child[i];
    CHECK(person != NULL, "alter: Person listed");
    dat_db_expand(&db, person);
    dat_obj* views = root->child[vi];
    dat_db_expand(&db, views);
    dat_obj* view = NULL;
    for (int i = 0; i < views->nchild; i++) if (!strcmp(views->child[i]->name, "vPeople")) view = views->child[i];
    CHECK(view != NULL, "alter: vPeople listed");
    if (!person || !view) { dat_obj_free(root); dat_db_close(&db); return; }

    ng_str q;
    /* The table's ALTER, SQLite spelling: the name under ALTER TABLE, then one
       DROP COLUMN + ADD COLUMN pair per current column - SQLite has no ALTER
       COLUMN - each carrying the type with its size and the column's own
       nullability, under the header that says the pair loses the column's data.
       No GO: SQLite has no batches. */
    ng_str_init(&q);
    dat_db_sql_alter_table(&q, person, NG_DIALECT_SQLITE);
    CHECK(!strcmp(ng_str_c(&q),
        "ALTER TABLE \"Person\"\n"
        "-- SQLite has no ALTER COLUMN: each column below is a DROP COLUMN followed by an ADD COLUMN - uncommenting the pair re-creates the column and loses its data.\n"
        "-- ALTER TABLE \"Person\" DROP COLUMN \"BusinessEntityID\";\n"
        "-- ALTER TABLE \"Person\" ADD COLUMN \"BusinessEntityID\" INT null;\n"
        "-- ALTER TABLE \"Person\" DROP COLUMN \"FirstName\";\n"
        "-- ALTER TABLE \"Person\" ADD COLUMN \"FirstName\" nvarchar(50) null;\n"
        "-- ALTER TABLE \"Person\" DROP COLUMN \"Email\";\n"
        "-- ALTER TABLE \"Person\" ADD COLUMN \"Email\" nvarchar(100) not null;\n"),
        "alter table sqlite: %s", ng_str_c(&q));
    ng_str_free(&q);

    /* The same node, SQL Server spelling: brackets, the GO after the header -
       the batch the change is read in - and one commented ALTER COLUMN per
       current column, type with size and the column's nullability on each. */
    ng_str_init(&q);
    dat_db_sql_alter_table(&q, person, NG_DIALECT_TSQL);
    CHECK(!strcmp(ng_str_c(&q),
        "ALTER TABLE [Person]\nGO\n"
        "-- The table's current columns as commented ALTER COLUMN lines: uncomment the one you want and edit it.\n"
        "-- ALTER TABLE [Person] ALTER COLUMN [BusinessEntityID] INT null;\n"
        "-- ALTER TABLE [Person] ALTER COLUMN [FirstName] nvarchar(50) null;\n"
        "-- ALTER TABLE [Person] ALTER COLUMN [Email] nvarchar(100) not null;\n"),
        "alter table tsql: %s", ng_str_c(&q));
    ng_str_free(&q);

    /* A table whose columns were never read says so rather than writing nothing
       under the header. */
    dat_obj* bare = dat_obj_new(OK_TABLE, "Nowhere", "dbo");
    ng_str_init(&q);
    dat_db_sql_alter_table(&q, bare, NG_DIALECT_TSQL);
    CHECK(!strcmp(ng_str_c(&q),
        "ALTER TABLE [dbo].[Nowhere]\nGO\n"
        "-- The columns of this table could not be read (dropped or renamed since the tree was built, perhaps); refresh the tree and script it again.\n"),
        "alter table no columns: %s", ng_str_c(&q));
    ng_str_free(&q);
    dat_obj_free(bare);

    /* The view's definition: sqlite_master's CREATE VIEW text, rewritten ALTER
       VIEW at the head - the same rewrite the Modify door rides. */
    ng_str_init(&q);
    CHECK(dat_db_object_definition(&db, view, &q) == 1, "alter: view definition fetched");
    CHECK(!strcmp(ng_str_c(&q), "ALTER VIEW vPeople AS SELECT BusinessEntityID, FirstName FROM Person"),
          "view alter: %s", ng_str_c(&q));
    ng_str_free(&q);

    /* A SQLite table has no definition to fetch, and the fetch writes nothing
       when it answers 0. */
    ng_str_init(&q);
    CHECK(dat_db_object_definition(&db, person, &q) == 0 && ng_str_c(&q)[0] == 0,
          "alter: a SQLite table has no definition");
    ng_str_free(&q);

    /* The head rewrite covers CREATE VIEW the way it covers CREATE PROCEDURE. */
    ng_str_init(&q);
    CHECK(dat_db_create_to_alter(&q, "CREATE VIEW dbo.v AS SELECT 1") == 1 &&
          !strcmp(ng_str_c(&q), "ALTER VIEW dbo.v AS SELECT 1"),
          "create view rewrite: %s", ng_str_c(&q));
    ng_str_free(&q);

    /* The skeleton that stands in when the fetch answers 0: the why-line over a
       fresh ALTER VIEW shape, in the node's dialect. */
    ng_str_init(&q);
    dat_db_sql_view_alter_fallback(&q, view, NG_DIALECT_SQLITE);
    CHECK(!strcmp(ng_str_c(&q),
        "-- The definition of this view could not be fetched (permissions, or the view is no longer there); the shape below is a fresh skeleton.\n"
        "ALTER VIEW \"vPeople\"\nAS\nSELECT _column_ _type_ FROM _table_\n"),
        "view fallback sqlite: %s", ng_str_c(&q));
    ng_str_free(&q);
    /* A view node that carries a schema names it, the way every generated
       statement does. */
    dat_obj* vbare = dat_obj_new(OK_VIEW, "v", "dbo");
    ng_str_init(&q);
    dat_db_sql_view_alter_fallback(&q, vbare, NG_DIALECT_TSQL);
    CHECK(!strcmp(ng_str_c(&q),
        "-- The definition of this view could not be fetched (permissions, or the view is no longer there); the shape below is a fresh skeleton.\n"
        "ALTER VIEW [dbo].[v]\nAS\nSELECT _column_ _type_ FROM _table_\n"),
        "view fallback tsql: %s", ng_str_c(&q));
    ng_str_free(&q);
    dat_obj_free(vbare);

    dat_obj_free(root);
    dat_db_close(&db);
}

/* The templates the Tables folder offers: statements with no object named, so every name in
   them - the table's included - is a prompt. The wording is the statement's own; the console
   invents nothing but the blanks. */
static void test_templates(void) {
    ng_str q;
    ng_str_init(&q);
    dat_db_sql_template(&q, SQL_TMPL_CREATE);
    CHECK(!strcmp(ng_str_c(&q),
                 "CREATE TABLE _table_\n(\n    _column_ _type_ NOT NULL,\n    _column_ _type_ NULL\n);\n"),
          "create template: %s", ng_str_c(&q));
    ng_str_free(&q);

    ng_str_init(&q);
    dat_db_sql_template(&q, SQL_TMPL_UPDATE);
    CHECK(!strcmp(ng_str_c(&q),
                 "UPDATE _table_\nSET\n    _column_ = _value_\nWHERE\n    _column_ = _value_;\n"),
          "update template: %s", ng_str_c(&q));
    ng_str_free(&q);

    ng_str_init(&q);
    dat_db_sql_template(&q, SQL_TMPL_DROP);
    CHECK(!strcmp(ng_str_c(&q), "DROP TABLE _table_;\n"), "drop template: %s", ng_str_c(&q));
    ng_str_free(&q);

    /* A DROP with no name in it is a statement that destroys something the moment it is run
       against a connection. That is why it is offered from the folder that names nothing: the
       person has to type the table's name to make the statement mean anything, and the typing
       is the confirmation. */
    ng_str_init(&q);
    dat_db_sql_template(&q, SQL_TMPL_DROP);
    CHECK(strstr(ng_str_c(&q), "_table_") != NULL, "the drop template asks for a name");
    ng_str_free(&q);
}

/* The two shapes Programmability offers, and the text that stands in when the server
   has no definition to give: the procedure's and the function's CREATE skeletons, and the
   one comment line over a fresh shape when the Modify ask comes back empty. The prompts
   are the template family's own - one word between underscores - so a double-click takes
   the whole of a name or a type and one paste replaces it. */
static void test_programmability_templates(void) {
    ng_str q;
    ng_str_init(&q);
    dat_db_sql_template(&q, SQL_TMPL_PROC);
    CHECK(!strcmp(ng_str_c(&q),
                 "CREATE PROCEDURE _name_\nAS\nBEGIN\n    SET NOCOUNT ON;\nEND\n"),
          "proc template: %s", ng_str_c(&q));
    ng_str_free(&q);

    ng_str_init(&q);
    dat_db_sql_template(&q, SQL_TMPL_FUNC);
    CHECK(!strcmp(ng_str_c(&q),
                 "CREATE FUNCTION _name_\n(\n    _column_ _type_\n)\n"
                 "RETURNS _type_\nAS\nBEGIN\n    RETURN (SELECT _value_);\nEND\n"),
          "func template: %s", ng_str_c(&q));
    ng_str_free(&q);

    /* The fallback: one explanatory line at the top, the fresh shape under it -
       and the shape is the template's own, byte for byte, so the two cannot drift. */
    const char* why = "-- The server would not give the definition of this object"
                      " (permissions, or a server too old to answer);"
                      " the shape below is a fresh skeleton.\n";
    ng_str_init(&q);
    dat_db_sql_modify_fallback(&q, SQL_TMPL_PROC);
    CHECK(!strncmp(ng_str_c(&q), why, strlen(why)), "fallback leads with the why: %s", ng_str_c(&q));
    CHECK(!strcmp(ng_str_c(&q) + strlen(why),
                 "CREATE PROCEDURE _name_\nAS\nBEGIN\n    SET NOCOUNT ON;\nEND\n"),
          "fallback carries the proc shape: %s", ng_str_c(&q));
    ng_str_free(&q);

    ng_str_init(&q);
    dat_db_sql_modify_fallback(&q, SQL_TMPL_FUNC);
    CHECK(!strncmp(ng_str_c(&q), why, strlen(why)), "func fallback leads with the why: %s", ng_str_c(&q));
    CHECK(strstr(ng_str_c(&q), "CREATE FUNCTION _name_") != NULL, "fallback carries the func shape: %s", ng_str_c(&q));
    ng_str_free(&q);

    /* The head rewrite the Modify door rides on: the definition the server carries
       says CREATE, the script the window gets says ALTER. Offline here - the rewrite
       is a head-of-text rule, and the live fetch it follows is the tier's. */
    ng_str_init(&q);
    CHECK(dat_db_create_to_alter(&q, "CREATE PROCEDURE usp_Thing\nAS\nSELECT 1\n") == 1 &&
          !strcmp(ng_str_c(&q), "ALTER PROCEDURE usp_Thing\nAS\nSELECT 1\n"),
          "create -> alter: %s", ng_str_c(&q));
    ng_str_free(&q);

    /* Either case on the word, and the text's own whitespace before it stays put */
    ng_str_init(&q);
    CHECK(dat_db_create_to_alter(&q, "\n  create FUNCTION dbo.fn_Thing") == 1 &&
          !strcmp(ng_str_c(&q), "\n  ALTER FUNCTION dbo.fn_Thing"),
          "case and leading space: %s", ng_str_c(&q));
    ng_str_free(&q);

    /* The word whole: CREATE alone, or a longer word, is no header - and nothing is
       written for the caller to synthesize over */
    ng_str_init(&q);
    CHECK(dat_db_create_to_alter(&q, "CREATE") == 0 && ng_str_c(&q)[0] == 0,
          "CREATE alone is no header");
    CHECK(dat_db_create_to_alter(&q, "CREATED PROCEDURE x") == 0 && ng_str_c(&q)[0] == 0,
          "CREATED is no header");
    CHECK(dat_db_create_to_alter(&q, "SELECT 1\nCREATE INDEX ix ON t(a)") == 0 &&
          ng_str_c(&q)[0] == 0,
          "a CREATE in the body is the body's, not the header's");
    ng_str_free(&q);

    /* The definition ask answers 0 where no definition can come from - a connection
       that is not SQL Server (procedures live on SQL Server only), or none at all -
       and writes nothing into the string: the caller's skeleton is the whole text. */
    dat_conninfo ci; dat_conninfo_default(&ci);
    ci.kind = DB_SQLITE;
    tmp_db(ci.file, sizeof ci.file);
    dat_db db; char err[256] = "";
    CHECK(dat_db_open(&db, &ci, err, sizeof(err)) == 0, "definition: open: %s", err);
    dat_obj* proc = dat_obj_new(OK_PROC, "usp_Thing", "dbo");
    ng_str_init(&q);
    CHECK(dat_db_object_definition(&db, proc, &q) == 0, "sqlite: no definition to ask for");
    CHECK(ng_str_c(&q)[0] == 0, "sqlite: nothing written on the refusal");
    ng_str_free(&q);
    dat_obj_free(proc);
    dat_db_close(&db);

    dat_db shut;
    memset(&shut, 0, sizeof shut);
    dat_obj* fn = dat_obj_new(OK_FUNC, "fn_Thing", "dbo");
    ng_str_init(&q);
    CHECK(dat_db_object_definition(&shut, NULL, &q) == 0, "shut: no definition to ask for");
    CHECK(dat_db_object_definition(&shut, fn, &q) == 0,
          "shut: no definition without a connection");
    ng_str_free(&q);
    dat_obj_free(fn);
}

/* the line an engine message names, put back on the script's own line numbers */
/* ------------------------------------------------- the batch separator, sent */
/* GO is a cut in the *sending*, so the checks here are at the send: how many times
   the engine was asked, what came back, and which line of the script an answer
   belongs to. The engine numbers lines from the start of what it was given - what
   a real server does, and what the messages pane prints - so the record carries
   the script's line for the gutter mark and click-to-jump. */
static void test_go_exec(void) {
    dat_db db; dat_conninfo ci; dat_conninfo_default(&ci);
    ci.kind = DB_SQLITE;
    tmp_db(ci.file, sizeof(ci.file));
    char err[256] = "";
    CHECK(dat_db_open(&db, &ci, err, sizeof(err)) == 0, "go open: %s", err);

    dat_setlist s; dat_sets_init(&s);
    int n = dat_db_exec(&db, "SELECT 1;\nGO\nSELECT * FROM NoSuch;\nGO\nSELECT 2;\n", &s);
    CHECK(n == 3, "go: three batches, three answers: %d", n);
    CHECK(n >= 3 && s.r[0].isResult && !s.r[0].isError, "go: the first batch answered");
    CHECK(n >= 3 && s.r[1].isError, "go: the second failed");
    CHECK(n >= 3 && s.r[2].isResult, "go: the third still ran - the boundary is where an error stops: %d",
          n >= 3 ? s.r[2].isResult : -1);
    CHECK(n >= 3 && s.r[1].errLine == 3, "go: the failure is on the script's line 3, not at a byte offset: %d",
          n >= 3 ? s.r[1].errLine : -1);
    dat_sets_free(&s);

    /* the count belongs to the batch that just ended */
    dat_sets_init(&s);
    n = dat_db_exec(&db, "SELECT 1;\nGO 2\n", &s);
    CHECK(n == 2 && s.r[0].isResult && s.r[1].isResult, "go 2: the batch before the separator was sent twice: %d", n);
    dat_sets_free(&s);

    /* a count that will not be honoured is said, on its own line, and the script goes on */
    dat_sets_init(&s);
    n = dat_db_exec(&db, "SELECT 1;\nGO 0\nSELECT 2;\n", &s);
    CHECK(n == 3, "go 0: the refusal is a record of its own: %d", n);
    CHECK(n >= 2 && s.r[1].isError && strstr(s.r[1].msg, "positive integer") != NULL,
          "go 0: the reason is said: %s", n >= 2 ? s.r[1].msg : "(nothing)");
    CHECK(n >= 2 && s.r[1].errLine == 2, "go 0: the refusal names the line that asked: %d",
          n >= 2 ? s.r[1].errLine : -1);
    CHECK(n >= 3 && s.r[2].isResult, "go 0: and the rest of the script runs");
    dat_sets_free(&s);

    /* a GO that lives inside a string literal is letters, and the answer proves the
       batch was never cut */
    dat_sets_init(&s);
    n = dat_db_exec(&db, "SELECT 'a\nGO\nb' AS x;\n", &s);
    CHECK(n == 1, "a GO inside a string is not a separator: %d", n);
    CHECK(n == 1 && !strcmp(dat_result_cell(&s.r[0], 0, 0), "a\nGO\nb"),
          "and the value keeps the letters: %s", n == 1 ? dat_result_cell(&s.r[0], 0, 0) : "(nothing)");
    dat_sets_free(&s);

    /* SQLite reports errors by byte offset; the field this goes into is a line, and
       mixing the two marked line 9 of a three-line script. When the engine points
       at a token the mark moves to that token's line; when it does not (a missing
       table is reported for the statement as a whole) the line the statement begins
       on is the honest answer, and it is still a line. */
    dat_sets_init(&s);
    dat_db_exec(&db, "SELECT 1;\nSELECT *\n  FROM NoSuch;\n", &s);
    CHECK(s.n == 2 && s.r[1].isError && s.r[1].errLine == 2,
          "the mark is a line of the script, counted from where the statement starts: %d",
          s.n >= 2 ? s.r[1].errLine : -1);
    dat_sets_free(&s);
    dat_sets_init(&s);
    dat_db_exec(&db, "SELECT 1;\nSELECT 2\nWHERE no.such.thing = 1;\n", &s);
    CHECK(s.n == 2 && s.r[1].isError && s.r[1].errLine == 3,
          "and where the engine names a token, the mark moves to that line: %d",
          s.n >= 2 ? s.r[1].errLine : -1);
    dat_sets_free(&s);

    /* A line whose first word is USE ends its batch as if a GO followed: the USE
       runs as its own batch and the next line starts fresh. SQLite has no USE, so
       it is the error - and without the cut the executor would stop that batch at
       it and the statement after would never be sent; with the cut, the answer to
       the next line is its own send and still arrives. */
    dat_sets_init(&s);
    n = dat_db_exec(&db, "SELECT 1;\nUSE demo\nSELECT 2;\n", &s);
    CHECK(n == 3, "use: three sends - the SELECT, the USE's own error, the next statement: %d", n);
    CHECK(n == 3 && s.r[0].isResult && !s.r[0].isError, "use: the first batch answered");
    CHECK(n == 3 && s.r[1].isError, "use: the USE line is its own batch and says what it is: %d",
          n == 3 ? s.r[1].isError : -1);
    CHECK(n == 3 && s.r[2].isResult && !s.r[2].isError,
          "use: the line after it starts a new batch and still runs: %d",
          n == 3 ? s.r[2].isResult : -1);
    CHECK(n >= 3 && s.r[1].errLine == 2, "use: the mark is the script's line 2, not the batch's line: %d",
          n >= 2 ? s.r[1].errLine : -1);
    dat_sets_free(&s);

    /* and a typed GO under the USE leaves no empty send behind */
    dat_sets_init(&s);
    n = dat_db_exec(&db, "SELECT 1;\nUSE demo\nGO\nSELECT 2;\n", &s);
    CHECK(n == 3, "use then GO: the empty piece between them is not sent: %d", n);
    dat_sets_free(&s);

    dat_db_close(&db);

    /* A backend that names the line only in the words of its message (TDS does) gets the
       same treatment: the text keeps the server's number, the record takes the script's. */
    dat_setlist t; dat_sets_init(&t);
    dat_result* r0 = dat_sets_next(&t);
    CHECK(r0 != NULL, "a record to move the number of");
    if (r0) {
        r0->isError = 1; r0->errLine = 0;
        snprintf(r0->msg, sizeof(r0->msg), "Msg 208, Level 16, State 1, Line 4: Invalid object name 'x'.");
        sql_batch_lines(&t, 0, 6);
        CHECK(r0->errLine == 10, "a server's line 4 of a batch on line 7 is the script's line 10: %d", r0->errLine);
    }
    dat_sets_free(&t);

    /* The name a USE line points at: bare, bracketed, quoted, either case; the
       last USE line of a batch wins; nothing that merely contains the word. */
    char nm[64];
    CHECK(dat_db_use_name("USE db", nm, sizeof nm) && !strcmp(nm, "db"), "use name: bare (%s)", nm);
    CHECK(dat_db_use_name("  use [My Db]\n", nm, sizeof nm) && !strcmp(nm, "My Db"),
          "use name: bracketed, lowercase (%s)", nm);
    CHECK(dat_db_use_name("USE \"Other\";", nm, sizeof nm) && !strcmp(nm, "Other"),
          "use name: quoted (%s)", nm);
    CHECK(dat_db_use_name("SELECT 1\nuse first\nUSE second", nm, sizeof nm) && !strcmp(nm, "second"),
          "use name: the last USE line wins (%s)", nm);
    CHECK(!dat_db_use_name("SELECT 1", nm, sizeof nm), "use name: no USE, no name");
    CHECK(!dat_db_use_name("SELECT 1 /* use x */", nm, sizeof nm),
          "use name: the word inside a comment is the comment's");

    /* a USE the engine refuses leaves no current database: SQLite has no USE */
    dat_db rd; dat_sets_init(&s);
    CHECK(dat_db_open(&rd, &ci, err, sizeof(err)) == 0, "use refuse open: %s", err);
    dat_db_exec(&rd, "USE nope\n", &s);
    CHECK(rd.curDb[0] == 0, "use label: a USE SQLite refuses leaves no current database: '%s'", rd.curDb);
    dat_sets_free(&s);
    dat_db_close(&rd);
}

/* The database a connect named is the database the session ends in. Two
   halves, neither of which needs a server: the spelling of the batch a switch
   carries (dat_db_use_sql - the toolbar's pick and the connect-time guarantee
   both go through it, so the two doors cannot drift apart), and the guarantee
   itself (dat_db_land) watched on SQLite, which refuses USE - and a refusal must
   be said, not swallowed into a connection that is not in the database that was
   asked for. The side that answers USE the way a server does is watched against a
   live SQL Server in test/sqlserver. */
static void test_db_land(void) {
    char err[NG_MSG_MAX] = "";
    char useSql[NG_NAME_MAX + 16];

    /* The batch a switch carries: USE [name], the closing bracket doubled. */
    dat_db_use_sql("teste", useSql, sizeof useSql);
    CHECK(!strcmp(useSql, "USE [teste]"), "land sql: the batch a switch carries: '%s'", useSql);
    dat_db_use_sql("My Db", useSql, sizeof useSql);
    CHECK(!strcmp(useSql, "USE [My Db]"), "land sql: a name with a space: '%s'", useSql);
    dat_db_use_sql("a]b", useSql, sizeof useSql);
    CHECK(!strcmp(useSql, "USE [a]]b]"), "land sql: a closing bracket in the name is doubled: '%s'", useSql);
    dat_db_use_sql("", useSql, sizeof useSql);
    CHECK(useSql[0] == 0, "land sql: an empty name sends no statement");
    dat_db_use_sql("teste", useSql, 4);
    CHECK(useSql[0] == 0, "land sql: a buffer that cannot hold the statement is left empty");

    /* The guarantee where USE is refused: SQLite has none, so the switch fails and
       says why - the connect is not a success wearing a green label. */
    dat_conninfo si; dat_conninfo_default(&si);
    tmp_db(si.file, sizeof si.file);
    dat_db sd;
    CHECK(dat_db_open(&sd, &si, err, sizeof err) == 0, "land sqlite open: %s", err);
    CHECK(dat_db_land(&sd, "teste", err, sizeof err) != 0, "land: a refused USE fails the connect");
    CHECK(err[0] != 0, "land: the refusal says why: '%s'", err);
    CHECK(sd.curDb[0] == 0, "land: the refused switch leaves no false current database: '%s'", sd.curDb);
    dat_db_close(&sd);
}

/* The console finishes a statement the person left unterminated. Two records, in order, is
   what makes that reading visible: a grid of answers rather than one answer and a syntax
   error. And where the reading is not sure - a query wrapped across lines, a statement on
   one line with no break to read - it infers nothing and the engine's own error stands. */
static void test_inferred_ends(void) {
    dat_db db; dat_conninfo ci; dat_conninfo_default(&ci);
    ci.kind = DB_SQLITE;
    tmp_db(ci.file, sizeof(ci.file));
    char err[256] = "";
    CHECK(dat_db_open(&db, &ci, err, sizeof(err)) == 0, "infer open: %s", err);

    dat_setlist s; dat_sets_init(&s);
    int n = dat_db_exec(&db,
        "CREATE TABLE inf (n INT)\n"
        "INSERT INTO inf (n) VALUES (1)\n"
        "INSERT INTO inf (n) VALUES (2)\n"
        "SELECT n FROM inf\n", &s);
    CHECK(n == 4, "infer: four statements, four records (%d)", n);
    CHECK(n == 4 && s.r[3].isResult && s.r[3].nrows == 2, "infer: both inserts ran (%d rows)",
          n == 4 ? s.r[3].nrows : -1);
    if (n == 4) {
        CHECK(!strcmp(dat_result_cell(&s.r[3], 0, 0), "1"), "infer: the first row");
        CHECK(!strcmp(dat_result_cell(&s.r[3], 1, 0), "2"), "infer: the second row");
    }
    dat_sets_free(&s);

    dat_sets_init(&s);
    n = dat_db_exec(&db, "SELECT n FROM inf\nWHERE n = 2\n", &s);
    CHECK(n == 1 && s.r[0].isResult && s.r[0].nrows == 1,
          "infer: a query wrapped over a line break stays one query (%d)", n);
    dat_sets_free(&s);

    dat_sets_init(&s);
    n = dat_db_exec(&db, "SELECT 1 SELECT 2\n", &s);
    CHECK(n == 1 && s.r[0].isError, "infer: two statements on one line are not split (%d)", n);
    dat_sets_free(&s);

    /* the two readings together: GO decides where a send ends, the inferred end decides
       where a statement inside it ends, and neither disturbs the other's line numbers */
    dat_sets_init(&s);
    n = dat_db_exec(&db, "SELECT 1\nSELECT 2\nGO\nSELECT * FROM nope\n", &s);
    CHECK(n == 3, "infer and GO: two statements and a failure, in order (%d)", n);
    CHECK(n == 3 && s.r[2].isError && s.r[2].errLine == 4,
          "infer and GO: the failure keeps the script's line (%d)",
          n == 3 ? s.r[2].errLine : -1);
    dat_sets_free(&s);
    dat_db_close(&db);
}

/* The default script case: the transform the emit doors run over a generated
   script. Keywords take the form whole; identifiers split on their underscores
   and keep them; literals, comments and _word_ placeholders stay verbatim. */
static void case_of(const char* in, int scase, const char* want) {
    ng_str q; ng_str_init(&q);
    ng_str_puts(&q, in);
    dat_sql_case(&q, scase, NG_DIALECT_TSQL);
    CHECK(!strcmp(ng_str_c(&q), want), "case: \"%s\" became \"%s\", wanted \"%s\"",
          in, ng_str_c(&q), want);
    ng_str_free(&q);
}
static void test_sql_case(void) {
    case_of("select * from customer_customer_demo", SQL_CASE_UPPER,
            "SELECT * FROM CUSTOMER_CUSTOMER_DEMO");
    case_of("SELECT * FROM customer_customer_demo", SQL_CASE_LOWER,
            "select * from customer_customer_demo");
    case_of("select * from customer_customer_demo", SQL_CASE_PASCAL,
            "Select * From Customer_customer_demo");
    case_of("select * from customer_customer_demo", SQL_CASE_CAMEL,
            "select * from customer_Customer_Demo");
    /* a name without underscores still takes the first-letter rules */
    case_of("select * from CustomerCustomerDemo", SQL_CASE_PASCAL,
            "Select * From CustomerCustomerDemo");
    case_of("select * from CustomerCustomerDemo", SQL_CASE_CAMEL,
            "select * from customerCustomerDemo");
    /* literals, comments and template placeholders are verbatim - the placeholders
       with their capitals and inner underscores, the way the generators spell them */
    case_of("select 'hello world' from _table_name_ -- keep me as written",
            SQL_CASE_UPPER,
            "SELECT 'hello world' FROM _table_name_ -- keep me as written");
    case_of("insert into [person] ([business_entity_id], [first_name]) "
            "values (_BusinessEntityID_INT_null_, _FirstName_nvarchar_50_null_)",
            SQL_CASE_UPPER,
            "INSERT INTO [PERSON] ([BUSINESS_ENTITY_ID], [FIRST_NAME]) "
            "VALUES (_BusinessEntityID_INT_null_, _FirstName_nvarchar_50_null_)");
    /* quoted identifiers take the form inside their delimiters, delimiters stay */
    case_of("select [order details] from [dbo].[customer_customer_demo]",
            SQL_CASE_PASCAL,
            "Select [Order Details] From [Dbo].[Customer_customer_demo]");
}

static void test_msg_line(void) {
    checks++;
    if (dat_db_msg_line("Msg 208, Level 16, State 1, Line 1: Invalid object name 'x'.", 0) != 0) fails++;
    checks++;
    if (dat_db_msg_line("Msg 208, Level 16, State 1, Line 1: Invalid object name 'x'.", 4) != 4) fails++;
    checks++;
    if (dat_db_msg_line("Incorrect syntax near ','. Line 12, Level 16.", 3) != 14) fails++;
    checks++;
    if (dat_db_msg_line("near \"FROMM\": syntax error", 0) != -1) fails++;
    checks++;
    if (dat_db_msg_line(0, 0) != -1) fails++;
    checks++;
    if (dat_db_msg_line("", 0) != -1) fails++;
    checks++;
    if (dat_db_msg_line("Line 0: nonsense", 0) != -1) fails++;      /* engines count from 1 */
    checks++;
    if (dat_db_msg_line("Line abc", 0) != -1) fails++;
    checks++;
    if (dat_db_msg_line("Msg 102, Level 15, State 1, Line 7", 2) != 8) fails++;
}

/* The one sentence that names a connection, read by the tree's top node, the
   toolbar and the window title. The cases are the ones a person can tell apart:
   a file reached with either separator, a server with and without a database,
   and a name too long for the buffer. */
static void test_conn_title(void) {
    char t[64];
    dat_conninfo ci;

    /* The program opens no database by itself: a fresh record names no file,
       and the Connect form is where a file comes from. */
    dat_conninfo_default(&ci);
    CHECK(ci.kind == DB_SQLITE, "a fresh record is a SQLite record: %d", ci.kind);
    CHECK(ci.file[0] == 0, "and names no file: '%s'", ci.file);

    dat_conninfo_default(&ci); snprintf(ci.file, sizeof ci.file, "build/db/five.db");
    dat_conn_title(&ci, t, sizeof t);
    CHECK(!strcmp(t, "SQLite (five.db)"), "a file: '%s'", t);

    dat_conninfo_default(&ci); snprintf(ci.file, sizeof ci.file, "C:\\Users\\me\\orders.db");
    dat_conn_title(&ci, t, sizeof t);
    CHECK(!strcmp(t, "SQLite (orders.db)"), "a windows path: '%s'", t);

    memset(&ci, 0, sizeof ci); ci.kind = DB_TSQL;
    snprintf(ci.server, sizeof ci.server, "ACME\\SQL2019");
    dat_conn_title(&ci, t, sizeof t);
    CHECK(!strcmp(t, "SQL Server (ACME\\SQL2019)"), "instance: '%s'", t);

    snprintf(ci.database, sizeof ci.database, "orders");
    dat_conn_title(&ci, t, sizeof t);
    /* The database is the toolbar combobox's business: the title names the
       server alone, whether or not the connection opened in a db. */
    CHECK(!strcmp(t, "SQL Server (ACME\\SQL2019)"), "instance only, database aside: '%s'", t);

    memset(&ci, 0, sizeof ci);
    dat_conn_title(&ci, t, sizeof t);
    CHECK(!strcmp(t, "Not connected"), "nothing: '%s'", t);

    /* A name longer than the label: the name gives way, the brackets stay. */
    dat_conninfo_default(&ci);
    for (size_t i = 0; i < sizeof ci.file - 1; i++) ci.file[i] = 'x';
    dat_conn_title(&ci, t, sizeof t);
    CHECK(strlen(t) < sizeof t, "fits the buffer: %d", (int)strlen(t));
    CHECK(t[strlen(t) - 1] == ')', "the bracket closes: '%s'", t);
}

/* Which SQLite names the operating system can be pointed at. A colon name or a
   URI is not a path a file dialog can start from - on Windows the dialog reads a
   leading colon as an alternate-data-stream name, reports a bad path or never
   opens: the "Browse button does not work" report. The cases are the names a
   person actually types, and the ones SQLite accepts that are not paths. */
static dat_conninfo ci_scratch;
static void test_conn_seed(void) {
    char seed[64];

    CHECK(dat_conn_is_file("build/db/five.db"), "a relative path is a file");
    CHECK(dat_conn_is_file("C:\\Users\\me\\orders.db"), "a windows path is a file");
    CHECK(dat_conn_is_file("/home/me/orders.db"), "a unix path is a file");
    CHECK(dat_conn_is_file("orders.db"), "a bare name is a file");

    CHECK(!dat_conn_is_file(":memory:"), "memory has no file");
    CHECK(!dat_conn_is_file(":temp:"), "a temp database has no file");
    CHECK(!dat_conn_is_file("file:orders.db?mode=ro"), "a uri is not a path");
    CHECK(!dat_conn_is_file("FILE:orders.db"), "the uri prefix is not case-fixed");
    CHECK(!dat_conn_is_file(""), "nothing is not a file");
    CHECK(!dat_conn_is_file(NULL), "no name at all is not a file");
    CHECK(!dat_conn_is_file("orders.db?mode=ro"), "a query on the end is not a name");

    /* the seed itself: the name when it is one, an empty string when it is not, and
       never half a name */
    dat_conninfo_default(&ci_scratch);
    CHECK(!dat_conn_seed(ci_scratch.file, seed, sizeof seed) && !seed[0],
          "the default box seeds nothing: '%s'", seed);
    CHECK(dat_conn_seed("build/db/five.db", seed, sizeof seed) &&
          !strcmp(seed, "build/db/five.db"), "a file seeds itself: '%s'", seed);
    CHECK(!dat_conn_seed("orders.db", seed, 4) && !seed[0],
          "a name that does not fit seeds nothing rather than 'ord': '%s'", seed);
    CHECK(!dat_conn_seed(":memory:", NULL, 0), "no buffer is still no seed");
}

/* --------------------------------------------------------- encryption words -- */
/* The sentence about a connection's encryption takes two numbers - the level asked
   for and the level the server reported - because they are not the same fact. What is
   checked here is that each pair answers with a sentence about the right one. */
static void test_enc_words(void) {
    char t[NG_MSG_MAX];
    dat_enc_sentence(NG_ENC_REQUEST, 1, t, sizeof t);
    CHECK(strstr(t, "is encrypted") != NULL, "asked to encrypt, server says encrypted: %s", t);
    dat_enc_sentence(NG_ENC_REQUEST, 0, t, sizeof t);
    CHECK(strstr(t, "login") != NULL && strstr(t, "queries") != NULL,
          "asked to encrypt, session is not: %s", t);
    CHECK(strstr(t, "the connection is encrypted") == NULL,
          "and it does not call that connection encrypted: %s", t);
    dat_enc_sentence(NG_ENC_OFF, 0, t, sizeof t);
    CHECK(strstr(t, "not encrypted") != NULL, "asked for nothing: %s", t);
    dat_enc_sentence(NG_ENC_REQUIRE, 0, t, sizeof t);
    CHECK(strstr(t, "required") != NULL && strstr(t, "NOT") != NULL,
          "required and refused is not reported neutrally: %s", t);
    dat_enc_sentence(NG_ENC_REQUIRE, -1, t, sizeof t);
    CHECK(strstr(t, "does not report") != NULL, "a server that will not say: %s", t);
    dat_enc_sentence(NG_ENC_OFF, -1, t, sizeof t);
    CHECK(strstr(t, "does not report") != NULL, "and that answer does not depend on the ask: %s", t);
}

/* The system-database flag as it arrives from the catalogue query, read by the
   function the TSQL tree asks instead of keeping its own rule. The query derives
   the flag from the number the server assigned the database (1..4, on either
   generation); this only reads the mark, so "1" is system and nothing else is -
   an empty cell or a missing flag reads as "not system" and shows, because
   hiding a real database is the worse lie. */
/* ------------------------------------------------------- auth mode (login) */
/* The Connect form's Authentication control, the saved record's auth= line and
   the backend's login all mean the same thing by the same number (DAT_CONNA_*).
   What is checkable without a screen or a server is the default and - where the
   backend is compiled in - the one mode this platform cannot honour. */
static void test_auth_mode(void) {
    dat_conninfo ci;
    dat_conninfo_default(&ci);
    CHECK(ci.auth == DAT_CONNA_SQL,
          "a fresh record is SQL Server authentication: %d", ci.auth);
#ifdef DAT_WITH_TDS
# ifndef _WIN32
    /* Windows (integrated) authentication is the operating system's own logon,
       and this build's FreeTDS has no security interface to ask (SSPI is
       Windows-only there). The refusal has to say so in words: reached dblib
       anyway, the attempt fails as a protocol error that reads like a server
       fault, and the person is left checking the server name. */
    {
        dat_db db;
        char err[256];
        dat_conninfo_default(&ci);
        ci.kind = DB_TSQL;
        ci.auth = DAT_CONNA_WIN;
        CHECK(dat_db_open(&db, &ci, err, sizeof err) == -1,
              "windows authentication is refused on a build without it");
        CHECK(strstr(err, "Windows") != NULL,
              "the refusal says why: %s", err);
    }
# endif
#endif
}

static void test_sysdb_flag(void) {
    CHECK(dat_db_row_is_system("1") == 1, "the flag the server sets is the system flag");
    CHECK(dat_db_row_is_system("0") == 0, "and the flag it clears is not");
    CHECK(dat_db_row_is_system("") == 0, "an empty cell is not a system database");
    CHECK(dat_db_row_is_system(NULL) == 0, "a missing flag is not a system database");
    CHECK(dat_db_row_is_system("yes") == 0, "only the mark itself counts, not a word for it");
}

/* The stored record keeps no secret: dat_db_open copies the connect info into
   db->ci and then zeroes the password out of that copy - the login is handed
   the caller's copy, so the record never needs it - and dat_db_close zeroes it
   again for a slot handed to another connection. What a core dump of a
   long-lived session finds must not be a password the program promises
   elsewhere (dat_conn.h) not to keep. */
static void test_password_scrub(void) {
    dat_db db;
    dat_conninfo ci; dat_conninfo_default(&ci);
    tmp_db(ci.file, sizeof ci.file);
    snprintf(ci.password, sizeof ci.password, "hunter2");
    char err[256];
    CHECK(dat_db_open(&db, &ci, err, sizeof err) == 0, "sqlite open: %s", err);
    CHECK(db.ci.password[0] == 0, "the stored record keeps no password after the open");
    CHECK(db.connected, "and the connection is connected");
    dat_db_close(&db);
    CHECK(db.ci.password[0] == 0, "and none after the close");
}

/* M1: the server version string is read off the server, so a long digit run is
   possible; the parse must saturate instead of overflowing the int (which wraps
   to a value that flips the old/new catalogue dialect). */
static void test_ver_major(void) {
    CHECK(dat_ver_major("8.00.2039") == 8, "8.00.2039 -> 8");
    CHECK(dat_ver_major("17.0.1000.7") == 17, "17.0.1000.7 -> 17");
    CHECK(dat_ver_major("15.0.2000") == 15, "15.0.2000 -> 15");
    CHECK(dat_ver_major("1000000.5") == 1000000, "the bound itself parses: %d", dat_ver_major("1000000.5"));
    CHECK(dat_ver_major("") == 0, "empty -> 0 (unknown)");
    CHECK(dat_ver_major(NULL) == 0, "NULL -> 0 (unknown)");
    CHECK(dat_ver_major("abc") == 0, "no leading digit -> 0 (unknown)");
    /* a 20-digit major: a 20-digit parse overflows here (UB, and in practice a
       wrapped value); the parse stops past a million, and every value up to the
       last representable one before the stop is equivalent for the branches */
    int n = dat_ver_major("99999999999999999999.0");
    CHECK(n >= 1000000 && n <= 10000009, "long run saturates in range: %d", n);
    n = dat_ver_major("1234567890123456789012345678901234567890.1");
    CHECK(n >= 1000000 && n <= 10000009, "even longer run stays out of the old-server branch: %d", n);
    n = dat_ver_major("10000009.0");
    CHECK(n == 10000009, "the largest in-range value is still exact: %d", n);
}

/* The size a catalogue type carries in its spelling (dat_col_size): the char
   and binary families take their length, decimal its precision and scale, every
   other type none - and the n* lengths arrive as the catalogue's own, which
   count BYTES (measured off a probe table: nchar(10) says 20, nvarchar(7)
   says 14), so the helper halves them: nvarchar(50) reads as 100 bytes and
   says (50), never the 100. */
static void test_col_size(void) {
    char buf[48];
    dat_col_size(buf, sizeof buf, "varchar", 50, 50, 0);
    CHECK(!strcmp(buf, "(50)"), "varchar(50): %s", buf);
    dat_col_size(buf, sizeof buf, "char", 10, 10, 0);
    CHECK(!strcmp(buf, "(10)"), "char(10): %s", buf);
    /* the n* types: the catalogue counts bytes for them, and the suffix carries
       the characters back - nvarchar(50) reads as 100 bytes, nchar(4) as 8 */
    dat_col_size(buf, sizeof buf, "nvarchar", 100, 100, 0);
    CHECK(!strcmp(buf, "(50)"), "nvarchar(50) from 100 bytes: %s", buf);
    dat_col_size(buf, sizeof buf, "nchar", 8, 8, 0);
    CHECK(!strcmp(buf, "(4)"), "nchar(4) from 8 bytes: %s", buf);
    dat_col_size(buf, sizeof buf, "nvarchar", 14, 14, 0);
    CHECK(!strcmp(buf, "(7)"), "nvarchar(7) from 14 bytes: %s", buf);
    /* a byte count that is odd can only arrive from a hand-written node; the
       halving truncates, the way integer division does */
    dat_col_size(buf, sizeof buf, "nchar", 9, 9, 0);
    CHECK(!strcmp(buf, "(4)"), "nchar truncates an odd byte count: %s", buf);
    /* the binary families are one byte per thing: no halving */
    dat_col_size(buf, sizeof buf, "varbinary", 50, 50, 0);
    CHECK(!strcmp(buf, "(50)"), "varbinary(50): %s", buf);
    dat_col_size(buf, sizeof buf, "binary", 8, 8, 0);
    CHECK(!strcmp(buf, "(8)"), "binary(8): %s", buf);
    /* the decimals: precision and scale, the pair in one suffix */
    dat_col_size(buf, sizeof buf, "decimal", 9, 10, 2);
    CHECK(!strcmp(buf, "(10,2)"), "decimal(10,2): %s", buf);
    dat_col_size(buf, sizeof buf, "NUMERIC", 9, 18, 0);
    CHECK(!strcmp(buf, "(18,0)"), "numeric is case-folded: %s", buf);
    dat_col_size(buf, sizeof buf, "Decimal", 9, 5, 3);
    CHECK(!strcmp(buf, "(5,3)"), "every case reads the same: %s", buf);
    /* every other type takes no suffix, whatever numbers come with it */
    dat_col_size(buf, sizeof buf, "int", 4, 10, 0);
    CHECK(!strcmp(buf, ""), "int carries no size: %s", buf);
    dat_col_size(buf, sizeof buf, "float", 8, 53, 0);
    CHECK(!strcmp(buf, ""), "float carries no size: %s", buf);
    dat_col_size(buf, sizeof buf, "datetime", 8, 23, 3);
    CHECK(!strcmp(buf, ""), "datetime carries no size: %s", buf);
    dat_col_size(buf, sizeof buf, "MyAlias", 50, 10, 2);
    CHECK(!strcmp(buf, ""), "a user's alias carries no size: %s", buf);
    /* a type merely resembling a family takes nothing: the match is whole */
    dat_col_size(buf, sizeof buf, "charhook", 50, 50, 0);
    CHECK(!strcmp(buf, ""), "the match is whole, not a prefix: %s", buf);
    /* the MAX types answer -1 from the catalogue, and a type with no size
       answers nothing: neither takes a suffix - and the n* halving never turns
       that -1 into a nonsense (0) */
    dat_col_size(buf, sizeof buf, "varchar", -1, -1, 0);
    CHECK(!strcmp(buf, ""), "the MAX types take no suffix: %s", buf);
    dat_col_size(buf, sizeof buf, "nvarchar", -1, -1, 0);
    CHECK(!strcmp(buf, ""), "nvarchar(max) takes no suffix: %s", buf);
    dat_col_size(buf, sizeof buf, "nchar", -1, -1, 0);
    CHECK(!strcmp(buf, ""), "nchar(max) takes no suffix: %s", buf);
    dat_col_size(buf, sizeof buf, "varchar", 0, 0, 0);
    CHECK(!strcmp(buf, ""), "a zero length takes no suffix: %s", buf);
    dat_col_size(buf, sizeof buf, "decimal", 5, 0, 0);
    CHECK(!strcmp(buf, ""), "precision 0 takes no suffix: %s", buf);
    dat_col_size(buf, sizeof buf, "", 50, 50, 0);
    CHECK(!strcmp(buf, ""), "no type, no suffix: %s", buf);
    dat_col_size(buf, sizeof buf, NULL, 50, 50, 0);
    CHECK(!strcmp(buf, ""), "a missing type, no suffix: %s", buf);
}

/* The CREATE TABLE the table row's own door writes (dat_db_sql_create): the
   table's target and its columns with their sizes and nullabilities, in both
   dialects - SQLite off the file's own catalogue, SQL Server over a node that
   carries a database, with no USE batch over the head. */
static void test_create_script(void) {
    dat_conninfo ci; dat_conninfo_default(&ci);
    tmp_db(ci.file, sizeof ci.file);
    dat_db db; char err[256] = "";
    CHECK(dat_db_open(&db, &ci, err, sizeof err) == 0, "create: open: %s", err);
    dat_setlist mk; dat_sets_init(&mk);
    dat_db_exec(&db, "CREATE TABLE Person (BusinessEntityID int NOT NULL,"
                     " FirstName nvarchar(50), Price decimal(10,2));", &mk);
    dat_sets_free(&mk);
    dat_obj* root = dat_obj_new(OK_SERVER, "server", NULL);
    dat_db_catalog(&db, root);
    int ti = dat_obj_find_folder(root, OK_TABLES);
    CHECK(ti >= 0, "create: Tables folder");
    dat_db_expand(&db, root);
    dat_obj* tables = root->child[ti];
    dat_db_expand(&db, tables);
    dat_obj* person = NULL;
    for (int i = 0; i < tables->nchild; i++) if (!strcmp(tables->child[i]->name, "Person")) person = tables->child[i];
    CHECK(person != NULL, "create: Person listed");
    if (!person) { dat_obj_free(root); dat_db_close(&db); return; }
    dat_db_expand(&db, person);

    ng_str q;
    /* SQLite: the declared types as the file holds them - sizes and all - over
       each column's own nullability. */
    ng_str_init(&q);
    dat_db_sql_create(&q, person, NG_DIALECT_SQLITE);
    CHECK(!strcmp(ng_str_c(&q),
        "CREATE TABLE \"Person\"(\n"
        "    \"BusinessEntityID\" INT not null,\n"
        "    \"FirstName\" nvarchar(50) null,\n"
        "    \"Price\" decimal(10,2) null\n"
        ");\n"),
        "create sqlite: %s", ng_str_c(&q));
    ng_str_free(&q);

    /* The INSERT placeholders carry the same sizes: the decimal reads its
       precision and scale as one word, the way the nvarchar reads its length. */
    ng_str_init(&q);
    dat_db_sql_script_as(&q, person, SQL_SCRIPT_INSERT, NG_DIALECT_TSQL);
    CHECK(strstr(ng_str_c(&q), "_Price_decimal_10_2_null_") != NULL,
          "insert placeholder carries the size: %s", ng_str_c(&q));
    ng_str_free(&q);

    /* SQL Server over a node that carries a database: the target is
       [db].[schema].[table], and no USE batch rides over the head - the folder's
       template carries none, and the statement is about the table where it
       lives. The columns are the catalogue's own text, sizes in the type. */
    dat_obj* t = dat_obj_new(OK_TABLE, "Person", "dbo");
    snprintf(t->database, sizeof t->database, "%s", "Sales");
    dat_obj* cf = dat_obj_add(t, OK_COLUMNS, "Columns", NULL);
    CHECK(cf != NULL, "create: columns folder added");
    if (cf) {
        dat_obj* c1 = dat_obj_add(cf, OK_COLUMN, "BusinessEntityID", "dbo");
        dat_obj* c2 = dat_obj_add(cf, OK_COLUMN, "FirstName", "dbo");
        if (c1) snprintf(c1->detail, sizeof c1->detail, "%s", "int, not null");
        if (c2) { snprintf(c2->detail, sizeof c2->detail, "%s", "nvarchar(50), null");
                  c2->flags |= OKF_NULLABLE; }
        ng_str_init(&q);
        dat_db_sql_create(&q, t, NG_DIALECT_TSQL);
        CHECK(!strcmp(ng_str_c(&q),
            "CREATE TABLE [Sales].[dbo].[Person](\n"
            "    [BusinessEntityID] int not null,\n"
            "    [FirstName] nvarchar(50) null\n"
            ");\n"),
            "create tsql: %s", ng_str_c(&q));
        CHECK(strstr(ng_str_c(&q), "USE") == NULL, "no USE batch over the head: %s", ng_str_c(&q));
        ng_str_free(&q);
    }
    dat_obj_free(t);
    dat_obj_free(root);
    dat_db_close(&db);
}

int main(void) {
    test_sysdb_flag();
    test_password_scrub();
    test_ver_major();
    test_auth_mode();
    test_enc_words();
    test_sqlite();
    test_page();
    test_result_ownership();
    test_sorting();
    test_script_as();
    test_alter_table_view();
    test_col_size();
    test_create_script();
    test_templates();
    test_sql_case();
    test_programmability_templates();
    test_msg_line();
    test_go_exec();
    test_db_land();
    test_inferred_ends();
    test_conn_title();
    test_conn_seed();
    tmp_drop_all();
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
