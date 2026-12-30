/*
SQLon - ui_strip.h
The scrollable row: a row of things wider than the window it sits in (the query
tab strip, the result-set tab row) with one owner for the scroll offset, the end
arrows and their presses. It lived in the app's ui_misc.h as static helpers; the
offset arithmetic, the arrow hit regions and the arrow paint carry no SQLon
knowledge - which row scrolls, and by how much one press moves - arrive as
arguments - so it is toolkit, and belongs here.

Like the scroll bars (ui_scrollbar.h), the geometry is computed while painting
and read by input the frame after, so nothing has to know the layout in advance.
Two copies of that arithmetic would scroll one row and not the other, which is
why both tab rows ask this one manager.

Not here: the wheel step and the keep-visible nudge (ui_scroll.h), and the
scroll bar widget itself (ui_scrollbar.h).

Gate rule: DOC.md. Gate UI_STRIP_IMPL; libs/ui/ui.c defines it for the app.
*/
#ifndef UI_STRIP_H
#define UI_STRIP_H

#include "ng_common.h"
#include "ng_config.h"
#include "ng_gpu.h"
#include "ng_text.h"

#define UI_STRIP_ARROW 18             /* the width of a "<" or a ">" */

typedef struct {
    int off;                          /* px the row has been shifted left, 0..max */
    int max;                          /* the end of the range */
    int content, view;                /* what the row holds; what it can show */
    int x, y, h;                      /* where the row is; the arrows sit at its ends */
    int aw;                           /* arrow width: UI_STRIP_ARROW when overflowing */
    int hot;                          /* which arrow the pointer is over, -1 neither */
    int lastItem;                     /* what the row was last made to show */
    int step;                         /* px one arrow press moves: one thing, usually */
} ui_strip;

/* ---- declarations ----------------------------------------------------------
   The arrows take their room out of the row, so the viewable width shrinks
   before the range is measured: a row that grew arrows must not go on claiming
   the width they are standing in. */
void ui_strip_geom(ui_strip* s, int x, int y, int w, int h, int content);

/* Where the row's content starts, arrows and scroll accounted for. */
int ui_strip_x(const ui_strip* s);

/* Which arrow the pointer is over: 0 left, 1 right, -1 neither. The picture
   that highlights one and the click that acts on one ask this one function. */
int ui_strip_arrow(const ui_strip* s, int mx, int my);

/* Move the offset by `step`, clamped into the range. */
void ui_strip_move(ui_strip* s, int step);

/* Bring one thing into the row with the least movement: the row follows what
   was just chosen. itemX is where the thing is drawn unscrolled - inside the
   arrows, not the row's bare edge, which would put the current tab's close box
   under the arrow. */
void ui_strip_show(ui_strip* s, int itemX, int itemW);

/* Bring the row around to the thing that was just chosen - but only when the
   choice changed. A row that re-centres itself on the current item every frame
   cannot be scrolled away from it, so the three tabs at the end you are looking
   at would stay forever out of reach. */
void ui_strip_follow(ui_strip* s, int item, int itemX, int itemW);

/* The arrows, drawn the same way in every row: an affordance drawn twice
   differently is two affordances. The face is the panel either way, as every
   other button in the theme looks at rest, so the frame says "press me"; the
   glyph is the UI font's "<" or ">". */
void ui_strip_arrow_draw(ng_gpu* g, ng_text* t, const ui_strip* s, int which, int hot);

/* The arrow owns the ends of its row. A tab that has scrolled under an arrow
   yields to it - otherwise the arrow is a picture nobody can press, and the tab
   under it answers a click that was aimed at scrolling. Returns 1 when an
   arrow took the press. */
int ui_strip_press(ui_strip* s, int mx, int my);

/* ---------------------------------------------------------- implementation ---- */
#ifdef UI_STRIP_IMPL
#ifndef UI_STRIP_IMPL_DONE
#define UI_STRIP_IMPL_DONE

void ui_strip_geom(ui_strip* s, int x, int y, int w, int h, int content) {
    s->x = x; s->y = y; s->h = h; s->content = content; s->view = w;
    s->aw = (content > w) ? UI_STRIP_ARROW : 0;
    int vis = w - 2 * s->aw;
    if (vis < 24) vis = 24;
    s->max = content - vis;
    if (s->max < 0) s->max = 0;
    if (s->off > s->max) s->off = s->max;
    if (s->off < 0) s->off = 0;
}

int ui_strip_x(const ui_strip* s) { return s->x + s->aw - s->off; }

int ui_strip_arrow(const ui_strip* s, int mx, int my) {
    if (!s->aw || my < s->y || my >= s->y + s->h) return -1;
    if (mx >= s->x && mx < s->x + s->aw) return 0;
    if (mx >= s->x + s->view - s->aw && mx < s->x + s->view) return 1;
    return -1;
}

void ui_strip_move(ui_strip* s, int step) {
    s->off += step;
    if (s->off < 0) s->off = 0;
    if (s->off > s->max) s->off = s->max;
}

void ui_strip_show(ui_strip* s, int itemX, int itemW) {
    int left = s->x + s->aw, right = s->x + s->view - s->aw;
    int cur1 = itemX - s->off + itemW;
    if (cur1 > right) s->off = ng_min(s->max, s->off + (cur1 - right));
    int cur0 = itemX - s->off;
    if (cur0 < left) s->off = ng_max(0, s->off - (left - cur0));
}

void ui_strip_follow(ui_strip* s, int item, int itemX, int itemW) {
    if (item == s->lastItem) return;
    s->lastItem = item;
    ui_strip_show(s, itemX, itemW);
}

void ui_strip_arrow_draw(ng_gpu* g, ng_text* t, const ui_strip* s, int which, int hot) {
    int x = which ? s->x + s->view - s->aw : s->x;
    ng_gpu_rect(g, x, s->y, s->aw, s->h, hot ? th_panel_hi : th_panel);
    /* the face is the panel either way, as every other button here looks at rest, so
       the frame says "press me". Without it the arrow reads as a control in the
       answer row (darker panel behind) and a stray glyph in the query row (on the
       strip's own colour): one affordance drawn twice, differently. */
    ng_gpu_rect(g, x, s->y, s->aw, 1, th_border);
    ng_gpu_rect(g, x, s->y + s->h - 1, s->aw, 1, th_border);
    ng_gpu_rect(g, x, s->y, 1, s->h, th_border);
    ng_gpu_rect(g, x + s->aw - 1, s->y, 1, s->h, th_border);
    int lh = ng_text_line_height(t, NG_FONT_UI, NG_UI_FONT_SIZE);
    ng_text_draw(g, t, NG_FONT_UI, NG_UI_FONT_SIZE, x + 5, s->y + (s->h - lh) / 2,
                 which ? ">" : "<", hot ? th_text_bright : th_text_dim, 0);
}

int ui_strip_press(ui_strip* s, int mx, int my) {
    int arrow = ui_strip_arrow(s, mx, my);
    if (arrow < 0) return 0;
    ui_strip_move(s, arrow ? s->step : -s->step);
    return 1;
}

#endif /* UI_STRIP_IMPL_DONE */
#endif /* UI_STRIP_IMPL */

#endif /* UI_STRIP_H */