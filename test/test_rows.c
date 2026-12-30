/* SQLon - the wall a result record is allowed to hit, and what happens when
   a row does not fit.

   This suite is compiled with NG_MAX_RESULT_ROWS=100 on purpose. Growth must
   stop at the cap: a row limit above the cap - a paged window, a raised limit -
   means `nrows == capacity`, and the next row must not land one past the end of
   the array. Testing at the shipped cap of 100000 would cost a quarter of a
   million inserts to prove the same thing; the ASan build reads the answer. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "ng_common.h"
#include "ng_config.h"
#include "dat_db.h"

double ng_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* The cap this build was compiled with, and the only one the tests below assume. */
#define CAP NG_MAX_RESULT_ROWS

static void test_add_row_refuses(void) {
    dat_result r; dat_results_init(&r, 1);
    r.ncols = 2;
    char* vals[2] = { (char*)"a", (char*)"b" };
    /* the suite is built with the cap at 100, so the wall is 100 rows away */
    int refused = 0;
    for (int i = 0; i < CAP + 20; i++)
        if (!dat_result_add_row(&r, vals, 2)) refused++;
    CHECK(refused == 20, "the rows past the cap were refused, not written: %d", refused);
    CHECK(r.nrows == CAP && r.capacity == CAP, "held %d, capacity %d", r.nrows, r.capacity);
    CHECK(!strcmp(dat_result_cell(&r, CAP - 1, 0), "a"), "the row that fit is still readable");
    CHECK(dat_result_cell(&r, CAP, 0)[0] == 0, "the row that did not fit is not readable");
    dat_results_free(&r, 1);
    CHECK(r.cell == NULL, "freed");
}

static void test_exec_at_the_cap(void) {
    dat_db db;
    dat_conninfo ci; dat_conninfo_default(&ci);
    ci.kind = DB_SQLITE;
    snprintf(ci.file, sizeof(ci.file), ":memory:");
    char err[256];
    CHECK(dat_db_open(&db, &ci, err, sizeof(err)) == 0, "open: %s", err);

    /* Room for both statements, and a list that grows into whatever the batch
       turns out to be: a list fixed at one answer drops the second statement's
       answer - the same wall, in the smallest example there is. */
    dat_setlist mk; dat_sets_init(&mk);
    int ns = dat_db_exec(&db,
        "CREATE TABLE many (id INTEGER PRIMARY KEY, t TEXT);"
        "INSERT INTO many SELECT i, 'row' || i FROM (WITH RECURSIVE q(i) AS (SELECT 1"
        " UNION ALL SELECT i+1 FROM q WHERE i < 500) SELECT i FROM q);", &mk);
    CHECK(ns == 2, "both statements ran: %d", ns);
    dat_sets_free(&mk);

    /* The limit is twice the cap. Before the refusal was added, the fetch grew to
       the cap, believed it had room, and wrote the next row after the array. */
    db.ci.rowsLimit = CAP * 2;
    dat_setlist one; dat_sets_init(&one);
    dat_db_exec(&db, "SELECT * FROM many;", &one);
    CHECK(one.n == 1, "one answer: %d", one.n);
    CHECK(one.r[0].nrows == CAP, "stopped at the cap, not past it: rows %d", one.r[0].nrows);
    CHECK(one.r[0].capacity == CAP, "capacity stopped at the cap too: %d", one.r[0].capacity);
    CHECK(one.r[0].truncated, "and said there was more");
    CHECK(!strcmp(dat_result_cell(&one.r[0], CAP - 1, 1), "row100"), "last held row reads: %s",
          dat_result_cell(&one.r[0], CAP - 1, 1));
    dat_sets_free(&one);

    /* A small limit is what a page is made of: fewer rows than the engine would
       send, the rest announced, and the page starting where the answer starts. */
    db.ci.rowsLimit = 10;
    dat_setlist page; dat_sets_init(&page);
    dat_db_exec(&db, "SELECT * FROM many;", &page);
    CHECK(page.r[0].nrows == 10 && page.r[0].truncated, "a page of 10: rows %d trunc %d",
          page.r[0].nrows, page.r[0].truncated);
    CHECK(!strcmp(dat_result_cell(&page.r[0], 0, 1), "row1"), "the page starts where the answer starts");
    dat_sets_free(&page);

    /* A limit under the cap truncates without touching the wall at all. */
    db.ci.rowsLimit = 5;
    dat_setlist under; dat_sets_init(&under);
    dat_db_exec(&db, "SELECT * FROM many;", &under);
    CHECK(under.r[0].nrows == 5 && under.r[0].truncated, "limit under the cap: rows %d trunc %d",
          under.r[0].nrows, under.r[0].truncated);
    dat_sets_free(&under);

    /* A list with one fixed slot - what the app's own catalog queries run into -
       refuses the second answer and admits the batch was cut short. Silence is the
       failure shape here: the statements after the refusal are gone and nothing said. */
    db.ci.rowsLimit = 3;
    dat_result scratch; memset(&scratch, 0, sizeof scratch);
    dat_setlist fix; dat_sets_one(&fix, &scratch);
    dat_db_exec(&db, "SELECT 1 AS a; SELECT 2 AS b; SELECT 3 AS c;", &fix);
    CHECK(fix.n == 1, "one slot, one answer: %d", fix.n);
    CHECK(fix.stopped, "and the list said the batch was cut short");
    CHECK(scratch.isResult && scratch.nrows == 1, "the answer went into the caller's record");
    dat_sets_free(&fix);
    CHECK(scratch.cell == NULL, "the list does not free what it was handed");

    dat_db_close(&db);
}

int main(void) {
    CHECK(CAP == 100, "this suite assumes a cap of 100, got %d - build it with -DNG_MAX_RESULT_ROWS=100", CAP);
    test_add_row_refuses();
    test_exec_at_the_cap();
    printf("test_rows: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
