/*
SQLon - main_headless.c
Drives the real UI code (the same ui.h path the desktop build runs) from a text
script, renderer on an offscreen framebuffer, writing PNG screenshots and a
one-line pixel-hash fingerprint per shot - what the test scripts compare, so
layout/colour/font changes show up and the GUI is checkable and profileable
without a display.

Script commands (one per line, '#' starts a comment):
    size W H            resize the window
    move X Y            warp the mouse (generates a motion event)
    press | release     left button down / up
    click X Y           press and release at X,Y
    dbl                 double click at the current pointer
    wheel LINES COLS    scroll wheel (negative lines scroll down)
    key NAME [mods]     press a key; mods: ctrl shift alt
    keydown/keyup NAME  press a key and leave it down, or let it up: the window
                        system delivers a typed character as a second event between
                        the two, which is how Ctrl+0 is told apart from a 0
    char U+XXXX | 'c'   text input as a codepoint
    action NAME         run a command (EXECUTE, NEW_QUERY, OPEN, SAVE_AS, ...)
    text "..."          replace the current query text (\n works)
    frames N            run N update+draw cycles at a fixed step
    titlebar 0|1        show/hide the in-app window chrome
    connect sqlite FILE|tsql HOST DB USER PASS
    startup             apply the desktop launch rule (saved connections, or the form)
    dump                print the layout + caret + result geometry as JSON
    shot NAME           write OUT/NAME.png and print its pixel hash

Exit codes: 0 ok | 1 window/context | 2 graphics | 3 script error
*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#ifndef _WIN32
#include <sys/stat.h>     /* mkdir for the screenshot output directory */
#include <time.h>         /* CLOCK_MONOTONIC for the prof command */
#else
#include <direct.h>       /* _mkdir, for the screenshot output directory */
#endif

/* The window and its GL context exist for one reason: a framebuffer to render
   into. The D3D11 backend needs neither - it creates its own device and the
   session renders into an offscreen FBO (ng_fbo_create), so on SQLO_GPU_D3D11
   builds the harness runs with no window system at all: the same scripts, the
   same shots, through the backend the Windows desktop app actually uses. */
#ifndef SQLO_GPU_D3D11
#ifdef __APPLE__
/* macOS: RGFW picks its Cocoa backend by itself, and RGFW_OPENGL turns the
   native GL surface on (the com.apple.opengl bundle, loaded at run time).
   Apple's EGL has no on-screen window-surface support, so the EGL path
   below stays Linux's - the same platform selection main_desktop.c makes. */
#define RGFW_OPENGL
#else
#define RGFW_EGL
#include <EGL/egl.h>
#endif
#define RGFW_IMPLEMENTATION
#include "RGFW.h"
#endif

/* The engine (GL loader, GPU, text, resources, inflate) is not compiled
   into this TU: it is libengine.a, one translation unit (libs/engine/engine.c)
   that defines the UI_*_IMPL gates once. Only the host layer - which differs
   per build - is defined here. */
#define SQLO_HOST_IMPL
#include "host.h"
#include "ui.h"
/* The loader's prototypes only: ng_res.h carries the one implementation of
   stb_image (under NG_RES_IMPL, in libengine.a) and this translation unit does
   not define that gate, so the names expectpix decodes with are declared here
   without a second copy of the code. */
#include "stb/stb_image.h"

static sqlo_host H;
static sqlo_app  A;
static char      outDir[512] = ".";
static double    virtualMs = 0.0;
static char      clipBuf[64 * 1024];
/* The shell's dialog, stood in for. This build has no shell to ask, so the hook
   host.h offers is set at startup: sqlo_path_pick calls headless_pick instead,
   which records the question the UI asked and answers it with the name the
   script supplied with `pickanswer` - or, with no answer supplied, with the
   refusal this build's own picker gives (rc -1). The mode recorded is what
   `expectpick` reads: which of the four
   questions - save, open, database-open, database-save - the Browse button
   asked is the whole of what a screenshot cannot show. */
static int  pickAskMode = -1;               /* the mode of the last ask */
static char pickAnswer[NG_PATH_MAX];       /* the name the next ask is answered with */
static int  pickAnswerRc = -1;             /* 1 = answered with the name, -1 = no shell */

static int headless_pick(int mode, const char* title, const char* defPath, char* io, int n) {
    (void)title; (void)defPath;
    pickAskMode = mode;
    if (io && n > 0) {
        io[0] = 0;
        if (pickAnswerRc == 1) snprintf(io, (size_t)n, "%s", pickAnswer);
    }
    return pickAnswerRc;
}

/* clipboard hooks: an in-memory buffer, so cut/copy/paste can be scripted */
char* sqlo_clip_paste(void) { return clipBuf[0] ? ng_strdup(clipBuf) : NULL; }
void sqlo_clip_copy(const char* text) { snprintf(clipBuf, sizeof(clipBuf), "%s", text); }

/* ------------------------------------------------------------- fingerprint - */
static unsigned long long hash_pixels(const unsigned char* buf, size_t n) {
    unsigned long long h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++) { h ^= buf[i]; h *= 1099511628211ULL; }
    return h;
}

static void mkdir_p(const char* path) {
    /* screenshots are useless if the --out directory does not exist yet */
    char buf[512];
    size_t i, len = strlen(path);
    if (len == 0 || len >= sizeof buf) return;
    memcpy(buf, path, len + 1);
    for (i = 1; i < len; i++) {
        if (buf[i] != '/' && buf[i] != '\\') continue;
        buf[i] = 0;
#ifdef _WIN32
        _mkdir(buf);
#else
        mkdir(buf, 0777);
#endif
        buf[i] = '/';
    }
#ifdef _WIN32
    _mkdir(buf);
#else
    mkdir(buf, 0777);
#endif
}

static void take_shot_ex(const char* name, int quiet) {
    char path[700];
    snprintf(path, sizeof(path), "%s/%s.png", outDir, name);
    mkdir_p(outDir);
    /* one read-back for the hash, then the same helper the desktop build uses
       to write the PNG */
    ng_gpu_flush(&H.gpu);
    size_t n = (size_t)H.pxW * (size_t)H.pxH * 4;
    unsigned char* buf = (unsigned char*)malloc(n);
    if (!buf) { printf("shot OOM\n"); return; }
    ng_gpu_readback(&H.gpu, H.pxW, H.pxH, buf);
    unsigned long long h = quiet ? 0 : hash_pixels(buf, n);
    free(buf);
    if (sqlo_host_shot(&H, path)) printf("SHOT FAILED %s\n", path);
    if (!quiet) printf("shot %-18s hash=%016llx  %dx%d\n", name, h, H.pxW, H.pxH);
}
static void take_shot(const char* name) { take_shot_ex(name, 0); }

/* ------------------------------------------------------------------ dump -- */
static void dump_node(ui_vm* n, int depth) {
    for (int i = 0; i < depth; i++) putchar(' ');
    printf("  node id=%s kind=%d [%d,%d %dx%d] t=%.2f d=%.2f",
           n->id, n->tagKind, n->x, n->y, n->cw, n->ch, n->hoverT, n->downT);
    if (n->text && n->text[0]) printf(" text=\"%s\"", n->text);
    if (n->sprite >= 0) printf(" spr=%d", n->sprite);
    putchar('\n');
    for (int i = 0; i < n->nchild; i++) dump_node(&A.vm.n[n->child[i]], depth + 2);
}
/* A script assertion. Screenshots prove pixels, not the state behind them - a
   keystroke in front of a dialog never reaching the editor, a tab count dropping
   only once the question was answered. A fact a script states is a fact that can
   regress. Each stat is one function below; the table is the name a script uses,
   and a name the table does not answer is a FAIL rather than a plausible zero. */
typedef long (*stat_fn)(ui_tab* t);
typedef struct { const char* name; stat_fn fn; } statent;

/* The box that currently has the keyboard: the dialog's focused box, or the find
   box when no dialog is open - NULL when nothing does. */
static ui_field* stat_focus(void) {
    if (A.modal.kind != MODAL_NONE && A.modal.foc >= 0) return &A.modal.f[A.modal.foc];
    if (A.findActive) return &A.findF;
    return NULL;
}

/* A stat that is one read: the expression is the whole documentation. `t` is the
   current tab, NULL when there is none, and each read says what that answers. */
#define STAT_READ(fn, expr) static long fn(ui_tab* t) { return (long)(expr); }

/* connections and tabs: how many are open, which one the editor is on, and which
   one the tab in front belongs to. The explorer lists them all, so "which one am I
   on" is a question with three answers now and the harness has to be able to ask. */
STAT_READ(st_tabs, A.nTab);
STAT_READ(st_nlive, A.nLive);
STAT_READ(st_connopen, ui_db(&A).connected);
STAT_READ(st_curconn, A.curLive);
STAT_READ(st_cur, A.cur);
static long st_tabconn(ui_tab* t) { return t ? t->live : -2; }

/* What the window has cost the batcher since startup: quads handed over, draw
   calls made, and state changes that cut a batch short. Counts, not milliseconds,
   so the same on every machine and build - pin-able when a frame time is not. */
STAT_READ(st_quads, H.gpu.cQuad);
STAT_READ(st_draws, H.gpu.cFlush);
STAT_READ(st_breaks, H.gpu.cStateBreak);
static long st_dirty(ui_tab* t) {
    long n = 0;
    for (int i = 0; i < A.nTab; i++) if (A.tab[i].modified) n++;
    return n;
}
STAT_READ(st_quit, A.quit);
STAT_READ(st_modal, A.modal.kind);
STAT_READ(st_modalsel, A.modal.sel);
STAT_READ(st_modaltab, A.modal.tab);
STAT_READ(st_modalfoc, A.modal.foc);

/* The box of text that currently has the keyboard: which one it is, what it holds,
   where the caret sits in it, and whether a selection is open. The value alone
   cannot show that an arrow moved anything, and the arrows are half of what a box
   is for. No box has the keyboard: -1, not a lie. */
static long st_focbox(ui_tab* t) {
    if (!stat_focus()) return -1;
    return (A.modal.kind != MODAL_NONE) ? A.modal.foc : -2;
}
static long st_foclen(ui_tab* t) {
    ui_field* f = stat_focus();
    return f ? (long)strlen(f->v) : -1;
}
static long st_foccaret(ui_tab* t) {
    ui_field* f = stat_focus();
    return f ? f->caret : -1;
}
static long st_focsel(ui_tab* t) {
    ui_field* f = stat_focus();
    return f ? f->a0 : -1;
}

/* How far the caret a click chose sits from the pointer's pixel, as the draw would
   put it - -1 when the pointer is not over a box at all. Click and draw are
   different code; this number says they agree. */
static long st_hitdev(ui_tab* t) {
    ui_field* f = stat_focus();
    if (!f || f->w <= 0 || !ui_field_hot(f, A.mx, A.my)) return -1;
    long d = A.mx - (ui_field_prefix_x(&A, f, f->caret) - f->view);
    return d < 0 ? -d : d;
}
/* With the caret at the end of what was typed - the state while typing - how far
   is the painted caret from the end of the text the painter drew? -1 means the
   caret is not at the end, where the distance is a question about scrolling. */
static long st_caretext(ui_tab* t) {
    ui_field* f = stat_focus();
    if (!f || f->w <= 0 || f->caretX < 0) return -1;
    if (f->caret != (int)strlen(f->v)) return -1;
    long d = f->caretX - (f->drawX + f->drawW);
    return d < 0 ? -d : d;
}

/* the path box: which question it is answering, what is in the field, and how many
   paths it is offering (a shot cannot show a path that is not there, so these are
   the numbers the session asserts on). */
STAT_READ(st_modalask, A.modal.ask);
/* The open context menu, as a kind and a count of the items that do something:
   the claim "not offered where it has nothing to do" is a claim about the count. */
STAT_READ(st_ctxKind, A.ctx.kind);
static long st_ctxitems(ui_tab* t) {
    int n = 0;
    for (int i = 0; i < A.ctx.n; i++) if (A.ctx.it[i].label[0]) n++;
    return n;
}
/* A name carried from the explorer to the query. `dropIn` answers "would letting
   go here put the name in the query", and -1 when nothing is in the air, so an
   idle pointer is told the question does not apply. `carryFits` is the chip's
   on-screen claim, from the drawn rectangle. */
STAT_READ(st_carryOn, (A.dragRow >= 0 && A.dragMoved == 1));
STAT_READ(st_carryKind, (A.dragRow >= 0 && A.dragMoved == 1) ? A.dragKind : -1);
STAT_READ(st_dropIn, (A.dragRow >= 0 && A.dragMoved == 1)
                     ? (ui_carry_target(&A, A.mx, A.my) ? 1 : 0) : -1);
STAT_READ(st_carryFits, !(A.dragRow >= 0 && A.dragMoved == 1) ||
                        (A.carryX >= 0 && A.carryY >= 0 &&
                         A.carryX + A.carryW <= A.w &&
                         A.carryY + A.carryH <= A.h));
STAT_READ(st_pathlen, (long)strlen(A.modal.f[F_FILE].v));
STAT_READ(st_pathsel, A.modal.selRec);
STAT_READ(st_recents, A.nRecent);
STAT_READ(st_recrows, A.modal.nRec);
STAT_READ(st_recy, (A.modal.nRec > 0) ? A.modal.recY[0] : -1);
STAT_READ(st_rech, A.modal.recH);
STAT_READ(st_pathhot, ui_path_hot(&A, A.mx, A.my));
/* how many connections are saved. Not asked of the dialog: the saved list is the
   explorer's, and the dialog is one way of adding to it. */
STAT_READ(st_conns, A.conns.n);
/* what the form is holding, so a saved connection can be followed from the row to
   the boxes it filled - and the password box, which a saved connection must leave
   empty because it never keeps one. */
STAT_READ(st_modaltype, A.modal.type);
STAT_READ(st_modalauth, A.modal.auth);
/* The level the form is asking for - not what the server agreed to, which is a
   different number and is read from the connection, not the dialog. */
STAT_READ(st_modalenc, A.modal.enc);
/* Which boxes the form is showing, as one number: bit F_FILE is the file box, bit
   F_SERVER the address, up to F_DB. A count cannot answer this - a form missing
   the port box and one missing the user box both show four. */
static long st_modalvis(ui_tab* t) {
    long bits = 0;
    for (int i = 0; i < A.modal.nVis; i++) bits |= 1L << A.modal.vis[i];
    return bits;
}
STAT_READ(st_portlen, (long)strlen(A.modal.f[F_PORT].v));
/* The address box by name, not by focus: a refused attempt has to leave what was
   typed where it was typed, and the focus may be in another box entirely. */
STAT_READ(st_addrlen, (long)strlen(A.modal.f[F_SERVER].v));
STAT_READ(st_passlen, (long)strlen(A.modal.f[F_PASS].v));
/* The password box's selection, the same question `replsel` asks of the replace
   box: an anchor at the caret is a place, not a selection. */
STAT_READ(st_passsel, ui_field_range(&A.modal.f[F_PASS], 0, 0));
/* The list on disk, read again from the beginning: what the app holds in memory is
   not what it wrote, and a name written cut in half is only visible by reading the
   bytes back. */
static long st_conndisk(ui_tab* t) {
    static dat_connl tmp;             /* a static: the connection list does not belong on the stack */
    static char ctext[NG_CONN_FILE_MAX];
    tmp.n = 0;
    /* the records the file holds, not the status of reading it: a file that parses
       but holds nothing is a list that comes back empty tomorrow */
    if (!A.connFile[0]) return -1;
    dat_conn_load(A.connFile, &tmp, ctext, (int)sizeof ctext, NULL, 0);
    return tmp.n;
}
/* A password that outlived the session would be here. The list has no field for
   one, so this is expected to stay zero - and a change that started writing one
   would be caught by this and by nothing else. */
static long st_diskpw(ui_tab* t) {
    static char pwbuf[NG_CONN_FILE_MAX];
    int used = 0;
    long n = 0;
    if (A.connFile[0] && !dat_file_read(A.connFile, pwbuf, (int)sizeof pwbuf, &used))
        for (char* q = pwbuf; (q = strstr(q, "password=")) != NULL; q++) n++;
    return n;
}
/* The three lines under the path box - label, rows, and the reason a refusal was
   printed - each a whole line tall, and the panel made room for all of them. lh2
   (the small font's line height) is recH - 4, how the layout gets the row pitch. */
STAT_READ(st_labclear, A.modal.nRec == 0 ||
                       A.modal.recLabY >= A.modal.f[F_FILE].y + A.modal.f[F_FILE].h);
STAT_READ(st_rowclear, A.modal.nRec == 0 ||
                       A.modal.recY[0] >= A.modal.recLabY + (A.modal.recH - 4));
STAT_READ(st_errclear, !A.modal.err[0] || !A.modal.nRec ||
                       A.modal.errY >= A.modal.recY[A.modal.nRec - 1] + A.modal.recH);
/* ...and the panel made room: the reason's line ends above the buttons, so a
   refusal cannot print over the dialog's way out. Line height comes from the font,
   not the row height: the connect form has the error line and no path rows. */
STAT_READ(st_btnclear, !A.modal.err[0] ||
                       A.modal.errY + ng_text_line_height(A.txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1)
                       <= A.modal.by);
/* Does the whole panel fit the window? A panel taller than the window has buttons
   below the bottom edge - a question with no way to answer it. */
STAT_READ(st_mfits, A.modal.kind == MODAL_NONE || A.modal.py + A.modal.ph <= A.h);
STAT_READ(st_errfits, !A.modal.err[0] ||
                      ng_text_advance(A.txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1, A.modal.err, 0)
                      <= A.modal.pw - 44);
/* Does the status bar's sentence fit its cell? The viewmodel fits labels by cutting
   them, mid-word with no sign anything is missing, so the width is a fact a script
   can hold the code to. */
static long st_stfits(ui_tab* t) {
    ui_vm* n = ui_vm_by_id(&A.vm, "st.left");
    return !A.status[0] || !n ||
           ng_text_advance(A.txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1, A.status, 0)
           <= n->cw - n->padL - n->padR;
}
STAT_READ(st_tabpath, (A.cur >= 0 && A.cur < A.nTab) ? (long)strlen(A.tab[A.cur].path) : -1);

/* The editor's text size and what it produced. lineH and charW are derived from
   em, so "the number changed but the layout did not" is visible here. */
STAT_READ(st_appfont, A.fontEm);
STAT_READ(st_edfont, t ? t->ed.em : -1);
/* Is the size the status line quotes one the mono face really draws? The text
   layer answers a request it cannot satisfy with the nearest size it has, so this
   says the number being read is the number being painted. */
STAT_READ(st_edbaked, t ? ng_text_has_size(A.txt, t->ed.face, t->ed.em) : 0);
STAT_READ(st_edlineh, t ? t->ed.lineH : -1);
STAT_READ(st_edcharw, t ? t->ed.charW : -1);
STAT_READ(st_edgutter, t ? t->ed.gutterW : -1);
STAT_READ(st_modalerr, A.modal.err[0] != 0);
STAT_READ(st_fieldlen, (A.modal.foc >= 0) ? (long)strlen(A.modal.f[A.modal.foc].v) : -1);
STAT_READ(st_fieldanchor, (A.modal.foc >= 0) ? A.modal.f[A.modal.foc].a0 : -1);
/* Is a box showing a selected run? The anchor alone is not the answer: an anchor at
   the caret is a place, not a selection. These say what a person sees. */
STAT_READ(st_findsel, ui_field_range(&A.findF, 0, 0));
STAT_READ(st_replsel, ui_field_range(&A.replF, 0, 0));
/* How many of a dialog's boxes show a selected run - not `modalsel`, which is which
   saved-connection row is highlighted. */
static long st_fieldsels(ui_tab* t) {
    long n = 0;
    for (int i = 0; i < UI_MODAL_MAXF; i++)
        if (ui_field_range(&A.modal.f[i], 0, 0)) n++;
    return n;
}
STAT_READ(st_fieldcaret, (A.modal.foc >= 0) ? A.modal.f[A.modal.foc].caret : -1);
STAT_READ(st_focus, A.focus);
/* Is the box's caret being drawn this frame? A screenshot catches one instant of a
   blink and cannot tell a caret that blinks from one that was simply away. */
STAT_READ(st_caretOn, ui_caret_on(&A));
/* The document's caret, asked the same way. Without this the harness could see the
   blink of every box on the window and not of the one in the editor. */
STAT_READ(st_edCaretOn, t ? sqlo_caret_on(A.nowMs, t->ed.caretHoldUntil, t->ed.caretSolid) : -1);
STAT_READ(st_findOn, A.findActive);
/* Is the search case-sensitive? The number is pinned to catch a control that
   shows a state nobody can change. */
STAT_READ(st_findCase, A.findCase);
STAT_READ(st_docLen, t ? (long)t->ed.doc.len : -1);
/* The caret as an offset, not a line and column: two positions share a line and
   column only by being the same position - so the byte is the claim. */
STAT_READ(st_caretByte, t ? (long)t->ed.doc.caret : -1);
STAT_READ(st_caret, t ? (long)t->ed.doc.caret : -1);
/* How many bytes the query holds. `expectdoc` says what it holds; this says whether
   anything at all happened, which is the assertion a refused drop needs. */
STAT_READ(st_doclen, (t && t->ed.doc.s) ? (long)t->ed.doc.len : 0);
STAT_READ(st_nMsg, t ? t->nMsg : -1);
STAT_READ(st_rows, t ? ui_set(t)->nrows : -1);
STAT_READ(st_sets, t ? t->nSet : -1);
STAT_READ(st_setshown, t ? t->setShown : -1);
/* Which row and column of the result grid the pointer last chose, and which of the
   two bottom panes is showing. Neither is visible in a hash on its own. */
STAT_READ(st_selRow, A.selRow);
STAT_READ(st_selCol, A.selCol);
STAT_READ(st_bottomTab, A.bottomTab);
/* How far a scroll bar's track stops short of its pane's bottom. Taken from the
   geometry painting computed, so it cannot be a second opinion that agrees by
   construction. */
static long st_hbargap(ui_tab* t) {
    ui_vm* g = ui_vm_by_id(&A.vm, "results");
    return g ? (long)(g->y + g->ch) - (long)(A.gridHBar.y + A.gridHBar.h) : -1;
}
static long st_vbargap(ui_tab* t) {
    ui_vm* g = ui_vm_by_id(&A.vm, "results");
    return g ? (long)(g->y + g->ch) - (long)(A.gridBar.y + A.gridBar.h) : -1;
}
/* Pixels of data a scroll bar's band covers: the track is translucent, so a row
   under it is dimmed with a thumb sliding through. Zero means the bar has a band
   of its own. The same question about the editor, read from the band the painter
   recorded and the band the bar recorded for itself. */
static long st_rowbaroverlap(ui_tab* t) {
    long over = A.gridHBar.on ? (long)(A.gridBodyY + A.gridBodyH) - (long)A.gridHBar.y : 0;
    return over > 0 ? over : 0;
}
static long st_edbaroverlap(ui_tab* t) {
    long over = A.edHBar.on ? (long)(A.edBodyY + A.edBodyH) - (long)A.edHBar.y : 0;
    return over > 0 ? over : 0;
}
STAT_READ(st_gsatmax, (A.gridScrollY >= A.gridMaxY) ? 1 : 0);
/* The two rows of tabs: how far they have been pushed, whether they need arrows,
   and where an arrow is so a script can press one. */
STAT_READ(st_tabOff, A.tabStrip.off);
STAT_READ(st_tabMax, A.tabStrip.max);
STAT_READ(st_tabOver, A.tabStrip.aw ? 1 : 0);
STAT_READ(st_setOff, A.setStrip.off);
STAT_READ(st_setMax, A.setStrip.max);
STAT_READ(st_setOver, A.setStrip.aw ? 1 : 0);
/* Is the tab that is current inside the row's view? The row is supposed to keep the
   thing you chose under your eye without being told to, and a picture of a strip
   cannot show that on its own. */
static long st_curin(ui_tab* t) {
    const ui_strip* sp = &A.tabStrip;
    long l = sp->x + sp->aw, r = sp->x + sp->view - sp->aw;
    long x0 = (long)A.cur * NG_TAB_W - sp->off + sp->x + sp->aw, x1 = x0 + NG_TAB_W;
    return (A.cur >= 0 && A.cur < A.nTab && x0 >= l && x1 <= r) ? 1 : 0;
}
static long st_setin(ui_tab* t) {
    const ui_strip* sp = &A.setStrip;
    char sid[VM_ID_MAX];
    snprintf(sid, sizeof sid, "settab.%d", t ? t->setShown : -1);
    ui_vm* n = ui_vm_by_id(&A.vm, sid);
    long l = sp->x + sp->aw, r = sp->x + sp->view - sp->aw;
    return (n && n->x >= l && n->x + n->cw <= r) ? 1 : 0;
}
/* "is the row scrolled as far as it goes?" - without pinning the pixel the row
   happens to stop at, which is a consequence of the window's width. */
STAT_READ(st_tabsatmax, (A.tabStrip.max > 0 && A.tabStrip.off == A.tabStrip.max) ? 1 : 0);
STAT_READ(st_setsatmax, (A.setStrip.max > 0 && A.setStrip.off == A.setStrip.max) ? 1 : 0);
STAT_READ(st_tabStep, A.tabStrip.step);
STAT_READ(st_setStep, A.setStrip.step);
STAT_READ(st_arrowL, A.tabStrip.aw ? A.tabStrip.x + A.tabStrip.aw / 2 : -1);
STAT_READ(st_arrowR, A.tabStrip.aw ? A.tabStrip.x + A.tabStrip.view - A.tabStrip.aw / 2 : -1);
STAT_READ(st_setarrowL, A.setStrip.aw ? A.setStrip.x + A.setStrip.aw / 2 : -1);
STAT_READ(st_setarrowR, A.setStrip.aw ? A.setStrip.x + A.setStrip.view - A.setStrip.aw / 2 : -1);
STAT_READ(st_errLine, t ? t->ed.errLine : -2);
STAT_READ(st_anchor, t ? (long)t->ed.doc.selAnchor : -1);
STAT_READ(st_selLen, t ? labs((long)t->ed.doc.caret - (long)t->ed.doc.selAnchor) : -1);
STAT_READ(st_scrollX, t ? t->ed.scrollX : -1);
STAT_READ(st_scrollY, t ? t->ed.scrollY : -1);
STAT_READ(st_gsx, A.gridScrollX);
STAT_READ(st_gsy, A.gridScrollY);
/* A bar that is not drawn cannot be grabbed, which is the difference between "the
   thumb does not drag" and "there is no thumb to drag". */
STAT_READ(st_edBar, A.edBar.on);
/* the profiling overlay: on or off. Pinned while off, which is the assertion that
   a screenshot run never turns it on. */
STAT_READ(st_hud, A.hudOn);
/* the seam overlay: whether it is on, and how many strips it drew last frame. The
   second is the assertion that the feature exists. */
STAT_READ(st_outline, H.gpu.outline);
STAT_READ(st_seams, H.gpu.cOutline);
/* pixel density, in hundredths, and the framebuffer the shot is taken from */
STAT_READ(st_scale, (long)(H.scale * 100.0f + 0.5f));
STAT_READ(st_fbw, H.pxW);
STAT_READ(st_fbh, H.pxH);
STAT_READ(st_edHBar, A.edHBar.on);
STAT_READ(st_gridBar, A.gridBar.on);
STAT_READ(st_gridHBar, A.gridHBar.on);
STAT_READ(st_msgBar, A.msgBar.on);
/* what the frame asked the window manager to draw under the pointer */
STAT_READ(st_cursor, A.cursor);
/* which menu bar item is showing, -1 when none is: a shot proves the menu is drawn,
   this proves the click reached the menu bar and opened that one */
STAT_READ(st_openMenu, A.openMenu);
/* which menu bar title is showing, counted the way the menu table counts them:
   `openMenu` names a node, which is stable only until the layout changes. */
STAT_READ(st_menuIdx, (A.openMenu >= 0) ? A.vm.n[A.openMenu].tagIdx : -1);
/* The node pool. The tree is built once at startup and every helper hands the
   returned index straight to its children - a full pool does not lose one node, it
   loses the subtree under it, silently. These turn the silence into numbers. */
STAT_READ(st_nodesUsed, A.vm.count);
STAT_READ(st_nodesCap, VM_MAX_NODES);
STAT_READ(st_nodesDropped, A.vm.dropped);
STAT_READ(st_nodesWhy, A.vm.dropWhy);
static long st_kidsmax(ui_tab* t) {
    int i = 0, m = 0;
    for (; i < A.vm.count; i++) if (A.vm.n[i].nchild > m) m = A.vm.n[i].nchild;
    return m;
}
STAT_READ(st_kidsCap, VM_MAX_CHILD);
/* The minimap: whether the strip was painted, how wide it is and how many bars it
   put on screen. The count is the one that catches a strip that draws one
   rectangle per document line. */
STAT_READ(st_mmOn, A.mmOn);
STAT_READ(st_mmW, A.mmOn ? (int)A.mmW : 0);
STAT_READ(st_mmRows, A.mmRows);
STAT_READ(st_brOn, A.modal.brOn);
STAT_READ(st_brSel, A.modal.selBr);
STAT_READ(st_formErr, A.modal.err[0] ? 1 : 0);
/* The file-mode selector of the SQLite half: whether the control is on screen
   (the form is open and showing the file half), and which half it is on -
   CONN_FMODE_NEW or CONN_FMODE_OPEN. The third is the mode of the last picker
   ask, -1 when the shell was never asked: the save/open question the Browse
   button put, which no screenshot shows. */
STAT_READ(st_fmodeOn, (A.modal.kind == MODAL_CONNECT && A.modal.type == CONN_T_SQLITE) ? 1 : 0);
STAT_READ(st_fmode, A.modal.fmode);
STAT_READ(st_pickmode, pickAskMode);
/* The rectangle a press under the pointer would produce, and whether it stays
   inside the box it belongs to: no screenshot count says that, so these numbers
   do. */
STAT_READ(st_mmPrevY, A.mmOn ? (int)A.mmPrevY : -1);
STAT_READ(st_mmPrevH, A.mmOn ? (int)A.mmPrevH : 0);
STAT_READ(st_mmPrevIn, !A.mmOn || A.mmPrevY < 0 ? 1
                       : ((A.mmPrevY >= A.mmY && A.mmPrevY + A.mmPrevH <= A.mmY + A.mmH) ? 1 : 0));
STAT_READ(st_mmX, A.mmOn ? (int)A.mmX : 0);
STAT_READ(st_mmY, A.mmOn ? (int)A.mmY : 0);
STAT_READ(st_mmH, A.mmOn ? (int)A.mmH : 0);
/* The editor's own text box, as it was last measured: the strip takes its width out
   of this, so the number is the proof that the picture sits beside the text. */
STAT_READ(st_edW, t ? t->ed.viewW : -1);
STAT_READ(st_edH, t ? t->ed.viewH : -1);
STAT_READ(st_menuOpen, A.openMenu >= 0);
/* Does every menu bar dropdown hold as many rows as its own definition lists? Add
   an item without updating the count and the item sat in the source, the shortcut
   table and the measured panel width - and nowhere on screen. */
static long st_menumatches(ui_tab* t) {
    int ok = 1;
    for (int m = 0; m < UI_N_MENUS; m++) {
        char id[64]; snprintf(id, sizeof id, "drop.%d", m);
        int d = -1;
        for (int i = 0; i < A.vm.count; i++) if (!strcmp(A.vm.n[i].id, id)) { d = i; break; }
        int rows = 0;
        for (int i = 0; i < A.vm.count; i++)
            if (d >= 0 && A.vm.n[i].parent == d && !strcmp(A.vm.n[i].id, "item")) rows++;
        int want = 0;
        for (int i = 0; i < ui_menus[m].n; i++) if (ui_menus[m].items[i].label[0]) want++;
        if (rows != want) {
            printf("menu %s lists %d items and draws %d rows\n", ui_menus[m].title, want, rows);
            ok = 0;
        }
    }
    return ok;
}
/* Does every menu label fit the column it is drawn in? The viewmodel fits labels by
   cutting them, mid-word: "Make Text Bigg..." reads as a name, not something
   missing. Panel width is measured from its items, so this stays true only if the
   measurement charges what the drawing spends - icon column included. */
static long st_menufits(ui_tab* t) {
    int ok = 1;
    for (int i = 0; i < A.vm.count; i++) {
        ui_vm* n = &A.vm.n[i];
        if (strcmp(n->id, "iname")) continue;
        const char* lab = ui_vm_text(n);
        if (!lab || !lab[0]) continue;
        if (n->cw <= 0) continue;   /* a menu that has never been shown has no geometry to hold */
        int sz = n->sprite >= 0 ? (n->spriteSize ? n->spriteSize : NG_ICON_SIZE) : 0;
        int avail = n->cw - n->padL - n->padR - (sz ? sz + n->iconTextGap : 0);
        int w = (int)ng_text_width(A.txt, n->face, n->em, lab, 0);
        if (w > avail) { printf("menu label \"%s\" is %d px in a %d px column\n", lab, w, avail); ok = 0; }
    }
    return ok;
}
/* A.colW[0] is the row-number gutter, A.colW[1] the first data column */
STAT_READ(st_gutterCol, A.colW[0]);
STAT_READ(st_firstCol, A.ncols > 0 ? A.colW[1] : -1);
STAT_READ(st_lastCol, A.ncols > 0 ? A.colW[A.ncols] : -1);
/* The facts the layout dump derives: naming them means both readers ask
   one question, and dialog geometry becomes script-assertable. -1 where there is no
   tab, or no dialog, to be about. */
STAT_READ(st_w, A.w);
STAT_READ(st_h, A.h);
STAT_READ(st_explorerW, A.explorerW);
STAT_READ(st_resultsH, A.resultsH);
STAT_READ(st_lineH, t ? t->ed.lineH : -1);
STAT_READ(st_lines, t ? t->ed.nLines : -1);
STAT_READ(st_visRows, t ? t->ed.nVis : -1);
static long st_caretline(ui_tab* t) {
    int cl = 0, cc = 0;
    if (!t) return -1;
    sqlo_ed_pos(&t->ed, (int)t->ed.doc.caret, &cl, &cc);
    return cl;
}
static long st_caretcol(ui_tab* t) {
    int cl = 0, cc = 0;
    if (!t) return -1;
    sqlo_ed_pos(&t->ed, (int)t->ed.doc.caret, &cl, &cc);
    return cc;
}
STAT_READ(st_gutterW, t ? t->ed.gutterW : -1);
STAT_READ(st_nRows, t ? ui_set(t)->nrows : -1);
STAT_READ(st_nCols, t ? ui_set(t)->ncols : -1);
/* How big the answer is, as opposed to how much of it is in this process. */
STAT_READ(st_rowsTotal, t ? ui_set(t)->pageTotal : -2);
STAT_READ(st_pageFirst, t ? ui_set(t)->pageFirst : -2);
STAT_READ(st_anchorByte, t ? (long)t->ed.doc.selAnchor : -1);
STAT_READ(st_treeRows, A.nRow);
/* the row the explorer marks: -1 when no row is marked, which is the state a
   fresh launch and a disconnect both leave it in - the mark is the user's to
   make, so a script can assert its absence rather than guess at a highlight. */
STAT_READ(st_treeSel, A.treeSel);
/* the saved connections that are shut, and which of them the marked row is: -1
   when the marked row is not one of them, so "click the grey row and it connects"
   is a statement about the row under the pointer. */
STAT_READ(st_offRows, A.nOff);
/* is the faint note beside the marked row's name actually drawn? A row that stops
   saying "(disconnected)" still looks like a row. */
STAT_READ(st_noteDrawn, ui_tree_note_drawn(&A, A.treeSel));
/* a tooltip that is up. Paired with `expectname tip`, which says what it says. */
static long st_tipon(ui_tab* t) {
    ui_vm* tp = ui_node(&A, "tip");
    return (tp && tp->visible) ? 1 : 0;
}
STAT_READ(st_offSel, (A.treeSel >= 0 && A.treeSel < A.nRow) ? ui_off_index(&A, A.row[A.treeSel]) : -1);
/* which connection the marked explorer row belongs to: the node has to answer for
   itself, an index into the row array says nothing. */
STAT_READ(st_treeown, (A.treeSel >= 0 && A.treeSel < A.nRow) ? A.row[A.treeSel]->owner : -2);
/* the crossover guard's count: nodes that answered for a connection other than the
   one whose tree they hang under. Zero is the only number a clean walk ends on. */
STAT_READ(st_ownbad, A.ownBad);
/* the toolbar's right-hand end is not a claim this harness can read as a number;
   `expectlabel` reads its text. This says whether the node exists at all. */
STAT_READ(st_label2, ui_vm_by_id(&A.vm, "tool.connlabel") ? 1 : 0);
STAT_READ(st_treeScroll, A.treeScroll);
/* The demo box the combodemo verb raises: declared here, ahead of the stat
   table below, because its ramp's progress is one of the numbers the table
   answers. The definition sits with the combo demo code; this is its only
   earlier reader. */
static ui_combo Combo;
/* The explorer's reveal ramp is in flight: a connect that landed opened its
   connection node the way a click would, and the children block is still
   uncovering under the ramp. The shot harness walks this ramp to quiescence
   before every picture (shot_settle); this is the assertion a script makes
   about the motion itself - that the reveal runs, and that it lands. */
STAT_READ(st_treeanim, (A.treeAnim.active && ng_expand_q(&A.treeAnim, A.nowMs) < 256) ? 1 : 0);
/* The two production comboboxes' expand ramps, read off the same fields the
   shot harness walks (shot_settle) and the desktop loop's ui_anim_live reads:
   the assertion a script makes about the dropdown's motion - that the list's
   reveal runs, and that it lands. */
STAT_READ(st_toolanim, (A.toolDb.anim.active && ng_expand_q(&A.toolDb.anim, A.nowMs) < 256) ? 1 : 0);
STAT_READ(st_dbcanim, (A.modal.dbc.anim.active && ng_expand_q(&A.modal.dbc.anim, A.nowMs) < 256) ? 1 : 0);
/* The same ramps' quantized progress (0..256), read off the same ng_expand
   fields the draw clips with and the shot harness walks: the number a script
   samples per frame to prove the reveal advances every frame instead of
   jumping. -1 where the surface has no ramp to read (closed, or never opened),
   so a sample that lands before the open is distinguishable from one that
   lands after it. The menu bar's dropdown rides its node's anim; the harness'
   demo box rides Combo's. */
STAT_READ(st_toolq, A.toolDb.open ? ng_expand_q(&A.toolDb.anim, A.nowMs) : -1);
STAT_READ(st_dbcq, A.modal.dbc.open ? ng_expand_q(&A.modal.dbc.anim, A.nowMs) : -1);
STAT_READ(st_ctxq, A.ctx.kind != CTX_NONE ? ng_expand_q(&A.ctx.anim, A.nowMs) : -1);
STAT_READ(st_treeq, A.treeAnim.active ? ng_expand_q(&A.treeAnim, A.nowMs) : -1);
STAT_READ(st_dropq, (A.openMenu >= 0) ? ng_expand_q(&A.vm.n[A.openMenu].anim, A.nowMs) : -1);
STAT_READ(st_democq, Combo.open ? ng_expand_q(&Combo.anim, Combo.nowMs) : -1);
/* The desktop loop's animation gate, read off the pool copy THIS translation
   unit sees: ui_anim_live's first question. A ramp a widget started inside the
   libui archive registers into the archive's own copy of the pool; if the two
   copies are not one array, this reads quiet while the ramp above is still
   travelling - the loop parks, and the surface is redrawn only at the caret's
   cadence. */
STAT_READ(st_poollive, ui_anim_pool_live(A.nowMs));
STAT_READ(st_gridScrollY, A.gridScrollY);
STAT_READ(st_gridScrollX, A.gridScrollX);
STAT_READ(st_msgScroll, A.msgScroll);
/* Which offer of an open dialog the pointer holds open. ui_path_hot and
   ui_conn_hot are the drawing's and the click test's functions - one rectangle,
   three readers. */
STAT_READ(st_mHot, (A.modal.kind == MODAL_PATH) ? ui_path_hot(&A, A.mx, A.my) : -1);

static const statent stats[] = {
    {"tabs", st_tabs},           {"nlive", st_nlive},
    {"connopen", st_connopen},   {"curconn", st_curconn},
    {"tabconn", st_tabconn},     {"cur", st_cur},
    {"quads", st_quads},         {"draws", st_draws},
    {"breaks", st_breaks},       {"dirty", st_dirty},
    {"quit", st_quit},           {"modal", st_modal},
    {"modalsel", st_modalsel},   {"modaltab", st_modaltab},
    {"modalfoc", st_modalfoc},   {"focbox", st_focbox},
    {"foclen", st_foclen},       {"foccaret", st_foccaret},
    {"focsel", st_focsel},       {"hitdev", st_hitdev},
    {"caretext", st_caretext},   {"modalask", st_modalask},
    {"ctxKind", st_ctxKind},     {"ctxItems", st_ctxitems},
    {"carryOn", st_carryOn},     {"carryKind", st_carryKind},
    {"dropIn", st_dropIn},       {"carryFits", st_carryFits},
    {"pathlen", st_pathlen},     {"pathsel", st_pathsel},
    {"recents", st_recents},     {"recrows", st_recrows},
    {"recy", st_recy},           {"rech", st_rech},
    {"pathhot", st_pathhot},     {"conns", st_conns},
    {"modaltype", st_modaltype}, {"modalauth", st_modalauth},
    {"modalenc", st_modalenc},   {"modalvis", st_modalvis},
    {"portlen", st_portlen},     {"addrlen", st_addrlen},
    {"passlen", st_passlen},     {"passsel", st_passsel},
    {"conndisk", st_conndisk},
    {"diskpw", st_diskpw},       {"labclear", st_labclear},
    {"rowclear", st_rowclear},   {"errclear", st_errclear},
    {"btnclear", st_btnclear},   {"mfits", st_mfits},
    {"errfits", st_errfits},     {"stfits", st_stfits},
    {"tabpath", st_tabpath},     {"appfont", st_appfont},
    {"edfont", st_edfont},       {"edbaked", st_edbaked},
    {"edlineh", st_edlineh},     {"edcharw", st_edcharw},
    {"edgutter", st_edgutter},   {"modalerr", st_modalerr},
    {"fieldlen", st_fieldlen},   {"fieldanchor", st_fieldanchor},
    {"findsel", st_findsel},     {"replsel", st_replsel},
    {"fieldsels", st_fieldsels}, {"fieldcaret", st_fieldcaret},
    {"focus", st_focus},         {"caretOn", st_caretOn},
    {"edCaretOn", st_edCaretOn}, {"findOn", st_findOn},
    {"findCase", st_findCase},   {"docLen", st_docLen},
    {"caretByte", st_caretByte}, {"caret", st_caret},
    {"doclen", st_doclen},       {"nMsg", st_nMsg},
    {"rows", st_rows},           {"sets", st_sets},
    {"setshown", st_setshown},   {"selRow", st_selRow},
    {"selCol", st_selCol},       {"bottomTab", st_bottomTab},
    {"hbarGap", st_hbargap},     {"vbarGap", st_vbargap},
    {"rowBarOverlap", st_rowbaroverlap}, {"edBarOverlap", st_edbaroverlap},
    {"gsatmax", st_gsatmax},     {"tabOff", st_tabOff},
    {"tabMax", st_tabMax},       {"tabOver", st_tabOver},
    {"setOff", st_setOff},       {"setMax", st_setMax},
    {"setOver", st_setOver},     {"curIn", st_curin},
    {"setIn", st_setin},         {"tabsatmax", st_tabsatmax},
    {"setsatmax", st_setsatmax}, {"tabStep", st_tabStep},
    {"setStep", st_setStep},     {"arrowL", st_arrowL},
    {"arrowR", st_arrowR},       {"setarrowL", st_setarrowL},
    {"setarrowR", st_setarrowR}, {"errLine", st_errLine},
    {"anchor", st_anchor},       {"selLen", st_selLen},
    {"scrollX", st_scrollX},     {"scrollY", st_scrollY},
    {"gsx", st_gsx},             {"gsy", st_gsy},
    {"edBar", st_edBar},         {"hud", st_hud},
    {"outline", st_outline},     {"seams", st_seams},
    {"scale", st_scale},         {"fbw", st_fbw},
    {"fbh", st_fbh},             {"edHBar", st_edHBar},
    {"gridBar", st_gridBar},     {"gridHBar", st_gridHBar},
    {"msgBar", st_msgBar},       {"cursor", st_cursor},
    {"openMenu", st_openMenu},   {"menuIdx", st_menuIdx},
    {"nodesUsed", st_nodesUsed}, {"nodesCap", st_nodesCap},
    {"nodesDropped", st_nodesDropped}, {"nodesWhy", st_nodesWhy},
    {"kidsMax", st_kidsmax},     {"kidsCap", st_kidsCap},
    {"mmOn", st_mmOn},           {"mmW", st_mmW},
    {"mmRows", st_mmRows},       {"brOn", st_brOn},
    {"brSel", st_brSel},         {"formErr", st_formErr},
    {"fmodeOn", st_fmodeOn},     {"fmode", st_fmode},
    {"pickmode", st_pickmode},
    {"mmPrevY", st_mmPrevY},     {"mmPrevH", st_mmPrevH},
    {"mmPrevIn", st_mmPrevIn},   {"mmX", st_mmX},
    {"mmY", st_mmY},             {"mmH", st_mmH},
    {"edW", st_edW},             {"edH", st_edH},
    {"menuOpen", st_menuOpen},   {"menumatches", st_menumatches},
    {"menufits", st_menufits},   {"gutterCol", st_gutterCol},
    {"firstCol", st_firstCol},   {"lastCol", st_lastCol},
    {"w", st_w},                 {"h", st_h},
    {"explorerW", st_explorerW}, {"resultsH", st_resultsH},
    {"lineH", st_lineH},         {"lines", st_lines},
    {"visRows", st_visRows},     {"caretLine", st_caretline},
    {"caretCol", st_caretcol},   {"gutterW", st_gutterW},
    {"nRows", st_nRows},         {"nCols", st_nCols},
    {"rowsTotal", st_rowsTotal}, {"pageFirst", st_pageFirst},
    {"anchorByte", st_anchorByte}, {"treeRows", st_treeRows},
    {"treeSel", st_treeSel},
    {"offRows", st_offRows},     {"noteDrawn", st_noteDrawn},
    {"tipOn", st_tipon},         {"offSel", st_offSel},
    {"treeown", st_treeown},     {"ownbad", st_ownbad}, {"label2", st_label2},
    {"treeScroll", st_treeScroll}, {"treeanim", st_treeanim},
    {"toolanim", st_toolanim},     {"dbcanim", st_dbcanim},
    {"toolq", st_toolq},           {"dbcq", st_dbcq},
    {"ctxq", st_ctxq},             {"treeq", st_treeq},
    {"dropq", st_dropq},           {"democq", st_democq},
    {"poollive", st_poollive},
    {"gridScrollY", st_gridScrollY},
    {"gridScrollX", st_gridScrollX}, {"msgScroll", st_msgScroll},
    {"mHot", st_mHot},
    {NULL, NULL}
};

static int stat_value(const char* name, long* out) {
    ui_tab* t = ui_cur(&A);
    for (int i = 0; stats[i].name; i++)
        if (!strcmp(name, stats[i].name)) { *out = stats[i].fn(t); return 1; }
    return 0;
}

/* on, horiz, span, thumb offset, thumb length, x, y */
static void dump_bar(const char* nm, ui_bar* b) {
    printf(",\"%s\":[%d,%d,%d,%d,%d,%d,%d]", nm, b->on, b->horiz,
           b->horiz ? b->w : b->h, b->t0, b->tl, b->x, b->y);
}

/* One number, two readers. The dump and the script assertions derive these
   facts independently, which is how a fix to one half could leave the other
   reporting the old answer with full confidence - and the contrast tool crops its
   samples by this dump, so the two disagreeing means it measures pixels nobody said
   were there. Every scalar here is a name in stat_value; what stays hand-written
   has no scalar answer: rectangles, per-row bands, per-tab flags, bars, one float.
   A dump key naming no statistic is a FAIL rather than a hole in the JSON. */
static char jmiss[16][40];
static int jnmiss = 0, jfirst = 1;

static void jnum(const char* key, const char* stat) {
    long v = 0;
    if (!stat_value(stat, &v)) {
        if (jnmiss < 16) snprintf(jmiss[jnmiss++], 40, "%s", stat);
        return;
    }
    printf("%s\"%s\":%ld", jfirst ? "" : ",", key, v);
    jfirst = 0;
}

static void dump_app(void) {
    ui_tab* t = ui_cur(&A);
    putchar('{');
    jnum("w", "w");                 jnum("h", "h");
    jnum("tabs", "tabs");           jnum("cur", "cur");
    jnum("nlive", "nlive");         jnum("curconn", "curconn"); jnum("tabconn", "tabconn");
    jnum("focus", "focus");         jnum("bottomTab", "bottomTab");
    jnum("explorerW", "explorerW"); jnum("resultsH", "resultsH");
    jnum("openMenu", "openMenu");   jnum("cursor", "cursor");
    jfirst = 0;
    if (t) {
        jnum("lineH", "lineH");       jnum("lines", "lines");
        jnum("visRows", "visRows");   jnum("caretLine", "caretLine");
        jnum("caretCol", "caretCol"); jnum("caretByte", "caretByte");
        jnum("scrollY", "scrollY");   jnum("scrollX", "scrollX");
        jnum("edW", "edW");           jnum("edH", "edH");
        jnum("gutterW", "gutterW");   jnum("docLen", "docLen");
        jnum("nRows", "nRows");       jnum("nCols", "nCols");
        jnum("rowsTotal", "rowsTotal"); jnum("pageFirst", "pageFirst");
        jnum("nMsg", "nMsg");
        printf(",\"elapsed\":%.1f", t->elapsedMs);  /* the one float: milliseconds a
            batch took, which no long answers without rounding a tenth away */
        jnum("anchorByte", "anchorByte");
        jnum("selLen", "selLen");     jnum("errLine", "errLine");
        /* The minimap strip as it was painted, in the same coordinates a shot is
           written in: a tool that wants to measure the picture asks the app where
           the picture is, rather than deriving 60 px from a header file and
           finding out later that the bar took some of it. */
        jnum("mmOn", "mmOn");
        /* the strip as one rectangle: four numbers at once, so it stays a
           hand-written array even though each answers to a name of its own */
        printf(",\"mmRect\":[%d,%d,%d,%d]", (int)A.mmX, (int)A.mmY, (int)A.mmW, (int)A.mmH);
        jnum("mmRows", "mmRows");
        printf(",\"mmPrev\":[%d,%d]", (int)A.mmPrevY, (int)A.mmPrevH);
        jnum("mmPrevIn", "mmPrevIn");
    }
    jnum("treeRows", "treeRows");     jnum("treeScroll", "treeScroll");
    jnum("gridScrollY", "gridScrollY"); jnum("gridScrollX", "gridScrollX");
    jnum("msgScroll", "msgScroll");
    jnum("rowBarOverlap", "rowBarOverlap");
    jnum("hud", "hud");
    jnum("edBarOverlap", "edBarOverlap");
    jnum("nodesUsed", "nodesUsed");   jnum("nodesCap", "nodesCap");
    jnum("nodesDropped", "nodesDropped"); jnum("nodesWhy", "nodesWhy");
    jnum("kidsMax", "kidsMax");       jnum("kidsCap", "kidsCap");
    /* the widths the grid is actually drawing, so a column drag can be asserted
       rather than eyeballed in a screenshot */
    printf(",\"colW\":[");
    for (int i = 0; i < A.ncols && i < 8; i++) printf("%s%d", i ? "," : "", A.colW[i]);
    printf("]");
    /* Every bar the app drew: on/off, the track's length along its axis, the
       thumb's offset and length in that track, and the track's origin. The script
       can point at a thumb by these numbers rather than by pixels guessed from a
       screenshot. */
    dump_bar("edBar", &A.edBar);    dump_bar("edHBar", &A.edHBar);
    dump_bar("gridBar", &A.gridBar); dump_bar("gridHBar", &A.gridHBar);
    dump_bar("msgBar", &A.msgBar);
    /* The open question, if any: which dialog, which button has focus, and the
       panel and button boxes in window coordinates. A screenshot proves that it
       drew; these numbers prove the click that follows lands on the button it
       names, instead of on whatever the drawing happened to be near. */
    /* A dialog is painted over the layout tree, so `layout` cannot name its boxes
       and cropping a screenshot of one has nothing to line the pixels up against.
       These are the rectangles ui_place_modal computed and ui_draw_modal filled:
       panel, path box, one entry per offer (the band its highlight is drawn on),
       and the reason line when there is one. */
    if (A.modal.kind != MODAL_NONE) {
        const ui_modal* m = &A.modal;
        printf(",\"mPanel\":[%d,%d,%d,%d]", m->px, m->py, m->pw, m->ph);
        if (m->kind == MODAL_PATH) {
            printf(",\"mField\":[%d,%d,%d,%d]", m->f[F_FILE].x, m->f[F_FILE].y,
                   m->f[F_FILE].w, m->f[F_FILE].h);
            printf(",\"mRows\":[");
            for (int i = 0; i < m->nRec; i++)
                printf("%s[%d,%d,%d,%d]", i ? "," : "", m->recX, m->recY[i] - 2,
                       m->recW, m->recH);
            printf("]");
            if (m->err[0]) printf(",\"mReason\":[%d,%d,%d,14]", m->px + 22, m->errY, m->pw - 44);
            /* which offer the pointer is on, in case the shot was taken with a
               pointer rather than a key holding a row open */
            jnum("mHot", "mHot");
        }
        if (m->kind == MODAL_CONNECT) {
            /* the button that asks the system for a file name, and whether this
               half of the form has one at all: the SQL Server half has no file to
               pick, and a script that clicked a button that is not there would be
               clicking whatever happens to be where its rectangle used to be */
            if (m->brOn)
                printf(",\"mBrowse\":[%d,%d,%d,%d],\"mBrSel\":%d",
                       m->brX, m->brY, m->brW, m->brH, m->selBr);
            else printf(",\"mBrSel\":-1");
            if (m->err[0])
                printf(",\"mErr\":[%d,%d,%d,14]", m->px + 22, m->hy - 6 - 14, m->pw - 44);
        }
    }
    printf(",\"modal\":[%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
           A.modal.kind, A.modal.tab, A.modal.sel, A.modal.def, A.modal.nbtn,
           A.modal.px, A.modal.py, A.modal.pw, A.modal.ph, A.modal.by);
    printf(",[%d,%d,%d,%d,%d,%d,%d]]", A.modal.bh,
           A.modal.bx[0], A.modal.bw[0], A.modal.bx[1], A.modal.bw[1],
           A.modal.bx[2], A.modal.bw[2]);

    /* A form dialog's state, because a form is judged by what ended up in its boxes
       rather than where the boxes are: connection type, which box has the caret, and
       every field's length and caret. Asserting a typed server name is 14 characters
       in field 1 asserts the keystrokes reached the dialog, not the editor behind
       it. */
    printf(",\"mform\":[%d,%d,%d,%d,%d", A.modal.type, A.modal.auth, A.modal.foc,
           A.modal.nVis, A.modal.err[0] != 0);
    printf(",[");
    for (int i = 0; i < UI_MODAL_MAXF; i++) printf("%s%d", i ? "," : "", (int)strlen(A.modal.f[i].v));
    printf("],[");
    for (int i = 0; i < UI_MODAL_MAXF; i++) printf("%s%d", i ? "," : "", A.modal.f[i].caret);
    printf("],[");
    for (int i = 0; i < UI_MODAL_MAXF; i++)
        printf("%s[%d,%d,%d,%d]", i ? "," : "", A.modal.f[i].x, A.modal.f[i].y,
               A.modal.f[i].w, A.modal.f[i].h);
    printf("],[%d,%d,%d,%d,%d,%d],[%d,%d,%d,%d,%d,%d]]",
           A.modal.rx[0], A.modal.rw[0], A.modal.rx[1], A.modal.rw[1], A.modal.ry, A.modal.rh,
           A.modal.ax[0], A.modal.aw[0], A.modal.ax[1], A.modal.aw[1], A.modal.ay, A.modal.ah);
    printf(",\"tabDirty\":[");
    for (int i = 0; i < A.nTab; i++) printf("%s%d", i ? "," : "", A.tab[i].modified);
    printf("]}\n");
    /* after the line, so the JSON stays parseable and the complaint still starts a
       line with the prefix the Makefile selects on */
    for (int i = 0; i < jnmiss; i++)
        printf("FAIL the layout dump names a statistic the harness does not answer: %s\n",
               jmiss[i]);
    jnmiss = 0; jfirst = 1;
}

/* prof [n]: draw n frames and report the real cost. The batcher's own counters
   say where that cost sits: quads (vertex traffic), draws (DrawArrays calls),
   state breaks (a texture/blend change that cut a batch in two), scissor
   updates and rounded-rect draws, which each get their own draw call. */
static void run_frames(int n);
/* Walk frames until every popup ramp on screen has landed, so a shot never
   catches a surface mid-reveal (defined after the demo combo it reads). */
static void shot_settle(void);

/* the application's clock is virtual here: frames advance it by NG_FRAME_MS and
   nothing else moves it, so animations - and the "executed in N ms" the status
   bar draws - come out identical from run to run and machine to machine */
static double virtual_now(void) { return virtualMs; }

static double wall_ms(void) { return ng_real_ms(); }
static void do_prof(int n) {
    if (n < 1) n = 1;
    run_frames(1);                       /* warm the caches: first frame allocates */
    ng_gpu_stats_reset(&H.gpu);
    double t0 = wall_ms();
    for (int i = 0; i < n; i++) {
        virtualMs += NG_FRAME_MS;
        ui_frame(&A, virtualMs, NG_FRAME_MS / 1000.0);
        sqlo_host_begin(&H, H.fbo.fbo, H.pxW, H.pxH, H.scale);
        ng_gpu_clear(&H.gpu, th_bg);
        ui_draw(&A);
        ng_gpu_flush(&H.gpu);
        ng_gpu_finish(&H.gpu);           /* the timer must see the work finish */
    }
    double dt = wall_ms() - t0;
    printf("prof %-2d frames: %8.3f ms/frame | quads=%d draws=%d statebreaks=%d scissors=%d rounds=%d\n",
           n, dt / n, H.gpu.cQuad / n, H.gpu.cFlush / n, H.gpu.cStateBreak / n,
           H.gpu.cScissor / n, H.gpu.cRound / n);
}

/* ---------------------------------------------------------------- frames -- */
static void run_frames(int n) {
    for (int i = 0; i < n; i++) {
        virtualMs += NG_FRAME_MS;
        /* The harness keeps the overlay's arithmetic honest: frame span is the
           script's virtual clock, and the swap is absent - no window to swap. The
           live CPU readout is a machine's number, so the harness leaves it off
           (hudCpuRead stays NULL) and a script that photographs the overlay names
           its frame instead (hudframe). A script turning the overlay on tests
           that it draws and what it says, not machine speed; which is why no
           screenshot run leaves it on. */
        ui_frame(&A, virtualMs, NG_FRAME_MS / 1000.0);
        sqlo_host_begin(&H, H.fbo.fbo, H.pxW, H.pxH, H.scale);
        ng_gpu_clear(&H.gpu, th_bg);
        ui_draw(&A);
        ui_hud_note(&A, NG_FRAME_MS);
    }
}

/* ---------------------------------------------------------------- script -- */
typedef struct { const char* name; int key; } uinamedkey;
static const uinamedkey uinames[] = {
    {"esc", UI_KEY_ESC}, {"backspace", UI_KEY_BACKSPACE}, {"delete", UI_KEY_DELETE},
    {"enter", UI_KEY_ENTER}, {"tab", UI_KEY_TAB}, {"space", UI_KEY_SPACE},
    {"left", UI_KEY_LEFT}, {"right", UI_KEY_RIGHT}, {"up", UI_KEY_UP}, {"down", UI_KEY_DOWN},
    {"home", UI_KEY_HOME}, {"end", UI_KEY_END}, {"pageup", UI_KEY_PGUP}, {"pagedown", UI_KEY_PGDN},
    {"ins", UI_KEY_INS}, {"insert", UI_KEY_INS},
    {"padplus", UI_KEY_PAD_PLUS}, {"padminus", UI_KEY_PAD_MINUS}, {"pad0", UI_KEY_PAD_0},
    {"shift", UI_KEY_SHIFT}, {"ctrl", UI_KEY_CTRL}, {"alt", UI_KEY_ALT},
    {"f1", UI_KEY_F1}, {"f2", UI_KEY_F2}, {"f3", UI_KEY_F3}, {"f4", UI_KEY_F4}, {"f5", UI_KEY_F5},
    {"f6", UI_KEY_F6},
    {NULL, 0}
};
/* Resolve the words after `key`: the key's own code and the modifiers named after
   it. The modifiers are searched for in what follows the name, so `key tab shift`
   is Tab with Shift held and `key shift tab` is the Shift key by itself, which is
   what its words say. Returns 0 for a name this program does not know. */
static int script_key(const char* p, int* keyout, int* modsout) {
    char nm[32] = "";
    sscanf(p, "%*s %31s", nm);
    *keyout = 0; *modsout = 0;
    const char* rest = strstr(p, nm);
    if (rest && strstr(rest, "ctrl"))  *modsout |= UI_CTRL;
    if (rest && strstr(rest, "shift")) *modsout |= UI_SHIFT;
    if (rest && strstr(rest, "alt"))   *modsout |= UI_ALT;
    for (int i = 0; uinames[i].name; i++) if (!strcmp(nm, uinames[i].name)) *keyout = uinames[i].key;
    if (!*keyout && nm[0] && !nm[1]) {
        /* a key named by the character it types, spelled the same way the window
           system spells it (see ui_key_of): letters are letters, everything else
           printable is UI_KEY_CHAR */
        unsigned char c = (unsigned char)nm[0];
        if (c >= 'a' && c <= 'z')      *keyout = UI_KEY_LETTER((int)c);
        else if (c > ' ' && c <= '~')  *keyout = UI_KEY_CHAR((int)c);
    }
    return *keyout != 0;
}
/* Press or release the modifiers a script line names. A window system delivers
   Ctrl+0 as Ctrl down, 0 down, 0 up, Ctrl up; a harness pressing 0 "with" Ctrl and
   never lifting Ctrl leaves the app believing the key is still held, and the next
   character is read as a shortcut. The mask on a modifier's own event is ignored -
   the app sets and clears that bit itself - so order is the whole of what matters. */
static void mod_events(sqlo_app* a, int mods, int press) {
    if (mods & UI_SHIFT) ui_key(a, UI_KEY_SHIFT, mods, press);
    if (mods & UI_CTRL)  ui_key(a, UI_KEY_CTRL,  mods, press);
    if (mods & UI_ALT)   ui_key(a, UI_KEY_ALT,   mods, press);
}
typedef struct { const char* name; int act; } uinameact;
static const uinameact uiactions[] = {
    {"NEW_QUERY", ACT_NEW_QUERY}, {"CLOSE_TAB", ACT_CLOSE_TAB},
    {"OPEN", ACT_OPEN}, {"SAVE_AS", ACT_SAVE_AS},
    {"OPEN_OK", ACT_OPEN_OK}, {"SAVE_PATH", ACT_SAVE_PATH},
    {"UNDO", ACT_UNDO}, {"REDO", ACT_REDO}, {"CUT", ACT_CUT}, {"COPY", ACT_COPY},
    {"PASTE", ACT_PASTE}, {"FIND", ACT_FIND}, {"FIND_NEXT", ACT_FIND_NEXT},
    {"SELECT_ALL", ACT_SELECT_ALL}, {"EXECUTE", ACT_EXECUTE}, {"COMMENT", ACT_COMMENT},
    {"TOGGLE_FOLD", ACT_TOGGLE_FOLD}, {"COLLAPSE_ALL", ACT_COLLAPSE_ALL},
    {"SHOW_RESULTS", ACT_SHOW_RESULTS}, {"SHOW_MSGS", ACT_SHOW_MSGS},
    {"CONNECT", ACT_CONNECT}, {"DISCONNECT", ACT_DISCONNECT}, {"REFRESH", ACT_REFRESH},
    {"HELP", ACT_HELP}, {"ABOUT", ACT_ABOUT}, {"COMPLETE", ACT_COMPLETE},
    {"OPTIONS", ACT_OPTIONS}, {"OPTIONS_OK", ACT_OPTIONS_OK},
    {"EXIT", ACT_EXIT}, {"CLOSE_WND", ACT_CLOSE_WND}, {"CLOSE_OTHER", ACT_CLOSE_OTHER},
    {"CLOSE_ALL", ACT_CLOSE_ALL}, {"CLOSE_RIGHT", ACT_CLOSE_RIGHT},
    {"MODAL_CANCEL", ACT_MODAL_CANCEL}, {"CONNECT_OK", ACT_CONNECT_OK},
    {"FONT_BIGGER", ACT_FONT_BIGGER}, {"FONT_SMALLER", ACT_FONT_SMALLER},
    {"FONT_DEFAULT", ACT_FONT_DEFAULT},
    {"COPY_CELL", ACT_COPY_CELL}, {"COPY_ROW", ACT_COPY_ROW},
    {"COPY_COLNAME", ACT_COPY_COLNAME}, {"COPY_SCRIPT", ACT_COPY_SCRIPT},
    {"SCRIPT_SEL_CLIP", ACT_SCRIPT_SEL_CLIP}, {"SCRIPT_INS_CLIP", ACT_SCRIPT_INS_CLIP},
    {"SCRIPT_UPD_CLIP", ACT_SCRIPT_UPD_CLIP}, {"SCRIPT_DEL_CLIP", ACT_SCRIPT_DEL_CLIP},
    {"NEW_PROC_TAB", ACT_NEW_PROC_TAB}, {"NEW_PROC_CLIP", ACT_NEW_PROC_CLIP},
    {"MOD_PROC_TAB", ACT_MOD_PROC_TAB}, {"MOD_PROC_CLIP", ACT_MOD_PROC_CLIP},
    {"NEW_FUNC_TAB", ACT_NEW_FUNC_TAB}, {"NEW_FUNC_CLIP", ACT_NEW_FUNC_CLIP},
    {"MOD_FUNC_TAB", ACT_MOD_FUNC_TAB}, {"MOD_FUNC_CLIP", ACT_MOD_FUNC_CLIP},
    {"SCRIPT_ALT_TAB", ACT_SCRIPT_ALT_TAB}, {"SCRIPT_ALT_CLIP", ACT_SCRIPT_ALT_CLIP},
    {"SCRIPT_CREATE_TAB", ACT_SCRIPT_CREATE_TAB}, {"SCRIPT_CREATE_CLIP", ACT_SCRIPT_CREATE_CLIP},
    {NULL, 0}
};

static ui_bar* bar_by_name(const char* nm) {
    if (!strcmp(nm, "edBar"))    return &A.edBar;
    if (!strcmp(nm, "edHBar"))   return &A.edHBar;
    if (!strcmp(nm, "gridBar"))  return &A.gridBar;
    if (!strcmp(nm, "gridHBar")) return &A.gridHBar;
    if (!strcmp(nm, "msgBar"))   return &A.msgBar;
    return NULL;
}

static int script_fail = 0;
/* FAIL prefixes every line printed, including ones about the script itself.
   Everything downstream selects on that prefix - the Makefile greps stdout for
   ^FAIL - and an unprefixed complaint about a broken assertion is
   indistinguishable from the run's chatter. */
static void bad_line(int ln, const char* line) {
    printf("FAIL line %d: unknown command: %s\n", ln, line);
    script_fail = 1;
}

/* The whole rest of the line, verbatim. These assertions compare against text that
   may hold spaces, punctuation, a '#' or a path, so the line cannot be tokenised and
   the comment has to live above the command. Copied once, so the verbs cannot drift
   into the state where one trims the line and another does not. */
static void rest_of_line(const char* p, const char* cmd, char* out, int outSz) {
    const char* e = p + strlen(cmd);
    while (*e == ' ') e++;
    int n = 0;
    while (*e && n < outSz - 1) out[n++] = *e++;
    out[n] = 0;
}

/* The node a clickid or moveid names. A script that aimed at a node the app never
   built has to fail on the line that asked for it: falling through to (0,0) would
   click whatever lives at the corner of the window and report it as the widget.
   Returns NULL after reporting, and the caller moves on to the next line. */
static ui_vm* node_at(int ln, const char* id) {
    ui_vm* n = ui_vm_by_id(&A.vm, id);
    if (!n) { printf("FAIL line %d: no node named '%s'\n", ln, id); script_fail = 1; }
    return n;
}

static void do_connect(const char* what) {
    dat_conninfo ci;
    dat_conninfo_default(&ci);
    char err[256] = "";
    /* No close here. ui_live_open closes the slot it replaces and leaves the
       others alone. */
    while (*what == ' ') what++;
    if (!strncmp(what, "sqlite", 6)) {
        const char* f = what + 6; while (*f == ' ') f++;
        snprintf(ci.file, sizeof(ci.file), "%s", f);
    } else if (!strncmp(what, "tsql", 4)) {
        ci.kind = DB_TSQL;
        sscanf(what + 4, " %99s %99s %99s %99s", ci.server, ci.database, ci.user, ci.password);
    }
    /* The same sentence the Connect dialog produces: the tree, the toolbar and the
       title bar all show one title per connection, and a scripted connect gets the
       same one the dialog would have drawn. */
    dat_conn_title(&ci, ci.title, (int)sizeof ci.title);
    /* The same door the Connect dialog goes through: a script that opens a second
       connection gets the same slot rules, the same stamped tree, and the same
       refusal when the session is full. A script's `connect` that behaved differently
       from the dialog would test a connection the program never makes. */
    char oops[NG_MSG_MAX] = "";
    int slot = ui_live_open(&A, &ci, oops, (int)sizeof oops);
    ui_bzero(ci.password, sizeof ci.password);
    if (slot < 0) { snprintf(err, sizeof err, "%s", oops); printf("connect failed: %s\n", err); return; }
    /* Decide the tab before the tree, and name the tree's slot: ui_live_tree
       builds the tree of the connection that just worked, whatever the tab in
       front decided. A tab keeps the connection it has, so a scripted connect
       is the Connect dialog's function, same slot rules: the tab in front takes
       the connection when it has none of its own, and stands on its own
       connection when it has one - the new connection is in the explorer. */
    ui_conn_take(&A, slot);
    ui_live_tree(&A, slot, ci.title);
    for (int i = 0; i < A.nTab; i++)
        if (A.tab[i].live == slot) sqlo_ed_set_dialect(&A.tab[i].ed, dat_db_dialect(&A.live[slot].db));
    /* The landing the Connect dialog gives: a connect that named a
       database opens the explorer to it and hands the tab that asked for it the
       database it landed on. A scripted door that stopped here would leave a
       tree the dialog's own tests never see - and expecttreedb has nothing to
       assert but this. */
    ui_conn_landed(&A, slot, ci.database);
    ui_msg_add(&A, "Connected.", 2);
}

/* unfold a "..." C string literal into a plain one (supports \n \t \" \\) */
static int unescape(const char* src, char* dst, size_t dstSz) {
    size_t o = 0;
    for (const char* p = src; *p; p++) {
        char c = *p;
        if (c == '\\' && p[1]) {
            p++;
            switch (*p) {
                case 'n': c = '\n'; break;
                case 't': c = '\t'; break;
                case 'r': c = '\r'; break;
                case '"': c = '"';  break;
                case '\\': c = '\\'; break;
                default: c = *p; break;
            }
        }
        if (o + 1 >= dstSz) break;
        dst[o++] = c;
    }
    dst[o] = 0;
    return (int)o;
}

/* One script command, one handler: the word a script writes, the function that
   reads the rest of the line. The handler gets the line number, the command word
   and the line itself - a name the table does not answer is a FAIL, never a
   plausible zero, and the run ends there as it always did. */
typedef void (*cmd_fn)(int ln, const char* cmd, const char* p);
typedef struct { const char* name; cmd_fn fn; } cmdent;

static void cmd_size(int ln, const char* cmd, const char* p) {
    int w = 0, h = 0; sscanf(p, "%*s %d %d", &w, &h);
    if (w < 320) w = 320;
    if (h < 240) h = 240;
    if (H.hasFbo) ng_fbo_free(&H.gpu, &H.fbo);
    ng_fbo_create(&H.gpu, &H.fbo, w, h);
    H.pxW = w; H.pxH = h;
    ui_resize(&A, w, h);
}

static void cmd_scale(int ln, const char* cmd, const char* p) {
    /* What the monitor says a pixel is. The harness says it out loud rather
       than being started with a scaled X display, because the thing under
       test is the application's answer to the number, not X's. */
    float want = 1.0f;
    if (sscanf(p, "%*s %f", &want) != 1 || want <= 0.0f) { bad_line(ln, p); return; }
    if (sqlo_host_rescale(&H, want)) {
        printf("FAIL line %d: the glyphs could not be baked again at %.2f\n",
               ln, (double)want); script_fail = 1; return;
    }
    /* the layout keeps the size it was asked for; the framebuffer is what
       changes - which is the whole point of the number */
    int dw = (int)((float)A.w * H.scale + 0.5f);
    int dh = (int)((float)A.h * H.scale + 0.5f);
    if (H.hasFbo) ng_fbo_free(&H.gpu, &H.fbo);
    ng_fbo_create(&H.gpu, &H.fbo, dw, dh);
    H.pxW = dw; H.pxH = dh;
}

static void cmd_expectbaked(int ln, const char* cmd, const char* p) {
    /* the size the glyph atlas really holds for a size a person sets. This
       is the assertion that the text was drawn and not stretched: a 13 px
       label on a 2x display is a 26 px glyph, and asking for 13 and
       multiplying afterwards is the blur every scaled desktop has. */
    char face[16] = "";
    int em = 0, want = 0;
    if (sscanf(p, "%*s %15s %d %d", face, &em, &want) != 3) { bad_line(ln, p); return; }
    int fi = !strcmp(face, "mono") ? NG_FONT_MONO : NG_FONT_UI;
    ng_face* fc = &H.txt.faces[fi];
    int got = -1;
    for (int i = 0; i < fc->nsizes; i++) if (fc->base[i] == em) got = fc->sizes[i];
    if (got < 0) {
        printf("FAIL line %d: %s offers no %d px size\n", ln, face, em);
        script_fail = 1;
    } else if (got != want) {
        printf("FAIL line %d: %s %d px is baked at %d px, expected %d\n",
               ln, face, em, got, want);
        script_fail = 1;
    }
}

static void cmd_bargrab(int ln, const char* cmd, const char* p) {
    /* "bargrab <bar>" closes the pointer on the middle of that bar's thumb;
       "barhold <bar> <pixels>" slides it along the bar's own axis. Written
       against the bar geometry rather than pixels, so the script still tests
       the drag after the layout moves the bar. */
    char nm[16] = "";
    if (sscanf(p, "%*s %15s", nm) != 1) { printf("FAIL line %d: bar name needed\n", ln); script_fail = 1; return; }
    ui_bar* b = bar_by_name(nm);
    if (!b) { printf("FAIL line %d: unknown bar '%s'\n", ln, nm); script_fail = 1; return; }
    if (!b->on) { printf("{\"bar\":\"%s\",\"on\":0}\n", nm); return; }
    if (!strcmp(cmd, "bargrab")) {
        int c = b->t0 + b->tl / 2;
        int x = b->horiz ? b->x + c : b->x + b->w / 2;
        int y = b->horiz ? b->y + b->h / 2 : b->y + c;
        ui_mouse_press(&A, x, y, 0);
        printf("{\"bar\":\"%s\",\"on\":1,\"x\":%d,\"y\":%d,\"drag\":%d}\n",
               nm, x, y, A.dragBar);
    } else {
        int d = 0;
        sscanf(strstr(p, nm) + strlen(nm), "%d", &d);
        ui_mouse_move(&A, A.mx + (b->horiz ? d : 0), A.my + (b->horiz ? 0 : d));
    }
}

static void cmd_move(int ln, const char* cmd, const char* p) {
    int x = 0, y = 0; sscanf(p, "%*s %d %d", &x, &y);
    ui_mouse_move(&A, x, y);
}

static void cmd_arrow(int ln, const char* cmd, const char* p) {
    /* "arrow tab right", "arrow set left": press the arrow at the end of a row
       of tabs. The row's own geometry says where the arrow is, and a row that
       is not overflowing has none - a script that clicked a pixel instead would
       be clicking whatever happens to sit at the end of a strip that fits. */
    int isSet = (strstr(p, "set") != NULL);
    int right = (strstr(p, "right") != NULL);
    ui_strip* st = isSet ? &A.setStrip : &A.tabStrip;
    if (!st->aw) {
        printf("FAIL line %d: the %s tab row does not overflow, so it has no arrow to press\n",
               ln, isSet ? "result-set" : "query");
        script_fail = 1; return;
    }
    int ax = right ? st->x + st->view - st->aw / 2 : st->x + st->aw / 2;
    ui_mouse_move(&A, ax, st->y + st->h / 2);
    ui_mouse_press(&A, A.mx, A.my, 0);
    ui_mouse_release(&A, A.mx, A.my, 0);
    run_frames(1);
}

static void cmd_press(int ln, const char* cmd, const char* p) {
    int r = !strcmp(cmd, "rpress");
    ui_mouse_press(&A, A.mx, A.my, r);
}

static void cmd_release(int ln, const char* cmd, const char* p) {
    int r = !strcmp(cmd, "rrelease");   /* whole word: "release" starts with r too */
    ui_mouse_release(&A, A.mx, A.my, r);
}

static void cmd_click(int ln, const char* cmd, const char* p) {
    int r = !strcmp(cmd, "rclick");
    int x = 0, y = 0;
    if (sscanf(p, "%*s %d %d", &x, &y) == 2) { ui_mouse_move(&A, x, y); }
    ui_mouse_press(&A, A.mx, A.my, r);
    ui_mouse_release(&A, A.mx, A.my, r);
}

static void cmd_clickid(int ln, const char* cmd, const char* p) {
    /* click by node id: "click the first row of the messages pane" survives a
       layout change, while "click 400 590" breaks the moment the results pane
       is a different height - how a passing test turns into a click on
       nothing. */
    char id[32]; int dx = 0, dy = 0;
    int got = sscanf(p, "%*s %31s %d %d", id, &dx, &dy);
    if (got < 1) { bad_line(ln, p); return; }
    ui_vm* n = node_at(ln, id);
    if (!n) return;
    ui_mouse_move(&A, n->x + dx, n->y + dy);
    ui_mouse_press(&A, A.mx, A.my, 0);
    ui_mouse_release(&A, A.mx, A.my, 0);
}

static void cmd_optpick(int ln, const char* cmd, const char* p) {
    /* press one cell of an Options dialog segmented control by index: "optpick
       0 1" is Light on the theme track. The node wears the whole track's
       rectangle, so the cell is its width over the control's count and the
       press lands mid-cell - the point a pointer's press would land on, and one
       the layout cannot move under the script the way a raw pixel can. */
    int g = -1, i = -1;
    if (sscanf(p, "%*s %d %d", &g, &i) != 2 || g < 0 || g > 2 || i < 0) {
        bad_line(ln, p); return;
    }
    char id[24];
    snprintf(id, sizeof id, "opt.seg.%d", g);
    ui_vm* n = node_at(ln, id);
    if (!n) return;
    int count = ui_opt_count(g);
    if (i >= count) {
        printf("FAIL line %d: the %s control has %d cells, %d asked for\n",
               ln, id, count, i);
        script_fail = 1; return;
    }
    float cw = (float)n->cw / (float)count;
    ui_mouse_move(&A, n->x + (i + 0.5f) * cw, n->y + n->ch / 2.0f);
    ui_mouse_press(&A, A.mx, A.my, 0);
    ui_mouse_release(&A, A.mx, A.my, 0);
}

static void cmd_expectpix(int ln, const char* cmd, const char* p) {
    /* compare two shots this run already took, over a rectangle: the theme walk
       in opttheme.script asserts its own pixels here - the editor's inks must
       move between the dark and the light shot with no restart between them,
       and the round trip's last dark shot must be the first dark shot again -
       over the rectangle the claim is about, so strips the walk moves outside
       it (the status line's message, the caret's line and its highlight) cannot
       fail it. "same" or "diff", then the rectangle in pixels; no rectangle
       compares the whole frame. */
    char na[64], nb[64], mode[8];
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    int got = sscanf(p, "%*s %63s %63s %7s %d %d %d %d", na, nb, mode, &x0, &y0, &x1, &y1);
    if (got < 3 || (strcmp(mode, "same") && strcmp(mode, "diff"))) { bad_line(ln, p); return; }
    char pa[768], pb[768];
    snprintf(pa, sizeof(pa), "%s/%s.png", outDir, na);
    snprintf(pb, sizeof(pb), "%s/%s.png", outDir, nb);
    int wa = 0, ha = 0, ca = 0, wb = 0, hb = 0, cb = 0;
    unsigned char* ia = stbi_load(pa, &wa, &ha, &ca, 4);
    unsigned char* ib = stbi_load(pb, &wb, &hb, &cb, 4);
    if (!ia || !ib) {
        printf("FAIL line %d: expectpix could not read %s or %s\n", ln, pa, pb);
        script_fail = 1;
    } else if (wa != wb || ha != hb) {
        printf("FAIL line %d: expectpix: %s is %dx%d and %s is %dx%d\n",
               ln, na, wa, ha, nb, wb, hb);
        script_fail = 1;
    } else {
        if (x1 <= x0 || y1 <= y0) { x0 = 0; y0 = 0; x1 = wa; y1 = ha; }
        if (x1 > wa) x1 = wa;
        if (y1 > ha) y1 = ha;
        long diff = 0, tot = 0;
        for (int y = y0; y < y1; y++) {
            for (int x = x0; x < x1; x++) {
                const unsigned char* qa = ia + ((size_t)y * (size_t)wa + x) * 4;
                const unsigned char* qb = ib + ((size_t)y * (size_t)wb + x) * 4;
                tot++;
                if (qa[0] != qb[0] || qa[1] != qb[1] || qa[2] != qb[2] || qa[3] != qb[3]) diff++;
            }
        }
        int wantSame = (strcmp(mode, "same") == 0);
        if ((wantSame && diff != 0) || (!wantSame && diff == 0)) {
            printf("FAIL line %d: expectpix %s: %s vs %s over x %d..%d y %d..%d: %ld of %ld pixels differ\n",
                   ln, mode, na, nb, x0, x1, y0, y1, diff, tot);
            script_fail = 1;
        } else {
            printf("expectpix %s ok: %s vs %s, %ld of %ld pixels differ\n",
                   mode, na, nb, diff, tot);
        }
    }
    if (ia) stbi_image_free(ia);
    if (ib) stbi_image_free(ib);
}

static void cmd_expectcolor(int ln, const char* cmd, const char* p) {
    /* count the pixels of one exact RGB a shot carries in a rectangle: the
       theme walk's ink assertion - the light shot's editor must carry the light
       scheme's keyword ink and none of the dark one's. A rectangle-wide "the
       picture changed" cannot tell that apart: the paper under the inks follows
       the palette live while the inks themselves can stay in the scheme the tab
       was born in; the ink's own colour is the thing under test. "atleast n" or "never", then the
       rectangle in pixels; no rectangle compares the whole frame. */
    char line[256];
    snprintf(line, sizeof(line), "%s", p);
    char* tok[10] = { NULL };
    int nt = 0;
    /* nine tokens is the longest legal line - command, shot, hex, how, count
       and the four rect coords - and the cap has to admit it: a rect that
       falls off the end silently reads the whole frame instead of the rect
       the line names */
    for (char* t = strtok(line, " "); t && nt < 10; t = strtok(NULL, " ")) tok[nt++] = t;
    /* <shot> <hex> atleast <count> [x0 y0 x1 y1] | never [x0 y0 x1 y1] */
    if (nt < 4 || (strcmp(tok[3], "atleast") && strcmp(tok[3], "never"))) { bad_line(ln, p); return; }
    const char* nm = tok[1];
    const char* how = tok[3];
    int n = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    int base = 4;
    if (!strcmp(how, "atleast")) {
        if (nt < 5) { bad_line(ln, p); return; }
        n = atoi(tok[4]);
        base = 5;
    }
    if (nt >= base + 4) { x0 = atoi(tok[base]); y0 = atoi(tok[base + 1]); x1 = atoi(tok[base + 2]); y1 = atoi(tok[base + 3]); }
    char hex[8];
    snprintf(hex, sizeof(hex), "%s", tok[2]);
    int rr = 0, gg = 0, bb = 0;
    if (sscanf(hex, "%2x%2x%2x", &rr, &gg, &bb) != 3) { bad_line(ln, p); return; }
    char pa[768];
    snprintf(pa, sizeof(pa), "%s/%s.png", outDir, nm);
    int w = 0, h = 0, c = 0;
    unsigned char* im = stbi_load(pa, &w, &h, &c, 4);
    if (!im) {
        printf("FAIL line %d: expectcolor could not read %s\n", ln, pa);
        script_fail = 1; return;
    }
    if (x1 <= x0 || y1 <= y0) { x0 = 0; y0 = 0; x1 = w; y1 = h; }
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    long count = 0;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            const unsigned char* q = im + ((size_t)y * (size_t)w + x) * 4;
            if (q[0] == rr && q[1] == gg && q[2] == bb) count++;
        }
    }
    stbi_image_free(im);
    int ok = !strcmp(how, "never") ? (count == 0) : (count >= n);
    if (!ok) {
        printf("FAIL line %d: expectcolor %s: %s carries %ld pixels of #%s in x %d..%d y %d..%d, asked %s %d\n",
               ln, how, nm, count, hex, x0, x1, y0, y1, how, n);
        script_fail = 1;
    } else {
        printf("expectcolor %s ok: %s carries %ld pixels of #%s\n", how, nm, count, hex);
    }
}

static void cmd_clickarrow(int ln, const char* cmd, const char* p) {
    /* press the arrow at the end of a strip, at the pixel the app recorded for
       it. A script that aims at "the left end of the row" wants the arrow, and
       an arrow that has scrolled under a tab is what this asks about. */
    char what[16] = "", which[16] = "";
    sscanf(p, "%*s %15s %15s", what, which);
    ui_strip* sp = !strcmp(what, "set") ? &A.setStrip : &A.tabStrip;
    int right = !strcmp(which, "right");
    if (sp->aw <= 0) {
        printf("FAIL line %d: the %s row does not overflow, so it has no %s arrow to press\n",
               ln, what, right ? "right" : "left");
        script_fail = 1; return;
    }
    int ax = right ? sp->x + sp->view - sp->aw / 2 : sp->x + sp->aw / 2;
    ui_mouse_move(&A, ax, sp->y + sp->h / 2);
    ui_mouse_press(&A, A.mx, A.my, 0);
    ui_mouse_release(&A, A.mx, A.my, 0);
}

/* Press an item of an open menu-bar dropdown by number. The menu is the one the
   frame laid out: the door reads the rectangle the view model computed for the
   row, so a menu that grew a row or moved with a longer label is still hit where
   it is drawn. Separators are not items and are not counted - the number is the
   Nth row that does something, the same count the menu's own hit test makes. */
static void cmd_menuitem(int ln, const char* cmd, const char* p) {
    int m = -1, want = -1;
    if (sscanf(p, "%*s %d %d", &m, &want) != 2 || m < 0 || m >= UI_N_MENUS || want < 1) {
        bad_line(ln, p); return;
    }
    char id[64];
    snprintf(id, sizeof(id), "drop.%d", m);
    ui_vm* dn = ui_vm_by_id(&A.vm, id);
    if (!dn || !dn->visible) {
        printf("FAIL line %d: menuitem with the %s menu closed - open it first\n", ln, id);
        script_fail = 1; return;
    }
    int seen = 0, hit = -1;
    for (int k = 0; k < dn->nchild; k++) {
        ui_vm* c = &A.vm.n[dn->child[k]];
        if (strcmp(c->id, "item")) continue;      /* separators carry no item row */
        if (++seen == want) { hit = k; break; }
    }
    if (hit < 0) {
        printf("FAIL line %d: the %s menu has %d item(s); item %d was asked for\n",
               ln, id, seen, want);
        script_fail = 1; return;
    }
    ui_vm* n = &A.vm.n[dn->child[hit]];
    ui_mouse_move(&A, n->x + n->cw / 2, n->y + n->ch / 2);
    ui_mouse_press(&A, A.mx, A.my, 0);
    ui_mouse_release(&A, A.mx, A.my, 0);
}

/* Right-click a query tab by number, at the pixel the tab hit test itself would
   use: the tab's own box in the strip, away from its close button. The strip may
   be scrolled, and a tab scrolled out of the row is one a hand cannot point at:
   the run says so instead of right-clicking whatever sits where its rectangle
   used to be. */
static void cmd_rtabclick(int ln, const char* cmd, const char* p) {
    int i = -1;
    if (sscanf(p, "%*s %d", &i) != 1) { bad_line(ln, p); return; }
    if (i < 0 || i >= A.nTab) {
        printf("FAIL line %d: rtabclick: there is no tab %d (%d tab%s)\n",
               ln, i, A.nTab, A.nTab == 1 ? "" : "s");
        script_fail = 1; return;
    }
    int x0 = ui_strip_x(&A.tabStrip) + i * NG_TAB_W;
    ui_vm* tn = ui_node(&A, "tabs");
    if (!tn) { printf("FAIL line %d: no tab row to right-click in\n", ln); script_fail = 1; return; }
    if (x0 < tn->x || x0 + NG_TAB_W > tn->x + tn->cw) {
        printf("FAIL line %d: rtabclick: tab %d is scrolled out of the row\n", ln, i);
        script_fail = 1; return;
    }
    /* the middle of the tab, clear of the close button the right edge carries */
    int x = x0 + NG_TAB_W / 2, y = tn->y + tn->ch / 2;
    ui_mouse_move(&A, x, y);
    ui_mouse_press(&A, A.mx, A.my, 1);
    ui_mouse_release(&A, A.mx, A.my, 1);
}

static void cmd_ctxclick(int ln, const char* cmd, const char* p) {
    /* Press an item of the open context menu by its number, counting the items
       that do something and skipping the separators. The rectangle is the one
       the app measured for the popup, so the script need not know where the
       menu landed: a menu moved by a grown label, or the window-edge clamp,
       is not a reason for the click to miss. */
    int want = 0;
    if (sscanf(p, "%*s %d", &want) != 1) { bad_line(ln, p); return; }
    if (A.ctx.kind == CTX_NONE) {
        printf("FAIL line %d: ctxclick with no context menu open\n", ln); script_fail = 1; return;
    }
    int seen = 0, yy = A.ctx.y + CTX_PAD, hitx = -1, hity = -1;
    for (int i = 0; i < A.ctx.n; i++) {
        const ui_menuitem* it = &A.ctx.it[i];
        int hh = it->label[0] ? NG_MENU_ITEM_H : (CTX_PAD + 1);
        if (it->label[0]) {
            if (seen == want) { hitx = A.ctx.x + A.ctx.w / 2; hity = yy + hh / 2; break; }
            seen++;
        }
        yy += hh;
    }
    if (hitx < 0) {
        printf("FAIL line %d: the context menu has %d item(s); item %d was asked for\n",
               ln, seen, want); script_fail = 1; return;
    }
    ui_mouse_move(&A, hitx, hity);
    ui_mouse_press(&A, A.mx, A.my, 0);
    ui_mouse_release(&A, A.mx, A.my, 0);
}

static void cmd_ctxsub(int ln, const char* cmd, const char* p) {
    /* Press a row of the open context menu's submenu: the parent item's number,
       then the child row's number, both counting the rows that carry a label
       and skipping the separators - the count ctxclick uses. The pointer goes
       to the parent row first, because that is what opens the panel, and the
       app is asked to place it before the child's rectangle is read, so the
       click lands where the app measured the popup rather than where the
       script guesses it to be. */
    int wantP = 0, wantC = 0;
    if (sscanf(p, "%*s %d %d", &wantP, &wantC) != 2) { bad_line(ln, p); return; }
    if (A.ctx.kind == CTX_NONE) {
        printf("FAIL line %d: ctxsub with no context menu open\n", ln); script_fail = 1; return;
    }
    int seen = 0, yy = A.ctx.y + CTX_PAD, hitx = -1, hity = -1;
    for (int i = 0; i < A.ctx.n; i++) {
        const ui_menuitem* it = &A.ctx.it[i];
        int hh = it->label[0] ? NG_MENU_ITEM_H : (CTX_PAD + 1);
        if (it->label[0]) {
            if (seen == wantP) { hitx = A.ctx.x + A.ctx.w / 2; hity = yy + hh / 2; break; }
            seen++;
        }
        yy += hh;
    }
    if (hitx < 0) {
        printf("FAIL line %d: the context menu has %d item(s); parent %d was asked for\n",
               ln, seen, wantP); script_fail = 1; return;
    }
    ui_mouse_move(&A, hitx, hity);
    ui_ctx_sub_update(&A);      /* the hover opens the panel; place it before reading it */
    if (A.ctx.subOf < 0) {
        printf("FAIL line %d: parent item %d carries no submenu\n", ln, wantP);
        script_fail = 1; return;
    }
    const ui_menuitem* sub = A.ctx.it[A.ctx.subOf].sub;
    int ns = ng_min(A.ctx.it[A.ctx.subOf].nsub, UI_CTX_MAX);
    seen = 0; yy = A.ctx.subY + CTX_PAD;
    int cx = -1, cy = -1;
    for (int i = 0; i < ns; i++) {
        int hh = sub[i].label[0] ? NG_MENU_ITEM_H : (CTX_PAD + 1);
        if (sub[i].label[0]) {
            if (seen == wantC) { cx = A.ctx.subX + A.ctx.subW / 2; cy = yy + hh / 2; break; }
            seen++;
        }
        yy += hh;
    }
    if (cx < 0) {
        printf("FAIL line %d: the submenu has %d item(s); child %d was asked for\n",
               ln, seen, wantC); script_fail = 1; return;
    }
    ui_mouse_move(&A, cx, cy);
    ui_mouse_press(&A, A.mx, A.my, 0);
    ui_mouse_release(&A, A.mx, A.my, 0);
}

static void cmd_clickset(int ln, const char* cmd, const char* p) {
    /* click a result-set tab by number. The row may be scrolled, and a tab
       scrolled out of the row is a tab nobody can point at: the run says so
       instead of clicking whatever sits where its rectangle used to be. */
    int i = -1;
    if (sscanf(p, "%*s %d", &i) != 1) { bad_line(ln, p); return; }
    char sid[VM_ID_MAX];
    snprintf(sid, sizeof sid, "settab.%d", i);
    ui_vm* n = ui_vm_by_id(&A.vm, sid);
    ui_vm* rw = ui_vm_by_id(&A.vm, "settab.row");
    if (!n || !rw) {
        printf("FAIL line %d: no result-set tab %d\n", ln, i); script_fail = 1; return;
    }
    /* cw/ch are the placed box; w/h are what the node asked for, and the two
       differ for anything sized by the row it sits in. */
    int cx = n->x + n->cw / 2, cy = n->y + n->ch / 2;
    if (cx < rw->x || cx >= rw->x + rw->cw) {
        printf("FAIL line %d: result-set tab %d is scrolled out of the row, so it cannot be clicked\n",
               ln, i);
        script_fail = 1; return;
    }
    ui_mouse_move(&A, cx, cy);
    ui_mouse_press(&A, A.mx, A.my, 0);
    ui_mouse_release(&A, A.mx, A.my, 0);
    run_frames(1);
}

static void cmd_moveid(int ln, const char* cmd, const char* p) {
    /* the pointer over a named node, without pressing: the point a later
       double click or drag needs, written relative to the widget that
       owns it rather than in pixels from the top of the window */
    char id[32]; int dx = 0, dy = 0;
    int got = sscanf(p, "%*s %31s %d %d", id, &dx, &dy);
    if (got < 1) { bad_line(ln, p); return; }
    ui_vm* n = node_at(ln, id);
    if (!n) return;
    ui_mouse_move(&A, n->x + dx, n->y + dy);
}

static void cmd_mrec(int ln, const char* cmd, const char* p) {
    /* point at, or click, a part of the dialog by role rather than by pixel. A
       panel that grows when the form grows - the point of building it from the
       rows - moves every box below the one that appeared, so a script written
       against one set of coordinates stops testing what it was written to
       test. */
    char what[16], what0[16] = ""; int idx = 0, dx = 8, dy = 12;
    int got = sscanf(p, "%*s %15s %d %d %d", what0, &idx, &dx, &dy);
    if (got < 1) { bad_line(ln, p); return; }
    /* `mrec 1` names only the row: the path box has one list, so there is no
       part to name. The connect form has a list and a control at the right
       end of each row, so those are named: `mrec conn 2`, `mclick conndel 2`.
       A number in the first slot means a row of the path box; the numbers
       after it are offsets, not the row. */
    if (what0[0] >= '0' && what0[0] <= '9') {
        strcpy(what, "rec");
        if (got >= 2) { int d1 = idx, d2 = dx; idx = atoi(what0); dx = d1; dy = d2; }
        else idx = atoi(what0);
    } else strcpy(what, what0);
    if (A.modal.kind == MODAL_NONE) {
        printf("FAIL line %d: %s with no dialog open\n", ln, cmd); script_fail = 1; return;
    }
    /* A dialog that has not been through a frame has no rectangles of its
       own yet, and the numbers in the struct belong to the dialog that was
       open before. Clicking those lands outside the panel, and outside the
       panel means cancel - which reads as a dialog that closed itself. */
    if (A.modal.ph <= 0) {
        printf("FAIL line %d: %s before the dialog was laid out; "
               "put a frames line after opening it\n", ln, cmd);
        script_fail = 1; return;
    }
    int cx = 0, cy = 0, ok = 0;
    if (!strcmp(what, "type") && idx >= 0 && idx < 2) {
        cx = A.modal.rx[idx] + dx; cy = A.modal.ry + dy; ok = 1;
    } else if (!strcmp(what, "auth") && idx >= 0 && idx < 2) {
        cx = A.modal.ax[idx] + dx; cy = A.modal.ay + dy; ok = 1;
    } else if (!strcmp(what, "enc") && idx >= 0 && idx < 3) {
        cx = A.modal.ex[idx] + dx; cy = A.modal.ey + dy; ok = 1;
    } else if (!strcmp(what, "field") && idx >= 0 && idx < UI_MODAL_MAXF) {
        /* A negative offset counts back from the far edge of the box rather
           than forward from its near one. A box whose width the form changes
           under it - the file box gives room to the Browse button - keeps the
           point: "30 px in from the right end" means the same at both widths,
           where 400 px from the left stops being inside the box at all. */
        const ui_field* ff = &A.modal.f[idx];
        cx = (dx < 0) ? ff->x + ff->w + dx : ff->x + dx;
        cy = (dy < 0) ? ff->y + ff->h + dy : ff->y + dy; ok = 1;
    } else if (!strcmp(what, "rec") && idx >= 0 && idx < A.modal.nRec) {
        /* one of the paths the box is offering, by row rather than by
           pixel: the panel's height depends on how many rows it has */
        cx = A.modal.recX + 24 + dx; cy = A.modal.recY[idx] - 2 + dy; ok = 1;
    } else if (!strcmp(what, "browse")) {
        if (!A.modal.brOn) {
            printf("FAIL line %d: %s: this half of the form has no Browse button\n", ln, cmd);
            script_fail = 1; return;
        }
        cx = A.modal.brX + A.modal.brW / 2 + dx; cy = A.modal.brY + dy; ok = 1;
    } else if (!strcmp(what, "fmode") && idx >= 0 && idx < UI_CONN_FMODE_N) {
        /* one of the two halves of the file-mode selector, by index rather
           than by pixel: New File is 0, Open Existing is 1 */
        cx = A.modal.fx[idx] + dx; cy = A.modal.fy + dy; ok = 1;
    }
    if (!ok) { printf("FAIL line %d: %s: bad part or index '%s' %d\n", ln, cmd, what, idx); script_fail = 1; return; }
    ui_mouse_move(&A, cx, cy);
    if (!strcmp(cmd, "mrec")) return;   /* just the pointer: this is the
                                             row the highlight is for, before
                                             anything has been answered */
    ui_mouse_press(&A, A.mx, A.my, 0);
    if (!strcmp(cmd, "mpress")) return; /* and held: a drag is a press at one
                                             place, a move to another, and a
                                             release that the script names when
                                             it wants the answer */
    ui_mouse_release(&A, A.mx, A.my, 0);
}

static void cmd_dbl(int ln, const char* cmd, const char* p) {
    /* a double click at the current pointer: two releases with no frame
       between them are 0 ms apart on the virtual clock, well inside
       NG_DBLCLICK_MS. The app derives the gesture from its own press
       and release events, so this only works if releases are delivered. */
    ui_mouse_press(&A, A.mx, A.my, 0);
    ui_mouse_release(&A, A.mx, A.my, 0);
    ui_mouse_press(&A, A.mx, A.my, 0);
    ui_mouse_release(&A, A.mx, A.my, 0);
}

static void cmd_wheel(int ln, const char* cmd, const char* p) {
    int dy = 0, dx = 0; sscanf(p, "%*s %d %d", &dy, &dx);
    ui_wheel(&A, A.mx, A.my, dy, dx);
}

static void cmd_key(int ln, const char* cmd, const char* p) {
    int key = 0, mods = 0;
    if (!script_key(p, &key, &mods)) {
        char nm[32] = ""; sscanf(p, "%*s %31s", nm);
        printf("FAIL line %d: unknown key '%s'\n", ln, nm); script_fail = 1; return;
    }
    /* key presses and releases the modifier is still held for: a window
       system delivers the character a key types as a second event, after
       the press and before the release, and that ordering is the only way
       an app can tell Ctrl+0 from a 0 typed on its own. */
    if (mods) mod_events(&A, mods, 1);
    if (!strcmp(cmd, "key")) {
        ui_key(&A, key, mods, 1);
        ui_key(&A, key, mods, 0);
    } else {
        ui_key(&A, key, mods, !strcmp(cmd, "keydown"));
    }
    if (strcmp(cmd, "keydown")) mod_events(&A, mods, 0);   /* up unless the line says it stays down */
}

static void cmd_char(int ln, const char* cmd, const char* p) {
    unsigned cp = 0;
    if (!strncmp(p + 5, "U+", 2)) cp = (unsigned)strtoul(p + 7, NULL, 16);
    else if (p[5] == '\'') cp = (unsigned)(unsigned char)p[6];
    if (cp) ui_char(&A, cp);
}

static void cmd_action(int ln, const char* cmd, const char* p) {
    char nm[32] = ""; sscanf(p, "%*s %31s", nm);
    int act = -1;
    for (int i = 0; uiactions[i].name; i++) if (!strcmp(nm, uiactions[i].name)) act = uiactions[i].act;
    if (act < 0) { printf("FAIL line %d: unknown action '%s'\n", ln, nm); script_fail = 1; return; }
    ui_action(&A, act);
}

static void cmd_type(int ln, const char* cmd, const char* p) {
    /* real typing: every codepoint goes through the same entry point a
       keypress from a window system goes through, which is what makes
       the completion popup open on its own */
    char* q = strchr(p, '"');
    if (!q) { printf("FAIL line %d: type needs a quoted string\n", ln); script_fail = 1; return; }
    q++;
    char* end = strrchr(q, '"'); if (end) *end = 0;
    char buf[8192];
    unescape(q, buf, sizeof(buf));
    for (unsigned char* u = (unsigned char*)buf; *u; ) {
        unsigned cp = *u++;
        int extra = 0;
        if (cp >= 0xF0) extra = 3; else if (cp >= 0xE0) extra = 2;
        else if (cp >= 0xC0) { extra = 1; cp &= 0x1F; } else if (cp >= 0x80) cp &= 0x3F;
        for (int i = 0; i < extra; i++) cp = (cp << 6) | (*u++ & 0x3F);
        ui_char(&A, cp);
    }
}

static void cmd_text(int ln, const char* cmd, const char* p) {
    char* q = strchr(p, '"');
    if (!q) { printf("FAIL line %d: text needs a quoted string\n", ln); script_fail = 1; return; }
    q++;
    char* end = strrchr(q, '"'); if (end) *end = 0;
    char buf[8192];
    unescape(q, buf, sizeof(buf));
    ui_tab* t = ui_cur(&A);
    if (t) { sqlo_ed_set_text(&t->ed, buf); ui_tab_dirty(&A, t); }
}

static void cmd_startup(int ln, const char* cmd, const char* p) {
    /* apply the desktop's launch rule now: saved connections in the browser, or the
       form when there are none. main() calls ui_startup for an unscripted run; a
       script that wants to assert the launch state - a fresh config folder opening
       the form, a seeded one not - calls this, the same function, from the state a
       launch leaves. */
    ui_startup(&A);
}

static void cmd_prof(int ln, const char* cmd, const char* p) {
    int n = 30; sscanf(p, "%*s %d", &n);
    do_prof(n);
}

static void cmd_frames(int ln, const char* cmd, const char* p) {
    int n = 1; sscanf(p, "%*s %d", &n);
    run_frames(n);
}

static void cmd_clock(int ln, const char* cmd, const char* p) {
    /* Put the virtual clock at an exact time and run one frame there. The
       caret blinks on fmod(nowMs, period) - a phase on the clock, not a count
       of frames - so every `frames` and every `shot` above it moves the phase
       the blink assertions read at. Naming the time says what phase is
       tested. */
    double ms = 0.0;
    if (sscanf(p, "%*s %lf", &ms) != 1) { bad_line(ln, p); return; }
    virtualMs = ms;
    ui_frame(&A, virtualMs, NG_FRAME_MS / 1000.0);
}

static void cmd_hudframe(int ln, const char* cmd, const char* p) {
    /* Name the frame the overlay reports. The overlay's numbers come from the
       wall clock, and a screenshot of a wall clock differs between the plain
       and sanitizer builds for reasons unrelated to the pixels. The counters
       below stay real - the batcher counts the same quads in every variant -
       so the picture shows what the overlay measured rather than what it was
       told. The CPU percentage follows from the two named numbers the way the
       live readout's does: cpu ms over frame ms. */
    double fm = 16.67, cm = 8.0;
    if (sscanf(p, "%*s %lf %lf", &fm, &cm) < 2) { bad_line(ln, p); return; }
    A.hudFrames = 1; A.hudAccFrame = fm;
    A.hudMsFrame = fm;
    A.hudPct = fm > 0.0 ? 100.0 * cm / fm : 0.0;
    A.hudWindow = A.nowMs;
}

static void cmd_titlebar(int ln, const char* cmd, const char* p) {
    int v = 1; sscanf(p, "%*s %d", &v);
    A.showTitleBar = v;
}

static void cmd_connect(int ln, const char* cmd, const char* p) {
    do_connect(p + 7);   /* p+7 is the space: do_connect skips it */
}

static void cmd_expect(int ln, const char* cmd, const char* p) {
    char nm[32]; long want = 0;
    if (sscanf(p, "%*s %31s %ld", nm, &want) != 2) { bad_line(ln, p); return; }
    long got = 0;
    if (!stat_value(nm, &got)) {
        printf("FAIL line %d: unknown state '%s' - the assertion checked "
               "nothing\n", ln, nm); script_fail = 1; return;
    }
    if (got != want) {
        printf("FAIL line %d: %s is %ld, expected %ld\n", ln, nm, got, want);
        script_fail = 1;
    }
}

static void cmd_picked(int ln, const char* cmd, const char* p) {
    /* Stand in for the system's file dialog: the name it would have answered,
       handed to ui_conn_picked - the one function the shell's answer goes
       through. Tests the app's half (name arriving, box taking it, too-long
       name refused), not the shell's dialog, which belongs to Windows or a
       desktop with one; the headless build's refusal to pick is itself a path
       the script asserts. */
    char path[NG_PATH_MAX];
    if (sscanf(p, "%*s %319[^\n]", path) != 1) { bad_line(ln, p); return; }
    if (A.modal.kind != MODAL_CONNECT) {
        printf("FAIL line %d: picked with the Connect form closed\n", ln); script_fail = 1; return;
    }
    ui_conn_picked(&A, path);
}

/* ------------------------------------------------ combo in the Connect form ---
   The form's Database box is a real combobox now. Two harness doors:
   `dbpop` hands a list to the same function the frame-boundary poll calls
   when the worker thread's answer arrives (populate + expand, without a
   server), and `clickdb` presses the box, its arrow strip, or a row of the
   open list at the geometry the widget recorded. */
static void cmd_dbpop(int ln, const char* cmd, const char* p) {
    /* dbpop NAME [NAME ...]: the names, newline-joined - the worker's answer
       format. The Connect form must be open on the SQL Server half. */
    if (A.modal.kind != MODAL_CONNECT || A.modal.type != CONN_T_TSQL) {
        printf("FAIL line %d: dbpop with no Connect form on the SQL Server half\n", ln);
        script_fail = 1; return;
    }
    char buf[4096]; size_t used = 0;
    const char* q = p + strlen(cmd);
    for (;;) {
        while (*q == ' ' || *q == '\t') q++;
        if (!*q || *q == '\n' || *q == '\r') break;
        const char* s = q;
        while (*q && *q != ' ' && *q != '\t' && *q != '\n' && *q != '\r') q++;
        size_t l = (size_t)(q - s);
        if (used + l + 2 >= sizeof buf) { printf("FAIL line %d: dbpop list too long\n", ln); script_fail = 1; return; }
        memcpy(buf + used, s, l); used += l;
        buf[used++] = '\n'; buf[used] = 0;
    }
    /* the list handed over is the list of the server the form is addressed to,
       exactly as a worker's answer is - the stamp moves with it, so a walk that
       re-addresses the form afterwards is answered with the new server's turn */
    ui_conn_db_stamp(&A);
    ui_conn_db_applist(&A, buf);
}

static void cmd_expectdblist(int ln, const char* cmd, const char* p) {
    /* The Connect form's Database list, named: `expectdblist stale_b` says the
       list must hold that name, `expectdblist !stale_a` that it must not. The
       list is the server's own answer - the authority this assertion checks -
       and a name from another server's answer is a wrong one. The
       items are the widget's whole item set, filtered or not: what the server
       answered, not what the filter happens to show. */
    ui_modal* m = &A.modal;
    if (m->kind != MODAL_CONNECT) {
        printf("FAIL line %d: expectdblist with no Connect dialog\n", ln);
        script_fail = 1; return;
    }
    ui_combo* c = &m->dbc;
    const char* q = p + strlen(cmd);
    for (;;) {
        while (*q == ' ' || *q == '\t') q++;
        if (!*q || *q == '\n' || *q == '\r') break;
        int want = 1;
        if (*q == '!') { want = 0; q++; }
        char name[NG_NAME_MAX]; int n = 0;
        while (*q && *q != ' ' && *q != '\t' && *q != '\n' && *q != '\r')
            if (n < (int)sizeof name - 1) name[n++] = *q++;
        name[n] = 0;
        int has = 0;
        for (int i = 0; i < c->n; i++)
            if (!strcmp(c->item[i], name)) { has = 1; break; }
        if (has != want) {
            printf("FAIL line %d: expectdblist: the Database list %s '%s' (it holds %d name(s))\n",
                   ln, want ? "does not hold" : "holds", name, c->n);
            script_fail = 1;
        }
    }
}

/* tddb NAME: the tab in front says it is working in database NAME - the one
   word ui_curdb answers. A SQLite file's catalog lists no database node of its
   own ("main" hangs its folders straight off the connection), so the toolbar
   box's fallback list is exactly this name and the box is shut for want of an
   item; naming one gives the box its list - one row - the way a USE would,
   enough for a script to assert the box's own motion without a server. */
static void cmd_tddb(int ln, const char* cmd, const char* p) {
    (void)ln;
    ui_tab* t = ui_cur(&A);
    if (!t) { printf("FAIL: tddb with no tab in front\n"); script_fail = 1; return; }
    const char* q = p + strlen(cmd);
    char name[NG_NAME_MAX] = ""; int n = 0;
    while (*q == ' ') q++;
    while (*q && *q != '\n' && *q != '\r' && n < (int)sizeof name - 1) name[n++] = *q++;
    name[n] = 0;
    if (!name[0]) { printf("FAIL: tddb needs a name\n"); script_fail = 1; return; }
    snprintf(t->db, sizeof t->db, "%s", name);
}

static void cmd_clickdb(int ln, const char* cmd, const char* p) {
    /* clickdb: the box itself. clickdb arrow: the arrow strip - the ask.
       clickdb ROW: the ROW-th row of the open (filtered) list, at the
       rectangle the widget recorded. */
    ui_modal* m = &A.modal;
    if (m->kind != MODAL_CONNECT) {
        printf("FAIL line %d: clickdb with no Connect dialog\n", ln);
        script_fail = 1; return;
    }
    ui_combo* c = &m->dbc;
    int row = -1, arrow = 0;
    const char* q = p + strlen(cmd);
    while (*q == ' ') q++;
    if (*q && *q != '\n' && *q != '\r') {
        if (!strncmp(q, "arrow", 5)) arrow = 1;
        else {
            row = atoi(q);
            if (!c->open || row < 0 || row >= c->nf) {
                printf("FAIL line %d: clickdb %s: the open list has %d row(s)\n", ln, q, c->nf);
                script_fail = 1; return;
            }
        }
    }
    int x, y;
    if (row >= 0) {
        if (row < c->scroll || row >= c->scroll + c->nshow) {
            printf("FAIL line %d: clickdb %d is outside the visible window (scroll=%d nshow=%d)\n",
                   ln, row, c->scroll, c->nshow);
            script_fail = 1; return;
        }
        x = c->lx + c->lw / 2; y = c->ly + (row - c->scroll) * c->rowH + c->rowH / 2;
    }
    else if (arrow)    { x = c->fld.x + c->bw - 8; y = c->fld.y + c->bh / 2; }
    else               { x = c->fld.x + (c->bw - NG_ICON_SIZE - 12) / 2; y = c->fld.y + c->bh / 2; }
    ui_mouse_move(&A, x, y);
    ui_mouse_press(&A, A.mx, A.my, 0);
    ui_mouse_release(&A, A.mx, A.my, 0);
}

static void cmd_expectdisk(int ln, const char* cmd, const char* p) {
    /* A needle inside a file on disk, read right now: the authority a picture
       cannot reach. `expectdisk PATH NEEDLE` fails when the file is missing or
       the needle's bytes are not in it - proof that a database change reached
       the file the moment it was made, with no save step in between. The path
       is the first word; the needle is the rest of the line. */
    const char* q = p + strlen(cmd);
    while (*q == ' ') q++;
    char path[NG_PATH_MAX]; int n = 0;
    while (*q && *q != ' ' && n < (int)sizeof path - 1) path[n++] = *q++;
    path[n] = 0;
    while (*q == ' ') q++;
    char needle[NG_PATH_MAX]; n = 0;
    while (*q && n < (int)sizeof needle - 1) needle[n++] = *q++;
    needle[n] = 0;
    if (!path[0] || !needle[0]) { bad_line(ln, p); return; }
    FILE* f = dat_file_open(path, "rb");
    if (!f) {
        printf("FAIL line %d: no file at '%s'\n", ln, path); script_fail = 1; return;
    }
    /* The files this asserts on are databases the session just made: read the
       whole thing rather than guess where the needle lives. A file too big for
       the buffer is a failure, not a skip - the assertion would check nothing. */
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); printf("FAIL line %d: cannot seek '%s'\n", ln, path); script_fail = 1; return; }
    long sz = ftell(f);
    rewind(f);
    if (sz < 0 || sz > 64 * 1024 * 1024) { fclose(f); printf("FAIL line %d: '%s' is not a file this check can read\n", ln, path); script_fail = 1; return; }
    char* buf = (char*)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); printf("FAIL line %d: out of memory reading '%s'\n", ln, path); script_fail = 1; return; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    /* the search is bytewise, not by string: a database file is full of NUL
       bytes, and strstr would stop at the first one and call the rest of the
       file invisible */
    size_t nlen = strlen(needle);
    int found = 0;
    for (size_t i = 0; nlen && got >= nlen && i + nlen <= got; i++)
        if (memcmp(buf + i, needle, nlen) == 0) { found = 1; break; }
    free(buf);
    if (!found) {
        printf("FAIL line %d: '%s' (%ld bytes) does not hold '%s'\n", ln, path, sz, needle);
        script_fail = 1;
    }
}

static void cmd_expectbak(int ln, const char* cmd, const char* p) {
    /* The hot-exit store, from the inside: `expectbak 3 present` says the
       unsaved folder holds tab 3's backup, `expectbak 3 absent` that it does
       not. The folder is the config directory's own - the one SQLO_CONFIG_DIR
       moves - so a script counts backups without knowing where they live, and
       the claim is the file's presence, not a message on the screen. */
    int id = 0;
    char want[16] = "";
    if (sscanf(p, "%*s %d %15s", &id, want) != 2 ||
        (strcmp(want, "present") && strcmp(want, "absent"))) { bad_line(ln, p); return; }
    char path[NG_PATH_MAX];
    ui_bak_path(&A, id, path, (int)sizeof path, ".sql");
    FILE* f = dat_file_open(path, "rb");
    int present = (f != NULL);
    if (f) fclose(f);
    if (present != !strcmp(want, "present")) {
        printf("FAIL line %d: expectbak: the unsaved folder is %s tab %d's backup\n",
               ln, present ? "there but should not be" : "missing", id);
        script_fail = 1;
    }
}

static void cmd_expectfile(int ln, const char* cmd, const char* p) {
    /* what the Connect form's file box holds, exactly. A screenshot shows a
       name in a box; this says which name, and that a refusal left the box as
       it was rather than half-filled. The whole rest of the line is the name -
       a path may contain a '#', so scripts put their comment above. */
    char want[UI_FIELD_MAX]; rest_of_line(p, cmd, want, sizeof want);
    if (A.modal.kind != MODAL_CONNECT && A.modal.kind != MODAL_PATH) {
        printf("FAIL line %d: expectfile with no form or path box open\n", ln); script_fail = 1; return;
    }
    if (strcmp(A.modal.f[F_FILE].v, want)) {
        printf("FAIL line %d: the file box holds '%s', expected '%s'\n", ln, A.modal.f[F_FILE].v, want);
        script_fail = 1;
    }
}

static void cmd_expectdoc(int ln, const char* cmd, const char* p) {
    /* What the query now holds, exactly. A drop changes a document, and "the
       name went in" is a claim about bytes, not pixels: the caret could be
       misplaced, the qualification wrong, the whole name missing, and a
       screenshot would still look like a window. The whole rest of the line
       is the expected text. */
    const char* e = p + strlen(cmd);
    while (*e == ' ') e++;
    /* Escapes are read the way `text` reads them, because the documents this
       asserts about are written over several lines - a template, a dropped name -
       and a comparison against the raw line would demand a newline that no script
       file can hold inside one command. */
    char want[8192];
    unescape(e, want, sizeof(want));
    ui_tab* t = ui_cur(&A);
    if (!t) { printf("FAIL line %d: expectdoc with no tab\n", ln); script_fail = 1; return; }
    if (strcmp(sqlo_ed_text(&t->ed), want)) {
        printf("FAIL line %d: the query holds '%s', expected '%s'\n", ln,
               sqlo_ed_text(&t->ed), want);
        script_fail = 1;
    }
}

/* expecttabtext IDX "text": what tab IDX holds, exactly - not the tab in front.
   The never-reuse policy is a claim about every tab a script made, not just the
   one being typed in: a later press that wrote into an earlier tab would leave
   the front tab looking right and the walk lying. This door reads the tab the
   script names, so each generated script's bytes are asserted where it stands. */
static void cmd_expecttabtext(int ln, const char* cmd, const char* p) {
    int idx = 0;
    if (sscanf(p, "%*s %d", &idx) != 1) { bad_line(ln, p); return; }
    const char* e = p + strlen(cmd);
    while (*e == ' ' || *e == '\t') e++;
    /* step over the index the way the parser read it */
    while (*e && *e != '\n' && *e != '\r' && *e != ' ' && *e != '\t') e++;
    while (*e == ' ' || *e == '\t') e++;
    char want[8192];
    unescape(e, want, sizeof(want));
    if (idx < 0 || idx >= A.nTab) {
        printf("FAIL line %d: no tab %d (%d open)\n", ln, idx, A.nTab); script_fail = 1; return;
    }
    if (strcmp(sqlo_ed_text(&A.tab[idx].ed), want)) {
        printf("FAIL line %d: tab %d holds '%s', expected '%s'\n", ln, idx,
               sqlo_ed_text(&A.tab[idx].ed), want);
        script_fail = 1;
    }
}

/* expecttabcontains IDX text: text found anywhere in a tab's text. The tail of a
   fetched document - the last line a cut-short fetch would never carry - is what
   a walk asserts with this. The text runs to the end of the line. */
static void cmd_expecttabcontains(int ln, const char* cmd, const char* p) {
    int idx = 0;
    if (sscanf(p, "%*s %d", &idx) != 1) { bad_line(ln, p); return; }
    const char* e = p + strlen(cmd);
    while (*e == ' ' || *e == '\t') e++;
    /* step over the index the way the parser read it */
    while (*e && *e != '\n' && *e != '\r' && *e != ' ' && *e != '\t') e++;
    while (*e == ' ' || *e == '\t') e++;
    char want[2048];
    unescape(e, want, sizeof want);
    if (idx < 0 || idx >= A.nTab) {
        printf("FAIL line %d: no tab %d (%d open)\n", ln, idx, A.nTab); script_fail = 1; return;
    }
    int start = 0, end = 0;
    if (!sqlo_ed_find(&A.tab[idx].ed, want, 0, &start, &end, 1)) {
        printf("FAIL line %d: tab %d text does not contain '%.60s'\n", ln, idx, want);
        script_fail = 1;
    }
}

static void cmd_expectmsg(int ln, const char* cmd, const char* p) {
    /* expectmsg <index> <text>. The messages pane is where a refusal, a count
       and an error all land, and a screenshot of it only proves that some words
       were printed: the sentence itself is the assertion. The text runs to the
       end of the line, because error text has spaces and punctuation. */
    const char* q = p + strlen(cmd);
    while (*q == ' ') q++;
    int idx = atoi(q);
    while (*q && *q != ' ') q++;
    while (*q == ' ') q++;
    ui_tab* t = ui_cur(&A);
    if (!t || idx < 0 || idx >= t->nMsg) {
        printf("FAIL line %d: there is no message %d (%d printed)\n", ln, idx,
               t ? t->nMsg : -1);
        script_fail = 1;
    } else if (strcmp(t->msg[idx].text, q)) {
        printf("FAIL line %d: message %d is '%s', expected '%s'\n", ln, idx,
               t->msg[idx].text, q);
        script_fail = 1;
    }
}

static void cmd_expectseed(int ln, const char* cmd, const char* p) {
    /* The starting name the last Browse click asked the shell for. The picker
       is a system dialog no screenshot can show; what can be pinned is the
       question the app put to it. `<empty>` spells "no starting name given" -
       what the question is when the box holds nothing yet. */
    char want[NG_PATH_MAX]; rest_of_line(p, cmd, want, sizeof want);
    if (!strcmp(want, "<empty>")) want[0] = 0;
    if (strcmp(A.pickSeed, want)) {
        printf("FAIL line %d: Browse asked the shell to start at '%s', expected '%s'\n", ln,
               A.pickSeed, want);
        script_fail = 1;
    }
}

static void cmd_expectroot(int ln, const char* cmd, const char* p) {
    /* The object tree's top node, exactly. It answers "which connection am I
       looking at" without asking, and is not a layout node - the tree is drawn
       from the object list - so no expectlabel reaches it. A screenshot shows
       a word at the top; this says which, and which file or server the root
       names. Rest of the line is the text; see expectfile. */
    char want[NG_NAME_MAX]; rest_of_line(p, cmd, want, sizeof want);
    const char* got = ui_root(&A) ? ui_root(&A)->name : "";
    if (strcmp(got, want)) {
        printf("FAIL line %d: the tree's top node says '%s', expected '%s'\n", ln, got, want);
        script_fail = 1;
    }
}

static void cmd_expectlabel(int ln, const char* cmd, const char* p) {
    /* expectlabel <node id> <text>. A tab that is drawn but mislabelled is a
       tab you cannot choose, and the label is built from the app's state every
       frame - so this is the assertion that says the second answer is named. */
    const char* q = p + strlen(cmd);
    while (*q == ' ') q++;
    const char* e = q; while (*e && *e != ' ') e++;
    char id[VM_ID_MAX] = "";
    if (e - q < (long)sizeof id) memcpy(id, q, (size_t)(e - q));
    while (*e == ' ') e++;
    char want[NG_LABEL_MAX]; int wn = 0;
    while (*e && wn < (int)sizeof(want) - 1) want[wn++] = *e++;
    want[wn] = 0;
    ui_vm* vn = ui_vm_by_id(&A.vm, id);
    if (!vn) { printf("FAIL line %d: expectlabel has no node '%s'\n", ln, id); script_fail = 1; return; }
    if (strcmp(ui_vm_text(vn), want)) {
        printf("FAIL line %d: label '%s' is '%s', expected '%s'\n", ln, id, ui_vm_text(vn), want);
        script_fail = 1;
    }
}

static void cmd_expectcell(int ln, const char* cmd, const char* p) {
    /* expectcell <row> <col 1-based> <text>: what the grid really holds.
       "The second tab is drawn" and "the second tab shows the second answer"
       are different claims, and only this one tells them apart. */
    const char* q = p + strlen(cmd);
    while (*q == ' ') q++;
    int row = atoi(q);
    while (*q && *q != ' ') q++;
    while (*q == ' ') q++;
    int col = atoi(q);
    while (*q && *q != ' ') q++;
    while (*q == ' ') q++;
    char want[NG_LABEL_MAX]; int wn = 0;
    while (*q && wn < (int)sizeof(want) - 1) want[wn++] = *q++;
    want[wn] = 0;
    ui_tab* t = ui_cur(&A);
    dat_result* r = ui_set(t);
    if (!t || row < 0 || row >= r->nrows || col < 1 || col > r->ncols) {
        printf("FAIL line %d: expectcell has no cell %d,%d (%d rows, %d cols)\n",
               ln, row, col, r->nrows, r->ncols);
        script_fail = 1; return;
    }
    const char* got = r->cell[(size_t)row * r->ncols + (col - 1)];
    if (!got || strcmp(got, want)) {
        printf("FAIL line %d: cell %d,%d is '%s', expected '%s'\n", ln, row, col,
               got ? got : "(null)", want);
        script_fail = 1;
    }
}

static void cmd_expectclip(int ln, const char* cmd, const char* p) {
    /* expectclip "...": the clipboard holds exactly this text. The escapes
       (\n \t) unfold the way `text` unfolds them, so a copied multiline cell
       can be asserted in one line - the claim that display folds breaks and
       copy keeps them lives or dies right here. */
    char* q = strchr(p, '"');
    if (!q) { printf("FAIL line %d: expectclip needs a quoted string\n", ln); script_fail = 1; return; }
    q++;
    char* end = strrchr(q, '"'); if (end) *end = 0;
    char want[NG_SQL_MAXLEN];
    unescape(q, want, sizeof want);
    if (strcmp(clipBuf, want)) {
        printf("FAIL line %d: the clipboard does not hold the expected text: clip=\"%s\" want=\"%s\"\n", ln, clipBuf, want);
        script_fail = 1;
    }
}

static void cmd_expectname(int ln, const char* cmd, const char* p) {
    /* expectname tab|path|saved|field <index> <text>. "expect tabs 2" cannot
       say which file landed in which tab, and the tab-strip name is the whole
       point of opening a file - so the name gets asserted, not admired. Same
       for a saved connection: the row's name is what a person reads before
       choosing, and which record it stands for is what gets typed into the
       form. The text runs to end of line: file and database names have
       spaces. */
    const char* q = p + strlen(cmd);
    while (*q == ' ') q++;
    const char* q1 = q; while (*q1 && *q1 != ' ') q1++;
    char what[16] = "";
    if (q1 - q < (long)sizeof what) memcpy(what, q, (size_t)(q1 - q));
    while (*q1 == ' ') q1++;
    const char* q2 = q1; while (*q2 && *q2 != ' ') q2++;
    int idx = atoi(q1);
    const char* q3 = q2; while (*q3 == ' ') q3++;
    char want[NG_PATH_MAX]; int n = 0;
    while (*q3 && n < (int)sizeof(want) - 1) want[n++] = *q3++;
    want[n] = 0;
    const char* got = NULL;
    static char savelab[NG_LABEL_MAX];
    if (!strcmp(what, "tab"))       got = (idx >= 0 && idx < A.nTab) ? A.tab[idx].title : NULL;
    else if (!strcmp(what, "path")) got = (idx >= 0 && idx < A.nTab) ? A.tab[idx].path  : NULL;
    else if (!strcmp(what, "field")) {
        /* what is in one of the dialog's boxes: a saved connection that
           filled the wrong box still looks fine in a screenshot */
        if (A.modal.kind != MODAL_NONE && idx >= 0 && idx < UI_MODAL_MAXF) got = A.modal.f[idx].v;
    }
    else if (!strcmp(what, "dbcombo")) {
        /* the Connect form's Database combobox: the value Connect
           sends as the default database, typed or picked */
        if (A.modal.kind == MODAL_CONNECT) got = A.modal.dbc.fld.v;
    }
    else if (!strcmp(what, "tabdb")) {
        /* the database the tab in front last ran USE against: what
           the toolbar combobox follows when the tab is switched to */
        got = (idx >= 0 && idx < A.nTab) ? A.tab[idx].db : NULL;
    }
    else if (!strcmp(what, "tree")) {
        /* the name on an explorer row. Which connection a row belongs to is
           already asserted by treeown; this says what the row reads, which is
           how "(disconnected)" and a name that is not the saved one get
           caught - a greyed row saying the wrong server is worse than none. */
        if (idx >= 0 && idx < A.nRow) got = A.row[idx]->name;
    }
    else if (!strcmp(what, "detail")) {
        /* the faint note beside a name. For a saved connection that is not
           open, the note is the whole claim being made about it. */
        if (idx >= 0 && idx < A.nRow) got = A.row[idx]->detail;
    }
    else if (!strcmp(what, "tip")) {
        /* what the hover box says. A row that shortens a name has to be able
           to give the whole thing back, and this is the only assertion that
           can tell a full path from a truncated one. */
        ui_vm* t = ui_node(&A, "tiptext");
        if (t && t->textBuf[0]) got = t->textBuf;
    }
    else if (!strcmp(what, "find")) {
        /* the pattern the box holds, which is not the same thing as the
           pattern the last search used - and the point of letting the
           arrows and Backspace reach it is that they change this */
        got = A.findF.v;
    }
    else if (!strcmp(what, "repl")) {
        /* what the replacement box holds. The document is the proof that a
           replace worked; this is the proof that the box took what was typed
           into it, which is the half that fails when a second field on a bar
           is drawn but never wired to the keyboard. */
        got = A.replF.v;
    }
    else if (!strcmp(what, "saved")) {
        /* the name a saved connection is offered under - which is what a
           person reads when choosing one, so it is what gets asserted */
        if (idx >= 0 && idx < A.conns.n) {
            dat_conn_label(&A.conns.r[idx], savelab, sizeof savelab);
            got = savelab;
        }
    }
    if (!got) { printf("FAIL line %d: expectname has no %s %d\n", ln, what, idx); script_fail = 1; return; }
    if (strcmp(got, want)) {
        printf("FAIL line %d: %s[%d] is \"%s\", expected \"%s\"\n", ln, what, idx, got, want);
        script_fail = 1;
    }
}

static void cmd_stat(int ln, const char* cmd, const char* p) {
    /* print one number rather than only comparing it: a script asserts on
       the numbers it wrote down, and writing them down means reading them
       from the build that is right, not guessing them */
    char nm[32] = ""; sscanf(p, "%*s %31s", nm);
    long v = 0;
    if (!stat_value(nm, &v)) { printf("FAIL line %d: unknown statistic '%s' - the "
                                  "assertion checked nothing\n", ln, nm); script_fail = 1; return; }
    printf("stat %s = %ld\n", nm, v);
}

static void cmd_dump(int ln, const char* cmd, const char* p) {
    dump_app();
}

static void cmd_hit(int ln, const char* cmd, const char* p) {
    /* what the input routing sees at a point: the leaf node, and the
       parent chain up to the surface that owns the area */
    int x = 0, y = 0; sscanf(p, "%*s %d %d", &x, &y);
    int i = ui_vm_hit(&A.vm, x, y);
    printf("hit(%d,%d) = %d\n", x, y, i);
    while (i >= 0) {
        printf("  [%d] id=%s tagKind=%d tagIdx=%d vis=%d rect=%d,%d %dx%d\n", i,
               A.vm.n[i].id, A.vm.n[i].tagKind, A.vm.n[i].tagIdx, A.vm.n[i].visible,
               A.vm.n[i].x, A.vm.n[i].y, A.vm.n[i].cw, A.vm.n[i].ch);
        if (i == A.vm.root) break;
        i = A.vm.n[i].parent;
    }
}

static void cmd_ctx(int ln, const char* cmd, const char* p) {
    printf("ctx kind=%d n=%d rect=%d,%d %dx%d openMenu=%d\n", A.ctx.kind, A.ctx.n,
           A.ctx.x, A.ctx.y, A.ctx.w, A.ctx.h, A.openMenu);
    for (int i = 0; i < A.ctx.n; i++)
        printf("  ctx[%d] \"%s\" act=%d key=\"%s\" icon=%d\n", i,
               A.ctx.it[i].label, A.ctx.it[i].act, A.ctx.it[i].key, A.ctx.it[i].icon);
}

static void cmd_inl(int ln, const char* cmd, const char* p) {
    ui_tab* t = ui_cur(&A);
    const char* doc = t ? sqlo_ed_text(&t->ed) : "";
    dat_qctx q;
    memset(&q, 0, sizeof(q));
    if (t) dat_sql_query_context(doc, strlen(doc), (size_t)t->ed.doc.caret, t->ed.dialect, &q);
    printf("inl on=%d n=%d total=%d sel=%d rect=%d,%d %dx%d start=%d end=%d\n",
           A.inl.on, A.inl.n, A.inl.total, A.inl.sel, A.inl.x, A.inl.y, A.inl.w, A.inl.h,
           A.inl.start, A.inl.end);
    printf("qctx kind=%d word='%s' qual='%s' table='%s' nalias=%d caret=%d focus=%d\n",
           (int)q.kind, q.word, q.qualifier, q.table, q.nalias,
           t ? (int)t->ed.doc.caret : -1, A.focus);
    for (int i = 0; i < A.inl.n; i++)
        printf("  inl[%d] \"%s\" detail=\"%s\" kind=%d\n", i, A.inl.it[i].name,
               A.inl.it[i].detail, A.inl.it[i].kind);
    /* what completion would answer right now, even if the popup is shut:
       this distinguishes "nothing matched" from "the popup was closed" */
    if (t) {
        static dat_objref objs[UI_INTELLI_OBJ];
        int nobj = 0, budget = UI_INTELLI_TABLES;
        if (ui_root(&A))
            for (int i = 0; i < ui_root(&A)->nchild && nobj < UI_INTELLI_OBJ; i++)
                ui_intelli_walk(&A, ui_root(&A)->child[i], objs, &nobj, UI_INTELLI_OBJ, 0, &budget);
        q.qualSchema = ui_intelli_is_schema(&q, objs, nobj);
        static dat_cand cand[UI_INTELLI_MAX];
        int tot = dat_sql_complete(&q, objs, nobj, t->ed.dialect, cand, UI_INTELLI_MAX);
        printf("probe objs=%d matches=%d", nobj, tot);
        for (int i = 0; i < tot && i < 6; i++) printf(" %s", cand[i].name);
        printf("\n");
        printf("root children=%d\n", ui_root(&A) ? ui_root(&A)->nchild : -1);
        if (ui_root(&A)) for (int i = 0; i < ui_root(&A)->nchild; i++)
            printf("  root[%d] kind=%d name='%s' nchild=%d\n", i, (int)ui_root(&A)->child[i]->kind,
                   ui_root(&A)->child[i]->name, ui_root(&A)->child[i]->nchild);
    }
}

static void cmd_inlclick(int ln, const char* cmd, const char* p) {
    /* inlclick ROW: press the completion list's own row ROW, the way the
       pointer does - the row's centre off the list's own geometry, the same
       rect the painter reads and the hover math splits. A script that pressed
       a pixel instead would be pressing whatever happens to sit where the
       list hangs, and a door that called the handler would prove the handler,
       not the UI. The press and the release both go through the input layer:
       a pick that consumes only the press is not a click. */
    int row = 0;
    if (sscanf(p, "%*s %d", &row) != 1) { bad_line(ln, p); return; }
    if (!A.inl.on || row < 0 || row >= A.inl.n) {
        printf("FAIL line %d: no completion row %d (list %s, %d row%s)\n",
               ln, row, A.inl.on ? "open" : "shut", A.inl.n,
               A.inl.n == 1 ? "" : "s");
        script_fail = 1; return;
    }
    int lh = ng_text_line_height(A.txt, NG_FONT_UI, NG_UI_FONT_SIZE);
    int rh = ng_max(lh + 6, NG_MENU_ITEM_H);
    int x = A.inl.x + A.inl.w / 2;
    int y = A.inl.y + row * rh + rh / 2;
    ui_mouse_move(&A, x, y);
    ui_mouse_press(&A, A.mx, A.my, 0);
    ui_mouse_release(&A, A.mx, A.my, 0);
    run_frames(1);
}

static void cmd_tree(int ln, const char* cmd, const char* p) {
    for (int i = 0; i < A.nRow; i++)
        printf("tree[%d] depth=%d kind=%d open=%d \"%s\"\n", i, A.row[i]->depth,
               A.row[i]->kind, A.row[i]->expanded, A.row[i]->name);
}

static void cmd_grid(int ln, const char* cmd, const char* p) {
    ui_tab* t = ui_cur(&A);
    if (!t) { printf("no tab\n"); return; }
    printf("cols=%d rows=%d\n", ui_set(t)->ncols, ui_set(t)->nrows);
    {   /* the geometry the grid actually painted with: without these
           numbers a script cannot say "the click landed in column 2" */
        ui_vm* gn = ui_vm_by_id(&A.vm, "results");
        /* headH is the band the column names are painted on, rh the row
           pitch: with these a tool can name the row it is measuring
           instead of pointing at a y guessed from a screenshot */
        printf("  gutter %dpx  headH %dpx  rowH %dpx  pane [%d,%d %dx%d] scrollX=%d scrollY=%d\n",
               (int)A.colW[0], NG_TREE_ROW_H + 4, NG_TREE_ROW_H,
               gn ? gn->x : 0, gn ? gn->y : 0,
               gn ? gn->cw : 0, gn ? gn->ch : 0, A.gridScrollX, A.gridScrollY);
    }
    for (int c = 0; c < ui_set(t)->ncols; c++) printf("  col %d: %s (%dpx)\n", c, ui_set(t)->colName[c], (int)A.colW[c + 1]);   /* colW[0] is the row-number gutter */
    int lim = ui_set(t)->nrows < 8 ? ui_set(t)->nrows : 8;
    for (int r = 0; r < lim; r++) {
        printf("  row %d:", r);
        for (int c = 0; c < ui_set(t)->ncols; c++) printf(" [%s]", ui_set(t)->cell[r * ui_set(t)->ncols + c] ? ui_set(t)->cell[r * ui_set(t)->ncols + c] : "NULL");
        putchar('\n');
    }
}

static void cmd_layout(int ln, const char* cmd, const char* p) {
    ui_vm* rt = ui_vm_by_id(&A.vm, "root");
    if (rt) dump_node(rt, 0); else printf("no layout root\n");
}

static void cmd_tabs(int ln, const char* cmd, const char* p) {
    for (int i = 0; i < A.nTab; i++)
        printf("tab[%d] title=\"%s\" modified=%d ran=%d msgs=%d rows=%d\n", i,
               A.tab[i].title, A.tab[i].modified, A.tab[i].ran, A.tab[i].nMsg, ui_set(&A.tab[i])->nrows);
}

static void cmd_msg(int ln, const char* cmd, const char* p) {
    ui_tab* t = ui_cur(&A);
    if (t) for (int i = 0; i < t->nMsg; i++)
        printf("msg[%d] kind=%d line=%d \"%s\"\n", i, t->msg[i].kind, t->msg[i].line, t->msg[i].text);
}

static void cmd_field(int ln, const char* cmd, const char* p) {
    /* what is actually in a dialog's box. A length is a clue; the string
       is the answer, and a name with a space on the end is a name that
       writes a file nobody can find */
    int i = 0; sscanf(p, "%*s %d", &i);
    if (i < 0 || i >= UI_MODAL_MAXF) { bad_line(ln, p); return; }
    printf("field[%d] foc=%d selRec=%d label=\"%s\" v=\"%s\" len=%d caret=%d a0=%d "
           "view=%d,%d rect=%d,%d %dx%d draw=%d,%d caretX=%d\n",
           i, A.modal.foc, A.modal.selRec, A.modal.f[i].lab, A.modal.f[i].v,
           (int)strlen(A.modal.f[i].v), A.modal.f[i].caret, A.modal.f[i].a0,
           A.modal.f[i].view, A.modal.f[i].viewStart,
           A.modal.f[i].x, A.modal.f[i].y, A.modal.f[i].w, A.modal.f[i].h,
           A.modal.f[i].drawX, A.modal.f[i].drawW, A.modal.f[i].caretX);
}

static void cmd_modalgeo(int ln, const char* cmd, const char* p) {
    /* the panel as the layout placed it. The rows and the lines under
       them are not buttons with ids a `hit` can name, so without these
       numbers a script could only point at a y read off a screenshot. */
    printf("modalgeo px=%d py=%d pw=%d ph=%d by=%d hy=%d labY=%d recY0=%d recH=%d errY=%d f=(%d,%d,%d,%d)\n",
           A.modal.px, A.modal.py, A.modal.pw, A.modal.ph, A.modal.by, A.modal.hy,
           A.modal.recLabY, A.modal.nRec ? A.modal.recY[0] : -1, A.modal.recH, A.modal.errY,
           A.modal.f[F_FILE].x, A.modal.f[F_FILE].y, A.modal.f[F_FILE].w, A.modal.f[F_FILE].h);
}

static void cmd_recents(int ln, const char* cmd, const char* p) {
    /* the list itself, in the order the box shows it: a count proves
       there is one, this proves which path is where */
    printf("recents %d\n", A.nRecent);
    for (int i = 0; i < A.nRecent; i++) printf("  recent[%d] \"%s\"\n", i, A.recent[i]);
}

static void cmd_saved(int ln, const char* cmd, const char* p) {
    /* the connection list as the dialog holds it in memory, in the order it
       is drawn, under the names it draws. A count alone cannot tell a saved
       connection that came back with its fields in the wrong boxes. */
    printf("saved %d file=%s\n", A.conns.n, A.connFile);
    for (int i = 0; i < A.conns.n; i++) {
        char lab[NG_LABEL_MAX];
        dat_conn_label(&A.conns.r[i], lab, sizeof lab);
        printf("  saved[%d] type=%s auth=%s \"%s\"\n", i,
               A.conns.r[i].type == DAT_CONNT_TSQL ? "sqlserver" : "sqlite",
               A.conns.r[i].auth == DAT_CONNA_WIN ? "windows" : "sql", lab);
    }
}

static void cmd_conndump(int ln, const char* cmd, const char* p) {
    /* the file, from the disk, as the last action left it. Everything about
       a saved connection except this byte stream is opinion: a password that
       outlived the session would show up here, and so does a name that was
       written cut in half. */
    static char buf[NG_CONN_FILE_MAX];
    int used = 0;
    if (!A.connFile[0] || dat_file_read(A.connFile, buf, (int)sizeof buf, &used)) {
        printf("conndump: no file at %s\n", A.connFile);
        return;
    }
    printf("conndump %d bytes\n", used);
    for (char* q = strtok(buf, "\n"); q; q = strtok(NULL, "\n")) printf("  |%s\n", q);
}

static void cmd_fill(int ln, const char* cmd, const char* p) {
    /* Put a generated document in the editor. The minimap has to be tested
       against a file longer than the pane - long enough that its rows are
       shorter than a pixel - and pasting five hundred lines of SQL would make
       the script unreadable and the document unknowable. The shape cycles, so
       a script says what the picture should contain: comments, keyword-led
       lines, indented clauses, blank lines, different widths. */
    int n = 100;
    sscanf(p, "%*s %d", &n);
    if (n < 1) n = 1;
    static char fb[200000];
    int off = 0;
    for (int i = 0; i < n && off + 120 < (int)sizeof(fb); i++) {
        switch (i % 8) {
            case 0: off += snprintf(fb + off, sizeof(fb) - off, "-- section %d: what this batch does\n", i / 8); break;
            case 1: off += snprintf(fb + off, sizeof(fb) - off, "SELECT id, name, city, note FROM Person%d\n", i); break;
            case 2: off += snprintf(fb + off, sizeof(fb) - off, "    WHERE name LIKE 'A%%' AND city = 'X%d'\n", i); break;
            case 3: off += snprintf(fb + off, sizeof(fb) - off, "\n"); break;
            case 4: off += snprintf(fb + off, sizeof(fb) - off, "    AND a_longer_condition_name = 'a string literal here'\n"); break;
            case 5: off += snprintf(fb + off, sizeof(fb) - off, "INSERT INTO SomeTableWithAName VALUES (%d, %d, %d, %d, %d);\n", i, i, i, i, i); break;
            case 6: off += snprintf(fb + off, sizeof(fb) - off, "  -- indented comment, short\n"); break;
            /* The eighth shape is a batch separator, now a line with meaning
               rather than one that merely looks like SQL: a picture of a real
               script has GO in it, so the minimap shots show the separator
               drawn in the keyword colour. A script that fills and then
               executes sends about an eighth of its lines at a time. */
            default: off += snprintf(fb + off, sizeof(fb) - off, "GO\n"); break;
        }
    }
    ui_tab* t = ui_cur(&A);
    if (t) { sqlo_ed_set_text(&t->ed, fb); ui_tab_dirty(&A, t); }
}

static void cmd_clickmm(int ln, const char* cmd, const char* p) {
    /* A point in the minimap, named as a percentage of its height. The
       strip's rectangle belongs to the app - it is whatever was painted,
       after the scroll bar took its share - so a script that wrote down
       coordinates of its own would be testing a strip that is not there. */
    if (!A.mmOn) {
        printf("FAIL line %d: %s - no minimap is drawn (the document fits, or the window is too narrow)\n", ln, cmd);
        script_fail = 1; return;
    }
    int pa = 50, pb = 50;
    sscanf(p, "%*s %d %d", &pa, &pb);
    int x = (int)(A.mmX + A.mmW * 0.5f);
    int ya = (int)(A.mmY + A.mmH * (float)pa / 100.0f);
    if (!strcmp(cmd, "clickmm")) {
        ui_mouse_move(&A, x, ya);
        ui_mouse_press(&A, x, ya, 0);
        ui_mouse_release(&A, x, ya, 0);
    } else if (!strcmp(cmd, "pressmm")) {
        ui_mouse_move(&A, x, ya);
        ui_mouse_press(&A, x, ya, 0);
    } else if (!strcmp(cmd, "movemm")) {
        int yb = (int)(A.mmY + A.mmH * (float)pb / 100.0f);
        ui_mouse_move(&A, x, yb);
    } else {
        ui_mouse_release(&A, A.mx, A.my, 0);
    }
}

static void cmd_write(int ln, const char* cmd, const char* p) {
    /* Put a file on disk so a script can read it back through the app's own
       Open. A file-path test that only checks the dialog has tested the
       dialog; this lets the session assert the bytes arrived and the tab kept
       the name.
         write <path> "text"      - literal, with \n escapes
         write <path> -tab        - the current tab's text, as Saved */
    char path[512];
    sscanf(p, "%*s %511s", path);
    const char* arg = strchr(p + 6, ' ');
    while (arg && (*arg == ' ' || *arg == '\t')) arg++;   /* the separator, not the text */
    char* q = arg ? strchr(arg, '"') : NULL;
    const char* txt = 0;
    char* buf = 0;
    if (q) {
        char* end = strrchr(q, '"'); if (end) *end = 0;
        buf = (char*)malloc(strlen(q) + 1);
        unescape(q + 1, buf, strlen(q) + 1);
        txt = buf;
    } else if (arg && !strncmp(arg, "-tab", 4)) {
        ui_tab* t = ui_cur(&A);
        txt = t ? sqlo_ed_text(&t->ed) : "";
    } else { printf("FAIL line %d: write needs a quoted text or -tab\n", ln);
             script_fail = 1; return; }
    if (dat_file_write(path, txt, strlen(txt)))
        printf("FAIL line %d: could not write %s\n", ln, path);
    else printf("wrote %s (%d bytes)\n", path, (int)strlen(txt));
    free(buf);
}

static void cmd_pickopen(int ln, const char* cmd, const char* p) {
    /* The operating system's picker, answered. This build has no shell to ask
       - sqlo_path_pick returns -1 and the app draws its own box - so what is
       exercised is what the app does with a name the picker handed back.
       The name runs to end of line - a path may hold spaces. */
    const char* q = p + strlen(cmd);
    while (*q == ' ') q++;
    char path[NG_PATH_MAX];
    size_t k = strlen(q);
    while (k > 0 && (q[k-1] == '\n' || q[k-1] == '\r' || q[k-1] == ' ')) k--;
    if (k >= sizeof path) k = sizeof path - 1;
    memcpy(path, q, k); path[k] = 0;
    ui_path_picked(&A, !strcmp(cmd, "picksave") ? PATH_ASK_SAVE : PATH_ASK_OPEN, path);
    printf("picked %s %s\n", cmd, path);
}

static void cmd_pickanswer(int ln, const char* cmd, const char* p) {
    /* The name the next picker ask is answered with. The headless build has no
       shell, so the hook host.h offers stands in for one: sqlo_path_pick asks
       headless_pick, which answers with this name and records the mode it was
       asked in - the question `expectpick` reads. A name may hold spaces: it
       runs to end of line. */
    char path[NG_PATH_MAX];
    if (sscanf(p, "%*s %319[^\n]", path) != 1) { bad_line(ln, p); return; }
    size_t k = strlen(path);
    while (k > 0 && (path[k-1] == '\r' || path[k-1] == ' ')) k--;
    path[k] = 0;
    snprintf(pickAnswer, sizeof pickAnswer, "%s", path);
    pickAnswerRc = 1;
    printf("pickanswer %s\n", pickAnswer);
}

static void cmd_expectpick(int ln, const char* cmd, const char* p) {
    /* The question the last Browse click asked the shell, by name: save, open,
       db (an open carrying the database filter) or dbsave (a save carrying it).
       The picker itself is a system dialog no screenshot can show; what can be
       pinned is the question the app put to it - which of the four, and for the
       Connect form's selector that question is the selector's whole answer. */
    char want[16];
    if (sscanf(p, "%*s %15s", want) != 1) { bad_line(ln, p); return; }
    int w = -1;
    if (!strcmp(want, "save")) w = SQLO_PICK_SAVE;
    else if (!strcmp(want, "open")) w = SQLO_PICK_OPEN;
    else if (!strcmp(want, "db")) w = SQLO_PICK_DB;
    else if (!strcmp(want, "dbsave")) w = SQLO_PICK_DB_SAVE;
    else {
        printf("FAIL line %d: expectpick wants save, open, db or dbsave\n", ln);
        script_fail = 1; return;
    }
    if (pickAskMode != w) {
        printf("FAIL line %d: the last Browse ask was mode %d, expected '%s'\n", ln,
               pickAskMode, want);
        script_fail = 1;
    }
}

static void cmd_remove(int ln, const char* cmd, const char* p) {
    /* Take a file off the disk. A path the session has used can stop
       being there - a mount gone, a folder cleaned by hand - and the box
       that offers it has to answer that in the box. */
    char path[512];
    if (sscanf(p, "%*s %511s", path) != 1) { printf("FAIL line %d: remove needs a path\n", ln); script_fail = 1; return; }
    printf("remove %s -> %d\n", path, remove(path));
}

static void cmd_mkdir(int ln, const char* cmd, const char* p) {
    /* A script that saves a file needs a folder to save it into. The
       scratch folder is deleted before each run, so a script that assumed
       it existed would be asserting about a machine it does not have. The
       failure cases still name a folder this command does not create. */
    char dir[512];
    if (sscanf(p, "%*s %511s", dir) != 1) { printf("FAIL line %d: mkdir needs a path\n", ln); script_fail = 1; return; }
    mkdir_p(dir);
    printf("mkdir %s\n", dir);
}

static void cmd_shot(int ln, const char* cmd, const char* p) {
    char nm[64] = "frame"; sscanf(p, "%*s %63s", nm);
    /* a shot is a picture of the settled interface: let the popup ramps that
       are still running land first. */
    shot_settle();
    run_frames(1);
    take_shot(nm);
}

static void cmd_shotq(int ln, const char* cmd, const char* p) {
    /* shot without the baseline line and without the settle: the picture is
       of the frame just run, and the ramp's own motion is the subject - the
       transitions-off walk compares a frame against a later frame of the same
       run, and a settling `shot` would let the ramp land before either
       picture is taken. The pictures belong to this run's expectpix
       comparison, not to the session's shot baseline. */
    char nm[64] = "frame";
    if (sscanf(p, "%*s %63s", nm) != 1) { bad_line(ln, p); return; }
    run_frames(1);
    take_shot_ex(nm, 1);
}

/* The results grid is the one place in the interface where content is
   legitimately wider than its container: scrolled sideways, every column past
   the viewport hangs on the clip stack alone. A backend that sets a wrong
   scissor rect, or one that ignores it, paints those columns over the explorer
   and the splitter beside the pane, or rows above the pane. A shot hashes the whole frame
   and only a human reads it; this reads the frame back and fails on any
   pixel brighter than the pane's dark neighbours in a 6 px band hugging each
   edge of the pane (an edge the pane runs to the window on is skipped).
   Dark background, splitter and border all sum well under the threshold; a
   leaked glyph never does. */
static void cmd_expectgridclip(int ln, const char* cmd, const char* p) {
    (void)cmd; (void)p;
    ui_vm* n = ui_vm_by_id(&A.vm, "results");
    if (!n) { printf("FAIL line %d: expectgridclip with no results pane\n", ln); script_fail = 1; return; }
    ng_gpu_flush(&H.gpu);
    size_t npix = (size_t)H.pxW * (size_t)H.pxH * 4;
    unsigned char* buf = (unsigned char*)malloc(npix);
    if (!buf) { printf("FAIL line %d: expectgridclip OOM\n", ln); script_fail = 1; return; }
    ng_gpu_readback(&H.gpu, H.pxW, H.pxH, buf);
    int bad = 0, worst = 0, wx = 0, wy = 0;
    /* Four bands hugging the pane: left, right, above and below. The band
       above the pane box is checked too: a runtime that drops the scissor
       state (wined3d does) leaks grid rows upward first, even with a correct
       scissor rect set. */
    for (int pass = 0; pass < 4; pass++) {
        int bx0, bx1, y0, y1;
        if (pass == 0) {              /* left  */
            bx0 = (int)n->x - 6; bx1 = (int)n->x;
            y0 = (int)n->y + 2; y1 = (int)(n->y + n->ch) - 2;
        } else if (pass == 1) {       /* right */
            bx0 = (int)(n->x + n->cw); bx1 = bx0 + 6;
            y0 = (int)n->y + 2; y1 = (int)(n->y + n->ch) - 2;
            if (bx0 >= H.pxW) continue; /* the pane runs to the window edge */
        } else if (pass == 2) {       /* above */
            bx0 = (int)n->x + 2; bx1 = (int)(n->x + n->cw) - 2;
            y0 = (int)n->y - 6; y1 = (int)n->y;
        } else {                      /* below */
            bx0 = (int)n->x + 2; bx1 = (int)(n->x + n->cw) - 2;
            y0 = (int)(n->y + n->ch); y1 = y0 + 6;
            if (y0 >= H.pxH) continue; /* the pane runs to the window edge */
        }
        if (bx0 < 0) bx0 = 0;
        if (y0 < 0) y0 = 0;
        if (bx1 > H.pxW) bx1 = H.pxW;
        if (y1 > H.pxH) y1 = H.pxH;
        for (int y = y0; y < y1; y++)
            for (int x = bx0; x < bx1; x++) {
                unsigned char* q = buf + ((size_t)y * (size_t)H.pxW + (size_t)x) * 4;
                int s = q[0] + q[1] + q[2];
                if (s > worst) { worst = s; wx = x; wy = y; }
                if (s > 380) bad++;
            }
    }
    free(buf);
    if (bad) {
        printf("FAIL line %d: expectgridclip: %d px in the bands around the grid "
               "box are brighter than its neighbours (brightest %d at %d,%d) - "
               "the grid drew outside its clip\n", ln, bad, worst, wx, wy);
        script_fail = 1;
    } else {
        printf("expectgridclip: clean, %dx%d pane\n", (int)n->cw, (int)n->ch);
    }
}

static void cmd_expectselband(int ln, const char* cmd, const char* p) {
    /* expectselband <row> none      - no selection highlight on this visible editor row
       expectselband <row> <x0> <x1> - the highlight spans exactly this absolute
       screen-x range (a few px of slack: a glyph inked over an edge shaves it)

       A selection's endpoints are document bytes, so the highlight is the only
       place a scroll-relative transform can show up. This reads the frame back
       and says where the highlight really is. */
    (void)cmd;
    sqlo_app* a = &A;
    ui_tab* t = (A.cur >= 0 && A.cur < A.nTab) ? &A.tab[A.cur] : NULL;
    ui_vm* n = ui_vm_by_id(&A.vm, "editor");
    if (!t || !n) { printf("FAIL line %d: expectselband needs a tab and an editor\n", ln); script_fail = 1; return; }
    /* p is the whole line, command word included */
    const char* sp = p;
    while (*sp && *sp != ' ' && *sp != '\t') sp++;
    while (*sp == ' ' || *sp == '\t') sp++;
    char* end = NULL;
    long rowL = strtol((char*)sp, &end, 10);
    if (end == sp) {
        printf("FAIL line %d: expectselband needs a row and none|x0 x1\n", ln); script_fail = 1; return;
    }
    int row = (int)rowL;
    sp = end;
    while (*sp == ' ' || *sp == '\t') sp++;
    int wantnone = (!strncmp(sp, "none", 4));
    int x0 = 0, x1 = 0;
    if (!wantnone && sscanf(sp, "%d %d", &x0, &x1) != 2) {
        printf("FAIL line %d: expectselband wants none or two x values\n", ln); script_fail = 1; return;
    }
    ng_gpu_flush(&H.gpu);
    size_t npix = (size_t)H.pxW * (size_t)H.pxH * 4;
    unsigned char* buf = (unsigned char*)malloc(npix);
    if (!buf) { printf("FAIL line %d: expectselband OOM\n", ln); script_fail = 1; return; }
    ng_gpu_readback(&H.gpu, H.pxW, H.pxH, buf);
    int lh = t->ed.lineH > 0 ? t->ed.lineH : 1;
    int y0 = (int)n->y + row * lh + 1, y1 = (int)n->y + (row + 1) * lh - 1;
    int xa = (int)n->x + t->ed.gutterW + 1;
    /* The strip sits over the text column's right edge; a highlight never
       belongs under it, and its pixels are not the selection's. */
    int xb = (a->mmOn && (int)a->mmX > xa) ? (int)a->mmX : (int)(n->x + n->cw);
    int lo = -1, hi = -1, cnt = 0;
    if (y0 < 0 || y1 >= H.pxH || xb > H.pxW) {
        free(buf);
        printf("FAIL line %d: expectselband row %d is off-frame\n", ln, row); script_fail = 1; return;
    }
    /* A highlight is a wide rectangle; a glyph's antialiased edge can pass for
       its colour at a single pixel, and a glyph's ink can cover a band's middle
       row at the rectangle's very edge. So: scan every row of the band, keep
       runs of four or more matched pixels, and take their union. Stray edge
       pixels cannot fail a claim; glyph ink cannot hide a real edge. */
    for (int y = y0; y <= y1; y++) {
        int runS = -1;
        for (int x = xa; x <= xb; x++) {
            int m = 0;
            if (x < xb) {
                unsigned char* q = buf + ((size_t)y * (size_t)H.pxW + (size_t)x) * 4;
                m = (abs(q[0] - th_sel.r) <= 10 && abs(q[1] - th_sel.g) <= 10 && abs(q[2] - th_sel.b) <= 10) ||
                    (abs(q[0] - th_sel.b) <= 10 && abs(q[1] - th_sel.g) <= 10 && abs(q[2] - th_sel.r) <= 10);
            }
            if (m && runS < 0) runS = x;
            if (!m && runS >= 0) {
                if (x - runS >= 4) {
                    if (lo < 0) lo = runS;
                    hi = x - 1;
                    cnt += x - runS;
                }
                runS = -1;
            }
        }
    }
    free(buf);
    if (wantnone) {
        if (cnt) { printf("FAIL line %d: expectselband: row %d carries %d highlight px (x %d..%d) where none belong\n", ln, row, cnt, lo, hi); script_fail = 1; }
        else printf("expectselband: row %d clean\n", row);
        return;
    }
    if (cnt && abs(lo - x0) <= 3 && abs(hi - x1) <= 3) { printf("expectselband: row %d highlight %d..%d\n", ln, lo, hi); return; }
    printf("FAIL line %d: expectselband: row %d highlight is %s (x %d..%d, %d px), expected %d..%d\n",
           ln, row, cnt ? "misplaced" : "missing", lo, hi, cnt, x0, x1);
    script_fail = 1;
}

static void cmd_msgadd(int ln, const char* cmd, const char* p) {
    /* msgadd <kind> "text": put a message in the pane the way the executor does,
       through ui_msg_add. The pane's multiline shape (a server error's header and
       body) is otherwise TDS-only, and the SQLite session cannot summon one; this
       feeds the same append the pane itself uses, so selection, hit test and copy
       are exercised on text that really carries newlines. */
    const char* q = p + strlen(cmd);
    while (*q == ' ') q++;
    int kind = (int)strtol(q, (char**)&q, 10);
    while (*q == ' ') q++;
    char* qs = strchr(q, '"');
    if (!qs) { printf("FAIL line %d: msgadd needs a quoted string\n", ln); script_fail = 1; return; }
    char* end = strrchr(qs + 1, '"'); if (end) *end = 0;
    char buf[NG_MSG_MAX];
    unescape(qs + 1, buf, sizeof buf);
    ui_msg_add(&A, buf, kind);
}

/* ------------------------------------------------ combo demo ---
   The reusable combobox (libs/ui/ui_combobox.h) lives in the Connect form and
   the toolbar; the coverage path is a test-only VM: one node the script raises
   with `combodemo`, drawn and driven by the widget library itself. The node is
   an overlay, so raising it moves no other pixel. */
static const char* ComboItems[] = { "alpha", "beta", "gamma", "delta", "edison", "foxglove" };
/* The long list: more rows than UI_COMBO_MAXSHOW, so the script can
   scroll the capped window and pick a row the scroll revealed. */
static const char* ComboBigItems[] = { "alpha", "bravo", "charlie", "delta", "echo",
                                       "foxtrot", "golf", "hotel", "india", "juliet",
                                       "kilo", "lima" };
static int ComboPicks;                 /* how many times onSelect fired */
static int ComboLast = -1;

/* The popup ramps run on the app's clock, and a script's frame counts can be
   shorter than a ramp - a shot taken inside one catches the surface
   mid-reveal. A shot is a picture of the settled interface, so before one is
   taken the harness walks frames until every ramp on screen has landed: the
   same quiescence the desktop's shot gate waits for (main_desktop.c), read
   off the animation state instead of hashed pixels because the caret blinks
   forever, with a ceiling so a ramp that never lands cannot hang the run. The
   walk is on the virtual clock, so the frames a script sees are the same every
   run, and a script that is already settled pays nothing. */
static void shot_settle(void) {
    for (int i = 0; i < 32; i++) {
        int busy = 0;
        if (A.openMenu >= 0) {
            const ui_vm* d = &A.vm.n[A.openMenu];
            if (d->anim.active && ng_expand_q(&d->anim, A.nowMs) < 256) busy = 1;
        }
        if (A.ctx.kind != CTX_NONE) {
            if (A.ctx.anim.active && ng_expand_q(&A.ctx.anim, A.nowMs) < 256) busy = 1;
            if (A.ctx.subOf >= 0 && A.ctx.subAnim.active &&
                ng_expand_q(&A.ctx.subAnim, A.nowMs) < 256) busy = 1;
        }
        if (A.toolDb.anim.active && ng_expand_q(&A.toolDb.anim, A.nowMs) < 256) busy = 1;
        if (A.modal.dbc.anim.active && ng_expand_q(&A.modal.dbc.anim, A.nowMs) < 256) busy = 1;
        if (Combo.anim.active && ng_expand_q(&Combo.anim, A.nowMs) < 256) busy = 1;
        /* The dialog's grow-from-center ramp and the tree's expand reveal
           settle the same way - a shot of a dialog or of a
           freshly opened branch is a picture of the settled interface.
           The connect form's segmented pills slide on the same ramp but are
           NOT waited for: shot_settle's walk is virtual frames, and scripts
           that count frames against a later assertion (the caret's blink
           phase in box.script) would move if the walk did. A pill caught
           mid-slide is a deterministic picture of a deterministic clock.
           The dialog's height ramp rides a pill slide (same t0, same q), so
           it is not waited for either - a shot inside it is the same kind of
           deterministic picture. */
        if (A.modal.kind != MODAL_NONE && A.modal.anim.active &&
            ng_expand_q(&A.modal.anim, A.nowMs) < 256) busy = 1;
        if (A.treeAnim.active && ng_expand_q(&A.treeAnim, A.nowMs) < 256) busy = 1;
        if (!busy) return;
        run_frames(1);
    }
}

static void combo_demo_pick(ui_combo* c, int idx) {
    (void)c;
    ComboPicks++; ComboLast = idx;
}
static void combo_demo_draw(ui_vm* n, void* app) {
    sqlo_app* a = (sqlo_app*)app;
    ui_combo* c = (ui_combo*)n->tag;
    /* the list's expand ramp reads the host's clock off the widget, and the
       harness owns no ui_frame stamp for a demo box: stamp it here,
       every frame the box is drawn. */
    c->nowMs = a->nowMs;
    /* the layout reads the placed rectangle and records the list geometry the
       click paths read back; the caret is held solid - the harness owns no
       blink clock, and a shot of an editable box should show its caret */
    ui_combo_layout(a->txt, a->spr, c, n->x, n->y, n->cw, n->ch);
    ui_combo_paint(a->gpu, a->txt, a->spr, c, 1);
}
static void combo_demo_click(ui_vm* n, int mx, int my, int press) {
    (void)press;
    ui_combo_click((ui_combo*)n->tag, mx, my);
}

static void cmd_combodemo(int ln, const char* cmd, const char* p) {
    /* combodemo [plain] [border] [panel] [big] [off]. The demo is editable by
       default (the typing coverage needs it); `plain` strips both optional
       behaviours, `border` puts the focus border back on a plain box, `panel`
       wears the toolbar-toned background, `big` hands it the long list (more
       rows than fit, the scroll coverage), `off` hides the node and releases
       the keyboard. */
    unsigned flags = UI_COMBO_EDITABLE;
    int off = 0, big = 0;
    const char* q = p + strlen(cmd);
    for (;;) {
        while (*q == ' ' || *q == '\t') q++;
        if (!*q || *q == '\n' || *q == '\r') break;
        const char* s = q;
        while (*q && *q != ' ' && *q != '\t' && *q != '\n' && *q != '\r') q++;
        char tok[16]; int tn = (int)(q - s);
        if (tn >= (int)sizeof tok) tn = (int)sizeof tok - 1;
        memcpy(tok, s, (size_t)tn); tok[tn] = 0;
        if (!strcmp(tok, "plain"))       flags &= ~(UI_COMBO_EDITABLE | UI_COMBO_FOCUS_BORDER);
        else if (!strcmp(tok, "editable")) flags |= UI_COMBO_EDITABLE;
        else if (!strcmp(tok, "border"))  flags |= UI_COMBO_FOCUS_BORDER;
        else if (!strcmp(tok, "panel"))   flags |= UI_COMBO_PANEL_BG;
        else if (!strcmp(tok, "big"))     big = 1;
        else if (!strcmp(tok, "off"))     off = 1;
        else {
            printf("FAIL line %d: combodemo: unknown token '%s'\n", ln, tok);
            script_fail = 1; return;
        }
    }
    ui_vm* n = ui_vm_by_id(&A.vm, "demo.combo");
    if (off) {
        if (n) n->visible = 0;
        ui_combo_close(&Combo);
        A.combo = NULL;
        if (A.focus == UI_FOCUS_COMBO) A.focus = UI_FOCUS_EDITOR;
        return;
    }
    ui_combo_init(&Combo, big ? (const char* const*)ComboBigItems
                              : (const char* const*)ComboItems,
                  big ? (int)(sizeof ComboBigItems / sizeof ComboBigItems[0])
                      : (int)(sizeof ComboItems / sizeof ComboItems[0]),
                  combo_demo_pick, flags);
    ComboPicks = 0; ComboLast = -1;
    if (!n) {
        /* below the toolbar, in window coordinates: an overlay takes no room in
           the flow, so no other node moves when the demo appears */
        int i = ui_vm_add_abs(&A.vm, A.vm.root, "demo.combo",
                              420, NG_MENUBAR_H + NG_TOOLBAR_H + 10, 220, 26);
        if (i < 0) { printf("FAIL line %d: combodemo: no node slot\n", ln); script_fail = 1; return; }
        n = &A.vm.n[i];
        n->onDraw = combo_demo_draw; n->onClick = combo_demo_click;
        n->interactive = 1; n->tag = &Combo; n->tagKind = TAGK_COMBO;
        n->clip = 0;                    /* the list hangs below the node: clipping
                                           to the node would cut it off */
        n->tip = "combobox demo";
    }
    n->visible = 1;
}

static void cmd_comboclick(int ln, const char* cmd, const char* p) {
    /* comboclick: the box itself. comboclick ROW: the ROW-th row of the open
       (filtered) list, at the rectangle the widget recorded - a script that
       names a row survives the list moving or the filter narrowing. */
    int row = -1;
    const char* q = p + strlen(cmd);
    while (*q == ' ') q++;
    if (*q && *q != '\n' && *q != '\r') {
        row = atoi(q);
        if (!A.combo || !A.combo->open) {
            printf("FAIL line %d: comboclick %d with no open combobox list\n", ln, row);
            script_fail = 1; return;
        }
        if (row < 0 || row >= A.combo->nf) {
            printf("FAIL line %d: the open list has %d row(s); row %d was asked for\n",
                   ln, A.combo->nf, row);
            script_fail = 1; return;
        }
    }
    int x, y;
    if (row < 0) {
        /* the box's own rectangle, from the node: the widget's copy is only
           filled once the press has handed it over */
        ui_vm* n = ui_vm_by_id(&A.vm, "demo.combo");
        if (!n || !n->visible) {
            printf("FAIL line %d: comboclick with no demo.combo node\n", ln);
            script_fail = 1; return;
        }
        x = n->x + 24; y = n->y + n->ch / 2;
    } else {
        x = A.combo->lx + A.combo->lw / 2;
        if (row < A.combo->scroll || row >= A.combo->scroll + A.combo->nshow) {
            printf("FAIL line %d: comboclick %d is outside the visible window (scroll=%d nshow=%d)\n",
                   ln, row, A.combo->scroll, A.combo->nshow);
            script_fail = 1; return;
        }
        y = A.combo->ly + (row - A.combo->scroll) * A.combo->rowH + A.combo->rowH / 2;
    }
    ui_mouse_move(&A, x, y);
    ui_mouse_press(&A, A.mx, A.my, 0);
    ui_mouse_release(&A, A.mx, A.my, 0);
}

static void cmd_expectcombo(int ln, const char* cmd, const char* p) {
    /* expectcombo open=1 sel=2 hover=-1 nf=6 focus=1 picks=1 text=gamma: the
       widget's state, asserted by the numbers the widget itself keeps - the
       same contract the Connect form's host reads. The bare token `modal` points
       the assertion at the Connect form's Database combobox instead of the
       demo's; `n=` (items held) and `foc=` (the form's ring is on
       the box) belong to that target. */
    int wOpen = -1, wSel = -1, wHover = -1, wNf = -1, wFocus = -1, wPicks = -1, wN = -1;
    int wScroll = -1, haveScroll = 0;
    int modal = 0, tool = 0;
    char wText[UI_FIELD_MAX] = ""; int haveText = 0;
    const char* q = p + strlen(cmd);
    for (;;) {
        while (*q == ' ' || *q == '\t') q++;
        if (!*q || *q == '\n' || *q == '\r') break;
        const char* s = q;
        while (*q && *q != ' ' && *q != '\t' && *q != '\n' && *q != '\r') q++;
        char tok[64]; int tn = (int)(q - s);
        if (tn >= (int)sizeof tok) tn = (int)sizeof tok - 1;
        memcpy(tok, s, (size_t)tn); tok[tn] = 0;
        if (!modal && !tool && !strchr(tok, '=') && !strcmp(tok, "modal")) { modal = 1; continue; }
        if (!modal && !tool && !strchr(tok, '=') && !strcmp(tok, "tool")) { tool = 1; continue; }
        char* eq = strchr(tok, '=');
        if (!eq) { printf("FAIL line %d: expectcombo: '%s' is not key=value\n", ln, tok); script_fail = 1; return; }
        *eq = 0;
        const char* v = eq + 1;
        if (!strcmp(tok, "open"))       wOpen = atoi(v);
        else if (!strcmp(tok, "sel"))   wSel = atoi(v);
        else if (!strcmp(tok, "hover")) wHover = atoi(v);
        else if (!strcmp(tok, "nf"))    wNf = atoi(v);
        else if (!strcmp(tok, "n"))     wN = atoi(v);
        else if (!strcmp(tok, "focus")) wFocus = atoi(v);
        else if (!strcmp(tok, "foc"))   wFocus = atoi(v);
        else if (!strcmp(tok, "picks")) wPicks = atoi(v);
        else if (!strcmp(tok, "scroll")) { wScroll = atoi(v); haveScroll = 1; }
        else if (!strcmp(tok, "text"))  { snprintf(wText, sizeof wText, "%s", v); haveText = 1; }
        else { printf("FAIL line %d: expectcombo: unknown key '%s'\n", ln, tok); script_fail = 1; return; }
    }
    ui_combo* c = modal ? &A.modal.dbc : (tool ? &A.toolDb : &Combo);
    if (wOpen >= 0 && c->open != wOpen) { printf("FAIL line %d: combo open=%d, expected %d\n", ln, c->open, wOpen); script_fail = 1; }
    if (wSel >= 0 && c->sel != wSel) { printf("FAIL line %d: combo sel=%d, expected %d\n", ln, c->sel, wSel); script_fail = 1; }
    if (wHover >= 0 && c->hover != wHover) { printf("FAIL line %d: combo hover=%d, expected %d\n", ln, c->hover, wHover); script_fail = 1; }
    if (wNf >= 0 && c->nf != wNf) { printf("FAIL line %d: combo nf=%d, expected %d\n", ln, c->nf, wNf); script_fail = 1; }
    if (haveScroll && c->scroll != wScroll) { printf("FAIL line %d: combo scroll=%d, expected %d\n", ln, c->scroll, wScroll); script_fail = 1; }
    if (wN >= 0 && c->n != wN) { printf("FAIL line %d: combo n=%d, expected %d\n", ln, c->n, wN); script_fail = 1; }
    if (wFocus >= 0) {
        int has = modal ? (A.modal.foc == F_DB) : (A.focus == UI_FOCUS_COMBO);
        if (has != (wFocus != 0)) { printf("FAIL line %d: combo focus=%d, expected %d\n", ln, has, wFocus); script_fail = 1; }
    }
    if (wPicks >= 0 && !modal && !tool && ComboPicks != wPicks) { printf("FAIL line %d: combo picks=%d, expected %d (last=%d)\n", ln, ComboPicks, wPicks, ComboLast); script_fail = 1; }
    if (haveText && strcmp(c->fld.v, wText)) { printf("FAIL line %d: combo text='%s', expected '%s'\n", ln, c->fld.v, wText); script_fail = 1; }
}


/* tbrow N: pick row N of the toolbar combobox's open list. The
   list is an overlay drawn over the window, so the pick is a real press and
   release at the row's coordinates - the same path a pointer takes. The press
   on the box that opened the list must have left a->combo pointing at the
   toolbar's box - the node's tag is the combobox - and stamps nothing itself. */
static void cmd_tbrow(int ln, const char* cmd, const char* p) {
    int row = atoi(p + strlen(cmd));
    ui_combo* c = &A.toolDb;
    if (!c->open || row < 0 || row >= c->nf) {
        printf("FAIL line %d: tbrow %d: the toolbar list is %s (%d row(s))\n",
               ln, row, c->open ? "open" : "shut", c->nf);
        script_fail = 1; return;
    }
    int x = c->lx + c->lw / 2;
    /* the row's place in the window the scroll shows: an absolute row number
       only names a pixel while the scroll reveals it */
    if (row < c->scroll || row >= c->scroll + c->nshow) {
        printf("FAIL line %d: tbrow %d is outside the visible window (scroll=%d nshow=%d)\n",
               ln, row, c->scroll, c->nshow);
        script_fail = 1; return;
    }
    int y = c->ly + (row - c->scroll) * c->rowH + c->rowH / 2;
    ui_mouse_move(&A, x, y);
    ui_mouse_press(&A, A.mx, A.my, 0);
    ui_mouse_release(&A, A.mx, A.my, 0);
}

/* comboscroll LINES: the wheel at the open list's own rectangle -
   the pointer is moved onto the list first, because the wheel reads the point
   it is over, and a script should not have to know where the list hangs. */
static void cmd_comboscroll(int ln, const char* cmd, const char* p) {
    int lines = atoi(p + strlen(cmd));   /* the rest of the line: the command
                                            token itself is not a number */
    if (!A.combo || !A.combo->open) {
        printf("FAIL line %d: comboscroll %d with no open combobox list\n", ln, lines);
        script_fail = 1; return;
    }
    ui_mouse_move(&A, A.combo->lx + A.combo->lw / 2,
                  A.combo->ly + A.combo->rowH / 2);
    ui_wheel(&A, A.mx, A.my, lines, 0);
}

/* The NAME argument of an explorer verb: skip leading spaces, read up to the
   end of the line, return the bytes written. Every tree verb names its row the
   same way, and the name is read the same way here so the verbs cannot disagree
   about what a script's line says. */
static int tree_verb_name(const char* p, char* want, int cap) {
    while (*p == ' ') p++;
    int n = 0;
    while (*p && *p != '\n' && *p != '\r' && n < cap - 1) want[n++] = *p++;
    want[n] = 0;
    return n;
}

/* The explorer row named NAME: the first row whose name matches, or -1 with a
   FAIL line. The search reads the rows as they are - a verb that needs a fresh
   layout flattens before asking, and expecttreeopen asks its own question of
   the occurrences, so it keeps its own search. */
static int tree_row_named(int ln, const char* want) {
    for (int i = 0; i < A.nRow; i++)
        if (A.row[i] && A.row[i]->name[0] && !strcmp(A.row[i]->name, want)) return i;
    printf("FAIL line %d: no explorer row named '%s'\n", ln, want);
    script_fail = 1;
    return -1;
}

/* expecttreedb NAME: the explorer's row named NAME is selected and expanded -
   what a connect that named a database, or a combobox pick, leaves behind. The
   name runs to end of line. */
static void cmd_expecttreedb(int ln, const char* cmd, const char* p) {
    (void)cmd;
    char want[NG_NAME_MAX];
    tree_verb_name(p + strlen("expecttreedb"), want, (int)sizeof want);
    int found = tree_row_named(ln, want);
    if (found < 0) return;
    if (A.treeSel != found) {
        printf("FAIL line %d: row '%s' is not selected (treeSel=%d, row %d)\n",
               ln, want, A.treeSel, found); script_fail = 1;
    }
    if (!A.row[found]->expanded) {
        printf("FAIL line %d: row '%s' is not expanded\n", ln, want); script_fail = 1;
    }
}

/* expecttreesel NAME: the explorer row named NAME is the marked one - the mark a
   tab switch restores for the connection it belongs to. expecttreedb asks the
   same question of a database row; this is the door for any row, and it asserts
   by name rather than by row number: the row a connection's tree comes back to
   is the mark itself, and a row index would only prove the arithmetic that
   found it. */
static void cmd_expecttreesel(int ln, const char* cmd, const char* p) {
    (void)cmd;
    char want[NG_NAME_MAX];
    tree_verb_name(p + strlen("expecttreesel"), want, (int)sizeof want);
    if (A.treeDirty) ui_tree_flatten(&A);
    int found = tree_row_named(ln, want);
    if (found < 0) return;
    if (A.treeSel != found) {
        printf("FAIL line %d: row '%s' is not marked (treeSel=%d, row %d)\n",
               ln, want, A.treeSel, found); script_fail = 1;
    }
}

/* expecttreeopen NAME: the first explorer row named NAME exists and is OPEN -
   the claim a connect makes about the Tables node, whatever kind of connection
   it made. expecttreedb asks for the selection too (the TSQL database row is
   selected and scrolled to); a file connection opens its Tables folder without
   selecting it, and this is the door that says so. */
static void cmd_expecttreeopen(int ln, const char* cmd, const char* p) {
    (void)cmd;
    char want[NG_NAME_MAX];
    int n = tree_verb_name(p + strlen("expecttreeopen"), want, (int)sizeof want);
    while (n > 0 && (want[n-1] == ' ' || want[n-1] == '\t')) want[--n] = 0;
    /* An optional trailing number says which row with that name: two connections
       each carry a Tables folder, and "the Tables row" is two rows - the
       occurrence names the one the assertion is about. A row name is never only
       digits, so the split is unambiguous. */
    int occ = 1;
    char* sp = strrchr(want, ' ');
    if (sp) {
        int allnum = sp[1] != 0;
        for (const char* c = sp + 1; *c; c++) if (*c < '0' || *c > '9') { allnum = 0; break; }
        if (allnum) { occ = atoi(sp + 1); *sp = 0; }
    }
    if (A.treeDirty) ui_tree_flatten(&A);
    int seen = 0, found = -1;
    for (int i = 0; i < A.nRow; i++)
        if (A.row[i] && A.row[i]->name[0] && !strcmp(A.row[i]->name, want))
            if (++seen == occ) { found = i; break; }
    if (found < 0) {
        printf("FAIL line %d: no explorer row named '%s' (%d-th)\n", ln, want, occ);
        script_fail = 1; return;
    }
    if (!A.row[found]->expanded) {
        printf("FAIL line %d: row '%s' is not expanded\n", ln, want); script_fail = 1;
    }
}

/* expanddb NAME: press the explorer row named NAME the way a person does - a
   press on the row's name is what toggles it (ui_tree_toggle), and the toggle is
   what loads that database's catalogue on the SHARED connection. The gesture, not
   a back door: a regression for "browsing moved the session" has to browse. The
   press lands on the name, 20px in from the pane's left edge - clear of the plug
   button the right edge keeps for disconnect/connect. */
static void cmd_expanddb(int ln, const char* cmd, const char* p) {
    (void)cmd;
    char want[NG_NAME_MAX];
    tree_verb_name(p + strlen("expanddb"), want, (int)sizeof want);
    int found = tree_row_named(ln, want);
    if (found < 0) return;
    if (A.treeDirty) ui_tree_flatten(&A);
    ui_vm* pane = ui_node(&A, "explorer");
    if (!pane) { printf("FAIL line %d: no explorer pane\n", ln); script_fail = 1; return; }
    int x = pane->x + 20;
    int y = pane->y + 2 + found * NG_TREE_ROW_H - A.treeScroll + NG_TREE_ROW_H / 2;
    ui_mouse_move(&A, x, y);
    ui_mouse_press(&A, x, y, 0);
    ui_mouse_release(&A, x, y, 0);
    run_frames(1);
}

/* treeclick NAME: press the explorer row named NAME on its name, the way a
   pointer does - past the chevron, clear of the button on the right edge. The
   gesture the row click is: a person marking a row to look at it. What it no
   longer does is open a tab; the button's own door below says what does. */
static void cmd_treeclick(int ln, const char* cmd, const char* p) {
    (void)cmd;
    char want[NG_NAME_MAX];
    tree_verb_name(p + strlen("treeclick"), want, (int)sizeof want);
    if (A.treeDirty) ui_tree_flatten(&A);
    int found = tree_row_named(ln, want);
    if (found < 0) return;
    ui_vm* pane = ui_node(&A, "explorer");
    if (!pane) { printf("FAIL line %d: no explorer pane\n", ln); script_fail = 1; return; }
    /* past the chevron column, on the icon: a press here is a name press at
       every depth, and far from the button the right edge keeps */
    int x = pane->x + 6 + A.row[found]->depth * NG_TREE_INDENT + NG_TREE_INDENT + 4;
    int y = pane->y + 2 + found * NG_TREE_ROW_H - A.treeScroll + NG_TREE_ROW_H / 2;
    ui_mouse_move(&A, x, y);
    ui_mouse_press(&A, x, y, 0);
    ui_mouse_release(&A, x, y, 0);
    run_frames(1);
}

/* treebutton NAME: press the button on the explorer row named NAME's right
   edge - the eye on a table row, the plug on a connection row - through the
   input layer, at the pixel the app measures the button to. The gesture a
   person makes when they mean the button and not the name. */
static void cmd_treebutton(int ln, const char* cmd, const char* p) {
    (void)cmd;
    char want[NG_NAME_MAX];
    tree_verb_name(p + strlen("treebutton"), want, (int)sizeof want);
    if (A.treeDirty) ui_tree_flatten(&A);
    int found = tree_row_named(ln, want);
    if (found < 0) return;
    ui_vm* pane = ui_node(&A, "explorer");
    if (!pane) { printf("FAIL line %d: no explorer pane\n", ln); script_fail = 1; return; }
    if (ui_tree_act_btn(A.row[found]) < 0) {
        printf("FAIL line %d: row '%s' carries no button\n", ln, want); script_fail = 1; return;
    }
    /* the button's own rect - the one the painter draws and treehover presses -
       so the click aims at the pixel the app measures the button to */
    int bx, by, bw, bh;
    ui_tree_act_rect(pane, pane->y + 2 + (float)(found * NG_TREE_ROW_H - A.treeScroll),
                     NG_TREE_ROW_H, &bx, &by, &bw, &bh);
    ui_mouse_move(&A, bx + bw / 2, by + bh / 2);
    ui_mouse_press(&A, bx + bw / 2, by + bh / 2, 0);
    ui_mouse_release(&A, bx + bw / 2, by + bh / 2, 0);
    run_frames(1);
}

/* rtreeclick NAME: right-click the explorer row named NAME - the gesture that
   opens that row's context menu. The same row lookup and row geometry as
   treebutton, but the right button on the row's name rather than its edge
   button, so the menu that opens describes the row that was clicked. A right
   press never triggers the edge button, so the row's own name is the honest
   place to aim. */
static void cmd_rtreeclick(int ln, const char* cmd, const char* p) {
    (void)cmd;
    char want[NG_NAME_MAX];
    tree_verb_name(p + strlen("rtreeclick"), want, (int)sizeof want);
    if (A.treeDirty) ui_tree_flatten(&A);
    int found = tree_row_named(ln, want);
    if (found < 0) return;
    ui_vm* pane = ui_node(&A, "explorer");
    if (!pane) { printf("FAIL line %d: no explorer pane\n", ln); script_fail = 1; return; }
    int x = pane->x + 6 + A.row[found]->depth * NG_TREE_INDENT + NG_TREE_INDENT + NG_ICON_SIZE + 4;
    int y = pane->y + 2 + found * NG_TREE_ROW_H - A.treeScroll + NG_TREE_ROW_H / 2;
    ui_mouse_move(&A, x, y);
    ui_mouse_press(&A, x, y, 1);
    ui_mouse_release(&A, x, y, 1);
    run_frames(1);
}

/* treehover NAME: rest the pointer on the explorer row named NAME's right-edge
   button - the plug on a connection row, the eye on a table row - without
   pressing. The gesture a tooltip waits for, at the pixel the app measures the
   button to: the same rect the painter draws and the click presses, so the hover
   lands on the button the drawing shows, whatever the pane is wide. */
static void cmd_treehover(int ln, const char* cmd, const char* p) {
    (void)cmd;
    char want[NG_NAME_MAX];
    tree_verb_name(p + strlen("treehover"), want, (int)sizeof want);
    if (A.treeDirty) ui_tree_flatten(&A);
    int found = tree_row_named(ln, want);
    if (found < 0) return;
    ui_vm* pane = ui_node(&A, "explorer");
    if (!pane) { printf("FAIL line %d: no explorer pane\n", ln); script_fail = 1; return; }
    if (ui_tree_act_btn(A.row[found]) < 0) {
        printf("FAIL line %d: row '%s' carries no button\n", ln, want); script_fail = 1; return;
    }
    int bx, by, bw, bh;
    ui_tree_act_rect(pane, pane->y + 2 + (float)(found * NG_TREE_ROW_H - A.treeScroll),
                     NG_TREE_ROW_H, &bx, &by, &bw, &bh);
    ui_mouse_move(&A, bx + bw / 2, by + bh / 2);
}

/* expecttip NAME: the tooltip the named explorer row's button raised, and where
   it sits. Two claims in one. The box says what the app's own tip function says
   the button says under the pointer - the same answer the painter is given, not
   a copy of it. And the box is tied to the button it explains: its right edge
   flush with the button's right edge, its top a few pixels under the button (or
   its bottom over it, when the row sits at the pane's bottom and the box had to
   flip up). A tooltip adrift of its button is what this keeps out. */
static void cmd_expecttip(int ln, const char* cmd, const char* p) {
    (void)cmd;
    char want[NG_NAME_MAX];
    tree_verb_name(p + strlen("expecttip"), want, (int)sizeof want);
    if (A.treeDirty) ui_tree_flatten(&A);
    int found = tree_row_named(ln, want);
    if (found < 0) return;
    ui_vm* pane = ui_node(&A, "explorer");
    ui_vm* box = ui_node(&A, "tip");
    if (!pane || !box || !box->visible) {
        printf("FAIL line %d: no tooltip is up for '%s'\n", ln, want); script_fail = 1; return;
    }
    /* the app's own word for the button under the pointer - the answer ui_tree_tip
       gives the painter, read here rather than written twice */
    char words[NG_PATH_MAX];
    const char* tipText = ui_tree_tip(&A, found, words, (int)sizeof words);
    ui_vm* lbl = ui_node(&A, "tiptext");
    if (!tipText) {
        printf("FAIL line %d: the app gives row '%s' no tooltip at the pointer\n", ln, want);
        script_fail = 1; return;
    }
    if (!lbl || strcmp(lbl->textBuf, tipText)) {
        printf("FAIL line %d: the tooltip says '%s', the button's word is '%s'\n",
               ln, lbl ? lbl->textBuf : "(nothing)", tipText);
        script_fail = 1; return;
    }
    int bx, by, bw, bh;
    ui_tree_act_rect(pane, pane->y + 2 + (float)(found * NG_TREE_ROW_H - A.treeScroll),
                     NG_TREE_ROW_H, &bx, &by, &bw, &bh);
    int dx = (box->x + box->cw) - (bx + bw);
    if (dx < 0) dx = -dx;
    if (dx > 2) {
        printf("FAIL line %d: the tooltip's right edge is %d px from '%s' button's\n",
               ln, dx, want);
        script_fail = 1; return;
    }
    int under = box->y - (by + bh);
    int over = by - (box->y + box->ch);
    if (!((under >= -1 && under <= 8) || (over >= -1 && over <= 8))) {
        printf("FAIL line %d: the tooltip sits %d px under and %d px over the '%s' button\n",
               ln, under, over, want);
        script_fail = 1; return;
    }
}

/* humcheck: the standing human simulator, in one verb. A person at the explorer
   touches every row a pointer can touch; after EACH touch they notice whether
   the window still tells the truth. So: press every live connection's row, top
   to bottom, the way a pointer does (the name, clear of the plug button), and
   after each press ask the SERVER where the tab's own connection is and compare
   with the label the window shows (the toolbar's box). A press that moves the
   session behind the labels is a FAIL naming the gesture. */
static void cmd_humcheck(int ln, const char* cmd, const char* p) {
    (void)cmd; (void)p;
    if (A.treeDirty) ui_tree_flatten(&A);
    /* Snapshot the inventory first: pressing a row changes the row array (a db
       row opens, its folders arrive), and the root row is left out because a
       press on it COLLAPSES the tree the walk still has to cover - a person
       browsing opens branches, they do not shut the whole server away. Names
       are the stable handle; the index is re-found per press. */
    char names[NG_MAX_TREE][NG_NAME_MAX]; int nTar = 0;
    for (int i = 0; i < A.nRow && nTar < NG_MAX_TREE; i++) {
        const dat_obj* o = A.row[i];
        if (!o || !o->name[0]) continue;
        if (o->depth == 0) continue;                        /* the root: press = collapse all */
        if (o->owner < 0 || o->owner >= A.nLive) continue;  /* shut ones open a form */
        snprintf(names[nTar], sizeof names[nTar], "%s", o->name); nTar++;
    }
    int fails = 0, done = 0;
    for (int k = 0; k < nTar; k++) {
        int found = -1;
        for (int i = 0; i < A.nRow; i++)
            if (A.row[i] && !strcmp(A.row[i]->name, names[k])) { found = i; break; }
        if (found < 0) continue;                            /* folded away by an earlier press */
        ui_vm* pane = ui_node(&A, "explorer");
        if (!pane) break;
        int x = pane->x + 20;
        int y = pane->y + 2 + found * NG_TREE_ROW_H - A.treeScroll + NG_TREE_ROW_H / 2;
        ui_mouse_move(&A, x, y);
        ui_mouse_press(&A, x, y, 0);
        ui_mouse_release(&A, x, y, 0);
        run_frames(1);
        if (A.treeDirty) ui_tree_flatten(&A);
        ui_tab* t = ui_cur(&A);
        int slot = t ? t->live : -1;
        if (slot < 0 || slot >= A.nLive) continue;
        char server[NG_NAME_MAX] = "";
        dat_setlist s; dat_sets_init(&s);
        if (sql_exec_batch(&A.live[slot].db, "SELECT DB_NAME()", &s) >= 1) {
            dat_result* r = dat_sets_answer(&s);
            if (r && r->nrows > 0 && dat_result_cell(r, 0, 0))
                snprintf(server, sizeof server, "%s", dat_result_cell(r, 0, 0));
        }
        dat_sets_free(&s);
        const char* label = A.toolDb.fld.v;
        done++;
        if (server[0] && strcmp(server, label)) {
            printf("FAIL line %d: humcheck: pressing row '%s' left the server in '%s' "
                   "while the window says '%s'\n", ln, names[k], server, label);
            script_fail = 1; fails++;
        }
    }
    printf("humcheck: %d gestures walked, %d mismatches\n", done, fails);
    if (fails) script_fail = 1;
}

static void cmd_expectdbname(int ln, const char* cmd, const char* p) {
    /* expectdbname NAME: the server's own word for which database the tab in
       front sits in - SELECT DB_NAME() asked of the live connection, not the
       label the window shows. The label can disagree with the session; the
       server's answer cannot. The tab in front must have a
       connection: a door that answers "yes" for a disconnected tab would be
       asserting nothing. */
    const char* q = p + strlen(cmd);
    while (*q == ' ') q++;
    char want[NG_NAME_MAX] = "";
    int n = 0;
    while (*q && n < (int)sizeof(want) - 1) want[n++] = *q++;
    want[n] = 0;
    if (!want[0]) { bad_line(ln, p); return; }
    ui_tab* t = ui_cur(&A);
    int slot = t ? t->live : -1;
    if (slot < 0 || slot >= A.nLive) {
        printf("FAIL line %d: expectdbname: the tab in front has no connection to ask\n", ln);
        script_fail = 1;
        return;
    }
    dat_setlist s; dat_sets_init(&s);
    char got[NG_NAME_MAX] = "";
    if (sql_exec_batch(&A.live[slot].db, "SELECT DB_NAME()", &s) < 1) {
        printf("FAIL line %d: expectdbname: the server did not answer the ask\n", ln);
        dat_sets_free(&s);
        script_fail = 1;
        return;
    }
    dat_result* r = dat_sets_answer(&s);
    if (r && r->nrows > 0 && dat_result_cell(r, 0, 0))
        snprintf(got, sizeof got, "%s", dat_result_cell(r, 0, 0));
    dat_sets_free(&s);
    if (strcmp(got, want)) {
        printf("FAIL line %d: expectdbname: the server says the tab is in '%s', expected '%s'\n",
               ln, got[0] ? got : "(nothing)", want);
        script_fail = 1;
    }
}

static const cmdent cmdtab[] = {
    {"size", cmd_size}, {"scale", cmd_scale}, {"expectbaked", cmd_expectbaked},
    {"tbrow", cmd_tbrow}, {"expecttreedb", cmd_expecttreedb}, {"expecttreesel", cmd_expecttreesel},
    {"expecttreeopen", cmd_expecttreeopen},
    {"treeclick", cmd_treeclick}, {"treebutton", cmd_treebutton},
    {"treehover", cmd_treehover}, {"expecttip", cmd_expecttip},
    {"expanddb", cmd_expanddb}, {"humcheck", cmd_humcheck}, {"tddb", cmd_tddb},
    {"expectdbname", cmd_expectdbname},
    {"bargrab", cmd_bargrab}, {"barhold", cmd_bargrab}, {"move", cmd_move},
    {"arrow", cmd_arrow}, {"press", cmd_press}, {"rpress", cmd_press},
    {"release", cmd_release}, {"rrelease", cmd_release}, {"click", cmd_click},
    {"rclick", cmd_click}, {"clickid", cmd_clickid}, {"clickarrow", cmd_clickarrow},
    {"optpick", cmd_optpick}, {"expectpix", cmd_expectpix}, {"expectcolor", cmd_expectcolor},
    {"rtabclick", cmd_rtabclick}, {"menuitem", cmd_menuitem},
    {"rtreeclick", cmd_rtreeclick},
    {"ctxclick", cmd_ctxclick}, {"ctxsub", cmd_ctxsub}, {"clickset", cmd_clickset}, {"moveid", cmd_moveid},
    {"mrec", cmd_mrec}, {"mclick", cmd_mrec}, {"mpress", cmd_mrec}, {"dbl", cmd_dbl},
    {"wheel", cmd_wheel}, {"key", cmd_key}, {"keydown", cmd_key}, {"keyup", cmd_key},
    {"char", cmd_char}, {"action", cmd_action}, {"type", cmd_type}, {"text", cmd_text},
    {"startup", cmd_startup}, {"prof", cmd_prof}, {"frames", cmd_frames}, {"clock", cmd_clock},
    {"hudframe", cmd_hudframe}, {"titlebar", cmd_titlebar}, {"connect", cmd_connect},
    {"expect", cmd_expect}, {"picked", cmd_picked},
    {"expectdisk", cmd_expectdisk},
    {"expectbak", cmd_expectbak},
    {"expectfile", cmd_expectfile}, {"expectdoc", cmd_expectdoc},
    {"expecttabtext", cmd_expecttabtext},
    {"expecttabcontains", cmd_expecttabcontains},
    {"expectmsg", cmd_expectmsg},
    {"expectseed", cmd_expectseed}, {"expectroot", cmd_expectroot},
    {"expectlabel", cmd_expectlabel}, {"expectcell", cmd_expectcell},
    {"expectclip", cmd_expectclip}, {"msgadd", cmd_msgadd},
    {"expectname", cmd_expectname}, {"stat", cmd_stat}, {"dump", cmd_dump}, {"hit", cmd_hit},
    {"ctx", cmd_ctx}, {"inl", cmd_inl}, {"inlclick", cmd_inlclick},
    {"tree", cmd_tree}, {"grid", cmd_grid},
    {"layout", cmd_layout}, {"tabs", cmd_tabs}, {"msg", cmd_msg}, {"field", cmd_field},
    {"modalgeo", cmd_modalgeo},
    {"recents", cmd_recents}, {"saved", cmd_saved}, {"conndump", cmd_conndump},
    {"fill", cmd_fill}, {"clickmm", cmd_clickmm}, {"pressmm", cmd_clickmm},
    {"movemm", cmd_clickmm}, {"releasemm", cmd_clickmm}, {"write", cmd_write},
    {"pickopen", cmd_pickopen}, {"picksave", cmd_pickopen}, {"pickanswer", cmd_pickanswer},
    {"expectpick", cmd_expectpick}, {"remove", cmd_remove},
    {"mkdir", cmd_mkdir}, {"shot", cmd_shot}, {"shotq", cmd_shotq}, {"expectgridclip", cmd_expectgridclip},
    {"expectselband", cmd_expectselband},
    {"combodemo", cmd_combodemo}, {"comboclick", cmd_comboclick}, {"expectcombo", cmd_expectcombo},
    {"comboscroll", cmd_comboscroll},
    {"dbpop", cmd_dbpop}, {"clickdb", cmd_clickdb},
    {"expectdblist", cmd_expectdblist},
    {NULL, NULL}
};

int main(int argc, char** argv) {
    const char* script = NULL;
    int W = NG_DEFAULT_W, Hh = NG_DEFAULT_H;
    /* The desktop binary's argument rule, including where the bytes come from:
       sqlo_host_argv is the one place deciding what an argument is made of. An
       argument that is not an option names a file, exactly as for the user, so the
       screenshot session exercises the startup path rather than a harness-only
       imitation of it. */
    static char store[SQLO_ARGV_MAX][NG_PATH_MAX];
    char* av[SQLO_ARGV_MAX];
    int n8 = sqlo_host_argv(argc, argv, store, av, SQLO_ARGV_MAX);
    if (n8 < 0) { fprintf(stderr, "headless: the command line is longer than this program can hold\n"); return 3; }
    argc = n8; argv = av;

    char file[SQLO_ARGV_MAX][NG_PATH_MAX];
    int nFile = 0;
    char conn[256] = "";        /* --db: the same startup order the desktop binary
                                  uses, connection before files */
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--script") && i + 1 < argc) script = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) snprintf(outDir, sizeof(outDir), "%s", argv[++i]);
        else if (!strcmp(argv[i], "--width") && i + 1 < argc) W = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--height") && i + 1 < argc) Hh = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--file") && i + 1 < argc && nFile < SQLO_ARGV_MAX)
            snprintf(file[nFile++], NG_PATH_MAX, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--db") && i + 1 < argc) snprintf(conn, sizeof conn, "sqlite %s", argv[++i]);
        else if (argv[i][0] != '-' && nFile < SQLO_ARGV_MAX) snprintf(file[nFile++], NG_PATH_MAX, "%s", argv[i]);
        else { fprintf(stderr, "usage: %s [--script FILE] [--out DIR] [--width W] [--height H]"
                               " [--db FILE] [--file PATH | PATH...]\n", argv[0]); return 3; }
    }

#ifndef SQLO_GPU_D3D11
    if (RGFW_init(NG_APP_NAME,
#ifdef __APPLE__
                  RGFW_initOpenGL
#else
                  RGFW_initEGL
#endif
                  ) < 0) { fprintf(stderr, "RGFW_init failed\n"); return 1; }
    RGFW_glHints* hints = RGFW_getGlobalHints_OpenGL();
    hints->major = NG_GL_VERSION_MAJOR;
    hints->minor = NG_GL_VERSION_MINOR;
    hints->profile = RGFW_glCore;
    RGFW_setGlobalHints_OpenGL(hints);
    RGFW_window* win = RGFW_createWindow(NG_APP_NAME, 0, 0, W, Hh,
#ifdef __APPLE__
                                         /* the hidden window is a framebuffer host, not a
                                            window on screen: RGFW_windowHide keeps it off
                                            the display, and the session renders into the
                                            FBO created below */
                                         RGFW_windowOpenGL | RGFW_windowNoResize | RGFW_windowHide);
#else
                                         RGFW_windowEGL | RGFW_windowNoResize | RGFW_windowHide);
#endif
    if (!win) { fprintf(stderr, "window creation failed\n"); return 1; }
#ifdef __APPLE__
    RGFW_window_makeCurrentContext_OpenGL(win);
#else
    RGFW_window_makeCurrentContext_EGL(win);
#endif
#endif

    char err[256] = "";
    if (sqlo_host_init(&H,
#ifndef SQLO_GPU_D3D11
#ifdef __APPLE__
                       /* the Cocoa backend resolves every GL entry point out
                          of the com.apple.opengl bundle */
                       (ng_gl_getproc)RGFW_getProcAddress_OpenGL
#else
                       (ng_gl_getproc)eglGetProcAddress
#endif
#else
                       NULL          /* the D3D11 backend ignores the resolver */
#endif
                       , err, (int)sizeof(err), 1.0f)) {
        fprintf(stderr, "SQLon: %s\n", err); return 2;
    }
    if (ng_fbo_create(&H.gpu, &H.fbo, W, Hh)) { fprintf(stderr, "fbo failed\n"); return 2; }
    H.hasFbo = 1;
    H.pxW = W; H.pxH = Hh; H.scale = 1.0f;
    printf("renderer: %s\n", H.renderer ? H.renderer : "?");

    /* The battery's baseline is a hash of the pixels, not of the PNG bytes -
       no test or CI step compares a screenshot's encoding - so the screenshots
       this driver writes deflate at stb's cheapest useful level instead of its
       default 8: about a third off the encode, the battery's largest single
       cost, with every pixel and every hash the same. Set here rather than in
       the shared write path (src/host.h) because it is the battery's speed,
       not the product's: the desktop binary keeps stb's default. */
    stbi_write_png_compression_level = 1;

    ng_set_clock(virtual_now);    /* before any UI work: timing must be virtual */
    ui_init(&A, &H.gpu, &H.txt, &H.spr, &H.logo, W, Hh);
    A.showTitleBar = 1;
    /* the caret's blink is the one pixel that moves on a clock the script does
       not control; SQLO_CARET_SOLID, the desktop's own switch (main_desktop.c),
       keeps it lit so a run that compares its own pictures across time - the
       theme round trip in opttheme.script - compares pictures and not blink
       phases. Off by default: the session's pixels are the blink's too. */
    A.caretSolid = getenv("SQLO_CARET_SOLID") != NULL;
    /* hot exit: the unsaved folder is read back before the script's first line,
       so a run on a folder a previous run left work in starts with that work in
       the tabs it starts with - the restart the feature exists for, and the
       script asserts it from the first frame. */
    ui_bak_restore(&A);
    /* The one window to type in, made only if the restore brought nothing: a
       restored session starts with exactly the tabs it left with. */
    ui_tab_start(&A);
    /* the shell's dialog, stood in for: the script answers picker asks with
       `pickanswer`, and `expectpick` reads the question the app asked back */
    sqlo_path_pick_hook = headless_pick;

    /* files named on the command line, opened the way the desktop app opens them
       (ui_open_arg: into the first tab while it is still untouched), before the
       script starts, so the script tests what a user got rather than simulating it.
       A missing name stays a message: the harness has to assert the refusal and the
       app has to start anyway. */
    if (conn[0]) do_connect(conn);
    /* the desktop startup rule - saved connections, or the form when there are none -
       for a run that is not scripted: such a run is a session, and starts the way the
       desktop binary starts. A script drives the app from an empty desk instead (no
       dialog over its first frame), and asserts the launch rule with the `startup`
       command, which is the same call the desktop makes. */
    else if (!script) ui_startup(&A);
    for (int i = 0; i < nFile; i++) ui_open_arg(&A, file[i], NULL, 0);

    FILE* f = NULL;
    /* A script line carries a whole statement, and a walk that creates a sample
       object with a body longer than a page carries it in one `text` line: the
       buffer holds the longest such statement a walk writes, not a page of it. */
    char line[16384];
    int ln = 0;
    if (script) {
        f = fopen(script, "r");
        if (!f) { fprintf(stderr, "cannot open script '%s'\n", script); return 3; }
        printf("script: %s\n", script);
    } else {
        printf("(no script: single frame)\n");
    }

    while (f && fgets(line, (int)sizeof(line), f)) {
        ln++;
        char* p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || !*p) continue;
        char* nl = strpbrk(p, "\r\n"); if (nl) *nl = 0;
        char cmd[64] = "";
        if (sscanf(p, "%63s", cmd) != 1) continue;

        const cmdent* e = NULL;
        for (int i = 0; cmdtab[i].name; i++)
            if (!strcmp(cmd, cmdtab[i].name)) { e = &cmdtab[i]; break; }
        if (!e) { bad_line(ln, p); if (script_fail) break; }
        else e->fn(ln, cmd, p);
    }
    if (f) fclose(f);

    /* The crossover guard, read once at the end of every script: the explorer
       counts a node that answers for another connection's catalog (see
       ui_tree_flatten_rec), and a walk that ends with the count above zero
       listed objects under a tree that does not hold them. Every script in the
       battery is therefore a crossover detector, not only the one written to
       look for it. */
    if (A.ownBad > 0) {
        printf("FAIL: the explorer answered for another connection's catalog "
               "%d time(s) - objects crossed connections\n", A.ownBad);
        script_fail = 1;
    }

    ui_free(&A);
    sqlo_host_free(&H);
#ifndef SQLO_GPU_D3D11
    RGFW_window_close(win);
    RGFW_deinit();
#endif
    return script_fail ? 3 : 0;
}
