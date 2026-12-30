/* SQLon - ui_grid.h
   the results grid and its scroll bars. One TU, included by ui.h; a section
   may call what is defined above it. */

/* ------------------------------------------------------------- grid ------- */
/* Measurement, sort and paging: the ui_grid_* functions live here so they are
   in one file. ui_grid_measure and ui_grid_stream stay forward-declared in
   ui_misc.h, whose frame code calls them before this file is included. */

/* The display form of a cell: every CR, LF or CRLF becomes a single space.
   The grid paints one line per cell and the painter stops at a line break, so
   a value holding one has its lines folded here, before the paint or the
   measure sees it. The clipboard keeps the raw text - this fold belongs to
   the paint and to the measure that feeds the paint its column widths, so
   the two can never disagree about what fits. The caller owns `buf`: the
   fold keeps no state of its own, so a measure nested inside a paint cannot
   overwrite the cell being drawn. A cell longer than `cap` is truncated. */
static void ui_grid_disp(const char* s, char* buf, size_t cap) {
    if (!buf || cap == 0) return;
    if (!s) { buf[0] = 0; return; }
    size_t o = 0;
    for (const unsigned char* p = (const unsigned char*)s; *p; p++) {
        if (*p == '\r' || *p == '\n') {
            if (o + 1 < cap) buf[o++] = ' ';
            while (*p == '\r' || *p == '\n') p++;
            if (!*p) break;
            p--;                       /* CRLF is one break, not two spaces */
        } else if (o + 1 < cap) buf[o++] = (char)*p;
    }
    buf[o] = 0;
}

NG_MAYBE_UNUSED static void ui_grid_measure(sqlo_app* a) {
    ui_tab* t = ui_cur(a);
    a->ncols = 0;
    if (!t || ui_set(t)->ncols <= 0) return;
    const dat_result* r = ui_set(t);
    int n = r->nrows;
    a->ncols = r->ncols + 1;
    a->colW[0] = ng_max(36, 14 + ng_text_advance(a->txt, NG_FONT_MONO, NG_GRID_FONT_SIZE, "99999", 0));
    /* The fold of every sample cell goes through one heap buffer of this
       pass, not a static the paint also used. OOM is not fatal: the samples
       are skipped and each column keeps the width its name and type ask for. */
    char* disp = (char*)malloc(NG_SQL_MAXLEN);
    for (int c = 0; c < r->ncols; c++) {
        /* advance, not ink: cells are drawn left-aligned in a clipped box */
        int wd = ng_text_advance(a->txt, NG_FONT_UI, NG_GRID_FONT_SIZE, r->colName[c], 0);
        if (disp) {
            int samples = ng_min(n, 128);
            for (int i = 0; i < samples; i++) {
                ui_grid_disp(dat_result_cell(r, i, c), disp, NG_SQL_MAXLEN);
                int w2 = ng_text_advance(a->txt, NG_FONT_MONO, NG_GRID_FONT_SIZE, disp, 640);
                if (w2 > wd) wd = w2;
            }
        }
        if (r->colType[c][0]) {
            int w3 = ng_text_advance(a->txt, NG_FONT_UI, NG_GRID_FONT_SIZE - 2, r->colType[c], 0);
            if (w3 + 24 > wd) wd = w3 + 24;      /* room for the sort arrow */
        }
        a->colW[c + 1] = ng_clamp(wd + 18, 56, 640);
        if (t->colUser[c + 1]) a->colW[c + 1] = ng_clamp(t->colUser[c + 1], 32, 4000);
    }
    free(disp);
    a->gridDirty = 0;
}
static sqlo_app* gSortApp;
static int gSortCol, gSortDir;
NG_MAYBE_UNUSED static int ui_grid_cmp(const void* va, const void* vb) {
    int ia = *(const int*)va, ib = *(const int*)vb;
    const dat_result* r = ui_set(&gSortApp->tab[gSortApp->cur]);
    const char* x = dat_result_cell(r, ia, gSortCol);
    const char* y = dat_result_cell(r, ib, gSortCol);
    if (!x || !y) return 0;
    char* ex; char* ey;
    double dx = strtod(x, &ex), dy = strtod(y, &ey);
    int res;
    if (*x && *y && !*ex && !*ey) res = dx < dy ? -1 : (dx > dy ? 1 : 0);
    else res = ng_icmp(x, y);
    return gSortDir >= 0 ? res : -res;
}
NG_MAYBE_UNUSED static void ui_grid_sort_dir(sqlo_app* a, int col, int dir);
NG_MAYBE_UNUSED static void ui_grid_sort(sqlo_app* a, int col) { ui_grid_sort_dir(a, col, 0); }
NG_MAYBE_UNUSED static void ui_grid_sort_dir(sqlo_app* a, int col, int dir) {
    ui_tab* t = ui_cur(a);
    if (!t || col < 1 || col > ui_set(t)->ncols) return;
    a->sortDir = (dir == 0 && a->sortCol == col) ? -a->sortDir : (dir ? dir : 1);
    a->sortCol = col;

    /* A windowed answer is ordered by asking for it ordered: sorting the rows in
       hand would sort a page and label it sorted - the header arrow would describe
       the thousand rows this program holds, and the row two pages down would stay
       two pages down. `rowOrd` goes null: the order is the engine's from here on
       and the grid draws rows in the order they arrived. */
    if (ui_set(t)->stmt) {
        if (dat_db_page(&ui_db(a), ui_set(t), 0, NG_RESULT_PAGE, col - 1, a->sortDir < 0)) {
            free(a->rowOrd); a->rowOrd = NULL; a->rowOrdCap = 0;
            a->gridScrollY = 0; a->selRow = -1;
            ui_status(a, "Sorted by %s %s", ui_set(t)->colName[col - 1],
                      a->sortDir >= 0 ? "ascending" : "descending");
            return;
        }
        /* The engine refused - the objects are gone, or the answer's shape will not
           take an ORDER BY. Sorting the page is then the honest fallback: it is what
           this program has. */
    }

    int n = ui_set(t)->nrows;
    if (a->rowOrdCap < n) {
        free(a->rowOrd);
        a->rowOrd = (int*)malloc(sizeof(int) * (size_t)(n + 256));
        if (!a->rowOrd) { a->rowOrdCap = 0; return; }
        a->rowOrdCap = n + 256;
    }
    for (int i = 0; i < n; i++) a->rowOrd[i] = i;
    gSortApp = a; gSortCol = col - 1; gSortDir = a->sortDir;
    qsort(a->rowOrd, (size_t)n, sizeof(int), ui_grid_cmp);
    a->gridScrollY = 0;
    ui_status(a, "Sorted by %s %s", ui_set(t)->colName[col - 1], a->sortDir >= 0 ? "ascending" : "descending");
}
NG_MAYBE_UNUSED static int ui_grid_row_src(sqlo_app* a, int i) {
    return (a->sortCol > 0 && a->rowOrd) ? a->rowOrd[i] : i;
}

/* The grid draws a screenful, the engine hands over a window, and the two meet
   here: when the scroll has reached the last row this program holds and the
   answer is known to continue, ask for the next window.

   A million-row table therefore costs one window: a thousand rows and two
   milliseconds (numbers from a row benchmark, since removed). Fetched whole, the
   same table's first 100 000
   rows were 48 ms, 2.1 million allocations and 114 MB of cell text - before a
   single row was drawn, once per answer, up to eight answers at a time.

   One page per frame at most, and only while the bottom row is in view, so a
   dragged scroll bar fetches at the speed the drag moves. A refusal takes the
   answer off the pageable list: an answer whose tables have gone away under it
   is not coming back, and asking every frame would be a query per frame - the
   kind of bug that looks like a hung window. */
NG_MAYBE_UNUSED static int ui_grid_body_h(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_grid_stream(sqlo_app* a) {
    ui_tab* t = ui_cur(a);
    if (!t) return;
    dat_result* r = ui_set(t);
    if (r->ncols <= 0 || !r->stmt) return;
    if (r->nrows >= NG_MAX_RESULT_ROWS) return;      /* the wall, and the sentence says so */
    int more = r->pageTotal >= 0 ? (r->pageTotal > r->pageFirst + r->nrows) : r->truncated;
    if (!more) return;
    /* Measured here rather than read from a->gridMaxY: that number is refreshed when
       the scroll is clamped, which is not every frame, and a scroll sitting at a stale
       zero is indistinguishable from a scroll at the bottom of the rows. This asks the
       geometry the layout just settled and the record as it is now. */
    int maxScroll = ng_max(r->nrows * NG_TREE_ROW_H - ui_grid_body_h(a), 0);
    if (a->gridScrollY < maxScroll) return;           /* not at the end of what is held */
    if (!dat_db_more(&ui_db(a), r, a->sortCol > 0 ? a->sortCol - 1 : -1, a->sortDir < 0)) {
        free(r->stmt); r->stmt = NULL;
        r->pageTotal = r->pageFirst + r->nrows;       /* the best we know now */
    }
    a->gridDirty = 1;                                 /* new rows, new column widths */
}

/* The width the columns really occupy. The horizontal bar and the clamp on
   gridScrollX both come from this, so neither can disagree with the other. */
NG_MAYBE_UNUSED static int ui_grid_content_w(sqlo_app* a) {
    int w = 0;
    for (int c = 0; c < a->ncols; c++) w += a->colW[c];
    return w;
}
/* The grid's body: below the header, down to the bottom edge of the pane. The
   paint, the wheel clamp and the bar hit test all ask this the same question, so
   a thumb cannot be grabbable where the drawing never put it. */
NG_MAYBE_UNUSED static void ui_grid_geom(sqlo_app* a, ui_vm* self,
                                           int* bx, int* by, int* bw, int* bh) {
    int rh = NG_TREE_ROW_H;
    *bx = (int)self->x;
    *by = (int)self->y + rh + 4;
    *bw = (int)self->cw;
    *bh = (int)self->ch - (rh + 4);
    /* The row bar gets a band of its own at the bottom of the pane. Its track is
       translucent, so a row under it would show through, dimmed, with the thumb
       sliding across the middle of someone's last column; one bar width of rows
       is the price, charged here so
       the scroll range grows with it: the last row can be scrolled up out of the
       bar's band rather than ending under it.

       Whether the bar is wanted is a question about the columns, not the bar: it is
       wanted when the columns are wider than the pane. That is decidable before
       anything is drawn, which keeps this function free of a chicken-and-egg with
       the bar's own on/off flag. */
    if (ui_grid_content_w(a) > *bw) *bh -= UI_BAR_W;
    if (*bh < 0) *bh = 0;
}

/* Both grid offsets stay inside the rows and columns that exist. Called after
   anything moves them - wheel, drag, caret navigation, a sort - because an
   out-of-range scroll leaves the grid drawing blank space it has no data for. */
/* The height the rows are actually drawn into - the viewport the thumb's length
   is a fraction of. Not the same as the bar's track, which gives away 8 px at
   the corner when both bars are up. */
NG_MAYBE_UNUSED static int ui_grid_body_h(sqlo_app* a) {
    ui_vm* n = ui_node(a, "results");
    if (!n) return 0;
    int bx, by, bw, bh;
    ui_grid_geom(a, n, &bx, &by, &bw, &bh);
    return bh;
}

NG_MAYBE_UNUSED static void ui_grid_clamp(sqlo_app* a) {
    ui_vm* n = ui_node(a, "results");
    ui_tab* t = ui_cur(a);
    if (!n || !t) { a->gridScrollX = a->gridScrollY = a->gridMaxX = a->gridMaxY = 0; return; }
    int bx, by, bw, bh;
    ui_grid_geom(a, n, &bx, &by, &bw, &bh);
    /* The end of each range is recorded, not only used: a test that wants to know
       whether a drag ran off the end asks about these, and re-deriving the range in
       the test would be a second opinion that agrees by construction. */
    a->gridMaxX = ng_max(ui_grid_content_w(a) - bw, 0);
    a->gridMaxY = ng_max(ui_set(t)->nrows * NG_TREE_ROW_H - bh, 0);
    a->gridScrollX = ng_clamp(a->gridScrollX, 0, a->gridMaxX);
    a->gridScrollY = ng_clamp(a->gridScrollY, 0, a->gridMaxY);
}

NG_MAYBE_UNUSED static void ui_draw_grid(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    ng_gpu* g = a->gpu;
    ui_tab* t = ui_cur(a);
    ng_gpu_rect(g, self->x, self->y, self->cw, self->ch, th_bg);
    if (!t || ui_set(t)->ncols <= 0) {
        const char* m = (t && t->ran) ? "No results returned."
                                      : "No results yet - press Ctrl+R or click Execute.";
        ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, self->x + 12, self->y + 12,
                       m, th_text_faint, self->cw - 24);
        return;
    }
    if (a->gridDirty) ui_grid_measure(a);
    const dat_result* r = ui_set(t);
    int rh = NG_TREE_ROW_H, hh = rh + 4;
    int n = ui_set(t)->nrows;

    /* The body is the pane minus the header minus the row bar's band, and the rows
       are drawn into that - not into the node, whose bottom 8 px are the bar's. */
    int bx, by, bw, bh;
    ui_grid_geom(a, self, &bx, &by, &bw, &bh);
    a->gridBodyY = by; a->gridBodyH = bh;
    int bodyEnd = by + bh;

    /* column separators run the full height of the body */
    for (int c = 0; c < a->ncols; c++) {
        float cx = self->x - a->gridScrollX;
        for (int k = 0; k < c; k++) cx += a->colW[k];
        if (cx > self->x + self->cw) break;
        ng_gpu_rect(g, cx + a->colW[c] - 1, self->y, 1, self->ch, th_gridline);
    }
    /* rows */
    int firstRow = ng_clamp(a->gridScrollY / rh, 0, ng_max(n - 1, 0));
    int lastRow = ng_min(n, firstRow + (int)(bh / rh) + 2);
    int lhM = ng_text_line_height(a->txt, NG_FONT_MONO, NG_GRID_FONT_SIZE);
    /* One heap buffer for the whole paint, as in ui_grid_measure: the fold
       keeps no state of its own, so this paint cannot collide with a measure
       nested inside it. OOM is not fatal: the raw cell is drawn instead (the
       painter stops at a line break, the pre-fold behaviour). */
    char* disp = (char*)malloc(NG_SQL_MAXLEN);
    for (int i = firstRow; i < lastRow; i++) {
        int src = ui_grid_row_src(a, i);
        float yy = self->y + hh + (float)(i * rh - a->gridScrollY);
        if (yy >= bodyEnd) break;
        if (yy + rh < self->y) continue;
        if (i % 2) ng_gpu_rect(g, self->x, yy, self->cw, rh, th_row_alt);
        if (i == a->selRow) ng_gpu_rect(g, self->x, yy, self->cw, rh,
                                          a->focus == UI_FOCUS_GRID ? th_sel : th_sel_dim);
        float cx = self->x - a->gridScrollX;
        /* The advance belongs to the same step as the index. Written as
           "c++, cx += colW[c]" the increment runs first and the add reads the
           *next* column's width, which put every cell one column to the right of
           the line that names it and pushed the last column out of the pane. */
        for (int c = 0; c < a->ncols; cx += a->colW[c++]) {
            if (cx + a->colW[c] < self->x) continue;
            if (cx > self->x + self->cw) break;
            if (c == 0) {
                char num[16];
                snprintf(num, sizeof(num), "%d", i + 1);
                int tw = ng_text_width(a->txt, NG_FONT_MONO, NG_GRID_FONT_SIZE, num, 0);
                float nx = ng_max(cx + a->colW[0] - tw - 8, self->x + 4);
                ng_text_draw(g, a->txt, NG_FONT_MONO, NG_GRID_FONT_SIZE, nx,
                               yy + (rh - lhM) / 2, num, th_text_faint, a->colW[0] - 4);
                continue;
            }
            int isNull = dat_result_is_null(r, src, c - 1);
            float px = cx + 7;
            /* The active cell's own shade goes under its text, never over it: an
               opaque rectangle laid down after the glyphs is a cell that has lost
               its text. The outline can stay last,
               because a border has no interior to hide anything behind. When the
               grid holds focus the shade coincides with the row band's colour and
               adds nothing to the image; it is still drawn, because off focus the
               row band dims and this shade is what keeps the active cell marked. */
            if (i == a->selRow && c == a->selCol)
                ng_gpu_rect(g, cx + 1, yy, a->colW[c] - 2, rh, th_sel);
            /* Clip the text to its own cell. Nudging x into the viewport instead
               made a cell that has scrolled partly out draw on
               top of its neighbour. Only cells that touch the viewport edge need
               a scissor, so fully visible cells keep the fast path. */
            float cl = ng_max(cx, self->x), cr = ng_min(cx + a->colW[c], self->x + self->cw);
            if (cr - cl < 6) continue;
            int clip = (cx < self->x || cx + a->colW[c] > self->x + self->cw);
            if (clip) { ng_gpu_clip_push(g); ng_gpu_clip_intersect(g, (int)cl, (int)yy, (int)(cr - cl), rh); }
            const char* cellTxt;
            if (isNull) {
                cellTxt = "NULL";
            } else if (disp) {
                ui_grid_disp(dat_result_cell(r, src, c - 1), disp, NG_SQL_MAXLEN);
                cellTxt = disp;
            } else {
                const char* raw = dat_result_cell(r, src, c - 1);
                cellTxt = raw ? raw : "";
            }
            ng_text_draw(g, a->txt, NG_FONT_MONO, NG_GRID_FONT_SIZE, px, yy + (rh - lhM) / 2,
                           cellTxt, isNull ? th_text_faint : th_text, a->colW[c] - 14);
            if (clip) ng_gpu_clip_pop(g);
        }
    }
    /* header, painted over the top of the body */
    ng_gpu_rect_grad(g, self->x, self->y, self->cw, hh, th_header_top, th_header_bot);
    ng_gpu_rect(g, self->x, self->y + hh - 1, self->cw, 1, th_border);
    int lhU = ng_text_line_height(a->txt, NG_FONT_UI, NG_GRID_FONT_SIZE);
    float x0 = self->x - a->gridScrollX;
    for (int c = 0; c < a->ncols; c++) {
        float cw2 = a->colW[c];
        if (x0 + cw2 < self->x) { x0 += cw2; continue; }
        if (x0 > self->x + self->cw) break;
        if (c > 0) {
            float px = x0 + 7;
            int sorted = (a->sortCol == c);
            int budget = (int)cw2 - 14 - (sorted ? NG_ICON_SIZE + 4 : 0);
            /* same rule as the body: the header text belongs to its own cell */
            float cl = ng_max(x0, self->x), cr = ng_min(x0 + cw2, self->x + self->cw);
            if (cr - cl < 6) { x0 += cw2; continue; }
            int clip = (x0 < self->x || x0 + cw2 > self->x + self->cw);
            if (clip) { ng_gpu_clip_push(g); ng_gpu_clip_intersect(g, (int)cl, (int)self->y, (int)(cr - cl), hh); }
            ng_text_draw(g, a->txt, NG_FONT_UI, NG_GRID_FONT_SIZE, px, self->y + (hh - lhU) / 2,
                           r->colName[c - 1], th_text_bright, ng_max(budget, 0));
            if (sorted) {
                /* the sort arrow sits at the right edge of the header cell */
                float ax = x0 + cw2 - 7 - NG_ICON_SIZE;
                float maxAx = px + ng_text_advance(a->txt, NG_FONT_UI, NG_GRID_FONT_SIZE,
                                                     r->colName[c - 1], 0) + 4;
                if (ax < maxAx) ax = maxAx;
                ng_sprites_draw(g, a->spr, a->sortDir >= 0 ? SPR_SORT_ASC : SPR_SORT_DESC,
                                  ax, self->y + (hh - NG_ICON_SIZE) / 2, th_accent_hi);
            }
            if (clip) ng_gpu_clip_pop(g);
        }
        x0 += cw2;
    }
    /* the active cell's border, over everything in the body. The fill moved up
       into the row loop, under the text; only the outline is drawn here. */
    if (a->selRow >= 0 && a->selCol > 0 && a->selCol < a->ncols) {
        float cx = self->x - a->gridScrollX, cy = self->y + hh + (float)(a->selRow * rh - a->gridScrollY);
        for (int k = 0; k < a->selCol; k++) cx += a->colW[k];
        ng_gpu_round(g, cx + 0.5f, cy + 0.5f, a->colW[a->selCol] - 1, rh - 1.0f, 0,
                       (ng_color){0, 0, 0, 0}, (ng_color){0, 0, 0, 0}, th_accent_hi, 1.0f);
    }
    /* Both bars: without the column bar a wide result set simply runs out of
       window with no way back. */
    {
        int cwid = ui_grid_content_w(a);
        /* The two bars meet at a corner that belongs to neither: the column bar
           stops at the row bar's band, the row bar at the column bar's column.
           The geometry hands each one its own band, and they only have
           to agree about the corner. */
        ui_bar_calc(&a->gridBar, bx + bw - UI_BAR_W, by, bh, 0, n * rh, bh, a->gridScrollY);
        /* Flush with the bottom edge of the pane. When the columns overflow, the
           geometry above has already taken a bar's width off the row area, so this
           lands exactly at the row area's end; when they do not, the bar is off and
           the box recorded here is where it would have gone, inside the body every
           row is drawn into. */
        ui_bar_calc(&a->gridHBar, bx, (int)self->y + (int)self->ch - UI_BAR_W,
                    bw - (a->gridBar.on ? UI_BAR_W : 0),
                    1, cwid, bw - (a->gridBar.on ? UI_BAR_W : 0), a->gridScrollX);
        ui_bar_draw(a->gpu, &a->gridBar, a->dragBar == BAR_GRID_V);
        ui_bar_draw(a->gpu, &a->gridHBar, a->dragBar == BAR_GRID_H);
    }
    free(disp);
    /* status line under the grid: none. The row count belongs to the one sentence
       about the answer, at the bottom of the window (ui_answer_sentence); this bar
       was a second blue strip with a third copy of the number, and it painted over
       the last row of the grid it was counting. */
}
NG_MAYBE_UNUSED static void ui_grid_locate(sqlo_app* a, int mx, int my, int* row, int* col) {
    ui_vm* n = ui_node(a, "results");
    *row = *col = -1;
    if (!n) return;
    int rh = NG_TREE_ROW_H, hh = rh + 4;
    if (a->gridDirty) ui_grid_measure(a);
    if (my >= n->y && my < n->y + hh) {
        int x = n->x - a->gridScrollX;
        for (int c = 0; c < a->ncols; c++) { if (mx >= x && mx < x + a->colW[c]) { *col = c; return; } x += a->colW[c]; }
        *col = 0;
        return;
    }
    int r = (my - (n->y + hh) + a->gridScrollY) / rh;
    int x = n->x - a->gridScrollX;
    for (int c = 0; c < a->ncols; c++) { if (mx >= x && mx < x + a->colW[c]) { *col = c; break; } x += a->colW[c]; }
    *row = r;
}
/* ---- column resize ----
   A grid column's drag handle is its separator line, 1 px wide and drawn once
   for the full height of the body. Hit testing exactly that line is unusable,
   so 3 px either side of it grabs - the widest band that still leaves the middle
   of every header cell to the click that sorts. */
NG_MAYBE_UNUSED static int ui_grid_col_edge(sqlo_app* a, int x, int y) {
    ui_vm* n = ui_node(a, "results");
    if (!n || a->ncols <= 0 || a->bottomTab == 1) return -1;
    if (y < n->y || y >= n->y + n->ch) return -1;
    float cx = n->x - a->gridScrollX;
    for (int c = 0; c < a->ncols; c++) {
        /* The row-number gutter is not a column of data: its width follows the
           number of digits, and dragging it would only make the gutter a place a
           user can put right where they meant to click a cell. */
        if (c > 0) {
            float e = cx + a->colW[c] - 1;
            if (x >= e - 3 && x <= e + 3) return c;  /* index into colW[] */
        }
        cx += a->colW[c];
        if (cx > n->x + n->cw) break;
    }
    return -1;
}
NG_MAYBE_UNUSED static void ui_col_resize_begin(sqlo_app* a, ui_vm* n, int x) {
    if (n->tagKind != TAGK_GRID) { a->dragCol = -1; return; }
    /* The bar sits inside the pane, near the right edge, which is also where a
       column's resize edge is. The bar wins: its grab band is narrow and exact,
       while the resize edge only matters where there is a column to resize. */
    if (ui_bar_grab(&a->gridBar, x, a->my) >= 0 || ui_bar_grab(&a->gridHBar, x, a->my) >= 0 ||
        ui_bar_grab(&a->msgBar, x, a->my) >= 0) { a->dragCol = -1; return; }
    a->dragCol = ui_grid_col_edge(a, x, a->my);
}
NG_MAYBE_UNUSED static void ui_col_resize_move(sqlo_app* a, int x) {
    ui_tab* t = ui_cur(a);
    ui_vm* n = ui_node(a, "results");
    if (!t || !n || a->dragCol < 0 || a->dragCol > a->ncols) return;
    int left = n->x - a->gridScrollX;
    for (int k = 0; k < a->dragCol; k++) left += a->colW[k];
    int w = ng_clamp(x - left, 32, 4000);           /* the same floor the drag can go to */
    if (w == a->colW[a->dragCol]) return;
    a->colW[a->dragCol] = w;
    t->colUser[a->dragCol] = w;                      /* survive a re-measure of this set */
}
/* The widths a new result set starts with: nothing dragged. Also cleared when
   the tab moves to another set of the same batch, which has other columns. */
NG_MAYBE_UNUSED static void ui_grid_clear_widths(sqlo_app* a) {
    ui_tab* t = ui_cur(a);
    if (t) memset(t->colUser, 0, sizeof(t->colUser));
    a->dragCol = -1;
}
NG_MAYBE_UNUSED static void ui_click_grid(ui_vm* self, int mx, int my, int press) {
    sqlo_app* a = (sqlo_app*)self->tag;
    (void)press;
    if (a->dragCol >= 0) return;   /* this press began a column drag, not a cell pick */
    int row, col;
    a->focus = UI_FOCUS_GRID;
    ui_grid_locate(a, mx, my, &row, &col);
    if (row < 0) {                       /* header row: sort on click */
        if (col > 0) ui_grid_sort(a, col);
        return;
    }
    ui_tab* t = ui_cur(a);
    if (t && row >= ui_set(t)->nrows) return;
    /* A click in the row-number gutter (column 0) chooses the whole row:
       selCol stays 0, the row paints highlighted, no cell border is drawn,
       and the grid's copy keys (Ctrl+C, Ctrl+Ins) take the row. A click on a
       data cell (column >= 1) chooses that cell. No text caret is placed on
       either - the grid has none to place; the editor's caret behind the pane
       is never touched by a grid click. */
    a->selRow = row; a->selCol = col;
}


/* ---- results-pane routing, moved here from ui_action.h so that the results pane and the grid it shows live in one file ---- */
/* Which of a batch's answers the grid is drawing. A second result set is not a
   second message about the first one; the rows are there, and a tab is how you
   get to them. Everything the grid remembers about the previous set - selected
   cell, sort, dragged widths, scroll - belongs to that set, so all of it goes
   when the set does. */
NG_MAYBE_UNUSED static void ui_show_set(sqlo_app* a, int i) {
    ui_tab* t = ui_cur(a);
    if (!t || i < 0 || i >= t->nSet || i == t->setShown) return;
    t->setShown = i;
    a->selRow = a->selCol = -1;
    a->sortCol = 0; a->sortDir = 0;
    a->gridDirty = 1;
    ui_grid_clear_widths(a);
    a->gridScrollY = a->gridScrollX = 0;
    a->bottomTab = 0;
    char sent[NG_LABEL_MAX];
    ui_answer_sentence(t, sent, sizeof sent);
    ui_status(a, "%s", sent);
}
NG_MAYBE_UNUSED static void ui_click_settab(ui_vm* self, int mx, int my, int press) {
    (void)press;
    sqlo_app* a = (sqlo_app*)self->tag;
    if (ui_strip_press(&a->setStrip, mx, my)) return;
    ui_show_set(a, self->tagIdx);
}
/* the lower pane is either the grid or the message list */
NG_MAYBE_UNUSED static void ui_draw_resultspane(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    if (a->bottomTab == 1) ui_draw_messages(self, appv);
    else ui_draw_grid(self, appv);
}
NG_MAYBE_UNUSED static void ui_click_resultspane(ui_vm* self, int mx, int my, int press) {
    sqlo_app* a = (sqlo_app*)self->tag;
    if (a->bottomTab == 1) { ui_click_messages(self, mx, my, press); return; }
    ui_click_grid(self, mx, my, press);
}

