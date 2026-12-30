/*
 * ui_field.h - one line of text that a person edits.
 *
 * The five boxes of the Connect form, the path box and the find bar are one object:
 * a value, a caret, a selection. Arrow-left and Backspace ask where the previous
 * codepoint starts - the byte before the caret, never the byte after it, which
 * for ASCII answers "here" and leaves the caret where it was.
 *
 * This file is the model only: no drawing, no pixels, no key codes; unit-testable
 * without a GPU. The drawing, the
 * x-to-caret mapping and the key-code mapping live in ui.h, over the one type
 * defined here.
 *
 * A field is deliberately NOT the editor. The editor is a document: lines, folds,
 * syntax runs, undo, an anchor, per-tab state - a form needs none of it, and five
 * forms would carry five documents. What the two share is the rule for what one
 * word of text is - ng_word_is, in ng_common.h - so Ctrl+Left in a path and
 * Ctrl+Left in a query agree.
 */
#ifndef UI_FIELD_H
#define UI_FIELD_H

#include "ng_common.h"

#define UI_FIELD_MAX 256          /* bytes the box holds, the NUL included */

typedef struct {
    char lab[40];                   /* the name drawn above the box */
    char v[UI_FIELD_MAX];
    int  caret;                     /* byte offset into v, always a codepoint start */
    int  a0;                        /* selection anchor, -1 for no selection */
    int  masked;                    /* show dots; the text behind is unchanged */
    int  x, y, w, h;                /* the box the layout gave it; 0 until it has one */
    int  face, em;                  /* the face this box is drawn and measured in */
    int  view;                      /* px of text scrolled off the left edge */
    int  viewStart;                 /* the codepoint that cut falls on */
    int  viewKnown;                 /* 0 until something has measured `view` */
    /* Where the painter actually put the text and the caret. A box can hold a name
       wider than it is, and the scroll has to be charged once: the caret, selection
       band, hit test and glyphs are four separate computations of "which pixel is
       this character". Recording what the draw did lets a test ask whether they
       still agree, instead of redoing one and calling the agreement a measurement. */
    int  drawX, drawW;              /* the text shown: where it starts, how wide */
    int  caretX;                    /* the caret's column, blink aside; -1 before a draw */
} ui_field;


/* ---- declarations: always visible, so any TU can call the library --------
   The definitions below compile only in the TU that defines UI_FIELD_IMPL
   (libs/ui/ui.c for the app, the test's own TU for the unit tests). */
void ui_field_init(ui_field* f);
void ui_field_set(ui_field* f, const char* s);
int ui_field_len(const ui_field* f);
int ui_field_step_fwd(const ui_field* f, int i);
int ui_field_step_back(const ui_field* f, int i);
int ui_field_word_fwd(const ui_field* f, int i);
int ui_field_word_back(const ui_field* f, int i);
void ui_field_word_at(const ui_field* f, int byte, int* a, int* b);
int ui_field_clamp(ui_field* f, int to);
void ui_field_move(ui_field* f, int to, int extend);
void ui_field_left(ui_field* f, int extend);
void ui_field_right(ui_field* f, int extend);
void ui_field_home(ui_field* f, int extend);
void ui_field_end(ui_field* f, int extend);
void ui_field_word_left(ui_field* f, int extend);
void ui_field_word_right(ui_field* f, int extend);
void ui_field_select_all(ui_field* f);
int ui_field_range(const ui_field* f, int* a, int* b);
void ui_field_kill(ui_field* f);
int ui_field_sel_text(const ui_field* f, char* out, int n);
int ui_field_insert(ui_field* f, unsigned cp);
void ui_field_insert_text(ui_field* f, const char* s);
void ui_field_backspace(ui_field* f);
void ui_field_del(ui_field* f);
void ui_field_kill_word_back(ui_field* f);
void ui_field_kill_word_fwd(ui_field* f);
void ui_field_word_select(ui_field* f);

/* ---------------------------------------------------------- implementation ---- */
#ifdef UI_FIELD_IMPL
#ifndef UI_FIELD_IMPL_DONE
#define UI_FIELD_IMPL_DONE

void ui_field_init(ui_field* f) {
    f->v[0] = 0; f->caret = 0; f->a0 = -1; f->masked = 0;
    f->x = f->y = f->w = f->h = 0;
    f->face = 0; f->em = 0;
    f->view = 0; f->viewStart = 0; f->viewKnown = 0;
    f->drawX = 0; f->drawW = 0; f->caretX = -1;
}

/* The whole value, named from outside. The caret goes to the end, because the
   alternative - keeping a caret offset that pointed into the text that was just
   replaced - puts the caret inside a codepoint of the new string. */
void ui_field_set(ui_field* f, const char* s) {
    size_t i = 0, o = 0;
    while (s[i]) {
        size_t n = (size_t)ng_u8_len((unsigned char)s[i]);
        if (o + n >= sizeof f->v) break;        /* what does not fit is left out -
                                                   half a codepoint is not text */
        memcpy(f->v + o, s + i, n);
        o += n; i += n;
    }
    f->v[o] = 0;
    f->caret = (int)o; f->a0 = -1; f->view = 0; f->viewStart = 0; f->viewKnown = 0;
}
int ui_field_len(const ui_field* f) { return (int)strlen(f->v); }

/* ---------------------------------------------------- codepoints and words ---- */
int ui_field_step_fwd(const ui_field* f, int i) {
    int len = ui_field_len(f);
    if (i >= len) return len;
    return (int)ng_u8_next(f->v, (size_t)len, (size_t)i);
}
int ui_field_step_back(const ui_field* f, int i) {
    if (i <= 0) return 0;
    return (int)ng_u8_step_back(f->v, (size_t)i);
}
int ui_field_word_fwd(const ui_field* f, int i) {
    int len = ui_field_len(f);
    while (i < len && !ng_word_is(f->v[i])) i = ui_field_step_fwd(f, i);
    while (i < len &&  ng_word_is(f->v[i])) i = ui_field_step_fwd(f, i);
    return i;
}
int ui_field_word_back(const ui_field* f, int i) {
    while (i > 0 && !ng_word_is(f->v[ui_field_step_back(f, i)])) i = ui_field_step_back(f, i);
    while (i > 0 &&  ng_word_is(f->v[ui_field_step_back(f, i)])) i = ui_field_step_back(f, i);
    return i;
}
/* The word under or just before an offset - what a double click selects. A
   non-word character selects itself, so a double click on a path separator
   selects that one separator rather than the name either side of it. */
void ui_field_word_at(const ui_field* f, int byte, int* a, int* b) {
    int len = ui_field_len(f);
    if (!len) { *a = *b = 0; return; }
    if (byte >= len)
        byte = ui_field_step_back(f, len);  /* a click just past the last
                                                 character means that character */
    if (ng_word_is(f->v[byte])) {
        int s = byte, e = byte;
        while (s > 0 && ng_word_is(f->v[ui_field_step_back(f, s)])) s = ui_field_step_back(f, s);
        while (e < len && ng_word_is(f->v[e])) e = ui_field_step_fwd(f, e);
        *a = s; *b = e;
    } else { *a = byte; *b = ui_field_step_fwd(f, byte); }
}

/* ------------------------------------------------------------- caret ---- */
int ui_field_clamp(ui_field* f, int to) {
    int len = ui_field_len(f);
    if (to < 0) to = 0;
    if (to > len) to = len;
    /* An offset handed in from outside - a click's measurement, a saved value -
       can land between the bytes of one character. The caret belongs on a
       boundary, so it is put on the one before. */
    while (to > 0 && ((unsigned char)f->v[to] & 0xC0) == 0x80) to--;
    return to;
}
void ui_field_move(ui_field* f, int to, int extend) {
    to = ui_field_clamp(f, to);
    if (extend) { if (f->a0 < 0) f->a0 = f->caret; }
    else f->a0 = -1;
    f->caret = to;
}
void ui_field_left(ui_field* f, int extend)       { ui_field_move(f, ui_field_step_back(f, f->caret), extend); }
void ui_field_right(ui_field* f, int extend)      { ui_field_move(f, ui_field_step_fwd(f, f->caret), extend); }
void ui_field_home(ui_field* f, int extend)       { ui_field_move(f, 0, extend); }
void ui_field_end(ui_field* f, int extend)        { ui_field_move(f, ui_field_len(f), extend); }
void ui_field_word_left(ui_field* f, int extend)  { ui_field_move(f, ui_field_word_back(f, f->caret), extend); }
void ui_field_word_right(ui_field* f, int extend) { ui_field_move(f, ui_field_word_fwd(f, f->caret), extend); }
void ui_field_select_all(ui_field* f) {
    f->a0 = 0; f->caret = ui_field_len(f);
}
/* The selection, if there is one. Typing ends it whether or not it held
   anything: a field opened with Ctrl+A on empty text leaves the anchor at 0, and
   leaving it there means the second character typed kills the first. */
int ui_field_range(const ui_field* f, int* a, int* b) {
    if (f->a0 < 0 || f->a0 == f->caret) return 0;
    int lo = f->a0 < f->caret ? f->a0 : f->caret;
    int hi = f->a0 < f->caret ? f->caret : f->a0;
    if (a) *a = lo;                 /* callers often only want to know whether
                                       there is a selection at all */
    if (b) *b = hi;
    return 1;
}
void ui_field_kill(ui_field* f) {
    int a, b;
    int has = ui_field_range(f, &a, &b);
    f->a0 = -1;
    if (!has) return;
    memmove(f->v + a, f->v + b, strlen(f->v + b) + 1);
    f->caret = a;
}
int ui_field_sel_text(const ui_field* f, char* out, int n) {
    int a, b;
    if (!ui_field_range(f, &a, &b)) { if (n) out[0] = 0; return 0; }
    snprintf(out, (size_t)n, "%.*s", b - a, f->v + a);
    return 1;
}

/* ---------------------------------------------------------- editing ---- */
int ui_field_insert(ui_field* f, unsigned cp) {
    char enc[8];
    int n = ng_u8_encode(enc, cp);
    ui_field_kill(f);
    if (strlen(f->v) + (size_t)n >= sizeof f->v) return 0;    /* the box is full */
    size_t tail = strlen(f->v + f->caret);
    memmove(f->v + f->caret + n, f->v + f->caret, tail + 1);
    memcpy(f->v + f->caret, enc, (size_t)n);
    f->caret += n;
    return 1;
}
/* Text from somewhere else - the clipboard, a saved connection, a recent path.
   A field is one line, so a newline ends the value where it stands rather than
   turning the box into two. That is also what makes a value from a file with
   CRLF line endings fit in a box that has no lines. */
void ui_field_insert_text(ui_field* f, const char* s) {
    for (const char* p = s; p && *p; ) {
        int n = ng_u8_len((unsigned char)*p);
        unsigned cp = ng_u8_decode(p, n);
        p += n;
        if (cp < 32) { if (cp == '\r' || cp == '\n' || cp == '\t') break; continue; }
        if (!ui_field_insert(f, cp)) break;
    }
}
void ui_field_backspace(ui_field* f) {
    if (ui_field_range(f, NULL, NULL)) { ui_field_kill(f); return; }
    if (f->caret <= 0) return;
    int p = ui_field_step_back(f, f->caret);
    memmove(f->v + p, f->v + f->caret, strlen(f->v + f->caret) + 1);
    f->caret = p;
}
void ui_field_del(ui_field* f) {
    if (ui_field_range(f, NULL, NULL)) { ui_field_kill(f); return; }
    int len = ui_field_len(f);
    if (f->caret >= len) return;
    int nx = ui_field_step_fwd(f, f->caret);
    memmove(f->v + f->caret, f->v + nx, strlen(f->v + nx) + 1);
}
void ui_field_kill_word_back(ui_field* f) {
    if (ui_field_range(f, NULL, NULL)) { ui_field_kill(f); return; }
    int a = ui_field_word_back(f, f->caret);
    if (a == f->caret) return;
    memmove(f->v + a, f->v + f->caret, strlen(f->v + f->caret) + 1);
    f->caret = a;
}
void ui_field_kill_word_fwd(ui_field* f) {
    if (ui_field_range(f, NULL, NULL)) { ui_field_kill(f); return; }
    int b = ui_field_word_fwd(f, f->caret);
    if (b == f->caret) return;
    memmove(f->v + f->caret, f->v + b, strlen(f->v + b) + 1);
}
/* A double click's answer: the word the caret is on, selected. */
void ui_field_word_select(ui_field* f) {
    int a, b;
    ui_field_word_at(f, f->caret, &a, &b);
    f->a0 = a; f->caret = b;
}

#endif /* UI_FIELD_IMPL_DONE */
#endif /* UI_FIELD_IMPL */

#endif /* UI_FIELD_H */
