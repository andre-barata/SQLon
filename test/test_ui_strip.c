/* SQLon - tests for the scrollable row (libs/ui/ui_strip.h): the end
   arrows, the scroll offset and the presses that move it. The offset
   arithmetic is pure; the arrow paint needs the text engine, which this suite
   defines NG_TEXT_IMPL for the way test_fieldui.c does, and links no libui.a -
   the same rule test_ui_scroll.c follows. */
#define _POSIX_C_SOURCE 200809L
#define UI_STRIP_IMPL
#define NG_RES_IMPL
#define NG_TEXT_IMPL

#include <stdio.h>

#include "ng_res.h"
#include "ng_text.h"
#include "ui_strip.h"

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void test_geom(void) {
    /* Zeroed: ui_strip_geom clamps the offset the struct already carries (the
       stale-frame contract), so the test struct must start defined. On an
       uninitialized stack s.off is whatever garbage the toolchain left in the
       slot - and which garbage, toolchain to toolchain. */
    ui_strip s = {0};

    /* a row that fits: no arrows, no range */
    ui_strip_geom(&s, 0, 30, 100, 30, 50);
    CHECK(s.aw == 0 && s.max == 0, "a row that fits gets no arrows and no range");
    CHECK(ui_strip_x(&s) == 0, "with no arrows the content starts at the row's edge: %d", ui_strip_x(&s));

    /* a row that overflows: the arrows take their room out of the view before
       the range is measured - 100 px of row, two 18 px arrows, 64 px visible */
    ui_strip_geom(&s, 0, 30, 100, 30, 300);
    CHECK(s.aw == UI_STRIP_ARROW, "an overflowing row grows arrows: %d, want %d", s.aw, UI_STRIP_ARROW);
    CHECK(s.max == 300 - 64, "the range is measured against the arrow-shrunk view: %d, want %d", s.max, 300 - 64);
    CHECK(ui_strip_x(&s) == UI_STRIP_ARROW, "the content starts inside the left arrow: %d", ui_strip_x(&s));

    /* an offset a frame ahead of the re-measure clamps into the new range */
    s.off = 500;
    ui_strip_geom(&s, 0, 30, 100, 30, 300);
    CHECK(s.off == s.max, "a stale offset clamps to the range's end: %d, want %d", s.off, s.max);
    s.off = -5;
    ui_strip_geom(&s, 0, 30, 100, 30, 300);
    CHECK(s.off == 0, "a negative offset clamps to the start: %d", s.off);

    /* a view too narrow for two arrows keeps 24 px of view rather than going
       negative */
    ui_strip_geom(&s, 0, 30, 10, 30, 300);
    CHECK(s.max == 300 - 24, "a tiny view floors at 24 px: %d, want %d", s.max, 300 - 24);
}

static void test_arrow_hit(void) {
    ui_strip s = {0};
    ui_strip_geom(&s, 0, 30, 100, 30, 300);      /* arrows at 0..18 and 82..100 */

    CHECK(ui_strip_arrow(&s, 5, 40) == 0, "the left arrow region answers 0");
    CHECK(ui_strip_arrow(&s, 95, 40) == 1, "the right arrow region answers 1");
    CHECK(ui_strip_arrow(&s, 50, 40) == -1, "the middle of the row is not an arrow");
    CHECK(ui_strip_arrow(&s, 5, 10) == -1, "a press above the row is not an arrow");
    CHECK(ui_strip_arrow(&s, 5, 70) == -1, "a press below the row is not an arrow");

    /* a row that fits has no arrows to hit */
    ui_strip_geom(&s, 0, 30, 100, 30, 50);
    CHECK(ui_strip_arrow(&s, 5, 40) == -1, "a row without arrows has no arrow regions");
}

static void test_move_show(void) {
    ui_strip s = {0};
    ui_strip_geom(&s, 0, 30, 100, 30, 400);      /* arrows 18 px, max 336 */

    /* one press moves one step, clamped into the range */
    s.step = 25;
    ui_strip_move(&s, s.step);
    CHECK(s.off == 25, "a press right moves one step: %d, want 25", s.off);
    ui_strip_move(&s, -1000);
    CHECK(s.off == 0, "moving past the start clamps: %d, want 0", s.off);
    ui_strip_move(&s, 1000);
    CHECK(s.off == s.max, "moving past the end clamps: %d, want %d", s.off, s.max);

    /* bring an item past the right edge in with the least movement: its right
       edge lands on the right arrow's inner edge */
    s.off = 0;
    ui_strip_show(&s, 200, 20);                  /* spans 200..220 unscrolled */
    CHECK(s.off == 138, "an item past the right edge scrolls the least that shows it: %d, want 138", s.off);
    CHECK(200 - s.off + 20 == s.view - s.aw, "the item's right edge meets the right arrow");

    /* an item scrolled out past the left edge comes back the same way */
    s.off = 38;
    ui_strip_show(&s, 20, 20);
    CHECK(s.off == 2, "an item before the left edge scrolls back to it: %d, want 2", s.off);
    CHECK(20 - s.off == s.aw, "the item's left edge meets the left arrow");

    /* an item already inside moves nothing */
    s.off = 100;
    ui_strip_show(&s, 150, 20);
    CHECK(s.off == 100, "a visible item does not move the row: %d, want 100", s.off);

    /* follow only reacts to a change of choice */
    s.lastItem = 3;
    ui_strip_follow(&s, 3, 500, 20);
    CHECK(s.off == 100, "follow ignores the same item twice: %d, want 100", s.off);
    ui_strip_follow(&s, 4, 300, 20);
    CHECK(s.off == 238, "follow shows a newly chosen item: %d, want 238", s.off);
    CHECK(s.lastItem == 4, "follow records the choice it acted on");
}

static void test_press(void) {
    ui_strip s = {0};
    ui_strip_geom(&s, 0, 30, 100, 30, 400);
    s.step = 25;

    CHECK(ui_strip_press(&s, 95, 40) == 1, "a press on the right arrow is taken");
    CHECK(s.off == 25, "the right arrow scrolls forward: %d, want 25", s.off);
    CHECK(ui_strip_press(&s, 5, 40) == 1, "a press on the left arrow is taken");
    CHECK(s.off == 0, "the left arrow scrolls back: %d, want 0", s.off);
    CHECK(ui_strip_press(&s, 50, 40) == 0, "a press in the row's middle is left to the row");
    CHECK(s.off == 0, "the row's middle moves nothing: %d, want 0", s.off);
}

int main(void) {
    test_geom();
    test_arrow_hit();
    test_move_show();
    test_press();
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}