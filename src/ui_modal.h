/* SQLon - ui_modal.h
   the modal dialog's frame: placement, open/close, visibility, and the field
   carets. The dialog's painting and press/click/key handlers live in ui_conn.h,
   included after this file. One TU, included by ui.h; a section may call what
   is defined above it. */

/* ------------------------------------------------------------- modal ------ */
/* Put a panel that has already been measured onto the window, and lay its buttons
   along its bottom right. Two rules: the optical centre sits above the geometric
   one - a dialog centred exactly on the window reads as though it had sunk - and
   buttons are placed from the right edge inwards in declaration order, so the
   last declared ("Cancel") is nearest the edge. Three panels in the connection
   code do this with the same numbers, so the numbers are written once. */
NG_MAYBE_UNUSED static void ui_modal_place(sqlo_app* a, ui_modal* m,
                                             int pw, int ph,
                                             int pad, int gap, int bh, int lh2) {
    m->pw = pw; m->ph = ph;
    m->px = (a->w - pw) / 2;
    m->py = ng_max(30, (a->h - ph) / 2 - (a->h - ph) / 8);
    m->bh = bh;
    m->by = m->py + ph - 18 - bh;
    m->hy = m->by - NG_MODAL_BTNGAP - lh2;
    int xb = m->px + pw - pad;
    for (int i = m->nbtn - 1; i >= 0; i--) { m->bx[i] = xb - m->bw[i]; xb -= m->bw[i] + gap; }
}

/* The button rows. Reusing ui_menuitem means the same label/action pair the
   menus use; the dialog and the menu cannot drift apart on wording. Quitting
   backs up silently instead of asking, so the
   generic opener serves the Connect form and the unsaved-tab question. */
static const ui_menuitem ui_modal_connect[UI_MODAL_MAXB] = {
    {"Connect", ACT_CONNECT_OK,     "", SPR_CONNECT, NULL, NULL, 0},
    {"Cancel",  ACT_MODAL_CANCEL,   "", -1, NULL, NULL, 0},
};
/* The question a tab with unsaved work asks before it closes: write the work
   out, let it go, let it go and every tab the batch still holds go with it,
   or keep the tab. The buttons are the four decisions, and the first hands the
   tab to the Save As flow - the work leaves under a name the person picks, not
   under the name the toolbar's Save would use. "Don't save any" answers for
   the whole batch (see ACT_CLOSE_DISCARD_ALL); on a single-tab close - the X
   on one tab - it is Don't Save with a longer name, because only that tab
   remains. */
static const ui_menuitem ui_modal_unsaved[UI_MODAL_MAXB] = {
    {"Save As...",     ACT_CLOSE_SAVE,        "", SPR_SAVE, NULL, NULL, 0},
    {"Don't Save",     ACT_CLOSE_DISCARD,     "", -1,       NULL, NULL, 0},
    {"Don't save any", ACT_CLOSE_DISCARD_ALL, "", -1,       NULL, NULL, 0},
    {"Cancel",         ACT_MODAL_CANCEL,      "", -1,       NULL, NULL, 0},
};
static const ui_menuitem ui_modal_openbtn[UI_MODAL_MAXB] = {
    {"Open",   ACT_OPEN_OK,      "", SPR_OPEN, NULL, NULL, 0},
    {"Cancel", ACT_MODAL_CANCEL, "", -1, NULL, NULL, 0},
};
static const ui_menuitem ui_modal_save[UI_MODAL_MAXB] = {
    {"Save",   ACT_SAVE_PATH,    "", SPR_SAVE, NULL, NULL, 0},
    {"Cancel", ACT_MODAL_CANCEL, "", -1, NULL, NULL, 0},
};
/* The Options dialog's two buttons. OK commits the three drafts and writes
   options.ini; Close leaves everything exactly as it was. */
static const ui_menuitem ui_modal_options[UI_MODAL_MAXB] = {
    {"OK",    ACT_OPTIONS_OK,    "", -1, NULL, NULL, 0},
    {"Close", ACT_MODAL_CANCEL,  "", -1, NULL, NULL, 0},
};

/* The Options dialog's opener: the same frame the other dialogs ride - the
   grow-from-centre ramp, the button row, the focus ring - with the three draft
   choices seeded from the app's settings and no fields to focus. The slides are
   seeded, not started: a control that has just come into being shows its
   segment without a slide (libs/ui/ui_seg.h). */
NG_MAYBE_UNUSED static void ui_modal_open_options(sqlo_app* a) {
    ui_modal* m = &a->modal;
    m->kind = MODAL_OPTIONS; m->tab = -1; m->sel = 0; m->def = 0;
    /* the kind changed: the old form's pill windows must not keep the loop
       drawing - the gate this pool replaced went quiet with its kind guards,
       and the windows follow the form (libs/ui/ui_anim_pool.h) */
    ui_anim_stop_range(UI_ANIM_SEG_C0, UI_ANIM_SEG_O2);
    ng_expand_start(&m->anim, a->nowMs);
    ui_anim_reg(UI_ANIM_MODAL, a->nowMs, NG_POPUP_EXPAND_MS);
    m->hFrom = 0; m->hSeg = -1; m->hRamp = 0;
    /* A dialog that has not been laid out has no geometry: the same rule the
       generic opener keeps, so a click before the first paint cancels rather
       than answering a place that is not there yet. */
    m->pw = 0; m->ph = 0;
    m->nbtn = 2;
    for (int i = 0; i < m->nbtn; i++) {
        m->act[i] = ui_modal_options[i].act;
        snprintf(m->label[i], sizeof m->label[i], "%s", ui_modal_options[i].label);
    }
    snprintf(m->q, sizeof m->q, "Options");
    m->sub[0] = m->sub2[0] = 0;
    m->err[0] = 0;
    m->optT = a->optTheme; m->optC = a->optCase; m->optA = a->optAnim;
    ui_seg_slide_init(&m->segOpt[0], m->optT);
    ui_seg_slide_init(&m->segOpt[1], m->optC);
    ui_seg_slide_init(&m->segOpt[2], m->optA);
    /* Whatever was floating under the scrim has to go, the cleanup every other
       opener ends with: a completion popup behind a dialog is one the user cannot
       see but Tab still accepts, a menu left open keeps a hit target that the
       scrim is supposed to own, and the toolbar's database list is drawn in the
       overlay pass after the whole view model, so one left open hangs over this
       dialog and its OK/Close buttons. */
    ui_intelli_close(a);
    ui_ctx_close(a);
    ui_close_menu(a);
    ui_combo_close(&a->toolDb);
    a->focus = UI_FOCUS_NONE;
}

/* ---- one-line text boxes, used by the form dialogs ---------------------
   The skin itself is libs/ui/ui_fieldui.h: ui_fieldui_* takes the font, the
   caret clock and the clipboard as hooks, and holds the view invariants
   (view/viewStart/viewKnown) that the draw, the hit test and the test harness
   share. What stays here is the adapters pointing it at this app's font and
   clipboard, and the focus, grouping and blink rules below - app behaviour,
   not field behaviour. */
static const ui_fieldui_clip ui_field_clip = { sqlo_clip_copy, sqlo_clip_paste };
NG_MAYBE_UNUSED static void ui_form_field_init(sqlo_app* a, int i, const char* lab,
                                                 const char* val, int masked) {
    ui_fieldui_init(&a->modal.f[i], lab, val, masked);
}

/* Which fields the current connection type shows. The slots are fixed, so
   switching to SQL Server and back does not lose the file path typed a moment
   ago - only what is on screen changes. */
NG_MAYBE_UNUSED static void ui_modal_vis(ui_modal* m) {
    m->nVis = 0;
    if (m->type == CONN_T_SQLITE) {
        m->vis[m->nVis++] = F_FILE;
    } else {
        m->vis[m->nVis++] = F_SERVER;
        /* The port is offered even when an instance name is written in the address
           box, because the two are not alternatives the dialog can guess between:
           `host\instance` asks the browser which port to use, and a number typed
           here answers that question. Leaving the box out would make the second
           unaskable. */
        m->vis[m->nVis++] = F_PORT;
        if (m->auth == CONN_A_SQL) { m->vis[m->nVis++] = F_USER; m->vis[m->nVis++] = F_PASS; }
        m->vis[m->nVis++] = F_DB;
    }
    for (int i = 0; i < m->nVis; i++) if (m->vis[i] == m->foc) return;
    m->foc = m->nVis ? m->vis[0] : -1;      /* the focused field just left the form */
}

/* The adapters: the library takes the font as a parameter, the app owns it.
   ui_field_prefix_x, ui_field_view and their friends are adapters over
   libs/ui/ui_fieldui.h - see there for what they do and why the view invariants
   are stored on the field rather than recomputed per consumer. */
NG_MAYBE_UNUSED static int ui_field_prefix_x(sqlo_app* a, ui_field* f, int byte) {
    return ui_fieldui_prefix_x(a->txt, f, byte);
}
NG_MAYBE_UNUSED static void ui_field_view(sqlo_app* a, ui_field* f) {
    ui_fieldui_view(a->txt, f);
}

/* Which box of text the keyboard is working on, if any. A dialog's focused box
   outranks everything, because a dialog owns the keyboard; otherwise it is the
   find bar when it is open. The editor's caret is the editor's business - see
   sqlo_ed_draw - and the two blink on one clock. */
NG_MAYBE_UNUSED static ui_field* ui_focused_field(sqlo_app* a) {
    if (a->modal.kind != MODAL_NONE)
        return (a->modal.foc >= 0 && a->modal.foc < UI_MODAL_MAXF)
             ? &a->modal.f[a->modal.foc] : NULL;
    if (a->findActive && a->focus == UI_FOCUS_FIND) return &a->findF;
    if (a->findActive && a->focus == UI_FOCUS_REPLACE) return &a->replF;
    return NULL;
}

/* Do these two boxes belong to the same group - the find bar's pair, or the boxes
   of one dialog? A group is the set of boxes a person works through without
   leaving a place: Tab from pattern to replacement, server to user.

   A selection belongs to the box being edited. Moving to another box of the same
   place keeps the place and loses the selection: the band stays lit in a box the
   keyboard has left, reading as something picked out when it can no longer be
   typed over, deleted or copied by the keys working next door. The selection does
   cross groups by staying put - closing a dialog and reopening it finds the form
   as it was left, selection and all, which is what "I stopped halfway through"
   is supposed to look like. */
NG_MAYBE_UNUSED static int ui_field_same_group(sqlo_app* a,
                                                 const ui_field* x, const ui_field* y) {
    if (!x || !y || x == y) return 0;
    if ((x == &a->findF && y == &a->replF) || (y == &a->findF && x == &a->replF)) return 1;
    return x >= a->modal.f && x < a->modal.f + UI_MODAL_MAXF
        && y >= a->modal.f && y < a->modal.f + UI_MODAL_MAXF;
}

/* Once a frame. A change in any of it restarts the hold, which is why the caret is
   solid under a hand that is typing, clicking, dragging or filling a form from a
   saved connection, and blinks only while the hand is waiting for the answer. */
NG_MAYBE_UNUSED static void ui_caret_tick(sqlo_app* a) {
    ui_field* f = ui_focused_field(a);
    /* Left a box for another box of the same place: the box being left stops showing a
       selection. Before the numbers below are read, so the frame sees the change and
       holds the caret solid in the box the keyboard has just arrived in. */
    if (f != a->caretWasF && ui_field_same_group(a, f, a->caretWasF)) a->caretWasF->a0 = -1;
    int c = f ? f->caret : -1, l = f ? (int)strlen(f->v) : -1, s = f ? f->a0 : -1;
    if (f != a->caretWasF || c != a->caretWas || l != a->caretWasLen || s != a->caretWasSel) {
        a->caretWasF = f; a->caretWas = c; a->caretWasLen = l; a->caretWasSel = s;
        a->caretHoldMs = a->nowMs + NG_CARET_HOLD_MS;
    }
    /* The document's caret is held the same way: diff it
       the way the boxes are diffed, and the editor keeps its own hold
       because the hold belongs to the tab whose caret it is. */
    ui_tab* t = ui_cur(a);
    if (t) t->ed.caretSolid = a->caretSolid;   /* the run decides; the tab only remembers */
    int ec = t ? (int)t->ed.doc.caret : -1, ea = t ? (int)t->ed.doc.selAnchor : -1;
    if (t != a->caretWasTab || ec != a->caretWasEd || ea != a->caretWasAnchor) {
        a->caretWasTab = t; a->caretWasEd = ec; a->caretWasAnchor = ea;
        if (t) sqlo_ed_hold_caret(&t->ed, a->nowMs);
    }
}
NG_MAYBE_UNUSED static int ui_caret_on(sqlo_app* a) {
    return sqlo_caret_on(a->nowMs, a->caretHoldMs, a->caretSolid);
}

/* The rest of the adapters. The blink clock stays here: whether the caret
   shows this frame is focus and phase, both app state - the library takes the
   resolved answer. */
NG_MAYBE_UNUSED static void ui_field_paint(sqlo_app* a, ng_gpu* g, ui_field* f,
                                             int focused) {
    ui_fieldui_paint(g, a->txt, f, focused && ui_caret_on(a));
}
NG_MAYBE_UNUSED static void ui_field_hit(sqlo_app* a, ui_field* f, int mx) {
    ui_fieldui_hit(a->txt, f, mx);
}
NG_MAYBE_UNUSED static void ui_field_drag(sqlo_app* a, ui_field* f, int mx) {
    ui_fieldui_drag(a->txt, f, mx);
}
NG_MAYBE_UNUSED static int ui_field_key(sqlo_app* a, ui_field* f, int key, int mods) {
    return ui_fieldui_key(a->txt, f, key, mods, &ui_field_clip);
}

/* Split one sentence into at most two lines at a word boundary, measured with
   the face that will draw it. Breaking at a character count is what wraps text
   in the middle of a word at a window width the author did not test. */
NG_MAYBE_UNUSED static void ui_wrap2(sqlo_app* a, const char* s, int maxW,
                                       char* out1, int n1, char* out2, int n2) {
    const int em = NG_UI_FONT_SIZE - 1;
    out1[0] = out2[0] = 0;
    if (!s[0]) return;
    if (ng_text_advance(a->txt, NG_FONT_UI, em, s, 0) <= maxW) {
        snprintf(out1, n1, "%s", s);
        return;
    }
    int best = -1;
    for (const char* p = s; *p; p++) {
        if (*p != ' ') continue;
        int n = (int)(p - s);
        char tmp[NG_LABEL_MAX];
        snprintf(tmp, sizeof tmp, "%.*s", n, s);
        if (ng_text_advance(a->txt, NG_FONT_UI, em, tmp, 0) <= maxW) best = n;
        else break;
    }
    if (best <= 0) { snprintf(out1, n1, "%s", s); return; }   /* one long word: let it clip */
    snprintf(out1, n1, "%.*s", best, s);
    snprintf(out2, n2, "%s", s + best + 1);
}

NG_MAYBE_UNUSED static void ui_modal_open_path(sqlo_app* a, int ask, const char* path);
NG_MAYBE_UNUSED static void ui_modal_open(sqlo_app* a, int kind, int tab) {
    const ui_menuitem* mi = (kind == MODAL_UNSAVED) ? ui_modal_unsaved : ui_modal_connect;
    ui_modal* m = &a->modal;
    m->kind = kind; m->tab = tab; m->sel = 0; m->def = 0;
    /* the kind changed: unwind the pill windows the way the gate's kind
       guards did - a form closed mid-slide does not keep the loop drawing
       for pills nobody can see */
    ui_anim_stop_range(UI_ANIM_SEG_C0, UI_ANIM_SEG_O2);
    /* Stage 3b: the dialog grows out of its own centre from here (the paint
       that scales it reads this ramp; ui_modal_xf in ui_conn.h). The
       harness settles the ramp before every shot, so the grow costs the
       session nothing. */
    ng_expand_start(&m->anim, a->nowMs);
    ui_anim_reg(UI_ANIM_MODAL, a->nowMs, NG_POPUP_EXPAND_MS);
    /* The height ramp belongs to a press on this opening's form: a fresh dialog
       rides no leftover ramp, whatever the last one left armed. */
    m->hFrom = 0; m->hSeg = -1; m->hRamp = 0;
    /* A dialog that has not been laid out has no geometry. Left at the previous
       dialog's numbers, the boxes would report places on screen that are now the
       middle of nothing - and a driver that clicks those numbers clicks outside
       the panel, which cancels it. */
    m->pw = 0; m->ph = 0;
    m->nbtn = (kind == MODAL_CONNECT || kind == MODAL_PATH) ? 2 : UI_MODAL_MAXB;
    if (kind == MODAL_CONNECT) m->sel = -1;   /* Tab belongs to the fields here, so
                                                 no button wears the focus ring */
    for (int i = 0; i < m->nbtn; i++) {
        m->act[i] = mi[i].act;
        snprintf(m->label[i], sizeof m->label[i], "%s", mi[i].label);
    }
    if (kind == MODAL_CONNECT) {
        /* Prefilled from the last attempt - the password excepted. A dialog that
           reopens with the old password sitting in the box connects with it the
           moment Enter is pressed. */
        snprintf(m->q, sizeof m->q, "Connect to Database");
        m->sub[0] = m->sub2[0] = 0;
        m->err[0] = 0;
        m->nF = UI_MODAL_MAXF;
        /* A new connection opens on SQL Server whatever the tab behind the dialog
           is sitting on. SQLite is the fallback the program starts with rather than
           a destination anybody chose, so a form copying the current tab would open
           on the file half for most people - and a file connection is asked for by
           name in the explorer, where the file is already listed.

           A connection that already exists does not come through here: the greyed
           row in the explorer fills this form from its own record. */
        m->type = CONN_T_TSQL;
        /* The form opens on the half the current connection speaks. A server
           connection says its own mode (ci.auth, the number the record and the
           file use); a file connection has no mode to speak of, and the form
           falls back to what it can see - an account in hand means that
           account's mode. */
        m->auth = ui_db(a).ci.kind == DB_TSQL
                ? (ui_db(a).ci.auth == DAT_CONNA_WIN ? CONN_A_WIN : CONN_A_SQL)
                : (ui_db(a).ci.user[0] ? CONN_A_SQL : CONN_A_WIN);
        m->enc  = (ui_db(a).ci.encrypt >= 0 && ui_db(a).ci.encrypt <= NG_ENC_REQUIRE)
                ? ui_db(a).ci.encrypt : NG_ENC_REQUEST;
        /* The file-mode selector opens on Open Existing every time. The box it
           sits above is seeded with a name that is already there (the current
           connection's file), and a form that reopened with New File marked
           would offer to create a name it is already holding; the choice made
           in one opening of the form is the choice of that opening, and does
           not travel to the next. */
        m->fmode = CONN_FMODE_OPEN;
        /* The four segmented controls open showing their segment without a
           slide (libs/ui/ui_seg.h): a pill that slid in from nowhere on the
           dialog's first frame is a pill nobody chose. The choice made in one
           opening starts the slide from here on. */
        ui_seg_slide_init(&m->seg[0], m->type);
        ui_seg_slide_init(&m->seg[1], m->auth);
        ui_seg_slide_init(&m->seg[2], m->enc);
        ui_seg_slide_init(&m->seg[3], m->fmode);
        char port[16];
        port[0] = 0;
        if (ui_db(a).ci.port > 0) snprintf(port, sizeof port, "%d", ui_db(a).ci.port);
        ui_form_field_init(a, F_FILE,   "Database file",  ui_db(a).ci.file, 0);
        ui_form_field_init(a, F_SERVER, "Server address", ui_db(a).ci.server, 0);
        ui_form_field_init(a, F_PORT,   "Port (blank = default)", port, 0);
        ui_form_field_init(a, F_USER,   "User name",      ui_db(a).ci.user, 0);
        ui_form_field_init(a, F_PASS,   "Password",       "", 1);
        ui_form_field_init(a, F_DB,     "Database",       ui_db(a).ci.database, 0);
        /* The Database box is a combobox: seeded with the same value
           the F_DB slot holds, wearing the last list this session fetched. */
        ui_conn_db_init(a);
        m->foc = -1; m->defF = -1;
        ui_modal_vis(m);
    } else if (kind == MODAL_PATH) {
        /* The path box is opened by ui_modal_open_path, which seeds the field and
           the offers; this branch only exists so the generic entry point leaves a
           panel that is coherent even if nothing seeds it. */
        snprintf(m->q, sizeof m->q, "File");
        m->sub[0] = m->sub2[0] = 0;
        m->err[0] = 0;
        m->nF = UI_MODAL_MAXF;
        m->foc = F_FILE;
        m->defF = F_FILE;
        m->ask = PATH_ASK_OPEN;
        m->nRec = 0; m->selRec = -1;
    } else {
        /* The unsaved question, named after the tab it asks about, so the person
           knows which tab's work is at stake before deciding what happens to
           it. No fields: the question has one answer shape - the three buttons. */
        const char* who = (tab >= 0 && tab < a->nTab) ? a->tab[tab].title : "this tab";
        snprintf(m->q, sizeof m->q, "Save changes to %s?", who);
        snprintf(m->sub, sizeof m->sub,
                 "%s has changes that have not been saved. Closing the tab discards them.", who);
        m->err[0] = 0;
        m->nF = 0;
    }
    m->sub2[0] = 0;
    /* Whatever was floating under the scrim has to go: a completion popup behind
       a dialog is one the user cannot see but Tab still accepts, and a menu left
       open keeps a hit target that the scrim is supposed to own. */
    ui_intelli_close(a);
    ui_ctx_close(a);
    ui_close_menu(a);
    /* The toolbar's database list too: it is drawn in the overlay pass after the
       whole view model (ui_draw), so one left open here hangs over this dialog
       and its Connect/Cancel buttons - the scrim cannot hide it by paint order,
       and a press on its rows would pick a database behind the dialog. */
    ui_combo_close(&a->toolDb);
    a->focus = UI_FOCUS_NONE;
}
NG_MAYBE_UNUSED static void ui_modal_close(sqlo_app* a) {
    a->modal.kind = MODAL_NONE; a->modal.tab = -1; a->modal.nbtn = 0;
    /* the form is gone: its pill windows go quiet with it, exactly as the
       gate's MODAL_CONNECT / MODAL_OPTIONS guards read them */
    ui_anim_stop_range(UI_ANIM_SEG_C0, UI_ANIM_SEG_O2);
    /* A waiting execute does not outlive the form it was waiting behind: a
       cancelled reconnect is a query that stays where it was. */
    a->execTab = -1;
    /* A pending tab close does not outlive the form it was waiting behind
       either: a Save As that was given up on leaves its tab open, with its
       work and its copy intact. */
    a->closeTab = -1;
    /* The connect form's password box is wiped byte for byte as the dialog goes
       away. Nothing reads the box once the form is shut, the connection keeps no
       copy of its own (dat_db_open zeroes what it is handed), and a 256-byte
       field that keeps the typed bytes is a secret a memory scan of the session
       can still find - the one the saved-connection file promises never to hold.
       The form opens empty next time: the only thing a person sees is that a
       closed dialog no longer remembers what was typed into it. */
    ui_bzero(a->modal.f[F_PASS].v, sizeof a->modal.f[F_PASS].v);
    /* the dialog's combobox stops holding the keyboard with the dialog (phase
       35); a combobox owned elsewhere keeps its own */
    if (a->combo == &a->modal.dbc) a->combo = NULL;
    if (a->focus == UI_FOCUS_NONE) a->focus = UI_FOCUS_EDITOR;
}
