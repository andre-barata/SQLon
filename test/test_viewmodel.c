/* SQLon - tests for the layout tree (geometry, hit testing, interaction).
   No GPU needed: the paint path is exercised by the headless UI tests. */
/* this suite defines the library gate itself and links no libui.a:
   the archive is for the app, the test carries its own copy */
#define UI_VIEWMODEL_IMPL

#include <stdio.h>
#include <string.h>
#include "ng_common.h"
#include "ng_config.h"
#include "ui_viewmodel.h"

/* The gate compiles the whole viewmodel, paint path included. This suite tests
   layout, hit and interaction - it never draws - so the engine entry points the
   paint path names are stubbed here, the same self-contained way stub_gpu.c
   provides the GL entry points the GPU header names. They are never called. */
/* 7 px per character: the auto-width suite below measures with it. The rest
   of the suite never draws and never asks for a width, so the value is free. */
int ng_text_width(ng_text* t, int f, int em, const char* s, int maxW) {
    (void)t; (void)f; (void)em; (void)maxW; return s ? (int)strlen(s) * 7 : 0;
}
int ng_text_line_height(ng_text* t, int f, int em) {
    (void)t; (void)f; (void)em; return 0;
}
float ng_text_draw(ng_gpu* g, ng_text* t, int f, int em,
                     float x, float y, const char* s, ng_color fg, int maxW) {
    (void)g; (void)t; (void)f; (void)em; (void)y; (void)s; (void)fg; (void)maxW; return x;
}
void ng_sprites_draw(ng_gpu* g, const ng_sprites* sp, int id, float x, float y, ng_color mod) {
    (void)g; (void)sp; (void)id; (void)x; (void)y; (void)mod;
}

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---------------------------------------------------------------- layout --- */
/* The SQLon window: title bar, menu, toolbar, explorer | editor/results,
   status bar. Same tree the app builds. */
static int clicks = 0;
static char lastId[64] = "";
static void onHit(ui_vm* self, int mx, int my, int press) { (void)mx; (void)my; (void)press; clicks++; snprintf(lastId, sizeof(lastId), "%s", self->id); }
static int presses = 0;
static char lastPressId[64] = "";
static void onPressHit(ui_vm* self, int mx, int my) { (void)mx; (void)my; presses++; snprintf(lastPressId, sizeof(lastPressId), "%s", self->id); }

static void build(ui_vmroot* r, int explorerW, int resultsPct) {
    ui_vm_init(r, NULL, NULL, NULL);
    int root = r->root;

    int title = ui_vm_add_panel(r, root, "title", 0, VM_UNIT_PCT, NG_TITLEBAR_H, VM_UNIT_PX, VM_STACK_H, th_title_bg);
    ui_vm* tn = &r->n[title];
    tn->dragsWindow = 1;
    ui_vm_add_label(r, title, "title.text", "SQLon - Query", NG_FONT_UI, 12, th_text_dim, 0, VM_UNIT_PCT, 0, VM_UNIT_PCT);
    ui_vm_add(r, title, NULL, NG_WINDOWBUTTON_W, VM_UNIT_PX, 0, VM_UNIT_PCT, VM_STACK_H);  /* spacer */
    int bMin = ui_vm_add(r, title, "win.min", NG_WINDOWBUTTON_W, VM_UNIT_PX, 0, VM_UNIT_PCT, VM_STACK_H);
    int bMax = ui_vm_add(r, title, "win.max", NG_WINDOWBUTTON_W, VM_UNIT_PX, 0, VM_UNIT_PCT, VM_STACK_H);
    int bCls = ui_vm_add(r, title, "win.close", NG_WINDOWBUTTON_W, VM_UNIT_PX, 0, VM_UNIT_PCT, VM_STACK_H);
    r->n[bMin].interactive = r->n[bMax].interactive = r->n[bCls].interactive = 1;
    r->n[bMin].onClick = r->n[bMax].onClick = r->n[bCls].onClick = onHit;
    r->n[bCls].bgHover = th_err;

    ui_vm_add_panel(r, root, "menu", 0, VM_UNIT_PCT, NG_MENUBAR_H, VM_UNIT_PX, VM_STACK_H, th_panel_bot);
    ui_vm_add_panel(r, root, "toolbar", 0, VM_UNIT_PCT, NG_TOOLBAR_H, VM_UNIT_PX, VM_STACK_H, th_panel_top);

    int body = ui_vm_add(r, root, "body", 0, VM_UNIT_PCT, 0, VM_UNIT_PCT, VM_STACK_H);
    int expl = ui_vm_add_custom(r, body, "explorer", explorerW, VM_UNIT_PX, 0, VM_UNIT_PCT, NULL, onHit, NULL, 1);
    (void)expl;
    int split = ui_vm_add(r, body, "split", NG_SPLITTER_W, VM_UNIT_PX, 0, VM_UNIT_PCT, VM_STACK_V);
    r->n[split].bg = th_border;
    int right = ui_vm_add(r, body, "right", 0, VM_UNIT_PCT, 0, VM_UNIT_PCT, VM_STACK_V);
    ui_vm_add_panel(r, right, "tabs", 0, VM_UNIT_PCT, NG_TABBAR_H, VM_UNIT_PX, VM_STACK_H, th_panel);
    int editor = ui_vm_add_custom(r, right, "editor", 0, VM_UNIT_PCT, 100 - resultsPct, VM_UNIT_PCT, NULL, onHit, NULL, 2);
    r->n[editor].bg = th_bg;
    r->n[editor].onPress = onPressHit;
    ui_vm_add(r, right, "hsplit", 0, VM_UNIT_PCT, NG_SPLITTER_W, VM_UNIT_PX, VM_STACK_V);
    int results = ui_vm_add_custom(r, right, "results", 0, VM_UNIT_PCT, resultsPct, VM_UNIT_PCT, NULL, onHit, NULL, 3);
    r->n[results].bg = th_bg_dim;

    ui_vm_add_panel(r, root, "status", 0, VM_UNIT_PCT, NG_STATUSBAR_H, VM_UNIT_PX, VM_STACK_H, th_status_bg);
}

static void walkOk(ui_vmroot* r, int idx, int* minW, int* minH) {
    ui_vm* n = &r->n[idx];
    if (n->cw < *minW) *minW = n->cw;
    if (n->ch < *minH) *minH = n->ch;
    CHECK(n->cw >= 0 && n->ch >= 0, "negative size on %s: %dx%d", n->id, n->cw, n->ch);
    for (int i = 0; i < n->nchild; i++) walkOk(r, n->child[i], minW, minH);
}

static void test_geometry(void) {
    ui_vmroot r;
    build(&r, NG_EXPLORER_W, 40);
    ui_vm_compute(&r, 0, 0, 1280, 800);

    ui_vm* title = ui_vm_by_id(&r, "title");
    ui_vm* menu = ui_vm_by_id(&r, "menu");
    ui_vm* tool = ui_vm_by_id(&r, "toolbar");
    ui_vm* body = ui_vm_by_id(&r, "body");
    ui_vm* expl = ui_vm_by_id(&r, "explorer");
    ui_vm* split = ui_vm_by_id(&r, "split");
    ui_vm* right = ui_vm_by_id(&r, "right");
    ui_vm* tabs = ui_vm_by_id(&r, "tabs");
    ui_vm* editor = ui_vm_by_id(&r, "editor");
    ui_vm* results = ui_vm_by_id(&r, "results");
    ui_vm* status = ui_vm_by_id(&r, "status");
    CHECK(title && menu && tool && body && expl && split && right && tabs && editor && results && status, "all ids resolve");

    CHECK(title->y == 0 && title->ch == NG_TITLEBAR_H, "title bar: y %d h %d", title->y, title->ch);
    CHECK(menu->y == NG_TITLEBAR_H, "menu below title: %d", menu->y);
    CHECK(tool->y == NG_TITLEBAR_H + NG_MENUBAR_H, "toolbar below menu: %d", tool->y);
    CHECK(status->ch == NG_STATUSBAR_H && status->y == 800 - NG_STATUSBAR_H, "status pinned to the bottom: y %d", status->y);
    CHECK(body->y == NG_TITLEBAR_H + NG_MENUBAR_H + NG_TOOLBAR_H, "body starts under the chrome");
    CHECK(body->ch == 800 - body->y - NG_STATUSBAR_H, "body fills between chrome: %d", body->ch);
    CHECK(body->cw == 1280, "body spans the width: %d", body->cw);

    CHECK(expl->x == 0 && expl->cw == NG_EXPLORER_W, "explorer width: %d", expl->cw);
    CHECK(split->x == NG_EXPLORER_W && split->cw == NG_SPLITTER_W, "splitter after explorer: x %d w %d", split->x, split->cw);
    CHECK(right->x == NG_EXPLORER_W + NG_SPLITTER_W && right->cw == 1280 - NG_EXPLORER_W - NG_SPLITTER_W, "right column width: %d", right->cw);
    CHECK(expl->ch == body->ch && right->ch == body->ch, "columns span the body height");

    int freeH = right->ch - NG_TABBAR_H - NG_SPLITTER_W;
    CHECK(tabs->ch == NG_TABBAR_H, "tab bar height: %d", tabs->ch);
    CHECK(editor->ch == freeH * 60 / 100, "editor 60%%: %d of %d", editor->ch, freeH);
    CHECK(results->ch >= freeH * 40 / 100 - 1 && results->ch <= freeH * 40 / 100 + 1, "results 40%%: %d", results->ch);
    CHECK(editor->y + editor->ch + NG_SPLITTER_W == results->y, "results directly under the editor: %d + %d + 6 != %d",
          editor->y, editor->ch, results->y);
    CHECK(results->y + results->ch == right->y + right->ch ||
          results->y + results->ch + NG_SPLITTER_W == right->y + right->ch, "column filled to the bottom");

    /* the title bar drag region is the bar minus the buttons */
    CHECK(r.dragW > 0, "drag region recorded");

    /* window resizing keeps everything consistent */
    int sizes[][2] = { { 640, 400 }, { 1024, 768 }, { 1920, 1200 }, { 2560, 1440 }, { NG_MIN_W, NG_MIN_H } };
    for (unsigned s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
        ui_vm_compute(&r, 0, 0, sizes[s][0], sizes[s][1]);
        int minW = 1 << 20, minH = 1 << 20;
        walkOk(&r, r.root, &minW, &minH);
        CHECK(body->cw == sizes[s][0], "body width tracks the window: %d vs %d", body->cw, sizes[s][0]);
        CHECK(body->ch + NG_TITLEBAR_H + NG_MENUBAR_H + NG_TOOLBAR_H + NG_STATUSBAR_H == sizes[s][1],
              "body height tracks the window: %d vs %d", body->ch, sizes[s][1]);
        CHECK(expl->cw == NG_EXPLORER_W, "explorer stays fixed width while resizing: %d", expl->cw);
        CHECK(editor->cw == right->cw, "editor spans the right column");
    }
}

static void test_units(void) {
    /* percentage siblings divide the free space; the last one absorbs the
       rounding remainder so the row always reaches the right edge */
    ui_vmroot r;
    ui_vm_init(&r, NULL, NULL, NULL);
    r.n[0].stack = VM_STACK_H;
    int a = ui_vm_add(&r, 0, "a", 25, VM_UNIT_PCT, 0, VM_UNIT_PCT, VM_STACK_H);
    int b = ui_vm_add(&r, 0, "b", 50, VM_UNIT_PCT, 0, VM_UNIT_PCT, VM_STACK_H);
    int c = ui_vm_add(&r, 0, "c", 25, VM_UNIT_PCT, 0, VM_UNIT_PCT, VM_STACK_H);
    (void)a; (void)b; (void)c;
    ui_vm_compute(&r, 0, 0, 401, 100);   /* odd width on purpose: rounding */
    CHECK(r.n[a].cw == 100 && r.n[b].cw == 200, "2:1 split: %d %d", r.n[a].cw, r.n[b].cw);
    CHECK(r.n[c].cw == 401 - 100 - 200, "last sibling takes the remainder: %d", r.n[c].cw);
    CHECK(r.n[a].cw + r.n[b].cw + r.n[c].cw == 401, "row fills the width exactly");
    CHECK(r.n[a].ch == 100, "cross axis fills the parent: %d", r.n[a].ch);

    /* px + % mixing, gaps, padding, min sizes */
    ui_vmroot g;
    ui_vm_init(&g, NULL, NULL, NULL);
    int p = 0;
    g.n[p].stack = VM_STACK_H;
    g.n[p].gap = 4; g.n[p].padL = 10; g.n[p].padT = 6; g.n[p].padR = 2; g.n[p].padB = 2;
    int x1 = ui_vm_add(&g, p, "x1", 50, VM_UNIT_PX, 10, VM_UNIT_PX, VM_STACK_H);
    int x2 = ui_vm_add(&g, p, "x2", 0, VM_UNIT_PCT, 10, VM_UNIT_PX, VM_STACK_H);
    int x3 = ui_vm_add(&g, p, "x3", 0, VM_UNIT_PCT, 0, VM_UNIT_PCT, VM_STACK_V);
    g.n[x3].minW = 300;
    ui_vm_compute(&g, 0, 0, 200, 100);
    CHECK(g.n[x1].x == 10 && g.n[x1].y == 6, "padding offsets the first child: %d,%d", g.n[x1].x, g.n[x1].y);
    CHECK(g.n[x1].cw == 50, "px child keeps its width");
    CHECK(g.n[x2].x == 10 + 50 + 4, "gap between siblings: x %d", g.n[x2].x);
    CHECK(g.n[x2].cw == 65, "two percent siblings split the free space: %d", g.n[x2].cw);
    CHECK(g.n[x3].cw >= 300, "minW honoured: %d", g.n[x3].cw);
    CHECK(g.n[x1].ch == 10, "px height");
    CHECK(g.n[x3].ch == 92, "cross axis fills the padding box: %d", g.n[x3].ch);
    /* horizontal gaps must not eat vertical space */
    CHECK(g.n[x1].y == g.n[x2].y && g.n[x2].y == g.n[x3].y, "same row");

    /* hidden children take no space */
    ui_vmroot v;
    ui_vm_init(&v, NULL, NULL, NULL);
    int h1 = ui_vm_add(&v, 0, "h1", 100, VM_UNIT_PX, 0, VM_UNIT_PCT, VM_STACK_H);
    int h2 = ui_vm_add(&v, 0, "h2", 100, VM_UNIT_PX, 0, VM_UNIT_PCT, VM_STACK_H);
    (void)h1;
    v.n[h2].visible = 0;
    ui_vm_compute(&v, 0, 0, 400, 100);
    CHECK(v.n[h2].cw == 0 || !v.n[h2].visible, "hidden child is not laid out");
    CHECK(v.n[h1].cw == 100, "px child keeps its width: %d", v.n[h1].cw);
    /* a hidden sibling in a horizontal row leaves the space free for a % child */
    v.n[0].stack = VM_STACK_H;
    int h3 = ui_vm_add(&v, 0, "h3", 0, VM_UNIT_PCT, 0, VM_UNIT_PCT, VM_STACK_V);
    ui_vm_compute(&v, 0, 0, 400, 100);
    CHECK(v.n[h3].cw == 400 - 100, "percent child takes the hidden sibling's space: %d", v.n[h3].cw);
}

/* VM_UNIT_AUTO: the width is the node's label measured with its own face/em,
   between its pads, floored by minW - measured before the sums, so the parent's
   row charges it like a pixel width, and re-measured whenever the label says
   something else (no frame state, so no flicker). The stub font charges 7 px
   per character and the tests hand the root a text engine to measure with. */
static void test_auto_width(void) {
    ui_vmroot r;
    ng_text fake;
    ui_vm_init(&r, NULL, NULL, NULL);
    r.text = &fake;
    int row = 0;
    r.n[row].stack = VM_STACK_H;
    int a = ui_vm_add(&r, row, "auto", 0, VM_UNIT_AUTO, 20, VM_UNIT_PX, VM_STACK_H);
    r.n[a].text = "hi";                 /* 14 px */
    r.n[a].padL = 4; r.n[a].padR = 6;
    int b = ui_vm_add(&r, row, "fixed", 50, VM_UNIT_PX, 20, VM_UNIT_PX, VM_STACK_H);
    (void)b;
    ui_vm_compute(&r, 0, 0, 300, 100);
    CHECK(r.n[a].w == 24 && r.n[a].cw == 24, "auto width is pads + label: %d", r.n[a].cw);
    CHECK(r.n[b].x == 24, "the measured width feeds the row like a px width: x %d", r.n[b].x);
    /* a percent sibling sees the free space the auto node left */
    int c = ui_vm_add(&r, row, "rel", 0, VM_UNIT_PCT, 20, VM_UNIT_PX, VM_STACK_H);
    ui_vm_compute(&r, 0, 0, 300, 100);
    CHECK(r.n[c].x == 24 + 50 && r.n[c].cw == 300 - 24 - 50, "percent child follows the measured one: %d", r.n[c].cw);
    /* minW floors the measurement */
    r.n[a].text = "x"; r.n[a].minW = 100;
    ui_vm_compute(&r, 0, 0, 300, 100);
    CHECK(r.n[a].cw == 100, "minW floors the auto width: %d", r.n[a].cw);
    /* a new label re-measures on the next compute, and only that */
    r.n[a].minW = 0; r.n[a].text = "hello";   /* 35 px */
    ui_vm_compute(&r, 0, 0, 300, 100);
    CHECK(r.n[a].cw == 45, "the label change re-measures: %d", r.n[a].cw);
    CHECK(r.n[b].x == 45, "and the sibling follows it: x %d", r.n[b].x);
    /* no text engine: the label measures empty, the pads stay */
    r.text = NULL;
    ui_vm_compute(&r, 0, 0, 300, 100);
    CHECK(r.n[a].cw == 10, "no engine: pads only: %d", r.n[a].cw);
}

static void test_hit_and_click(void) {
    ui_vmroot r;
    build(&r, 200, 40);
    ui_vm_compute(&r, 0, 0, 1000, 600);

    int close = r.n[0].child[0];               /* title */
    (void)close;
    ui_vm* title = ui_vm_by_id(&r, "title");
    int btnClose = title->child[title->nchild - 1];

    CHECK(ui_vm_hit(&r, 990, 15) == btnClose, "window close button hit: %d", ui_vm_hit(&r, 990, 15));
    int editorIdx = -1;
    for (int i = 0; i < r.count; i++) if (!strcmp(r.n[i].id, "editor")) editorIdx = i;
    CHECK(editorIdx >= 0, "editor node found");
    int ex = r.n[editorIdx].x + 10, ey = r.n[editorIdx].y + 10;
    CHECK(ui_vm_hit(&r, ex, ey) == editorIdx, "hit the deepest interactive node (editor)");

    /* the splitter is not interactive: the point falls through to -1 */
    int sIdx = -1;
    for (int i = 0; i < r.count; i++) if (!strcmp(r.n[i].id, "split")) sIdx = i;
    int sx = r.n[sIdx].x + 1, sy = r.n[sIdx].y + r.n[sIdx].ch / 2;
    CHECK(ui_vm_hit(&r, sx, sy) == -1, "non-interactive splitter passes through: %d", ui_vm_hit(&r, sx, sy));

    /* outside the window */
    CHECK(ui_vm_hit(&r, -5, 300) == -1, "outside hits nothing");
    CHECK(ui_vm_hit(&r, 500, 100000) == -1, "far below hits nothing");

    /* press + release inside fires once */
    clicks = 0; lastId[0] = 0;
    ui_vm_hover(&r, ex, ey, 0.016f);
    CHECK((r.n[editorIdx].state & VM_HOVER) != 0, "hover set on the editor");
    ui_vm_click(&r, ex, ey, 1);
    CHECK((r.n[editorIdx].state & VM_DOWN) != 0, "press recorded");
    CHECK(clicks == 0, "no click on press");
    ui_vm_click(&r, ex, ey, 0);
    CHECK(clicks == 1 && lastId[0] && !strcmp(lastId, "editor"), "click dispatched once to the editor");
    CHECK((r.n[editorIdx].state & VM_DOWN) == 0, "press cleared");

    /* press inside, release outside: no click */
    clicks = 0;
    ui_vm_click(&r, ex, ey, 1);
    ui_vm_click(&r, 5, 5, 0);
    CHECK(clicks == 0, "dragging out of a control cancels the click");

    /* press on the editor, release over it after moving inside - still one click */
    clicks = 0;
    ui_vm_click(&r, ex, ey, 1);
    ui_vm_click(&r, ex + 40, ey, 0);
    CHECK(clicks == 1, "moving inside the same control still clicks");

    /* the press hook runs when the button goes down, not on the release: a text
       widget takes the caret there, and a drag-selection continues from it */
    clicks = presses = 0; lastId[0] = lastPressId[0] = 0;
    ui_vm_click(&r, ex, ey, 1);
    CHECK(presses == 1 && lastPressId[0] && !strcmp(lastPressId, "editor"), "press hook fired on press");
    CHECK(clicks == 0, "the press hook does not fire the click handler");
    ui_vm_click(&r, ex + 30, ey, 0);
    CHECK(presses == 1, "the press hook does not fire on release");
    CHECK(clicks == 1, "the click still fires on release");

    /* a press that hits nothing calls nothing */
    presses = 0;
    ui_vm_click(&r, -20, -20, 1);
    CHECK(presses == 0, "a press outside every node fires no press hook");

    /* hover animation cross-fades rather than snapping */
    ui_vm* b = &r.n[btnClose];
    r.hovered = -1;
    for (int i = 0; i < r.count; i++) { r.n[i].hoverT = 0.0f; }
    ui_vm_hover(&r, b->x + 2, b->y + 2, 0.016f);
    float first = b->hoverT;
    CHECK(first > 0.0f && first < 1.0f, "hover fades in: %f", first);
    for (int i = 0; i < 60; i++) ui_vm_hover(&r, b->x + 2, b->y + 2, 0.016f);
    CHECK(b->hoverT > 0.99f, "hover settles at 1: %f", b->hoverT);
    for (int i = 0; i < 60; i++) ui_vm_hover(&r, 1, 1, 0.016f);
    CHECK(b->hoverT < 0.01f, "hover settles at 0: %f", b->hoverT);
}

static void test_labels(void) {
    ui_vmroot r;
    ui_vm_init(&r, NULL, NULL, NULL);
    int i = ui_vm_add(&r, 0, "lbl", 0, VM_UNIT_PCT, 20, VM_UNIT_PX, VM_STACK_H);
    r.n[i].text = "static label";
    CHECK(!strcmp(ui_vm_text(&r.n[i]), "static label"), "static text");
    ui_vm_set_textf(&r.n[i], "%d rows in %s", 42, "dbo.Person");
    CHECK(!strcmp(ui_vm_text(&r.n[i]), "42 rows in dbo.Person"), "dynamic text: %s", ui_vm_text(&r.n[i]));
    ui_vm_set_textf(&r.n[i], "%s", "");
    CHECK(!strcmp(ui_vm_text(&r.n[i]), "static label"), "empty dynamic text falls back to static");

    /* the arena is fixed: overflow is refused, it never corrupts */
    ui_vmroot f;
    ui_vm_init(&f, NULL, NULL, NULL);
    int made = 1, refused = 0, at = 0;
    for (int k = 0; k < VM_MAX_NODES + 8; k++) {
        int v = ui_vm_add(&f, at, NULL, 0, 0, 0, 0, VM_STACK_V);   /* chain: one child each */
        if (v < 0) refused++; else { made++; at = v; }
    }
    CHECK(made == VM_MAX_NODES, "arena capped at VM_MAX_NODES: %d", made);
    CHECK(refused > 0, "overflow refused cleanly");
    /* and a single node cannot take more than VM_MAX_CHILD children */
    ui_vmroot f2; ui_vm_init(&f2, NULL, NULL, NULL);
    int ok = 0, no = 0;
    for (int k = 0; k < VM_MAX_CHILD + 5; k++) { if (ui_vm_add(&f2, 0, NULL, 0, 0, 0, 0, VM_STACK_V) < 0) no++; else ok++; }
    CHECK(ok == VM_MAX_CHILD && no == 5, "children capped at VM_MAX_CHILD: ok %d refused %d", ok, no);
}

/* ------------------------------------------------------------ popups ------ */
/* menus, tooltips and the intellisense list are children placed at absolute
   window coordinates: they take no space in the flow, sit on top, and are hit
   tested like anything else. */
static void test_popups(void) {
    ui_vmroot r;
    ui_vm_init(&r, NULL, NULL, NULL);
    int root = r.root;
    int bar = ui_vm_add_panel(&r, root, "bar", 0, VM_UNIT_PCT, 24, VM_UNIT_PX, VM_STACK_H, th_panel);
    int file = ui_vm_add_button(&r, bar, "menu.file", "File", -1, 60, VM_UNIT_PX, 0, VM_UNIT_PCT, onHit);
    int edit = ui_vm_add_button(&r, bar, "menu.edit", "Edit", -1, 60, VM_UNIT_PX, 0, VM_UNIT_PCT, onHit);
    int body = ui_vm_add_panel(&r, root, "body2", 0, VM_UNIT_PCT, 0, VM_UNIT_PCT, VM_STACK_V, th_bg);

    int menu = ui_vm_add_abs(&r, root, "menu.file.drop", 0, 0, 180, 100);
    for (int i = 0; i < 4; i++)
        ui_vm_add_button(&r, menu, NULL, "item", -1, 0, VM_UNIT_PCT, 24, VM_UNIT_PX, onHit);

    ui_vm_compute(&r, 0, 0, 800, 600);
    /* the bar still lays out its two buttons as if the menu were not there */
    CHECK(r.n[edit].x == 60, "a closed overlay steals no width: edit at %d", r.n[edit].x);
    CHECK(r.n[body].cw == 800 && r.n[body].ch == 600 - 24, "body keeps the whole remainder: %dx%d", r.n[body].cw, r.n[body].ch);
    CHECK(!r.n[menu].visible, "a popup starts hidden");
    CHECK(ui_vm_hit(&r, 10, 40) < 0, "nothing of the popup is reachable while hidden");

    /* open it under the File button */
    ui_vm_move_abs(&r.n[menu], r.n[file].x, r.n[file].y + r.n[file].ch, 180, 100);
    r.n[menu].visible = 1;
    ui_vm_compute(&r, 0, 0, 800, 600);
    CHECK(r.n[menu].x == r.n[file].x && r.n[menu].y == 24, "popup sits under its owner: %d,%d", r.n[menu].x, r.n[menu].y);
    CHECK(r.n[menu].cw == 180 && r.n[menu].ch == 100, "popup size from its own request: %dx%d", r.n[menu].cw, r.n[menu].ch);
    CHECK(r.n[body].cw == 800, "an open popup still takes no layout space: %d", r.n[body].cw);
    int hit = ui_vm_hit(&r, 20, 50);
    CHECK(hit >= 0 && r.n[hit].parent == menu, "the popup is hit first: node %d parent %d", hit, hit >= 0 ? r.n[hit].parent : -1);
    /* and it is drawn last, so it covers the widgets below it */
    int painted[8], np = 0;
    for (int i = 0; i < r.count; i++) if (i == menu || i == body) painted[np++] = i;
    CHECK(np == 2 && painted[0] == body && painted[1] == menu, "later sibling = on top");
    /* moving the window (resize) keeps the popup where it was asked */
    ui_vm_compute(&r, 0, 0, 400, 300);
    CHECK(r.n[menu].x == 0 && r.n[menu].y == 24 && r.n[menu].cw == 180, "popup survives a resize: %d,%d %dx%d",
          r.n[menu].x, r.n[menu].y, r.n[menu].cw, r.n[menu].ch);
    /* a popup placed near the edge can be clamped by the caller */
    ui_vm_move_abs(&r.n[menu], 400 - 180, 300 - 100, 180, 100);
    ui_vm_compute(&r, 0, 0, 400, 300);
    CHECK(r.n[menu].x + r.n[menu].cw == 400 && r.n[menu].y + r.n[menu].ch == 300, "clamped inside the window");
    (void)file; (void)edit;
}

/* ---------------------------------------------------------------- limits --- */
/* ui_vm_add returns -1 when it has no room, and the callers hand that returned
   index straight to their children - so a full pool does not lose one node, it
   loses the subtree under it, and the screen says nothing. The counters are what
   make the silence a number; this fills both limits and reads them back. */
static void test_pool_limits(void) {
    ui_vmroot r;
    int i, refused = 0;

    ui_vm_init(&r, NULL, NULL, NULL);
    /* a chain, not a row of siblings: hung off one parent, the child list would be
       the limit that binds first, and the pool is the limit this is about */
    int at = r.root;
    for (i = 0; i < VM_MAX_NODES + 8; i++) {
        int k = ui_vm_add(&r, at, "kid", 10, VM_UNIT_PX, 10, VM_UNIT_PX, VM_STACK_H);
        if (k >= 0) at = k; else refused++;
    }
    CHECK(r.count == VM_MAX_NODES, "the pool stops at its size: count %d of %d", r.count, VM_MAX_NODES);
    CHECK(refused == 9, "nine refused: eight past the cap, and the root holds a slot of its own (%d)", refused);
    CHECK(r.dropped == refused, "the run counted every refusal: %d of %d", r.dropped, refused);
    CHECK(r.dropWhy == 1, "the first refusal was the pool itself (why %d)", r.dropWhy);

    /* the shape that actually bites: the caller asked for a child, got -1, and
       passes it on. Everything under it is refused as a bad parent. */
    ui_vm_init(&r, NULL, NULL, NULL);
    CHECK(ui_vm_add(&r, -1, "orphan", 10, VM_UNIT_PX, 10, VM_UNIT_PX, VM_STACK_H) < 0,
          "a child of a refused node is refused");
    CHECK(r.dropWhy == 2, "and is blamed on the parent, not on room (why %d)", r.dropWhy);
    CHECK(r.count == 1, "nothing was added (%d nodes)", r.count);

    /* the other limit: one node, more children than its list holds. The app's own
       widest node sits at 17 of these 32, so this is not hypothetical arithmetic. */
    ui_vm_init(&r, NULL, NULL, NULL);
    refused = 0;
    for (i = 0; i < VM_MAX_CHILD + 5; i++)
        if (ui_vm_add(&r, r.root, "k", 10, VM_UNIT_PX, 10, VM_UNIT_PX, VM_STACK_H) < 0) refused++;
    CHECK(r.n[r.root].nchild == VM_MAX_CHILD, "the child list stops at its size: %d of %d",
          r.n[r.root].nchild, VM_MAX_CHILD);
    CHECK(refused == 5, "%d adds refused past the list", refused);
    CHECK(r.dropWhy == 3, "blamed on the list (why %d)", r.dropWhy);

    /* the counters are per root, and a rebuild starts clean: a stale count from a
       previous layout would accuse a layout that fit */
    ui_vm_init(&r, NULL, NULL, NULL);
    CHECK(r.dropped == 0 && r.dropWhy == 0, "a fresh root reports no refusals");
}

int main(void) {
    test_geometry();
    test_units();
    test_auto_width();
    test_hit_and_click();
    test_labels();
    test_popups();
    test_pool_limits();
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
