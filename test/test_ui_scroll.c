/* SQLon - tests for the two scroll clamps every scrolling pane shares
   (libs/ui/ui_scroll.h): the wheel step and the keep-visible nudge. Pure
   arithmetic, so the whole library is testable here with no GPU, no window and
   no fonts - the suite defines the UI_SCROLL_IMPL gate itself and links no
   libui.a, the same rule test_field.c follows. */
#define UI_SCROLL_IMPL

#include <stdio.h>

#include "ui_scroll.h"

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void test_wheel(void) {
    /* one turn is three rows of rowH; the sign is the direction the content moves */
    int s = 100;
    ui_scroll_wheel(&s, 1, 10, 1000, 200);
    CHECK(s == 70, "wheel down by one turn: %d, want 70", s);
    ui_scroll_wheel(&s, -1, 10, 1000, 200);
    CHECK(s == 100, "wheel back up by one turn: %d, want 100", s);

    /* the clamps: nothing above the top, nothing past the last full page */
    s = 0;
    ui_scroll_wheel(&s, 1, 10, 1000, 200);
    CHECK(s == 0, "wheel up at the top stays: %d, want 0", s);
    s = 795;
    ui_scroll_wheel(&s, -1, 10, 1000, 200);
    CHECK(s == 800, "wheel down clamps to content - view: %d, want 800", s);

    /* content shorter than the window: no scroll exists at all */
    s = 0;
    ui_scroll_wheel(&s, -1, 10, 150, 200);
    CHECK(s == 0, "wheel with content under the window stays: %d, want 0", s);
}

static void test_keep(void) {
    /* above the window: pulled up to the item's top, by the least that shows it */
    int s = 100;
    ui_scroll_keep(&s, 60, 20, 200);
    CHECK(s == 60, "keep pulls up to an item above: %d, want 60", s);

    /* below the window: pushed down until the item's bottom is the window's bottom */
    s = 0;
    ui_scroll_keep(&s, 250, 20, 200);
    CHECK(s == 70, "keep pushes down to an item below: %d, want 70", s);

    /* already inside: the pixels stay put */
    s = 100;
    ui_scroll_keep(&s, 150, 20, 200);
    CHECK(s == 100, "keep leaves a visible item alone: %d, want 100", s);

    /* an item taller than the window still gets its top into view, not its middle */
    s = 0;
    ui_scroll_keep(&s, 500, 300, 200);
    CHECK(s == 600, "keep scrolls a tall item to its bottom edge: %d, want 600", s);
}

int main(void) {
    test_wheel();
    test_keep();
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}