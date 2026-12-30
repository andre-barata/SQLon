/*
SQLon - ui_fieldui.h
The shared one-line text box: the skin every field in the app wears (the Connect
form's inputs, the path box, the find bar), drawn from the model in ui_field.h.
Moved here from src/ui_modal.h (where it lived as ui_field_*, reaching into the
app's sqlo_app) and parameterised on hooks: the font arrives as an argument, the
caret clock as a resolved bool (the app owns the blink phase and the focus rule),
the clipboard as a two-function hook struct.

What stays in the app is behaviour, not field behaviour: which box has focus
(ui_focused_field), the modal's grouping rule (ui_field_same_group), the blink
clock (ui_caret_tick / ui_caret_on), and the thin ui_field_* adapters that point
this library at the app's font.

View invariants (view/viewStart/viewKnown) belong to the field, not the skin:
ui_fieldui_view() is the only place they are computed; the hit, drag and key paths
assume them current, and the test harness reads them directly.

The caret tail (clamp to the box's right edge, record
caretX whether or not the blink shows it, draw when the clock says on) is one
tail here, reached by every path that draws the box; the font and clipboard
arrive as parameters.
*/
#ifndef UI_FIELDUI_H
#define UI_FIELDUI_H

#include <stdlib.h>
#include <string.h>

#include "ng_config.h"
#include "ng_common.h"
#include "ng_gpu.h"
#include "ng_text.h"
#include "ui_field.h"
#include "ui_keycodes.h"

/* ---- hooks -------------------------------------------------------------------
   copy: hand the text to the host clipboard. paste: return a malloc'd string
   or NULL (the library frees it). The app fills this with its host's
   sqlo_clip_copy / sqlo_clip_paste. */
typedef struct {
    void (*copy)(const char* text);
    char* (*paste)(void);
} ui_fieldui_clip;

/* ---- declarations -----------------------------------------------------------
   Definitions compile only in the TU that defines UI_FIELDUI_IMPL (libs/ui/
   ui.c for the app; a test that wants the skin defines the gate itself). */
void ui_trim(char* s);
void ui_fieldui_init(ui_field* f, const char* lab, const char* val, int masked);
int  ui_fieldui_prefix_x(ng_text* t, ui_field* f, int byte);
int  ui_fieldui_caret_x(ng_text* t, ui_field* f);
void ui_fieldui_view(ng_text* t, ui_field* f);
void ui_fieldui_paint(ng_gpu* g, ng_text* t, ui_field* f, int caretOn);
void ui_fieldui_hit_at(ng_text* t, ui_field* f, int mx, int extend);
void ui_fieldui_hit(ng_text* t, ui_field* f, int mx);
void ui_fieldui_drag(ng_text* t, ui_field* f, int mx);
void ui_fieldui_copy(ui_field* f, const ui_fieldui_clip* clip);
void ui_fieldui_cut(ng_text* t, ui_field* f, const ui_fieldui_clip* clip);
void ui_fieldui_paste(ng_text* t, ui_field* f, const ui_fieldui_clip* clip);
int  ui_fieldui_key(ng_text* t, ui_field* f, int key, int mods,
                      const ui_fieldui_clip* clip);

/* ---------------------------------------------------------- implementation ---- */
#ifdef UI_FIELDUI_IMPL
#ifndef UI_FIELDUI_IMPL_DONE
#define UI_FIELDUI_IMPL_DONE

/* In place: strip leading and trailing blanks. */
void ui_trim(char* s) {
    char* p = s;
    while (*p == ' ' || *p == '\t') p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
}

void ui_fieldui_init(ui_field* f, const char* lab, const char* val, int masked) {
    ui_field_init(f);
    snprintf(f->lab, sizeof f->lab, "%s", lab);
    f->face = NG_FONT_UI; f->em = NG_UI_FONT_SIZE;
    ui_field_set(f, val ? val : "");
    f->masked = masked;
}

/* x of the caret, measured with the face that will draw the text: the caret has
   to sit on the same codepoint the user last typed, at any font size. Measuring
   the whole prefix rather than summing glyphs is what keeps the two from
   drifting once a face kerns. */
int ui_fieldui_prefix_x(ng_text* t, ui_field* f, int byte) {
    char tmp[UI_FIELD_MAX];
    snprintf(tmp, sizeof tmp, "%.*s", byte, f->v);
    return f->x + 8 + ng_text_advance(t, f->face, f->em, tmp, 0);
}
/* where the caret sits, in screen coordinates: the text's own answer minus the
   scroll. The model's caret is the byte; this is the pixel. */
int ui_fieldui_caret_x(ng_text* t, ui_field* f) {
    return ui_fieldui_prefix_x(t, f, f->caret);
}

/* How far the text is scrolled off the left of the box, and which codepoint the cut
   falls on.

   One stored pair serves the draw, the click test and the test harness: the
   click test - which measures the same text from the same origin - sees the
   scroll offset and the cut's codepoint the draw used. */
void ui_fieldui_view(ng_text* t, ui_field* f) {
    int inner = f->w - 16;
    if (inner <= 0) { f->view = 0; f->viewStart = 0; f->viewKnown = 1; return; }  /* no box yet */
    int off = ui_fieldui_caret_x(t, f) - (f->x + 8);      /* the caret's place in the text */
    /* Bring the caret into the box by the least movement that manages it. The view is
       not re-derived from the caret: a box scrolled to the end of a long path stays
       scrolled when a click picks a character out of the middle of it, so the text
       does not slide sideways under a pointer that just chose from it. */
    if (off < f->view) f->view = off;
    else if (off > f->view + inner) f->view = off - inner;
    /* Cut on a codepoint, and keep the pixels of the cut that actually happened:
       the draw begins at viewStart and the click measures from view, so a click
       lands on the character under the pointer rather than one a few pixels off. */
    size_t len = strlen(f->v);
    for (size_t i = 0; ; i = ng_u8_next(f->v, len, i)) {
        int adv = ui_fieldui_prefix_x(t, f, (int)i) - (f->x + 8);
        if (adv >= f->view) { f->viewStart = (int)i; f->view = adv; break; }
        if (!f->v[i]) break;
    }
    f->viewKnown = 1;
}

/* The masked draw seen from the right: how many codepoints the value holds, and
   which of them is the leftmost square on screen. The draw and the pointer both
   go through here, because the squares are a uniform 8 px grid and the two must
   agree on which square is where or a click lands beside the square it was on. */
static void ui_fieldui_mask_view(const ui_field* f, int inner, int* ncp, int* start) {
    size_t vlen = strlen(f->v);
    int n = 0;
    for (size_t i = 0; i < vlen; i = ng_u8_next(f->v, vlen, i)) n++;
    int room = inner / 8;
    *ncp = n;
    *start = n > room ? n - room : 0;
}
/* The two directions of the square grid's index: column to byte, and bytes back
   to column. A square stands for one codepoint, so the mapping is a count. */
static int ui_fieldui_byte_at_col(const ui_field* f, int col) {
    size_t vlen = strlen(f->v);
    int b = 0, n = 0;
    while (n < col && (size_t)b < vlen) { b = (int)ng_u8_next(f->v, vlen, (size_t)b); n++; }
    return b;
}
static int ui_fieldui_col_at_byte(const ui_field* f, int byte) {
    size_t vlen = strlen(f->v);
    int n = 0;
    for (size_t i = 0; (int)i < byte && i < vlen; i = ng_u8_next(f->v, vlen, i)) n++;
    return n;
}

/* What goes inside the box: the text (or the squares that stand for hidden text),
   the selection band, the caret. The Connect form's boxes, the path box and the
   find bar all come through here, so a selection is the same colour and height
   everywhere and the caret sits exactly where a click put it - both measured with
   the box's own face, not one the draw happened to be using.

   Everything here is clipped to the inside of the box. A box scrolled along a path
   longer than itself draws text past its own left edge - that is what scrolling
   means - and unclipped, text that runs out lands on the panel, the label above,
   even the scrim outside the dialog; clipping is what makes a scrolled box read as
   a window onto a longer name. The maxW passed to ng_text_draw is not enough on
   its own: the glyph past the limit is emitted before the loop notices.

   caretOn is the caller's answer to "should the caret show this frame": focus and
   the blink clock, resolved before the call. The library owns no clock. */
void ui_fieldui_paint(ng_gpu* g, ng_text* t, ui_field* f, int caretOn) {
    int lh = ng_text_line_height(t, f->face, f->em);
    int inner = f->w - 16, ty = f->y + (f->h - lh) / 2;
    if (!f->viewKnown) ui_fieldui_view(t, f);   /* a value set from outside, never edited */
    ng_gpu_clip_push(g);
    ng_gpu_clip_intersect(g, f->x + 1, f->y + 1, f->w - 2, f->h - 2);
    int cx;
    const int per = 8;   /* the mask's square grid, one square per codepoint */
    int mncp = 0, mstart = 0;
    if (f->masked) ui_fieldui_mask_view(f, inner, &mncp, &mstart);

    /* One selection band for both variants: the two boxes measure the pick-out
       in their own space - codepoint prefixes for the visible text, the mask's
       square grid for hidden text - and draw the same band under the same clip,
       so it is measured per variant and drawn once, under the text or the
       squares either way. */
    {
        int sa = 0, sb = 0;
        if (ui_field_range(f, &sa, &sb)) {
            int x0, x1;
            if (!f->masked) {
                /* the band is measured from the same prefixes the caret is measured
                   from, so it starts and ends on codepoints rather than inside one */
                int pre = f->view;
                int xa = ui_fieldui_prefix_x(t, f, sa) - (f->x + 8);
                int xb = ui_fieldui_prefix_x(t, f, sb) - (f->x + 8);
                x0 = f->x + 8 + xa - pre;
                x1 = f->x + 8 + xb - pre;
            } else {
                /* the band spans whole squares, measured with the same grid the
                   squares are drawn on: Ctrl+A and a drag show the same pick-out an
                   unmasked box shows, and the squares are drawn on top of it */
                x0 = f->x + 8 + (ui_fieldui_col_at_byte(f, sa) - mstart) * per;
                x1 = f->x + 8 + (ui_fieldui_col_at_byte(f, sb) - mstart) * per;
            }
            if (x0 < f->x + 6) x0 = f->x + 6;
            if (x1 > f->x + f->w - 6) x1 = f->x + f->w - 6;
            if (x1 > x0) ng_gpu_rect(g, x0, f->y + 3, x1 - x0, f->h - 6, th_sel);
        }
    }

    if (!f->masked) {
        int vs = f->viewStart, pre = f->view;
        /* One mapping for the whole box: a character `view` px into the value is drawn
           at f->x + 8 + (its advance) - view. The caret, selection band and hit test
           all compute it that way; the substring begins at the
           cut (viewStart), i.e. at the box's own text origin, needing no offset -
           charging the scroll to the substring as well would charge it twice. */
        int origin = f->x + 8;
        int advShown = ng_text_advance(t, f->face, f->em, f->v + vs, 0);
        f->drawX = origin;            /* the number the draw below is given, not one
                                         written beside it: a record computed
                                         separately from the drawing proves nothing */
        f->drawW = advShown > inner ? inner : advShown;
        ng_text_draw(g, t, f->face, f->em, origin,
                       ty, f->v + vs, th_text_bright, inner);
        cx = ui_fieldui_caret_x(t, f) - pre;
    } else {
        /* squares rather than the characters: they say "hidden" without leaking the
           shape of what was typed. One square per codepoint, not per byte, or a
           typed accent would show up as three. Scrolled from the right, so the
           character just typed is the one on screen. */
        f->drawX = f->x + 8;
        f->drawW = (mncp - mstart) * per;
        for (int i = mstart; i < mncp; i++)
            ng_gpu_rect(g, f->x + 8 + (i - mstart) * per, f->y + (f->h - 5) / 2, 5, 5, th_text_bright);
        cx = f->x + 8 + (ui_fieldui_col_at_byte(f, f->caret) - mstart) * per;
    }
    /* the one caret tail, for both variants: clamp to the box, record where the
       caret is whether or not the blink shows it, draw when the clock says on */
    if (cx > f->x + f->w - 8 - NG_CARET_W) cx = f->x + f->w - 8 - NG_CARET_W;
    if (cx < f->x + 6) cx = f->x + 6;
    f->caretX = cx;
    if (caretOn)
        ng_gpu_rect(g, cx, f->y + 5, NG_CARET_W, f->h - 10, th_caret);
    ng_gpu_clip_pop(g);
}

void ui_fieldui_hit_at(ng_text* t, ui_field* f, int mx, int extend) {
    /* A masked field shows squares, and the squares are a uniform 8 px grid the
       draw lays out from the right, so the pointer maps to a square by the same
       arithmetic the draw uses: a press puts the caret on the square under it,
       a drag extends from where the press left it - the rule every unmasked box
       already follows. The column is kept on the squares that are on screen, so
       a drag out past either edge stops at the first or the last square. */
    if (f->masked) {
        int ncp, start;
        ui_fieldui_mask_view(f, f->w - 16, &ncp, &start);
        int col = start + (mx - f->x - 8) / 8;
        if (col < start) col = start;
        if (col > ncp) col = ncp;
        ui_field_move(f, ui_fieldui_byte_at_col(f, col), extend);
        return;
    }
    size_t len = strlen(f->v);
    int best = 0, bestD = 1 << 30;
    for (size_t i = 0; ; i = ng_u8_next(f->v, len, i)) {
        int px = ui_fieldui_prefix_x(t, f, (int)i) - f->view;
        int d = ng_abs(px - mx);
        if (d < bestD) { bestD = d; best = (int)i; }
        if (!f->v[i]) break;
    }
    ui_field_move(f, best, extend);
}
void ui_fieldui_hit(ng_text* t, ui_field* f, int mx) {
    ui_fieldui_hit_at(t, f, mx, 0);
    ui_fieldui_view(t, f);
}
/* The pointer went down in this box and moved: that is a selection, and the
   anchor stays where the press put it. */
void ui_fieldui_drag(ng_text* t, ui_field* f, int mx) {
    ui_fieldui_hit_at(t, f, mx, 1);
    ui_fieldui_view(t, f);
}

/* ---- the clipboard and the keys --------------------------------------------
   Both take the hook struct: the library has no clipboard of its own. */
void ui_fieldui_copy(ui_field* f, const ui_fieldui_clip* clip) {
    char tmp[UI_FIELD_MAX];
    ui_field_sel_text(f, tmp, sizeof tmp);
    if (tmp[0]) clip->copy(tmp);
}
/* Ctrl+X. A box with nothing selected cuts the whole value: that is what the key
   means in every other box on this machine, and a form where Ctrl+X did nothing
   at all was the alternative. */
void ui_fieldui_cut(ng_text* t, ui_field* f, const ui_fieldui_clip* clip) {
    if (!ui_field_range(f, NULL, NULL)) ui_field_select_all(f);
    ui_fieldui_copy(f, clip);
    ui_field_kill(f);
    ui_fieldui_view(t, f);
}
void ui_fieldui_paste(ng_text* t, ui_field* f, const ui_fieldui_clip* clip) {
    char* txt = clip->paste();
    if (!txt) return;
    ui_field_insert_text(f, txt);     /* one line per field: a newline ends it */
    free(txt);
    ui_fieldui_view(t, f);
}

/* One keystroke, one box, every dialog. Returns 0 for a key the box does not own -
   Tab, Enter, Escape - because what those mean belongs to the form: one of them
   answers the question the form is asking.

   Ctrl+arrows go by words, and the word is the editor's word (ng_word_is), so
   Ctrl+Left means the same in a path and in a query. Ctrl+Backspace/Ctrl+Delete
   take a word out, how a wrong server name is undone one name at a time. */
int ui_fieldui_key(ng_text* t, ui_field* f, int key, int mods,
                     const ui_fieldui_clip* clip) {
    int sh = (mods & UI_SHIFT) ? 1 : 0, ct = (mods & UI_CTRL) ? 1 : 0;
    if (ct) {
        switch (key) {
            case UI_KEY_LEFT:      ui_field_word_left(f, sh);  break;
            case UI_KEY_RIGHT:     ui_field_word_right(f, sh); break;
            case UI_KEY_HOME:      ui_field_home(f, sh);       break;
            case UI_KEY_END:       ui_field_end(f, sh);        break;
            case UI_KEY_BACKSPACE: ui_field_kill_word_back(f); break;
            case UI_KEY_DELETE:    ui_field_kill_word_fwd(f);  break;
            case UI_KEY_INS:       ui_fieldui_copy(f, clip); return 1;   /* Ctrl+Ins */
            case UI_KEY_LETTER('a'): ui_field_select_all(f); break;
            case UI_KEY_LETTER('c'): ui_fieldui_copy(f, clip); return 1;
            case UI_KEY_LETTER('x'): ui_fieldui_cut(t, f, clip);  return 1;
            case UI_KEY_LETTER('v'): ui_fieldui_paste(t, f, clip); return 1;
            default: return 0;
        }
        ui_fieldui_view(t, f);
        return 1;
    }
    switch (key) {
        case UI_KEY_LEFT:      ui_field_left(f, sh);  break;
        case UI_KEY_RIGHT:     ui_field_right(f, sh); break;
        case UI_KEY_HOME:      ui_field_home(f, sh);   break;
        case UI_KEY_END:       ui_field_end(f, sh);    break;
        case UI_KEY_BACKSPACE: ui_field_backspace(f); break;
        case UI_KEY_DELETE:    ui_field_del(f);       break;
        case UI_KEY_INS:
            /* the other keyboard's paste, and only with its key: Shift+Ins. Pressed
               on its own, Insert means nothing in this program - a paste nobody asked
               for is the worst thing a stray key can do to a name being typed. */
            if (sh) { ui_fieldui_paste(t, f, clip); return 1; }
            return 0;
        default: return 0;
    }
    ui_fieldui_view(t, f);
    return 1;
}

#endif /* UI_FIELDUI_IMPL_DONE */
#endif /* UI_FIELDUI_IMPL */

#endif /* UI_FIELDUI_H */