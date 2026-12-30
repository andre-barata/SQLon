/*
SQLon - editor.h
The SQL editing surface: line map, caret and selection, editing commands, code
folding, bracket matching, search, syntax-coloured painting and linter
diagnostics. Built on ng_doc, dat_sql.h and dat_lint.h; only the paint path
touches the GPU, so editing logic runs headless in the unit tests. Caches (line
offsets, colour runs, fold regions, visible rows, linter diagnostics) rebuild
lazily when `dirty` is set. Drawn by `ui_draw_editor`,
which pairs with the results grid in ui_grid.h.
*/
#ifndef SQLO_EDITOR_H
#define SQLO_EDITOR_H

#include <string.h>
#include <stdio.h>
#include <math.h>

#include "ng_common.h"
#include "ng_config.h"
#include "dat_sql.h"
#include "dat_lint.h"
#include "ng_text.h"

#define SQLO_MAX_LINES 8192

typedef enum {
    ED_LEFT, ED_RIGHT, ED_UP, ED_DOWN, ED_HOME, ED_END,
    ED_WORD_LEFT, ED_WORD_RIGHT, ED_PAGE_UP, ED_PAGE_DOWN, ED_DOC_START, ED_DOC_END,
    ED_MOVE_KINDS
} ed_move;

typedef struct sqlo_editor {
    ng_doc     doc;
    ng_text*   txt;
    int          dialect;
    int          face, em;

    /* view state */
    int          scrollX, scrollY;      /* pixels */
    int          viewW, viewH;          /* last size drawn, used for scrolling */
    int          prefX;                 /* preferred caret x for vertical motion */
    double       caretHoldUntil;        /* keep the caret solid after typing */
    int          caretSolid;            /* the blink is switched off for a test
                                           (SQLO_CARET_SOLID): a run that grabs a
                                           region of the real screen cannot pin the
                                           clock it grabbed the region on */
    int          dirty;                 /* caches need rebuilding */

    /* metrics */
    int          lineH, ascent, descent, charW, gutterW;

    /* caches */
    int          lineStart[SQLO_MAX_LINES];   /* byte offset where each line starts */
    int          lineCp[SQLO_MAX_LINES];      /* codepoint index where each line starts */
    int          nLines;
    int          linesTruncated;
    int*         runs;                        /* RUN_* kind per codepoint */
    int          runsCap;
    int          nRunsCp;                     /* codepoints the runs describe */
    ng_color   runColor[RUN_KINDS];
    int          foldStart[NG_MAX_FOLDS];   /* 0-based line indexes, inclusive */
    int          foldEnd[NG_MAX_FOLDS];
    unsigned char foldFolded[NG_MAX_FOLDS];
    /* Linter diagnostics (dat_lint.h), rebuilt by the dirty recalc: additive and
       pre-execution - the run's own complaint is errLine below, and a script that
       was never run has no errLine but can still carry diagnostics. Bounded by
       NG_LINT_MAXDIAG: the scan reports every problem it finds, the store keeps
       the first that many. The paint path draws them: sqlo_ed_draw maps each
       range onto its lines (sqlo_ed_diag_spans) and squiggles under the span,
       and marks the line each diagnostic starts on in the gutter. */
    dat_diag       diags[NG_LINT_MAXDIAG];
    int            nDiags;                 /* min(found, NG_LINT_MAXDIAG) */
    /* Catalog seam: the loaded dat_obj tree the app hands over via
       sqlo_ed_set_catalog, or NULL (the default) for the lexical rules alone. */
    const dat_obj* lintCatalog;
    /* Dirty-recalc profiler: the batcher-counter convention from ng_gpu (plain
       counters and a last-call value - no allocation, no locks, no I/O).
       cRecalc counts the dirty recalcs that ran; the recalcMs* hold the last
       one's wall time split by pass. The passes tile the recalc end to end, so
       they add up to the total; the clock is ng_real_ms, the one the headless
       prof command measures with. A clean recalc returns before the first read
       and moves nothing here. The bench suite (test/test_recalc.c) prices the
       reads themselves. */
    long   cRecalc;
    double recalcMsLine;    /* line map + codepoint count          */
    double recalcMsRuns;    /* dat_sql_runs colour pass            */
    double recalcMsFolds;   /* dat_sql_folds pass                  */
    double recalcMsLint;    /* dat_lint_scan pass + store zeroing  */
    double recalcMsVis;     /* visible-row pass                    */
    double recalcMsTotal;   /* the whole recalc, first read to last */
    /* the line the last execution complained about, 0-based, or -1 */
    int          errLine;
    int          nFolds;
    int          visLine[SQLO_MAX_LINES];     /* line index of each visible row */
    int          visHidden[SQLO_MAX_LINES];   /* lines hidden by a fold on this row */
    int          nVis;
} sqlo_editor;

NG_MAYBE_UNUSED static ng_color sqlo_ed_run_color(int run) {
    switch (run) {
        case RUN_KEYWORD:  return th_syn_kw;
        case RUN_TYPE:     return th_syn_type;
        case RUN_FUNCTION: return th_syn_func;
        case RUN_STRING:   return th_syn_string;
        case RUN_NUMBER:   return th_syn_number;
        case RUN_COMMENT:  return th_syn_comment;
        case RUN_VAR:      return th_syn_var;
        case RUN_OP:       return th_syn_op;
        case RUN_OBJECT:   return th_syn_obj;
        case RUN_BAD:      return th_err;
        default:           return th_text;
    }
}

NG_MAYBE_UNUSED static void sqlo_ed_init(sqlo_editor* e, ng_text* txt, int dialect) {
    memset(e, 0, sizeof(*e));
    ng_doc_init(&e->doc);
    e->txt = txt;
    e->dialect = dialect;
    e->face = NG_FONT_MONO;
    e->em = NG_EDITOR_FONT_SIZE;
    e->prefX = -1;
    e->errLine = -1;
    e->dirty = 1;
    /* The syntax inks ride the live palette, not dat_run_color's dark default:
       the light theme's inks are its own, and the editor is where they are read. */
    for (int i = 0; i < RUN_KINDS; i++) e->runColor[i] = sqlo_ed_run_color(i);
}
NG_MAYBE_UNUSED static void sqlo_ed_free(sqlo_editor* e) {
    ng_doc_free(&e->doc);
    free(e->runs); e->runs = NULL; e->runsCap = 0;
    memset(e, 0, sizeof(*e));
}

NG_MAYBE_UNUSED static void sqlo_ed_set_text(sqlo_editor* e, const char* s) {
    if (strlen(s) > NG_SQL_MAXLEN) fprintf(stderr, "SQLon: query text too long for the editor\n");
    ng_doc_set(&e->doc, s);
    e->scrollX = e->scrollY = 0;
    e->prefX = -1;
    e->nFolds = 0;
    e->errLine = -1;      /* a different script, a different script's error */
    e->dirty = 1;
}
NG_MAYBE_UNUSED static const char* sqlo_ed_text(sqlo_editor* e) { return e->doc.s ? e->doc.s : ""; }
NG_MAYBE_UNUSED static void sqlo_ed_set_dialect(sqlo_editor* e, int d) { e->dialect = d; e->dirty = 1; }
/* The catalog seam: the app hands over the loaded dat_obj tree (NULL clears it)
   and the next recalc runs the catalog rules against it. Handing the tree over
   is the app's promise that it describes the database this script targets - the
   promise dat_lint's checkCatalog flag asks for - so a non-NULL catalog runs
   with checkCatalog=1. */
NG_MAYBE_UNUSED static void sqlo_ed_set_catalog(sqlo_editor* e, const dat_obj* cat) { e->lintCatalog = cat; e->dirty = 1; }
NG_MAYBE_UNUSED static void sqlo_ed_new_undo_group(sqlo_editor* e) { e->doc.undoGroup = 0; }
NG_MAYBE_UNUSED static int  sqlo_ed_undo(sqlo_editor* e) { int r = ng_doc_undo(&e->doc); if (r) e->dirty = 1; return r; }
NG_MAYBE_UNUSED static int  sqlo_ed_redo(sqlo_editor* e) { int r = ng_doc_redo(&e->doc); if (r) e->dirty = 1; return r; }
/* One caret rule, asked by the document's caret and by every text box's:
   lit while something is holding it, and otherwise for the first half of each
   blink period. One rule in one place, so the document's and the boxes' cannot
   drift apart. */
NG_MAYBE_UNUSED static int sqlo_caret_on(double nowMs, double holdUntil, int solid) {
    if (solid) return 1;
    if (nowMs < holdUntil) return 1;
    double period = 1000.0 / NG_CARET_BLINK_HZ;
    return fmod(nowMs, period) < period * 0.5;
}

NG_MAYBE_UNUSED static void sqlo_ed_hold_caret(sqlo_editor* e, double nowMs) {
    e->caretHoldUntil = nowMs + NG_CARET_HOLD_MS;
}
NG_MAYBE_UNUSED static void sqlo_ed_set_error_line(sqlo_editor* e, int line) { e->errLine = line; }

NG_MAYBE_UNUSED static void sqlo_ed_recalc(sqlo_editor* e);
NG_MAYBE_UNUSED static void sqlo_ed_ensure_visible(sqlo_editor* e);
/* caret to the start of a document line (0-based), scrolled into view. Used by
   the messages pane: clicking an error goes to the line that raised it. */
NG_MAYBE_UNUSED static void sqlo_ed_goto_line(sqlo_editor* e, int line) {
    sqlo_ed_recalc(e);
    if (e->nLines <= 0) return;
    line = ng_clamp(line, 0, e->nLines - 1);
    e->doc.caret = (size_t)e->lineStart[line];
    e->doc.selAnchor = e->doc.caret;
    e->prefX = -1;
    sqlo_ed_ensure_visible(e);
}

/* ------------------------------------------------------------- caches ----- */
NG_MAYBE_UNUSED static void sqlo_ed_recalc(sqlo_editor* e) {
    if (!e->dirty) return;
    e->dirty = 0;
    const char* s = e->doc.s ? e->doc.s : "";
    size_t len = e->doc.len;
    double t0 = ng_real_ms();

    /* line map and codepoint count, single pass */
    int cp = 0;
    e->nLines = 1; e->linesTruncated = 0;
    e->lineStart[0] = 0; e->lineCp[0] = 0;
    for (size_t i = 0; i < len; ) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\n') {
            cp++;
            if (e->nLines < SQLO_MAX_LINES) {
                e->lineStart[e->nLines] = (int)i + 1;
                e->lineCp[e->nLines] = cp;
                e->nLines++;
            } else e->linesTruncated = 1;
            i++;
            continue;
        }
        int n = ng_u8_len(c);
        if (i + (size_t)n > len) n = 1;
        i += (size_t)n; cp++;
    }

    double t1 = ng_real_ms();

    /* colour runs: one entry per codepoint (a byte is always a safe upper bound) */
    if (e->runsCap < cp + 1) {
        free(e->runs);
        e->runsCap = cp + 1 + (cp >> 2);
        e->runs = (int*)malloc(sizeof(int) * (size_t)e->runsCap);
        if (!e->runs) { e->runsCap = 0; e->nVis = 0; return; }
    }
    memset(e->runs, 0, sizeof(int) * (size_t)e->runsCap);
    e->nRunsCp = cp;
    dat_sql_runs(s, len, e->dialect, e->runs, e->runsCap);

    double t2 = ng_real_ms();

    /* fold regions from the language layer; state is keyed by start line, so a
       region that moves while typing simply unfolds */
    unsigned char wasFolded[NG_MAX_FOLDS];
    int nWas = 0;
    for (int f = 0; f < e->nFolds && nWas < NG_MAX_FOLDS; f++)
        if (e->foldFolded[f]) { wasFolded[nWas++] = (unsigned char)e->foldStart[f]; }
    dat_foldrange fr[NG_MAX_FOLDS];
    int n = dat_sql_folds(s, len, e->dialect, fr, NG_MAX_FOLDS);
    e->nFolds = 0;
    for (int i = 0; i < n && e->nFolds < NG_MAX_FOLDS; i++) {
        int start = fr[i].start - 1, end = fr[i].end - 1;
        if (start < 0) start = 0;
        if (end >= e->nLines) end = e->nLines - 1;
        if (end <= start) continue;
        int f = e->nFolds++;
        e->foldStart[f] = start;
        e->foldEnd[f] = end;
        e->foldFolded[f] = 0;
        for (int k = 0; k < nWas; k++) if (wasFolded[k] == start) e->foldFolded[f] = 1;
    }

    double t3 = ng_real_ms();

    /* linter diagnostics, on the same dirty path and with the same dialect the
       colouring runs use; the catalog seam applies (sqlo_ed_set_catalog above).
       Execution errors are a different thing (errLine, set only by a run) and
       are untouched here. */
    {
        /* Zero the bounded store first. The scan fills only the entries it
           found, so a diagnostic from the previous document would linger in the
           tail with a byte range into the new one - stale data the paint path's
           geometry (and any consumer walking diags[]) could read. */
        memset(e->diags, 0, sizeof e->diags);
        int nd = dat_lint_scan(s, len, e->dialect, e->lintCatalog,
                               e->lintCatalog ? 1 : 0, e->diags, NG_LINT_MAXDIAG);
        e->nDiags = (nd < NG_LINT_MAXDIAG) ? nd : NG_LINT_MAXDIAG;
    }

    double t4 = ng_real_ms();

    /* visible rows = all lines minus the bodies of folded regions */
    e->nVis = 0;
    for (int ln = 0; ln < e->nLines; ln++) {
        if (e->nVis >= SQLO_MAX_LINES) { e->linesTruncated = 1; break; }
        int fi = -1;
        for (int f = 0; f < e->nFolds; f++) if (e->foldStart[f] == ln && e->foldFolded[f]) { fi = f; break; }
        e->visLine[e->nVis] = ln;
        int hidden = 0;
        if (fi >= 0) { hidden = e->foldEnd[fi] - ln; ln += hidden; }
        e->visHidden[e->nVis] = hidden;
        e->nVis++;
    }

    double t5 = ng_real_ms();
    e->cRecalc++;
    e->recalcMsLine  = t1 - t0;
    e->recalcMsRuns  = t2 - t1;
    e->recalcMsFolds = t3 - t2;
    e->recalcMsLint  = t4 - t3;
    e->recalcMsVis   = t5 - t4;
    e->recalcMsTotal = t5 - t0;
}

NG_MAYBE_UNUSED static void sqlo_ed_metrics(sqlo_editor* e) {
    if (!e->txt) return;
    e->ascent = ng_text_ascent(e->txt, e->face, e->em);
    e->lineH = ng_text_line_height(e->txt, e->face, e->em) + NG_LINEHEIGHT_PAD;
    e->descent = e->lineH - e->ascent;
    e->charW = ng_text_width(e->txt, e->face, e->em, "0", 0);
    if (e->charW <= 0) e->charW = ng_max(e->em / 2, 1);
    int digits = 1, v = ng_max(e->nLines, 1);
    while (v >= 10) { v /= 10; digits++; }
    e->gutterW = NG_GUTTER_PAD * 2 + NG_FOLD_W + digits * (e->charW + 1);
}

/* --------------------------------------------------------- line helpers --- */
NG_MAYBE_UNUSED static int ed_line_of(sqlo_editor* e, int byte) {
    if (byte <= 0) return 0;
    if (e->nLines <= 0) return 0;
    int lo = 0, hi = e->nLines - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (e->lineStart[mid] <= byte) lo = mid; else hi = mid - 1;
    }
    return lo;
}
/* byte just past the line's text (its '\n', or the end of the document) */
NG_MAYBE_UNUSED static int ed_line_end(sqlo_editor* e, int line) {
    if (line < 0) return 0;
    if (line >= e->nLines - 1) return (int)e->doc.len;
    return e->lineStart[line + 1] - 1;
}
NG_MAYBE_UNUSED static int ed_line_len(sqlo_editor* e, int line) {
    if (line < 0 || line >= e->nLines) return 0;
    return ng_max(ed_line_end(e, line) - e->lineStart[line], 0);
}
NG_MAYBE_UNUSED static int ed_first_nonspace(sqlo_editor* e, int line) {
    if (line < 0 || line >= e->nLines) return 0;
    int b = e->lineStart[line], en = ed_line_end(e, line);
    while (b < en && ng_is_space(e->doc.s[b])) b++;
    return b;
}
NG_MAYBE_UNUSED static int ed_line_indent(sqlo_editor* e, int line) {
    if (line < 0 || line >= e->nLines) return 0;
    int b = e->lineStart[line], en = ed_line_end(e, line), n = 0;
    while (b < en && (e->doc.s[b] == ' ' || e->doc.s[b] == '\t')) { n += (e->doc.s[b] == '\t') ? NG_TAB_STOPS : 1; b++; }
    return n;
}
NG_MAYBE_UNUSED static int ed_row_of_line(sqlo_editor* e, int line) {
    for (int r = 0; r < e->nVis; r++) if (e->visLine[r] == line) return r;
    return -1;
}
NG_MAYBE_UNUSED static int ed_line_at_row(sqlo_editor* e, int row) {
    if (e->nVis <= 0) return 0;
    return e->visLine[ng_clamp(row, 0, e->nVis - 1)];
}

/* pixel x inside a line, tabs honoured exactly the way drawing does */
NG_MAYBE_UNUSED static float ed_x_of_byte(sqlo_editor* e, int line, int byte) {
    if (line < 0 || line >= e->nLines) return 0;
    int start = e->lineStart[line], end = ed_line_end(e, line);
    if (!e->txt) return (float)(ng_min(byte, end) - start) * (float)ng_max(e->em / 2, 1);
    float pen = 0;
    for (int p = start; p < byte && p < end; ) {
        int used = 0;
        pen = ng_text_pen_advance(e->txt, e->face, e->em, e->doc.s + p, pen, &used);
        if (used <= 0) used = 1;
        p += used;
    }
    return pen;
}
/* byte offset closest to a pixel x inside a line */
NG_MAYBE_UNUSED static int ed_byte_at_x(sqlo_editor* e, int line, float x) {
    if (line < 0 || line >= e->nLines) return 0;
    int start = e->lineStart[line], end = ed_line_end(e, line);
    if (start == end) return start;
    if (!e->txt) return ng_clamp(start + (int)(x / (float)ng_max(e->em / 2, 1)), start, end);
    int off = ng_text_hit_x(e->txt, e->face, e->em, e->doc.s + start, x);
    return ng_clamp(start + off, start, end);
}
NG_MAYBE_UNUSED static int ed_line_width(sqlo_editor* e, int line) {
    if (line < 0 || line >= e->nLines) return 0;
    if (!e->txt) return ed_line_len(e, line) * ng_max(e->em / 2, 1);
    return ng_text_width(e->txt, e->face, e->em, e->doc.s + e->lineStart[line], 0);
}

/* The width of the widest line, and the width the text can be drawn into. The
   application needs both to decide whether a horizontal scroll bar belongs on
   the editor at all, and to set its thumb. */
NG_MAYBE_UNUSED static int sqlo_ed_content_w(sqlo_editor* e) {
    sqlo_ed_recalc(e);
    int w = 0;
    for (int ln = 0; ln < e->nLines; ln++) w = ng_max(w, ed_line_width(e, ln));
    return w;
}
NG_MAYBE_UNUSED static int sqlo_ed_text_w(sqlo_editor* e) {
    return ng_max((int)e->viewW - e->gutterW - 2 * NG_EDITOR_PAD, 0);
}
NG_MAYBE_UNUSED static int sqlo_ed_hmax(sqlo_editor* e) {
    return ng_max(sqlo_ed_content_w(e) - sqlo_ed_text_w(e), 0);
}

NG_MAYBE_UNUSED static void sqlo_ed_pos(sqlo_editor* e, int byte, int* line, int* col) {
    sqlo_ed_recalc(e);
    byte = ng_clamp(byte, 0, (int)e->doc.len);
    int ln = ed_line_of(e, byte), c = 0;
    for (int p = e->lineStart[ln]; p < byte; ) {
        int n = ng_u8_len((unsigned char)e->doc.s[p]);
        if (p + n > byte) break;
        p += n; c++;
    }
    if (line) *line = ln + 1;
    if (col) *col = c + 1;
}

/* -------------------------------------------------------- caret & select -- */
NG_MAYBE_UNUSED static int sqlo_ed_has_sel(sqlo_editor* e) { return e->doc.caret != e->doc.selAnchor; }
NG_MAYBE_UNUSED static void sqlo_ed_clear_sel(sqlo_editor* e) { e->doc.selAnchor = e->doc.caret; }
NG_MAYBE_UNUSED static void sqlo_ed_select_all(sqlo_editor* e) {
    sqlo_ed_recalc(e);
    e->doc.selAnchor = 0; e->doc.caret = e->doc.len;
}
NG_MAYBE_UNUSED static int sqlo_ed_step_back(sqlo_editor* e, int byte) {
    if (byte <= 0) return 0;
    byte--;
    while (byte > 0 && ((unsigned char)e->doc.s[byte] & 0xC0) == 0x80) byte--;
    return byte;
}
NG_MAYBE_UNUSED static int sqlo_ed_step_fwd(sqlo_editor* e, int byte) {
    if ((size_t)byte >= e->doc.len) return (int)e->doc.len;
    int n = ng_u8_len((unsigned char)e->doc.s[byte]);
    return ng_min(byte + n, (int)e->doc.len);
}
NG_MAYBE_UNUSED static int ed_word_fwd(sqlo_editor* e, int byte) {
    while ((size_t)byte < e->doc.len && !ng_word_is(e->doc.s[byte])) byte = sqlo_ed_step_fwd(e, byte);
    while ((size_t)byte < e->doc.len && ng_word_is(e->doc.s[byte])) byte = sqlo_ed_step_fwd(e, byte);
    return byte;
}
NG_MAYBE_UNUSED static int ed_word_back(sqlo_editor* e, int byte) {
    while (byte > 0 && !ng_word_is(e->doc.s[sqlo_ed_step_back(e, byte)])) byte = sqlo_ed_step_back(e, byte);
    while (byte > 0 && ng_word_is(e->doc.s[sqlo_ed_step_back(e, byte)])) byte = sqlo_ed_step_back(e, byte);
    return byte;
}
NG_MAYBE_UNUSED static void ed_caret_line(sqlo_editor* e, int* line, int* row) {
    int ln = ed_line_of(e, (int)e->doc.caret);
    int r = ed_row_of_line(e, ln);
    if (r < 0) r = 0;
    if (line) *line = ln;
    if (row) *row = r;
}

NG_MAYBE_UNUSED static void sqlo_ed_move(sqlo_editor* e, ed_move m, int extend, int viewH) {
    sqlo_ed_recalc(e);
    size_t* c = &e->doc.caret;
    switch (m) {
        case ED_LEFT:  *c = (size_t)sqlo_ed_step_back(e, (int)*c); break;
        case ED_RIGHT: *c = (size_t)sqlo_ed_step_fwd(e, (int)*c); break;
        case ED_WORD_LEFT:  *c = (size_t)ed_word_back(e, (int)*c); break;
        case ED_WORD_RIGHT: *c = (size_t)ed_word_fwd(e, (int)*c); break;
        case ED_HOME: {
            int ln = ed_line_of(e, (int)*c);
            int first = ed_first_nonspace(e, ln);
            /* smart home: indentation first, then column 0 */
            *c = ((int)*c == first) ? (size_t)e->lineStart[ln] : (size_t)first;
            e->prefX = -1;
            break;
        }
        case ED_END: *c = (size_t)ed_line_end(e, ed_line_of(e, (int)*c)); e->prefX = -1; break;
        case ED_DOC_START: *c = 0; break;
        case ED_DOC_END: *c = e->doc.len; break;
        case ED_UP: case ED_DOWN: case ED_PAGE_UP: case ED_PAGE_DOWN: {
            int ln, row; ed_caret_line(e, &ln, &row);
            int per = 1;
            if (m == ED_PAGE_UP || m == ED_PAGE_DOWN) {
                int h = viewH > 0 ? viewH : e->viewH;
                per = ng_max(h / ng_max(e->lineH, 1), 1) - 1;
                if (per < 1) per = 1;
            }
            int step = (m == ED_UP || m == ED_PAGE_UP) ? -per : per;
            int nrow = ng_clamp(row + step, 0, ng_max(e->nVis - 1, 0));
            int nline = ed_line_at_row(e, nrow);
            float x = (e->prefX >= 0) ? (float)e->prefX : ed_x_of_byte(e, ln, (int)*c);
            *c = (size_t)ed_byte_at_x(e, nline, x);
            e->prefX = (int)x;
            break;
        }
        default: break;
    }
    if (*c > e->doc.len) *c = e->doc.len;
    if (!extend) e->doc.selAnchor = e->doc.caret;
}

/* clicking / dragging to position the caret; px,py are local to the editor */
NG_MAYBE_UNUSED static void sqlo_ed_click(sqlo_editor* e, int px, int py, int extend) {
    sqlo_ed_recalc(e);
    int lh = ng_max(e->lineH, 1);
    int row = ng_clamp((py + e->scrollY) / lh, 0, ng_max(e->nVis - 1, 0));
    int ln = ed_line_at_row(e, row);
    float x = ng_max((float)(px - e->gutterW - NG_EDITOR_PAD + e->scrollX), 0.0f);
    e->doc.caret = (size_t)ed_byte_at_x(e, ln, x);
    e->prefX = (int)x;
    if (!extend) e->doc.selAnchor = e->doc.caret;
}
NG_MAYBE_UNUSED static void sqlo_ed_drag(sqlo_editor* e, int px, int py) {
    sqlo_ed_click(e, px, py, 1);
}
NG_MAYBE_UNUSED static void sqlo_ed_word_at(sqlo_editor* e, int byte, int* a, int* b) {
    if ((size_t)byte >= e->doc.len) { *a = *b = (int)e->doc.len; return; }
    if (ng_word_is(e->doc.s[byte])) {
        int s = byte, en = byte;
        while (s > 0 && ng_word_is(e->doc.s[sqlo_ed_step_back(e, s)])) s = sqlo_ed_step_back(e, s);
        while ((size_t)en < e->doc.len && ng_word_is(e->doc.s[en])) en = sqlo_ed_step_fwd(e, en);
        *a = s; *b = en;
    } else { *a = byte; *b = sqlo_ed_step_fwd(e, byte); }
}
NG_MAYBE_UNUSED static void sqlo_ed_double_click(sqlo_editor* e, int px, int py) {
    sqlo_ed_click(e, px, py, 0);
    int a, b;
    sqlo_ed_word_at(e, (int)e->doc.caret, &a, &b);
    e->doc.selAnchor = (size_t)a;
    e->doc.caret = (size_t)b;
}

/* ------------------------------------------------------------- editing ---- */
NG_MAYBE_UNUSED static void sqlo_ed_insert(sqlo_editor* e, const char* s, int n) {
    if (!s || n <= 0) return;
    if (e->doc.len + (size_t)n > NG_SQL_MAXLEN) { fprintf(stderr, "SQLon: query text limit reached\n"); return; }
    ng_doc_insert(&e->doc, s, (size_t)n);
    e->prefX = -1;
    e->dirty = 1;
}
/* does the 5-byte word at s read "BEGIN", ignoring case? */
NG_MAYBE_UNUSED static int ed_word_is_begin(const char* s) {
    const char* k = "BEGIN";
    for (int i = 0; i < 5; i++) if (ng_toupper_ascii(s[i]) != k[i]) return 0;
    return 1;
}
/* Does the line open a block, i.e. is its last real word BEGIN? Uses the
   syntax runs, so comments, string literals, case and words that merely end in
   BEGIN are all handled correctly. */
NG_MAYBE_UNUSED static int ed_line_opens_block(sqlo_editor* e, int ln) {
    int b = e->lineStart[ln], en = ed_line_end(e, ln), ls = e->lineCp[ln];
    const unsigned char* s = (const unsigned char*)e->doc.s;
    /* the last codepoint of real code on the line (comments and strings are skipped,
       and a trailing semicolon does not count as the line's last word) */
    int lastCp = -1, lastByte = -1, lastSize = 0;
    int prevCp = -1, prevByte = -1, prevSize = 0;
    for (int p = b, cp = ls; p < en; ) {
        int sz = ng_utf8_size(s + p);
        int code = !(cp < e->nRunsCp && (e->runs[cp] == RUN_COMMENT || e->runs[cp] == RUN_STRING));
        if (code && !ng_is_space((char)s[p])) {
            prevCp = lastCp; prevByte = lastByte; prevSize = lastSize;
            lastCp = cp; lastByte = p; lastSize = sz;
        }
        p += sz; cp++;
    }
    if (lastCp >= 0 && lastByte >= 0 && (char)s[lastByte] == ';') {
        lastCp = prevCp; lastByte = prevByte; lastSize = prevSize;
    }
    if (lastCp < 0 || lastCp >= e->nRunsCp) return 0;
    if (e->runs[lastCp] != RUN_KEYWORD) return 0;
    int ws = lastByte;
    while (ws > b && ng_is_ident_char((char)s[ws - 1])) ws--;
    if (lastByte + lastSize - ws != 5) return 0;
    return ed_word_is_begin(e->doc.s + ws);
}
NG_MAYBE_UNUSED static void sqlo_ed_newline(sqlo_editor* e) {
    sqlo_ed_recalc(e);
    /* keep the current line's indentation; a line whose last word is BEGIN adds a level */
    int ln = ed_line_of(e, (int)e->doc.caret);
    int indent = ed_line_indent(e, ln);
    int extra = ed_line_opens_block(e, ln) ? NG_TAB_STOPS : 0;
    char buf[NG_TAB_STOPS * 20 + 2];
    int n = 0;
    buf[n++] = '\n';
    int sp = ng_min(indent + extra, (int)sizeof(buf) - 2);
    for (int i = 0; i < sp; i++) buf[n++] = ' ';
    ng_doc_insert(&e->doc, buf, (size_t)n);
    e->prefX = -1;
    e->dirty = 1;
}
NG_MAYBE_UNUSED static void sqlo_ed_backspace(sqlo_editor* e);   /* used by outdent */

/* leading whitespace characters of a line */
NG_MAYBE_UNUSED static int ed_line_ws(sqlo_editor* e, int ln) {
    int b = e->lineStart[ln], en = ed_line_end(e, ln), ws = 0;
    while (b + ws < en && (e->doc.s[b + ws] == ' ' || e->doc.s[b + ws] == '\t')) ws++;
    return ws;
}
/* characters removed from the start of a line when outdenting one level */
NG_MAYBE_UNUSED static int ed_outdent_drop(sqlo_editor* e, int ln) {
    int ws = ed_line_ws(e, ln);
    if (!ws) return 0;
    return (e->doc.s[e->lineStart[ln]] == '\t') ? 1 : ng_min(ws, NG_TAB_STOPS);
}
/* remap a byte offset through the block rewrite */
NG_MAYBE_UNUSED static size_t ed_map_byte(sqlo_editor* e, size_t old, int l0, int l1, int start, int end,
                                            int dir, int delta) {
    if ((int)old < start) return old;
    if ((int)old > end) return (size_t)((long)old + delta);
    int ln = ng_clamp(ed_line_of(e, (int)old), l0, l1);
    int shift = 0;
    for (int k = l0; k < ln; k++) shift += (dir > 0) ? 1 : -ed_outdent_drop(e, k);
    int off = (int)old - e->lineStart[ln];
    /* a caret at column 0 stays at column 0 (in front of the new indentation);
       anything inside the line moves with the text it sits after */
    if (dir > 0) { if (off > 0) off += 1; }
    else off -= ng_min(ed_outdent_drop(e, ln), off);
    if (off < 0) off = 0;
    return (size_t)(e->lineStart[ln] + shift + off);
}
NG_MAYBE_UNUSED static void ed_indent_block(sqlo_editor* e, int dir) {
    sqlo_ed_recalc(e);
    size_t lo = ng_min(e->doc.caret, e->doc.selAnchor), hi = ng_max(e->doc.caret, e->doc.selAnchor);
    int l0 = ed_line_of(e, (int)lo), l1 = ed_line_of(e, (int)hi);
    if (l0 == l1 && lo == hi) {
        if (dir > 0) { sqlo_ed_insert(e, "\t", 1); return; }
        sqlo_ed_backspace(e);              /* outdent = back to the previous tab stop */
        return;
    }
    int start = e->lineStart[l0], end = ed_line_end(e, l1);
    ng_str out; ng_str_init(&out);
    for (int ln = l0; ln <= l1; ln++) {
        int b = e->lineStart[ln], en = ed_line_end(e, ln);
        if (dir > 0) {
            ng_str_putc(&out, '\t');
            ng_str_add(&out, e->doc.s + b, (size_t)(en - b));
        } else {
            int drop = ed_outdent_drop(e, ln);
            ng_str_add(&out, e->doc.s + b + drop, (size_t)(en - b - drop));
        }
        if (ln < l1) ng_str_putc(&out, '\n');
    }
    int delta = (int)out.len - (end - start);
    size_t newCaret = ed_map_byte(e, e->doc.caret, l0, l1, start, end, dir, delta);
    size_t newAnchor = ed_map_byte(e, e->doc.selAnchor, l0, l1, start, end, dir, delta);
    /* reserve before recording, and refuse the indent if it fails */
    if (!ng_str_reserve((ng_str*)&e->doc, (size_t)((long)e->doc.len + delta) + 1)) {
        ng_str_free(&out);
        return;
    }
    ng_doc_push_undo(&e->doc);
    memmove(e->doc.s + start + out.len, e->doc.s + end, e->doc.len - (size_t)end + 1);
    memcpy(e->doc.s + start, out.s, out.len);
    e->doc.len = (size_t)((long)e->doc.len + delta);
    ng_str_free(&out);
    e->doc.caret = ng_min(newCaret, e->doc.len);
    e->doc.selAnchor = ng_min(newAnchor, e->doc.len);
    e->prefX = -1;
    e->dirty = 1;
}

NG_MAYBE_UNUSED static void sqlo_ed_tab(sqlo_editor* e) { ed_indent_block(e, 1); }
NG_MAYBE_UNUSED static void sqlo_ed_untab(sqlo_editor* e) { ed_indent_block(e, -1); }

NG_MAYBE_UNUSED static void sqlo_ed_backspace(sqlo_editor* e) {
    sqlo_ed_recalc(e);
    if (sqlo_ed_has_sel(e)) { ng_doc_insert(&e->doc, "", 0); e->prefX = -1; e->dirty = 1; return; }
    /* inside leading whitespace: back up to the previous tab stop */
    int ln = ed_line_of(e, (int)e->doc.caret), b = e->lineStart[ln], p = (int)e->doc.caret;
    if (p > b && p <= b + ed_line_indent(e, ln)) {
        int indent = 0;
        for (int q = b; q < p; q++) indent += (e->doc.s[q] == '\t') ? NG_TAB_STOPS : 1;
        int target = b + (indent - 1) / NG_TAB_STOPS * NG_TAB_STOPS;
        e->doc.selAnchor = (size_t)p;
        e->doc.caret = (size_t)target;
        ng_doc_insert(&e->doc, "", 0);
        e->dirty = 1;
        return;
    }
    ng_doc_backspace(&e->doc);
    e->prefX = -1;
    e->dirty = 1;
}
NG_MAYBE_UNUSED static void sqlo_ed_delete(sqlo_editor* e) {
    if (sqlo_ed_has_sel(e)) { ng_doc_insert(&e->doc, "", 0); e->dirty = 1; return; }
    ng_doc_del_forward(&e->doc);
    e->dirty = 1;
}
/* copies the selection into out; returns the length or -1 if it does not fit */
NG_MAYBE_UNUSED static int sqlo_ed_sel_text(sqlo_editor* e, char* out, int outSz) {
    size_t lo = ng_min(e->doc.caret, e->doc.selAnchor), hi = ng_max(e->doc.caret, e->doc.selAnchor);
    int n = (int)(hi - lo);
    if (n + 1 > outSz) return -1;
    memcpy(out, e->doc.s + lo, (size_t)n);
    out[n] = 0;
    return n;
}

/* --------------------------------------------------------------- folds ---- */
NG_MAYBE_UNUSED static int sqlo_ed_fold_at_row(sqlo_editor* e, int row) {
    if (row < 0 || row >= e->nVis) return -1;
    int ln = e->visLine[row];
    for (int f = 0; f < e->nFolds; f++) if (e->foldStart[f] == ln) return f;
    return -1;
}
NG_MAYBE_UNUSED static int sqlo_ed_fold_at(sqlo_editor* e, int px, int py) {
    sqlo_ed_recalc(e);
    int row = (py + e->scrollY) / ng_max(e->lineH, 1);
    if (px < 0 || px > e->gutterW) return -1;
    return sqlo_ed_fold_at_row(e, row);
}
NG_MAYBE_UNUSED static void sqlo_ed_toggle_fold(sqlo_editor* e, int f) {
    if (f < 0 || f >= e->nFolds) return;
    e->foldFolded[f] = e->foldFolded[f] ? 0 : 1;
    e->dirty = 1;
    sqlo_ed_recalc(e);
}
NG_MAYBE_UNUSED static int sqlo_ed_line_of_byte(sqlo_editor* e, int byte) {
    sqlo_ed_recalc(e);
    return ed_line_of(e, byte);
}
NG_MAYBE_UNUSED static int sqlo_ed_fold_toggle_line(sqlo_editor* e, int line) {
    int n = e->nFolds;
    for (int f = 0; f < n; f++)
        if (e->foldStart[f] == line) { sqlo_ed_toggle_fold(e, f); return 1; }
    return 0;
}
/* replace a byte range (used by block editing helpers that are not caret
   driven). The caret lands after the replacement. */
NG_MAYBE_UNUSED static void ed_replace_range(sqlo_editor* e, int from, int to, const char* s, int n) {
    if (from < 0) from = 0;
    if (to > (int)e->doc.len) to = (int)e->doc.len;
    if (from > to) from = to;
    e->doc.caret = (size_t)from;
    e->doc.selAnchor = (size_t)to;
    ng_doc_insert(&e->doc, s, (size_t)n);
    e->prefX = -1;
    e->dirty = 1;
}
/* comment / uncomment the selection (or the caret's line) with "--" */
NG_MAYBE_UNUSED static void sqlo_ed_toggle_comment(sqlo_editor* e) {
    sqlo_ed_recalc(e);
    if (e->nLines <= 0) return;
    size_t lo = ng_min(e->doc.caret, e->doc.selAnchor);
    size_t hi = ng_max(e->doc.caret, e->doc.selAnchor);
    int l0 = ed_line_of(e, (int)lo);
    int l1 = ed_line_of(e, (int)hi);
    if (l0 < 0) l0 = 0;
    if (l1 >= e->nLines) l1 = e->nLines - 1;
    int ins[SQLO_MAX_LINES];
    int nlines = 0, allCommented = 1;
    for (int ln = l0; ln <= l1 && nlines < SQLO_MAX_LINES; ln++) {
        int b = e->lineStart[ln], end = ed_line_end(e, ln);
        while (b < end && (e->doc.s[b] == ' ' || e->doc.s[b] == '\t')) b++;
        ins[nlines++] = b;
        if (!(b + 2 <= end && e->doc.s[b] == '-' && e->doc.s[b + 1] == '-')) allCommented = 0;
    }
    ng_doc_push_undo(&e->doc);        /* one undo step for the whole block */
    e->doc.undoGroup = 1;
    for (int i = nlines - 1; i >= 0; i--) {   /* bottom up: earlier offsets stay valid */
        if (allCommented) ed_replace_range(e, ins[i], ins[i] + 2, "", 0);
        else              ed_replace_range(e, ins[i], ins[i], "--", 2);
    }
    e->doc.undoGroup = 1;
    e->dirty = 1;
    sqlo_ed_recalc(e);
}
NG_MAYBE_UNUSED static void sqlo_ed_fold_all(sqlo_editor* e, int fold) {
    for (int f = 0; f < e->nFolds; f++) e->foldFolded[f] = fold ? 1 : 0;
    e->dirty = 1;
    sqlo_ed_recalc(e);
}

/* ------------------------------------------------------------- scroll ----- */
NG_MAYBE_UNUSED static void sqlo_ed_scroll(sqlo_editor* e, int dxPx, int dyPx) {
    sqlo_ed_recalc(e);
    int max = ng_max(e->nVis * e->lineH - e->viewH, 0);
    e->scrollY = ng_clamp(e->scrollY + dyPx, 0, max);
    e->scrollX = ng_clamp(e->scrollX + dxPx, 0, sqlo_ed_hmax(e));
}
NG_MAYBE_UNUSED static void sqlo_ed_ensure_visible(sqlo_editor* e) {
    sqlo_ed_recalc(e);
    int ln = ed_line_of(e, (int)e->doc.caret);
    int row = ed_row_of_line(e, ln);
    if (row < 0) row = 0;
    int top = row * e->lineH - e->scrollY;
    if (top < 0) e->scrollY += top;
    else if (top + e->lineH > e->viewH) e->scrollY += top + e->lineH - e->viewH;
    e->scrollY = ng_clamp(e->scrollY, 0, ng_max(e->nVis * e->lineH - e->viewH, 0));
    int x = (int)ed_x_of_byte(e, ln, (int)e->doc.caret);
    int viewW = ng_max(e->viewW - e->gutterW - NG_EDITOR_PAD * 2, e->charW * 8);
    if (x < e->scrollX) e->scrollX = x;
    else if (x > e->scrollX + viewW) e->scrollX = x - viewW;
    if (e->scrollX < 0) e->scrollX = 0;
}

/* --------------------------------------------------------------- find ----- */
/* One byte-compare rule, shared by the search below and the Replace button's
   "is the selection the pattern?" question in ui_action.h: the n bytes of the
   document at [s, e) against the needle, ASCII case-folded when matchCase is 0.
   Two readers, one rule - a search that folds one way and a replace that folds
   another writes over text the search never showed as a match. */
NG_MAYBE_UNUSED static int ed_bytes_match(const char* doc, int s, int e, const char* needle, int matchCase) {
    size_t n = strlen(needle);
    if ((size_t)(e - s) != n) return 0;
    for (size_t k = 0; k < n; k++) {
        char x = doc[s + (int)k], y = needle[k];
        if (!matchCase) { if (x >= 'a' && x <= 'z') x = (char)(x - 32); if (y >= 'a' && y <= 'z') y = (char)(y - 32); }
        if (x != y) return 0;
    }
    return 1;
}

NG_MAYBE_UNUSED static int sqlo_ed_find(sqlo_editor* e, const char* needle, int from,
                                          int* start, int* end, int matchCase) {
    size_t n = strlen(needle);
    if (!n || (size_t)from > e->doc.len) return 0;
    const char* hay = e->doc.s;
    for (size_t i = (size_t)from; i + n <= e->doc.len; i++) {
        if (ed_bytes_match(hay, (int)i, (int)(i + n), needle, matchCase)) {
            *start = (int)i; *end = (int)(i + n); return 1;
        }
    }
    return 0;
}

/* --------------------------------------------------------- bracket match -- */
NG_MAYBE_UNUSED static int ed_run_at_byte(sqlo_editor* e, int byte) {
    if (!e->runs) return RUN_PLAIN;
    int ln = ed_line_of(e, byte), cp = e->lineCp[ln];
    for (int p = e->lineStart[ln]; p < byte; ) {
        int n = ng_u8_len((unsigned char)e->doc.s[p]);
        if (p + n > byte) break;
        p += n; cp++;
    }
    if (cp < 0 || cp >= e->runsCap) return RUN_PLAIN;
    return e->runs[cp];
}
/* byte offset of the bracket matching the one under/behind the caret, or -1 */
NG_MAYBE_UNUSED static int sqlo_ed_match_bracket(sqlo_editor* e, int byte) {
    sqlo_ed_recalc(e);
    int at = byte;
    if ((size_t)at >= e->doc.len) at = (int)e->doc.len - 1;
    if (at < 0) return -1;
    if (e->doc.s[at] != '(' && e->doc.s[at] != ')' && at > 0) at = sqlo_ed_step_back(e, at);
    char c = e->doc.s[at];
    if (c != '(' && c != ')') return -1;
    int kind = ed_run_at_byte(e, at);
    if (kind == RUN_STRING || kind == RUN_COMMENT) return -1;
    int dir = (c == '(') ? 1 : -1, depth = 0;
    for (int p = at; p >= 0 && (size_t)p < e->doc.len; p += dir) {
        char ch = e->doc.s[p];
        if (ch != '(' && ch != ')') continue;
        kind = ed_run_at_byte(e, p);
        if (kind == RUN_STRING || kind == RUN_COMMENT) continue;
        if ((dir > 0 && ch == '(') || (dir < 0 && ch == ')')) depth++;
        else { depth--; if (depth == 0) return p; }
    }
    return -1;
}

/* -------------------------------------------------------------- paint ----- */
/* The diagnostic's own colour: the lexical rules are errors and get the red the
   execution error uses; a catalog's "unknown name" is a warning and gets amber,
   so the squiggle and its gutter mark say how bad the problem is. */
NG_MAYBE_UNUSED static ng_color ed_diag_color(const dat_diag* d) {
    return (d->sev == DAT_LINT_ERROR) ? th_err : th_warn;
}

/* The squiggle's geometry: a diagnostic's byte range mapped onto the lines it
   touches, one segment per line - the 0-based line index and the span's pixel
   endpoints in that line's own text coordinates (the line's first byte at 0,
   the same units ed_x_of_byte returns). Segments come back in document order;
   the painter maps each onto its visible row. A range that only touches a
   line's newline, an empty or inverted range, writes nothing and returns 0.
   No allocation, cap-limited: the unit test checks this exact mapping, and the
   paint path walks it once per frame. */
NG_MAYBE_UNUSED static int sqlo_ed_diag_spans(sqlo_editor* e, const dat_diag* d,
                                              int* lineOut, float* x0Out, float* x1Out, int cap) {
    if (!d || cap <= 0 || !e->doc.s) return 0;
    int a = ng_clamp(d->range.a, 0, (int)e->doc.len);
    int b = ng_clamp(d->range.b, 0, (int)e->doc.len);
    if (b <= a) return 0;
    int ln0 = ed_line_of(e, a);
    int ln1 = ed_line_of(e, b - 1);
    int n = 0;
    for (int ln = ln0; ln <= ln1 && n < cap; ln++) {
        int x0 = (ln == ln0) ? a - e->lineStart[ln] : 0;
        int x1 = (ln == ln1) ? b - e->lineStart[ln] : ed_line_len(e, ln);
        if (x1 <= x0) continue;              /* only the line's newline: nothing to mark */
        lineOut[n] = ln;
        x0Out[n] = ed_x_of_byte(e, ln, e->lineStart[ln] + x0);
        x1Out[n] = ed_x_of_byte(e, ln, e->lineStart[ln] + x1);
        n++;
    }
    return n;
}

/* Where the caret sits on screen. The completion popup is placed from this, so
   it can never drift away from where the caret is actually drawn - the editor
   owns both. cy is the bottom of the caret line: the popup hangs below. */
NG_MAYBE_UNUSED static void sqlo_ed_caret_xy(sqlo_editor* e, float x, float y, float w, float h,
                                               float* cx, float* cy) {
    if (!e->txt || w <= 0 || h <= 0) { *cx = x; *cy = y; return; }
    sqlo_ed_recalc(e);
    sqlo_ed_metrics(e);
    int lh = ng_max(e->lineH, 1);
    int line = ed_line_of(e, (int)e->doc.caret);
    int row  = ed_row_of_line(e, line);
    *cx = x + e->gutterW + NG_EDITOR_PAD + ed_x_of_byte(e, line, (int)e->doc.caret) - e->scrollX;
    *cy = y + row * lh - e->scrollY + lh;
}

NG_MAYBE_UNUSED static void sqlo_ed_draw(sqlo_editor* e, ng_gpu* gpu, float x, float y, float w, float h,
                                           int focused, double nowMs) {
    if (!e->txt || w <= 0 || h <= 0) return;
    e->viewW = (int)w; e->viewH = (int)h;
    sqlo_ed_recalc(e);
    sqlo_ed_metrics(e);
    /* The inks are re-read from the live palette on every draw, not once at
       init: th_pal is one shared symbol the Options dialog switches at runtime
       (th_set_theme, src/ui_action.h), and a cache filled only in sqlo_ed_init
       would freeze every tab's syntax colours in the scheme it was born in. */
    for (int i = 0; i < RUN_KINDS; i++) e->runColor[i] = sqlo_ed_run_color(i);
    int lh = ng_max(e->lineH, 1);
    float gutterX = x, textX = x + e->gutterW + NG_EDITOR_PAD;
    ng_gpu_set_clip(gpu, (int)x, (int)y, (int)w, (int)h);

    ng_gpu_rect(gpu, x, y, w, h, th_bg);
    ng_gpu_rect(gpu, gutterX, y, e->gutterW, h, th_gutter);
    ng_gpu_rect(gpu, x + e->gutterW, y, 1, h, th_border_soft);

    int caretLine = ed_line_of(e, (int)e->doc.caret);
    int first = ng_clamp(e->scrollY / lh, 0, ng_max(e->nVis - 1, 0));
    int last = ng_min(e->nVis, first + (int)(h / lh) + 2);
    size_t selLo = ng_min(e->doc.caret, e->doc.selAnchor);
    size_t selHi = ng_max(e->doc.caret, e->doc.selAnchor);
    int selOn = selHi > selLo;

    /* pass 1: line background, current line, selection */
    for (int row = first; row < last; row++) {
        int ln = e->visLine[row];
        float ly = y + row * lh - e->scrollY;
        if (ln == caretLine) ng_gpu_rect(gpu, x + e->gutterW + 1, ly, w - e->gutterW - 1, lh,
                                           focused ? th_curline : th_curline_dim);
        if (!selOn) continue;
        int lb = e->lineStart[ln], lend = ed_line_end(e, ln);
        if ((size_t)lend <= selLo || (size_t)lb >= selHi) continue;
        int full = (selLo <= (size_t)lb && selHi >= (size_t)lend);
        ng_color sc = focused ? th_sel : th_sel_dim;
        if (full || lb == lend) { ng_gpu_rect(gpu, x + e->gutterW + 1, ly, w - e->gutterW - 1, lh, sc); continue; }
        float a = textX + ed_x_of_byte(e, ln, (int)ng_max(selLo, (size_t)lb)) - e->scrollX;
        float b = textX + ed_x_of_byte(e, ln, (int)ng_min(selHi, (size_t)lend)) - e->scrollX;
        /* Clip the highlight to the visible text at BOTH ends. The endpoints
           themselves are document bytes; only this paint transform is
           scroll-relative. */
        /* One left edge per selection. Where the selection starts inside this
           row, the band starts at the anchor column. Where it covers the row
           from the row's first byte - every covered row but the anchor's, the
           bottom row of a multi-line selection included - the band starts at
           the text area's left edge, the same edge the fully-covered rows use. */
        float left = (selLo <= (size_t)lb) ? x + e->gutterW + 1
                                           : ng_max(a, x + e->gutterW + 1);
        float right = ng_min(b, x + w);
        if (right > left) ng_gpu_rect(gpu, left, ly, right - left, lh, sc);
    }

    /* pass 2: gutter, text, brackets */
    int pad = (lh - (e->ascent + e->descent)) / 2;
    if (pad < 0) pad = 0;
    for (int row = first; row < last; row++) {
        int ln = e->visLine[row];
        float ly = y + row * lh - e->scrollY;
        int lb = e->lineStart[ln], lend = ed_line_end(e, ln);

        char num[16];
        snprintf(num, sizeof(num), "%d", ln + 1);
        int uiLH = ng_text_line_height(e->txt, NG_FONT_UI, NG_GUTTER_FONT_SIZE);
        ng_color numCol = (ln == caretLine) ? th_gutter_cur : th_gutter_text;
        if (e->errLine >= 0 && ln == e->errLine) {
            /* the strip sits on the border between gutter and text so it marks
               the line without covering its number */
            ng_gpu_rect(gpu, x + e->gutterW - 2, ly, 3, (float)lh, th_err);
            numCol = th_err;
        }
        float nw = ng_text_width(e->txt, NG_FONT_UI, NG_GUTTER_FONT_SIZE, num, 0);
        ng_text_draw(gpu, e->txt, NG_FONT_UI, NG_GUTTER_FONT_SIZE,
                       x + e->gutterW - NG_GUTTER_PAD - nw, ly + (lh - uiLH) / 2.0f, num, numCol, (int)w);

        int fi = sqlo_ed_fold_at_row(e, row);
        if (fi >= 0) {
            float mx = x + NG_GUTTER_PAD, my = ly + lh / 2.0f;
            ng_color mark = th_gutter_cur;
            ng_gpu_rect(gpu, mx, my - 0.5f, (float)NG_FOLD_W - 3, 1, mark);
            if (e->foldFolded[fi]) ng_gpu_rect(gpu, mx + (NG_FOLD_W - 3) / 2.0f, my - (NG_FOLD_W - 3) / 2.0f, 1, (float)NG_FOLD_W - 3, mark);
        }

        /* the linter's mark on the line its diagnostic starts: a small triangle
           in the fold column - a different shape and place from the execution
           error's boundary strip, so a line carrying both says both. The first
           diagnostic on the line sets the colour. */
        for (int i = 0; i < e->nDiags; i++) {
            if (e->diags[i].start.line >= 1 && e->diags[i].start.line - 1 == ln) {
                float mx = x + NG_GUTTER_PAD + 1, my = ly + lh / 2.0f;
                ng_color lc = ed_diag_color(&e->diags[i]);
                ng_gpu_rect(gpu, mx, my - 2, 2, 1, lc);
                ng_gpu_rect(gpu, mx, my - 1, 4, 1, lc);
                ng_gpu_rect(gpu, mx, my,     6, 1, lc);
                ng_gpu_rect(gpu, mx, my + 1, 4, 1, lc);
                ng_gpu_rect(gpu, mx, my + 2, 2, 1, lc);
                break;
            }
        }

        if (lend > lb) {
            /* Start at the first byte inside the view; spend the budget out to
               the view's right edge. */
            int fb = lb, cboff = 0, tabbed = 0;
            for (int p = lb; p < lend; p++) if (e->doc.s[p] == '\t') { tabbed = 1; break; }
            if (e->scrollX > 0 && !tabbed) {
                /* Tabs place their stop relative to the start of the line, so a
                   line that has any cannot be started mid-way. Everything else
                   can. */
                fb = ed_byte_at_x(e, ln, (float)e->scrollX);
                if (fb < lb) fb = lb;
                if (fb > lend) fb = lend;
                for (int p = lb; p < fb; ) {
                    int nz = ng_u8_len((unsigned char)e->doc.s[p]);
                    if (nz <= 0 || p + nz > fb) break;
                    p += nz; cboff++;
                }
            }
            float ox = textX + ed_x_of_byte(e, ln, fb) - (float)e->scrollX;
            int budget = (int)(x + w - ox);
            if (lend > fb && budget > 0)
                ng_text_draw_rich(gpu, e->txt, e->face, e->em, ox, ly + pad,
                                    e->doc.s + fb, lend - fb, e->runs,
                                    e->lineCp[ln] + cboff, e->runsCap,
                                    e->runColor, th_text, budget);
            if (e->visHidden[row] > 0) {
                char tag[32];
                snprintf(tag, sizeof(tag), "... %d lines hidden", e->visHidden[row]);
                float lx = textX + ed_line_width(e, ln) - e->scrollX + 10;
                if (lx < x + w - 20)
                    ng_text_draw(gpu, e->txt, NG_FONT_UI, NG_GUTTER_FONT_SIZE, lx,
                                   ly + (lh - ng_text_line_height(e->txt, NG_FONT_UI, NG_GUTTER_FONT_SIZE)) / 2.0f,
                                   tag, th_text_faint, (int)(x + w - lx));
            }
        }

        int mb = sqlo_ed_match_bracket(e, (int)e->doc.caret);
        if (mb >= 0 && ed_line_of(e, mb) == ln) {
            float bx = textX + ed_x_of_byte(e, ln, mb) - e->scrollX;
            if (bx > x + e->gutterW && bx < x + w)
                ng_gpu_rect(gpu, bx - 1, ly, ng_text_width(e->txt, e->face, e->em, "(", 0) + 2, lh, th_bracket);
        }
    }

    /* pass 3: the linter's squiggles. Each diagnostic's byte range is mapped
       onto the lines it touches by sqlo_ed_diag_spans - the same function the
       headless tests check - and each segment's zigzag is axis-aligned rects,
       the batch's only vocabulary: a 2 px step alternating one px up and down,
       a square wave that reads as a squiggle at text size. The spans live on
       the frame's stack, capped by NG_LINT_MAXSEG: no allocation, and a runaway
       literal keeps its first marks instead of the frame. A segment on a line
       folded away finds no row and is skipped; the band is clamped to the view
       and sits in the row's descent, under the glyphs. */
    {
        int  segLine[NG_LINT_MAXSEG], segDiag[NG_LINT_MAXSEG];
        float segX0[NG_LINT_MAXSEG], segX1[NG_LINT_MAXSEG];
        int nseg = 0;
        for (int i = 0; i < e->nDiags && nseg < NG_LINT_MAXSEG; i++) {
            int got = sqlo_ed_diag_spans(e, &e->diags[i], segLine + nseg,
                                         segX0 + nseg, segX1 + nseg,
                                         NG_LINT_MAXSEG - nseg);
            for (int k = 0; k < got; k++) segDiag[nseg + k] = i;
            nseg += got;
        }
        for (int s = 0; s < nseg; s++) {
            int ln = segLine[s];
            int lo = first, hi = last - 1, row = -1;
            while (lo <= hi) {                    /* visLine is sorted: binary search */
                int mid = (lo + hi) / 2;
                if (e->visLine[mid] == ln) { row = mid; break; }
                if (e->visLine[mid] < ln) lo = mid + 1; else hi = mid - 1;
            }
            if (row < 0) continue;
            float ly2 = y + row * lh - e->scrollY;
            float sy = ly2 + lh - 3;              /* the row's last two px, in the descent */
            if (sy < ly2) sy = ly2;
            float left  = ng_max(textX + segX0[s] - (float)e->scrollX, x + e->gutterW + 1);
            float right = ng_min(textX + segX1[s] - (float)e->scrollX, x + w);
            if (right <= left) continue;
            ng_color lc = ed_diag_color(&e->diags[segDiag[s]]);
            int up = 0;
            for (float px = left; px < right; px += 2.0f) {
                float step = ng_min(2.0f, right - px);
                ng_gpu_rect(gpu, px, sy + (float)up, step, 1, lc);
                up ^= 1;
            }
        }
    }

    /* caret */
    if (focused) {
        int row = ed_row_of_line(e, caretLine);
        if (row >= first && row < last) {
            ng_color cc = th_caret;
            if (!sqlo_caret_on(nowMs, e->caretHoldUntil, e->caretSolid)) cc.a = 0;
            if (cc.a) {
                float cx = textX + ed_x_of_byte(e, caretLine, (int)e->doc.caret) - e->scrollX;
                ng_gpu_rect(gpu, cx, y + row * lh - e->scrollY, NG_CARET_W, lh, cc);
            }
        }
    }
    ng_gpu_reset_clip(gpu);
}

/* ------------------------------------------------------------- minimap ---- */
/* A picture of the whole document in a narrow strip: one row per document row,
   the row as long as the line is, coloured by what the line starts with. A
   scroll bar thumb says where you are; it cannot say how much there is, or that
   the bottom third of the file is one comment. Drawn when the document is taller
   than the pane - the same fact that puts a thumb on the vertical bar - taking
   its width from the text column rather than lying over it: a picture laid over
   the text hides the text. */

NG_MAYBE_UNUSED static int sqlo_ed_mm_w(sqlo_editor* e, float paneW, float paneH) {
    if (NG_MINIMAP_W <= 0) return 0;
    if ((double)e->nVis * (double)e->lineH <= (double)paneH) return 0;  /* all of it fits */
    /* The text keeps a floor of its own. A strip that leaves twenty characters of
       query is a strip drawn on top of the question. */
    int avail = (int)paneW - NG_MINIMAP_W - e->gutterW - 2 * NG_EDITOR_PAD;
    if (avail < 20 * ng_max(e->charW, 1)) return 0;
    return NG_MINIMAP_W;
}

/* Where a line's bar starts and how wide it is, in the text's own pixels, and
   which colour kind names it. Leading whitespace moves the bar right rather than
   lengthening it, so an indented clause reads as indented; a blank line draws
   nothing, which is what whitespace looks like when the shape is the point.
   Width is arithmetic: the face is monospace, so a codepoint is a column. CJK
   and combining marks measure short here - on a strip scaled to 60 px that is a
   fraction of a pixel, cheaper than walking the atlas for every line of a ten
   thousand line script on every frame. */
NG_MAYBE_UNUSED static void ed_mm_line(sqlo_editor* e, int line, int* kindOut,
                                         float* indentOut, float* widthOut) {
    *kindOut = RUN_PLAIN; *indentOut = 0; *widthOut = 0;
    if (line < 0 || line >= e->nLines || !e->doc.s) return;
    int cp0 = e->lineCp[line];
    /* the newline counts as a codepoint of the line before it in that map */
    int cp1 = (line + 1 < e->nLines) ? e->lineCp[line + 1] - 1 : e->nRunsCp;
    if (cp1 < cp0) cp1 = cp0;
    int end = ed_line_end(e, line);
    int p = e->lineStart[line], cp = cp0, col = 0;
    while (p < end) {
        char c = e->doc.s[p];
        if (c == ' ')       { col++; }
        else if (c == '\t') { col += NG_TAB_STOPS - (col % NG_TAB_STOPS); }
        else break;
        p++; cp++;
    }
    int len = cp1 - cp;
    if (len < 0) len = 0;
    if (len == 0 && col == 0) return;                 /* blank line */
    *kindOut = (e->runs && cp >= 0 && cp < e->nRunsCp) ? e->runs[cp] : RUN_PLAIN;
    *indentOut = (float)col * (float)ng_max(e->charW, 1);
    *widthOut  = (float)(col + len) * (float)ng_max(e->charW, 1);
}

/* The bar's colour. At sixty pixels wide the syntax palette stops being useful
   and starts being noise: every other line of a script begins with a keyword,
   so painting the keyword blue turns the strip into a block of blue and the
   shape - the whole point - disappears. What still reads at that size is the
   three-way distinction a person asks about: prose, code, and the line that is
   neither because the tokenizer could not read it. */
NG_MAYBE_UNUSED static ng_color ed_mm_color(sqlo_editor* e, int kind) {
    ng_color c;
    if (kind == RUN_COMMENT)      c = th_syn_comment;
    else if (kind == RUN_BAD)     c = th_err;
    else                          c = th_text_faint;
    c.a = 200;                      /* the strip is a picture of the text, not the
                                       text: it should read as quieter than it */
    (void)e;
    return c;
}

/* Where the pane would go if the pointer pressed at py inside the strip. The
   clicked line lands in the middle of the pane, which is the answer a jump wants;
   the ends clamp to the ends. */
NG_MAYBE_UNUSED static int sqlo_ed_mm_scroll(sqlo_editor* e, float y, float h, float py) {
    float content = (float)e->nVis * (float)e->lineH;
    if (h <= 0 || content <= 0) return e->scrollY;
    float row = (py - y) / h * (float)e->nVis;
    int view = (e->viewH > 0) ? e->viewH : (int)h;
    int top = (int)(row * (float)e->lineH - (float)view * 0.5f);
    return ng_clamp(top, 0, (int)(content - (float)view));
}

/* Draw the strip in [x,y,w,h]. `previewY`, when at or above 0, is the pointer:
   the rectangle a press there would produce is drawn before the press, so the
   click's answer is visible while it is still only being considered. Drawn
   inside the strip: a preview near a border has to be clamped the way the press
   itself is, or it promises a pane position no press can reach. `prevY`/`prevH`
   come back with that rectangle in window coordinates (-1 for none), so a test
   can name where it landed. */
NG_MAYBE_UNUSED static int sqlo_ed_mm_draw(sqlo_editor* e, ng_gpu* gpu,
                                             float x, float y, float w, float h,
                                             float previewY, float* prevY, float* prevH) {
    int bars = 0;
    if (NG_MINIMAP_W <= 0 || e->nVis <= 0 || h <= 0 || w <= 0) return 0;
    ng_gpu_rect(gpu, x, y, w, h, th_bg_dim);

    float textW = (float)sqlo_ed_text_w(e);
    if (textW < 1) textW = 1;
    float inner = w - 2 * NG_MINIMAP_PAD;
    if (inner < 1) inner = 1;
    float scale = inner / textW;

    /* One rectangle per strip pixel at most. */
    /* the viewport's shade, laid before the bars so the bars stay crisp inside it */
    {
        float cAll = (float)e->nVis * (float)e->lineH;
        float vh0 = (float)(e->viewH > 0 ? e->viewH : (int)h);
        if (cAll > vh0) {
            float vy0 = y + (float)e->scrollY / cAll * h;
            float vp0 = ng_max(vh0 / cAll * h, 3.0f);
            if (vy0 + vp0 > y + h) vy0 = ng_max(y + h - vp0, y);
            ng_gpu_rect(gpu, x, vy0, w, vp0, th_mm_view);
        }
    }

    float rowH = h / (float)e->nVis;
    int step = 1;
    if (rowH < 1.0f) step = (int)(1.0f / rowH) + 1;
    float groupH = ng_max((float)step * rowH, 1.0f);
    for (int sr = 0; ; sr++) {
        int r0 = sr * step;
        if (r0 >= e->nVis) break;
        /* The first line of the group represents it. The other cheap choice is the
           widest line in the group, wrong in exactly the case that matters: a file
           long enough to group has a long line in nearly every group, so the strip
           fills into one solid column and the gaps between statements - how the eye
           finds the blocks - are gone. A sample says what the file is like; a
           maximum says only that it is wide. */
        int kind; float ind = 0, wide = 0;
        ed_mm_line(e, e->visLine[r0], &kind, &ind, &wide);
        if (wide <= 0) continue;
        float bx = x + NG_MINIMAP_PAD + ind * scale;
        float bw = (wide - ind) * scale;
        if (bw < 1) bw = 1;
        if (bx + bw > x + NG_MINIMAP_PAD + inner) bw = x + NG_MINIMAP_PAD + inner - bx;
        if (bw <= 0) continue;
        ng_gpu_rect(gpu, bx, y + (float)r0 * rowH, bw, groupH, ed_mm_color(e, kind));
        bars++;
    }

    /* Which part of the file the pane is showing. The shade goes down before the
       bars and the frame after them: painted last, that shade sits on top of the
       lines it is marking, and the picture goes pale exactly inside the region the
       person is looking at. */
    float content = (float)e->nVis * (float)e->lineH;
    float vh = (float)(e->viewH > 0 ? e->viewH : (int)h);
    if (content > 0 && vh > 0) {
        float vp = ng_max(vh / content * h, 3.0f);
        float vy = y + (float)e->scrollY / content * h;
        if (vy + vp > y + h) vy = ng_max(y + h - vp, y);
        if (content > vh) {
            ng_gpu_rect(gpu, x, vy, w, 1, th_border);
            ng_gpu_rect(gpu, x, vy + vp - 1, w, 1, th_border);
            ng_gpu_rect(gpu, x, vy, 1, vp, th_border);
            ng_gpu_rect(gpu, x + w - 1, vy, 1, vp, th_border);
        }
        if (previewY >= 0) {
            /* Asked of the press's own function, then mapped into the strip the way
               the viewport box is mapped - clamp included. */
            float py = y + (float)sqlo_ed_mm_scroll(e, y, h, previewY) / content * h;
            if (py + vp > y + h) py = y + h - vp;
            if (py < y) py = y;
            ng_gpu_rect(gpu, x + 1, py, w - 2, vp, th_mm_view);
            if (prevY) *prevY = py;
            if (prevH) *prevH = vp;
        } else if (prevY && prevH) {
            *prevY = -1.0f; *prevH = 0.0f;
        }
    }
    return bars;
}



#endif
