/* SQLon - tests for ui_resize: the splitter positions a user has dragged must
   survive a window resize, and a size too small to be a real window - what a
   minimized window reports (0x0 on Win32) - must not re-derive them. ui_resize is
   the split logic; the desktop feeds it the window's own size report (see
   follow_window in main_desktop.c), so a bogus minimize size is rejected here and
   the splits wait for the restored size. */
#include <stdio.h>
#include <string.h>
#define SQLO_HOST_IMPL   /* the host.h implementations ui.h's headers name; as test_live */
#include "ng_common.h"
#include "ng_config.h"
#include "host.h"
#include "ui.h"

/* the two clipboard hooks ui.h takes from a host: this suite never cuts or copies */
char* sqlo_clip_paste(void) { return NULL; }
void sqlo_clip_copy(const char* t) { (void)t; }

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

static sqlo_app A;

/* the state ui_init leaves at a given size: a default explorer, a results panel a
   third of the body, and the results splitter untouched (resultsSet = 0) */
static void app_init(int w, int h) {
    memset(&A, 0, sizeof A);
    A.w = w; A.h = h;
    A.explorerW = 280;
    A.resultsH = ng_max((h - NG_MENUBAR_H - NG_TOOLBAR_H - NG_STATUSBAR_H - NG_TABBAR_H) / 3, 120);
    A.resultsSet = 0;
}

/* ------------------------------------------- dragged splits survive a resize -- */
static void test_dragged_splits_survive_resize(void) {
    app_init(1280, 800);
    /* both splitters dragged: explorer to 420 px wide, results to 332 px tall */
    A.explorerW = 420;
    A.resultsH = 332;
    A.resultsSet = 1;
    ui_resize(&A, 1280, 800);
    CHECK(A.explorerW == 420, "explorer keeps the dragged width at full size (%d)", A.explorerW);
    CHECK(A.resultsH == 332, "results keeps the dragged height at full size (%d)", A.resultsH);

    /* a resize that still leaves room keeps the dragged positions */
    ui_resize(&A, 1100, 700);
    CHECK(A.explorerW == 420, "explorer survives a still-roomy resize (%d)", A.explorerW);
    CHECK(A.resultsH == 332, "results survives a still-roomy resize (%d)", A.resultsH);
}

/* ------------------------- a bogus (below-floor) size leaves the splits alone -- */
/* This is the contract the desktop fix relies on: follow_window hands ui_resize the
   window's real report, and a minimized window's 0x0 is below the floor, so the
   splits are not re-derived from it. */
static void test_bogus_size_leaves_splits_alone(void) {
    app_init(1280, 800);
    A.explorerW = 420;
    A.resultsH = 332;
    A.resultsSet = 1;

    ui_resize(&A, 0, 0);            /* the size a minimized Win32 window reports */
    CHECK(A.explorerW == 420, "explorer survives the 0x0 report (%d)", A.explorerW);
    CHECK(A.resultsH == 332, "results survives the 0x0 report (%d)", A.resultsH);
    CHECK(A.w == 1280 && A.h == 800, "the layout size is untouched by the bogus size (%dx%d)", A.w, A.h);

    ui_resize(&A, 160, 28);         /* an icon-sized report */
    CHECK(A.explorerW == 420, "explorer survives the icon-sized report (%d)", A.explorerW);
    CHECK(A.resultsH == 332, "results survives the icon-sized report (%d)", A.resultsH);
}

/* ------------------- the minimize/restore sequence keeps the user's splits ---- */
/* The contract: minimize, restore, and the splits stay where the user put them
   instead of collapsing to their floors. At the ui_resize level the sequence
   is a bogus size followed by the real one; the splits must come out unchanged. */
static void test_minimize_restore_keeps_splits(void) {
    app_init(1280, 800);
    A.explorerW = 420;
    A.resultsH = 332;
    A.resultsSet = 1;

    ui_resize(&A, 1280, 800);       /* the size before minimize */
    ui_resize(&A, 0, 0);            /* minimize: bogus size, rejected by the floor */
    ui_resize(&A, 0, 0);            /* a repeat while minimized */
    ui_resize(&A, 1280, 800);       /* restore: the real size arrives again */
    CHECK(A.explorerW == 420, "explorer is still 420 after minimize/restore (%d)", A.explorerW);
    CHECK(A.resultsH == 332, "results is still 332 after minimize/restore (%d)", A.resultsH);
}

/* ---------------- a real small window still clamps (not a blanket) -- */
/* A size above the floor but too small for the dragged explorer must still clamp
   it: a bogus size must not reach the layout, and a real small window must still
   be laid out. */
static void test_real_small_window_still_clamps(void) {
    app_init(1280, 800);
    A.explorerW = 420;
    A.resultsSet = 1;
    ui_resize(&A, 500, 800);        /* above the 200 floor, below the 560 clamp knee */
    CHECK(A.explorerW == 160, "a real 500px window still clamps the explorer to its floor (%d)", A.explorerW);
}

int main(void) {
    test_dragged_splits_survive_resize();
    test_bogus_size_leaves_splits_alone();
    test_minimize_restore_keeps_splits();
    test_real_small_window_still_clamps();
    printf("%s: %d checks, %d failures\n", fails ? "FAIL" : "ok", checks, fails);
    return fails ? 1 : 0;
}