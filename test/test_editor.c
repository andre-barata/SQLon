/* SQLon - tests for the editor: line map, caret/selection, editing
   commands, folding, hit testing, search. The text engine is real (fonts baked
   on the CPU, no GPU), so the pixel math is exercised for real too. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif
#include "ng_common.h"
#include "ng_config.h"
#define NG_RES_IMPL
#include "ng_res.h"
#define NG_TEXT_IMPL
#include "ng_text.h"
#include "editor.h"
#include "dat_db.h"   /* the dat_obj definition the fake catalog is built from */

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* The wall clock the editor's dirty-recalc profiler reads (src/editor.h). The
   app provides it from src/host.h; the test binaries link the header-only
   modules directly, so the clock comes with them - the same arrangement
   test_db.c uses for ng_now_ms. */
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

/* The second clock the same way: editor.h's inline helpers call into the data
   layer (dat_sql_runs, dat_lint_scan, ...), so this suite links the whole data
   TU, and its query timings call ng_now_ms (declared in ng_config.h). */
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

static ng_text T;
static sqlo_editor E;

static void setd(const char* s) { sqlo_ed_set_text(&E, s); sqlo_ed_recalc(&E); sqlo_ed_metrics(&E); }
static int caret(void) { return (int)E.doc.caret; }
static int anchor(void) { return (int)E.doc.selAnchor; }

static void test_lines(void) {
    setd("SELECT 1;\nSELECT 2;\n");
    CHECK(E.nLines == 3, "three lines (a trailing newline opens one): %d", E.nLines);
    CHECK(E.lineStart[0] == 0 && E.lineStart[1] == 10 && E.lineStart[2] == 20, "line starts: %d %d %d",
          E.lineStart[0], E.lineStart[1], E.lineStart[2]);
    CHECK(ed_line_end(&E, 0) == 9 && ed_line_end(&E, 2) == 20, "line ends exclude the newline: %d %d",
          ed_line_end(&E, 0), ed_line_end(&E, 2));
    CHECK(ed_line_len(&E, 2) == 0, "the last line is empty");
    CHECK(ed_line_of(&E, 0) == 0 && ed_line_of(&E, 9) == 0 && ed_line_of(&E, 10) == 1 && ed_line_of(&E, 20) == 2,
          "byte -> line");

    setd("\xc3\xa9l\xc3\xa8ve");
    CHECK(E.nLines == 1, "one line");
    CHECK(E.lineCp[0] == 0, "line 0 starts at codepoint 0");
    int line, col;
    sqlo_ed_pos(&E, 0, &line, &col);
    CHECK(line == 1 && col == 1, "pos 0 -> 1:1 (%d:%d)", line, col);
    /* byte 2 is the second codepoint: 'l' */
    sqlo_ed_pos(&E, 2, &line, &col);
    CHECK(line == 1 && col == 2, "byte 2 -> 1:2 (%d:%d)", line, col);
    /* in the middle of a 2-byte sequence: still the same codepoint */
    sqlo_ed_pos(&E, 1, &line, &col);
    CHECK(line == 1 && col == 1, "mid-sequence byte stays in column 1 (%d:%d)", line, col);

    setd("");
    CHECK(E.nLines == 1 && ed_line_len(&E, 0) == 0, "empty document is one empty line");
    sqlo_ed_pos(&E, 0, &line, &col);
    CHECK(line == 1 && col == 1, "empty document pos 1:1");

    /* the line map is capped rather than overflowing */
    ng_str big; ng_str_init(&big);
    for (int i = 0; i < SQLO_MAX_LINES + 200; i++) ng_str_printf(&big, "L%d\n", i);
    setd(big.s);
    CHECK(E.nLines == SQLO_MAX_LINES, "line map capped: %d", E.nLines);
    CHECK(E.linesTruncated, "truncation reported");
    CHECK(E.nVis == SQLO_MAX_LINES, "visible rows capped too: %d", E.nVis);
    ng_str_free(&big);
}

static void test_caret(void) {
    setd("SELECT a, b FROM t;\nWHERE a = 1;\n");
    E.doc.caret = 0; sqlo_ed_clear_sel(&E);
    sqlo_ed_move(&E, ED_RIGHT, 0, 0);
    CHECK(caret() == 1, "right one byte");
    sqlo_ed_move(&E, ED_LEFT, 0, 0);
    CHECK(caret() == 0, "left back to 0");
    sqlo_ed_move(&E, ED_LEFT, 0, 0);
    CHECK(caret() == 0, "left at the start stays put");
    sqlo_ed_move(&E, ED_DOC_END, 0, 0);
    CHECK(caret() == (int)E.doc.len, "doc end");
    sqlo_ed_move(&E, ED_RIGHT, 0, 0);
    CHECK(caret() == (int)E.doc.len, "right at the end stays put");

    /* word motion skips punctuation then a word */
    E.doc.caret = 7; sqlo_ed_clear_sel(&E);   /* caret on the 'a' of "SELECT a, b FROM" */
    sqlo_ed_move(&E, ED_WORD_RIGHT, 0, 0);
    CHECK(caret() == 8, "word right steps over 'a': %d", caret());
    sqlo_ed_move(&E, ED_WORD_RIGHT, 0, 0);
    CHECK(caret() == 11, "word right over ', ' and lands on 'b' + 1: %d", caret());
    sqlo_ed_move(&E, ED_WORD_LEFT, 0, 0);
    CHECK(caret() == 10, "word left to the start of 'b': %d", caret());

    /* smart home: indentation, then column 0 */
    setd("    SELECT 1;\n");
    E.doc.caret = 12; sqlo_ed_clear_sel(&E);
    sqlo_ed_move(&E, ED_HOME, 0, 0);
    CHECK(caret() == 4, "home lands on the first non-space: %d", caret());
    sqlo_ed_move(&E, ED_HOME, 0, 0);
    CHECK(caret() == 0, "home again lands on column 0: %d", caret());
    sqlo_ed_move(&E, ED_HOME, 0, 0);
    CHECK(caret() == 4, "and back to the indentation: %d", caret());
    sqlo_ed_move(&E, ED_END, 0, 0);
    CHECK(caret() == 13, "end lands on the line end: %d (want 13)", caret());

    /* up/down keep the preferred column, even into a shorter line */
    setd("SELECT 1, 2, 3, 4, 5, 6, 7;\nAB\n    SELECT 9;\n");
    E.doc.caret = 12; sqlo_ed_clear_sel(&E);     /* column 12 of line 0 */
    E.prefX = -1;
    sqlo_ed_move(&E, ED_DOWN, 0, 0);
    CHECK(caret() == ed_line_end(&E, 1), "down into a short line lands at its end: %d", caret());
    sqlo_ed_move(&E, ED_DOWN, 0, 0);
    CHECK(ed_line_of(&E, caret()) == 2, "down again reaches line 2: line %d", ed_line_of(&E, caret()));
    int col2 = caret() - E.lineStart[2];
    CHECK(col2 >= 10, "the preferred column carried through the short line: col %d", col2);
    sqlo_ed_move(&E, ED_UP, 0, 0);
    CHECK(caret() == ed_line_end(&E, 1), "up returns to the short line's end: %d", caret());
    sqlo_ed_move(&E, ED_UP, 0, 0);
    CHECK(caret() == 12, "up again restores the exact column: %d (want 12)", caret());

    /* UTF-8: a step is a whole codepoint */
    setd("a\xC3\xA9""b\xE2\x82\xAC""c");   /* a, e-acute, b, euro, c : 8 bytes */
    CHECK(E.doc.len == 8, "doc is 8 bytes: %d", (int)E.doc.len);
    E.doc.caret = 0;
    for (int i = 0; i < 5; i++) sqlo_ed_move(&E, ED_RIGHT, 0, 0);
    CHECK(caret() == 8, "five codepoints walked: %d", caret());
    E.doc.caret = 8;
    sqlo_ed_move(&E, ED_LEFT, 0, 0);
    CHECK(caret() == 7, "left over the 3-byte euro: %d", caret());
    sqlo_ed_move(&E, ED_LEFT, 0, 0);
    CHECK(caret() == 4, "left back to the start of the euro: %d", caret());
    sqlo_ed_move(&E, ED_LEFT, 0, 0);
    CHECK(caret() == 3, "left past 'b': %d", caret());
    sqlo_ed_move(&E, ED_LEFT, 0, 0);
    CHECK(caret() == 1, "left back to the start of e-acute: %d", caret());
    sqlo_ed_move(&E, ED_LEFT, 0, 0);
    CHECK(caret() == 0, "left to the start: %d", caret());

    /* shift+arrows extend, then collapse */
    setd("SELECT 1;");
    E.doc.caret = 6; sqlo_ed_clear_sel(&E);
    sqlo_ed_move(&E, ED_RIGHT, 1, 0);
    sqlo_ed_move(&E, ED_RIGHT, 1, 0);
    CHECK(anchor() == 6 && caret() == 8, "selection extends to [6,8): %d %d", anchor(), caret());
    CHECK(sqlo_ed_has_sel(&E), "has selection");
    sqlo_ed_move(&E, ED_LEFT, 0, 0);
    CHECK(!sqlo_ed_has_sel(&E), "a plain move collapses the selection");
}

static void test_selection(void) {
    setd("SELECT dbo.Person.Name FROM dbo.Person WHERE dbo.Person.Name = 'abc';");
    /* double click selects the identifier under the caret (byte 11 = 'P') */
    sqlo_ed_double_click(&E, E.gutterW + NG_EDITOR_PAD + (int)ed_x_of_byte(&E, 0, 11), 0);
    CHECK(anchor() == 11 && caret() == 17, "double click selected 'Person': [%d,%d)", anchor(), caret());
    char buf[64];
    int n = sqlo_ed_sel_text(&E, buf, sizeof(buf));
    CHECK(n == 6 && !strcmp(buf, "Person"), "selection text: %d '%s'", n, buf);
    char tiny[4];
    CHECK(sqlo_ed_sel_text(&E, tiny, sizeof(tiny)) == -1, "overflow reported, not truncated silently");

    sqlo_ed_select_all(&E);
    CHECK(anchor() == 0 && caret() == (int)E.doc.len, "select all");
    sqlo_ed_clear_sel(&E);
    CHECK(!sqlo_ed_has_sel(&E), "clear selection");

    /* click at a pixel selects nothing but moves the caret to the nearest byte */
    for (int byte = 0; byte < 20; byte++) {
        float x = ed_x_of_byte(&E, 0, byte);
        sqlo_ed_click(&E, E.gutterW + NG_EDITOR_PAD + (int)x, 0, 0);
        int got = caret();
        CHECK(got >= byte - 1 && got <= byte + 1, "click at x of byte %d landed on %d", byte, got);
    }
    /* clicking past the end of the line lands on the line end */
    sqlo_ed_click(&E, E.gutterW + NG_EDITOR_PAD + 100000, 0, 0);
    CHECK(caret() == ed_line_end(&E, 0), "click far right lands at the line end: %d", caret());
    /* clicking below the last line clamps */
    sqlo_ed_click(&E, E.gutterW + NG_EDITOR_PAD, 100000, 0);
    CHECK(caret() == 0, "a click far below lands on the last visible row at column 0: %d", caret());
    sqlo_ed_click(&E, E.gutterW + NG_EDITOR_PAD + 30, 100000, 0);
    CHECK(caret() > 0 && caret() <= ed_line_end(&E, 0), "far below, still inside the line: %d", caret());
}

static void test_editing(void) {
    setd("SELECT");
    E.doc.caret = 6; sqlo_ed_clear_sel(&E);
    sqlo_ed_insert(&E, " 1", 2);
    CHECK(!strcmp(sqlo_ed_text(&E), "SELECT 1"), "insert: '%s'", sqlo_ed_text(&E));
    sqlo_ed_backspace(&E);
    CHECK(!strcmp(sqlo_ed_text(&E), "SELECT "), "backspace removes the '1': '%s'", sqlo_ed_text(&E));
    sqlo_ed_backspace(&E);
    CHECK(!strcmp(sqlo_ed_text(&E), "SELECT"), "backspace removes the space");
    sqlo_ed_backspace(&E);
    CHECK(!strcmp(sqlo_ed_text(&E), "SELEC"), "backspace again");

    setd("a\xC3\xA9""b");
    E.doc.caret = 3; sqlo_ed_clear_sel(&E);
    sqlo_ed_backspace(&E);
    CHECK(!strcmp(sqlo_ed_text(&E), "ab"), "backspace removes a whole codepoint: '%s'", sqlo_ed_text(&E));

    setd("ab");
    E.doc.caret = 0; sqlo_ed_clear_sel(&E);
    sqlo_ed_delete(&E);
    CHECK(!strcmp(sqlo_ed_text(&E), "b"), "delete forwards");
    sqlo_ed_delete(&E);
    CHECK(!strcmp(sqlo_ed_text(&E), ""), "delete to the end");
    sqlo_ed_delete(&E);
    CHECK(!strcmp(sqlo_ed_text(&E), ""), "delete at the end does nothing");

    /* typing over a selection replaces it */
    setd("SELECT x");
    E.doc.selAnchor = 0; E.doc.caret = 6;
    sqlo_ed_insert(&E, "USE", 3);
    CHECK(!strcmp(sqlo_ed_text(&E), "USE x"), "typing replaces the selection: '%s'", sqlo_ed_text(&E));

    /* newline keeps the indentation, and adds a level after BEGIN */
    setd("    SELECT 1;");
    sqlo_ed_move(&E, ED_END, 0, 0);
    sqlo_ed_newline(&E);
    CHECK(!strcmp(sqlo_ed_text(&E), "    SELECT 1;\n    "), "newline kept the indentation: '%s'", sqlo_ed_text(&E));
    setd("BEGIN");
    E.doc.caret = 5; sqlo_ed_clear_sel(&E);
    sqlo_ed_newline(&E);
    CHECK(!strcmp(sqlo_ed_text(&E), "BEGIN\n    "), "newline after BEGIN indents: '%s'", sqlo_ed_text(&E));
    setd("  begin");
    sqlo_ed_move(&E, ED_END, 0, 0);
    sqlo_ed_newline(&E);
    CHECK(!strcmp(sqlo_ed_text(&E), "  begin\n      "), "lowercase begin counts, indentation kept: '%s'", sqlo_ed_text(&E));
    setd("MyBEGIN;");
    sqlo_ed_move(&E, ED_END, 0, 0);
    sqlo_ed_newline(&E);
    CHECK(!strcmp(sqlo_ed_text(&E), "MyBEGIN;\n"), "a word ending in BEGIN does not indent: '%s'", sqlo_ed_text(&E));
    setd("-- BEGIN");
    sqlo_ed_move(&E, ED_END, 0, 0);
    sqlo_ed_newline(&E);
    CHECK(!strcmp(sqlo_ed_text(&E), "-- BEGIN\n"), "a comment mentioning BEGIN does not indent: '%s'", sqlo_ed_text(&E));
    setd("BEGIN; -- and so on");
    sqlo_ed_move(&E, ED_END, 0, 0);
    sqlo_ed_newline(&E);
    CHECK(!strcmp(sqlo_ed_text(&E), "BEGIN; -- and so on\n    "), "BEGIN; still opens a block: '%s'", sqlo_ed_text(&E));

    /* tab with no selection inserts a tab character */
    setd("x");
    E.doc.caret = 1; sqlo_ed_clear_sel(&E);
    sqlo_ed_tab(&E);
    CHECK(!strcmp(sqlo_ed_text(&E), "x\t"), "tab inserts a tab: '%s'", sqlo_ed_text(&E));

    /* tab with a multi-line selection indents every line, caret included */
    setd("one\ntwo\nthree");
    E.doc.selAnchor = 0; E.doc.caret = E.doc.len;
    sqlo_ed_tab(&E);
    CHECK(!strcmp(sqlo_ed_text(&E), "\tone\n\ttwo\n\tthree"), "block indent: '%s'", sqlo_ed_text(&E));
    CHECK(anchor() == 0 && caret() == (int)E.doc.len, "block indent kept the selection: [%d,%d]", anchor(), caret());
    /* outdenting the same block again restores it exactly */
    sqlo_ed_untab(&E);
    CHECK(!strcmp(sqlo_ed_text(&E), "one\ntwo\nthree"), "block outdent: '%s'", sqlo_ed_text(&E));
    CHECK(caret() == (int)E.doc.len, "caret still at the end after outdent: %d", caret());

    /* outdenting spaces: four spaces (one stop) at a time */
    setd("        x\n");   /* 8 spaces */
    E.doc.caret = 8; E.doc.selAnchor = 9;   /* spans into line 1 -> block */
    sqlo_ed_untab(&E);
    CHECK(!strcmp(sqlo_ed_text(&E), "    x\n"), "outdent removed one stop: '%s'", sqlo_ed_text(&E));

    /* caret remap: a caret inside a line survives the rewrite and stays on the
       same character; a caret at column 0 stays at column 0 */
    setd("aaa\nbbb\nccc");
    E.doc.selAnchor = 0; E.doc.caret = 10;     /* line 2, after two of the three c's */
    sqlo_ed_tab(&E);
    CHECK(caret() == 13, "caret remapped through the indent: %d (want 13)", caret());
    CHECK(!memcmp(sqlo_ed_text(&E) + caret(), "c", 1), "the caret still sits before a 'c'");
    CHECK(!memcmp(sqlo_ed_text(&E) + 10, "\t", 1), "the indent went in front of the line");
    CHECK(!memcmp(sqlo_ed_text(&E) + 11, "c", 1), "and the text follows it");
    setd("aaa\nbbb\nccc");
    E.doc.selAnchor = 0; E.doc.caret = 8;      /* column 0 of the last line */
    sqlo_ed_tab(&E);
    CHECK(caret() == 10, "a column 0 caret stays at column 0: %d (want 10)", caret());
    CHECK(!memcmp(sqlo_ed_text(&E) + caret(), "\t", 1), "and is in front of the new tab");

    /* backspace inside indentation walks to the previous tab stop */
    setd("        x");   /* 8 spaces then x, caret at 8 */
    E.doc.caret = 8; E.doc.selAnchor = 8;
    sqlo_ed_backspace(&E);
    CHECK(caret() == 4 && !strcmp(sqlo_ed_text(&E), "    x"), "backspace to the previous stop: %d '%s'", caret(), sqlo_ed_text(&E));
    sqlo_ed_backspace(&E);
    CHECK(caret() == 0 && !strcmp(sqlo_ed_text(&E), "x"), "again to column 0: %d '%s'", caret(), sqlo_ed_text(&E));
}

static void test_undo(void) {
    setd("");
    sqlo_ed_new_undo_group(&E);
    sqlo_ed_insert(&E, "abc", 3);
    sqlo_ed_insert(&E, "def", 3);
    sqlo_ed_new_undo_group(&E);
    sqlo_ed_insert(&E, "!", 1);
    CHECK(!strcmp(sqlo_ed_text(&E), "abcdef!"), "typed: '%s'", sqlo_ed_text(&E));
    CHECK(sqlo_ed_undo(&E), "undo the last group");
    CHECK(!strcmp(sqlo_ed_text(&E), "abcdef"), "undo restored: '%s'", sqlo_ed_text(&E));
    CHECK(sqlo_ed_undo(&E), "undo the first group");
    CHECK(!strcmp(sqlo_ed_text(&E), ""), "undo to empty: '%s'", sqlo_ed_text(&E));
    CHECK(!sqlo_ed_undo(&E), "nothing left to undo");
    CHECK(sqlo_ed_redo(&E), "redo");
    CHECK(!strcmp(sqlo_ed_text(&E), "abcdef"), "redo restored: '%s'", sqlo_ed_text(&E));
    /* the caret is clamped into the restored text */
    E.doc.caret = 3;
    setd("xyz");
    CHECK(caret() <= (int)E.doc.len, "caret clamped by set_text");

    /* A programmatic replace throws away the log, so it must also close the
       undo group that was open: while a group stayed open the following
       keystrokes never pushed a snapshot and became impossible to undo. */
    setd("hello");
    ng_doc_insert(&E.doc, "!", 1);        /* leaves a group open */
    setd("abc");                            /* drops the log */
    ng_doc_insert(&E.doc, "d", 1);
    CHECK(sqlo_ed_undo(&E), "typing after a replace is undoable");
    CHECK(!strcmp(sqlo_ed_text(&E), "abc"), "undo after replace: '%s'", sqlo_ed_text(&E));

    /* same trap on the way out of an undo */
    setd("one");
    ng_doc_insert(&E.doc, " two", 4);
    CHECK(sqlo_ed_undo(&E), "undid the typing");
    ng_doc_insert(&E.doc, "x", 1);
    CHECK(sqlo_ed_undo(&E), "typing after undo is its own step");
    CHECK(!strcmp(sqlo_ed_text(&E), "one"), "back to 'one': '%s'", sqlo_ed_text(&E));
}

static void test_folds(void) {
    setd("SELECT 1;\nBEGIN\n  SELECT 2;\n  BEGIN\n    SELECT 3;\n  END\nEND\nSELECT 4;\n");
    CHECK(E.nFolds == 2, "two fold regions: %d", E.nFolds);
    if (E.nFolds == 2) {
        /* dat_sql.h emits inner first; both are stored 0-based */
        CHECK(E.foldStart[0] == 3 && E.foldEnd[0] == 5, "inner %d..%d", E.foldStart[0], E.foldEnd[0]);
        CHECK(E.foldStart[1] == 1 && E.foldEnd[1] == 6, "outer %d..%d", E.foldStart[1], E.foldEnd[1]);
    }
    CHECK(E.nVis == E.nLines, "nothing folded yet: %d rows", E.nVis);
    int outer = -1;
    for (int f = 0; f < E.nFolds; f++) if (E.foldStart[f] == 1) outer = f;
    CHECK(outer >= 0, "outer region found");
    sqlo_ed_toggle_fold(&E, outer);
    CHECK(E.nVis == E.nLines - 5, "folding hid 5 rows: %d of %d", E.nVis, E.nLines);
    CHECK(E.visHidden[1] == 5, "the fold row reports the hidden count: %d", E.visHidden[1]);
    /* rows after the fold still map to the right lines */
    int lastRow = E.nVis - 1;
    CHECK(E.visLine[lastRow] == 8, "the final row is still the last line: %d", E.visLine[lastRow]);
    CHECK(E.visLine[2] == 7, "the row after the fold is line 8: %d", E.visLine[2]);
    CHECK(ed_row_of_line(&E, 2) == -1, "a hidden line has no row");
    sqlo_ed_toggle_fold(&E, outer);
    CHECK(E.nVis == E.nLines, "unfolded again: %d", E.nVis);
    sqlo_ed_fold_all(&E, 1);
    CHECK(E.nVis < E.nLines, "fold all shrank the view: %d", E.nVis);
    sqlo_ed_fold_all(&E, 0);
    CHECK(E.nVis == E.nLines, "unfold all");
    /* fold state survives a recalc after an edit elsewhere */
    sqlo_ed_toggle_fold(&E, outer);
    E.doc.caret = E.doc.len;
    ng_doc_insert(&E.doc, " ", 1);
    sqlo_ed_recalc(&E);
    CHECK(E.nVis == E.nLines - 5, "fold survived the edit: %d", E.nVis);
    sqlo_ed_fold_all(&E, 0);
    /* a query with no blocks has no fold markers at all */
    setd("SELECT 1;");
    CHECK(E.nFolds == 0, "no folds in a plain select: %d", E.nFolds);
    CHECK(sqlo_ed_fold_at_row(&E, 0) == -1, "no fold marker on row 0");
}

static void test_scroll(void) {
    char buf[4096]; buf[0] = 0;
    for (int i = 0; i < 40; i++) strcat(buf, "SELECT 1234567890;\n");
    setd(buf);
    E.viewW = 600; E.viewH = 200;
    sqlo_ed_metrics(&E);
    int content = E.nVis * E.lineH;
    sqlo_ed_scroll(&E, 0, 100000);
    CHECK(E.scrollY == content - E.viewH, "scrolled to the bottom: %d of %d", E.scrollY, content);
    sqlo_ed_scroll(&E, 0, -100000);
    CHECK(E.scrollY == 0, "scrolled to the top: %d", E.scrollY);
    sqlo_ed_scroll(&E, 0, -100);
    CHECK(E.scrollY == 0, "cannot scroll above the top");

    /* the caret is brought back into view */
    E.doc.caret = E.doc.len;
    sqlo_ed_ensure_visible(&E);
    int row = ed_row_of_line(&E, ed_line_of(&E, (int)E.doc.caret));
    CHECK(row * E.lineH - E.scrollY >= 0 && row * E.lineH - E.scrollY < E.viewH,
          "caret row visible after ensure: row %d scroll %d", row, E.scrollY);
    E.doc.caret = 0;
    sqlo_ed_ensure_visible(&E);
    CHECK(E.scrollY == 0, "caret at the start scrolls back to the top: %d", E.scrollY);

    /* a long line scrolls horizontally, but not past its end */
    setd("SELECT aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa FROM t;");
    E.viewW = 300; E.viewH = 200;
    sqlo_ed_scroll(&E, 100000, 0);
    int lw = ed_line_width(&E, 0);
    int maxScroll = lw - (E.viewW - E.gutterW - NG_EDITOR_PAD * 2);
    CHECK(E.scrollX == ng_max(maxScroll, 0), "horizontal scroll clamped: %d of %d", E.scrollX, maxScroll);
    sqlo_ed_scroll(&E, -100000, 0);
    CHECK(E.scrollX == 0, "scrolled back left");
}

/* The horizontal extent of the document, and the span a scrolled line is drawn
   over. The budget is measured from the scrolled origin, not the unscrolled
   one, so the tail of a long line exists on screen.
   Both paint and the horizontal
   bar are built from the two helpers below, so they are worth naming. */
static void test_hspan(void) {
    const char* one = "SELECT @p1 = ColumnName, @p2 = AnotherColumnName, @p3 = YetMoreColumnsHere FROM dbo.SomeTable WHERE x = 1;";
    char buf[2048]; buf[0] = 0;
    for (int i = 0; i < 6; i++) { strcat(buf, one); strcat(buf, "\n"); }
    setd(buf);
    E.viewW = 420; E.viewH = 200;
    sqlo_ed_metrics(&E);

    int view = sqlo_ed_text_w(&E);
    CHECK(view == (int)E.viewW - E.gutterW - 2 * NG_EDITOR_PAD,
          "the text column is the view without the gutter: %d", view);
    int wide = ed_line_width(&E, 0);
    CHECK(sqlo_ed_content_w(&E) == wide, "the content width is the widest line: %d vs %d",
          sqlo_ed_content_w(&E), wide);
    CHECK(wide > view, "the line is wider than the view: %d > %d", wide, view);
    int hmax = sqlo_ed_hmax(&E);
    CHECK(hmax == wide - view, "the scrollable distance: %d, expected %d", hmax, wide - view);

    /* at full scroll the whole rest of the line must fit in what is left of the
       view: start at the first byte inside, spend the width to the right edge */
    sqlo_ed_scroll(&E, 100000, 0);
    CHECK(E.scrollX == hmax, "clamped to the end of the line: %d of %d", E.scrollX, hmax);
    int fb = ed_byte_at_x(&E, 0, (float)E.scrollX);
    int lend = ed_line_end(&E, 0);
    float ox = ed_x_of_byte(&E, 0, fb) - (float)E.scrollX;
    CHECK(fb >= E.lineStart[0] && fb <= lend, "the first visible byte lies in the line");
    /* A glyph that straddles the left edge is drawn and cut by the scissor, which
       is what a scrolled line looks like in every editor; the byte chosen is the
       one under the edge, so its own left side sits a little before it. */
    CHECK(ox > -12.0f && ox < 2.0f, "it begins at the left edge of the view: %g", (double)ox);
    int budget = (int)((float)E.viewW - E.gutterW - 2 * NG_EDITOR_PAD - ox);
    float rest = ng_text_advance(E.txt, NG_FONT_MONO, E.em, E.doc.s + fb, lend - fb);
    CHECK(rest <= (float)budget + 1.0f,
          "everything from there to the end of the line fits: %g in %d px", (double)rest, budget);

    /* A tab sets its stop from the start of the line, not from wherever the view
       happens to be, so a line containing one is drawn from its first byte even
       when it is scrolled right. The width the line reports is the width a tab
       counted from the left margin gives it. */
    setd("SELECT\taaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa;");
    E.viewW = 300; sqlo_ed_metrics(&E);
    sqlo_ed_scroll(&E, 100, 0);
    CHECK(E.scrollX > 0, "a tabbed line still scrolls: %d", E.scrollX);
    float xBefore = ed_x_of_byte(&E, 0, 6);      /* the pen after "SELECT" */
    float xAfter  = ed_x_of_byte(&E, 0, 7);      /* and after the tab */
    CHECK(xAfter > xBefore, "the tab moves the pen along: %g -> %g", (double)xBefore, (double)xAfter);
    CHECK(ed_line_width(&E, 0) > (int)xAfter, "the rest of the line follows the tab stop");

    setd("SELECT 1;");
    E.viewW = 900; sqlo_ed_metrics(&E);
    CHECK(sqlo_ed_hmax(&E) == 0, "a short document has no horizontal scroll");
    sqlo_ed_scroll(&E, 50, 0);
    CHECK(E.scrollX == 0, "and does not scroll");
}

static void test_find_and_brackets(void) {
    setd("SELECT Name FROM dbo.Person WHERE Name = 'Name';\nSELECT Name;");
    int a, b;
    CHECK(sqlo_ed_find(&E, "name", 0, &a, &b, 0), "case-insensitive search");
    CHECK(a == 7 && b == 11, "first hit [%d,%d)", a, b);
    CHECK(sqlo_ed_find(&E, "name", 8, &a, &b, 0) && a == 34, "next hit is the column name: %d", a);
    CHECK(sqlo_ed_find(&E, "name", 36, &a, &b, 0) && a == 42, "hit inside the string literal: %d", a);
    CHECK(sqlo_ed_find(&E, "name", 43, &a, &b, 0) && a == 56, "hit in the second batch: %d", a);
    CHECK(!sqlo_ed_find(&E, "name", 57, &a, &b, 0), "no hit past the last match");
    CHECK(sqlo_ed_find(&E, "Name", 0, &a, &b, 1) && a == 7, "case-sensitive hit");
    CHECK(!sqlo_ed_find(&E, "NAME", 0, &a, &b, 1), "case-sensitive rejects a different case");
    CHECK(sqlo_ed_find(&E, "select", 0, &a, &b, 0) && a == 0, "searches from the very start");
    CHECK(sqlo_ed_find(&E, ";\nSELECT", 0, &a, &b, 0) && a == 47, "searches across the newline: %d", a);
    CHECK(!sqlo_ed_find(&E, "nosuchthing", 0, &a, &b, 0), "missing needle");
    CHECK(!sqlo_ed_find(&E, "", 0, &a, &b, 0), "empty needle");

    setd("SELECT (a + (b * c)) FROM t; -- (comment)\nWHERE x = '(', y = (1);");
    int openAt = 7;                        /* the outer '(' */
    int match = sqlo_ed_match_bracket(&E, openAt);
    CHECK(match == 19, "outer parens match: %d (want 19)", match);
    match = sqlo_ed_match_bracket(&E, 19);
    CHECK(match == openAt, "and the other way round: %d", match);
    match = sqlo_ed_match_bracket(&E, 12);  /* inner '(' */
    CHECK(match == 18, "inner parens match: %d", match);
    match = sqlo_ed_match_bracket(&E, 18);
    CHECK(match == 12, "inner parens match backwards: %d", match);
    /* a caret just past a bracket still matches (SSMS behaviour) */
    match = sqlo_ed_match_bracket(&E, 20);
    CHECK(match == openAt, "caret after ')' highlights the pair: %d", match);
    /* a bracket in a comment or a string is not a bracket */
    CHECK(sqlo_ed_match_bracket(&E, 35) == -1, "paren in a comment ignored");
    setd("SELECT '(' ;");
    CHECK(sqlo_ed_match_bracket(&E, 8) == -1, "paren in a string ignored");
    setd("SELECT (a;");
    CHECK(sqlo_ed_match_bracket(&E, 7) == -1, "unbalanced paren has no match");
    setd("SELECT 1;");
    CHECK(sqlo_ed_match_bracket(&E, 0) == -1, "no brackets at all");
}

/* jumping to a line the messages pane named */
static void test_goto_and_error_line(void) {
    sqlo_ed_set_text(&E, "SELECT 1\nFROM alpha\nWHERE beta = 2\nGROUP BY beta\n");
    sqlo_ed_recalc(&E);
    sqlo_ed_goto_line(&E, 2);
    checks++; if (ed_line_of(&E, (int)E.doc.caret) != 2) fails++;
    checks++; if (E.doc.caret != (size_t)E.lineStart[2]) fails++;    /* its first byte */
    checks++; if (sqlo_ed_has_sel(&E)) fails++;                      /* jumping is not selecting */

    sqlo_ed_goto_line(&E, 999);        /* clamped, not crashed */
    checks++; if (ed_line_of(&E, (int)E.doc.caret) != E.nLines - 1) fails++;
    sqlo_ed_goto_line(&E, -5);
    checks++; if (E.doc.caret != 0) fails++;

    E.doc.caret = 0; E.doc.selAnchor = 20;                           /* a selection is dropped */
    sqlo_ed_goto_line(&E, 1);
    checks++; if (sqlo_ed_has_sel(&E)) fails++;
    checks++; if (ed_line_of(&E, (int)E.doc.caret) != 1) fails++;

    /* the marker the gutter shows: set by the run, cleared by another script */
    checks++; if (E.errLine != -1) fails++;
    sqlo_ed_set_error_line(&E, 3);
    checks++; if (E.errLine != 3) fails++;
    sqlo_ed_set_error_line(&E, -1);
    checks++; if (E.errLine != -1) fails++;
    sqlo_ed_set_error_line(&E, 1);
    sqlo_ed_set_text(&E, "DECLARE @x int");
    checks++; if (E.errLine != -1) fails++;        /* a different script, its own errors */
}

/* The linter diagnostics the editor stores on every dirty recalc (dat_lint.h):
   the store holds what the linter found, bounded by NG_LINT_MAXDIAG, and an edit
   that introduces or removes a problem updates it on the next recalc. Rendering
   is a follow-up task, so what is checked here is the store, not the underline. */
static void test_lint_store(void) {
    /* an unterminated string: the diagnostic is stored with the linter's own
       1-based line/col (line 3, the quote at its 13th codepoint) */
    setd("SELECT 1\nFROM Person\nWHERE bio = 'oops");
    CHECK(E.nDiags == 1, "one diagnostic stored: %d", E.nDiags);
    if (E.nDiags == 1) {
        CHECK(E.diags[0].rule == DAT_LIT_UNTERM_STRING, "rule is the unterminated string: %d", E.diags[0].rule);
        CHECK(E.diags[0].sev == DAT_LINT_ERROR, "severity is error: %d", E.diags[0].sev);
        CHECK(E.diags[0].start.line == 3, "reported on line 3: %d", E.diags[0].start.line);
        CHECK(E.diags[0].start.col == 13, "column 13 on that line: %d", E.diags[0].start.col);
        CHECK(E.diags[0].range.b == (int)E.doc.len, "the span runs to the document end: %d != %zu",
              E.diags[0].range.b, E.doc.len);
    }

    /* unbalanced parens: the same path, a different rule */
    setd("SELECT (1");
    CHECK(E.nDiags == 1, "an unclosed paren is stored: %d", E.nDiags);
    if (E.nDiags == 1) {
        CHECK(E.diags[0].rule == DAT_PAREN_UNCLOSED, "rule: %d", E.diags[0].rule);
        CHECK(E.diags[0].start.line == 1 && E.diags[0].start.col == 8, "the '(' sits at 1:8: %d:%d",
              E.diags[0].start.line, E.diags[0].start.col);
    }

    /* a clean document - across a batch separator, comments and all - stores nothing */
    setd("SELECT a, b FROM Person WHERE x = 1;\nSELECT 2; -- still fine\n");
    CHECK(E.nDiags == 0, "a clean document stores no diagnostics: %d", E.nDiags);

    /* an edit that introduces the error updates the store on the next recalc,
       and the edit that removes it clears it again */
    setd("SELECT 1;");
    CHECK(E.nDiags == 0, "clean to start with: %d", E.nDiags);
    E.doc.caret = E.doc.len; E.doc.selAnchor = E.doc.len;
    sqlo_ed_insert(&E, "'", 1);            /* typing an opening quote */
    sqlo_ed_recalc(&E);
    CHECK(E.nDiags == 1 && E.diags[0].rule == DAT_LIT_UNTERM_STRING,
          "typing a quote breaks the document: %d", E.nDiags);
    sqlo_ed_backspace(&E);                 /* and deleting it heals it */
    sqlo_ed_recalc(&E);
    CHECK(E.nDiags == 0, "deleting the quote clears the store: %d", E.nDiags);

    /* the store is bounded: a document with more problems than the cap stores
       the cap's worth and no more - no overflow, no crash */
    ng_str big; ng_str_init(&big);
    for (int i = 0; i < NG_LINT_MAXDIAG + 16; i++) ng_str_printf(&big, "SELECT 1);\n");
    setd(big.s);
    CHECK(E.nDiags == NG_LINT_MAXDIAG, "the store clamps at the cap: %d", E.nDiags);
    if (E.nDiags == NG_LINT_MAXDIAG)
        CHECK(E.diags[NG_LINT_MAXDIAG - 1].rule == DAT_PAREN_STRAY,
              "the cap-th stored diagnostic is a stray paren: %d", E.diags[NG_LINT_MAXDIAG - 1].rule);
    ng_str_free(&big);

    /* the catalog seam: NULL (the v1 default) runs the lexical rules alone; a
       loaded scope handed over makes the schema rules speak, and clearing it
       silences them again */
    static dat_obj* personK[1], * rootK[1];
    dat_obj* person = calloc(1, sizeof *person);
    dat_obj* tables = calloc(1, sizeof *tables);
    dat_obj* root   = calloc(1, sizeof *root);
    if (!person || !tables || !root) { CHECK(0, "out of memory"); return; }
    person->kind = OK_TABLE;  snprintf(person->name, sizeof person->name, "Person");
    tables->kind = OK_TABLES; snprintf(tables->name, sizeof tables->name, "Tables");
    root->kind   = OK_DATABASE; snprintf(root->name, sizeof root->name, "db");
    personK[0] = person;  tables->child = personK; tables->nchild = tables->capChild = 1;
    rootK[0] = tables;    root->child = rootK;    root->nchild = root->capChild = 1;
    tables->loaded = root->loaded = 1;   /* the app's promise, as dat_lint reads it */

    setd("SELECT * FROM Ghost");
    CHECK(E.nDiags == 0, "no catalog, the lexical rules alone have nothing to say about Ghost: %d", E.nDiags);

    sqlo_ed_set_catalog(&E, root);        /* the app hands the tree over */
    sqlo_ed_recalc(&E);
    CHECK(E.nDiags == 1, "the loaded scope condemns Ghost: %d", E.nDiags);
    if (E.nDiags == 1) CHECK(E.diags[0].rule == DAT_CAT_UNKNOWN_TABLE, "rule: %d", E.diags[0].rule);

    setd("SELECT * FROM Person");        /* a table the scope knows stays quiet */
    CHECK(E.nDiags == 0, "Person is known to the scope: %d", E.nDiags);

    sqlo_ed_set_catalog(&E, NULL);       /* clearing the tree silences the schema rules */
    setd("SELECT * FROM Ghost");
    CHECK(E.nDiags == 0, "cleared: Ghost is no one's business again: %d", E.nDiags);

    free(person); free(tables); free(root);
}

/* The squiggle's geometry - the mapping the paint path walks: a diagnostic's
   byte range onto the lines it touches, as (line, x0, x1) segments in each
   line's own text pixels. Which lines, how many segments, and that an empty or
   inverted range marks nothing; the pixels themselves are the text engine's,
   checked here through ed_x_of_byte's own walk. */
static void test_lint_geometry(void) {
    int  lines[16];
    float x0[16], x1[16];

    /* one line's worth: the unterminated string of line 3, running to end of doc */
    setd("SELECT 1\nFROM Person\nWHERE bio = 'oops");
    CHECK(E.nDiags == 1, "one diagnostic: %d", E.nDiags);
    int n = sqlo_ed_diag_spans(&E, &E.diags[0], lines, x0, x1, 16);
    CHECK(n == 1, "the span lives on one line: %d", n);
    if (n == 1) {
        CHECK(lines[0] == 2, "the segment is the diagnostic's line, 0-based: %d", lines[0]);
        CHECK(x0[0] > 0, "the squiggle starts at the quote, not the line's start: %f", (double)x0[0]);
        CHECK(x1[0] > x0[0], "and runs past it: %f !> %f", (double)x1[0], (double)x0[0]);
        CHECK(fabs((double)(x1[0] - ed_x_of_byte(&E, 2, (int)E.doc.len))) < 0.01,
              "the segment ends at the line's last glyph: %f", (double)x1[0]);
        CHECK(ed_row_of_line(&E, lines[0]) == 2, "the line is its own visible row here");
    }

    /* a range crossing lines: one segment per line it touches, fully covered
       lines starting at their first glyph and running the line's width */
    setd("SELECT 'oops\nFROM t\nWHERE x = 1;\n");
    CHECK(E.nDiags == 1, "the multi-line literal is one diagnostic");
    n = sqlo_ed_diag_spans(&E, &E.diags[0], lines, x0, x1, 16);
    CHECK(n == 3, "three lines touched, three segments: %d", n);
    if (n == 3) {
        CHECK(lines[0] == 0 && lines[1] == 1 && lines[2] == 2,
              "segments in document order: %d %d %d", lines[0], lines[1], lines[2]);
        CHECK(x0[0] > 0, "the first segment starts mid-line, at the quote");
        CHECK(x0[1] == 0 && x0[2] == 0, "fully covered lines start at their first glyph");
        CHECK(x1[1] > 0 && x1[2] > 0, "and run their width");
        /* the trailing newline opens an empty line 3; the range ends on line 2's
           newline, so that empty line gets no squiggle */
        CHECK(ed_line_len(&E, 3) == 0, "line 3 is the empty line the newline opened");
    }

    /* empty and inverted ranges, and a zero cap: nothing written, nothing drawn */
    dat_diag d; memset(&d, 0, sizeof d);
    d.range.a = d.range.b = 5;
    CHECK(sqlo_ed_diag_spans(&E, &d, lines, x0, x1, 16) == 0, "an empty range is a no-op");
    d.range.a = 9; d.range.b = 4;
    CHECK(sqlo_ed_diag_spans(&E, &d, lines, x0, x1, 16) == 0, "an inverted range is a no-op");
    CHECK(sqlo_ed_diag_spans(&E, &E.diags[0], NULL, NULL, NULL, 0) == 0, "a zero cap writes nothing");

    /* a clean document stores nothing, so the paint path's diagnostic loop is a
       no-op over it: no diagnostics, no spans, no squiggle */
    setd("SELECT a, b FROM Person WHERE x = 1;\n");
    CHECK(E.nDiags == 0, "a clean document stores no diagnostics: %d", E.nDiags);
    CHECK(sqlo_ed_diag_spans(&E, &E.diags[0], lines, x0, x1, 16) == 0,
          "and no segment is mapped for one\n");

    /* the cap holds: a range touching more lines than the cap keeps the first
       cap's worth of segments and no more. The literal opens on line 1 (0-based)
       - line 0 is the clean "SELECT 1" - so the touched lines are 1..12 and the
       cap of 4 keeps 1, 2, 3, 4 */
    setd("SELECT 1\n'oops\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12\n");
    CHECK(E.nDiags == 1, "the literal spans the document");
    if (E.nDiags == 1) CHECK(E.diags[0].range.a == 9, "the range starts at the quote, byte 9: %d", E.diags[0].range.a);
    n = sqlo_ed_diag_spans(&E, &E.diags[0], lines, x0, x1, 4);
    CHECK(n == 4, "the cap truncates the segments: %d", n);
    if (n == 4) CHECK(lines[0] == 1 && lines[3] == 4,
                      "the kept segments are the first ones, from the literal's line: %d %d", lines[0], lines[3]);
}

int main(void) {
    const ng_res* ui = ng_res_font_ui();
    const ng_res* mono = ng_res_font_mono();
    if (!ui || !mono) { printf("resources: %s\n", ng_res_error()); return 1; }
    if (ng_text_init(&T, NULL, 1.0f, ui->data, mono->data)) { printf("text init failed\n"); return 1; }
    sqlo_ed_init(&E, &T, NG_DIALECT_TSQL);
    test_lines();
    test_caret();
    test_selection();
    test_editing();
    test_undo();
    test_folds();
    test_scroll();
    test_hspan();
    test_goto_and_error_line();
    test_find_and_brackets();
    test_lint_store();
    test_lint_geometry();
    sqlo_ed_free(&E);
    ng_text_free(&T);
    ng_res_release();   /* the inflated fonts are ours until here */
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
