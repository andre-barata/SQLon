/* SQLon - tests for the shared one-line text box skin (libs/ui/ui_fieldui.h):
   the view invariants, the x-to-caret hit mapping and the key handling, measured
   with the real font metrics (baked on the CPU, gpu == NULL, the way test_text.c
   does it). The suite defines the UI_FIELDUI_IMPL gate itself and links no
   libui.a - the same rule test_field.c follows for the model underneath. */
#define _POSIX_C_SOURCE 200809L
#define UI_FIELD_IMPL
#define UI_FIELDUI_IMPL
#define NG_RES_IMPL
#define NG_TEXT_IMPL

#include <stdio.h>
#include <string.h>

#include "ng_common.h"
#include "ng_config.h"
#include "ng_res.h"
#include "ng_text.h"
#include "ui_fieldui.h"
#include "ui_keycodes.h"

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static ng_text T;
static char copied[UI_FIELD_MAX];

static void clip_copy(const char* text) { snprintf(copied, sizeof copied, "%s", text); }
static char* clip_paste(void) { return NULL; }
static const ui_fieldui_clip clip = { clip_copy, clip_paste };

/* a box the layout has already placed, as the Connect form's boxes are */
static ui_field box(const char* v, int masked) {
    ui_field f;
    ui_fieldui_init(&f, "label", v, masked);
    f.x = 100; f.y = 50; f.w = 160; f.h = 26;
    return f;
}

static void test_init(void) {
    ui_field f = box("server", 0);
    CHECK(strcmp(f.v, "server") == 0, "init keeps the value: %s", f.v);
    CHECK(strcmp(f.lab, "label") == 0, "init keeps the label: %s", f.lab);
    CHECK(f.face == NG_FONT_UI && f.em == NG_UI_FONT_SIZE, "init measures in the UI face");
    CHECK(f.caret == (int)strlen(f.v) && f.a0 == -1, "init puts the caret at the end");
}

static void test_view(void) {
    /* a path longer than the box: the caret at the end scrolls the view along,
       and the cut lands on a codepoint start with the caret still inside */
    char longv[UI_FIELD_MAX];
    snprintf(longv, sizeof longv, "/very/long/path/that/does/not/fit/in/the/box/%03d", 42);
    ui_field f = box(longv, 0);
    ui_fieldui_view(&T, &f);
    CHECK(f.viewKnown, "view is computed");
    CHECK(f.view > 0, "a long value scrolls: view %d", f.view);
    int caret = ui_fieldui_caret_x(&T, &f) - f.view;
    CHECK(caret >= f.x + 8 && caret <= f.x + f.w - 8, "caret stays inside the box: %d", caret);
    /* the cut is on a codepoint: measuring from viewStart reproduces the view */
    CHECK(ui_fieldui_prefix_x(&T, &f, f.viewStart) - 8 == f.view + f.x,
          "viewStart measures back to the view: %d vs %d",
          ui_fieldui_prefix_x(&T, &f, f.viewStart), f.view + f.x + 8);
    /* the old bug: a value set from outside keeps its view until something moves */
    ui_field g = box("short", 0);
    ui_fieldui_view(&T, &g);
    CHECK(g.view == 0 && g.viewStart == 0, "a short value does not scroll");
}

static void test_hit(void) {
    ui_field f = box("abcdefghij", 0);
    ui_fieldui_view(&T, &f);
    /* click where 'd' is drawn: the caret lands on 'd', not near it */
    int xd = ui_fieldui_prefix_x(&T, &f, 3);
    ui_fieldui_hit(&T, &f, xd);
    CHECK(f.caret == 3, "hit at 'd' puts the caret on byte 3: %d", f.caret);
    ui_fieldui_hit(&T, &f, f.x + 8);
    CHECK(f.caret == 0, "hit at the left edge is byte 0: %d", f.caret);
    /* a masked box shows squares on a uniform 8 px grid: the pointer maps to
       the square under it, and a drag extends from the press - the rule every
       unmasked box follows */
    ui_field m = box("hunter2", 1);
    ui_fieldui_hit(&T, &m, m.x + 8);
    CHECK(m.caret == 0, "masked hit on the first square is codepoint 0: %d", m.caret);
    ui_fieldui_hit(&T, &m, m.x + 8 + 2 * 8 + 3);
    CHECK(m.caret == 2, "masked hit mid-square maps to its codepoint: %d", m.caret);
    ui_fieldui_hit(&T, &m, m.x + 8 + 20 * 8);
    CHECK(m.caret == (int)strlen(m.v), "masked hit past the last square is the end: %d", m.caret);
    /* press on a square, drag past the end: the anchor stays where the press
       put it and the caret stops at the end, as in an unmasked box */
    ui_field d = box("hunter2", 1);
    ui_fieldui_hit_at(&T, &d, d.x + 8 + 8, 0);
    ui_fieldui_drag(&T, &d, d.x + 8 + 20 * 8);
    int a, b;
    CHECK(ui_field_range(&d, &a, &b) && a == 1 && b == (int)strlen(d.v),
          "masked drag selects from the press: a %d b %d caret %d", a, b, d.caret);
    /* scrolled from the right: the leftmost square is not codepoint 0, and the
       pointer's mapping follows the draw's start */
    ui_field s = box("abcdefghijklmnopqrstuvwxyz1234", 1);   /* 30 codepoints */
    ui_fieldui_view(&T, &s);
    int ncp, start;
    ui_fieldui_mask_view(&s, s.w - 16, &ncp, &start);
    CHECK(start == 12 && ncp == 30, "the draw scrolls the squares: start %d of %d", start, ncp);
    ui_fieldui_hit(&T, &s, s.x + 8);
    CHECK(s.caret == 12, "masked hit at the left edge is the first square on it: %d", s.caret);
    ui_fieldui_drag(&T, &s, s.x + 8 + 20 * 8);
    CHECK(ui_field_range(&s, &a, &b) && a == 12 && b == 30,
          "masked drag on a scrolled box selects whole squares: a %d b %d", a, b);
}

static void test_keys(void) {
    ui_field f = box("hello world", 0);
    f.caret = (int)strlen(f.v);
    CHECK(ui_fieldui_key(&T, &f, UI_KEY_LEFT, 0, &clip), "Left is handled");
    CHECK(f.caret == (int)strlen(f.v) - 1, "Left steps one codepoint: %d", f.caret);
    CHECK(ui_fieldui_key(&T, &f, UI_KEY_BACKSPACE, 0, &clip), "Backspace is handled");
    CHECK(strcmp(f.v, "hello word") == 0, "Backspace deletes: %s", f.v);
    CHECK(ui_fieldui_key(&T, &f, UI_KEY_END, 0, &clip), "End is handled");
    CHECK(f.caret == (int)strlen(f.v), "End goes to the last byte: %d", f.caret);
    CHECK(ui_fieldui_key(&T, &f, UI_KEY_LEFT, UI_CTRL, &clip), "Ctrl+Left is handled");
    CHECK(f.caret == 6 && f.v[f.caret] == 'w', "Ctrl+Left stops at the word: %d", f.caret);
    CHECK(ui_fieldui_key(&T, &f, UI_KEY_HOME, 0, &clip), "Home is handled");
    CHECK(f.caret == 0, "Home goes to 0: %d", f.caret);
    CHECK(ui_fieldui_key(&T, &f, UI_KEY_LETTER('a'), UI_CTRL, &clip), "Ctrl+A is handled");
    int a, b;
    CHECK(ui_field_range(&f, &a, &b) && a == 0 && b == (int)strlen(f.v), "Ctrl+A selects all");
    copied[0] = 0;
    ui_fieldui_copy(&f, &clip);
    CHECK(strcmp(copied, f.v) == 0, "copy takes the selection: %s", copied);
    CHECK(!ui_fieldui_key(&T, &f, UI_KEY_F1, 0, &clip), "an unknown key is not handled");
}

int main(void) {
    const ng_res* ui = ng_res_font_ui();
    const ng_res* mono = ng_res_font_mono();
    if (!ui || !ui->len || !mono || !mono->len) { printf("font unpack failed: %s\n", ng_res_error()); return 1; }
    if (ng_text_init(&T, NULL, 1.0f, ui->data, mono->data)) { printf("text init failed\n"); return 1; }
    test_init();
    test_view();
    test_hit();
    test_keys();
    ng_text_free(&T);
    ng_res_release();
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}