/*
SQLon - ui_viewmodel.h
Layout tree: the single structure that both the desktop app and the headless
test harness share. A node has a requested size (px or %), a stacking direction,
optional background/hover/icon/text, and may host a custom draw callback and app
data (the object explorer tree, the editor, the results grid are all "custom"
nodes).

Design rules that make this usable from a fixed-timestep loop:
  * the tree is built once into a fixed arena (ui_vmroot.n) - building, growing
    or destroying nodes never allocates, so the render path stays allocation-free
  * geometry is recomputed every frame (a few hundred nodes: microseconds), which
    keeps splitter drags, window resizes and panel animations trivially correct
  * hover / press states carry their own animation progress, so state changes
    cross-fade instead of popping

Modelled on a ViewModel (px + "%" sizing, stack direction, hover,
onClick, dragsWindow) but with a static arena, per-node clipping and a proper
hit test.
*/
#ifndef UI_VIEWMODEL_H
#define UI_VIEWMODEL_H

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "ng_config.h"
#include "ng_common.h"
#include "ng_gpu.h"
#include "ng_text.h"
#include "ng_res.h"
#include "ui_skin.h"

#define VM_ID_MAX 32
#define VM_MAX_NODES 512
#define VM_ID_HASH   1024            /* power of two, comfortably above VM_MAX_NODES */
/* A row of 32 result tabs is the widest thing the tree has, and fills a 32-slot
   child list exactly: a cap the tree fits with no room left turns the next
   feature's node into a silently dropped subtree. The measured maximum is asserted
   (`kidsMax` in the session run), so this is a budget with a margin, not a fact. */
#define VM_MAX_CHILD 64

enum { VM_STACK_V = 0, VM_STACK_H = 1 };
enum { VM_ALIGN_LEFT = 0, VM_ALIGN_CENTER = 1, VM_ALIGN_RIGHT = 2 };
enum { VM_VALIGN_TOP = 0, VM_VALIGN_MID = 1, VM_VALIGN_BOT = 2 };
/* size units: 'p' = pixels, '%' = percentage of the parent's free space
   (after the pixel-sized siblings), 0 = percentage as well, so a bare
   { 0, 0 } node means "take whatever is left",
   'm' = measured: the width is the node's own label plus its pads and icon
   column (ui_vm_auto_w), recomputed before every layout */
enum { VM_UNIT_PX = 'p', VM_UNIT_PCT = '%', VM_UNIT_AUTO = 'm' };

enum {
    VM_NONE = 0,
    VM_HOVER = 1 << 0,
    VM_DOWN = 1 << 1,
    VM_ACTIVE = 1 << 2,     /* the focused / selected node (tab, tree row...) */
    VM_DISABLED = 1 << 3,
    VM_TOGGLED = 1 << 4     /* checkbox-like / pressed-in look */
};

typedef struct ui_vm {
    /* structure */
    char id[VM_ID_MAX];         /* copied in: ids are often built on the stack */
    int parent, depth;
    int child[VM_MAX_CHILD], nchild;

    /* requested geometry */
    int w, h;
    char wu, hu;
    /* ax/ay >= 0 takes the node out of the flow: it is placed at absolute
       window coordinates (menus, tooltips, intellisense, drag overlays) */
    int ax, ay;
    int minW, minH;
    /* px the children are shifted along the row's axis. The app owns it - a row of
       tabs wider than its row is scrolled by whoever knows what the row holds - and
       the layout engine only spends it, so measuring is unaffected and the children's
       recorded rectangles already include it: paint, hover and click agree on where
       a tab is without being told twice. */
    int scrollX;
    unsigned char stack, gap, padL, padT, padR, padB;
    short radius, borderW;

    /* appearance */
    ng_color bg, bgHover, bgDown, border, fg;
    const char* text;
    char textBuf[NG_LABEL_MAX];   /* dynamic label wins over `text` */
    unsigned char face, em, align, valign;
    short sprite;                   /* sprite index or -1 */
    short sprite2;                  /* underlay sprite or -1: the two-tone logo
                                       draws its lid (sprite2) under its body
                                       (sprite); one extra quad, no allocation */
    short spriteHover;              /* sprite drawn while VM_HOVER, or -1: the
                                       titlebar's window buttons answer the
                                       pointer with a heavier-stroke glyph
                                       instead of a hover background fill.
                                       Which sprites are a pair is the app's
                                       call; the library only honours it. */
    ng_color sprite2Col;
    unsigned char spriteSize;       /* 0 = NG_ICON_SIZE */
    unsigned char iconTextGap;
    const char* tip;                /* hover tooltip; NULL = none. Must outlive
                                       the node: string literals or textBuf. */

    /* behaviour */
    unsigned interactive : 1, dragsWindow : 1, clip : 1, visible : 1, popup : 1,
             dockTop : 1;
    /* popup: a frost popup surface (menu dropdown, tooltip). Paint draws the
       theme's twelve-step shadow under the node; the panel itself is the node's
       own background, set by the app to th_popup - the same surface
       ui_skin_popup gives the panels drawn by hand.
       dockTop: a popup docked flush under its title (the menu bar's dropdowns).
       Its shadow skips the band above the panel: that band would land on the
       title row and erode the title's own hover wash, so the hover box would
       read differently with the menu open than with it shut. The shadow's work
       over a docked menu is to lift the panel off the content below it, which
       the sides and the bottom still do. */
    void (*onClick)(struct ui_vm* self, int mx, int my, int press);
    /* press-time hook. Text widgets take the caret and start a drag the moment
       the button goes down and only commit on release, so they cannot share
       onClick, which fires on release. */
    void (*onPress)(struct ui_vm* self, int mx, int my);
    void (*onDraw)(struct ui_vm* self, void* app);
    void* tag;                      /* app-side state (editor, grid, tree...) */
    int tagKind;                    /* which widget this node is            */
    int tagIdx;                     /* which one of them (menu index, ...)  */

    /* computed each frame */
    int myIndex;                    /* own slot, so callbacks can identify it */
    int x, y, cw, ch;               /* outer rect */
    int sumAbsW, sumAbsH, sumRelW, sumRelH;
    unsigned state;
    float hoverT, downT;
    /* popup expand: the ramp a popup node grows through when it is
       opened - {startMs, active}, fixed size, no allocator. Only the menu
       bar's dropdowns ever start it; every other node reads it as landed and
       is never clipped by it. */
    ng_expand anim;
} ui_vm;

typedef struct {
    ui_vm n[VM_MAX_NODES];
    int count;
    /* A refused add returns -1, and the caller usually passes that index straight
       to its children - so a full pool loses not one node but the whole subtree
       under it, quietly. The count makes that visible: how many adds were refused
       and why the first was (1 pool, 2 bad parent, 3 child list full), so the
       cascade points at its cause. */
    int dropped, dropWhy;
    /* A node's id is written once, when it is added, and never renamed; the pool only
       grows. So the lookup the drawing and the pointer both do by name - 49 a frame
       over 185 nodes, which was 2 996 strcmps a frame - does not have to walk the
       pool comparing strings. This is that index; only a pool size change can change
       an id. */
    int idHash[VM_ID_HASH], idHashCount;
    int root;
    int hovered, pressed;           /* node index or -1 */
    int dragX, dragY, dragW, dragH; /* region that drags the borderless window */
    ng_gpu* gpu;
    ng_text* text;
    ng_sprites* spr;
    void* app;
} ui_vmroot;

/* ------------------------------------------------------------- building --- */
/* ---- declarations: always visible, so any TU can call the library --------
   The definitions below compile only in the TU that defines UI_VIEWMODEL_IMPL
   (libs/ui/ui.c for the app, the test's own TU for the unit tests). */
void ui_vm_init(ui_vmroot* r, ng_gpu* gpu, ng_text* txt, ng_sprites* spr);
int ui_vm_add(ui_vmroot* r, int parent, const char* id, int w, char wu, int h, char hu, int stack);
int ui_vm_add_panel(ui_vmroot* r, int parent, const char* id, int w, char wu, int h, char hu, int stack, ng_color bg);
int ui_vm_add_label(ui_vmroot* r, int parent, const char* id, const char* text, int face, int em, ng_color fg, int w, char wu, int h, char hu);
int ui_vm_add_button(ui_vmroot* r, int parent, const char* id, const char* text, int sprite, int w, char wu, int h, char hu, void (*cb)(ui_vm*, int, int, int));
int ui_vm_add_checkbox(ui_vmroot* r, int parent, const char* id, const char* label, int box, void (*cb)(ui_vm*, int, int, int));
int ui_vm_add_toolbutton(ui_vmroot* r, int parent, const char* id, int sprite, const char* tooltip, void (*cb)(ui_vm*, int, int, int));
int ui_vm_add_custom(ui_vmroot* r, int parent, const char* id, int w, char wu, int h, char hu, void (*draw)(ui_vm*, void*), void (*click)(ui_vm*, int, int, int), void* tag, int tagKind);
int ui_vm_add_abs(ui_vmroot* r, int parent, const char* id, int x, int y, int w, int h);
void ui_vm_move_abs(ui_vm* n, int x, int y, int w, int h);
void ui_vm_set_textf(ui_vm* n, const char* fmt, ...);
const char* ui_vm_text(const ui_vm* n);
int ui_vm_measure_w(ui_vmroot* r, const char* text, int face, int em, int pad);
int ui_vm_auto_w(ui_vmroot* r, const ui_vm* n);
ui_vm* ui_vm_by_id(ui_vmroot* r, const char* id);
void ui_vm_compute(ui_vmroot* r, int x, int y, int w, int h);
int ui_vm_contains(const ui_vm* n, int mx, int my);
int ui_vm_hit(const ui_vmroot* r, int mx, int my);
void ui_vm_hover(ui_vmroot* r, int mx, int my, float dt);
int ui_vm_click(ui_vmroot* r, int mx, int my, int press);
void ui_vm_paint(ui_vmroot* r, int idx, double nowMs);
void ui_vm_draw(ui_vmroot* r, double nowMs);

/* ---------------------------------------------------------- implementation ---- */
#ifdef UI_VIEWMODEL_IMPL
#ifndef UI_VIEWMODEL_IMPL_DONE
#define UI_VIEWMODEL_IMPL_DONE

void ui_vm_init(ui_vmroot* r, ng_gpu* gpu, ng_text* txt, ng_sprites* spr) {
    memset(r, 0, sizeof(*r));
    for (int i = 0; i < VM_MAX_NODES; i++) { r->n[i].ax = r->n[i].ay = -1; r->n[i].sprite = -1; r->n[i].sprite2 = -1; r->n[i].spriteHover = -1; }
    r->gpu = gpu; r->text = txt; r->spr = spr;
    r->root = 0;
    r->count = 1;
    r->hovered = r->pressed = -1;
    r->n[0].sprite = -1;
    r->n[0].visible = 1;
    /* the arena is zero-initialised, so the root would otherwise be its own
       parent and any walk up the tree from an unlabelled leaf would never end */
    r->n[0].parent = -1;
    r->n[0].stack = VM_STACK_V;
    snprintf(r->n[0].id, sizeof(r->n[0].id), "%s", "root");
}

NG_MAYBE_UNUSED static void vm_refused(ui_vmroot* r, int why) {
    if (!r->dropped) r->dropWhy = why;
    r->dropped++;
}

int ui_vm_add(ui_vmroot* r, int parent, const char* id,
                                         int w, char wu, int h, char hu, int stack) {
    if (r->count >= VM_MAX_NODES) { vm_refused(r, 1); return -1; }
    if (parent < 0 || parent >= r->count) { vm_refused(r, 2); return -1; }
    ui_vm* p = &r->n[parent];
    if (p->nchild >= VM_MAX_CHILD) { vm_refused(r, 3); return -1; }
    int idx = r->count++;
    ui_vm* n = &r->n[idx];
    memset(n, 0, sizeof(*n));
    n->myIndex = idx;
    snprintf(n->id, sizeof(n->id), "%s", id ? id : "");
    n->parent = parent;
    n->depth = p->depth + 1;
    n->w = w; n->wu = wu; n->h = h; n->hu = hu;
    n->stack = (unsigned char)stack;
    n->sprite = -1;
    n->sprite2 = -1;   /* memset left 0, which is a sprite id, not "none" */
    n->spriteHover = -1;
    n->ax = n->ay = -1;
    n->visible = 1;
    n->face = NG_FONT_UI; n->em = NG_UI_FONT_SIZE;
    n->bg = n->bgHover = n->bgDown = (ng_color){0, 0, 0, 0};
    n->border = (ng_color){0, 0, 0, 0};
    n->fg = th_text;
    p->child[p->nchild++] = idx;
    return idx;
}

/* small builders for the recurring widgets --------------------------------- */
int ui_vm_add_panel(ui_vmroot* r, int parent, const char* id,
                                               int w, char wu, int h, char hu, int stack, ng_color bg) {
    int i = ui_vm_add(r, parent, id, w, wu, h, hu, stack);
    if (i >= 0) r->n[i].bg = bg;
    return i;
}
int ui_vm_add_label(ui_vmroot* r, int parent, const char* id,
                                               const char* text, int face, int em, ng_color fg,
                                               int w, char wu, int h, char hu) {
    int i = ui_vm_add(r, parent, id, w, wu, h, hu, VM_STACK_H);
    if (i >= 0) {
        ui_vm* n = &r->n[i];
        n->text = text; n->face = (unsigned char)face; n->em = (unsigned char)em; n->fg = fg;
        n->valign = VM_VALIGN_MID;
    }
    return i;
}
int ui_vm_add_button(ui_vmroot* r, int parent, const char* id,
                                                const char* text, int sprite,
                                                int w, char wu, int h, char hu,
                                                void (*cb)(ui_vm*, int, int, int)) {
    int i = ui_vm_add(r, parent, id, w, wu, h, hu, VM_STACK_H);
    if (i >= 0) {
        ui_vm* n = &r->n[i];
        n->text = text; n->sprite = (short)sprite;
        n->bg = th_panel; n->bgHover = th_panel_hi; n->bgDown = th_accent_down;
        n->border = th_border; n->borderW = 1; n->radius = 4;
        n->interactive = 1; n->onClick = cb;
        n->valign = VM_VALIGN_MID; n->align = VM_ALIGN_CENTER;
        n->iconTextGap = 6;
        n->padL = 8; n->padR = 8;
    }
    return i;
}
/* a checkbox: a square interactive node carrying a label. The library knows the
   shape only - the hit rect, the click wiring, a label slot - because the ticked
   look belongs to the app: sprite indexes live in resources the library must not
   assume, and which sprite means "ticked" is the app's call (VM_TOGGLED is the
   state slot for it). An app that paints the node itself (onDraw) clears text
   and keeps the rectangle and the wiring. */
int ui_vm_add_checkbox(ui_vmroot* r, int parent, const char* id, const char* label,
                       int box, void (*cb)(ui_vm*, int, int, int)) {
    int i = ui_vm_add(r, parent, id, box, VM_UNIT_PX, box, VM_UNIT_PX, VM_STACK_H);
    if (i >= 0) {
        ui_vm* n = &r->n[i];
        n->text = label;
        n->interactive = 1; n->onClick = cb;
        n->align = VM_ALIGN_LEFT; n->valign = VM_VALIGN_MID;
    }
    return i;
}
int ui_vm_add_toolbutton(ui_vmroot* r, int parent, const char* id,
                                                    int sprite, const char* tooltip,
                                                    void (*cb)(ui_vm*, int, int, int)) {
    int i = ui_vm_add(r, parent, id, NG_TOOLBAR_H - 6, VM_UNIT_PX, NG_TOOLBAR_H - 6, VM_UNIT_PX, VM_STACK_H);
    if (i >= 0) {
        ui_vm* n = &r->n[i];
        n->sprite = (short)sprite;
        n->tip = tooltip;
        n->bgHover = th_panel_hi; n->bgDown = th_accent_down;
        n->interactive = 1; n->onClick = cb;
        n->radius = 4;
    }
    return i;
}
/* a node the app draws and drives itself (tree, editor, grid, tabs...) */
int ui_vm_add_custom(ui_vmroot* r, int parent, const char* id,
                                                int w, char wu, int h, char hu,
                                                void (*draw)(ui_vm*, void*),
                                                void (*click)(ui_vm*, int, int, int),
                                                void* tag, int tagKind) {
    int i = ui_vm_add(r, parent, id, w, wu, h, hu, VM_STACK_V);
    if (i >= 0) {
        ui_vm* n = &r->n[i];
        n->onDraw = draw; n->onClick = click;
        n->interactive = click ? 1 : 0;
        n->clip = 1;
        n->tag = tag; n->tagKind = tagKind;
    }
    return i;
}
/* a child that lives at absolute window coordinates (menus, tooltips, overlays).
   It takes no space in the parent's flow and is drawn after the other children. */
int ui_vm_add_abs(ui_vmroot* r, int parent, const char* id,
                                             int x, int y, int w, int h) {
    int i = ui_vm_add(r, parent, id, w, VM_UNIT_PX, h, VM_UNIT_PX, VM_STACK_V);
    if (i >= 0) { r->n[i].ax = x; r->n[i].ay = y; r->n[i].visible = 0; r->n[i].clip = 1; }
    return i;
}
void ui_vm_move_abs(ui_vm* n, int x, int y, int w, int h) {
    n->ax = x; n->ay = y; if (w > 0) n->w = w; if (h > 0) n->h = h;
}
void ui_vm_set_textf(ui_vm* n, const char* fmt, ...) {
    /* tiny printf into the node's own buffer: labels change every frame without
       touching the allocator */
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(n->textBuf, sizeof(n->textBuf), fmt, ap);
    va_end(ap);
}
const char* ui_vm_text(const ui_vm* n) {
    return n->textBuf[0] ? n->textBuf : (n->text ? n->text : "");
}

/* ---- text-measured sizing ----
   The width a string adds to a node's padding: its ink, measured with the
   same call the paint path fits labels with. App code that sizes something
   the tree places but the app measures first (a dialog's buttons: the panel
   is as wide as the row of them) measures through here, so the app and the
   engine never disagree about what a string costs. No text engine yet:
   the string measures empty. */
int ui_vm_measure_w(ui_vmroot* r, const char* text, int face, int em, int pad) {
    int w = pad;
    if (r->text && text && em) w += ng_text_width(r->text, face, em, text, 0);
    return w;
}
/* What node n asks for when its wu is VM_UNIT_AUTO: its own pads, its icon
   column, its label measured with its own face/em, floored by minW - the
   same parts the paint path lays a label out with. ui_vm_compute applies it
   to every auto node before it sums, so an auto node feeds its parent's row
   exactly like a pixel width. The measurement reads only the label, face,
   em, pads and icon - built once or set by the app, never per-frame state -
   so layout cannot flicker between frames. */
int ui_vm_auto_w(ui_vmroot* r, const ui_vm* n) {
    int w = n->padL + n->padR;
    if (n->sprite >= 0 && r->spr)
        w += (n->spriteSize ? n->spriteSize : NG_ICON_SIZE) + n->iconTextGap;
    w += ui_vm_measure_w(r, ui_vm_text(n), n->face, n->em, 0);
    return ng_max(w, n->minW);
}
static unsigned vm_id_hash(const char* s) {
    unsigned h = 2166136261u;
    for (; *s; s++) h = (h ^ (unsigned char)*s) * 16777619u;
    return h & (VM_ID_HASH - 1);
}

/* The slot an id hashes to holds its index plus one, and 0 means nobody is standing
   there. A lookup walks forward from the slot until it reads the id it wanted or
   finds an empty slot, which says the id was never added. */
static void vm_id_index_build(ui_vmroot* r) {
    memset(r->idHash, 0, sizeof(r->idHash));
    for (int i = 0; i < r->count; i++) {
        unsigned k = vm_id_hash(r->n[i].id);
        for (int tries = 0; tries < VM_ID_HASH; tries++) {
            if (!r->idHash[k]) { r->idHash[k] = i + 1; break; }
            k = (k + 1) & (VM_ID_HASH - 1);
        }
    }
    r->idHashCount = r->count;
}

ui_vm* ui_vm_by_id(ui_vmroot* r, const char* id) {
    if (r->idHashCount != r->count) vm_id_index_build(r);
    unsigned k = vm_id_hash(id);
    for (int tries = 0; tries < VM_ID_HASH; tries++) {
        int e = r->idHash[k];
        if (!e) return NULL;
        if (!strcmp(r->n[e - 1].id, id)) return &r->n[e - 1];
        k = (k + 1) & (VM_ID_HASH - 1);
    }
    return NULL;
}

/* ------------------------------------------------------------- geometry --- */
static void vm_sums(ui_vmroot* r, int idx) {
    ui_vm* p = &r->n[idx];
    p->sumAbsW = p->sumAbsH = p->sumRelW = p->sumRelH = 0;
    for (int i = 0; i < p->nchild; i++) {
        ui_vm* c = &r->n[p->child[i]];
        if (!c->visible || (c->ax >= 0 && c->ay >= 0)) continue;   /* overlays take no room */
        if (p->stack == VM_STACK_H) {
            if (c->wu == VM_UNIT_PX || c->wu == VM_UNIT_AUTO) p->sumAbsW += c->w;
            else p->sumRelW += (c->w == 0) ? 100 : c->w;
        } else {
            if (c->hu == VM_UNIT_PX) p->sumAbsH += c->h;
            else p->sumRelH += (c->h == 0) ? 100 : c->h;
        }
        vm_sums(r, p->child[i]);
    }
}

static void vm_place(ui_vmroot* r, int idx, int x, int y, int w, int h) {
    ui_vm* n = &r->n[idx];
    /* absolutely placed nodes (menus, tooltips, overlays) keep their own box */
    if (n->ax >= 0 && n->ay >= 0) { x = n->ax; y = n->ay; w = n->w; h = n->h; }
    n->x = x; n->y = y; n->cw = w; n->ch = h;
    if (n->dragsWindow) { r->dragX = x; r->dragY = y; r->dragW = w; r->dragH = h; }

    /* the caller resolved this node's box; now lay out its children */
    int innerX = x + n->padL, innerY = y + n->padT;
    int innerW = ng_max(w - n->padL - n->padR, 0);
    int innerH = ng_max(h - n->padT - n->padB, 0);

    int cx = innerX, cy = innerY;
    int nvis = 0;
    for (int i = 0; i < n->nchild; i++) {
        ui_vm* c = &r->n[n->child[i]];
        if (c->visible && !(c->ax >= 0 && c->ay >= 0)) nvis++;
    }
    int gaps = (nvis > 1) ? n->gap * (nvis - 1) : 0;

    int usedW = 0, usedH = 0;
    for (int i = 0; i < n->nchild; i++) {
        ui_vm* c = &r->n[n->child[i]];
        if (!c->visible) continue;
        int overlay = (c->ax >= 0 && c->ay >= 0);
        if (overlay) { vm_place(r, n->child[i], 0, 0, 0, 0); continue; }
        int cw, ch;
        /* gaps only apply along the stacking axis */
        int gapsW = (n->stack == VM_STACK_H) ? gaps : 0;
        int gapsH = (n->stack == VM_STACK_V) ? gaps : 0;
        int freeW = ng_max(innerW - n->sumAbsW - gapsW, 0);
        int freeH = ng_max(innerH - n->sumAbsH - gapsH, 0);
        /* is this the last visible child along the stack axis? then it takes
           exactly what is left: no rounding sliver at the far edge */
        int lastAlong = 1;
        for (int k = i + 1; k < n->nchild; k++) {
            ui_vm* k2 = &r->n[n->child[k]];
            if (k2->visible && !(k2->ax >= 0 && k2->ay >= 0)) { lastAlong = 0; break; }
        }
        if (c->wu == VM_UNIT_PX || c->wu == VM_UNIT_AUTO) cw = c->w;
        else if (lastAlong && n->stack == VM_STACK_H && n->sumRelW) cw = ng_max(innerW - usedW - gapsW, 0);
        else cw = freeW * (c->w == 0 ? 100 : c->w) / (n->sumRelW ? n->sumRelW : 100);
        if (c->hu == VM_UNIT_PX) ch = c->h;
        else if (lastAlong && n->stack == VM_STACK_V && n->sumRelH) ch = ng_max(innerH - usedH - gapsH, 0);
        else ch = freeH * (c->h == 0 ? 100 : c->h) / (n->sumRelH ? n->sumRelH : 100);
        if (cw < c->minW) cw = c->minW;
        if (ch < c->minH) ch = c->minH;
        if (cw < 0) cw = 0;
        if (ch < 0) ch = 0;
        vm_place(r, n->child[i], cx + n->scrollX, cy, cw, ch);
        /* one gap between consecutive *visible* siblings */
        int gapAfter = 0;
        for (int k = i + 1; k < n->nchild; k++) {
            ui_vm* k2 = &r->n[n->child[k]];
            if (k2->visible && !(k2->ax >= 0 && k2->ay >= 0)) { gapAfter = n->gap; break; }
        }
        if (n->stack == VM_STACK_V) { cy += ch + gapAfter; usedH += ch + gapAfter; }
        else { cx += cw + gapAfter; usedW += cw + gapAfter; }
    }
}

/* Recompute the whole tree against a rectangle (usually the window client area). */
void ui_vm_compute(ui_vmroot* r, int x, int y, int w, int h) {
    r->dragW = 0;
    /* auto nodes measure first: the measured width has to exist before the
       sums read it, or a parent's row would charge an auto child as a
       percentage and starve the siblings */
    for (int i = 0; i < r->count; i++)
        if (r->n[i].wu == VM_UNIT_AUTO) r->n[i].w = ui_vm_auto_w(r, &r->n[i]);
    vm_sums(r, r->root);
    r->n[r->root].w = w; r->n[r->root].h = h;
    vm_place(r, r->root, x, y, w, h);
}

/* ---------------------------------------------------------- interaction --- */
int ui_vm_contains(const ui_vm* n, int mx, int my) {
    return mx >= n->x && mx < n->x + n->cw && my >= n->y && my < n->y + n->ch;
}
/* deepest visible node that takes input at this point */
static int vm_hit_rec(const ui_vmroot* r, int idx, int mx, int my) {
    const ui_vm* n = &r->n[idx];
    if (!n->visible || !ui_vm_contains(n, mx, my)) return -1;
    for (int i = n->nchild - 1; i >= 0; i--) {
        int h = vm_hit_rec(r, n->child[i], mx, my);
        if (h >= 0) return h;
    }
    return n->interactive ? idx : -1;
}
int ui_vm_hit(const ui_vmroot* r, int mx, int my) {
    return vm_hit_rec(r, r->root, mx, my);
}

/* Update hover/press state; dt drives the cross-fade. */
void ui_vm_hover(ui_vmroot* r, int mx, int my, float dt) {
    int h = ui_vm_hit(r, mx, my);
    r->hovered = h;
    for (int i = 0; i < r->count; i++) {
        ui_vm* n = &r->n[i];
        int wantHover = (i == h) ? 1 : 0;
        if (wantHover) n->state |= VM_HOVER; else n->state &= (unsigned)~VM_HOVER;
        if (ng_anim_off) {
            /* Animated transitions off (Options): hover and press step straight
               to their targets instead of cross-fading. The state flags above
               are what every drawer reads, so a settled frame is the frame the
               ramp would have landed on. */
            n->hoverT = ((n->state & VM_HOVER) != 0) ? 1.0f : 0.0f;
            n->downT  = ((n->state & VM_DOWN)  != 0) ? 1.0f : 0.0f;
            continue;
        }
        /* Fixed point (1/256) with a linear ramp. Float smoothing looks the same
           but rounds differently at each optimisation level, and the screenshot
           hashes in the headless harness only work as regression tests if the
           animation is bit identical. */
        int step = (int)(256.0f * dt / (float)NG_HOVER_FADE + 0.5f);
        if (step < 1) step = 1;
        int q = (int)(n->hoverT * 256.0f + 0.5f);
        int tgt = (n->state & VM_HOVER) ? 256 : 0;
        if (q < tgt) { q += step; if (q > tgt) q = tgt; }
        else if (q > tgt) { q -= step; if (q < tgt) q = tgt; }
        n->hoverT = (float)q / 256.0f;
        q = (int)(n->downT * 256.0f + 0.5f);
        tgt = (n->state & VM_DOWN) ? 256 : 0;
        if (q < tgt) { q += step; if (q > tgt) q = tgt; }
        else if (q > tgt) { q -= step; if (q < tgt) q = tgt; }
        n->downT = (float)q / 256.0f;
    }
}

/* press: 1 = button went down, 0 = button was released */
int ui_vm_click(ui_vmroot* r, int mx, int my, int press) {
    if (press) {
        int h = ui_vm_hit(r, mx, my);
        r->pressed = h;
        if (h >= 0) {
            r->n[h].state |= VM_DOWN;
            if (r->n[h].onPress) r->n[h].onPress(&r->n[h], mx, my);
        }
        return h;
    }
    int h = r->pressed;
    if (h >= 0) {
        r->n[h].state &= (unsigned)~VM_DOWN;
        r->pressed = -1;
        if (ui_vm_contains(&r->n[h], mx, my) && r->n[h].onClick) {
            r->n[h].onClick(&r->n[h], mx, my, 1);
            return h;
        }
    }
    return -1;
}

/* --------------------------------------------------------------- paint ---- */
typedef struct { ng_text* t; int face, em; } vm_measure_ctx;
NG_MAYBE_UNUSED static float vm_measure(const char* s, void* ctx) {
    vm_measure_ctx* m = (vm_measure_ctx*)ctx;
    return (float)ng_text_width(m->t, m->face, m->em, s, 0);
}

/* Cross-fade one wash colour (hover or press) onto what sits under it. A node
   with a transparent resting fill - the menu titles, the toolbar's buttons,
   the dropdown rows, the window buttons' press flash: their wash lands on
   whatever surface is underneath - ramps the wash's OWN opacity and keeps its
   colour, so the wash fades in over that surface the way a sheet of the wash
   colour would. Lerping the RGB from a transparent base instead (what
   ng_mix_color does to a zeroed one) carries dark, partly-opaque ink through
   the middle of the fade and composites darker than both ends: the dark flash
   the light theme showed under its pale chrome (measured: 242 -> ~180 -> 229
   across the transition), and a smaller one under the dark's (38 -> ~31 ->
   52). An opaque resting fill keeps the straight lerp, which is the same
   image as ramping opacity over that fill - every settled and every
   opaque-fill pixel is unchanged. */
static ng_color vm_wash(ng_color base, ng_color wash, float t) {
    if (t <= 0.0f) return base;
    if (t >= 1.0f) return wash;
    if (base.a == 0) {
        wash.a = (unsigned char)((int)(wash.a * t + 0.5f));
        return wash;
    }
    return ng_mix_color(base, wash, t);
}

void ui_vm_paint(ui_vmroot* r, int idx, double nowMs) {
    ui_vm* n = &r->n[idx];
    if (!n->visible || n->cw <= 0 || n->ch <= 0) return;
    /* popup expand: a dropdown the menu bar just opened grows out of
       the title it hangs under - a clip whose bottom edge walks down to the
       full rect over NG_POPUP_EXPAND_MS, ease-out-cubic, quantized to the
       1/256 grid. The rows paint where they always paint and the clip
       uncovers them; nothing is scaled. The band carries the halo on all four
       sides, and a landed ramp is not
       clipped at all, so the settled pixels are the pixels the surface always
       was. Hit-testing keeps the node's full rect throughout: the rows are
       actionable the moment they are picked out, and dismissal never changes. */
    int eq = ng_expand_q(&n->anim, nowMs);
    int expandClip = 0;
    /* frost first - snapshot the scene as it stands (everything
       drawn before this popup, no surface of this frame yet) so the fill below
       can show it blurred. The snapshot excludes this popup's own shadow and
       fill (they land on the target after it) and includes any popup drawn
       earlier in the frame, which is what actually sits behind it. It goes on
       BEFORE the ramp clip below: the copy is of the whole target (a clip
       would cut the blit), and the scene hash must not carry the ramp's own
       clip - every frame of the ramp would otherwise look like a new scene
       and pay for a re-snapshot. */
    if (n->popup) ng_gpu_frost_scene(r->gpu, (float)n->x, (float)n->y,
                                     (float)n->cw, (float)n->ch);
    if (n->anim.active && eq < 256) {
        ui_skin_expand_clip(r->gpu, n->x, n->y, n->cw, n->ch, eq);
        expandClip = 1;
    }
    /* the popup shadow goes on before the node's own clip push below: the halo
       extends past the node's own rect on every side, and that clip would cut
       it off */
    if (n->popup) {
        /* The docked popup's halo, clipped to the panel's own rect grown by the
           halo on the sides and below - the one shadow draw, parameterized by
           whether the surface hangs under a title. The clip rect is the shadow
           rect minus the band above the panel, so nothing is redrawn or
           re-measured: the steps are the steps, the clip only decides which of
           them may land on the title row. */
        int noTop = n->dockTop;
        if (noTop) {
            ng_gpu_clip_push(r->gpu);
            ng_gpu_clip_intersect(r->gpu, n->x - NG_POPUP_SHADOW_STEPS, n->y,
                                  n->cw + 2 * NG_POPUP_SHADOW_STEPS,
                                  n->ch + NG_POPUP_SHADOW_STEPS);
        }
        ui_skin_shadow(r->gpu, n->x, n->y, n->cw, n->ch, n->radius);
        if (noTop) ng_gpu_clip_pop(r->gpu);
    }
    int restoreClip = 0;
    if (n->clip) { ng_gpu_clip_push(r->gpu); ng_gpu_clip_intersect(r->gpu, n->x, n->y, n->cw, n->ch); restoreClip = 1; }
    /* the node's own rectangle is its own; the inner box below is what its children get */

    /* background: flat, vertical gradient, or rounded with a border. bgDown
       counts on its own: a node may wear no resting and no hover fill and keep
       only its press flash - the titlebar's window buttons do, their hover
       answer being a heavier glyph stroke, not a background. */
    int hasBg = n->bg.a != 0 || n->bgHover.a != 0 || n->bgDown.a != 0;
    if (hasBg) {
        ng_color c = n->bg;
        if (n->bgHover.a) c = vm_wash(c, n->bgHover, n->hoverT);
        if (n->bgDown.a) c = vm_wash(c, n->bgDown, n->downT);
        if (n->radius > 0) {
            /* popup surfaces (the menu-bar dropdowns, the tooltip) wear the
               frost fill and solid contour; every other rounded node stays
               plain. The frost rides the panel's own draw, under the node's
               content, which keeps every label crisp. */
            if (n->popup)
                ng_gpu_round_frost(r->gpu, (float)n->x, (float)n->y, (float)n->cw, (float)n->ch,
                                   (float)n->radius, c, c, n->border, (float)n->borderW);
            else
                ng_gpu_round(r->gpu, (float)n->x, (float)n->y, (float)n->cw, (float)n->ch,
                               (float)n->radius, c, c, n->border, (float)n->borderW);
        } else {
            ng_gpu_rect(r->gpu, (float)n->x, (float)n->y, (float)n->cw, (float)n->ch, c);
            if (n->borderW > 0 && n->border.a) {
                ng_gpu_rect(r->gpu, (float)n->x, (float)n->y, (float)n->cw, (float)n->borderW, n->border);
                ng_gpu_rect(r->gpu, (float)n->x, (float)(n->y + n->ch - n->borderW), (float)n->cw, (float)n->borderW, n->border);
                ng_gpu_rect(r->gpu, (float)n->x, (float)n->y, (float)n->borderW, (float)n->ch, n->border);
                ng_gpu_rect(r->gpu, (float)(n->x + n->cw - n->borderW), (float)n->y, (float)n->borderW, (float)n->ch, n->border);
            }
        }
    }

    /* icon + label. Measured together, because the icon has to sit next to its
       text: an icon-only node centres the sprite in the padded box (a toolbar
       button whose icon hugs its left edge looks broken), a right- or
       centre-aligned node puts the sprite immediately left of the text, and a
       left-aligned node keeps the classic icon-then-text flow. */
    const char* txt = ui_vm_text(n);
    /* The sprite the node draws this frame: its hover variant while the pointer
       is on it, when the node carries one. The swap is instant with VM_HOVER,
       not a cross-fade - two raster cells cannot cross-fade without
       double-drawing their ink, and a stroke-weight change reads as a change,
       not a blend. */
    int spr = n->sprite;
    if (n->spriteHover >= 0 && (n->state & VM_HOVER)) spr = n->spriteHover;
    int sz = (spr >= 0 && r->spr) ? (n->spriteSize ? n->spriteSize : NG_ICON_SIZE) : 0;
    int gap = sz ? n->iconTextGap : 0;
    int iconW = sz ? sz + gap : 0;
    int boxX = n->x + n->padL, boxW = ng_max(n->cw - n->padL - n->padR, 0);
    int innerH = ng_max(n->ch - n->padT - n->padB, 0);

    int tw = 0, tx = boxX + iconW, ty = n->y + n->padT, lh = 0;
    char fitted[NG_LABEL_MAX];
    const char* draw = NULL;
    if (txt[0] && r->text && n->em) {
        int avail = ng_max(boxW - iconW, 0);
        draw = txt;
        tw = ng_text_width(r->text, n->face, n->em, txt, 0);
        if (tw > avail) {
            vm_measure_ctx mc = { r->text, n->face, n->em };
            ng_fit_text(fitted, sizeof(fitted), txt, avail, vm_measure, &mc);
            draw = fitted;
            tw = ng_text_width(r->text, n->face, n->em, fitted, 0);
        }
        lh = ng_text_line_height(r->text, n->face, n->em);
        switch (n->align) {
            case VM_ALIGN_CENTER: tx = boxX + iconW + (avail - tw) / 2; break;
            case VM_ALIGN_RIGHT:  tx = n->x + n->cw - n->padR - tw; break;
            default: break;
        }
        switch (n->valign) {
            case VM_VALIGN_MID: ty = n->y + n->padT + (innerH - lh) / 2; break;
            case VM_VALIGN_BOT: ty = n->y + n->ch - n->padB - lh; break;
            default: break;
        }
    }

    if (sz) {
        int ix;
        if (!txt[0])                              ix = boxX + (boxW - sz) / 2;
        else if (n->align != VM_ALIGN_LEFT)       ix = ng_max(tx - iconW, boxX);
        else                                      ix = boxX;
        int iy = n->y + n->padT + (ng_max(innerH, sz) - sz) / 2;
        if (n->sprite2 >= 0 && r->spr)
            ng_sprites_draw(r->gpu, r->spr, n->sprite2, (float)ix, (float)iy, n->sprite2Col);
        ng_sprites_draw(r->gpu, r->spr, spr, (float)ix, (float)iy, n->fg);
    }

    if (draw)
        ng_text_draw(r->gpu, r->text, n->face, n->em, (float)tx, (float)ty, draw, n->fg, 0);

    if (n->onDraw) n->onDraw(n, r->app);

    /* A clipping node's children are clipped to where the children are *placed*, not
       to the node's bare box: a row that keeps an arrow's width at each end would
       otherwise let a half-scrolled tab paint over the arrow it is sliding under,
       which is an affordance that vanishes exactly when it is needed. */
    int innerClip = 0;
    if (n->clip && n->nchild) {
        ng_gpu_clip_push(r->gpu);
        ng_gpu_clip_intersect(r->gpu,
                                n->x + n->padL, n->y + n->padT,
                                ng_max(n->cw - n->padL - n->padR, 0),
                                ng_max(n->ch - n->padT - n->padB, 0));
        innerClip = 1;
    }
    for (int i = 0; i < n->nchild; i++) ui_vm_paint(r, n->child[i], nowMs);
    if (innerClip) ng_gpu_clip_pop(r->gpu);
    if (restoreClip) ng_gpu_clip_pop(r->gpu);
    if (expandClip) ng_gpu_clip_pop(r->gpu);
}

void ui_vm_draw(ui_vmroot* r, double nowMs) {
    ng_gpu_reset_clip(r->gpu);
    ui_vm_paint(r, r->root, nowMs);
    ng_gpu_flush(r->gpu);
}

#endif /* UI_VIEWMODEL_IMPL_DONE */
#endif /* UI_VIEWMODEL_IMPL */

#endif /* UI_VIEWMODEL_H */
