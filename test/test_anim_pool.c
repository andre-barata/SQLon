/* SQLon - tests for the animation pool (libs/ui/ui_anim_pool.h): the window's
   progress is bit-identical to ng_expand_q on the same ramp (the mirror is the
   contract, swept here with transitions on and off), and the pool's verdict
   across a widget's whole lifecycle - open, mid-flight, cancel, reopen,
   transitions toggled mid-window, expiry, re-arm, the combobox's rampArm
   restart - is the verdict the hand-enumerated gate read off the ramp's
   .active bit and ng_expand_q. No pixels, no clock, no GPU: every time is
   named by the test, and the pool reads no clock of its own - that is the
   point of a window. */
#include <stdio.h>

#include "ng_common.h"
#include "ng_config.h"
#include "ui_anim_pool.h"

/* This suite is self-contained and links no archive, so it carries the pool's
   one definition here (the way test/stub_gpu.c carries ng_anim_off for the
   engine tests): ui_anim_pool is extern in the header, defined once per binary
   - in libs/ui/ui.c for anything that links libui.a, in the test's own TU for
   a test that links none. */
ui_anim_win ui_anim_pool[UI_ANIM_N];

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- the mirror -------------------------------------------------------------
   ui_anim_win_q is ng_expand_q's arithmetic written against a window instead
   of a ramp: the same division, the same ease-out-cubic, the same 1/256
   quantization, the same transitions-off short-circuit. The sweep below runs
   both over the whole life of a ramp - before the start (p < 0), the walk, the
   quantization's step to 256 at 87.5% of the ramp, and past the end - on
   stamps that cross integer and fractional boundaries, with transitions on and
   off. Any future drift between the two fails here, which is the whole reason
   the pool mirrors instead of calling. */
static void test_mirror(void) {
    ng_expand e = { 0.0, 1 };
    const double t0s[] = { 0.0, 123.4, 1000.0, 999999.5, 123456789.25 };
    for (int ti = 0; ti < 5; ti++) {
        e.t0 = t0s[ti];
        e.active = 1;
        for (double now = t0s[ti] - 24.0; now <= t0s[ti] + 340.0; now += 0.25) {
            int wq = ui_anim_win_q(e.t0, NG_POPUP_EXPAND_MS, now);
            int eq = ng_expand_q(&e, now);
            CHECK(wq == eq, "win_q != ng_expand_q at t0=%.2f now=%.2f (%d vs %d)",
                  e.t0, now, wq, eq);
        }
    }
    /* the quantization's landing: a settled ramp reads exactly 256, and so
       does a window whose whole ramp elapsed - the pixel parity both sides of
       the pool rest on */
    e.t0 = 0.0; e.active = 1;
    CHECK(ng_expand_q(&e, 300.0) == 256, "a settled ramp reads 256");
    CHECK(ui_anim_win_q(0.0, NG_POPUP_EXPAND_MS, 300.0) == 256, "an elapsed window reads 256");
    CHECK(ui_anim_win_q(0.0, NG_POPUP_EXPAND_MS, 262.5) == 256, "the quantization lands at 87.5%% of the ramp");
    CHECK(ui_anim_win_q(0.0, NG_POPUP_EXPAND_MS, 250.0) < 256, "the last stretch of the ramp is still travelling");
    /* transitions off: both short-circuit to 256, mid-walk or not */
    ng_anim_set(1);
    e.t0 = 500.0; e.active = 1;
    for (double now = 480.0; now <= 900.0; now += 20.0) {
        CHECK(ui_anim_win_q(500.0, NG_POPUP_EXPAND_MS, now) == 256, "win_q reads 256 with transitions off");
        CHECK(ng_expand_q(&e, now) == 256, "ng_expand_q reads 256 with transitions off");
    }
    ng_anim_set(0);
}

/* ---- the lifecycle ----------------------------------------------------------
   The old gate's verdict for one ramp: the ramp's .active bit and ng_expand_q.
   The pool's verdict: the window the widget registered when it started the
   ramp and stopped when it cancelled it. The sequences below are the widget
   lifecycles the app actually runs - the menu's open-and-close, the tree's
   snap, the combobox list's rampArm restart - and at every scan of every
   sequence the two verdicts must be the same, on the same frame, or the loop
   would draw a different number of frames than the old gate did. */
static void test_lifecycle(void) {
    static ng_expand e;                 /* the ramp the widget owns */
    const int slot = UI_ANIM_CTX;
    ui_anim_stop(slot);                 /* a clean slate: no window, no ramp */
    e.active = 0; e.t0 = 0.0;

    /* scan a monotonic stretch of the gate's clock and compare the verdicts */
    #define SCAN(from, to, step) \
        for (double now = (from); now <= (to) + 1e-9; now += (step)) { \
            int oldq = (e.active && ng_expand_q(&e, now) < 256); \
            int poolq = ui_anim_pool_live(now); \
            CHECK(oldq == poolq, "verdicts differ at now=%.2f: old=%d pool=%d", \
                  now, oldq, poolq); \
        }

    /* open: the widget starts the ramp and registers the window with the
       ramp's own stamp */
    e.t0 = 1000.0; e.active = 1;
    ui_anim_reg(slot, 1000.0, NG_POPUP_EXPAND_MS);
    SCAN(995.0, 1340.0, 0.5);           /* pre-start p < 0 through past the end */

    /* cancel: the surface closes mid-ramp - the old gate read the .active
       bit quiet, the window must read the same */
    e.active = 0;
    ui_anim_stop(slot);
    SCAN(1340.0, 1420.0, 0.5);
    CHECK(ui_anim_pool[slot].inuse == 0, "a cancelled window is free");

    /* reopen, then transitions off mid-ramp: both read landed, and the
       window is kept - when transitions come back, a window that has not
       elapsed is one ng_expand_q would also read live again */
    e.t0 = 1450.0; e.active = 1;
    ui_anim_reg(slot, 1450.0, NG_POPUP_EXPAND_MS);
    ng_anim_set(1);
    SCAN(1450.0, 1560.0, 0.5);
    CHECK(ui_anim_pool[slot].inuse == 1, "a landed-but-unelapsed window is kept");
    ng_anim_set(0);
    SCAN(1560.0, 1800.0, 0.5);          /* covers the 1750.0 expiry */
    CHECK(ui_anim_pool[slot].inuse == 0, "the expired window pruned itself");

    /* re-arm while running: a second press on the same surface moves the
       ramp's t0 - ng_expand_start overwrites the ramp, ui_anim_reg overwrites
       the window, and both verdicts follow the new stamp */
    e.t0 = 2000.0; e.active = 1;
    ui_anim_reg(slot, 2000.0, NG_POPUP_EXPAND_MS);
    SCAN(2000.0, 2100.0, 0.5);
    e.t0 = 2100.0;                      /* the overwrite, both sides */
    ui_anim_reg(slot, 2100.0, NG_POPUP_EXPAND_MS);
    SCAN(2100.0, 2450.0, 0.5);

    /* the combobox's rampArm restart: the open's window expired and pruned
       on the scan, the layout re-stamped the ramp off this frame's clock -
       the window re-registers with the new stamp and comes back to life,
       the way the re-stamped ramp does for the gate */
    e.t0 = 3000.0; e.active = 1;
    ui_anim_reg(slot, 3000.0, NG_POPUP_EXPAND_MS);
    SCAN(3000.0, 3350.0, 0.5);
    CHECK(ui_anim_pool[slot].inuse == 0, "the stale open's window pruned itself");
    e.t0 = 3350.0;                      /* the restart, both sides */
    ui_anim_reg(slot, 3350.0, NG_POPUP_EXPAND_MS);
    SCAN(3350.0, 3700.0, 0.5);

    #undef SCAN
}

/* ---- the modal's unwind ------------------------------------------------------
   Every place the modal's kind changes - close, or a switch to another form -
   unwinds the seven pill windows at once, because the gate they replace went
   quiet with its MODAL_CONNECT / MODAL_OPTIONS kind guards and the windows
   follow the form: a closed form's sliding pills must not keep the loop
   drawing. */
static void test_seg_unwind(void) {
    for (int s = UI_ANIM_SEG_C0; s <= UI_ANIM_SEG_O2; s++)
        ui_anim_reg(s, 5000.0, NG_POPUP_EXPAND_MS);
    CHECK(ui_anim_pool_live(5050.0) == 1, "a registered pill keeps the gate live");
    ui_anim_stop_range(UI_ANIM_SEG_C0, UI_ANIM_SEG_O2);
    CHECK(ui_anim_pool_live(5050.0) == 0, "the unwind leaves the gate quiet");
    for (int s = UI_ANIM_SEG_C0; s <= UI_ANIM_SEG_O2; s++)
        CHECK(ui_anim_pool[s].inuse == 0, "slot %d freed by the unwind", s);
    /* a stop on a slot that was never registered is a no-op, not a crash */
    ui_anim_stop(UI_ANIM_VM_DROP);
    ui_anim_stop_range(UI_ANIM_SEG_C0, UI_ANIM_SEG_O2);
    CHECK(ui_anim_pool_live(5050.0) == 0, "stopping empty slots changes nothing");
}

/* ---- the pool never grows ----------------------------------------------------
   Capacity is the slot map: a slot out of range, the none slot, or a
   non-positive ramp length is refused, and the pool's verdict stays quiet.
   UI_ANIM_NONE being 0 is load-bearing - a zero-initialised widget (a static,
   a memset, a fresh struct) carries it, so no init call has to remember to
   unregister anything. */
static void test_bounds(void) {
    CHECK(UI_ANIM_NONE == 0, "UI_ANIM_NONE is 0: zero-initialised means unregistered");
    CHECK(UI_ANIM_N > UI_ANIM_SEG_O2, "the capacity covers every named slot");
    ui_anim_reg(UI_ANIM_NONE, 1.0, NG_POPUP_EXPAND_MS);    /* refused */
    ui_anim_reg(UI_ANIM_N, 1.0, NG_POPUP_EXPAND_MS);       /* refused */
    ui_anim_reg(-1, 1.0, NG_POPUP_EXPAND_MS);              /* refused */
    ui_anim_reg(UI_ANIM_CTX, 1.0, 0.0);                    /* refused: divide by zero */
    ui_anim_reg(UI_ANIM_CTX, 1.0, -5.0);                   /* refused */
    CHECK(ui_anim_pool_live(100.0) == 0, "a refused registration keeps the gate quiet");
    CHECK(ui_anim_pool[UI_ANIM_CTX].inuse == 0, "the refused slot stayed free");
    ui_anim_stop(UI_ANIM_NONE);                            /* refused, no crash */
    ui_anim_stop(UI_ANIM_N);
    ui_anim_stop_range(-1, -1);
    CHECK(ui_anim_pool_live(100.0) == 0, "still quiet after the refusals");
}

int main(void) {
    test_mirror();
    test_lifecycle();
    test_seg_unwind();
    test_bounds();
    printf("anim pool: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}