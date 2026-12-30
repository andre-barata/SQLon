/* SQLon - smoke tests for the statement linter (dat_lint.h). One suite per
   data-layer module is the shape of test/ (test_db.c, test_conn.c), so the
   lint engine gets its own binary; the generic test_% rule links it like the
   rest. These are the v1 rules the editor's red underline needs: an
   unterminated literal wherever it starts, unbalanced parentheses, a clean
   statement that stays clean. The catalog rules run against a hand-built
   dat_obj tree - no connection, no sqlite: the linter only reads the tree,
   and a fake scope is exactly what the conservative rules ask for. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif
#include "ng_common.h"
#include "dat_lint.h"
#include "dat_db.h"   /* the dat_obj definition the fake catalog is built from */

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* The clock the data layer's query timings call (ng_now_ms, declared in
   ng_config.h). The app provides it from src/host.h; a suite that links the
   whole data TU brings its own copy - the arrangement test_db.c uses. */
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

/* (a) a string that opens mid-document and never closes: the span starts at
   the quote and runs to the end of the document, on the line it opened on */
static void test_unterm_string_mid(void) {
    const char* sql = "SELECT 1\nFROM Person\nWHERE bio = 'oops";
    size_t len = strlen(sql);
    const char* q = strchr(sql, '\'');
    CHECK(q != NULL, "the test document has a quote");
    dat_diag d[8];
    int n = dat_lint_scan(sql, len, NG_DIALECT_TSQL, NULL, 0, d, 8);
    CHECK(n == 1, "one diagnostic: %d", n);
    if (n == 1) {
        CHECK(d[0].rule == DAT_LIT_UNTERM_STRING, "rule is the unterminated string: %d", d[0].rule);
        CHECK(d[0].sev == DAT_LINT_ERROR, "severity is error: %d", d[0].sev);
        CHECK(d[0].range.a == (int)(q - sql), "span starts at the quote: %d != %zu",
              d[0].range.a, q - sql);
        CHECK(d[0].range.b == (int)len, "span runs to the document end: %d != %zu",
              d[0].range.b, len);
        /* line 3 is "WHERE bio = 'oops": the quote is its 13th codepoint */
        CHECK(d[0].start.line == 3, "reported on line 3: %d", d[0].start.line);
        CHECK(d[0].start.col == 13, "column 13 on that line: %d", d[0].start.col);
    }
}

/* (b) at the end of the document. An unterminated literal that runs to the
   last byte is answered; a literal whose close IS the last byte still closes
   ("ends at len" is not "closes at len") and stays silent - the seam case the
   window walk exists for */
static void test_unterm_at_eof(void) {
    const char* bad = "SELECT 'oops";
    dat_diag d[8];
    int n = dat_lint_scan(bad, strlen(bad), NG_DIALECT_TSQL, NULL, 0, d, 8);
    CHECK(n == 1, "an unterminated literal at EOF is found: %d", n);
    if (n == 1) {
        CHECK(d[0].rule == DAT_LIT_UNTERM_STRING, "rule: %d", d[0].rule);
        CHECK(d[0].range.b == (int)strlen(bad), "span ends at the document end: %d", d[0].range.b);
    }

    /* the same walk to the last byte, but it closes there: nothing to say */
    const char* closed = "SELECT 'done'";
    n = dat_lint_scan(closed, strlen(closed), NG_DIALECT_TSQL, NULL, 0, d, 8);
    CHECK(n == 0, "a literal closing on the last byte is not unterminated: %d", n);
}

/* (c) parentheses that do not balance inside a statement: a '(' the statement
   never closes, and a ')' with nothing to close */
static void test_parens(void) {
    dat_diag d[8];
    const char* unclosed = "SELECT (1 + 2";
    int n = dat_lint_scan(unclosed, strlen(unclosed), NG_DIALECT_TSQL, NULL, 0, d, 8);
    CHECK(n == 1, "an unclosed '(' is found: %d", n);
    if (n == 1) {
        CHECK(d[0].rule == DAT_PAREN_UNCLOSED, "rule: %d", d[0].rule);
        CHECK(d[0].range.a == 7, "the span is the '(' itself: %d", d[0].range.a);
    }

    const char* stray = "SELECT 1)";
    n = dat_lint_scan(stray, strlen(stray), NG_DIALECT_TSQL, NULL, 0, d, 8);
    CHECK(n == 1, "a stray ')' is found: %d", n);
    if (n == 1) {
        CHECK(d[0].rule == DAT_PAREN_STRAY, "rule: %d", d[0].rule);
        CHECK(d[0].range.a == 8, "the span is the ')' itself: %d", d[0].range.a);
    }
}

/* (d) a clean statement - and a clean script across a batch separator - stay
   clean: the linter's silence is as much a rule as its diagnostics */
static void test_clean(void) {
    dat_diag d[8];
    const char* clean = "SELECT a, b FROM t WHERE x = 1;";
    int n = dat_lint_scan(clean, strlen(clean), NG_DIALECT_TSQL, NULL, 0, d, 8);
    CHECK(n == 0, "a clean statement has no diagnostics: %d", n);

    const char* script = "SELECT 1;\nGO\nSELECT 2; -- still fine\n";
    n = dat_lint_scan(script, strlen(script), NG_DIALECT_TSQL, NULL, 0, d, 8);
    CHECK(n == 0, "a clean script across a GO line has no diagnostics: %d", n);

    CHECK(!strcmp(dat_lint_rule_name(DAT_LIT_UNTERM_STRING), "unterminated string literal"),
          "rule name: '%s'", dat_lint_rule_name(DAT_LIT_UNTERM_STRING));
}

/* The catalog rules, against a scope hand-built from plain dat_obj nodes:
   one loaded Tables folder holding Person(FirstName, LastName). The linter
   reads the tree and nothing else, so the fake is the whole setup. */
static dat_obj* mkobj(dat_objkind kind, const char* name, dat_obj** kids, int n) {
    dat_obj* o = (dat_obj*)calloc(1, sizeof *o);
    if (!o) { CHECK(0, "out of memory"); return NULL; }
    o->kind = kind;
    snprintf(o->name, sizeof o->name, "%s", name);
    o->child = kids; o->nchild = n; o->capChild = n;
    o->loaded = 1;
    return o;
}

static void test_catalog(void) {
    static dat_obj* colsK[2], * personK[1], * tablesK[1], * rootK[1];
    dat_obj* first = mkobj(OK_COLUMN, "FirstName", NULL, 0);
    dat_obj* last  = mkobj(OK_COLUMN, "LastName",  NULL, 0);
    dat_obj* cols  = mkobj(OK_COLUMNS, "Columns", colsK, 2);
    dat_obj* person = mkobj(OK_TABLE, "Person", personK, 1);
    dat_obj* tables = mkobj(OK_TABLES, "Tables", tablesK, 1);
    dat_obj* root   = mkobj(OK_DATABASE, "db", rootK, 1);
    if (!first || !last || !cols || !person || !tables || !root) return;
    colsK[0] = first; colsK[1] = last;
    personK[0] = cols;
    tablesK[0] = person;
    rootK[0] = tables;

    dat_diag d[8];
    const dat_obj* catalog = root;

    /* a known table and a known qualified column: nothing to say. The
       qualifier is the table's own name: the scan is one pass, so an alias
       read after the reference it renames has not been seen yet - and an
       unresolved qualifier says nothing, which the rules ask for */
    const char* known = "SELECT Person.FirstName FROM Person";
    int n = dat_lint_scan(known, strlen(known), NG_DIALECT_TSQL, catalog, 1, d, 8);
    CHECK(n == 0, "a name the loaded scope knows stays quiet: %d", n);

    /* a qualified column the loaded Columns folder does not hold */
    const char* badcol = "SELECT Person.Nick FROM Person";
    n = dat_lint_scan(badcol, strlen(badcol), NG_DIALECT_TSQL, catalog, 1, d, 8);
    CHECK(n == 1, "an unknown qualified column is found: %d", n);
    if (n == 1) CHECK(d[0].rule == DAT_CAT_UNKNOWN_COLUMN, "rule: %d", d[0].rule);

    /* a table absent from the loaded scope */
    const char* badtbl = "SELECT * FROM Ghost";
    n = dat_lint_scan(badtbl, strlen(badtbl), NG_DIALECT_TSQL, catalog, 1, d, 8);
    CHECK(n == 1, "an unknown table is found: %d", n);
    if (n == 1) CHECK(d[0].rule == DAT_CAT_UNKNOWN_TABLE, "rule: %d", d[0].rule);

    /* the same script with the promise withheld: the lexical rules alone */
    n = dat_lint_scan(badtbl, strlen(badtbl), NG_DIALECT_TSQL, catalog, 0, d, 8);
    CHECK(n == 0, "checkCatalog=0 runs the lexical rules alone: %d", n);

    free(first); free(last); free(cols); free(person); free(tables); free(root);
}

/* The qualified-name rules, against a tree shaped like the real one: a
   database whose Tables folder is loaded, holding tables that carry their
   schema and database (the tree has no schema list - a schema is a field on
   each table, so that field is the only proof a schema exists). The rule
   throughout is false negatives over false positives: a name the catalog
   cannot prove absent says nothing. */
static void test_qualified_names(void) {
    /* root(Sales) -> Tables -> Orders(dbo, cols Id/Name), Territories(hr) */
    static dat_obj* ordersK[1], * terrK[1], * colsK[2], * tablesK[2], * dbK[1], * rootK[1];
    dat_obj* id    = mkobj(OK_COLUMN, "Id",   NULL, 0);
    dat_obj* name  = mkobj(OK_COLUMN, "Name", NULL, 0);
    dat_obj* cols  = mkobj(OK_COLUMNS, "Columns", colsK, 2);
    dat_obj* orders = mkobj(OK_TABLE, "Orders", ordersK, 1);
    dat_obj* terr   = mkobj(OK_TABLE, "Territories", terrK, 1);
    dat_obj* tables = mkobj(OK_TABLES, "Tables", tablesK, 2);
    dat_obj* db     = mkobj(OK_DATABASE, "Sales", dbK, 1);
    dat_obj* root   = mkobj(OK_SERVER, "srv", rootK, 1);
    if (!id || !name || !cols || !orders || !terr || !tables || !db || !root) return;
    colsK[0] = id; colsK[1] = name;
    ordersK[0] = cols;
    tablesK[0] = orders; tablesK[1] = terr;
    dbK[0] = tables;
    rootK[0] = db;
    snprintf(orders->schema,   sizeof orders->schema,   "dbo");
    snprintf(orders->database, sizeof orders->database, "Sales");
    snprintf(terr->schema,     sizeof terr->schema,     "hr");

    dat_diag d[8];
    const dat_obj* catalog = root;
    int n;

    /* (a) a 3-part name is never flagged: the name may span a database this
         catalog does not describe, and the tree carries no schema list that
         could prove absence. Bracketed, unbracketed, and the fully matched
         form alike stay quiet - the user's [Northwind].[dbo].[Customer...]
         against a different database's loaded catalog is the case that made
         the rule. */
    const char* three[] = {
        "SELECT TOP 1000 * FROM [Northwind].[dbo].[CustomerCustomerDemo]",
        "SELECT * FROM Northwind.dbo.CustomerCustomerDemo",
        "SELECT * FROM [Sales].[dbo].[Orders]",
        "SELECT * FROM Sales.dbo.Orders",
        "SELECT * FROM [Sales].[dbo].[Ghost]",
        NULL
    };
    for (int i = 0; three[i]; i++) {
        n = dat_lint_scan(three[i], strlen(three[i]), NG_DIALECT_TSQL, catalog, 1, d, 8);
        CHECK(n == 0, "a 3-part name is never flagged ('%s'): %d", three[i], n);
    }

    /* (b) schema.table with the schema proved by a loaded table: the last
         segment is checked as usual. "dbo" is on Orders, so [dbo].[Ghost]
         is absent and said; "guest" is on nothing loaded, so nothing is. */
    const char* twoKnownSch = "SELECT * FROM [dbo].[Ghost]";
    n = dat_lint_scan(twoKnownSch, strlen(twoKnownSch), NG_DIALECT_TSQL, catalog, 1, d, 8);
    CHECK(n == 1, "a table absent under a proved schema is found: %d", n);
    if (n == 1) {
        CHECK(d[0].rule == DAT_CAT_UNKNOWN_TABLE, "rule: %d", d[0].rule);
        CHECK(d[0].sev == DAT_LINT_WARNING, "severity is the catalog warning: %d", d[0].sev);
        /* the span is the table segment, brackets and all */
        CHECK(d[0].range.a == 20 && d[0].range.b == 27, "the span is [Ghost]: %d..%d",
              d[0].range.a, d[0].range.b);
    }
    const char* twoUnknownSch = "SELECT * FROM [guest].[Ghost]";
    n = dat_lint_scan(twoUnknownSch, strlen(twoUnknownSch), NG_DIALECT_TSQL, catalog, 1, d, 8);
    CHECK(n == 0, "a schema the catalog does not carry says nothing: %d", n);
    /* the schema proof is case-insensitive, like every other name match */
    const char* twoSchCase = "SELECT * FROM [DBO].[Ghost]";
    n = dat_lint_scan(twoSchCase, strlen(twoSchCase), NG_DIALECT_TSQL, catalog, 1, d, 8);
    CHECK(n == 1, "the schema proof is case-insensitive: %d", n);
    /* a table that exists under another schema still answers a name-only
       lookup: dbo.Territories is quiet because Territories is in the folder */
    const char* twoOtherSch = "SELECT * FROM dbo.Territories";
    n = dat_lint_scan(twoOtherSch, strlen(twoOtherSch), NG_DIALECT_TSQL, catalog, 1, d, 8);
    CHECK(n == 0, "a present table answers regardless of which schema carries it: %d", n);

    /* (c)+(d) unqualified names keep the v1 behavior, bracketed or not:
         absent from the loaded scope is said */
    const char* bare = "SELECT * FROM Ghost";
    n = dat_lint_scan(bare, strlen(bare), NG_DIALECT_TSQL, catalog, 1, d, 8);
    CHECK(n == 1, "an unqualified unknown table is still found: %d", n);
    const char* bracketed = "SELECT * FROM [Ghost]";
    n = dat_lint_scan(bracketed, strlen(bracketed), NG_DIALECT_TSQL, catalog, 1, d, 8);
    CHECK(n == 1, "a bracketed unknown table is found too: %d", n);
    if (n == 1) CHECK(d[0].rule == DAT_CAT_UNKNOWN_TABLE, "rule: %d", d[0].rule);

    /* (e) present tables stay quiet in every form: bare, bracketed, quoted,
         schema-qualified and database-qualified */
    const char* present[] = {
        "SELECT * FROM Orders",
        "SELECT * FROM [Orders]",
        "SELECT * FROM \"Orders\"",
        "SELECT * FROM dbo.Orders",
        "SELECT * FROM [dbo].[Orders]",
        "SELECT * FROM Sales.dbo.Orders",
        "SELECT * FROM [Sales].[dbo].[Orders]",
        NULL
    };
    for (int i = 0; present[i]; i++) {
        n = dat_lint_scan(present[i], strlen(present[i]), NG_DIALECT_TSQL, catalog, 1, d, 8);
        CHECK(n == 0, "a present table stays quiet ('%s'): %d", present[i], n);
    }

    /* the alias a qualified reference carries still resolves: the column
         rule reads through it even when the table check itself was skipped
         as a 3-part name */
    const char* aliasBad = "SELECT * FROM [Sales].[dbo].[Orders] o WHERE o.Nick = 1";
    n = dat_lint_scan(aliasBad, strlen(aliasBad), NG_DIALECT_TSQL, catalog, 1, d, 8);
    CHECK(n == 1, "the alias of a qualified reference resolves to its columns: %d", n);
    if (n == 1) CHECK(d[0].rule == DAT_CAT_UNKNOWN_COLUMN, "rule: %d", d[0].rule);
    const char* aliasGood = "SELECT * FROM [Sales].[dbo].[Orders] o WHERE o.Id = 1";
    n = dat_lint_scan(aliasGood, strlen(aliasGood), NG_DIALECT_TSQL, catalog, 1, d, 8);
    CHECK(n == 0, "a known column of the aliased table stays quiet: %d", n);

    free(id); free(name); free(cols); free(orders); free(terr);
    free(tables); free(db); free(root);
}

int main(void) {
    test_unterm_string_mid();
    test_unterm_at_eof();
    test_parens();
    test_clean();
    test_catalog();
    test_qualified_names();
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}