/* SQLon - tests for ui_win_hit_at: the question the Win32 host's
   WM_NCHITTEST asks the UI's own geometry (src/main_desktop.c), answered over
   a coordinate matrix at scale 1.0 and 1.5. The suite builds the real tree -
   ui_build, the strip's metrics and one layout pass, the way ui_frame does -
   on the zeroed app test_resize.c uses, with a zeroed ng_text so the menu
   titles measure 0 and each title button is just its pad. What it pins is the
   contract the press path (ui_mouse_press's hand-decorated block) wears:
   the strip's draggable field answers UI_WINHIT_CAPTION, the edge and corner
   bands answer their UI_WINZONE_* - corners winning over the strip, the top
   band over the strip the window's drag - the strip's own controls (menu
   titles, window buttons) and the client's own field answer UI_WINHIT_NONE,
   and any open state (a menu, a modal, a context menu, no window at all)
   mutes the answer everywhere. The open-menu clause follows the convention
   (ui_misc.h's openMenu field, ui_close_menu) that closed is -1: the normal
   state answers HTCAPTION and the inner HT* bands, and an open state mutes
   them. The suite also carries
   the cursor contracts: cursor_chrome pins the bands against the editor's
   I-beam inside a chrome window, and cursor_popups pins the arrow over every
   open popup surface - the completion popup, the context menu and its child
   panel, the dropdowns, the tooltip - over the I-beam and the grab bands.
   popup_press pins the press path over the completion list: a press on a row
   commits that row the way Tab does and consumes the press, a press off it
   belongs to the editor behind the list. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SQLO_HOST_IMPL   /* the host.h implementations ui.h's headers name; as test_resize */
#include "ng_common.h"
#include "ng_config.h"
#include "host.h"
#include "ui.h"

/* the two clipboard hooks ui.h takes from a host: this suite never cuts or copies */
char* sqlo_clip_paste(void) { return NULL; }
void sqlo_clip_copy(const char* t) { (void)t; }

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

static sqlo_app A;
/* the zeroed text engine: ng_text_advance answers 0 for a face that holds no
   size (find_size's NULL), so the menu titles measure nothing and each title
   button is its 24 px of pad. The hit test never measures text. */
static ng_text T;

/* the app the hit test asks about: a hand-decorated window at w x h with the
   scale the host would report, the tree built and laid out once, and every
   open state closed (openMenu -1 is the closed state ui_init leaves). */
static void app_init(int w, int h, float scale) {
    memset(&A, 0, sizeof A);
    memset(&T, 0, sizeof T);
    A.w = w; A.h = h;
    A.scale = scale;
    A.explorerW = 280;
    A.resultsH = ng_max((h - NG_MENUBAR_H - NG_TOOLBAR_H - NG_STATUSBAR_H - NG_TABBAR_H) / 3, 120);
    A.resultsSet = 0;
    A.winChrome = 1;           /* the window is decorated by hand */
    A.showTitleBar = 1;
    A.openMenu = -1;           /* no dropdown open: the closed convention */
    A.modal.kind = MODAL_NONE;
    A.ctx.kind = CTX_NONE;
    A.txt = &T;
    ui_vm_init(&A.vm, NULL, &T, NULL);
    A.vm.app = &A;
    ui_build(&A);              /* the real tree: strip, menus, window buttons */
    ui_title_geom(&A);         /* the strip's metrics, as ui_frame re-decides them */
    ui_vm_compute(&A.vm, 0, 0, A.w, A.h);
}

/* the whole matrix at one scale, menu closed: every answer the contract names.
   The band points sit inside UI_WINZONE 7 surface px at both scales - the
   logical band narrows with the scale (7 / 1.5 ~ 4.67 px), so the points are
   the ones both scales share. */
static void matrix_closed(float scale) {
    const int w = 1280, h = 800;
    app_init(w, h, scale);
    char tag[32];
    snprintf(tag, sizeof tag, "scale %.1f", (double)scale);

    /* the strip's middle: the window's to drag */
    CHECK(ui_win_hit_at(&A, w / 2, UI_TITLEBAR_H / 2) == UI_WINHIT_CAPTION,
          "%s: the strip's middle is the caption (%d)", tag,
          ui_win_hit_at(&A, w / 2, UI_TITLEBAR_H / 2));
    /* the top band over the strip is the drag too - the strip owns the top
       edge, the corners alone resize there (the cursor path says the same) */
    CHECK(ui_win_hit_at(&A, w / 2, 2) == UI_WINHIT_CAPTION,
          "%s: the top band over the strip is the caption (%d)", tag,
          ui_win_hit_at(&A, w / 2, 2));
    /* the edges off the strip: the matching resize zone */
    CHECK(ui_win_hit_at(&A, 2, h / 2) == UI_WINZONE_W,
          "%s: the left band is the west zone (%d)", tag,
          ui_win_hit_at(&A, 2, h / 2));
    CHECK(ui_win_hit_at(&A, w - 3, h / 2) == UI_WINZONE_E,
          "%s: the right band is the east zone (%d)", tag,
          ui_win_hit_at(&A, w - 3, h / 2));
    CHECK(ui_win_hit_at(&A, w / 2, h - 3) == UI_WINZONE_S,
          "%s: the bottom band is the south zone (%d)", tag,
          ui_win_hit_at(&A, w / 2, h - 3));
    /* the corners: zones even over the strip, the way a decorated window's are */
    CHECK(ui_win_hit_at(&A, 2, 2) == UI_WINZONE_NW,
          "%s: the top-left corner is the NW zone (%d)", tag,
          ui_win_hit_at(&A, 2, 2));
    CHECK(ui_win_hit_at(&A, w - 3, 2) == UI_WINZONE_NE,
          "%s: the top-right corner is the NE zone (%d)", tag,
          ui_win_hit_at(&A, w - 3, 2));
    CHECK(ui_win_hit_at(&A, 2, h - 3) == UI_WINZONE_SW,
          "%s: the bottom-left corner is the SW zone (%d)", tag,
          ui_win_hit_at(&A, 2, h - 3));
    CHECK(ui_win_hit_at(&A, w - 3, h - 3) == UI_WINZONE_SE,
          "%s: the bottom-right corner is the SE zone (%d)", tag,
          ui_win_hit_at(&A, w - 3, h - 3));
    /* every menu title keeps its own press */
    for (int m = 0; m < UI_N_MENUS; m++) {
        ui_vm* n = ui_vm_by_id(&A.vm, ui_menus[m].id);
        CHECK(n && n->visible, "%s: the menu title '%s' is on the strip", tag, ui_menus[m].id);
        if (!n) continue;
        int hit = ui_win_hit_at(&A, n->x + n->cw / 2, n->y + n->ch / 2);
        CHECK(hit == UI_WINHIT_NONE, "%s: the menu title '%s' keeps its press (%d)",
              tag, ui_menus[m].id, hit);
    }
    /* the three window buttons keep theirs */
    static const char* const btns[] = { "title.min", "title.max", "title.close" };
    for (int i = 0; i < 3; i++) {
        ui_vm* n = ui_vm_by_id(&A.vm, btns[i]);
        CHECK(n && n->visible, "%s: the window button '%s' is on the strip", tag, btns[i]);
        if (!n) continue;
        int hit = ui_win_hit_at(&A, n->x + n->cw / 2, n->y + n->ch / 2);
        CHECK(hit == UI_WINHIT_NONE, "%s: the window button '%s' keeps its press (%d)",
              tag, btns[i], hit);
    }
    /* the client's own field is the client's */
    CHECK(ui_win_hit_at(&A, w / 2, h / 2) == UI_WINHIT_NONE,
          "%s: the client's centre is none (%d)", tag,
          ui_win_hit_at(&A, w / 2, h / 2));
    /* the ring the style leaves above the client: a point of the shell's frame
       arrives here with a negative client y (WM_NCHITTEST converts the screen
       point through ScreenToClient), and the ring answers the resize zones -
       the top edge, the top corners - never the caption. This is the road by
       which the shell's own top-edge and corner sizing reaches the hit test:
       the client-rect math the style makes is what keeps those points
       negative, and the geometry regression (answering WM_NCCALCSIZE with the
       whole window rect) is what would have taken them away. */
    CHECK(ui_win_hit_at(&A, w / 2, -27) == UI_WINZONE_N,
          "%s: the ring above the client is the N zone (%d)", tag,
          ui_win_hit_at(&A, w / 2, -27));
    CHECK(ui_win_hit_at(&A, 2, -27) == UI_WINZONE_NW,
          "%s: the ring above the client at the corner is the NW zone (%d)", tag,
          ui_win_hit_at(&A, 2, -27));
    CHECK(ui_win_hit_at(&A, w - 3, -27) == UI_WINZONE_NE,
          "%s: the ring above the client at the corner is the NE zone (%d)", tag,
          ui_win_hit_at(&A, w - 3, -27));
    /* the thin ring: the WM_NCCALCSIZE narrow brings the top ring down to the
       side ring's width (8px on Windows 11 24H2 at 100%), so the ring's client
       points sit within 8px of the client's top edge - the same zones answer at
       every depth the ring can take, and the first client row (y 0, the strip's
       own) is still the caption, never a zone. The narrow changes how deep the
       ring is, not what it answers. */
    CHECK(ui_win_hit_at(&A, w / 2, -7) == UI_WINZONE_N,
          "%s: the thin ring's top edge is the N zone (%d)", tag,
          ui_win_hit_at(&A, w / 2, -7));
    CHECK(ui_win_hit_at(&A, w / 2, -4) == UI_WINZONE_N,
          "%s: the thin ring's middle is the N zone (%d)", tag,
          ui_win_hit_at(&A, w / 2, -4));
    CHECK(ui_win_hit_at(&A, w / 2, -1) == UI_WINZONE_N,
          "%s: the thin ring's last row is the N zone (%d)", tag,
          ui_win_hit_at(&A, w / 2, -1));
    CHECK(ui_win_hit_at(&A, 2, -7) == UI_WINZONE_NW,
          "%s: the thin ring's top-left corner is the NW zone (%d)", tag,
          ui_win_hit_at(&A, 2, -7));
    CHECK(ui_win_hit_at(&A, w - 3, -7) == UI_WINZONE_NE,
          "%s: the thin ring's top-right corner is the NE zone (%d)", tag,
          ui_win_hit_at(&A, w - 3, -7));
    CHECK(ui_win_hit_at(&A, w / 2, 0) == UI_WINHIT_CAPTION,
          "%s: the first client row is the caption, not a zone (%d)", tag,
          ui_win_hit_at(&A, w / 2, 0));
}

/* ------------------------- the custom frame's own matrix -- */
/* The custom frame wears no ring: the client IS the whole window, and the hit
   answer comes from sqlo_win_ui_hit - the app-provided hook the Win32 WndProc
   asks - with the host's 4 px band (SQLO_WIN_BAND, thinned so the top edge reads as one resize line, not a cursor mix across the
   title row). The corners and the west/east/south edges answer their zones,
   the top edge answers the N zone (the top-edge resize the recipe asks for),
   the strip below the top band drags, and a menu title or a window button keeps
   its press even where a band runs over it. The gates (no winChrome, modal,
   ctx, open menu) mute it the same way ui_win_hit_at's do. */
static void matrix_custom(float scale) {
    const int w = 1280, h = 800;
    app_init(w, h, scale);
    char tag[40];
    snprintf(tag, sizeof tag, "custom %.1f", (double)scale);
    const int B = 4;   /* the host's sizing band, logical units (SQLO_WIN_BAND) */

    /* the corners: zones, even over the strip */
    CHECK(sqlo_win_ui_hit(&A, 2, 2, B) == UI_WINZONE_NW,
          "%s: the NW corner is the NW zone (%d)", tag, sqlo_win_ui_hit(&A, 2, 2, B));
    CHECK(sqlo_win_ui_hit(&A, w - 3, 2, B) == UI_WINZONE_NE,
          "%s: the NE corner is the NE zone (%d)", tag, sqlo_win_ui_hit(&A, w - 3, 2, B));
    CHECK(sqlo_win_ui_hit(&A, 2, h - 3, B) == UI_WINZONE_SW,
          "%s: the SW corner is the SW zone (%d)", tag, sqlo_win_ui_hit(&A, 2, h - 3, B));
    CHECK(sqlo_win_ui_hit(&A, w - 3, h - 3, B) == UI_WINZONE_SE,
          "%s: the SE corner is the SE zone (%d)", tag, sqlo_win_ui_hit(&A, w - 3, h - 3, B));
    /* the edges off the strip */
    CHECK(sqlo_win_ui_hit(&A, 2, h / 2, B) == UI_WINZONE_W,
          "%s: the west edge is the W zone (%d)", tag, sqlo_win_ui_hit(&A, 2, h / 2, B));
    CHECK(sqlo_win_ui_hit(&A, w - 3, h / 2, B) == UI_WINZONE_E,
          "%s: the east edge is the E zone (%d)", tag, sqlo_win_ui_hit(&A, w - 3, h / 2, B));
    CHECK(sqlo_win_ui_hit(&A, w / 2, h - 3, B) == UI_WINZONE_S,
          "%s: the south edge is the S zone (%d)", tag, sqlo_win_ui_hit(&A, w / 2, h - 3, B));
    /* the top edge is a resize, not the caption - the recipe's HTTOP road */
    CHECK(sqlo_win_ui_hit(&A, w / 2, 2, B) == UI_WINZONE_N,
          "%s: the top band is the N zone, the top-edge resize (%d)", tag,
          sqlo_win_ui_hit(&A, w / 2, 2, B));
    /* the band's own bounds: the last band pixel resizes, the first pixel
       below it is the caption's */
    CHECK(sqlo_win_ui_hit(&A, w / 2, B - 1, B) == UI_WINZONE_N,
          "%s: the band's last pixel is still the resize (%d)", tag,
          sqlo_win_ui_hit(&A, w / 2, B - 1, B));
    CHECK(sqlo_win_ui_hit(&A, w / 2, B, B) == UI_WINHIT_CAPTION,
          "%s: the pixel below the band is the caption's (%d)", tag,
          sqlo_win_ui_hit(&A, w / 2, B, B));
    CHECK(sqlo_win_ui_hit(&A, w / 2, B + 4, B) == UI_WINHIT_CAPTION,
          "%s: the old band's extent drags, it does not resize (%d)", tag,
          sqlo_win_ui_hit(&A, w / 2, B + 4, B));
    /* the strip below the top band drags */
    CHECK(sqlo_win_ui_hit(&A, w / 2, UI_TITLEBAR_H - 4, B) == UI_WINHIT_CAPTION,
          "%s: the strip's lower field is the caption (%d)", tag,
          sqlo_win_ui_hit(&A, w / 2, UI_TITLEBAR_H - 4, B));
    /* every menu title and window button keeps its press */
    for (int m = 0; m < UI_N_MENUS; m++) {
        ui_vm* n = ui_vm_by_id(&A.vm, ui_menus[m].id);
        if (!n) continue;
        int hit = sqlo_win_ui_hit(&A, n->x + n->cw / 2, n->y + n->ch / 2, B);
        CHECK(hit == UI_WINHIT_NONE, "%s: the menu title '%s' keeps its press (%d)",
              tag, ui_menus[m].id, hit);
    }
    static const char* const btns[] = { "title.min", "title.max", "title.close" };
    for (int i = 0; i < 3; i++) {
        ui_vm* n = ui_vm_by_id(&A.vm, btns[i]);
        if (!n) continue;
        int hit = sqlo_win_ui_hit(&A, n->x + n->cw / 2, n->y + n->ch / 2, B);
        CHECK(hit == UI_WINHIT_NONE, "%s: the window button '%s' keeps its press (%d)",
              tag, btns[i], hit);
    }
    /* the dead-button guard made explicit: a point of a window button that a
       band runs over still answers NONE - the chrome check precedes the bands.
       At the 4 px band the buttons (which start below it) no longer overlap,
       so the overlap test below skips itself; the menu titles run the strip's
       full height and keep that pin - a title under the band still answers
       NONE, its press the menu's. */
    ui_vm* mt = ui_vm_by_id(&A.vm, ui_menus[0].id);
    if (mt) {
        int hit = sqlo_win_ui_hit(&A, mt->x + mt->cw / 2, B - 1, B);
        CHECK(hit == UI_WINHIT_NONE,
              "%s: the menu title under the band keeps its press (%d)", tag, hit);
    }
    ui_vm* c = ui_vm_by_id(&A.vm, "title.close");
    if (c) {
        int x0 = ng_max(c->x, w - B), y0 = ng_max(c->y, 0);
        int x1 = ng_min(c->x + c->cw, w), y1 = ng_min(c->y + c->ch, B);
        if (x0 < x1 && y0 < y1) {
            int hit = sqlo_win_ui_hit(&A, (x0 + x1) / 2, (y0 + y1) / 2, B);
            CHECK(hit == UI_WINHIT_NONE,
                  "%s: the close button under the NE band keeps its press (%d)", tag, hit);
        }
    }
    /* the client's centre is the client's */
    CHECK(sqlo_win_ui_hit(&A, w / 2, h / 2, B) == UI_WINHIT_NONE,
          "%s: the client's centre is none (%d)", tag, sqlo_win_ui_hit(&A, w / 2, h / 2, B));
    /* the gates mute it the way ui_win_hit_at's do */
    A.modal.kind = MODAL_UNSAVED;
    CHECK(sqlo_win_ui_hit(&A, 2, 2, B) == UI_WINHIT_NONE,
          "%s: an open modal mutes the custom frame", tag);
    A.modal.kind = MODAL_NONE;
    A.openMenu = 0;
    CHECK(sqlo_win_ui_hit(&A, w / 2, UI_TITLEBAR_H - 4, B) == UI_WINHIT_NONE,
          "%s: an open menu mutes the custom frame", tag);
}

/* ------------------------- an open menu mutes the hit test everywhere -- */
/* The gate the press path wears (ui_input.h: winChrome && no modal && no ctx
   && no open menu). openMenu holds a node index and -1 is closed; with a
   dropdown open the whole surface answers NONE, caption, bands and buttons
   alike - the press closes the menu first, the hit test never starts a drag
   under it. */
static void matrix_menu_open(void) {
    const int w = 1280, h = 800;
    app_init(w, h, 1.0f);
    ui_vm* m = ui_vm_by_id(&A.vm, ui_menus[0].id);
    CHECK(m != NULL, "the menu title is in the tree");
    if (!m) return;
    ui_open_menu(&A, 0);          /* the real open path: openMenu takes the
                                     dropdown's node index, -1 stays closed */
    CHECK(A.openMenu >= 0, "the open menu is a node index, not the closed -1");
    CHECK(A.vm.n[A.openMenu].visible, "the open dropdown is the visible surface");

    struct { int x, y; const char* what; } pts[] = {
        { w / 2, UI_TITLEBAR_H / 2, "the strip's middle" },
        { w / 2, 2,                 "the top band" },
        { 2, h / 2,                 "the left band" },
        { w - 3, h / 2,             "the right band" },
        { w / 2, h - 3,             "the bottom band" },
        { 2, 2,                     "the NW corner" },
        { w - 3, h - 3,             "the SE corner" },
        { m->x + m->cw / 2, m->y + m->ch / 2, "the menu title itself" },
        { w / 2, h / 2,             "the client's centre" },
    };
    for (unsigned i = 0; i < sizeof(pts) / sizeof(pts[0]); i++) {
        int hit = ui_win_hit_at(&A, pts[i].x, pts[i].y);
        CHECK(hit == UI_WINHIT_NONE, "the open menu mutes %s (%d)", pts[i].what, hit);
    }
    /* closing it again restores the matrix: the gate reads openMenu, nothing
       else keeps state - the same app answers the caption once more */
    ui_close_menu(&A);
    CHECK(A.openMenu == -1, "closing the menu restores the -1 convention");
    CHECK(ui_win_hit_at(&A, w / 2, UI_TITLEBAR_H / 2) == UI_WINHIT_CAPTION,
          "and the closed app answers the caption again");
}

/* ------------------ the other gates stay gates -- */
/* The winChrome, modal and ctx clauses are unchanged, and this pins that they
   still mute the hit test - the gate must not widen to let a drag through a
   modal. */
static void matrix_other_gates(void) {
    const int w = 1280, h = 800;

    app_init(w, h, 1.0f);
    A.winChrome = 0;              /* the system decorates: no hand hit test */
    CHECK(ui_win_hit_at(&A, w / 2, UI_TITLEBAR_H / 2) == UI_WINHIT_NONE,
          "no hand-decorated window, no caption");
    CHECK(ui_win_hit_at(&A, 2, h / 2) == UI_WINHIT_NONE,
          "no hand-decorated window, no band");

    app_init(w, h, 1.0f);
    A.modal.kind = MODAL_UNSAVED; /* a question is open */
    CHECK(ui_win_hit_at(&A, w / 2, UI_TITLEBAR_H / 2) == UI_WINHIT_NONE,
          "an open modal mutes the caption");
    CHECK(ui_win_hit_at(&A, w - 3, h - 3) == UI_WINHIT_NONE,
          "an open modal mutes the bands");

    app_init(w, h, 1.0f);
    A.ctx.kind = CTX_TREE;        /* a context menu is open */
    CHECK(ui_win_hit_at(&A, w / 2, UI_TITLEBAR_H / 2) == UI_WINHIT_NONE,
          "an open context menu mutes the caption");
    CHECK(ui_win_hit_at(&A, 2, 2) == UI_WINHIT_NONE,
          "an open context menu mutes the corners");
}

/* ------------------------------- the menu-open state at 1.5 too -- */
/* The scale never touches the gate: an open dropdown at 1.5 mutes the same
   way the closed matrix answers the same bands at 1.5. */
static void matrix_menu_open_scaled(void) {
    const int w = 1280, h = 800;
    app_init(w, h, 1.5f);
    ui_open_menu(&A, 0);
    CHECK(A.openMenu >= 0, "scale 1.5: the menu opens on a node index");
    CHECK(ui_win_hit_at(&A, w / 2, UI_TITLEBAR_H / 2) == UI_WINHIT_NONE,
          "scale 1.5: the open menu mutes the caption");
    CHECK(ui_win_hit_at(&A, 2, h / 2) == UI_WINHIT_NONE,
          "scale 1.5: the open menu mutes the bands");
    CHECK(ui_win_hit_at(&A, w / 2, h / 2) == UI_WINHIT_NONE,
          "scale 1.5: the open menu mutes the client");
}

/* The cursor contract inside a chrome window: the grab bands claim the pointer
   only when the pointer is really on a band; inside the client area the widget
   under the pointer decides, and the editor's text is an I-beam. What this
   pins: the band test must not consume the whole cursor chain for pointers
   inside a chrome window that are not on a band - the editor shows its I-beam
   under its own text, not only while a drag is in flight. */
static void cursor_chrome(void) {
    app_init(1280, 800, 1.0f);
    /* one tab with a gutter, so the editor branch has something to measure */
    A.tab = calloc(1, sizeof *A.tab);
    A.nTab = 1;
    A.cur = 0;
    A.tab[0].ed.gutterW = 46;
    /* idle sentinels: zero means "a drag is in flight" for these */
    A.dragSplit = -1;
    A.dragCol = -1;
    A.dragRow = -1;
    A.dragBar = BAR_NONE;
    ui_vm* ed = ui_node(&A, "editor");
    CHECK(ed != NULL, "the tree carries an editor node");
    if (!ed) return;
    int hovEd = (int)(ed - A.vm.n);
    /* over the text: the I-beam, chrome window and all */
    A.mx = ed->x + 200; A.my = ed->y + 120;
    A.vm.hovered = hovEd;
    ui_update_cursor(&A);
    CHECK(A.cursor == SQLO_CUR_IBEAM,
          "the chrome window still gives the I-beam over the editor text (%d)", A.cursor);
    /* over the gutter: the arrow, by design */
    A.mx = ed->x + 10; A.my = ed->y + 120;
    A.vm.hovered = hovEd;
    ui_update_cursor(&A);
    CHECK(A.cursor == SQLO_CUR_ARROW, "the gutter stays the arrow (%d)", A.cursor);
    /* the west band: the resize cursor still wins over the widget */
    A.mx = 2; A.my = 400;
    A.vm.hovered = hovEd;
    ui_update_cursor(&A);
    CHECK(A.cursor == SQLO_CUR_SIZE_WE, "the west band still resizes (%d)", A.cursor);
    free(A.tab);
    A.tab = NULL; A.nTab = 0; A.cur = -1;
}

/* ------------------------- the cursor over an open popup -------------- */
/* The overlay popups - the completion popup, the context menu and its child
   panel, the menu bar's dropdowns, the tooltip box, the combobox's open list -
   are surfaces that take picks, and the pointer over them wears the plain
   arrow, whatever the widget drawn under the popup would ask for. The
   precedence this pins: while the pointer is inside a popup's rectangle the
   arrow wins over the editor's I-beam and over the grab bands; the moment it
   leaves the rectangle, the bands and the widgets answer as before. What this
   guards: the popup surfaces must not answer the widget under
   them - no I-beam under the editor where the completion list hangs, no resize
   band under a popup clamped to the window's edge. The modal is deliberately
   not a popup: the question dialogs keep their fields' I-beam. */
static void cursor_popups(void) {
    app_init(1280, 800, 1.0f);
    /* one tab with a gutter, so the editor branch has something to measure,
       and the idle sentinels: zero means "a drag is in flight" for these */
    A.tab = calloc(1, sizeof *A.tab);
    A.nTab = 1;
    A.cur = 0;
    A.tab[0].ed.gutterW = 46;
    A.dragSplit = -1;
    A.dragCol = -1;
    A.dragRow = -1;
    A.dragBar = BAR_NONE;
    ui_vm* ed = ui_node(&A, "editor");
    CHECK(ed != NULL, "the tree carries an editor node");
    if (!ed) { free(A.tab); A.tab = NULL; A.nTab = 0; A.cur = -1; return; }
    int hovEd = (int)(ed - A.vm.n);

    /* --- the completion popup: the arrow over its panel, the I-beam under
       it when the pointer is off the popup ------------------------------ */
    A.inl.on = 1; A.inl.n = 3;
    A.inl.x = ed->x + 100; A.inl.y = ed->y + 60;
    A.inl.w = 200; A.inl.h = 90;
    A.mx = ed->x + 150; A.my = ed->y + 90;     /* on the popup, over the editor */
    A.vm.hovered = hovEd;
    ui_update_cursor(&A);
    CHECK(A.cursor == SQLO_CUR_ARROW,
          "the completion popup answers the arrow over the editor's text (%d)", A.cursor);
    A.mx = ed->x + 150; A.my = ed->y + 200;    /* off the popup, still the editor */
    ui_update_cursor(&A);
    CHECK(A.cursor == SQLO_CUR_IBEAM,
          "off the popup the editor's text is the I-beam again (%d)", A.cursor);

    /* --- the popup over a grab band: the arrow wins inside the popup's
       rectangle; the band answers where the popup does not reach --------- */
    A.inl.x = 0; A.inl.y = 300; A.inl.w = 20; A.inl.h = 100;  /* hangs over the west band */
    A.mx = 2; A.my = 340;                                       /* on both */
    ui_update_cursor(&A);
    CHECK(A.cursor == SQLO_CUR_ARROW,
          "the popup over the west band keeps the arrow inside its rect (%d)", A.cursor);
    A.mx = 10; A.my = 340;                                      /* in the popup, off the band */
    ui_update_cursor(&A);
    CHECK(A.cursor == SQLO_CUR_ARROW,
          "the popup keeps the arrow just past the band (%d)", A.cursor);
    A.mx = 2; A.my = 500;                                       /* on the band, off the popup */
    ui_update_cursor(&A);
    CHECK(A.cursor == SQLO_CUR_SIZE_WE,
          "the band still resizes where the popup does not reach (%d)", A.cursor);
    A.inl.on = 0; A.inl.n = 0;

    /* --- the context menu: the arrow over the menu and over its child
       panel, the I-beam under it when the pointer is off ------------------ */
    A.ctx.kind = CTX_TREE; A.ctx.n = 2; A.ctx.subOf = -1;
    A.ctx.x = ed->x + 60; A.ctx.y = ed->y + 100;
    A.ctx.w = 160; A.ctx.h = 70;
    A.mx = ed->x + 100; A.my = ed->y + 120;    /* on the menu, over the editor */
    ui_update_cursor(&A);
    CHECK(A.cursor == SQLO_CUR_ARROW,
          "the context menu answers the arrow over the editor's text (%d)", A.cursor);
    /* its child panel: the arrow over the panel's own rect */
    A.ctx.subOf = 0;
    A.ctx.subX = A.ctx.x + A.ctx.w; A.ctx.subY = A.ctx.y;
    A.ctx.subW = 140; A.ctx.subH = 80;
    A.mx = A.ctx.subX + 40; A.my = A.ctx.subY + 30;
    ui_update_cursor(&A);
    CHECK(A.cursor == SQLO_CUR_ARROW,
          "the child panel answers the arrow too (%d)", A.cursor);
    /* off both: the editor's text is the I-beam again */
    A.ctx.kind = CTX_NONE; A.ctx.subOf = -1;
    A.mx = ed->x + 150; A.my = ed->y + 250;
    ui_update_cursor(&A);
    CHECK(A.cursor == SQLO_CUR_IBEAM,
          "off the context menu the editor's text is the I-beam (%d)", A.cursor);

    /* --- the menu bar's dropdown: the real open path, the arrow over the
       placed rect ---------------------------------------------------------- */
    ui_open_menu(&A, 0);
    ui_vm_compute(&A.vm, 0, 0, 1280, 800);    /* settle the placed node's rect */
    CHECK(A.openMenu >= 0 && A.vm.n[A.openMenu].visible,
          "the dropdown is open and placed");
    ui_vm* dn = &A.vm.n[A.openMenu];
    A.mx = dn->x + dn->cw / 2; A.my = dn->y + dn->ch / 2;
    ui_update_cursor(&A);
    CHECK(A.cursor == SQLO_CUR_ARROW,
          "the open dropdown answers the arrow over its own rect (%d)", A.cursor);
    ui_close_menu(&A);
    CHECK(A.openMenu == -1, "closing the dropdown restores the -1 convention");

    /* --- the tooltip box: the arrow over it, the widget under it when the
       box is not there ------------------------------------------------------ */
    ui_vm* tip = ui_node(&A, "tip");
    CHECK(tip != NULL, "the tree carries the tooltip box");
    if (tip) {
        ui_vm_move_abs(tip, ed->x + 200, ed->y + 150, 160, 24);
        tip->visible = 1;
        ui_vm_compute(&A.vm, 0, 0, 1280, 800);  /* settle the box's rect */
        A.mx = ed->x + 250; A.my = ed->y + 160;
        ui_update_cursor(&A);
        CHECK(A.cursor == SQLO_CUR_ARROW,
              "the tooltip box answers the arrow over the editor's text (%d)", A.cursor);
        tip->visible = 0;
        ui_vm_compute(&A.vm, 0, 0, 1280, 800);
    }

    /* --- the chrome keeps its own answers with no popup open -------------- */
    /* the gutter: the arrow, by design */
    A.mx = ed->x + 10; A.my = ed->y + 120;
    ui_update_cursor(&A);
    CHECK(A.cursor == SQLO_CUR_ARROW, "the gutter stays the arrow (%d)", A.cursor);
    /* the editor's text: the I-beam, no popup in the way */
    A.mx = ed->x + 150; A.my = ed->y + 120;
    ui_update_cursor(&A);
    CHECK(A.cursor == SQLO_CUR_IBEAM,
          "the editor's text is still the I-beam with no popup open (%d)", A.cursor);
    /* the west band: the resize cursor */
    A.mx = 2; A.my = 400;
    ui_update_cursor(&A);
    CHECK(A.cursor == SQLO_CUR_SIZE_WE,
          "the west band still resizes with no popup open (%d)", A.cursor);
    /* a title-strip button: the arrow, as it was before popups were heard of */
    ui_vm* btn = ui_vm_by_id(&A.vm, "title.close");
    CHECK(btn != NULL, "the tree carries the close button");
    if (btn) {
        A.mx = btn->x + btn->cw / 2; A.my = btn->y + btn->ch / 2;
        A.vm.hovered = (int)(btn - A.vm.n);
        ui_update_cursor(&A);
        CHECK(A.cursor == SQLO_CUR_ARROW,
              "the title-strip button keeps its arrow (%d)", A.cursor);
    }
    free(A.tab);
    A.tab = NULL; A.nTab = 0; A.cur = -1;
}

/* --------------------- the completion list answers the press -------------- */
/* The list is drawn over the editor, so the press path answers it before the
   viewmodel does, the way ui_combo_press answers the combobox: a press on a
   row commits that row the way Tab does and consumes the press - no caret
   lands in the editor behind the list, and the click that would shut the list
   from outside never runs. A press off the list is left to the editor, which
   shuts the list and takes the press the way a click anywhere else does.
   The headless walks (intelli.script, session.script) press the list through
   the input layer; this pins the same contract at the handler level the way
   cursor_popups pins the cursor over it. */
static void popup_press(void) {
    app_init(1280, 800, 1.0f);
    A.tab = calloc(1, sizeof *A.tab);
    A.nTab = 1;
    A.cur = 0;
    A.tab[0].ed.gutterW = 46;
    A.dragSplit = -1;
    A.dragCol = -1;
    A.dragRow = -1;
    A.dragBar = BAR_NONE;
    sqlo_ed_set_text(&A.tab[0].ed, "SELECT * FROM Person AS p WHERE p.");
    sqlo_ed_recalc(&A.tab[0].ed);
    sqlo_ed_metrics(&A.tab[0].ed);
    ui_vm* ed = ui_node(&A, "editor");
    CHECK(ed != NULL, "the tree carries an editor node");
    if (!ed) { free(A.tab); A.tab = NULL; A.nTab = 0; A.cur = -1; return; }

    /* three candidates over the word at the end of the document: the shape
       ui_intelli_open builds after a qualified word */
    static const char* const names[3] = { "BusinessEntityID", "EmailPromotion", "FirstName" };
    for (int i = 0; i < 3; i++) {
        snprintf(A.inl.it[i].name, sizeof A.inl.it[i].name, "%s", names[i]);
        A.inl.it[i].detail[0] = 0;
        A.inl.it[i].kind = SC_COLUMN;
    }
    A.inl.on = 1; A.inl.n = 3; A.inl.total = 3; A.inl.sel = 0;
    A.inl.x = ed->x + 100; A.inl.y = ed->y + 60;
    A.inl.w = 200; A.inl.h = 90;
    A.inl.start = 34; A.inl.end = 34;

    /* the row height the painter reads: the zeroed text engine measures 0, so
       the menu item's height is the row - the formula ui_intelli_press and
       ui_intelli_draw share */
    int lh = ng_text_line_height(&T, NG_FONT_UI, NG_UI_FONT_SIZE);
    int rh = ng_max(lh + 6, NG_MENU_ITEM_H);

    /* a press on the middle row: the row commits, the list shuts, and the
       press never reaches the editor behind it */
    int cx = A.inl.x + A.inl.w / 2;
    int cy = A.inl.y + rh + rh / 2;               /* row 1: EmailPromotion */
    ui_mouse_press(&A, cx, cy, 0);
    CHECK(A.inl.on == 0, "the pick shuts the list (%d)", A.inl.on);
    CHECK(!strcmp(sqlo_ed_text(&A.tab[0].ed),
                  "SELECT * FROM Person AS p WHERE p.EmailPromotion"),
          "the pressed row committed over the word: '%s'",
          sqlo_ed_text(&A.tab[0].ed));
    CHECK(A.dragText == 0, "the consumed press started no caret drag (%d)", A.dragText);

    /* a press off the list: the editor takes it - the list shuts the way a
       click anywhere else shuts it, the caret lands, and nothing commits */
    A.inl.on = 1; A.inl.n = 3; A.inl.sel = 0;
    A.inl.start = 34; A.inl.end = 34;
    A.mx = ed->x + 150; A.my = ed->y + 200;       /* under the list, on the editor */
    ui_mouse_press(&A, A.mx, A.my, 0);
    CHECK(A.inl.on == 0, "the press off the list shuts it through the editor (%d)", A.inl.on);
    CHECK(A.dragText == 1, "the editor took the press: the caret drag began (%d)", A.dragText);
    CHECK(!strcmp(sqlo_ed_text(&A.tab[0].ed),
                  "SELECT * FROM Person AS p WHERE p.EmailPromotion"),
          "the press off the list committed nothing: '%s'",
          sqlo_ed_text(&A.tab[0].ed));
    sqlo_ed_free(&A.tab[0].ed);
    free(A.tab);
    A.tab = NULL; A.nTab = 0; A.cur = -1;
}

/* ------------------- the press path asks the host, and it asks in order -- */
/* ui_mouse_press's hand-decorated block is the only place the window opcodes
   leave the UI: the host's sqlo_win_hook is the contract between the two. The
   hit test (ui_win_hit_at) and the press (ui_mouse_press) must agree about
   every point - the comment above ui_win_hit_at promises they can never
   disagree - and this is that promise, checked on the press side: the corner
   press asks for a resize in the corner zone, the edge press for a resize in
   the edge zone, the strip press for a drag, the strip's second press in time
   for a maximize, the ring's negative-y press for a resize in its zone, and
   the chrome's own controls and an open menu ask for nothing at all. */
static int gHookCalls = 0, gHookOp = 0, gHookArg = 0;
static void hook_rec(int op, int arg) { gHookCalls++; gHookOp = op; gHookArg = arg; }

static void press_path(void) {
    const int w = 1280, h = 800;
    app_init(w, h, 1.0f);
    /* a stale click clock: with the zeroed one every press near (0,0) would
       read as the second half of a double click, and the first press below
       sits in a corner */
    A.lastClickMs = -100000;
    sqlo_win_hook = hook_rec;

    /* the corners resize even over the strip - the shell's size loop starts
       here, the corner zone is the answer */
    gHookCalls = 0;
    ui_mouse_press(&A, 2, 2, 0);
    CHECK(gHookCalls == 1 && gHookOp == UI_WIN_RESIZE && gHookArg == UI_WINZONE_NW,
          "the NW corner press asks for a resize in the NW zone (calls %d, op %d, arg %d)",
          gHookCalls, gHookOp, gHookArg);
    gHookCalls = 0;
    ui_mouse_press(&A, w - 3, 2, 0);
    CHECK(gHookCalls == 1 && gHookOp == UI_WIN_RESIZE && gHookArg == UI_WINZONE_NE,
          "the NE corner press asks for a resize in the NE zone (calls %d, op %d, arg %d)",
          gHookCalls, gHookOp, gHookArg);

    /* the edges off the strip resize in their own zones */
    gHookCalls = 0;
    ui_mouse_press(&A, 2, h / 2, 0);
    CHECK(gHookCalls == 1 && gHookOp == UI_WIN_RESIZE && gHookArg == UI_WINZONE_W,
          "the left edge press asks for a resize in the W zone (calls %d, op %d, arg %d)",
          gHookCalls, gHookOp, gHookArg);
    gHookCalls = 0;
    ui_mouse_press(&A, w / 2, h - 3, 0);
    CHECK(gHookCalls == 1 && gHookOp == UI_WIN_RESIZE && gHookArg == UI_WINZONE_S,
          "the bottom edge press asks for a resize in the S zone (calls %d, op %d, arg %d)",
          gHookCalls, gHookOp, gHookArg);

    /* the ring above the client: a negative-y press - the shell's frame, the
       point WM_NCHITTEST converts - resizes in its zone, never drags */
    gHookCalls = 0;
    ui_mouse_press(&A, w / 2, -27, 0);
    CHECK(gHookCalls == 1 && gHookOp == UI_WIN_RESIZE && gHookArg == UI_WINZONE_N,
          "the ring press at the top edge asks for a resize in the N zone (calls %d, op %d, arg %d)",
          gHookCalls, gHookOp, gHookArg);
    gHookCalls = 0;
    ui_mouse_press(&A, 2, -27, 0);
    CHECK(gHookCalls == 1 && gHookOp == UI_WIN_RESIZE && gHookArg == UI_WINZONE_NW,
          "the ring press at the top corner asks for a resize in the NW zone (calls %d, op %d, arg %d)",
          gHookCalls, gHookOp, gHookArg);
    /* the thin ring's depths press the same way: the narrow brings the ring to
       the side ring's width, and the press path answers it at every depth */
    gHookCalls = 0;
    ui_mouse_press(&A, w / 2, -7, 0);
    CHECK(gHookCalls == 1 && gHookOp == UI_WIN_RESIZE && gHookArg == UI_WINZONE_N,
          "the thin ring press at the top edge asks for a resize in the N zone (calls %d, op %d, arg %d)",
          gHookCalls, gHookOp, gHookArg);
    gHookCalls = 0;
    ui_mouse_press(&A, w - 3, -4, 0);
    CHECK(gHookCalls == 1 && gHookOp == UI_WIN_RESIZE && gHookArg == UI_WINZONE_NE,
          "the thin ring press at the top-right corner asks for a resize in the NE zone (calls %d, op %d, arg %d)",
          gHookCalls, gHookOp, gHookArg);

    /* the strip's draggable field drags the window: the positioning contract */
    gHookCalls = 0;
    ui_mouse_press(&A, w / 2, UI_TITLEBAR_H / 2, 0);
    CHECK(gHookCalls == 1 && gHookOp == UI_WIN_DRAG && gHookArg == 0,
          "the strip press asks for a drag (calls %d, op %d, arg %d)",
          gHookCalls, gHookOp, gHookArg);

    /* the strip's second press in time is the maximize */
    ui_mouse_release(&A, w / 2, UI_TITLEBAR_H / 2, 0);
    gHookCalls = 0;
    ui_mouse_press(&A, w / 2, UI_TITLEBAR_H / 2, 0);
    CHECK(gHookCalls == 1 && gHookOp == UI_WIN_MAX && gHookArg == 0,
          "the strip's double press asks for a maximize (calls %d, op %d, arg %d)",
          gHookCalls, gHookOp, gHookArg);

    /* the chrome's own controls keep their presses: the hook never fires */
    gHookCalls = 0;
    ui_vm* close = ui_vm_by_id(&A.vm, "title.close");
    CHECK(close != NULL, "the close button is in the tree");
    if (close) {
        ui_mouse_press(&A, close->x + close->cw / 2, close->y + close->ch / 2, 0);
        CHECK(gHookCalls == 0, "the close button press asks the host for nothing (calls %d)",
              gHookCalls);
    }

    /* an open menu mutes the whole block: the press closes the menu, the hit
       test never starts a drag or a resize under it */
    ui_open_menu(&A, 0);
    CHECK(A.openMenu >= 0, "the menu is open for the mute check");
    gHookCalls = 0;
    ui_mouse_press(&A, 2, 2, 0);
    CHECK(gHookCalls == 0, "the corner press under an open menu asks the host for nothing (calls %d)",
          gHookCalls);

    sqlo_win_hook = NULL;
}

int main(void) {
    matrix_closed(1.0f);
    matrix_closed(1.5f);
    matrix_custom(1.0f);
    matrix_custom(1.5f);
    matrix_menu_open();
    matrix_menu_open_scaled();
    matrix_other_gates();
    cursor_chrome();
    cursor_popups();
    popup_press();
    press_path();
    printf("%s: %d checks, %d failures\n", fails ? "FAIL" : "ok", checks, fails);
    return fails ? 1 : 0;
}