/*
SQLon - ui_combobox.h
The reusable combobox: a box with a dropdown arrow at its right edge; clicking
the box (or the arrow) opens a single-select list of text rows immediately below
it - no gap, box width - and picking a row selects it, collapses the list and
reports the pick through a callback.

It knows nothing about what the rows are (databases, ports, encodings): the
owner hands in an item list, a selection callback and flags. The Connect form
and the toolbar are both meant to wear it; neither is wired yet.

Two optional behaviours, both flags:
  * UI_COMBO_EDITABLE - the box is a text box (the ui_field model and the
    ui_fieldui skin, caret and all). Typing filters the list by PREFIX,
    case-insensitively, and the filtered list opens as the user types
    (filter-and-open; there is no inline ghost completion - one visible list of
    real candidates beats a half-typed word the user did not type). The chosen
    value sitting in the box is a label, not a filter: opening shows the whole
    list, and only text typed since the last open narrows it. The value on pick
    is the item's text, verbatim.
  * UI_COMBO_FOCUS_BORDER - the box wears the accent border while it holds the
    keyboard. Focusability itself is not a flag: the host owns the focus model,
    sets `focused`, and routes keys/chars through ui_combo_key / ui_combo_char
    (Tab is the host's: both return 0 for it).

The list is hand-drawn over the window the way the context menu and completion
list are (ui_skin_popup / ui_skin_row colours): a popup that must sit below its
box regardless of where the box sits in the layout tree, and must not take a
row of flow space. Geometry (box rect, row height, list rect) is computed by
ui_combo_layout() each frame from the placed rectangle and read back by the
click and key paths - the same "geometry recorded once, everyone reads it"
rule ui_fieldui_view follows.

Gate rule: DOC.md. Gate UI_COMBOBOX_IMPL; libs/ui/ui.c defines it for the app.
A TU that wants the whole widget defines UI_FIELD_IMPL, UI_FIELDUI_IMPL and
UI_COMBOBOX_IMPL; it includes nothing from src/.
*/
#ifndef UI_COMBOBOX_H
#define UI_COMBOBOX_H

#include "ng_config.h"
#include "ng_common.h"
#include "ng_gpu.h"
#include "ng_res.h"
#include "ng_text.h"
#include "ui_anim_pool.h"  /* the list's ramp registers its window here */
#include "ui_field.h"
#include "ui_fieldui.h"
#include "ui_keycodes.h"
#include "ui_skin.h"

#define UI_COMBO_MAX     64     /* items the list can hold                  */
#define UI_COMBO_MAXSHOW 8      /* rows on screen before the list scrolls   */
                                /* (the cap holds and the list scrolls        */
                                /* inside it - wheel, keys, pointer)          */

enum {
    UI_COMBO_EDITABLE     = 1u << 0,  /* the box is a text box; typing filters */
    UI_COMBO_FOCUS_BORDER = 1u << 1,  /* accent border while `focused`         */
    UI_COMBO_PANEL_BG     = 1u << 2,  /* panel-toned box instead of the flat
                                         input background (toolbar look)       */
    UI_COMBO_BORDERLESS   = 1u << 3   /* no visible border at any state (the
                                         toolbar's database box sits on
                                         the panel tone, rounded, no line)     */
};

typedef struct ui_combo ui_combo;
struct ui_combo {
    /* what the list is */
    const char* item[UI_COMBO_MAX];
    int n;
    int sel;                       /* chosen item's index, -1 for none */

    /* state */
    int open;
    int typed;                     /* the box's text is a draft being typed:
                                      only then does it filter the list. A
                                      freshly opened box shows the whole list -
                                      the chosen value sitting in the box is a
                                      label, not a filter, or reopening after a
                                      pick would offer one row. */
    int hover;                     /* highlighted row of the *filtered* list, -1 none */
    int focused;                   /* the host's answer; the border and caret read it */
    unsigned flags;

    /* the box's text and its placed rectangle. In editable mode this is the
       edited value; fld.w is the box minus the arrow strip, so the text, the
       caret and the hit mapping are the field's own. */
    ui_field fld;
    int face, em;
    int bw, bh;                    /* the full box: width and height (fld.w is narrower) */

    /* the selection callback: index of the picked item */
    void (*onSelect)(ui_combo* self, int index);

    /* the clipboard the editable box's Ctrl+C/X/V/Ins use; ui_combo_init fills
       it with no-ops, a host with a clipboard overwrites it */
    ui_fieldui_clip clip;

    /* the filtered view, refilled by ui_combo_filter(): which items match the
       typed prefix, in list order */
    int fidx[UI_COMBO_MAX];
    int nf;
    /* the scroll of the filtered list: the filtered row at the top
       of the window. The cap holds - UI_COMBO_MAXSHOW rows on screen - and the
       wheel, the arrow keys and the pointer walk the list inside it. Rows are
       absolute filtered indices everywhere: hover, pick and the harness' row
       numbers all name the same index the wheel reveals. */
    int scroll;

    /* list geometry, computed by ui_combo_layout(): the panel hangs directly
       under the box, its width the box's width */
    int lx, ly, lw, lh, rowH, nshow;

    /* the host's clock, stamped by the owner every frame (the app stamps its
       two boxes in ui_frame, the harness' demo in its draw hook): the open
       stamps the expand ramp's start off it and the list paint reads the
       progress back. The widget owns no clock of its own, the way it owns no
       font.

       The stamp's discipline is part of the contract, and the ramp's start is
       what keeps the reveal honest under it. The widget's clock is stamped
       once a frame - on the frames that draw - while an open can arrive
       between two of them: a host that parks its loop while nothing moves
       (the desktop's dirty gate) leaves the stamp as old as the park. An open
       that stamped its ramp off that stale clock would start the ramp in the
       deep past - the first frame drawn would read it partway through at best
       and landed at worst, the list would pop open with the reveal skipped,
       and the arrow's turn (which reads the same progress) would never go
       round. So the open does NOT trust the stamp: it starts the ramp off the
       engine clock (ng_now_ms - the same clock the host stamps with, fresh at
       the open on every host, however long the loop was parked), which is the
       tree's single-clock discipline, bound to this instance's open. The stamp
       still drives the progress reads, and the open ARMS the ramp: the first
       layout after the open restarts it from this frame's clock only when the
       open is already older than a whole ramp - the pathological case of a
       host that cannot draw within a ramp of the open - and otherwise leaves
       it, so the ramp plays from the open's own fresh start. Every host lays
       the box out every frame, before it paints, so the arm is always spent
       before the first paint that can show it. */
    double nowMs;
    ng_expand anim;               /* the list's expand-from-box ramp          */
    int rampArm;                  /* the ramp is armed: the next layout may
                                     re-stamp its t0 off the host's clock for
                                     this frame (only if the open is stale) */
    int animSlot;                 /* the pool slot of the ramp's window
                                     (libs/ui/ui_anim_pool.h): UI_ANIM_NONE -
                                     the default, and what a zero-initialised
                                     combo carries - registers nothing; the
                                     app assigns the slot the list owns */
};

/* ---- declarations ---------------------------------------------------------- */
void ui_combo_init(ui_combo* c, const char* const* items, int n,
                   void (*onSelect)(ui_combo*, int), unsigned flags);
void ui_combo_set_items(ui_combo* c, const char* const* items, int n);
void ui_combo_filter(ui_combo* c);
void ui_combo_layout(ng_text* t, ng_sprites* spr, ui_combo* c, int x, int y, int w, int h);
void ui_combo_open(ui_combo* c);
void ui_combo_close(ui_combo* c);
void ui_combo_wheel(ui_combo* c, int lines);               /* scroll the open list */
int  ui_combo_row_at(const ui_combo* c, int mx, int my);   /* filtered row, -1 none */
void ui_combo_pick(ui_combo* c, int row);                  /* pick a filtered row */
int  ui_combo_click(ui_combo* c, int mx, int my);          /* 1 = the box took it */
int  ui_combo_list_hot(const ui_combo* c, int mx, int my); /* pointer over the open list */
int  ui_combo_text_hot(const ui_combo* c, int mx, int my); /* pointer over the editable text */
int  ui_combo_chevron_hot(const ui_combo* c, int mx, int my); /* pointer over the arrow column */
int  ui_combo_key(ng_text* t, ui_combo* c, int key, int mods);
int  ui_combo_char(ng_text* t, ui_combo* c, unsigned cp);
void ui_combo_paint(ng_gpu* g, ng_text* t, ng_sprites* spr, ui_combo* c, int caretOn);
/* The two halves of the paint, for hosts that draw the box in the layout and
   the list as an overlay after it: the toolbar box sits in the toolbar's own
   node - clipped to it - while the list must hang over the editor below.
   ui_combo_paint_box in the node, ui_combo_paint_list in the app's overlay
   pass. ui_combo_paint draws both, in order. */
void ui_combo_paint_box(ng_gpu* g, ng_text* t, ng_sprites* spr, ui_combo* c, int caretOn);
void ui_combo_paint_list(ng_gpu* g, ng_text* t, ui_combo* c);

/* ---------------------------------------------------------- implementation ---- */
#ifdef UI_COMBOBOX_IMPL
#ifndef UI_COMBOBOX_IMPL_DONE
#define UI_COMBOBOX_IMPL_DONE

static void combo_no_copy(const char* s) { (void)s; }
static char* combo_no_paste(void) { return NULL; }

void ui_combo_init(ui_combo* c, const char* const* items, int n,
                   void (*onSelect)(ui_combo*, int), unsigned flags) {
    memset(c, 0, sizeof(*c));
    ui_field_init(&c->fld);
    c->face = NG_FONT_UI; c->em = NG_UI_FONT_SIZE;
    c->flags = flags;
    c->sel = -1; c->hover = -1;
    c->animSlot = UI_ANIM_NONE;   /* the app assigns the slot the list owns */
    c->onSelect = onSelect;
    c->clip.copy = combo_no_copy; c->clip.paste = combo_no_paste;
    ui_combo_set_items(c, items, n);
}

void ui_combo_set_items(ui_combo* c, const char* const* items, int n) {
    if (n > UI_COMBO_MAX) n = UI_COMBO_MAX;
    if (n < 0) n = 0;
    c->n = n;
    for (int i = 0; i < n; i++) c->item[i] = items ? items[i] : "";
    if (c->sel >= n) c->sel = -1;
    ui_combo_filter(c);
}

/* case-insensitive prefix match: what filtering a typed word against the list
   means. One helper so the draw, the click and the key paths never disagree
   about what matched. */
static int combo_pref(const char* s, const char* q) {
    for (; *q; q++, s++) {
        if (!*s) return 0;
        char a = *s, b = *q;
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

/* The window's top stays inside the list: a filter that narrows the list, or a
   pick that closes it, leaves the scroll where it cannot show an empty band. */
static void combo_scroll_fix(ui_combo* c) {
    int max = c->nf - c->nshow;
    if (max < 0) max = 0;
    c->scroll = ng_clamp(c->scroll, 0, max);
}

/* The highlight walks into the window: a key past the visible rows scrolls the
   list the least that keeps the highlighted row on screen. */
static void combo_show_hover(ui_combo* c) {
    if (c->hover < 0) return;
    if (c->hover < c->scroll) c->scroll = c->hover;
    else if (c->hover >= c->scroll + c->nshow) c->scroll = c->hover - c->nshow + 1;
    combo_scroll_fix(c);
}

void ui_combo_filter(ui_combo* c) {
    c->nf = 0;
    const char* q = ((c->flags & UI_COMBO_EDITABLE) && c->typed) ? c->fld.v : "";
    for (int i = 0; i < c->n; i++)
        if (!q[0] || combo_pref(c->item[i], q)) {
            if (c->nf < UI_COMBO_MAX) c->fidx[c->nf++] = i;
        }
    combo_scroll_fix(c);
}

/* The frame's geometry: the box where it was placed, the arrow strip held back
   from the text, and the list hanging directly under the box - same width, no
   gap - capped at UI_COMBO_MAXSHOW rows. Called once per frame by the owner's
   draw hook; the click and key paths read these numbers back. */
void ui_combo_layout(ng_text* t, ng_sprites* spr, ui_combo* c, int x, int y, int w, int h) {
    (void)spr;
    c->fld.x = x; c->fld.y = y; c->fld.h = h;
    c->fld.face = c->face; c->fld.em = c->em;
    /* the arrow column, and a little air: the text never reaches the chevron */
    c->fld.w = ng_max(w - (NG_ICON_SIZE + 12), 40);
    c->bw = w; c->bh = h;
    int lh = (t && c->em) ? ng_text_line_height(t, c->face, c->em) : 0;
    c->rowH = ng_max(lh + 6, NG_MENU_ITEM_H);
    ui_combo_filter(c);
    c->nshow = ng_min(c->nf, UI_COMBO_MAXSHOW);
    if (c->nf == 0) c->nshow = 1;              /* the "no match" row */
    combo_scroll_fix(c);
    c->lx = x; c->ly = y + h; c->lw = w; c->lh = c->nshow * c->rowH;
    /* The armed ramp is spent here (see the struct's clock comment). The open
       started the ramp off the engine clock, fresh at the open, so the common
       case needs nothing: the first frame that sees the list reads the ramp a
       draw-latency in, at q=0 or a hair above. The restart is the safety net
       for the pathological case - a host that cannot draw within a whole ramp
       of the open (a loop blocked that long, or a harness clock jump): the
       first frame that can see the list would otherwise read the ramp landed,
       the reveal skipped outright. Restarting from this frame's clock gives
       the list its whole NG_POPUP_EXPAND_MS from the first frame that sees it.
       A fresh open - normal operation - is left alone: the ramp plays from
       where the open put it. Layout runs before every paint of the frame on
       every host, including the connect dialog's mapped box copy, so the arm
       is always spent before the arrow or the clip reads the progress. */
    if (c->anim.active && c->rampArm) {
        if (c->nowMs - c->anim.t0 >= NG_POPUP_EXPAND_MS) {
            c->anim.t0 = c->nowMs;
            /* the restart moves the ramp's t0, so the pool's window moves
               with it - a window left at the old stamp would read landed
               while the restarted ramp is fresh, and the gate would park on
               a list that is still growing */
            if (c->animSlot >= 0) ui_anim_reg(c->animSlot, c->nowMs, NG_POPUP_EXPAND_MS);
        }
        c->rampArm = 0;
    }
}

void ui_combo_open(ui_combo* c) {
    if (c->open || (c->n <= 0 && !(c->flags & UI_COMBO_EDITABLE))) return;
    c->typed = 0;                  /* the value in the box is a label now */
    ui_combo_filter(c);
    c->open = 1;
    /* the list grows out from under the box - the ramp starts here,
       off the ENGINE clock, not the widget's stamped clock: the stamp is only
       as fresh as the last drawn frame, and an open landing between frames of
       a parked loop would otherwise start the ramp as far back as the park -
       the first frame drawn would read it partway through, or landed, and the
       reveal would be truncated by however long the loop had been parked.
       The engine clock is fresh at the open on every host -
       the wall clock on the desktop, the virtual one in the harness - and is
       the same clock the host stamps with, so the progress reads stay one
       clock (the tree's discipline), and this instance's ramp is bound to its
       own open alone: no park length and no toggle history reaches into it.
       The first layout after this open spends the arm and restarts the ramp
       from that frame's clock only when the open is already older than a whole
       ramp - the blocked-loop case in which the reveal would be skipped
       outright (see the struct's clock comment). A list that is already open
       never gets here (the guard above), so reopening is not a restart. */
    double t0 = ng_now_ms();      /* one stamp for the ramp and its window */
    ng_expand_start(&c->anim, t0);
    if (c->animSlot >= 0) ui_anim_reg(c->animSlot, t0, NG_POPUP_EXPAND_MS);
    c->rampArm = 1;
    /* the highlight starts on the chosen row, so reopening with Enter-Enter
       does not move the pick */
    c->hover = -1;
    for (int i = 0; i < c->nf; i++)
        if (c->fidx[i] == c->sel) { c->hover = i; break; }
    if (c->hover < 0 && c->nf > 0) c->hover = 0;
    /* the highlight opens the window it sits in, the way a tree opens the row
       it selects: with more rows than fit, the chosen one is not off-screen */
    combo_show_hover(c);
}
void ui_combo_close(ui_combo* c) { c->open = 0; c->hover = -1; c->anim.active = 0; c->rampArm = 0;
    if (c->animSlot >= 0) ui_anim_stop(c->animSlot); }

/* The wheel over the open list: `lines` rows of travel, positive up the list
   (the app's wheel sign), clamped into the list. The cap holds; this moves the
   window inside it. */
void ui_combo_wheel(ui_combo* c, int lines) {
    if (!c->open) return;
    c->scroll -= lines;
    combo_scroll_fix(c);
}

int ui_combo_row_at(const ui_combo* c, int mx, int my) {
    if (!c->open || c->nf <= 0) return -1;
    if (mx < c->lx || mx >= c->lx + c->lw) return -1;
    if (my < c->ly || my >= c->ly + c->lh) return -1;
    /* the window's rows are absolute filtered indices: the top of the list is
       the scroll, not zero, and a row is the index it names */
    int row = c->scroll + (my - c->ly) / c->rowH;
    return (row >= 0 && row < c->nf) ? row : -1;
}

/* The two zones the cursor rules read: the open list - rows that
   pick, never text to select - and the editable box's text area, the arrow
   column held back (fld.w already is): the chevron is a button, not a caret. */
int ui_combo_list_hot(const ui_combo* c, int mx, int my) {
    if (!c->open) return 0;
    return mx >= c->lx && mx < c->lx + c->lw && my >= c->ly && my < c->ly + c->lh;
}
int ui_combo_text_hot(const ui_combo* c, int mx, int my) {
    if (!(c->flags & UI_COMBO_EDITABLE)) return 0;
    return mx >= c->fld.x && mx < c->fld.x + c->fld.w &&
           my >= c->fld.y && my < c->fld.y + c->fld.h;
}
/* The third zone: the arrow column - the chevron is a button, not a
   caret, so the cursor rules hold the arrow there even where a host's own field
   rectangle would claim an I-beam. The strip is the box's own geometry (bw/bh
   from ui_combo_layout), the same rectangle the press treats as the arrow. */
int ui_combo_chevron_hot(const ui_combo* c, int mx, int my) {
    if (c->bw <= 0 || c->bh <= 0) return 0;
    return mx >= c->fld.x + c->bw - (NG_ICON_SIZE + 12) && mx < c->fld.x + c->bw &&
           my >= c->fld.y && my < c->fld.y + c->bh;
}

void ui_combo_pick(ui_combo* c, int row) {
    if (row < 0 || row >= c->nf) return;
    int idx = c->fidx[row];
    c->sel = idx;
    if (c->flags & UI_COMBO_EDITABLE) {
        ui_field_set(&c->fld, c->item[idx]);   /* the pick is the value, verbatim;
                                                  the view recomputes at the next
                                                  paint, ui_field_set having reset it */
        c->typed = 0;                          /* and a label is not a filter */
    }
    ui_combo_close(c);
    if (c->onSelect) c->onSelect(c, idx);
}

/* One click, resolved on release (the viewmodel's onClick fires there). The
   box toggles; a row picks; anywhere else while open only dismisses. Returns 1
   when the widget consumed the click - the caller then knows the press was the
   box's, not the window's. */
int ui_combo_click(ui_combo* c, int mx, int my) {
    int inBox = mx >= c->fld.x && mx < c->fld.x + c->bw &&
                my >= c->fld.y && my < c->fld.y + c->bh;
    if (c->open) {
        int row = ui_combo_row_at(c, mx, my);
        if (row >= 0) { ui_combo_pick(c, row); return 1; }
        if (!inBox) { ui_combo_close(c); return 1; }
        ui_combo_close(c);          /* the box itself toggles shut */
        return 1;
    }
    if (inBox) {
        ui_combo_open(c);
        if (c->flags & UI_COMBO_EDITABLE)
            ui_field_end(&c->fld, 0);  /* the caret goes where the next keystroke lands */
        return 1;
    }
    return 0;
}

/* One keystroke. Returns 0 for the keys that belong to whoever hosts the
   widget - Tab, above all: focus walks are the host's model, and this library
   has no idea what comes after the box. */
int ui_combo_key(ng_text* t, ui_combo* c, int key, int mods) {
    if (c->open) {
        switch (key) {
            case UI_KEY_UP:
                if (c->nf > 0) c->hover = (c->hover <= 0) ? c->nf - 1 : c->hover - 1;
                combo_show_hover(c);
                return 1;
            case UI_KEY_DOWN:
                if (c->nf > 0) c->hover = (c->hover + 1 >= c->nf) ? 0 : c->hover + 1;
                combo_show_hover(c);
                return 1;
            case UI_KEY_ENTER:
                if (c->hover >= 0) ui_combo_pick(c, c->hover);
                else ui_combo_close(c);
                return 1;
            case UI_KEY_ESC:
                ui_combo_close(c);
                return 1;
            default:
                break;              /* typing while open still reaches the box below */
        }
    } else {
        if (key == UI_KEY_DOWN || key == UI_KEY_ENTER) { ui_combo_open(c); return 1; }
        if (key == UI_KEY_ESC) return 0;
    }
    if (c->flags & UI_COMBO_EDITABLE) {
        if (!ui_fieldui_key(t, &c->fld, key, mods, &c->clip)) return 0;
        /* the box's text changed under the caret: it is a draft being edited,
           and the filter follows every keystroke that edits it */
        c->typed = 1;
        ui_combo_filter(c);
        return 1;
    }
    return 0;
}

/* A typed character: into the box, and the filtered list follows. The one place
   a keystroke both edits and opens - the filter-and-open behaviour the flags
   promise. */
int ui_combo_char(ng_text* t, ui_combo* c, unsigned cp) {
    if (!(c->flags & UI_COMBO_EDITABLE)) return 0;
    if (cp < 32 || cp == 127) return 0;
    if (!ui_field_insert(&c->fld, cp)) return 1;
    ui_fieldui_view(t, &c->fld);
    c->typed = 1;
    ui_combo_filter(c);
    if (!c->open) {
        ui_combo_open(c);     /* highlights the chosen row - then the draft
                                 narrows the list it just lit */
        c->typed = 1;
        ui_combo_filter(c);
    }
    if (c->hover >= c->nf) c->hover = c->nf > 0 ? c->nf - 1 : -1;
    return 1;
}

void ui_combo_paint_box(ng_gpu* g, ng_text* t, ng_sprites* spr, ui_combo* c, int caretOn) {
    int x = c->fld.x, y = c->fld.y, w = c->bw, h = c->bh;
    int focused = c->focused && (c->flags & UI_COMBO_FOCUS_BORDER);

    /* the box: the flat input look, or the panel tone when the flag asks for
       it; the accent border while focused (flag) or while the list is open -
       an open box with a plain border reads as closed. Borderless:
       the border takes the panel's own tone, so the box is a rounded patch of
       colour with text and a chevron on it, nothing more. */
    ng_color top = (c->flags & UI_COMBO_PANEL_BG) ? th_panel_top : th_bg;
    ng_color bot = (c->flags & UI_COMBO_PANEL_BG) ? th_panel_bot : th_bg;
    ng_color bd  = (c->flags & UI_COMBO_BORDERLESS) ? top
                  : ((focused || c->open) ? th_accent : th_border);
    ng_gpu_round(g, (float)x, (float)y, (float)w, (float)h, 3, top, bot, bd, 1);

    /* the text: the field's own skin in editable mode (caret, selection and
       scroll included), the chosen item otherwise */
    if (c->flags & UI_COMBO_EDITABLE) {
        ui_fieldui_paint(g, t, &c->fld, caretOn && c->focused);
    } else if (t && c->em) {
        const char* txt = (c->sel >= 0 && c->sel < c->n) ? c->item[c->sel] : "";
        int lh = ng_text_line_height(t, c->face, c->em);
        ng_text_draw(g, t, c->face, c->em, (float)(x + 8), (float)(y + (h - lh) / 2),
                     txt, (c->sel >= 0) ? th_text_bright : th_text_faint,
                     ng_max(c->fld.w - 16, 8));
    }

    /* the arrow: down when shut, up when open - the state the user
       reads, not the tree's right/down. The up chevron is the down cell drawn
       flipped: the sheet carries no third rotation, and the quads' winding is
       free (both backends rasterize with culling off), so a negative height is
       the exact mirror with no second glyph to keep in step.

       The turn between them is the ramp's own (the arrow rotates with
       the dropdown): while the list's expand ramp is in flight the down glyph
       is turned clockwise by the ramp's progress eq - the same NG_POPUP_EXPAND_MS
       curve the list's clip walks, read off the same widget clock - and it
       lands on the flipped cell's geometry (a half turn of the down chevron is
       its exact mirror), then the flip cell takes over. A landed ramp draws the
       flip it always drew; a close kills the ramp (ui_combo_close), so the arrow
       snaps back the way the list does. The rotation is CPU-side vertex math
       (ng_gpu_tex_rot): no shader, no second backend path, and the settled
       frames are the settled frames. */
    if (spr && t) {
        int sz = NG_ICON_SIZE;
        float ax = (float)(x + w - sz - 8);
        float ay = (float)(y + (h - sz) / 2);
        if (c->open && spr->tex && spr->cols > 0 && spr->cell > 0) {
            int cx = (SPR_CHEVRON_DOWN % spr->cols) * spr->cell;
            int cy = (SPR_CHEVRON_DOWN / spr->cols) * spr->cell;
            int eq = c->anim.active ? ng_expand_q(&c->anim, c->nowMs) : 256;
            if (eq < 256) {
                /* the ramp is in flight: the down glyph turns by its progress -
                   a half turn, 180°, down-to-up, in radians over the ramp's
                   1/256 grid, spelled out the way the tree's chevron spells its
                   quarter turn (the strict-POSIX TUs get no M_PI). */
                float half = (float)sz * 0.5f;
                double ang = (double)eq * 3.14159265358979323846 / 256.0;
                ng_gpu_tex_rot(g, spr->tex, cx, cy, spr->cell, spr->cell,
                               ax + half, ay + half, half, half,
                               (float)cos(ang), (float)sin(ang),
                               th_text_dim, NG_T_RGBA, NG_BLEND_PREMUL);
            } else {
                /* landed: the flip cell the open box has always drawn */
                ng_gpu_tex(g, spr->tex, cx, cy, spr->cell, spr->cell,
                           ax, ay + (float)sz, (float)sz, -(float)sz,
                           th_text_dim, NG_T_RGBA, NG_BLEND_PREMUL);
            }
        } else {
            ng_sprites_draw(g, spr, SPR_CHEVRON_DOWN, ax, ay, th_text_dim);
        }
    }
}

void ui_combo_paint_list(ng_gpu* g, ng_text* t, ui_combo* c) {
    /* the list, hanging directly under the box: the frost popup surface the
       context menu and completion list wear, filtered, with the highlight on
       the hovered row */
    if (!c->open) return;
    /* expand-from-box: the list grows out from under the box - a
       clip whose bottom edge walks down to the list's full height over
       NG_POPUP_EXPAND_MS, ease-out-cubic, quantized. The rows paint where they
       always paint and the clip uncovers them; the band carries the halo on
       all four sides, and a landed ramp is not clipped at all,
       so the settled pixels are the pixels the list always was. Hit-testing
       keeps the full rect throughout: the rows are actionable from the first
       frame, and dismissal never changes. */
    int eq = ng_expand_q(&c->anim, c->nowMs);
    int clip = 0;
    /* the frost snapshot goes on before the ramp clip (see ui_skin_popup_body):
       the copy is of the whole target, and the scene hash must not carry the
       ramp's own clip */
    ng_gpu_frost_scene(g, (float)c->lx, (float)c->ly, (float)c->lw, (float)c->lh);
    if (c->anim.active && eq < 256) {
        ui_skin_expand_clip(g, c->lx, c->ly, c->lw, c->lh, eq);
        clip = 1;
    }
    ui_skin_popup_body(g, c->lx, c->ly, c->lw, c->lh, 4);
    if (c->nf <= 0) {
        if (t && c->em) {
            int lh = ng_text_line_height(t, c->face, c->em);
            ng_text_draw(g, t, c->face, c->em - 1, (float)(c->lx + 8),
                         (float)(c->ly + (c->rowH - lh) / 2), "(no match)",
                         th_text_faint, c->lw - 16);
        }
        if (clip) ng_gpu_clip_pop(g);
        return;
    }
    /* the window of rows: the scroll names the top, nshow rows hang below it,
       and the highlight is the hovered ROW - the same absolute index the hit
       test and the keys walk */
    for (int i = 0; i < c->nshow; i++) {
        int row = c->scroll + i;
        if (row >= c->nf) break;
        int ry = c->ly + i * c->rowH;
        /* The hovered row's band: the same 2 px inset, same th_sel as
           ui_skin_row - inlined, not called, because this widget's gates
           (test_combobox) link neither libui nor the skin's gated
           definitions; the shape must stay identical to ui_skin_row's. */
        if (row == c->hover) ng_gpu_rect(g, (float)(c->lx + 2), (float)ry,
                                         (float)(c->lw - 4), (float)c->rowH, th_sel);
        if (!t || !c->em) continue;
        int lh = ng_text_line_height(t, c->face, c->em);
        ng_text_draw(g, t, c->face, c->em, (float)(c->lx + 8),
                     (float)(ry + (c->rowH - lh) / 2), c->item[c->fidx[row]],
                     (row == c->hover) ? th_text_bright : th_text, c->lw - 16);
    }
    if (clip) ng_gpu_clip_pop(g);
}

void ui_combo_paint(ng_gpu* g, ng_text* t, ng_sprites* spr, ui_combo* c, int caretOn) {
    ui_combo_paint_box(g, t, spr, c, caretOn);
    ui_combo_paint_list(g, t, c);
}

#endif /* UI_COMBOBOX_IMPL_DONE */
#endif /* UI_COMBOBOX_IMPL */

#endif /* UI_COMBOBOX_H */