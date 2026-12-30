/* SQLon - the dirty-recalc benchmark.

   sqlo_ed_recalc rebuilds the line map, the colour runs, the folds and the
   linter diagnostics on every dirty edit. This suite measures what that costs
   at the document sizes the editor supports (5 KB, 32 KB, the 64 KB cap),
   splits the cost by pass with the editor's profiler counters, and pins the
   invariant the incremental-recalc decision rests on: a recalc at the cap has
   to fit inside one frame. The pin is the rule that decision was made under,
   so a change that breaks it goes red here first.

   The documents are generated, not pasted: deterministic statement shapes
   (queries, comments, literals, GO separators) so the token stream the passes
   read is representative and reproducible run to run. Timing follows the
   headless `prof` convention - one wall clock around a loop of N recalcs -
   and the phase split comes from the last-call counters, averaged over the
   loop. The clock's own cost is measured and printed: the profiler reads it
   six times per recalc, and the report has to say what that adds. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif
#include "ng_common.h"
#include "ng_config.h"
#include "editor.h"

/* The wall clock the editor's recalc profiler reads. Provided by src/host.h
   in the app; the test binaries link the header-only modules directly, so the
   clock comes with them (as in test_db.c and test_editor.c). */
double ng_real_ms(void) {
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

/* The second clock the same way: editor.h's recalc helpers call into the data
   layer (dat_sql_runs, dat_sql_folds, dat_lint_scan, ...), so this suite links
   the whole data TU, and its query timings call ng_now_ms (declared in
   ng_config.h). */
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

/* The decision rule's budget: one frame at 60 Hz. A recalc that fits here is
   invisible to a typist - the keystroke lands, the next frame redraws with the
   new colours, and nothing waits. ASan intercepts every malloc and memset the
   recalc makes, so the bound scales with the build instead of flaking. */
#ifdef __SANITIZE_ADDRESS__
#define RECALC_FRAME_BUDGET_MS 64.0
#else
#define RECALC_FRAME_BUDGET_MS 16.0
#endif

#define BENCH_ITERS 200

static sqlo_editor E;

/* deterministic xorshift64* - the same document every run, so the numbers are
   comparable across machines and across changes to the passes */
static unsigned long long g_rng = 88172645463325252ull;
static unsigned rng(void) {
    g_rng ^= g_rng >> 12; g_rng ^= g_rng << 25; g_rng ^= g_rng >> 27;
    return (unsigned)((g_rng * 2685821657736338717ull) >> 32);
}

static const char* const kTable[] = { "Orders", "Customers", "OrderDetail", "Products", "Sales" };
static const char* const kCol[]   = { "OrderID", "CustomerID", "Qty", "UnitPrice", "OrderDate", "ShipCity", "TotalDue", "ProductID" };
static const char* const kStr[]   = { "Rush", "Hold", "Backorder", "shipped", "pending" };

static size_t emit(char* b, size_t n, size_t cap, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int k = vsnprintf(b + n, cap - n, fmt, ap);
    va_end(ap);
    if (k < 0 || (size_t)k >= cap - n) return n;   /* does not fit: skipped, not truncated */
    return n + (size_t)k;
}

/* one statement of a realistic script, appended; the mix is weighted the way a
   working query file is weighted: selects dominate, DDL and GO are sparse, and
   comments and literals come at every rate the passes have to survive */
static size_t gen_stmt(char* buf, size_t n, size_t cap) {
    unsigned r = rng() % 100;
    const char* t = kTable[rng() % 5];
    const char* c1 = kCol[rng() % 8];
    const char* c2 = kCol[rng() % 8];
    if (r < 30) {
        return emit(buf, n, cap, "SELECT %s, %s FROM %s WHERE %s = %u AND %s > '%s';\n",
                    c1, c2, t, c1, rng() % 10000, c2, kStr[rng() % 5]);
    } else if (r < 45) {
        return emit(buf, n, cap,
                    "SELECT c.%s, c.%s\nFROM %s c\nJOIN %s d ON d.%s = c.%s\nWHERE c.%s > %u\nGROUP BY c.%s\nORDER BY %s;\n",
                    c1, c2, t, kTable[(rng() + 1) % 5], c2, c1, c1, rng() % 1000, c1, c2);
    } else if (r < 55) {
        return emit(buf, n, cap, "INSERT INTO %s (%s, %s) VALUES (%u, '%s');\n",
                    t, c1, c2, rng() % 100000, kStr[rng() % 5]);
    } else if (r < 62) {
        return emit(buf, n, cap, "UPDATE %s SET %s = %s + 1 WHERE %s = %u;\n", t, c1, c2, c2, rng() % 10000);
    } else if (r < 70) {
        return emit(buf, n, cap, "-- %s the %s rows\n", kStr[rng() % 5], t);
    } else if (r < 76) {
        return emit(buf, n, cap, "/* block comment over %s */\n", t);
    } else if (r < 82) {
        return emit(buf, n, cap, "GO\n");               /* batch separators: the lint cut scan reads these */
    } else if (r < 90) {
        unsigned i = rng() % 1000;
        return emit(buf, n, cap, "DECLARE @i%u int;\nSET @i%u = %u;\nSELECT @i%u;\n", i, i, rng() % 1000, i);
    } else if (r < 96) {
        return emit(buf, n, cap,
                    "CREATE TABLE %s_%u (\n    %s int NOT NULL,\n    %s nvarchar(64) NULL,\n    CONSTRAINT %s_%u_pk PRIMARY KEY (%s)\n);\n",
                    t, rng() % 100, c1, c2, t, rng() % 100, c1);
    }
    return emit(buf, n, cap, "DELETE FROM %s WHERE %s IS NULL;\n", t, c2);
}

/* a document of whole statements: the largest statement boundary at or below
   `target`, so the document is never cut mid-statement (a truncated CREATE
   TABLE is a different document - one with unbalanced parentheses - and the
   benchmark wants the clean working-file shape the passes usually see) */
static size_t gen_sql(char* buf, size_t cap, size_t target) {
    g_rng = 88172645463325252ull;
    size_t n = 0, cut = 0;
    while (n < target && n + 8 < cap) {
        size_t prev = n;
        n = gen_stmt(buf, n, cap);
        if (n == prev) break;                          /* nothing more fits */
        if (n <= target) cut = n;                     /* boundary still within target */
    }
    if (cut == 0 && n > 0) cut = n < cap ? n : cap - 1;   /* target below one statement */
    buf[cut] = 0;
    return cut;
}

typedef struct {
    size_t bytes;
    int    lines;
    int    diags;
    double perMs;         /* wall over the loop / iters: the cost of one dirty edit */
    double msLine, msRuns, msFolds, msLint, msVis, msTotal;   /* averages of the last-call counters */
    double preLintMs;     /* perMs - msLint: the recalc as it stood before lint */
} benchRow;

static benchRow bench_size(size_t target) {
    static char buf[NG_SQL_MAXLEN + 16];
    benchRow r;
    memset(&r, 0, sizeof r);
    r.bytes = gen_sql(buf, sizeof buf, target);

    sqlo_ed_set_text(&E, buf);
    sqlo_ed_recalc(&E);                  /* warm: the first recalc pays the runs-table alloc */
    long c0 = E.cRecalc;                 /* counts the warm recalc already */
    sqlo_ed_recalc(&E);                  /* clean: not dirty, must not move the counter */
    CHECK(E.cRecalc == c0, "a clean recalc does not count: moved by %ld", E.cRecalc - c0);

    double sLine = 0, sRuns = 0, sFolds = 0, sLint = 0, sVis = 0, sTotal = 0;
    double t0 = ng_real_ms();
    for (int i = 0; i < BENCH_ITERS; i++) {
        E.dirty = 1;
        sqlo_ed_recalc(&E);
        sLine += E.recalcMsLine; sRuns += E.recalcMsRuns; sFolds += E.recalcMsFolds;
        sLint += E.recalcMsLint; sVis += E.recalcMsVis; sTotal += E.recalcMsTotal;
    }
    double wall = ng_real_ms() - t0;
    CHECK(E.cRecalc == c0 + BENCH_ITERS, "every dirty recalc counts: moved by %ld, want %d",
          E.cRecalc - c0, BENCH_ITERS);

    r.lines = E.nLines;
    r.diags = E.nDiags;
    r.perMs = wall / BENCH_ITERS;
    r.msLine = sLine / BENCH_ITERS; r.msRuns = sRuns / BENCH_ITERS;
    r.msFolds = sFolds / BENCH_ITERS; r.msLint = sLint / BENCH_ITERS;
    r.msVis = sVis / BENCH_ITERS; r.msTotal = sTotal / BENCH_ITERS;
    r.preLintMs = r.perMs - r.msLint;

    /* the pins the split has to honour: the passes tile the recalc (they are
       read back to back around it), and lint is a real part of the total, not
       a rounding artifact. The last-call values are the ones tiled. */
    double sum = E.recalcMsLine + E.recalcMsRuns + E.recalcMsFolds + E.recalcMsLint + E.recalcMsVis;
    CHECK(sum <= E.recalcMsTotal + 0.001 && sum >= E.recalcMsTotal - 0.001,
          "the passes tile the recalc: %.6f vs %.6f", sum, E.recalcMsTotal);
    CHECK(E.recalcMsLint > 0.0 && E.recalcMsLint < E.recalcMsTotal,
          "lint ran and sits inside the total: %.6f of %.6f", E.recalcMsLint, E.recalcMsTotal);
    CHECK(r.bytes > 0 && r.bytes <= NG_SQL_MAXLEN && r.lines > 0,
          "the document is real: %zu bytes, %d lines", r.bytes, r.lines);
    CHECK(r.perMs <= RECALC_FRAME_BUDGET_MS,
          "the recalc fits a frame: %.3f ms at %zu bytes (budget %.0f)",
          r.perMs, r.bytes, RECALC_FRAME_BUDGET_MS);
    return r;
}

/* the clock's own price, measured rather than assumed: the profiler reads it
   six times per recalc, and the report has to say what that adds */
static double clock_floor_ms(void) {
    const int N = 20000;
    volatile double sink = 0;
    double t0 = ng_real_ms();
    for (int i = 0; i < N; i++) sink += ng_real_ms();
    double dt = ng_real_ms() - t0;
    (void)sink;
    return dt / N;
}

int main(void) {
    sqlo_ed_init(&E, NULL, NG_DIALECT_TSQL);
    double clk = clock_floor_ms();
    printf("recalc bench: %d dirty recalcs per size, phase split from the editor's profiler counters\n",
           BENCH_ITERS);
    printf("clock: ng_real_ms costs %.6f ms per read; the profiler reads it 6 times per recalc (%.6f ms instrument)\n",
           clk, clk * 6.0);

    const size_t sizes[3] = { 5 * 1024, 32 * 1024, (size_t)NG_SQL_MAXLEN };
    const char* tags[3]  = { "  5 KB", " 32 KB", " 64 KB cap" };
    benchRow rows[3];
    for (int i = 0; i < 3; i++) {
        rows[i] = bench_size(sizes[i]);
        printf("recalc %s (%5zu B, %5d lines): %7.3f ms/edit | line %6.3f runs %6.3f folds %6.3f lint %6.3f vis %6.3f | %6.1f KB/ms | pre-lint %7.3f ms | %d diags\n",
               tags[i], rows[i].bytes, rows[i].lines, rows[i].perMs,
               rows[i].msLine, rows[i].msRuns, rows[i].msFolds, rows[i].msLint, rows[i].msVis,
               rows[i].bytes / 1024.0 / rows[i].perMs, rows[i].preLintMs, rows[i].diags);
    }

    benchRow* cap = &rows[2];
    printf("at the cap: full %.3f ms/edit vs pre-lint %.3f ms/edit - lint adds %.3f ms (%.0f%% of the pre-lint recalc)\n",
           cap->perMs, cap->preLintMs, cap->msLint,
           cap->preLintMs > 0 ? 100.0 * cap->msLint / cap->preLintMs : 0.0);
    printf("frame budget %.0f ms: %s\n", RECALC_FRAME_BUDGET_MS,
           cap->perMs <= RECALC_FRAME_BUDGET_MS ? "inside it" : "EXCEEDED");

    sqlo_ed_free(&E);
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}