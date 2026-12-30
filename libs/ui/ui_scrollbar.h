/*
SQLon - ui_scrollbar.h
The scroll bar widget: the track-and-thumb geometry, the paint, the press hit
test and the drag-to-offset conversion, in one place for every pane that owns a
scroll offset (the editor's two, the grid's two, the messages list's one). It
lived in the app's ui_misc.h as static helpers; the arithmetic and the drawing
carry no SQLon knowledge - which widget the offset belongs to, and what the
content is, arrive as arguments - so it is toolkit, and belongs here.

The bargain the widget makes with its owners: the geometry is computed while
painting and read back by the input code on the next frame, so the thumb tracks
the content without the layout tree having to know scroll bars exist. The drag
keeps its own grab offset (`barGrab` in the app) so the thumb does not jump to
centre itself under the pointer mid-drag - see ui_bar_scroll.

Not here: the wheel step and the keep-visible nudge (ui_scroll.h, pure clamp
arithmetic with no bar to draw), and the tab rows' arrow strip (ui_strip.h -
a row that scrolls sideways with end arrows, not a bar).

Gate rule: DOC.md. Gate UI_SCROLLBAR_IMPL; libs/ui/ui.c defines it for the app.
*/
#ifndef UI_SCROLLBAR_H
#define UI_SCROLLBAR_H

#include "ng_common.h"
#include "ng_config.h"
#include "ng_gpu.h"

#define UI_BAR_W     8                      /* visible width of the track        */
#define UI_BAR_GRAB  4                      /* how far outside a press still grabs */

/* A scroll bar belongs to the widget that owns the scroll offset: its geometry is
   computed while painting and read back by the input code on the next frame. The
   thumb is kept as an offset along the axis, so one struct and one set of helpers
   serves a vertical bar and a horizontal one. */
typedef struct { int on, x, y, w, h; int t0, tl; int horiz; } ui_bar;

/* ---- declarations ----------------------------------------------------------
   span = length of the track along its axis. The thumb is the content's
   fraction of the track, never less than 20 px, and a position outside the
   range clamps the thumb inside the track rather than past its end. */
void ui_bar_calc(ui_bar* b, int x, int y, int span, int horiz,
                 int content, int view, int pos);

/* The paint: a translucent track, then the thumb - accent while it is being
   dragged, the faint text colour at rest. */
void ui_bar_draw(ng_gpu* g, const ui_bar* b, int dragging);

/* -1 = the press is not on the bar; 0 = on the thumb (drag it);
   1 = on the track (page towards the click) */
int ui_bar_grab(const ui_bar* b, int x, int y);

/* Where dragging puts the scroll offset: `grab` is how far into the thumb the
   pointer closed on, so the thumb does not jump to centre itself under the
   pointer mid-drag. */
int ui_bar_scroll(const ui_bar* b, int coord, int grab, int content, int view);

/* ---------------------------------------------------------- implementation ---- */
#ifdef UI_SCROLLBAR_IMPL
#ifndef UI_SCROLLBAR_IMPL_DONE
#define UI_SCROLLBAR_IMPL_DONE

void ui_bar_calc(ui_bar* b, int x, int y, int span, int horiz,
                 int content, int view, int pos) {
    b->on = 0; b->t0 = 0; b->tl = 0; b->horiz = horiz;
    b->x = x; b->y = y;
    b->w = horiz ? span : UI_BAR_W;
    b->h = horiz ? UI_BAR_W : span;
    if (content <= view || view <= 0 || span <= 0) return;
    int tl = (int)((double)span * (double)view / (double)content);
    if (tl < 20) tl = 20;                     /* a thumb you cannot grab is not a thumb */
    if (tl > span) tl = span;
    int room = span - tl, maxs = content - view;
    /* A position outside the range puts the thumb outside its own track - drawn
       over whatever sits past the bar's end - whenever a caller hands a scroll
       offset that a frame behind a re-measure. The track is the container and
       the thumb is its content: it stays inside whatever the caller passed. */
    if (pos < 0) pos = 0;
    if (pos > maxs) pos = maxs;
    b->t0 = maxs > 0 ? (int)((double)room * (double)pos / (double)maxs) : 0;
    b->tl = tl;
    b->on = 1;
}

void ui_bar_draw(ng_gpu* g, const ui_bar* b, int dragging) {
    if (!b->on) return;
    ng_gpu_rect(g, b->x, b->y, b->w, b->h, (ng_color){0, 0, 0, 70});
    int tx = b->horiz ? b->x + b->t0 : b->x;
    int ty = b->horiz ? b->y : b->y + b->t0;
    ng_gpu_rect(g, tx, ty, b->horiz ? b->tl : b->w, b->horiz ? b->h : b->tl,
                dragging ? th_accent : th_text_faint);
}

/* -1 = the press is not on the bar; 0 = on the thumb (drag it);
   1 = on the track (page towards the click) */
int ui_bar_grab(const ui_bar* b, int x, int y) {
    if (!b->on) return -1;
    if (b->horiz) {
        if (y < b->y - UI_BAR_GRAB || y > b->y + b->h + UI_BAR_GRAB) return -1;
        if (x < b->x || x > b->x + b->w) return -1;
        return (x >= b->x + b->t0 && x <= b->x + b->t0 + b->tl) ? 0 : 1;
    }
    if (x < b->x - UI_BAR_GRAB || x > b->x + b->w + UI_BAR_GRAB) return -1;
    if (y < b->y || y > b->y + b->h) return -1;
    return (y >= b->y + b->t0 && y <= b->y + b->t0 + b->tl) ? 0 : 1;
}

int ui_bar_scroll(const ui_bar* b, int coord, int grab, int content, int view) {
    int span = b->horiz ? b->w : b->h;
    int start = b->horiz ? b->x : b->y;
    int room = span - b->tl;
    if (room <= 0) return 0;
    int t0 = ng_clamp(coord - start - grab, 0, room);
    return (int)(((double)t0 / (double)room) * (double)ng_max(content - view, 0));
}

#endif /* UI_SCROLLBAR_IMPL_DONE */
#endif /* UI_SCROLLBAR_IMPL */

#endif /* UI_SCROLLBAR_H */