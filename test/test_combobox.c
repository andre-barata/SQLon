/* SQLon - tests for the reusable combobox (libs/ui/ui_combobox.h): the
   item list, the prefix filter, the open/pick state machine, the key and typed
   character handling - measured with the real font metrics (baked on the CPU,
   gpu == NULL the way test_fieldui.c does it), so no pixel is drawn and none
   needs a context. The suite defines the gates it needs itself and links no
   libui.a - the rule test_field.c and test_fieldui.c follow. */
#define _POSIX_C_SOURCE 200809L
#define UI_FIELD_IMPL
#define UI_FIELDUI_IMPL
#define UI_COMBOBOX_IMPL
#define NG_RES_IMPL
#define NG_TEXT_IMPL

#include <stdio.h>
#include <string.h>

#include "ng_common.h"
#include "ng_config.h"
#include "ng_res.h"
#include "ng_text.h"
#include "ui_combobox.h"
#include "ui_keycodes.h"

/* Self-contained suite, links no archive: it carries the animation pool's one
   definition (ui_anim_pool is extern in libs/ui/ui_anim_pool.h, defined in
   libs/ui/ui.c for binaries that link libui.a). The combobox's open registers
   its ramp's window here, so this TU references the pool and must define it. */
ui_anim_win ui_anim_pool[UI_ANIM_N];

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* The engine clock. The app implements ng_now_ms() in src/host.h (wall clock,
   or a virtual one the harness installs); this suite gives it a virtual one it
   steers itself, the way test_db.c and test_rows.c do. The ramp's open reads
   it, so the tests below name the open's time through it. */
static double testClockMs = 0.0;
double ng_now_ms(void) { return testClockMs; }

static ng_text T;
static const char* ITEMS[] = { "alpha", "beta", "gamma", "delta", "edison", "foxglove" };
static const int NITEM = 6;

static int cbCount = 0, cbLast = -99;
static void cb(ui_combo* c, int idx) { (void)c; cbCount++; cbLast = idx; }

static ui_combo mk(unsigned flags) {
    ui_combo c;
    ui_combo_init(&c, ITEMS, NITEM, cb, flags);
    return c;
}
/* a box the layout has already placed, as the app's nodes are */
static void placed(ui_combo* c, int x, int y, int w, int h) {
    ui_combo_layout(&T, NULL, c, x, y, w, h);
}

static void test_init(void) {
    ui_combo c = mk(0);
    CHECK(c.n == NITEM, "init keeps the item count: %d", c.n);
    CHECK(c.sel == -1 && !c.open && c.hover == -1, "init: nothing chosen, nothing open");
    CHECK(c.flags == 0, "init keeps the flags");
    CHECK(strcmp(c.item[3], "delta") == 0, "init copies the item pointers");
    CHECK(c.nf == NITEM, "an unfiltered list is the whole list");
    /* the clip defaults to no-ops: Ctrl+C in a combobox with no clipboard set
       must not go through a NULL hook */
    CHECK(c.clip.copy && c.clip.paste, "init fills the clipboard hooks");
    c.clip.copy("x"); CHECK(c.clip.paste() == NULL, "the default paste answers NULL");
}

static void test_filter(void) {
    ui_combo c = mk(UI_COMBO_EDITABLE);
    placed(&c, 100, 50, 200, 26);
    /* the filter reads the box only while its text is a typed draft */
    ui_field_set(&c.fld, "g");
    c.typed = 1;
    ui_combo_filter(&c);
    CHECK(c.nf == 1 && c.fidx[0] == 2, "prefix 'g' matches gamma only: nf=%d", c.nf);
    ui_field_set(&c.fld, "E");
    ui_combo_filter(&c);
    CHECK(c.nf == 1 && c.fidx[0] == 4, "the prefix is case-insensitive: nf=%d", c.nf);
    ui_field_set(&c.fld, "al");
    ui_combo_filter(&c);
    CHECK(c.nf == 1 && c.fidx[0] == 0, "two letters narrow to alpha: nf=%d", c.nf);
    ui_field_set(&c.fld, "");
    ui_combo_filter(&c);
    CHECK(c.nf == NITEM, "an empty draft filters nothing");
    /* ...and not while the text is a chosen value: a fresh box carries no
       draft, so the label in it filters nothing */
    ui_combo fresh = mk(UI_COMBO_EDITABLE);
    placed(&fresh, 100, 50, 200, 26);
    ui_field_set(&fresh.fld, "g");
    ui_combo_filter(&fresh);
    CHECK(fresh.nf == NITEM, "a value that is not a draft filters nothing");
    /* a non-editable box never filters: the typed-text rule is the flag's */
    ui_combo pl = mk(0);
    placed(&pl, 100, 50, 200, 26);
    ui_field_set(&pl.fld, "zzz");
    ui_combo_filter(&pl);
    CHECK(pl.nf == NITEM, "a plain box ignores text for filtering");
}

static void test_layout(void) {
    ui_combo c = mk(UI_COMBO_EDITABLE);
    placed(&c, 100, 50, 200, 26);
    CHECK(c.bw == 200 && c.bh == 26, "the box keeps its placed rectangle");
    CHECK(c.fld.x == 100 && c.fld.y == 50 && c.fld.h == 26, "the field sits in the box");
    CHECK(c.fld.w < 200 && c.fld.w > 150, "the arrow strip is held back: fld.w=%d", c.fld.w);
    CHECK(c.lx == 100 && c.ly == 76, "the list hangs directly under the box, no gap");
    CHECK(c.lw == 200, "the list is the box's width");
    CHECK(c.rowH >= NG_MENU_ITEM_H, "a row is a menu row at least: %d", c.rowH);
    CHECK(c.lh == c.nshow * c.rowH && c.nshow == NITEM, "the list is as tall as its rows");
    /* the cap: more items than UI_COMBO_MAXSHOW show the cap, not the lot */
    static const char* many[UI_COMBO_MAX];
    for (int i = 0; i < UI_COMBO_MAX; i++) { static char b[8]; snprintf(b, sizeof b, "it%02d", i); many[i] = strdup(b); }
    ui_combo m;
    ui_combo_init(&m, many, UI_COMBO_MAX, cb, 0);
    placed(&m, 0, 0, 200, 26);
    CHECK(m.nshow == UI_COMBO_MAXSHOW && m.lh == UI_COMBO_MAXSHOW * m.rowH,
          "the list caps at %d rows: nshow=%d", UI_COMBO_MAXSHOW, m.nshow);
}

static void test_click(void) {
    cbCount = cbLast = 0; cbLast = -99;
    ui_combo c = mk(UI_COMBO_EDITABLE);
    placed(&c, 100, 50, 200, 26);
    /* the box toggles */
    CHECK(ui_combo_click(&c, 150, 60), "a press on the box is the box's");
    CHECK(c.open, "clicking the box opens the list");
    CHECK(c.hover == 0, "the highlight starts on the first row");
    /* a row picks */
    int ry = c.ly + 2 * c.rowH + c.rowH / 2;
    CHECK(ui_combo_click(&c, c.lx + 10, ry), "a press on a row is the list's");
    CHECK(!c.open, "picking collapses the list");
    CHECK(c.sel == 2, "row 2 picked item 2: sel=%d", c.sel);
    CHECK(cbCount == 1 && cbLast == 2, "the callback fired with the index");
    CHECK(strcmp(c.fld.v, "gamma") == 0, "the pick is the value: '%s'", c.fld.v);
    /* click-away dismisses without choosing. Reopening shows the WHOLE list:
       "gamma" in the box is the label of the pick, not a filter - else a
       reopened editable box would offer its own text and nothing else. */
    ui_combo_click(&c, 150, 60);
    CHECK(c.open && c.nf == NITEM && c.hover == 2, "reopen shows the list, chosen row lit: nf=%d hover=%d", c.nf, c.hover);
    CHECK(ui_combo_click(&c, 900, 900), "a click away dismisses the list");
    CHECK(!c.open && c.sel == 2, "dismiss chose nothing: sel=%d", c.sel);
    CHECK(cbCount == 1, "dismiss fired no callback");
}

static void test_keys(void) {
    cbCount = 0; cbLast = -99;
    ui_combo c = mk(0);
    placed(&c, 100, 50, 200, 26);
    CHECK(ui_combo_key(&T, &c, UI_KEY_DOWN, 0), "Down opens a shut box");
    CHECK(c.open, "the list is open");
    CHECK(ui_combo_key(&T, &c, UI_KEY_DOWN, 0), "Down walks the list");
    CHECK(c.hover == 1, "hover moved: %d", c.hover);
    CHECK(ui_combo_key(&T, &c, UI_KEY_UP, 0) && c.hover == 0, "Up walks back");
    CHECK(ui_combo_key(&T, &c, UI_KEY_UP, 0) && c.hover == NITEM - 1, "Up wraps to the end");
    CHECK(ui_combo_key(&T, &c, UI_KEY_ENTER, 0), "Enter picks");
    CHECK(c.sel == NITEM - 1 && cbLast == NITEM - 1, "Enter chose the hovered row");
    CHECK(!c.open, "and collapsed");
    /* Tab belongs to the host: the widget says so with 0 */
    CHECK(ui_combo_key(&T, &c, UI_KEY_TAB, 0) == 0, "Tab is the host's");
    /* Escape on a shut box is the host's too */
    CHECK(ui_combo_key(&T, &c, UI_KEY_ESC, 0) == 0, "Esc on a shut box passes on");
    ui_combo_key(&T, &c, UI_KEY_ENTER, 0);
    CHECK(ui_combo_key(&T, &c, UI_KEY_ESC, 0) && !c.open, "Esc closes an open list");
}

static void test_typing(void) {
    cbCount = 0;
    ui_combo c = mk(UI_COMBO_EDITABLE);
    placed(&c, 100, 50, 200, 26);
    CHECK(ui_combo_char(&T, &c, 'e'), "a character is the box's");
    CHECK(strcmp(c.fld.v, "e") == 0, "the character went into the value");
    CHECK(c.open && c.nf == 1 && c.fidx[0] == 4, "typing filters and opens: nf=%d", c.nf);
    ui_combo_char(&T, &c, 'd');
    CHECK(strcmp(c.fld.v, "ed") == 0, "the next character follows: '%s'", c.fld.v);
    CHECK(c.nf == 1, "the filter narrowed with it");
    /* backspace widens the filter again */
    ui_combo_key(&T, &c, UI_KEY_BACKSPACE, 0);
    CHECK(strcmp(c.fld.v, "e") == 0 && c.nf == 1, "backspace to 'e' keeps edison: nf=%d", c.nf);
    /* a plain box refuses the character */
    ui_combo pl = mk(0);
    placed(&pl, 0, 0, 200, 26);
    CHECK(ui_combo_char(&T, &pl, 'a') == 0, "a plain box does not type");
    /* picking after typing takes the item's text, not what was typed */
    ui_combo_click(&pl, 10, 10);            /* open, plain */
    ui_combo pl2 = mk(UI_COMBO_EDITABLE);
    placed(&pl2, 100, 50, 200, 26);
    ui_combo_char(&T, &pl2, 'a');
    ui_combo_key(&T, &pl2, UI_KEY_ENTER, 0);
    CHECK(strcmp(pl2.fld.v, "alpha") == 0, "the pick replaces the typed draft: '%s'", pl2.fld.v);
}

static void test_open_state(void) {
    ui_combo c = mk(0);
    placed(&c, 100, 50, 200, 26);
    c.sel = 3;
    ui_combo_open(&c);
    CHECK(c.hover == 3, "reopening highlights the chosen row, not the first");
    ui_combo_close(&c);
    /* row_at agrees with what is drawn: inside the rows, outside the panel */
    ui_combo_open(&c);
    CHECK(ui_combo_row_at(&c, c.lx + 5, c.ly + c.rowH / 2) == 0, "row 0 is under its own band");
    CHECK(ui_combo_row_at(&c, c.lx + 5, c.ly + 2 * c.rowH + 1) == 2, "row 2 is under its own band");
    CHECK(ui_combo_row_at(&c, c.lx + 5, c.ly - 1) == -1, "above the panel is no row");
    CHECK(ui_combo_row_at(&c, c.lx - 1, c.ly + 1) == -1, "beside the panel is no row");
    ui_combo_close(&c);
    CHECK(ui_combo_row_at(&c, c.lx + 5, c.ly + 1) == -1, "a shut list has no rows");
}

static void test_scroll(void) {
    /* A list longer than the cap scrolls inside the cap: the wheel
       moves the window and clamps at both ends, rows are absolute filtered
       indices - a row number survives the scroll that reveals it - and the
       keys walking past the window pull the window with them. */
    static const char* many[12];
    for (int i = 0; i < 12; i++) { static char b[8]; snprintf(b, sizeof b, "it%02d", i); many[i] = strdup(b); }
    cbCount = 0; cbLast = -99;
    ui_combo c;
    ui_combo_init(&c, many, 12, cb, 0);
    placed(&c, 100, 50, 200, 26);
    CHECK(c.nshow == UI_COMBO_MAXSHOW, "the window still caps at %d rows", UI_COMBO_MAXSHOW);
    CHECK(c.scroll == 0, "a fresh list starts at its top");
    ui_combo_open(&c);
    ui_combo_wheel(&c, -3);
    CHECK(c.scroll == 3, "the wheel down walks three rows: scroll=%d", c.scroll);
    CHECK(ui_combo_row_at(&c, c.lx + 5, c.ly + c.rowH / 2) == 3, "the first drawn row is row 3");
    ui_combo_wheel(&c, -9);
    CHECK(c.scroll == 12 - UI_COMBO_MAXSHOW, "the wheel clamps at the end: scroll=%d", c.scroll);
    ui_combo_wheel(&c, 99);
    CHECK(c.scroll == 0, "the wheel clamps at the top");
    /* a row the window reveals picks by its absolute number */
    ui_combo_wheel(&c, -3);
    int ry = c.ly + (10 - c.scroll) * c.rowH + c.rowH / 2;
    CHECK(ui_combo_click(&c, c.lx + 10, ry), "a press on a revealed row is the list's");
    CHECK(c.sel == 10 && cbLast == 10, "row 10 picked item 10: sel=%d", c.sel);
    /* the keys walk past the window and the window follows */
    ui_combo_open(&c);
    CHECK(c.hover == 10 && c.scroll == 3, "reopening lights the chosen row: hover=%d scroll=%d", c.hover, c.scroll);
    ui_combo_key(&T, &c, UI_KEY_DOWN, 0);
    CHECK(c.hover == 11 && c.scroll == 4, "the window follows the key past its end: hover=%d scroll=%d", c.hover, c.scroll);
    ui_combo_key(&T, &c, UI_KEY_DOWN, 0);
    CHECK(c.hover == 0 && c.scroll == 0, "the wrap pulls the window back to the top");
    ui_combo_close(&c);
    ui_combo_wheel(&c, -3);
    CHECK(c.scroll == 0, "a shut list does not scroll");
    /* the cursor zones: the open list is arrow territory, the editable well is
       the text well, and the chevron strip belongs to neither */
    ui_combo e;
    ui_combo_init(&e, ITEMS, NITEM, cb, UI_COMBO_EDITABLE);
    placed(&e, 100, 50, 200, 26);
    CHECK(ui_combo_list_hot(&e, e.lx + 5, e.ly + 5) == 0, "a shut list has no hot zone");
    ui_combo_open(&e);
    CHECK(ui_combo_list_hot(&e, e.lx + 5, e.ly + 5), "the open list is hot");
    CHECK(ui_combo_list_hot(&e, e.lx + 5, e.ly + e.lh + 5) == 0, "below the panel is not the list");
    CHECK(ui_combo_text_hot(&e, e.fld.x + 5, e.fld.y + 5), "the editable well takes the caret");
    CHECK(ui_combo_text_hot(&e, e.fld.x + e.fld.w + 5, e.fld.y + 5) == 0, "the chevron strip does not");
    ui_combo pl = mk(0);
    placed(&pl, 0, 0, 200, 26);
    CHECK(ui_combo_text_hot(&pl, 5, 5) == 0, "a plain box has no text well");
}

static void test_ramp_arm(void) {
    /* The expand ramp's open/close discipline (arm on open, tick on layout,
       snap on close). The open must not trust the host's stamp as it stands:
       the stamp is the clock of the last DRAWN frame, and an open that lands
       while the host's loop is parked would otherwise start the ramp seconds
       in the past - the first frame drawn would read it already landed, the
       list would open fully expanded, and the arrow's turn (which reads the
       same progress) would never go round. The arm spends itself on the first
       layout, re-stamping t0 off the clock the host stamped for that frame -
       but only when that stamp is older than a whole ramp, the only case in
       which the reveal would be skipped outright. A fresh stamp is left
       alone, and the ramp plays from where the open put it. */
    ui_combo c = mk(0);
    placed(&c, 100, 50, 200, 26);
    testClockMs = 1000.0;
    c.nowMs = 1000.0;                       /* the clock of the last drawn frame */
    ui_combo_open(&c);
    CHECK(c.open && c.anim.active && c.rampArm, "the open arms the ramp");
    CHECK(c.anim.t0 == 1000.0, "the open stamps off the engine clock, fresh at the open");
    /* the park: five seconds pass, and without the tick the ramp reads landed */
    testClockMs = 6000.0;                    /* the engine clock moves with it */
    c.nowMs = 6000.0;
    CHECK(ng_expand_q(&c.anim, 6000.0) == 256, "unticked, the ramp reads landed - the bug");
    placed(&c, 100, 50, 200, 26);          /* the frame's layout spends the arm */
    CHECK(!c.rampArm, "the first layout spends the arm");
    CHECK(c.anim.t0 == 6000.0, "the ramp starts on this frame's clock, not the parked one");
    CHECK(ng_expand_q(&c.anim, 6000.0) == 0, "the ramp begins at zero on the first frame that sees it");
    /* the tick spends once: a later layout does not restart the ramp, the ramp
       keeps its start and walks the ease-out-cubic curve */
    c.nowMs = 6150.0; testClockMs = 6150.0;
    placed(&c, 100, 50, 200, 26);
    CHECK(c.anim.t0 == 6000.0, "a later layout does not restart the ramp");
    CHECK(ng_expand_q(&c.anim, 6150.0) == 224, "halfway through the ramp: q=224 (ease-out-cubic)");
    c.nowMs = 6300.0; testClockMs = 6300.0;
    CHECK(ng_expand_q(&c.anim, 6300.0) == 256, "the ramp lands exactly at 256 after NG_POPUP_EXPAND_MS");
    /* the close snaps: the ramp stops and the arm never survives it */
    ui_combo_close(&c);
    CHECK(!c.open && !c.anim.active && !c.rampArm, "the close snaps the ramp");
    /* a reopen arms again - and an open on an already-open list does not */
    ui_combo_open(&c);
    CHECK(c.rampArm, "a reopen arms the ramp again");
    ui_combo_open(&c);
    CHECK(c.rampArm && c.anim.t0 == 6300.0, "an open on an open list is refused: no re-arm, no re-stamp");
    /* the pick takes the list down the same way: snap, no arm left over */
    int ry = c.ly + c.rowH / 2;
    ui_combo_click(&c, c.lx + 5, ry);
    CHECK(!c.open && !c.anim.active && !c.rampArm, "a pick collapses the list with no arm left over");

    /* The fresh-stamp half of the arm's contract: a stamp newer than a whole
       ramp is spent without a restart. Normal operation - the host's loop is
       drawing, the widget's clock trails it by at most the frame that just
       drew - the ramp plays from where the open put it, exactly as it always
       did. The settled baseline frames were shot under this case; restarting
       it would move every ramp a frame later and shift the harness's virtual
       clock (the caret blink at shot 344 sits 0.08 ms from its phase flip),
       so the restart condition is the skip itself, not the arm. */
    ui_combo fresh = mk(0);
    placed(&fresh, 100, 50, 200, 26);
    testClockMs = 1000.0;
    fresh.nowMs = 1000.0;
    ui_combo_open(&fresh);
    CHECK(fresh.anim.t0 == 1000.0 && fresh.rampArm == 1, "a fresh open arms the ramp");
    fresh.nowMs = 1016.6;   /* one frame on: the stamp is one frame old */
    placed(&fresh, 100, 50, 200, 26);
    CHECK(fresh.anim.t0 == 1000.0 && !fresh.rampArm, "a fresh stamp is spent without a restart");
    CHECK(ng_expand_q(&fresh.anim, 1016.6) > 0, "the ramp is in flight from the open's own stamp");
    CHECK(ng_expand_q(&fresh.anim, 1300.0) == 256, "the fresh ramp lands a ramp after the open, on schedule");
    ui_combo_close(&fresh);
}

/* The ramp-start contract: the ramp must start on the first frame that can
   see it on EVERY open, however long the host parked between toggles. The open
   stamps its ramp off the engine clock - fresh at the open - so a park of any
   length cannot leave the stamp to start the ramp in the deep past; the layout
   re-stamp is the safety net for a first frame drawn a whole ramp or more after
   the open. The matrix walks the park lengths - 0, a blink, a third of a ramp,
   most of a ramp, a whole ramp, seconds - and the toggle history walks
   open/close cycles back to back. */
static void test_ramp_toggle_matrix(void) {
    static const double parks[] = { 0.0, 50.0, 100.0, 200.0, 250.0, 299.0, 400.0, 2000.0, 10000.0 };
    const int np = (int)(sizeof parks / sizeof parks[0]);
    for (int i = 0; i < np; i++) {
        ui_combo c = mk(0);
        placed(&c, 100, 50, 200, 26);
        double base = 100000.0;                 /* the clock of the last drawn frame */
        c.nowMs = base;
        testClockMs = base + parks[i];          /* the host parks, then the open lands */
        ui_combo_open(&c);
        /* the first frame that can see the list: the host stamps its clock for
           this frame and lays the box out before it paints */
        c.nowMs = base + parks[i] + 2.0;        /* two ms of draw latency */
        placed(&c, 100, 50, 200, 26);
        int q = ng_expand_q(&c.anim, c.nowMs);
        CHECK(q <= 8, "park %.0f ms: the first visible frame reads q=%d, the ramp starts on it",
              parks[i], q);
        /* and it lands a whole ramp after the open, on schedule */
        c.nowMs = base + parks[i] + NG_POPUP_EXPAND_MS;
        CHECK(ng_expand_q(&c.anim, c.nowMs) == 256, "park %.0f ms: the ramp lands on schedule", parks[i]);
        ui_combo_close(&c);
    }
    /* the toggle history: open, run the ramp to its landing, close, park, open
       again - several cycles, each park a different length. Every open starts
       its own ramp on its own first visible frame; no cycle's history reaches
       into the next one's clock. */
    ui_combo c = mk(0);
    placed(&c, 100, 50, 200, 26);
    double base = 200000.0;
    c.nowMs = base;
    static const double cycleParks[] = { 250.0, 80.0, 299.0, 0.0, 400.0, 150.0, 2000.0, 60.0 };
    for (int i = 0; i < (int)(sizeof cycleParks / sizeof cycleParks[0]); i++) {
        testClockMs = base + cycleParks[i];
        ui_combo_open(&c);
        c.nowMs = base + cycleParks[i] + 2.0;
        placed(&c, 100, 50, 200, 26);
        int q = ng_expand_q(&c.anim, c.nowMs);
        CHECK(q <= 8, "toggle cycle %d (park %.0f ms): the first visible frame reads q=%d",
              i, cycleParks[i], q);
        /* let this ramp land before the close, the way the loop draws until it
           settles - the next open must not inherit any of it */
        c.nowMs += NG_POPUP_EXPAND_MS + 33.0;
        placed(&c, 100, 50, 200, 26);
        CHECK(!c.anim.active || ng_expand_q(&c.anim, c.nowMs) == 256, "cycle %d: the ramp lands before the close", i);
        ui_combo_close(&c);
        base = c.nowMs;                         /* the next park starts from here */
        c.nowMs = base;
    }
    /* the arm's lifecycle across a same-frame layout-before-open: a layout
       spends the previous arm; an open after it re-arms, and the next layout
       spends the new arm and starts the ramp from the open's clock. */
    ui_combo l = mk(0);
    placed(&l, 100, 50, 200, 26);
    testClockMs = 300000.0;
    l.nowMs = 300000.0;
    ui_combo_open(&l);
    placed(&l, 100, 50, 200, 26);            /* spends the first arm */
    CHECK(!l.rampArm, "the layout spent the arm");
    ui_combo_close(&l);
    ui_combo_open(&l);                       /* re-arms after a spent cycle */
    CHECK(l.rampArm && l.anim.active, "the open re-arms after the arm was spent");
    l.nowMs = 300002.0;
    placed(&l, 100, 50, 200, 26);
    CHECK(!l.rampArm, "the next layout spends the re-armed arm");
    CHECK(ng_expand_q(&l.anim, l.nowMs) <= 8, "the re-armed ramp starts on its first visible frame");
    ui_combo_close(&l);
}

int main(void) {
    const ng_res* ui = ng_res_font_ui();
    const ng_res* mono = ng_res_font_mono();
    if (!ui || !ui->len || !mono || !mono->len) { printf("font unpack failed: %s\n", ng_res_error()); return 1; }
    if (ng_text_init(&T, NULL, 1.0f, ui->data, mono->data)) { printf("text init failed\n"); return 1; }
    test_init();
    test_filter();
    test_layout();
    test_click();
    test_keys();
    test_typing();
    test_open_state();
    test_scroll();
    test_ramp_arm();
    test_ramp_toggle_matrix();
    ng_text_free(&T);
    ng_res_release();
    printf("combobox: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}