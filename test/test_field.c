/* SQLon - tests for the one line of text a dialog box holds.

   Every one of these started as something a person could do on screen and could
   not in the box: Left in the server box moved nothing; Backspace on a wrong
   database file name never emptied it; a click near the left edge of an over-long
   path jumped the caret to characters not on screen. A screenshot of any of those
   looks exactly like a box that works - which is why they are asserted here as
   state rather than admired as pixels. */
/* this suite defines the library gate itself and links no libui.a:
   the archive is for the app, the test carries its own copy */
#define UI_FIELD_IMPL

#include <stdio.h>
#include <string.h>

#include "ui_field.h"

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static ui_field f_set(const char* v) {
    ui_field f;
    ui_field_init(&f);
    ui_field_set(&f, v);
    return f;
}
static int is_utf8(const char* s) {
    /* not a grammar lesson - the question is whether a deletion left half of a
       character behind, which is what a byte-wise Backspace does */
    size_t i = 0, n = strlen(s);
    while (i < n) {
        int len = ng_u8_len((unsigned char)s[i]);
        if (len <= 0 || i + (size_t)len > n) return 0;
        for (int k = 1; k < len; k++)
            if (((unsigned char)s[i + k] & 0xC0) != 0x80) return 0;
        i += (size_t)len;
    }
    return 1;
}

/* ------------------------------------------------------- the old arithmetic -- */
static void test_u8_convention(void) {
    /* The bug both dialogs shared: asking ng_u8_prev for the codepoint before
       the caret by handing it the caret's own offset. For ASCII that answers
       "here", so Left moved nothing and Backspace deleted nothing. */
    const char* s = "abc";
    CHECK(ng_u8_prev(s, 3) == 3, "ng_u8_prev at a boundary is expected to stay: got %d",
          (int)ng_u8_prev(s, 3));
    CHECK(ng_u8_step_back(s, 3) == 2, "step_back from the end of \"abc\" should land on c: %d",
          (int)ng_u8_step_back(s, 3));
    CHECK(ng_u8_next(s, 3, 2) == 3, "step forward off the end should clamp");

    /* and inside a character: the accent is two bytes, and the only honest answer
       to "where does the character before this one begin" is its first byte */
    const char* cafe = "caf\xc3\xa9";
    CHECK(strlen(cafe) == 5, "\"caf\xc3\xa9\" is five bytes, got %d", (int)strlen(cafe));
    CHECK(ng_u8_step_back(cafe, 5) == 3, "the accent is one codepoint, not two steps");
    CHECK(ng_u8_step_back(cafe, 3) == 2, "step_back inside a codepoint backs off it");
    CHECK(is_utf8(cafe), "the fixture itself is UTF-8");
}

/* ---------------------------------------------------------------- motion ---- */
static void test_motion(void) {
    ui_field f = f_set("conndb/one.db");
    CHECK(f.caret == 13, "a value set from outside ends with the caret at its end");
    ui_field_left(&f, 0);
    CHECK(f.caret == 12, "Left moved the caret nowhere: %d", f.caret);
    ui_field_left(&f, 0);
    CHECK(f.caret == 11 && f.a0 < 0, "Left twice, no selection");
    ui_field_right(&f, 1);
    CHECK(f.caret == 12 && f.a0 == 11, "Shift+Right should extend from where the caret was");
    ui_field_home(&f, 0);
    CHECK(f.caret == 0 && f.a0 < 0, "Home");
    ui_field_end(&f, 0);
    CHECK(f.caret == 13, "End");

    /* at the ends, the arrows stop rather than wrap or wander */
    ui_field_home(&f, 0);
    ui_field_left(&f, 0);
    CHECK(f.caret == 0, "Left at the start stays at the start");
    ui_field_end(&f, 0);
    ui_field_right(&f, 0);
    CHECK(f.caret == 13, "Right at the end stays at the end");

    /* the accent again: one press of Left crosses the whole character */
    ui_field c = f_set("caf\xc3\xa9");
    ui_field_left(&c, 0);
    CHECK(c.caret == 3, "Left should land on the accent's first byte, not its second: %d", c.caret);
    CHECK(is_utf8(c.v), "moving must not cut a character");
}

/* ------------------------------------------------------------- deleting ---- */
static void test_delete(void) {
    ui_field f = f_set("conndb/one.db");
    ui_field_backspace(&f);
    CHECK(strcmp(f.v, "conndb/one.d") == 0, "Backspace at the end: \"%s\"", f.v);
    ui_field_move(&f, 6, 0);                /* the caret sits after the 'b' */
    ui_field_backspace(&f);
    CHECK(strcmp(f.v, "connd/one.d") == 0, "Backspace takes the character before the caret: \"%s\"", f.v);

    ui_field g = f_set("conndb/one.db");
    ui_field_move(&g, 6, 0);
    ui_field_del(&g);
    CHECK(strcmp(g.v, "conndbone.db") == 0, "Delete takes the character after the caret: \"%s\"", g.v);

    /* a whole accent in one press, and no orphaned lead byte left behind */
    ui_field c = f_set("caf\xc3\xa9/one.db");
    ui_field_move(&c, 5, 0);                /* just after the accent */
    ui_field_backspace(&c);
    CHECK(strcmp(c.v, "caf/one.db") == 0, "Backspace over an accent: \"%s\"", c.v);
    CHECK(is_utf8(c.v), "Backspace left half a character: \"%s\"", c.v);

    ui_field d = f_set("caf\xc3\xa9/one.db");
    ui_field_move(&d, 3, 0);
    ui_field_del(&d);
    CHECK(is_utf8(d.v), "Delete left half a character: \"%s\"", d.v);
    CHECK(strcmp(d.v, "caf/one.db") == 0, "Delete over an accent: \"%s\"", d.v);

    /* at the start Backspace does nothing, and at the end Delete does nothing -
       neither one erases the box or eats the next character */
    ui_field e = f_set("abc");
    ui_field_home(&e, 0);
    ui_field_backspace(&e);
    CHECK(strcmp(e.v, "abc") == 0 && e.caret == 0, "Backspace at the start");
    ui_field_end(&e, 0);
    ui_field_del(&e);
    CHECK(strcmp(e.v, "abc") == 0, "Delete at the end");
}

/* ----------------------------------------------------------------- words ---- */
static void test_words(void) {
    ui_field f = f_set("C:\\Users\\no one\\orders.sql");
    int seen[12], n = 0;
    while (f.caret && n < 12) { seen[n++] = f.caret; ui_field_word_left(&f, 0); }
    seen[n++] = f.caret;
    CHECK(f.caret == 0, "Ctrl+Left repeated reaches the start");
    CHECK(n >= 3 && seen[1] == 23, "the first Ctrl+Left crosses \"sql\": %d", seen[1]);
    CHECK(n >= 4 && seen[2] == 16, "the next crosses \"orders\": %d", seen[2]);
    CHECK(n >= 5 && seen[3] == 12, "and the next the space: %d", seen[3]);
    CHECK(n >= 6 && seen[4] == 9, "then \"one\": %d", seen[4]);

    ui_field g = f_set("conndb/one.db");
    ui_field_kill_word_back(&g);
    CHECK(strcmp(g.v, "conndb/one.") == 0, "Ctrl+Backspace takes one word: \"%s\"", g.v);
    ui_field_move(&g, 0, 0);
    ui_field_kill_word_fwd(&g);
    CHECK(strcmp(g.v, "/one.") == 0, "Ctrl+Delete takes one word forward: \"%s\"", g.v);

    /* the word rule is the editor's rule: an underscore belongs to the name */
    ui_field h = f_set("dbo.orders_view");
    ui_field_move(&h, 15, 0);
    ui_field_kill_word_back(&h);
    CHECK(strcmp(h.v, "dbo.") == 0, "an underscore belongs to the name: \"%s\"", h.v);
}

/* ------------------------------------------------------------ selection ---- */
static void test_selection(void) {
    ui_field f = f_set("orders.sql");
    ui_field_select_all(&f);
    int a, b;
    CHECK(ui_field_range(&f, &a, &b) && a == 0 && b == 10, "Ctrl+A spans the value");
    char sel[64];
    CHECK(ui_field_sel_text(&f, sel, sizeof sel) && strcmp(sel, "orders.sql") == 0,
          "the selection reads back: \"%s\"", sel);
    ui_field_move(&f, 3, 1);                 /* extending an existing selection keeps
                                                  its far end and moves the other */
    CHECK(f.a0 == 0 && f.caret == 3, "extending a selection keeps the anchor: %d..%d", f.a0, f.caret);

    ui_field k = f_set("orders.sql");
    ui_field_move(&k, 3, 1);                 /* a bare caret plus Shift starts one, from
                                                  where the caret was */
    CHECK(k.a0 == 10 && k.caret == 3, "the first Shift+arrow anchors at the caret: %d..%d", k.a0, k.caret);

    /* Ctrl+A on an empty box, then type: the second character must not kill the
       first. This was a real bug - the anchor sat at 0 with nothing selected. */
    ui_field e = f_set("");
    ui_field_select_all(&e);
    ui_field_insert(&e, 'a');
    ui_field_insert(&e, 'b');
    CHECK(strcmp(e.v, "ab") == 0, "typing after select-all on an empty box: \"%s\"", e.v);
    CHECK(e.a0 < 0, "typing ends the selection");

    /* a selection is deleted whole by either delete key */
    ui_field s = f_set("conndb/one.db");
    ui_field_move(&s, 6, 0);
    ui_field_move(&s, 13, 1);
    ui_field_del(&s);
    CHECK(strcmp(s.v, "conndb") == 0 && s.caret == 6, "Delete replaces the selection: \"%s\"", s.v);
}

/* --------------------------------------------------------------- the value -- */
static void test_value(void) {
    /* a path longer than the box is longer than the buffer too: what does not fit
       is left out whole, never half a character */
    char wide[UI_FIELD_MAX + 40];
    memset(wide, 'a', sizeof wide - 1);
    wide[sizeof wide - 1] = 0;
    ui_field f = f_set(wide);
    CHECK(strlen(f.v) == UI_FIELD_MAX - 1, "a too-long value fills the box: %d", (int)strlen(f.v));

    char acc[UI_FIELD_MAX + 40];
    int i = 0;
    while (i < UI_FIELD_MAX - 3) { memcpy(acc + i, "\xc3\xa9", 2); i += 2; }
    acc[i] = 0;
    ui_field g = f_set(acc);
    CHECK(is_utf8(g.v), "an accent split by the buffer limit leaves a lead byte behind: \"%s\"", g.v);

    /* pasting or filling in a value that has a line in it: the box keeps one line */
    ui_field p = f_set("");
    ui_field_insert_text(&p, "one\ntwo");
    CHECK(strcmp(p.v, "one") == 0, "a newline ends the value rather than starting a second line: \"%s\"", p.v);
    ui_field q = f_set("");
    ui_field_insert_text(&q, "a\tb");
    CHECK(strcmp(q.v, "a") == 0, "a tab does the same: \"%s\"", q.v);

    /* the caret never ends up inside a character, however it was told to move */
    ui_field c = f_set("caf\xc3\xa9");
    ui_field_move(&c, 4, 0);                 /* 4 is the accent's second byte */
    CHECK(c.caret == 3, "an offset inside a codepoint is put back on its start: %d", c.caret);
    ui_field_move(&c, 9999, 0);
    CHECK(c.caret == 5, "an offset past the end is clamped: %d", c.caret);
    ui_field_move(&c, -5, 0);
    CHECK(c.caret == 0, "an offset before the start is clamped: %d", c.caret);
}

/* ---------------------------------------------------------------- double ---- */
static void test_word_select(void) {
    ui_field f = f_set("conndb/one.db");
    ui_field_move(&f, 2, 0);
    ui_field_word_select(&f);
    CHECK(f.a0 == 0 && f.caret == 6, "a double click selects the name under it: %d..%d", f.a0, f.caret);
    ui_field g = f_set("conndb/one.db");
    ui_field_move(&g, 6, 0);                 /* the separator itself */
    ui_field_word_select(&g);
    CHECK(g.a0 == 6 && g.caret == 7, "on a separator, one separator: %d..%d", g.a0, g.caret);
    ui_field h = f_set("orders.sql");
    ui_field_end(&h, 0);
    ui_field_word_select(&h);
    CHECK(h.a0 == 7 && h.caret == 10, "at the end, the word before it: %d..%d", h.a0, h.caret);
}

int main(void) {
    test_u8_convention();
    test_motion();
    test_delete();
    test_words();
    test_selection();
    test_value();
    test_word_select();
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
