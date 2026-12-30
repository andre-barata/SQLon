/* SQLon - unit tests for the non-graphical layers (ng_common.h, dat_sql.h).
   build: gcc -std=c11 -Isrc -Ithird_party test/test_sql.c -o build/test_sql -lm
*/
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif
#include "ng_common.h"
#include "dat_sql.h"

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* The clock the data layer's query timings call (ng_now_ms, declared in
   ng_config.h). The app provides it from src/host.h; a suite that links the
   whole data TU brings its own copy - the arrangement test_db.c uses, Windows
   half included: checkwin compiles this suite as a Windows binary. */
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

/* ---------- ng_common.h ---------- */
static float measure_stub(const char* s, void* ctx) { (void)ctx; return (float)strlen(s) * 7.0f; }

static void test_common(void) {
    /* strings */
    ng_str b; ng_str_init(&b);
    ng_str_puts(&b, "SELECT ");
    ng_str_printf(&b, "%d rows", 42);
    CHECK(!strcmp(ng_str_c(&b), "SELECT 42 rows"), "str printf: %s", ng_str_c(&b));
    ng_str_free(&b);
    CHECK(b.s == NULL, "str free");

    /* utf8 */
    const char* u = "a\xc3\xa9\xe2\x82\xac";   /* a, e-acute, euro */
    CHECK(ng_u8_len('a') == 1 && ng_u8_len(0xC3) == 2 && ng_u8_len(0xE2) == 3, "u8 len");
    CHECK(ng_u8_decode(u + 1, 2) == 0xE9, "decode e-acute");
    CHECK(ng_u8_decode(u + 3, 3) == 0x20AC, "decode euro");
    CHECK(ng_u8_next(u, strlen(u), 0) == 1, "u8 next 0");
    CHECK(ng_u8_next(u, strlen(u), 1) == 3, "u8 next 1");
    CHECK(ng_u8_prev(u, 4) == 3, "u8 prev 4");
    CHECK(ng_u8_prev(u, 5) == 3, "u8 prev 5");

    CHECK(ng_ci_eq("select", "SELECT", 6), "ci_eq");
    CHECK(ng_ci_eq("select", "select1", 6), "ci_eq compares exactly n chars");
    CHECK(!ng_ci_eq("select", "seled", 6), "ci_eq differs at char 5");
    CHECK(ng_is_ident_char('_') && ng_is_ident_char('#') && !ng_is_ident_char('@') && !ng_is_ident_char('.'), "ident chars");

    char fit[64];
    ng_fit_text(fit, sizeof(fit), "short", 100, measure_stub, NULL);
    CHECK(!strcmp(fit, "short"), "fit short: %s", fit);
    ng_fit_text(fit, sizeof(fit), "0123456789", 40, measure_stub, NULL);
    /* 7px per byte: "01" + ellipsis = 5 bytes = 35px fits, "012" + ellipsis = 42px does not */
    CHECK(!strcmp(fit, "01\xe2\x80\xa6"), "fit ellipsis: '%s' len %zu", fit, strlen(fit));
    ng_fit_text(fit, sizeof(fit), "\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9", 4, measure_stub, NULL);
    CHECK(fit[0] == 0, "fit too narrow -> empty: '%s'", fit);

    /* document editing + undo */
    ng_doc d; ng_doc_init(&d);
    ng_doc_set(&d, "SELECT 1");
    CHECK(d.len == 8 && d.caret == 8, "doc set");
    ng_doc_insert(&d, " FROM t", 7);
    CHECK(!strcmp(d.s, "SELECT 1 FROM t"), "doc insert: %s", d.s);
    d.undoGroup = 0;
    ng_doc_backspace(&d);
    CHECK(!strcmp(d.s, "SELECT 1 FROM "), "doc backspace: %s", d.s);
    d.undoGroup = 0;
    const char* multi = "\xc3\xa9";
    ng_doc_insert(&d, multi, 2);
    CHECK(!strcmp(d.s, "SELECT 1 FROM \xc3\xa9"), "doc utf8 insert");
    d.undoGroup = 0;
    ng_doc_backspace(&d);
    CHECK(!strcmp(d.s, "SELECT 1 FROM "), "doc utf8 backspace: %s", d.s);
    /* history (each entry is the state *before* the change that follows it):
       "SELECT 1", "SELECT 1 FROM t", "SELECT 1 FROM ", "SELECT 1 FROM é" */
    CHECK(ng_doc_undo(&d), "undo 1");
    CHECK(!strcmp(d.s, "SELECT 1 FROM \xc3\xa9"), "undo content: %s", d.s);
    CHECK(ng_doc_undo(&d), "undo 2");
    CHECK(!strcmp(d.s, "SELECT 1 FROM "), "undo content 2: %s", d.s);
    CHECK(ng_doc_undo(&d), "undo 3");
    CHECK(!strcmp(d.s, "SELECT 1 FROM t"), "undo content 3: %s", d.s);
    CHECK(ng_doc_undo(&d), "undo 4");
    CHECK(!strcmp(d.s, "SELECT 1"), "undo content 4: %s", d.s);
    CHECK(!ng_doc_undo(&d), "undo exhausted");
    CHECK(ng_doc_redo(&d), "redo 1");
    CHECK(!strcmp(d.s, "SELECT 1 FROM t"), "redo content 1: %s", d.s);
    CHECK(ng_doc_redo(&d), "redo 2");
    CHECK(ng_doc_redo(&d), "redo 3");
    CHECK(!strcmp(d.s, "SELECT 1 FROM \xc3\xa9"), "redo content 3: %s", d.s);
    CHECK(ng_doc_redo(&d), "redo 4");
    CHECK(!strcmp(d.s, "SELECT 1 FROM "), "redo content 4 (back to the start): %s", d.s);
    CHECK(!ng_doc_redo(&d), "redo exhausted");
    /* selection delete */
    ng_doc_set(&d, "SELECT 1 FROM t");
    d.caret = 0; d.selAnchor = 7;
    d.undoGroup = 0;
    ng_doc_del_forward(&d);
    CHECK(!strcmp(d.s, "1 FROM t"), "delete selection: %s", d.s);
    ng_doc_free(&d);

    /* undo ring cap */
    ng_doc_init(&d);
    for (int i = 0; i < NG_UNDO_LIMIT + 10; i++) {
        d.undoGroup = 0;
        char c = (char)('a' + i % 26);
        ng_doc_insert(&d, &c, 1);
    }
    CHECK(d.nUndo == NG_UNDO_LIMIT, "undo cap: %d", d.nUndo);
    ng_doc_free(&d);
}

/* ---------- dat_sql.h ---------- */
static void test_keywords(void) {
    /* every word in every table must be found (proves the tables are ordered
       consistently with the binary search) */
    for (int i = 0; i < (int)(sizeof(dat_kw_tsql)/sizeof(char*)); i++)
        CHECK(dat_sql_is_kw(dat_kw_tsql[i], (int)strlen(dat_kw_tsql[i]), NG_DIALECT_TSQL), "tsql kw %s", dat_kw_tsql[i]);
    for (int i = 0; i < (int)(sizeof(dat_typ_tsql)/sizeof(char*)); i++)
        CHECK(dat_sql_is_type(dat_typ_tsql[i], (int)strlen(dat_typ_tsql[i]), NG_DIALECT_TSQL), "tsql type %s", dat_typ_tsql[i]);
    for (int i = 0; i < (int)(sizeof(dat_fn_tsql)/sizeof(char*)); i++)
        CHECK(dat_sql_is_func(dat_fn_tsql[i], (int)strlen(dat_fn_tsql[i]), NG_DIALECT_TSQL), "tsql fn %s", dat_fn_tsql[i]);
    for (int i = 0; i < (int)(sizeof(dat_kw_sqlite)/sizeof(char*)); i++)
        CHECK(dat_sql_is_kw(dat_kw_sqlite[i], (int)strlen(dat_kw_sqlite[i]), NG_DIALECT_SQLITE), "sqlite kw %s", dat_kw_sqlite[i]);
    for (int i = 0; i < (int)(sizeof(dat_typ_sqlite)/sizeof(char*)); i++)
        CHECK(dat_sql_is_type(dat_typ_sqlite[i], (int)strlen(dat_typ_sqlite[i]), NG_DIALECT_SQLITE), "sqlite type %s", dat_typ_sqlite[i]);
    for (int i = 0; i < (int)(sizeof(dat_fn_sqlite)/sizeof(char*)); i++)
        CHECK(dat_sql_is_func(dat_fn_sqlite[i], (int)strlen(dat_fn_sqlite[i]), NG_DIALECT_SQLITE), "sqlite fn %s", dat_fn_sqlite[i]);

    /* prefixes / superstrings must not match */
    const char* bad[] = { "SELECTX", "SELEC", "SE", "INTO1", "JOINNING", "USELESS" };
    for (int i = 0; i < 6; i++)
        CHECK(!dat_sql_is_kw(bad[i], (int)strlen(bad[i]), NG_DIALECT_TSQL), "not kw %s", bad[i]);
    CHECK(!dat_sql_is_kw("PRAGMA", 6, NG_DIALECT_TSQL), "PRAGMA is not T-SQL");
    CHECK(dat_sql_is_kw("PRAGMA", 6, NG_DIALECT_SQLITE), "PRAGMA is SQLite");
    CHECK(dat_sql_is_kw("select", 6, NG_DIALECT_TSQL), "lowercase keyword");
    CHECK(dat_sql_is_type("varchar", 7, NG_DIALECT_TSQL), "lowercase type");
}

static int tokkind_at(const dat_tok* t, int n, int off) {
    for (int i = 0; i < n; i++) if (t[i].a <= off && off < t[i].b) return t[i].kind;
    return -1;
}

static void test_lex(void) {
    const char* q = "SELECT TOP 10 name, N'it''s' AS lbl -- comment\n"
                    "FROM dbo.MyTable WITH (NOLOCK) WHERE id = 0xFF AND ratio >= 1.5e2;";
    dat_tok t[NG_SQL_MAXTOK];
    int n = dat_sql_lex(q, 0, strlen(q), NG_DIALECT_TSQL, t, NG_SQL_MAXTOK);
    CHECK(n > 20 && n < NG_SQL_MAXTOK, "token count %d", n);
    CHECK(strstr(q, "'it''s'") != NULL, "test uses a proper T-SQL doubled quote");
    CHECK(tokkind_at(t, n, 0) == T_WORD, "kw at 0");
    CHECK(tokkind_at(t, n, (int)strlen("SELECT TOP 10 name, ")) == T_STRING, "string token");
    int foundComment = 0, foundQuoted = 0, foundHex = 0, foundExp = 0, foundSemi = 0, foundDot = 0;
    for (int i = 0; i < n; i++) {
        if (t[i].kind == T_COMMENT) foundComment = 1;
        if (t[i].kind == T_NUMBER) {
            int l = t[i].b - t[i].a;
            if (l == 4 && !strncmp(q + t[i].a, "0xFF", 4)) foundHex = 1;
            if (l == 5 && !strncmp(q + t[i].a, "1.5e2", 5)) foundExp = 1;
        }
        if (t[i].kind == T_SEMI) foundSemi = 1;
        if (t[i].kind == T_DOT) foundDot = 1;
        if (t[i].kind == T_QUOTED) foundQuoted = 1;
    }
    CHECK(foundComment, "line comment");
    CHECK(foundHex, "hex literal");
    CHECK(foundExp, "exponent literal");
    CHECK(foundSemi, "semicolon");
    CHECK(!foundQuoted, "no quoted identifiers present");
    CHECK(foundDot, "dot token");

    /* quoted identifiers, brackets, variables, block comments */
    const char* q2 = "[my col] \"q\" `b` @v @@ver #tmp /* b\nlock */ :p ?";
    n = dat_sql_lex(q2, 0, strlen(q2), NG_DIALECT_TSQL, t, NG_SQL_MAXTOK);
    int nq = 0, nvar = 0, nblock = 0;
    for (int i = 0; i < n; i++) {
        if (t[i].kind == T_QUOTED) nq++;
        if (t[i].kind == T_VAR) nvar++;
        if (t[i].kind == T_COMMENT && t[i].b - t[i].a > 6) nblock = 1;
    }
    CHECK(nq == 3, "quoted count %d", nq);
    CHECK(nvar == 3, "var count %d", nvar);
    CHECK(nblock, "block comment spanning lines");

    /* unterminated literal is flagged */
    const char* q3 = "SELECT 'oops";
    n = dat_sql_lex(q3, 0, strlen(q3), NG_DIALECT_TSQL, t, NG_SQL_MAXTOK);
    int bad = 0;
    for (int i = 0; i < n; i++) if (t[i].kind == T_BAD) bad = 1;
    CHECK(bad, "unterminated string flagged");

    /* every byte of every token is inside the input, tokens are ordered */
    const char* q4 = "SELECT * FROM t WHERE a<>b AND c>=d";
    n = dat_sql_lex(q4, 0, strlen(q4), NG_DIALECT_SQLITE, t, NG_SQL_MAXTOK);
    int prevEnd = 0, ok = 1;
    for (int i = 0; i < n; i++) if (t[i].a >= prevEnd && t[i].b > t[i].a && t[i].b <= (int)strlen(q4)) prevEnd = t[i].b; else ok = 0;
    CHECK(ok, "token spans ordered/in-range");
    CHECK(prevEnd == (int)strlen(q4), "tokens cover input: %d of %zu", prevEnd, strlen(q4));

    /* the N prefix belongs to T-SQL. SQLite has no N'' literal, so there the
       n is the word it reads as and the quotes a string of their own; x'' is
       a blob literal in both dialects. */
    const char* q5 = "WHERE s = N'a''b'";
    n = dat_sql_lex(q5, 0, strlen(q5), NG_DIALECT_TSQL, t, NG_SQL_MAXTOK);
    CHECK(tokkind_at(t, n, 10) == T_STRING, "T-SQL: N'a''b' is one string");
    CHECK(tokkind_at(t, n, 16) == T_STRING, "T-SQL: ...down to the closing quote");
    n = dat_sql_lex(q5, 0, strlen(q5), NG_DIALECT_SQLITE, t, NG_SQL_MAXTOK);
    CHECK(tokkind_at(t, n, 10) == T_WORD, "SQLite: n is a word, not a string prefix");
    CHECK(tokkind_at(t, n, 11) == T_STRING, "SQLite: 'a''b' is the string after it");
    const char* q6 = "SELECT x'ff'";
    n = dat_sql_lex(q6, 0, strlen(q6), NG_DIALECT_SQLITE, t, NG_SQL_MAXTOK);
    CHECK(tokkind_at(t, n, 7) == T_STRING, "SQLite: x'' is still a literal");
}

static const char* runName(int r) {
    static const char* nm[] = { "plain","kw","type","func","str","num","comment","var","op","obj","bad" };
    return r >= 0 && r < RUN_KINDS ? nm[r] : "?";
}

static void test_runs(void) {
    const char* q = "SELECT n FROM t WHERE s = 'x' /* c */ -- l\n";
    int runs[4096];
    int n = dat_sql_runs(q, strlen(q), NG_DIALECT_TSQL, runs, 4096);
    CHECK(n == (int)strlen(q), "one run per byte for ascii: %d vs %zu", n, strlen(q));
    /* index helper: byte offset == codepoint index for this ascii string */
    CHECK(runs[0] == RUN_KEYWORD, "SELECT is kw (%s)", runName(runs[0]));
    CHECK(runs[7] == RUN_PLAIN, "n is plain (%s)", runName(runs[7]));
    CHECK(runs[9] == RUN_KEYWORD, "FROM is kw");
    CHECK(strchr(q, 't') - q == 14 && runs[14] == RUN_PLAIN, "t plain (%s)", runName(runs[14]));
    int offStr = (int)(strstr(q, "'x'") - q);
    CHECK(runs[offStr] == RUN_STRING && runs[offStr + 2] == RUN_STRING, "string run");
    int offCmt = (int)(strstr(q, "/* c */") - q);
    CHECK(runs[offCmt] == RUN_COMMENT && runs[offCmt + 6] == RUN_COMMENT, "block comment run");
    int offLine = (int)(strstr(q, "-- l") - q);
    CHECK(runs[offLine] == RUN_COMMENT, "line comment run");

    /* function vs plain word */
    const char* q2 = "COUNT(x) myfunc(1) GETDATE()";
    n = dat_sql_runs(q2, strlen(q2), NG_DIALECT_TSQL, runs, 4096);
    CHECK(runs[0] == RUN_FUNCTION, "COUNT is function (%s)", runName(runs[0]));
    CHECK(runs[9] == RUN_PLAIN, "unknown call is plain (%s)", runName(runs[9]));
    CHECK(runs[19] == RUN_FUNCTION, "GETDATE is function (%s)", runName(runs[19]));

    /* schema-qualified / quoted objects */
    const char* q3 = "SELECT dbo.Customers.id FROM [My Table]";
    n = dat_sql_runs(q3, strlen(q3), NG_DIALECT_TSQL, runs, 4096);
    int offDbo = (int)(strstr(q3, "dbo") - q3);
    CHECK(runs[offDbo] == RUN_PLAIN || runs[offDbo] == RUN_OBJECT, "dbo run kind %s", runName(runs[offDbo]));
    int offCust = (int)(strstr(q3, "Customers") - q3);
    CHECK(runs[offCust] == RUN_OBJECT, "Customers after dot is object (%s)", runName(runs[offCust]));
    int offBr = (int)(strstr(q3, "[My") - q3);
    CHECK(runs[offBr] == RUN_OBJECT, "bracketed is object (%s)", runName(runs[offBr]));

    /* types and variables */
    const char* q4 = "CAST(x AS INT) @name";
    n = dat_sql_runs(q4, strlen(q4), NG_DIALECT_TSQL, runs, 4096);
    int offInt = (int)(strstr(q4, "INT") - q4);
    CHECK(runs[offInt] == RUN_TYPE, "INT is a type (%s)", runName(runs[offInt]));
    int offVar = (int)(strstr(q4, "@name") - q4);
    CHECK(runs[offVar] == RUN_VAR, "@name is a var (%s)", runName(runs[offVar]));

    /* multibyte text: runs are per codepoint */
    const char* q5 = "SELECT \xc3\xa9 FROM t";   /* 16 bytes, 15 codepoints */
    n = dat_sql_runs(q5, strlen(q5), NG_DIALECT_TSQL, runs, 4096);
    CHECK(n == 15, "codepoint count for utf8: %d", n);
    CHECK(dat_sql_run_at(q5, strlen(q5), NG_DIALECT_TSQL, 7) == RUN_PLAIN, "run_at e-acute");
    CHECK(dat_sql_run_at(q5, strlen(q5), NG_DIALECT_TSQL, 10) == RUN_KEYWORD, "run_at FROM");

    /* the N prefix colours with the dialect: a T-SQL literal, a SQLite word
       plus the string that follows it */
    const char* q6 = "n'ab'";
    n = dat_sql_runs(q6, strlen(q6), NG_DIALECT_TSQL, runs, 16);
    CHECK(n == 5 && runs[0] == RUN_STRING, "T-SQL: n'ab' is one string (%s)", runName(runs[0]));
    n = dat_sql_runs(q6, strlen(q6), NG_DIALECT_SQLITE, runs, 16);
    CHECK(n == 5 && runs[0] == RUN_PLAIN, "SQLite: n is plain (%s)", runName(runs[0]));
    CHECK(runs[1] == RUN_STRING && runs[4] == RUN_STRING, "SQLite: 'ab' is string (%s)", runName(runs[1]));

    /* runs never exceed the requested cap */
    n = dat_sql_runs(q, strlen(q), NG_DIALECT_TSQL, runs, 8);
    CHECK(n == 8, "run cap honoured: %d", n);

    /* a colour is defined for every run kind */
    for (int r = 0; r < RUN_KINDS; r++) {
        ng_color c = dat_run_color(r);
        CHECK(c.a == 255, "run %d colour opaque", r);
    }
}

static void test_folds(void) {
    const char* q = "BEGIN\n  IF 1=1\n  BEGIN\n    SELECT 1;\n  END\nEND\nBEGIN TRAN\nCOMMIT\n";
    dat_foldrange f[NG_MAX_FOLDS];
    int n = dat_sql_folds(q, strlen(q), NG_DIALECT_TSQL, f, NG_MAX_FOLDS);
    CHECK(n == 2, "two regions (BEGIN TRAN excluded): %d", n);
    if (n >= 2) {
        /* nested regions are emitted as they close: inner first */
        CHECK(f[0].start == 3 && f[0].end == 5, "inner region %d..%d", f[0].start, f[0].end);
        CHECK(f[1].start == 1 && f[1].end == 6, "outer region %d..%d", f[1].start, f[1].end);
    }
    /* comments and strings do not create folds */
    const char* q2 = "-- BEGIN\n/* BEGIN */\n'BEGIN'\nBEGIN\nEND\n";
    n = dat_sql_folds(q2, strlen(q2), NG_DIALECT_TSQL, f, NG_MAX_FOLDS);
    CHECK(n == 1, "fold in comment ignored: %d", n);
    if (n == 1) CHECK(f[0].start == 4 && f[0].end == 5, "the real block folds: %d..%d", f[0].start, f[0].end);
    /* an unterminated block is not foldable, and a stray END is harmless */
    n = dat_sql_folds("BEGIN\nSELECT 1;\n", strlen("BEGIN\nSELECT 1;\n"), NG_DIALECT_TSQL, f, NG_MAX_FOLDS);
    CHECK(n == 0, "unbalanced BEGIN does not fold: %d", n);
    n = dat_sql_folds("END\nSELECT 1;\n", strlen("END\nSELECT 1;\n"), NG_DIALECT_TSQL, f, NG_MAX_FOLDS);
    CHECK(n == 0, "stray END ignored: %d", n);
}

/* folding has to reach the bottom of a long script too: one pass of NG_SQL_MAXTOK
   tokens does not cover it, so folding resumes at the end of the last token. */
static void test_folds_long(void) {
    size_t cap = 128 * 1024;
    char* s = (char*)malloc(cap);
    if (!s) { CHECK(0, "out of memory"); return; }
    dat_foldrange f[NG_MAX_FOLDS];

    /* a nested block located far past the token cap: the filler alone is
       2 + 4000*3 tokens, so a single 1024-token pass never saw the BEGINs */
    size_t o = 0;
    o += (size_t)snprintf(s + o, cap - o, "SELECT ");
    for (int i = 0; i < 4000; i++) o += (size_t)snprintf(s + o, cap - o, "c%d, ", i);
    o += (size_t)snprintf(s + o, cap - o, "\nBEGIN\n  BEGIN\n    SELECT 1;\n  END\nEND\n");
    CHECK(o < cap - 1, "script built (%zu bytes)", o);
    int n = dat_sql_folds(s, o, NG_DIALECT_TSQL, f, NG_MAX_FOLDS);
    CHECK(n == 2, "nested blocks past the token cap fold: %d", n);
    if (n == 2) {
        CHECK(f[0].start == 3 && f[0].end == 5, "inner region 3..5: %d..%d", f[0].start, f[0].end);
        CHECK(f[1].start == 2 && f[1].end == 6, "outer region 2..6: %d..%d", f[1].start, f[1].end);
    }

    /* a BEGIN that lands on the last token of a chunk, with the word that
       decides it in the next one: "SELECT " is 2 tokens and each "c%d, " is 3,
       so 2047 filler items leave 2 + 2047*3 = 6143 tokens before BEGIN -
       token 6143 is the last of the sixth 1024-token chunk. BEGIN TRAN there
       is not a block; the real BEGIN below it still folds. */
    o = 0;
    o += (size_t)snprintf(s + o, cap - o, "SELECT ");
    for (int i = 0; i < 2047; i++) o += (size_t)snprintf(s + o, cap - o, "c%d, ", i);
    o += (size_t)snprintf(s + o, cap - o, "\nBEGIN TRAN\nSELECT 1;\nBEGIN\nSELECT 2;\nEND\n");
    n = dat_sql_folds(s, o, NG_DIALECT_TSQL, f, NG_MAX_FOLDS);
    CHECK(n == 1, "BEGIN TRAN across the chunk seam is not a block: %d", n);
    if (n == 1) CHECK(f[0].start == 4 && f[0].end == 6, "the block after it folds 4..6: %d..%d",
                      f[0].start, f[0].end);

    free(s);
}

/* The batch separator. The language layer had a splitter before this program had a
   batch to cut: it was line-based, TSQL-only, and called by nothing. These checks are
   what the execution path now asks, one separator at a time, with no cap on how many a
   script holds. */
static void test_go(void) {
    dat_sql_scan g;
    size_t at, next; int send, bad;

    const char* q = "SELECT 1;\nGO\nSELECT 2;\nGO\nSELECT 3;";
    dat_sql_scan_begin(&g, q, strlen(q), NG_DIALECT_TSQL);
    CHECK(dat_sql_scan_next(&g, &at, &next, &send, &bad), "go: first found");
    CHECK(at == 10 && next == 13, "go: cut at the line, not in it (%d,%d)", (int)at, (int)next);
    CHECK(send == 1 && !bad, "go: sent once");
    CHECK(dat_sql_scan_next(&g, &at, &next, &send, &bad), "go: second found");
    CHECK(at == 23, "go: second cut (%d)", (int)at);
    CHECK(!dat_sql_scan_next(&g, &at, &next, &send, &bad), "go: no third");

    /* the word, not the case */
    dat_sql_scan_begin(&g, "SELECT 1\n  go  \nSELECT 2", 21, NG_DIALECT_SQLITE);
    CHECK(dat_sql_scan_next(&g, &at, &next, &send, &bad), "go: lowercase, and SQLite cuts too");
    CHECK(at == 9, "go: leading whitespace on the line (%d)", (int)at);

    /* the count belongs to the batch that just ended */
    dat_sql_scan_begin(&g, "SELECT 1\nGO 3\n", 13, NG_DIALECT_TSQL);
    CHECK(dat_sql_scan_next(&g, &at, &next, &send, &bad) && send == 3, "go 3: three sends (%d)", send);

    /* a count the program will not honour is refused out loud, not rounded */
    dat_sql_scan_begin(&g, "SELECT 1\nGO 0\n", 13, NG_DIALECT_TSQL);
    CHECK(dat_sql_scan_next(&g, &at, &next, &send, &bad) && bad && send == 1, "go 0: refused");
    dat_sql_scan_begin(&g, "SELECT 1\nGO 99999\n", 17, NG_DIALECT_TSQL);
    CHECK(dat_sql_scan_next(&g, &at, &next, &send, &bad) && bad, "go 99999: refused");
    dat_sql_scan_begin(&g, "SELECT 1\nGO 2 3\n", 15, NG_DIALECT_TSQL);
    CHECK(dat_sql_scan_next(&g, &at, &next, &send, &bad) && bad, "go 2 3: two counts is not a count");

    /* what is not a separator: the words that only look like one */
    dat_sql_scan_begin(&g, "SELECT good FROM t\n", 19, NG_DIALECT_TSQL);
    CHECK(!dat_sql_scan_next(&g, &at, &next, &send, &bad), "go inside a word");
    dat_sql_scan_begin(&g, "[GO]\nGO\n", 8, NG_DIALECT_TSQL);
    CHECK(dat_sql_scan_next(&g, &at, &next, &send, &bad) && at == 5, "a quoted name is not the word (%d)", (int)at);
    dat_sql_scan_begin(&g, "GO SELECT 1\n", 12, NG_DIALECT_TSQL);
    CHECK(!dat_sql_scan_next(&g, &at, &next, &send, &bad), "GO followed by text is text");
    dat_sql_scan_begin(&g, "SELECT 1\n-- GO\nSELECT 2", 23, NG_DIALECT_TSQL);
    CHECK(!dat_sql_scan_next(&g, &at, &next, &send, &bad), "a commented-out separator stays commented out");

    /* the two the line-based scan could not see: a GO that lives inside something */
    dat_sql_scan_begin(&g, "SELECT 'a\nGO\nb' AS x\n", 21, NG_DIALECT_TSQL);
    CHECK(!dat_sql_scan_next(&g, &at, &next, &send, &bad), "GO inside a string literal");
    dat_sql_scan_begin(&g, "SELECT 1 /* \nGO\n*/ SELECT 2", 27, NG_DIALECT_TSQL);
    CHECK(!dat_sql_scan_next(&g, &at, &next, &send, &bad), "GO inside a block comment");

    /* and one that a comment follows, which is a separator with a remark on it */
    dat_sql_scan_begin(&g, "SELECT 1\nGO -- send it\nSELECT 2", 31, NG_DIALECT_TSQL);
    CHECK(dat_sql_scan_next(&g, &at, &next, &send, &bad) && at == 9, "GO with a trailing comment");

    /* The execution split is one rule wider: a line whose first word is USE ends
       its batch there, as if a GO followed. The colouring scan above keeps the
       plain GO rule - a database name is not a control word. */
    q = "SELECT 1\nuse db\nSELECT 2\n";
    dat_sql_scan_begin(&g, q, strlen(q), NG_DIALECT_TSQL);
    CHECK(dat_sql_scan_exec_next(&g, &at, &next, &send, &bad), "use: the sending split cuts at the line");
    CHECK(at == 15 && next == 16 && send == 1 && !bad,
          "use: the batch ends at the end of the line, the next starts after it (%d,%d)",
          (int)at, (int)next);
    CHECK(!dat_sql_scan_exec_next(&g, &at, &next, &send, &bad), "use: nothing after it without a GO");

    /* the word either way, and the name bracketed or bare */
    q = "USE [demo]\nSELECT 1";
    dat_sql_scan_begin(&g, q, strlen(q), NG_DIALECT_TSQL);
    CHECK(dat_sql_scan_exec_next(&g, &at, &next, &send, &bad) && at == 10,
          "use [db]: the bracketed name still cuts at the line (%d)", (int)at);

    /* a typed GO under the USE is still found; the empty piece between them is
       the caller's to refuse, not a second cut in the scan */
    q = "USE db\nGO\nSELECT 1\n";
    dat_sql_scan_begin(&g, q, strlen(q), NG_DIALECT_TSQL);
    CHECK(dat_sql_scan_exec_next(&g, &at, &next, &send, &bad) && at == 6 && next == 7,
          "use then GO: the USE line cuts first (%d,%d)", (int)at, (int)next);
    CHECK(dat_sql_scan_exec_next(&g, &at, &next, &send, &bad) && at == 7 && next == 10,
          "use then GO: and the GO cuts too (%d,%d)", (int)at, (int)next);

    /* what is not a USE line: the word inside a sentence, a comment, a string */
    q = "EXEC p, 1 use db\nSELECT 2\n";
    dat_sql_scan_begin(&g, q, strlen(q), NG_DIALECT_TSQL);
    CHECK(!dat_sql_scan_exec_next(&g, &at, &next, &send, &bad), "use mid-line is not a boundary");
    q = "SELECT 1 /* use db */\nSELECT 2\n";
    dat_sql_scan_begin(&g, q, strlen(q), NG_DIALECT_TSQL);
    CHECK(!dat_sql_scan_exec_next(&g, &at, &next, &send, &bad), "use inside a comment is not a boundary");
    q = "SELECT 'use db'\nGO\n";
    dat_sql_scan_begin(&g, q, strlen(q), NG_DIALECT_TSQL);
    CHECK(dat_sql_scan_exec_next(&g, &at, &next, &send, &bad) && at == 16,
          "use inside a string: only the GO cuts (%d)", (int)at);
    /* and the colouring scan does not cut at a USE line either */
    dat_sql_scan_begin(&g, "use db\n", 7, NG_DIALECT_TSQL);
    CHECK(!dat_sql_scan_next(&g, &at, &next, &send, &bad), "the GO scan alone leaves a use line alone");

    /* a script longer than the token buffer: the scan resumes at a token boundary, so
       the separator at the end is still found and no chunk starts inside a string */
    {
        size_t len = 0;
        {
            /* The word a person types as a control has to be drawn as one - the same
               question the cut asks - so colouring is checked here, of the run kinds,
               not of a screenshot: at 11 px with sub-pixel glyphs the colour of a
               two-letter word is not something pixels can answer (the contrast tool
               says as much). A run-kind check names exactly which characters took
               which colour. */
            static const char* col = "SELECT 1\nGO\nSELECT go, 2\ngo SELECT\n";
        static int runs[512];
        int nr = dat_sql_runs(col, strlen(col), NG_DIALECT_TSQL, runs, 4096);
        CHECK(nr == (int)strlen(col), "colouring: one run per character");
        CHECK(runs[9] == RUN_KEYWORD && runs[10] == RUN_KEYWORD,
              "a separator is coloured as the control it is");
        CHECK(runs[19] != RUN_KEYWORD && runs[20] != RUN_KEYWORD,
              "the same letters as a column name are not coloured as a control");
        CHECK(runs[25] != RUN_KEYWORD && runs[26] != RUN_KEYWORD,
              "GO with something else after it on the line is text to the colouring too");
    }

    char* big = (char*)malloc(2000 * 10 + 16);
        for (int k = 0; k < 2000; k++) { memcpy(big + len, "SELECT 1;\n", 10); len += 10; }
        memcpy(big + len, "GO\nSELECT", 9); len += 9;
        dat_sql_scan_begin(&g, big, len, NG_DIALECT_TSQL);
        int found = 0, guard = 0;
        while (dat_sql_scan_next(&g, &at, &next, &send, &bad) && ++guard < 10) found++;
        CHECK(found == 1, "GO past the token buffer: found (%d of 2000 tokens)", found);
        CHECK(at == 20000, "GO past the token buffer: position (%d)", (int)at);
        free(big);
    }
}

static void test_qctx(void) {
    const char* q = "SELECT name, a. FROM Production.";
    dat_qctx c;
    dat_sql_query_context(q, strlen(q), strlen(q), NG_DIALECT_TSQL, &c);
    CHECK(c.kind == IQ_COLUMN, "after dot -> columns: %d", c.kind);
    CHECK(!strcmp(c.qualifier, "Production"), "qualifier: '%s'", c.qualifier);

    const char* q2 = "SELECT * FROM ";
    dat_sql_query_context(q2, strlen(q2), strlen(q2), NG_DIALECT_TSQL, &c);
    CHECK(c.kind == IQ_TABLE, "after FROM -> tables: %d", c.kind);

    const char* q3 = "SELECT 1 FROM t WHERE ";
    dat_sql_query_context(q3, strlen(q3), strlen(q3), NG_DIALECT_TSQL, &c);
    CHECK(c.kind == IQ_COLUMN, "after WHERE -> columns: %d", c.kind);

    const char* q4 = "UPDATE ";
    dat_sql_query_context(q4, strlen(q4), strlen(q4), NG_DIALECT_TSQL, &c);
    CHECK(c.kind == IQ_TABLE, "after UPDATE -> tables: %d", c.kind);

    const char* q5 = "USE ";
    dat_sql_query_context(q5, strlen(q5), strlen(q5), NG_DIALECT_TSQL, &c);
    CHECK(c.kind == IQ_DATABASE, "after USE -> databases: %d", c.kind);

    const char* q6 = "SELECT * FROM t WHERE s = '";
    dat_sql_query_context(q6, strlen(q6), strlen(q6), NG_DIALECT_TSQL, &c);
    CHECK(c.inString, "inside string literal");

    const char* q7 = "SEL";
    dat_sql_query_context(q7, strlen(q7), strlen(q7), NG_DIALECT_TSQL, &c);
    CHECK(!strcmp(c.word, "SEL"), "partial word: '%s'", c.word);
    CHECK(c.kind == IQ_KEYWORD, "start of batch -> keywords: %d", c.kind);
}

/* an alias in one statement must be visible to the whole statement: people
   type "SELECT p." before they ever write "FROM Person AS p" */
static void test_alias(void) {
    dat_qctx c;
    const char* q1 = "SELECT p. FROM Person AS p";
    dat_sql_query_context(q1, strlen(q1), 9, NG_DIALECT_TSQL, &c);
    CHECK(c.nalias == 1, "one alias: %d", c.nalias);
    CHECK(!strcmp(c.aliasName[0], "p"), "alias name '%s'", c.aliasName[0]);
    CHECK(!strcmp(c.aliasTo[0], "Person"), "alias target '%s'", c.aliasTo[0]);
    CHECK(!strcmp(c.qualifier, "p"), "qualifier '%s'", c.qualifier);
    char r[NG_NAME_MAX];
    dat_sql_resolve(&c, "p", r, sizeof r);
    CHECK(!strcmp(r, "Person"), "p resolves to Person: '%s'", r);
    dat_sql_resolve(&c, "zz", r, sizeof r);
    CHECK(!strcmp(r, "zz"), "an unknown name resolves to itself: '%s'", r);

    const char* q2 = "SELECT x. FROM [dbo].[Person] x JOIN Address a ON 1=1";
    dat_sql_query_context(q2, strlen(q2), 9, NG_DIALECT_TSQL, &c);
    CHECK(c.nalias == 2, "two aliases: %d", c.nalias);
    dat_sql_resolve(&c, "x", r, sizeof r);
    CHECK(!strcmp(r, "Person"), "bracketed schema.table: '%s'", r);
    dat_sql_resolve(&c, "a", r, sizeof r);
    CHECK(!strcmp(r, "Address"), "second alias: '%s'", r);

    const char* q3 = "SELECT Title FROM Person";
    dat_sql_query_context(q3, strlen(q3), strlen(q3), NG_DIALECT_TSQL, &c);
    CHECK(c.nalias == 1 && !strcmp(c.aliasName[0], "Person"), "no alias: the table names itself (%d)", c.nalias);
}

/* intellisense has to reach the caret in a long script: past NG_SQL_MAXTOK
   tokens before it, the word at the caret, its qualifier and the statement's
   aliases are answered from the tokens near the caret, not from a mid-document
   one. */
static void test_qctx_long(void) {
    size_t cap = 128 * 1024;
    char* s = (char*)malloc(cap);
    if (!s) { CHECK(0, "out of memory"); return; }
    dat_qctx c;

    /* the word, qualifier and alias at the caret, far past the token cap:
       2 + 4000*3 tokens of filler before the interesting part */
    size_t o = 0;
    o += (size_t)snprintf(s + o, cap - o, "SELECT ");
    for (int i = 0; i < 4000; i++) o += (size_t)snprintf(s + o, cap - o, "c%d, ", i);
    CHECK(o < cap - 64, "script built (%zu bytes)", o);
    o += (size_t)snprintf(s + o, cap - o, "Title FROM Person AS p WHERE p.Ti");
    dat_sql_query_context(s, o, o, NG_DIALECT_TSQL, &c);
    CHECK(!strcmp(c.word, "Ti"), "word at the caret past the cap: '%s'", c.word);
    CHECK(!strcmp(c.qualifier, "p"), "qualifier past the cap: '%s'", c.qualifier);
    CHECK(c.kind == IQ_COLUMN, "after p. -> columns: %d", c.kind);
    CHECK(c.nalias == 1, "alias found past the cap: %d", c.nalias);
    if (c.nalias == 1) {
        CHECK(!strcmp(c.aliasName[0], "p") && !strcmp(c.aliasTo[0], "Person"),
              "alias p -> Person: '%s' -> '%s'", c.aliasName[0], c.aliasTo[0]);
    }
    char r[NG_NAME_MAX];
    dat_sql_resolve(&c, "p", r, sizeof r);
    CHECK(!strcmp(r, "Person"), "p resolves to Person past the cap: '%s'", r);

    /* a caret after FROM is completed with tables, however far down the script */
    o = 0;
    o += (size_t)snprintf(s + o, cap - o, "SELECT ");
    for (int i = 0; i < 4000; i++) o += (size_t)snprintf(s + o, cap - o, "c%d, ", i);
    o += (size_t)snprintf(s + o, cap - o, "Title FROM ");
    dat_sql_query_context(s, o, o, NG_DIALECT_TSQL, &c);
    CHECK(c.kind == IQ_TABLE, "after FROM past the cap -> tables: %d", c.kind);
    CHECK(c.word[0] == 0, "a space after FROM completes no word: '%s'", c.word);

    /* an unterminated string past the cap is still a string at the caret */
    o = 0;
    o += (size_t)snprintf(s + o, cap - o, "SELECT ");
    for (int i = 0; i < 4000; i++) o += (size_t)snprintf(s + o, cap - o, "c%d, ", i);
    o += (size_t)snprintf(s + o, cap - o, "Title FROM Person WHERE s = 'oops");
    dat_sql_query_context(s, o, o, NG_DIALECT_TSQL, &c);
    CHECK(c.inString, "inside a string literal past the cap");

    free(s);
}

static const dat_objref cobjs[] = {
    { "BusinessEntityID", "Person",  SC_COLUMN, "int, not nullable",  "dbo" },
    { "FirstName",        "Person",  SC_COLUMN, "nvarchar, nullable", "dbo" },
    { "LastName",         "Person",  SC_COLUMN, "nvarchar, nullable", "dbo" },
    { "Title",            "Person",  SC_COLUMN, "nvarchar, nullable", "dbo" },
    { "AddressID",        "Address", SC_COLUMN, "int, not nullable",  "dbo" },
    { "City",             "Address", SC_COLUMN, "nvarchar, nullable", "dbo" },
    { "Person",           NULL,      SC_TABLE,  NULL, "dbo" },
    { "Address",          NULL,      SC_TABLE,  NULL, "dbo" },
    { "vwPeople",         NULL,      SC_VIEW,   NULL, "dbo" },
    { "uspAddPerson",     NULL,      SC_PROCEDURE, NULL, "dbo" },
    { "hrStaff",          NULL,      SC_TABLE,  NULL, "hr"  },
};

static void test_complete(void) {
    dat_qctx c;
    dat_cand out[16];
    const char* q = "SELECT Bu";
    dat_sql_query_context(q, strlen(q), strlen(q), NG_DIALECT_SQLITE, &c);
    int tot = dat_sql_complete(&c, cobjs, (int)(sizeof(cobjs)/sizeof(cobjs[0])), NG_DIALECT_SQLITE, out, 16);
    CHECK(tot == 1, "'Bu' matches one column: %d", tot);
    CHECK(!strcmp(out[0].name, "BusinessEntityID"), "it is BusinessEntityID: '%s'", out[0].name);
    CHECK(!strcmp(out[0].owner, "Person"), "and says where it came from: '%s'", out[0].owner);
    CHECK(!strcmp(out[0].detail, "int, not nullable"), "and shows its type: '%s'", out[0].detail);
    CHECK(out[0].kind == SC_COLUMN, "kind is a column: %d", out[0].kind);

    /* a qualifier selects only that table's columns, alias included */
    const char* q2 = "SELECT p.Ti FROM Person AS p";
    dat_sql_query_context(q2, strlen(q2), 11, NG_DIALECT_TSQL, &c);
    int n = dat_sql_complete(&c, cobjs, (int)(sizeof(cobjs)/sizeof(cobjs[0])), NG_DIALECT_TSQL, out, 16);
    CHECK(n == 1 && !strcmp(out[0].name, "Title"), "p.Ti -> Title only: %d '%s'", n, out[0].name);
    const char* q3 = "SELECT a. FROM Person AS p JOIN Address AS a";
    dat_sql_query_context(q3, strlen(q3), 10, NG_DIALECT_TSQL, &c);
    n = dat_sql_complete(&c, cobjs, (int)(sizeof(cobjs)/sizeof(cobjs[0])), NG_DIALECT_TSQL, out, 16);
    CHECK(n == 2, "a. offers only Address columns: %d", n);
    CHECK(!strcmp(out[0].name, "AddressID") && !strcmp(out[1].name, "City"), "sorted: '%s','%s'", out[0].name, out[1].name);

    /* an unknown qualifier invents nothing */
    const char* q4 = "SELECT zz. FROM Person";
    dat_sql_query_context(q4, strlen(q4), 10, NG_DIALECT_TSQL, &c);
    n = dat_sql_complete(&c, cobjs, (int)(sizeof(cobjs)/sizeof(cobjs[0])), NG_DIALECT_TSQL, out, 16);
    CHECK(n == 0, "no columns for an unknown qualifier: %d", n);

    /* after FROM it is objects, not columns */
    const char* q5 = "SELECT * FROM Pe";
    dat_sql_query_context(q5, strlen(q5), strlen(q5), NG_DIALECT_TSQL, &c);
    CHECK(c.kind == IQ_TABLE, "FROM expects a table: %d", c.kind);
    n = dat_sql_complete(&c, cobjs, (int)(sizeof(cobjs)/sizeof(cobjs[0])), NG_DIALECT_TSQL, out, 16);
    CHECK(n == 1 && out[0].kind == SC_TABLE && !strcmp(out[0].name, "Person"), "Person: %d '%s'", n, out[0].name);

    /* an empty caret offers keywords first, in explorer order */
    const char* q6 = "SEL";
    dat_sql_query_context(q6, strlen(q6), strlen(q6), NG_DIALECT_TSQL, &c);
    n = dat_sql_complete(&c, cobjs, (int)(sizeof(cobjs)/sizeof(cobjs[0])), NG_DIALECT_TSQL, out, 16);
    CHECK(n >= 1 && out[0].kind == SC_KEYWORD, "a keyword first: kind %d", out[0].kind);
    CHECK(!strcmp(out[0].name, "SELECT"), "'SEL' completes to SELECT: '%s'", out[0].name);
    CHECK(!out[0].exact, "a prefix is not an exact match");

    /* after a dot, functions are not on offer: only members of the qualifier */
    const char* q7 = "SELECT p. FROM Person AS p";
    dat_sql_query_context(q7, strlen(q7), 9, NG_DIALECT_TSQL, &c);
    n = dat_sql_complete(&c, cobjs, (int)(sizeof(cobjs)/sizeof(cobjs[0])), NG_DIALECT_TSQL, out, 3);
    CHECK(n == 4, "Person has four columns: %d", n);
    CHECK(out[2].name[0] && out[0].kind == SC_COLUMN, "only columns are shown: %d", out[0].kind);
    CHECK(!strcmp(out[0].name, "BusinessEntityID") && !strcmp(out[2].name, "LastName"),
          "count is the matches, the array is what fits: '%s'..'%s'", out[0].name, out[2].name);

    /* unqualified, a column position - SELECT list, WHERE, ON, SET - offers the
       columns and then the functions: a table name is not a completion there, and
       a table offered after WHERE buries the wanted column under the catalog */
    const char* q9 = "SELECT ";
    dat_sql_query_context(q9, strlen(q9), strlen(q9), NG_DIALECT_TSQL, &c);
    n = dat_sql_complete(&c, cobjs, (int)(sizeof(cobjs)/sizeof(cobjs[0])), NG_DIALECT_TSQL, out, 16);
    CHECK(n > 6 && out[0].kind == SC_COLUMN, "columns first: %d matches, kind %d", n, out[0].kind);
    int seenFn = 0, bad = 0;
    for (int i = 0; i < n && i < 16; i++) {
        int k = out[i].kind;
        if (k == SC_FUNCTION) seenFn = 1;
        if (k == SC_TABLE || k == SC_VIEW || k == SC_PROCEDURE || k == SC_OBJECT || k == SC_KEYWORD) bad = 1;
    }
    CHECK(seenFn && !bad, "columns, then functions, and nothing else: fn=%d bad=%d", seenFn, bad);

    /* the columns of a table this statement names outrank the same column on a
       table it never mentions - and a name the catalog holds in several tables is
       offered once, not once per table: the sort puts the statement's own table's
       copy first, and the dedupe keeps it as the only row */
    static const dat_objref dup[] = {
        { "ID", "Orders", SC_COLUMN },
        { "ID", "People", SC_COLUMN },
        { "ID", "Ships",  SC_COLUMN },
    };
    const char* qd = "SELECT I FROM People AS p";
    dat_sql_query_context(qd, strlen(qd), 9, NG_DIALECT_TSQL, &c);
    n = dat_sql_complete(&c, dup, 3, NG_DIALECT_TSQL, out, 16);
    CHECK(out[0].kind == SC_COLUMN && !strcmp(out[0].owner, "People") && !strcmp(out[0].name, "ID"),
          "the statement's own table's copy leads: n=%d owner='%s'", n, out[0].owner);
    int ids = 0;
    for (int i = 0; i < n && i < 16; i++) if (!strcmp(out[i].name, "ID")) ids++;
    CHECK(ids == 1, "the name is offered once, not once per table: %d", ids);

    /* the dialect decides which keywords are on offer */
    const char* q8 = "CONTA";
    dat_sql_query_context(q8, strlen(q8), strlen(q8), NG_DIALECT_SQLITE, &c);
    n = dat_sql_complete(&c, NULL, 0, NG_DIALECT_SQLITE, out, 16);
    CHECK(n == 0, "SQLite has no CONTAINS: %d", n);
    dat_sql_query_context(q8, strlen(q8), strlen(q8), NG_DIALECT_TSQL, &c);
    n = dat_sql_complete(&c, NULL, 0, NG_DIALECT_TSQL, out, 16);
    CHECK(n == 2 && !strcmp(out[0].name, "CONTAINS") && !strcmp(out[1].name, "CONTAINSTABLE"),
          "T-SQL does: %d '%s','%s'", n, out[0].name, out[1].name);

    /* a finished word is marked as such: the popup then already shows what the
       user is going to accept, and the app can put the caret after it */
    const char* q10 = "SELECT p.Title FROM Person AS p";
    dat_sql_query_context(q10, strlen(q10), 14, NG_DIALECT_TSQL, &c);   /* caret after "Title" */
    n = dat_sql_complete(&c, cobjs, (int)(sizeof(cobjs)/sizeof(cobjs[0])), NG_DIALECT_TSQL, out, 16);
    CHECK(n == 1 && out[0].exact, "'p.Title' is finished: %d exact %d", n, out[0].exact);

    /* a caret after a space completes nothing: the list is the whole context */
    const char* q11 = "SELECT  FROM Person";
    dat_sql_query_context(q11, strlen(q11), 8, NG_DIALECT_TSQL, &c);
    CHECK(c.word[0] == 0, "'SELECT ' is not completing a word: '%s'", c.word);
}

/* The class the keyword governing the caret asks for: EXEC takes procedures and
   nothing else, a schema qualifier takes that schema's objects, and a column
   position never takes a table name. */
static void test_complete_classes(void) {
    dat_qctx c;
    dat_cand out[16];
    int nobjs = (int)(sizeof(cobjs)/sizeof(cobjs[0]));

    const char* qe = "EXEC ";
    dat_sql_query_context(qe, strlen(qe), strlen(qe), NG_DIALECT_TSQL, &c);
    CHECK(c.kind == IQ_PROC, "after EXEC -> procedures: %d", c.kind);
    int n = dat_sql_complete(&c, cobjs, nobjs, NG_DIALECT_TSQL, out, 16);
    CHECK(n == 1 && out[0].kind == SC_PROCEDURE && !strcmp(out[0].name, "uspAddPerson"),
          "EXEC offers the procedure and nothing else: %d '%s'", n, out[0].name);

    const char* qe2 = "EXEC sp";
    dat_sql_query_context(qe2, strlen(qe2), strlen(qe2), NG_DIALECT_TSQL, &c);
    n = dat_sql_complete(&c, cobjs, nobjs, NG_DIALECT_TSQL, out, 16);
    CHECK(n == 0, "a prefix no procedure matches offers nothing: %d", n);

    /* SQLite has no procedures to execute: EXEC there is not a procedure call */
    dat_sql_query_context(qe, strlen(qe), strlen(qe), NG_DIALECT_SQLITE, &c);
    CHECK(c.kind != IQ_PROC, "SQLite: EXEC is not a procedure call: %d", c.kind);

    /* a schema qualifier offers that schema's objects, and no columns */
    const char* qs = "SELECT dbo.";
    dat_sql_query_context(qs, strlen(qs), strlen(qs), NG_DIALECT_TSQL, &c);
    CHECK(c.kind == IQ_COLUMN && !strcmp(c.qualifier, "dbo"), "qualifier dbo: %d '%s'", c.kind, c.qualifier);
    c.qualSchema = 1;                      /* the app's call, once the catalog confirms the name */
    n = dat_sql_complete(&c, cobjs, nobjs, NG_DIALECT_TSQL, out, 16);
    CHECK(n == 4, "dbo has four objects: %d", n);
    CHECK(!strcmp(out[0].name, "Address") && !strcmp(out[1].name, "Person") &&
          !strcmp(out[2].name, "uspAddPerson") && !strcmp(out[3].name, "vwPeople"),
          "sorted, that schema's members only: '%s' '%s' '%s' '%s'",
          out[0].name, out[1].name, out[2].name, out[3].name);
    for (int i = 0; i < n; i++)
        CHECK(out[i].kind != SC_COLUMN, "a schema qualifier offers no columns: %d", out[i].kind);

    /* another schema's tables stay out of it */
    const char* qs2 = "SELECT hr.";
    dat_sql_query_context(qs2, strlen(qs2), strlen(qs2), NG_DIALECT_TSQL, &c);
    c.qualSchema = 1;
    n = dat_sql_complete(&c, cobjs, nobjs, NG_DIALECT_TSQL, out, 16);
    CHECK(n == 1 && !strcmp(out[0].name, "hrStaff"), "hr has one table: %d '%s'", n, out[0].name);

    /* a table qualifier keeps its columns: the behaviour before schemas existed */
    const char* qt = "SELECT Person.";
    dat_sql_query_context(qt, strlen(qt), strlen(qt), NG_DIALECT_TSQL, &c);
    CHECK(!c.qualSchema, "a table name is not a schema here: %d", c.qualSchema);
    n = dat_sql_complete(&c, cobjs, nobjs, NG_DIALECT_TSQL, out, 16);
    CHECK(n == 4, "Person. offers its four columns: %d", n);
}

/* The likely-next keywords: after a finished select expression - or after a table
   reference the sentence has already made - the words the sentence wants next are
   offered below the schema candidates, filtered by the caret word. "SELECT MAX(
   UnitPrice) f" offers the curated list below the columns too, so a prefix no
   column matched still offers something while the person reaches for FROM. */
static void test_complete_nextkw(void) {
    dat_qctx c;
    dat_cand out[48];
    int nobjs = (int)(sizeof(cobjs)/sizeof(cobjs[0]));

    /* the curated lists themselves: small, dialect-aware, the pairs intact */
    int n = 0;
    const char* const* l = dat_sql_next_keywords(&n, NG_DIALECT_TSQL);
    CHECK(n >= 10 && n <= 20, "the T-SQL list is a curated dozen-ish: %d", n);
    int hasFrom = 0, hasGroup = 0, hasLimit = 0;
    for (int i = 0; i < n; i++) {
        if (!strcmp(l[i], "FROM")) hasFrom = 1;
        if (!strcmp(l[i], "GROUP BY")) hasGroup = 1;
        if (!strcmp(l[i], "LIMIT")) hasLimit = 1;
    }
    CHECK(hasFrom && hasGroup, "the T-SQL list has FROM and GROUP BY");
    CHECK(!hasLimit, "the T-SQL list has no LIMIT (that is SQLite's)");
    l = dat_sql_next_keywords(&n, NG_DIALECT_SQLITE);
    hasLimit = 0;
    for (int i = 0; i < n; i++) if (!strcmp(l[i], "LIMIT")) hasLimit = 1;
    CHECK(n >= 10 && n <= 20 && hasLimit, "the SQLite list is curated and has LIMIT: %d", n);

    /* the case it pins: a select-list caret with a prefix no column matches */
    const char* q = "SELECT MAX(BusinessEntityID) f";
    dat_sql_query_context(q, strlen(q), strlen(q), NG_DIALECT_TSQL, &c);
    CHECK(c.kind == IQ_COLUMN, "a select-list caret is a column position: %d", c.kind);
    int tot = dat_sql_complete(&c, cobjs, nobjs, NG_DIALECT_TSQL, out, 48);
    int seenFrom = 0, seenCol = 0, flood = 0, iFrom = -1, iCol = -1;
    for (int i = 0; i < tot; i++) {
        CHECK(sqlci_prefix(out[i].name, "f"), "every candidate matches the caret word: '%s'", out[i].name);
        if (out[i].kind == SC_NEXTKW && !strcmp(out[i].name, "FROM")) { seenFrom = 1; if (iFrom < 0) iFrom = i; }
        if (out[i].kind == SC_COLUMN) { seenCol = 1; if (iCol < 0) iCol = i; }
        if (out[i].kind == SC_KEYWORD) flood = 1;      /* the whole keyword table is not on offer */
    }
    CHECK(seenFrom && seenCol, "FROM and the columns are both offered: from=%d col=%d", seenFrom, seenCol);
    CHECK(!flood && tot < 24, "the likely ones only, not a flood: %d", tot);
    CHECK(iCol >= 0 && iFrom > iCol, "the schema candidates stay above the keyword: col@%d from@%d", iCol, iFrom);

    /* after a table reference the clause and join words come too, below the objects */
    const char* q2 = "SELECT * FROM Person ";
    dat_sql_query_context(q2, strlen(q2), strlen(q2), NG_DIALECT_TSQL, &c);
    CHECK(c.kind == IQ_TABLE, "after a table reference: %d", c.kind);
    tot = dat_sql_complete(&c, cobjs, nobjs, NG_DIALECT_TSQL, out, 48);
    int seenJoin = 0, seenWhere = 0, seenTable = 0, lastObj = -1, firstKw = 48;
    for (int i = 0; i < tot; i++) {
        if (out[i].kind == SC_TABLE && !strcmp(out[i].name, "Person")) { seenTable = 1; lastObj = i; }
        if (out[i].kind != SC_NEXTKW) continue;
        if (!strcmp(out[i].name, "JOIN")) seenJoin = 1;
        if (!strcmp(out[i].name, "WHERE")) seenWhere = 1;
        if (firstKw == 48) firstKw = i;
    }
    CHECK(seenTable && seenJoin && seenWhere, "the table, JOIN and WHERE are all there: %d %d %d", seenTable, seenJoin, seenWhere);
    CHECK(lastObj < firstKw, "the keywords after the objects: obj@%d kw@%d", lastObj, firstKw);

    /* with a caret word the curated list is prefix-filtered: "j" offers the joins */
    const char* q3 = "SELECT * FROM Person j";
    dat_sql_query_context(q3, strlen(q3), strlen(q3), NG_DIALECT_TSQL, &c);
    tot = dat_sql_complete(&c, cobjs, nobjs, NG_DIALECT_TSQL, out, 48);
    CHECK(tot >= 1, "the join words match 'j': %d", tot);
    for (int i = 0; i < tot; i++)
        CHECK(out[i].kind == SC_NEXTKW && sqlci_prefix(out[i].name, "j"),
              "only joins, and only 'j' words: '%s'", out[i].name);

    /* SQLite's list carries LIMIT where T-SQL's does not */
    const char* q4 = "SELECT a FROM t ";
    dat_sql_query_context(q4, strlen(q4), strlen(q4), NG_DIALECT_SQLITE, &c);
    tot = dat_sql_complete(&c, cobjs, nobjs, NG_DIALECT_SQLITE, out, 48);
    int seenLimit = 0;
    for (int i = 0; i < tot; i++)
        if (out[i].kind == SC_NEXTKW && !strcmp(out[i].name, "LIMIT")) seenLimit = 1;
    CHECK(seenLimit, "SQLite offers LIMIT after a table reference");

    /* a qualified position is member access, not a sentence position: "p.f"
       offers Person's columns and no keywords */
    const char* q5 = "SELECT p.f FROM Person AS p";
    dat_sql_query_context(q5, strlen(q5), 10, NG_DIALECT_TSQL, &c);
    CHECK(c.kind == IQ_COLUMN && !strcmp(c.qualifier, "p"), "p. is a column position: %d '%s'", c.kind, c.qualifier);
    tot = dat_sql_complete(&c, cobjs, nobjs, NG_DIALECT_TSQL, out, 48);
    int anyKw = 0;
    for (int i = 0; i < tot; i++) if (out[i].kind == SC_NEXTKW || out[i].kind == SC_KEYWORD) anyKw = 1;
    CHECK(tot == 1 && !strcmp(out[0].name, "FirstName") && !anyKw,
          "p.f is one column and no keyword: %d", tot);
}

/* One entry per name: "UnitPrice" in six tables is one row in
   the popup, not six. The best-ranked entry survives - the one the statement
   names - and later namesakes go. */
static void test_complete_dedupe(void) {
    dat_qctx c;
    dat_cand out[16];
    static const dat_objref dup[] = {
        { "UnitPrice", "Sales",      SC_COLUMN, "money, not nullable", "dbo" },
        { "UnitPrice", "Purchasing", SC_COLUMN, "money, not nullable", "dbo" },
        { "UnitPrice", "Person",     SC_COLUMN, "money, not nullable", "dbo" },
    };
    const char* q = "SELECT UnitPrice FROM Person AS p";
    dat_sql_query_context(q, strlen(q), 16, NG_DIALECT_TSQL, &c);   /* caret after "UnitPrice" */
    int n = dat_sql_complete(&c, dup, 3, NG_DIALECT_TSQL, out, 16);
    CHECK(n == 1, "one UnitPrice, not three: %d", n);
    CHECK(!strcmp(out[0].name, "UnitPrice") && !strcmp(out[0].owner, "Person"),
          "the table the statement names is the one that survives: '%s'/'%s'", out[0].name, out[0].owner);

    /* the case it pins: "select max(Uni" - the prefix matches the name in every
       table, and the popup shows it once (whatever else the prefix matches) */
    const char* q2 = "SELECT MAX(Uni";
    dat_sql_query_context(q2, strlen(q2), strlen(q2), NG_DIALECT_TSQL, &c);
    n = dat_sql_complete(&c, dup, 3, NG_DIALECT_TSQL, out, 16);
    int ups = 0;
    for (int i = 0; i < n; i++) if (!strcmp(out[i].name, "UnitPrice")) ups++;
    CHECK(ups == 1 && !strcmp(out[0].name, "UnitPrice"),
          "one row however many tables hold the name: n=%d '%s'", n, out[0].name);
}

/* colour has to reach the bottom of a long script. The token buffer holds
   NG_SQL_MAXTOK tokens; past that, colouring resumes from the end of the last
   token. */
/* a script that ENDS on a comment, a string or a quoted identifier is not a
   script with an unterminated one, and is not reported as an error. */
static void test_runs_at_eof(void) {
    int runs[256];
    struct { const char* sql; int off; int want; const char* what; } cases[] = {
        {"SELECT a FROM t /* done */",     18, RUN_COMMENT, "comment closed at the last byte"},
        {"SELECT 'text'",                  7,  RUN_STRING,  "string closed at the last byte"},
        {"SELECT N'text'",                 8,  RUN_STRING,  "N-prefixed string at the last byte"},
        {"SELECT [col]",                   7,  RUN_OBJECT,  "quoted identifier at the last byte"},
        {"SELECT a -- tail",               9,  RUN_COMMENT, "line comment at the last byte"},
        {"SELECT 'oops",                   7,  RUN_BAD,     "unterminated string is still bad"},
        {"SELECT /* open",                 7,  RUN_BAD,     "unterminated comment is still bad"},
    };
    for (unsigned i = 0; i < sizeof(cases)/sizeof(cases[0]); i++) {
        int n = dat_sql_runs(cases[i].sql, strlen(cases[i].sql), NG_DIALECT_TSQL,
                              runs, (int)sizeof(runs));
        CHECK(n == (int)strlen(cases[i].sql), "%s: every codepoint coloured", cases[i].what);
        CHECK(runs[cases[i].off] == cases[i].want, "%s: got %s want %s", cases[i].what,
              runName(runs[cases[i].off]), runName(cases[i].want));
        CHECK(runs[n - 1] == cases[i].want, "%s: runs to the end", cases[i].what);
    }
}

static void test_runs_long(void) {
    size_t cap = 128 * 1024;
    char* s = (char*)malloc(cap);
    if (!s) { CHECK(0, "out of memory"); return; }
    size_t o = 0;
    o += (size_t)snprintf(s + o, cap - o, "SELECT ");
    /* far more than NG_SQL_MAXTOK tokens before the interesting part */
    for (int i = 0; i < 4000; i++) o += (size_t)snprintf(s + o, cap - o, "c%d, ", i);
    o += (size_t)snprintf(s + o, cap - o, "c9 FROM Person WHERE s = 'tail' /* end */");
    CHECK(o < cap - 1, "script built (%zu bytes)", o);

    /* sized for the buffer, not for one script: the seam case below reuses it
       with a slightly longer tail */
    int* runs = (int*)malloc(sizeof(int) * (cap + 8));
    if (!runs) { CHECK(0, "out of memory"); free(s); return; }
    int n = dat_sql_runs(s, o, NG_DIALECT_TSQL, runs, (int)cap);
    CHECK(n == (int)o, "one run per codepoint through the whole script: %d vs %zu", n, o);

    int offWhere = (int)(strstr(s, "WHERE") - s);
    CHECK(runs[offWhere] == RUN_KEYWORD, "WHERE past the token limit is coloured (%s)",
          runName(runs[offWhere]));
    int offStr = (int)(strstr(s, "'tail'") - s);
    CHECK(runs[offStr] == RUN_STRING && runs[offStr + 5] == RUN_STRING,
          "string past the token limit is coloured (%s)", runName(runs[offStr]));
    int offCmt = (int)(strstr(s, "/* end */") - s);
    CHECK(runs[offCmt] == RUN_COMMENT && runs[offCmt + 8] == RUN_COMMENT,
          "comment at the end is coloured (%s)", runName(runs[offCmt]));

    /* a string that starts before the limit and ends after it: the chunk must not
       begin inside it, because tokens are whole */
    size_t o2 = 0;
    for (int i = 0; i < 4000; i++) o2 += (size_t)snprintf(s + o2, cap - o2, "c%d, ", i);
    o2 += (size_t)snprintf(s + o2, cap - o2, "N'long string %s still one token'", "........................");
    n = dat_sql_runs(s, o2, NG_DIALECT_TSQL, runs, (int)cap);
    CHECK(n == (int)o2, "seam script fully coloured: %d vs %zu", n, o2);
    int offLong = (int)(strstr(s, "N'long") - s);
    CHECK(runs[offLong] == RUN_STRING, "a string spanning the chunk seam is one run (%s)",
          runName(runs[offLong]));

    free(runs); free(s);
}

/* ---------- the statement terminator the console infers ------------------- */
/* The text out is compared in full, not searched: where the ';' lands is the whole of what
   this feature does, and a semicolon in the wrong place is a statement cut in half. */
/* newlines written out, because a semicolon's position relative to a line break is the
   whole of what this feature claims, and a diff printed across real line breaks reads as
   three separate sentences. */
static const char* sqlo_show(const char* s, char* out, int n) {
    int j = 0;
    for (const char* p = s; *p && j < n - 4; p++) {
        if (*p == '\n') { out[j++] = '\\'; out[j++] = 'n'; }
        else out[j++] = *p;
    }
    out[j] = 0;
    return out;
}
static void infcase(const char* in, const char* want) {
    static char buf[2048], buf2[2048], buf3[2048];
    ng_str b; ng_str_init(&b);
    int did = dat_sql_infer_semi(in, strlen(in), NG_DIALECT_TSQL, &b);
    const char* got = did ? (b.s ? b.s : "") : in;
    checks++;
    if (strcmp(got, want)) {
        fails++;
        printf("FAIL test/test_sql.c infer\n  in   : %s\n  got  : %s\n  want : %s\n",
               sqlo_show(in, buf, sizeof buf), sqlo_show(got, buf2, sizeof buf2),
               sqlo_show(want, buf3, sizeof buf3));
    }
    ng_str_free(&b);
}
static void test_infer(void) {
    /* the case the feature is for */
    infcase("SELECT 1\nSELECT 2", "SELECT 1;\nSELECT 2");
    infcase("select 1\nselect 2", "select 1;\nselect 2");
    infcase("SELECT 1 SELECT 2", "SELECT 1 SELECT 2");            /* same line: no guessing */
    infcase("SELECT 1;\nSELECT 2", "SELECT 1;\nSELECT 2");       /* already ended */
    infcase("SELECT 1\nSELECT 2\nSELECT 3", "SELECT 1;\nSELECT 2;\nSELECT 3");

    /* the words that continue a statement */
    infcase("SELECT a\nFROM t\nWHERE b = 1", "SELECT a\nFROM t\nWHERE b = 1");
    infcase("UPDATE t\nSET x = 1\nWHERE i = 2", "UPDATE t\nSET x = 1\nWHERE i = 2");
    infcase("SELECT * FROM orders\nWITH (NOLOCK)", "SELECT * FROM orders\nWITH (NOLOCK)");
    infcase("SELECT a FROM t\nUNION\nSELECT b FROM u", "SELECT a FROM t\nUNION\nSELECT b FROM u");
    infcase("SELECT a,\nb FROM t", "SELECT a,\nb FROM t");
    infcase("SELECT a\n+ b", "SELECT a\n+ b");

    /* the brackets and the compounds */
    infcase("SELECT a FROM (SELECT 1 AS a) q\nSELECT 2",
            "SELECT a FROM (SELECT 1 AS a) q;\nSELECT 2");
    infcase("SELECT (1\n+ 2)\nSELECT 3", "SELECT (1\n+ 2);\nSELECT 3");
    infcase("CREATE PROCEDURE p AS BEGIN SELECT 1\nSELECT 2 END",
            "CREATE PROCEDURE p AS BEGIN SELECT 1\nSELECT 2 END");
    infcase("SELECT * FROM t WHERE x IN (1,\n2)\nSELECT 3",
            "SELECT * FROM t WHERE x IN (1,\n2);\nSELECT 3");

    /* a statement that takes a query for a part of itself */
    infcase("WITH x AS (SELECT 1 AS a)\nSELECT a FROM x",
            "WITH x AS (SELECT 1 AS a)\nSELECT a FROM x");
    infcase("WITH x AS (SELECT 1 AS a)\nSELECT a FROM x\nSELECT 2",
            "WITH x AS (SELECT 1 AS a)\nSELECT a FROM x;\nSELECT 2");
    infcase("INSERT INTO t\nSELECT 1", "INSERT INTO t\nSELECT 1");
    infcase("INSERT INTO t SELECT 9\nSELECT i FROM t", "INSERT INTO t SELECT 9;\nSELECT i FROM t");
    infcase("INSERT INTO t (i) VALUES (1)\nSELECT i FROM t",
            "INSERT INTO t (i) VALUES (1);\nSELECT i FROM t");
    infcase("INSERT INTO t\nSELECT 1\nSELECT 2", "INSERT INTO t\nSELECT 1;\nSELECT 2");

    /* a control word is owed its statement, and one only */
    infcase("IF 1 = 1\nDROP TABLE t\nSELECT 1", "IF 1 = 1\nDROP TABLE t;\nSELECT 1");
    infcase("IF 1 = 1\nSELECT 1\nSELECT 2", "IF 1 = 1\nSELECT 1;\nSELECT 2");

    /* transactions are not compounds: the statements inside them still separate */
    /* a transaction is not a compound, so its statements separate - and BEGIN TRAN ends
       where the next statement begins */
    infcase("BEGIN TRAN\nUPDATE u\nSET i = 5\nCOMMIT\nSELECT i FROM u",
            "BEGIN TRAN;\nUPDATE u\nSET i = 5;\nCOMMIT;\nSELECT i FROM u");
    infcase("BEGIN\nSELECT 1\nEND", "BEGIN\nSELECT 1\nEND");

    /* GO never reaches this pass - the separator is cut out before a batch is read, and a
       batch holds no separator line - so nothing here has to know the word. test_db checks
       the two readings together. */
    infcase("SELECT 1\nUPDATE t\nSET i = 2\nSELECT 3",
            "SELECT 1;\nUPDATE t\nSET i = 2;\nSELECT 3");

    /* every one of those readings has to survive a statement following a semicolon the
       person typed. It did not at first: the typed ';' counted as the first token of
       the statement after it, so that INSERT never got its query - cut in half, with
       the console reporting a syntax error it had written itself. */
    infcase("SELECT 1;\nINSERT INTO t\nSELECT 9", "SELECT 1;\nINSERT INTO t\nSELECT 9");
    infcase("SELECT 1;\nWITH x AS (SELECT 2 AS a)\nSELECT a FROM x",
            "SELECT 1;\nWITH x AS (SELECT 2 AS a)\nSELECT a FROM x");
    infcase("SELECT 1;\nINSERT INTO t (a) VALUES (1)\nSELECT 2",
            "SELECT 1;\nINSERT INTO t (a) VALUES (1);\nSELECT 2");
    infcase("SELECT 1;\nIF x = 1\nDROP TABLE t\nSELECT 2",
            "SELECT 1;\nIF x = 1\nDROP TABLE t;\nSELECT 2");
    infcase("SELECT 1 ;\nSELECT 2", "SELECT 1 ;\nSELECT 2");

    /* comments: the semicolon lands after the last word of the statement, before the
       note that follows it, because a note belongs to the line it sits on */
    infcase("SELECT 1 -- the answer\nSELECT 2", "SELECT 1; -- the answer\nSELECT 2");
    infcase("SELECT 1\n-- between\nSELECT 2", "SELECT 1;\n-- between\nSELECT 2");

    /* names that are quoted, and a document that ends without a break */
    infcase("SELECT [a b] FROM [t u]\nSELECT 2", "SELECT [a b] FROM [t u];\nSELECT 2");
    infcase("CREATE TABLE t (i INT)\nINSERT INTO t (i) VALUES (7)\nSELECT i FROM t",
            "CREATE TABLE t (i INT);\nINSERT INTO t (i) VALUES (7);\nSELECT i FROM t");
    infcase("", "");
    infcase("SELECT 1", "SELECT 1");

    /* Both lists are binary-searched, so their order is part of their correctness - and
       being found by the search is how the order is proved (the trick test_keywords uses on
       the keyword tables). An entry put in the wrong place is a word the reading never
       saw, which is how "GO" nearly got a semicolon driven through it. */
    for (int i = 0; i < (int)(sizeof(sqlsLead) / sizeof(char*)); i++) {
        const char* w = sqlsLead[i];
        CHECK(sqlw_has(DAT_WORDS(sqlsLead), w, (int)strlen(w)), "starter found: %s", w);
    }
    for (int i = 0; i < (int)(sizeof(sqlsDangling) / sizeof(char*)); i++) {
        const char* w = sqlsDangling[i];
        CHECK(sqlw_has(DAT_WORDS(sqlsDangling), w, (int)strlen(w)), "continuation found: %s", w);
    }
    /* the words the whole feature is careful about, named */
    CHECK(!sqlw_has(DAT_WORDS(sqlsLead), "SET", 3), "SET does not begin a statement (UPDATE ... SET)");
    CHECK(!sqlw_has(DAT_WORDS(sqlsLead), "WITH", 4), "WITH does not begin a statement (a table hint)");
    CHECK(!sqlw_has(DAT_WORDS(sqlsLead), "BEGIN", 5), "BEGIN does not begin a statement (IF ... BEGIN)");
    CHECK(sqlw_has(DAT_WORDS(sqlsDangling), "SELECT", 6), "SELECT cannot end a statement");
    CHECK(!sqlw_has(DAT_WORDS(sqlsDangling), "END", 3), "END does end a statement (a block closes)");
    CHECK(!sqlw_has(DAT_WORDS(sqlsDangling), "PERSON", 6), "a name ends one");

    /* the unchanged answer is reported as nothing to do, so the caller sends the text it
       was given rather than a copy of it */
    {
        ng_str b; ng_str_init(&b);
        CHECK(dat_sql_infer_semi("SELECT 1;", 9, NG_DIALECT_TSQL, &b) == 0,
              "infer: nothing to report");
        ng_str_free(&b);
    }
}

int main(void) {
    test_common();
    test_keywords();
    test_lex();
    test_runs();
    test_runs_at_eof();
    test_runs_long();
    test_folds();
    test_folds_long();
    test_go();
    test_infer();
    test_qctx();
    test_alias();
    test_qctx_long();
    test_complete();
    test_complete_classes();
    test_complete_nextkw();
    test_complete_dedupe();
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
