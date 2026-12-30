/* SQLon - tests for the scroll bar widget (libs/ui/ui_scrollbar.h): the
   track-and-thumb geometry, the press hit test and the drag-to-offset
   conversion. Pure arithmetic on the paint side (ui_bar_draw needs a GPU and
   the app's session suite covers it), so the suite defines the
   UI_SCROLLBAR_IMPL gate itself and links no libui.a, the same rule
   test_ui_scroll.c follows. */
#define UI_SCROLLBAR_IMPL

#include <stdio.h>

#include "ui_scrollbar.h"

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void test_calc(void) {
    ui_bar b;

    /* content that fits: no bar at all */
    ui_bar_calc(&b, 100, 0, 200, 0, 150, 200, 0);
    CHECK(!b.on, "content under the view gets no bar");
    CHECK(b.horiz == 0, "vertical bar keeps horiz clear");

    /* the thumb is the content's fraction of the track, and the offset scales
       with it: 200 of 1000 in a 200 px track is a 40 px thumb */
    ui_bar_calc(&b, 100, 0, 200, 0, 1000, 200, 0);
    CHECK(b.on && b.tl == 40, "thumb is view/content of the span: %d, want 40", b.tl);
    CHECK(b.t0 == 0, "offset 0 puts the thumb at the track's start: %d", b.t0);
    ui_bar_calc(&b, 100, 0, 200, 0, 1000, 200, 400);
    CHECK(b.t0 == 80, "offset half the range puts the thumb half way: %d, want 80", b.t0);
    ui_bar_calc(&b, 100, 0, 200, 0, 1000, 200, 800);
    CHECK(b.t0 == 160 && b.t0 + b.tl == 200,
          "offset at the end puts the thumb at the track's end: %d+%d", b.t0, b.tl);

    /* a position a frame behind a re-measure clamps inside the track rather
       than past its end */
    ui_bar_calc(&b, 100, 0, 200, 0, 1000, 200, 5000);
    CHECK(b.t0 == 160, "an offset past the range clamps to the end: %d, want 160", b.t0);
    ui_bar_calc(&b, 100, 0, 200, 0, 1000, 200, -50);
    CHECK(b.t0 == 0, "an offset before the start clamps to the start: %d, want 0", b.t0);

    /* a thumb you cannot grab is not a thumb: 100 of 10000 in 200 px is 2 px,
       floored at 20 */
    ui_bar_calc(&b, 100, 0, 200, 0, 10000, 100, 0);
    CHECK(b.tl == 20, "a tiny thumb floors at 20 px: %d, want 20", b.tl);

    /* the horizontal bar swaps its axes */
    ui_bar_calc(&b, 0, 300, 400, 1, 1000, 200, 0);
    CHECK(b.w == 400 && b.h == UI_BAR_W, "horizontal bar takes the span across: %dx%d", b.w, b.h);
    CHECK(b.tl == 80, "horizontal thumb is the same fraction: %d, want 80", b.tl);
}

static void test_grab(void) {
    /* a vertical bar at x=100, y=0, 200 px tall, thumb at 80..120 */
    ui_bar b = { 1, 100, 0, UI_BAR_W, 200, 80, 40, 0 };

    CHECK(ui_bar_grab(&b, 104, 100) == 0, "a press on the thumb drags it");
    CHECK(ui_bar_grab(&b, 104, 50) == 1, "a press on the track pages towards it");
    CHECK(ui_bar_grab(&b, 104, 150) == 1, "a press past the thumb pages the other way");
    CHECK(ui_bar_grab(&b, 90, 100) == -1, "a press UI_BAR_GRAB px outside misses");
    CHECK(ui_bar_grab(&b, 96, 100) == 0, "the grab margin itself still reaches the bar");
    CHECK(ui_bar_grab(&b, 104, 300) == -1, "a press past the bar's end misses");

    /* an off bar takes nothing */
    ui_bar off = { 0, 100, 0, UI_BAR_W, 200, 0, 0, 0 };
    CHECK(ui_bar_grab(&off, 104, 100) == -1, "an invisible bar takes no press");

    /* the horizontal bar answers on its own axes */
    ui_bar h = { 1, 0, 300, 400, UI_BAR_W, 80, 40, 1 };
    CHECK(ui_bar_grab(&h, 100, 302) == 0, "horizontal: a press on the thumb drags it");
    CHECK(ui_bar_grab(&h, 200, 302) == 1, "horizontal: a press on the track pages");
    CHECK(ui_bar_grab(&h, 500, 302) == -1, "horizontal: a press past the end misses");
}

static void test_scroll(void) {
    /* a vertical bar 200 px tall with a 40 px thumb: 160 px of travel for
       800 px of content */
    ui_bar b = { 1, 100, 0, UI_BAR_W, 200, 80, 40, 0 };
    int s;

    s = ui_bar_scroll(&b, 100, 0, 1000, 200);
    CHECK(s == 500, "the thumb's position scales into the content: %d, want 500", s);
    /* the grab offset follows the pointer: closing 10 px into the thumb and
       dragging 10 px is the same t0 */
    s = ui_bar_scroll(&b, 110, 10, 1000, 200);
    CHECK(s == 500, "the grab offset keeps the thumb under the pointer: %d, want 500", s);
    /* past the ends: the clamped t0 gives the ends of the range */
    s = ui_bar_scroll(&b, 1000, 0, 1000, 200);
    CHECK(s == 800, "a drag past the end gives the last offset: %d, want 800", s);
    s = ui_bar_scroll(&b, -100, 0, 1000, 200);
    CHECK(s == 0, "a drag before the start gives the first offset: %d, want 0", s);
}

int main(void) {
    test_calc();
    test_grab();
    test_scroll();
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}