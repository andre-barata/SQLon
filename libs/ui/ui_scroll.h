/*
SQLon - ui_scroll.h
The two clamps every scrolling pane ends up writing by hand: the wheel step and
the keep-visible nudge. The explorer, the results grid and the message pane each
kept their own copy - the same `clamp(scroll - lines*row*3, 0, content - view)`
and the same pull-up-if-above / push-down-if-below - differing only in which
counter and content height they passed. Arithmetic, row-height rule (three rows
per wheel turn) and the grid's header inset are the same everywhere.

Not here: the grid's horizontal keep-visible (walks column widths against the
selected column's right edge - one site's business) and the strip rows (tabs,
answer tabs), which have their own offset manager in ui_strip.h - arrow regions
and per-row step widths no pane shares.

Gate rule: DOC.md. Gate UI_SCROLL_IMPL; libs/ui/ui.c defines it for the app.
*/
#ifndef UI_SCROLL_H
#define UI_SCROLL_H

#include "ng_common.h"

/* ---- declarations -----------------------------------------------------------
   Wheel: move `*scroll` by `lines` rows of `rowH` pixels (three rows per turn,
   the app's step), clamped into [0, content - view]. Returns the new offset. */
void ui_scroll_wheel(int* scroll, int lines, int rowH, int content, int viewH);

/* Keep-visible: nudge `*scroll` by the least that brings the item [y0, y0 +
   itemH) into the window [scroll, scroll + viewH). The item's own pixels stay
   put when it already fits; only a scroll that cannot show it moves. Returns
   the new offset. */
void ui_scroll_keep(int* scroll, int y0, int itemH, int viewH);

/* ---------------------------------------------------------- implementation ---- */
#ifdef UI_SCROLL_IMPL
#ifndef UI_SCROLL_IMPL_DONE
#define UI_SCROLL_IMPL_DONE

void ui_scroll_wheel(int* scroll, int lines, int rowH, int content, int viewH) {
    *scroll = ng_clamp(*scroll - lines * rowH * 3, 0, ng_max(content - viewH, 0));
}

void ui_scroll_keep(int* scroll, int y0, int itemH, int viewH) {
    if (y0 < *scroll) *scroll = y0;
    else if (y0 + itemH > *scroll + viewH) *scroll = y0 + itemH - viewH;
}

#endif /* UI_SCROLL_IMPL_DONE */
#endif /* UI_SCROLL_IMPL */

#endif /* UI_SCROLL_H */