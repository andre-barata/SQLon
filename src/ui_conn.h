/* SQLon - ui_conn.h
   saved connections and the list of them, the live connection slots, and the
   modal dialog's machinery: placement, painting, press, click and keys. One TU,
   included by ui.h; a section may call what is defined above it. */

/* --------------------------------------------------- saved connections ---
   The saved list, the one file it comes from, and the form fields filled from
   it. Everything that touches the connection file goes through this section, so
   there is exactly one place to ask whether a password could get written. */

/* Read the file at startup. A file that is not there is not worth mentioning - a
   first run has no connections - but a file that is there and cannot be read is:
   the complaint goes to the Messages panel, where the other things the program
   could not do are written. */
/* The two halves of the connection-type control, named once: the layout measures
   the pair and the drawing prints the words into that width, so the names are
   never copied or reworded. The order is the order on screen and matches
   CONN_T_*: SQL Server first. */
static const char* const ui_conn_typeName[2] = { "SQL Server", "SQLite file" };
/* The two halves of the authentication control, named once for the same reason:
   the layout measures the pair, the cell prints the word, and two vocabularies
   drift. The order matches CONN_A_*. */
static const char* const ui_conn_authName[2] = { "SQL Server auth", "Windows auth" };
/* The two halves of the SQLite file-mode control, named once for the same
   reason. The order is the order on screen and matches CONN_FMODE_*: New File
   first, the order the question is asked in. */
static const char* const ui_conn_fileModeName[2] = { "New File", "Open Existing" };

/* The pad a control adds around its measured label, written once so the measured
   sites cannot drift: a segmented cell gets 12 px a side so the pair reads as
   one control, a dialog button 15. */
#define UI_MODAL_SEGPAD 24
#define UI_MODAL_BTNPAD 30

/* The track width a two-cell control measures to: the longer of its two
   labels, plus the pad the cells share. The type, auth and file-mode controls
   size their pairs this one way, so they cannot drift into three ideas of
   "as wide as the longer word". */
NG_MAYBE_UNUSED static int ui_conn_pairw(sqlo_app* a, const char* const* names) {
    return ng_max(ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, names[0], 0),
                  ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, names[1], 0))
           + UI_MODAL_SEGPAD;
}

NG_MAYBE_UNUSED static void ui_conn_init(sqlo_app* a) {
    static char text[NG_CONN_FILE_MAX];   /* one buffer: runs at startup and
                                               after a connection, never while
                                               painting */
    a->connFile[0] = 0;
    a->conns.n = 0;
    if (dat_config_file(a->connFile, (int)sizeof a->connFile, "connections.ini") != 0) {
        ui_msg_add(a, "No folder was found to keep connections in, so they will be remembered for this session only.", 1);
        return;
    }
#ifdef DAT_WITH_TDS
    /* The TLS protocol floor cannot be set through dblib at all, so it is set the
       way FreeTDS allows: a file, pointed at with FREETDSCONF. Done here rather
       than at the first Connect because dbinit() reads the configuration. A
       person who set FREETDSCONF themselves is left alone. See
       sqlo_tds_conf_prepare for what the two lines are for. */
    char tdsConf[NG_PATH_MAX];
    if (dat_config_file(tdsConf, (int)sizeof tdsConf, "freetds.conf") == 0 &&
        sqlo_tds_conf_prepare(tdsConf, dat_tds_conf, (int)sizeof(dat_tds_conf) - 1) < 0)
        ui_msg_add(a, "The settings that let older SQL Server servers negotiate TLS could not be written, so an encrypted connection to a server without a TLS 1.2 update may fail.", 1);
#endif
    char why[NG_MSG_MAX] = "";
    int rc = dat_conn_load(a->connFile, &a->conns, text, (int)sizeof text, why, (int)sizeof why);
    if (rc == -1)
        ui_msg_add(a, "The saved connections could not be read.", 1);
    else if (rc == 1 && why[0]) {
        char line[NG_MSG_MAX + NG_PATH_MAX];
        snprintf(line, sizeof line, "The connection file was read with one thing skipped: %s", why);
        ui_msg_add(a, line, 1);
    }
}

/* What happens after ui_init and before the first frame: saved connections mean
   the explorer already shows them - the rows are in the tree the first frame
   draws - and no dialog pops up over it; none saved, the Connect form opens as
   the first thing on screen, the only door to a first connection. */
NG_MAYBE_UNUSED static void ui_startup(sqlo_app* a) {
    if (a->conns.n == 0 && a->modal.kind == MODAL_NONE)
        ui_modal_open(a, MODAL_CONNECT, -1);
}

/* Write the whole list. The text buffer is the caller's to refuse: if the list
   does not fit, the file that is already there stays as it was - losing every
   saved connection is worse than not gaining one. */
NG_MAYBE_UNUSED static int ui_conn_write(sqlo_app* a) {
    static char text[NG_CONN_FILE_MAX];
    char why[NG_MSG_MAX] = "";
    if (!a->connFile[0]) return -1;
    if (dat_conn_save(a->connFile, &a->conns, text, (int)sizeof text, why, (int)sizeof why) != 0) {
        char line[NG_MSG_MAX + NG_PATH_MAX];
        snprintf(line, sizeof line, "The saved connections could not be written: %s", why);
        ui_msg_add(a, line, 1);
        ui_status(a, "The connection list could not be saved");
        return -1;
    }
    return 0;
}

/* Put a saved connection into the form. The password box is emptied - it was never
   stored - and the status line says so rather than leaving the person to discover
   an empty box by failing to connect. */
NG_MAYBE_UNUSED static void ui_field_putv(ui_field* f, const char* v) {
    /* A box's caret belongs to its text: a value put in without moving the caret
       leaves it past the end of the new text. */
    ui_field_set(f, v ? v : "");
    f->view = 0; f->viewKnown = 0;
}
NG_MAYBE_UNUSED static void ui_conn_fill(sqlo_app* a, int i) {
    ui_modal* m = &a->modal;
    if (i < 0 || i >= a->conns.n) return;
    const dat_connrec* r = &a->conns.r[i];
    m->type = (r->type == DAT_CONNT_TSQL) ? CONN_T_TSQL : CONN_T_SQLITE;
    m->auth = (r->auth == DAT_CONNA_WIN) ? CONN_A_WIN : CONN_A_SQL;
    m->enc  = (r->encrypt >= 0 && r->encrypt <= NG_ENC_REQUIRE)
            ? r->encrypt : NG_ENC_REQUEST;
    char rport[16];
    rport[0] = 0;
    if (r->port > 0) snprintf(rport, sizeof rport, "%d", r->port);
    ui_field_putv(&m->f[F_FILE],   r->file);
    ui_field_putv(&m->f[F_SERVER], r->server);
    ui_field_putv(&m->f[F_PORT],   rport);
    ui_field_putv(&m->f[F_USER],   r->user);
    ui_field_putv(&m->f[F_PASS],   "");
    ui_field_putv(&m->f[F_DB],     r->database);
    /* the Database box is the combobox: seeded with the same value,
       and any list it had open belongs to the record being replaced */
    ui_field_putv(&m->dbc.fld, r->database);
    ui_combo_close(&m->dbc);
    m->err[0] = 0;
    /* The name that arrived is an offer, not a draft: shown selected, so the next
       keystroke replaces it instead of gluing itself to the end. */
    if (m->type == CONN_T_SQLITE) ui_field_select_all(&m->f[F_FILE]);
    else                          ui_field_select_all(&m->f[F_SERVER]);
    /* ...and the caret goes to the box the record cannot fill: a saved connection
       holds no password, so a form filled from one is unfinished in exactly one
       place, and the keyboard should already be there. */
    m->foc = (m->type == CONN_T_SQLITE) ? F_FILE
           : (m->auth == CONN_A_SQL) ? F_PASS : F_SERVER;
    ui_modal_vis(m);
    if (r->type == DAT_CONNT_TSQL && r->auth == DAT_CONNA_SQL)
        ui_status(a, "Filled from the saved connection. No password is stored: type it.");
    else
        ui_status(a, "Filled from the saved connection");
}

/* Take one out of the list, and out of the file, now rather than on exit: a row
   the person asked to remove that comes back tomorrow is one they will look for
   the Remove on again. */
NG_MAYBE_UNUSED static void ui_conn_remove(sqlo_app* a, int i) {
    if (i < 0 || i >= a->conns.n) return;
    char lab[NG_LABEL_MAX];
    dat_conn_label(&a->conns.r[i], lab, sizeof lab);
    dat_conn_forget(&a->conns, i);
    char line[NG_LABEL_MAX + 64];
    snprintf(line, sizeof line, "Removed %s from the saved connections.", lab);
    ui_msg_add(a, line, 2);
    ui_status(a, "Removed from the saved connections");
    ui_conn_write(a);
}

/* The name the picker answered with. One function takes it, whether the name came
   from the system's dialog or from a script standing in for that dialog, so the
   form cannot have two answers with different rules.

   A name too long for the box is refused and said: half a path connects to a
   different database than the one pointed at, or to none. */
NG_MAYBE_UNUSED static void ui_conn_picked(sqlo_app* a, const char* path) {
    ui_modal* m = &a->modal;
    if ((int)strlen(path) >= (int)sizeof m->f[F_FILE].v) {
        snprintf(m->err, sizeof m->err, "that file's name is longer than this form can hold");
        return;
    }
    snprintf(m->f[F_FILE].v, sizeof m->f[F_FILE].v, "%s", path);
    m->f[F_FILE].caret = (int)strlen(m->f[F_FILE].v);
    m->f[F_FILE].a0 = -1;
    m->foc = F_FILE;
    m->selBr = 0;
    m->err[0] = 0;
    ui_status(a, "Chose a database file");
}

/* Ask the system for the name. The box's own contents are the starting place, so
   the dialog opens in the folder the form is already talking about. Three
   answers, and they are different: 1 named a file, 0 cancelled the search (the
   form keeps what it had), and -1 has no shell to ask. A form cannot open a
   second modal over itself, so -1 puts its reason on the form's error line. */
NG_MAYBE_UNUSED static void ui_conn_browse(sqlo_app* a) {
    ui_modal* m = &a->modal;
    if (!m->brOn) return;
    /* The shell starts from the name in the box when that name is a file;
       anything else starts the search where the shell starts. The name in the box
       is what gets *replaced* by the answer, not where the search starts.
       `a->pickSeed` records the question asked, the half a script cannot see in a
       screenshot. */
    char seed[NG_PATH_MAX];
    dat_conn_seed(m->f[F_FILE].v, seed, (int)sizeof seed);
    snprintf(a->pickSeed, sizeof a->pickSeed, "%s", seed);
    char io[NG_PATH_MAX];
    io[0] = 0;
    /* The dialog matches the selector: New File asks the shell to save a new file,
       Open Existing to open one that is there. Both carry the database's own
       filter: a picker that lists only .sql files hides the file being pointed at. */
    int r = sqlo_path_pick(m->fmode == CONN_FMODE_NEW ? SQLO_PICK_DB_SAVE : SQLO_PICK_DB,
                           m->fmode == CONN_FMODE_NEW ? "Save a new database file"
                                                      : "Open a database file",
                           seed, io, (int)sizeof io);
    if (r == 1) { ui_conn_picked(a, io); return; }
    if (r < 0)
        snprintf(m->err, sizeof m->err,
                 "this build has no file picker - type the path instead");
}

/* ---- the connections this session has open ------------------------------ */
/* Two connections are the same connection when opening either would reach the
   same place - the rule the saved list already uses, asked of the ones that are
   open. Login is not part of it, and neither is the account. For SQLite the
   address is the file, compared the way a tab's path is compared (`dat_path_same`:
   absolutes, folds separators, folds case where the operating system does). A
   name that is not a file - a URI, a colon name - is never the same place as
   anything, and gets a connection of its own. */
NG_MAYBE_UNUSED static int ui_conn_same(const dat_conninfo* x, const dat_conninfo* y) {
    if (x->kind != y->kind) return 0;
    if (x->kind == DB_TSQL)
        /* The port belongs to the address: a server reached on 1433 and the same
           host reached on 1444 are two connections. The encryption level is not
           part of it - it says how the trip is made, not where it goes. */
        return x->port == y->port && !strcmp(x->server, y->server) && !strcmp(x->database, y->database);
    if (!dat_conn_is_file(x->file) || !dat_conn_is_file(y->file)) return 0;
    return dat_path_same(x->file, y->file);
}
NG_MAYBE_UNUSED static int ui_live_find(const sqlo_app* a, const dat_conninfo* ci) {
    for (int i = 0; i < a->nLive; i++)
        if (a->live[i].db.connected && ui_conn_same(&a->live[i].db.ci, ci)) return i;
    return -1;
}
NG_MAYBE_UNUSED static int ui_live_spare(const sqlo_app* a) {
    return a->nLive < SQLO_LIVE_MAX ? a->nLive : -1;
}
/* ---- explorer reload ----------------------------------------------------
   What was open is remembered by path, not by pointer: a reload builds new
   objects. */
#define UI_OPEN_MAX   64
#define UI_OPEN_PATH  160
typedef struct { char path[UI_OPEN_MAX][UI_OPEN_PATH]; int n; } ui_openlist;

NG_MAYBE_UNUSED static void ui_open_record(dat_obj* o, const char* prefix, ui_openlist* out) {
    char buf[UI_OPEN_PATH];
    for (int i = 0; i < o->nchild; i++) {
        dat_obj* c = o->child[i];
        const char* path = c->name;
        if (prefix[0]) {
            if (strlen(prefix) + strlen(c->name) + 2 > sizeof buf) continue;   /* too deep to name */
            snprintf(buf, sizeof buf, "%s/%s", prefix, c->name);
            path = buf;
        }
        if (c->expanded && out->n < UI_OPEN_MAX) {
            size_t l = strlen(path);
            if (l >= UI_OPEN_PATH) l = UI_OPEN_PATH - 1;
            memcpy(out->path[out->n], path, l);
            out->path[out->n][l] = 0;
            out->n++;
        }
        if (c->loaded) ui_open_record(c, path, out);
    }
}
/* Open one branch again, loading each level on the way down: an expanded node
   whose children were never read draws an arrow with nothing underneath it.
   The db argument is the tree's own connection - the slot the root was built
   into - and not whichever connection is in front: a reload re-reads through
   the handle the tree carries, so a second connection's tree is never re-opened
   through the first connection's catalog. */
NG_MAYBE_UNUSED static void ui_open_apply(dat_db* db, dat_obj* root, const char* path) {
    for (const char* seg = path; seg && *seg; ) {
        const char* slash = strchr(seg, '/');
        size_t len = slash ? (size_t)(slash - seg) : strlen(seg);
        char name[NG_NAME_MAX];
        if (len >= sizeof name) len = sizeof name - 1;
        memcpy(name, seg, len); name[len] = 0;
        dat_db_expand(db, root);
        dat_obj* next = NULL;
        for (int i = 0; i < root->nchild; i++)
            if (!strcmp(root->child[i]->name, name)) { next = root->child[i]; break; }
        if (!next) return;                       /* renamed or dropped: stop here */
        next->expanded = 1;
        root = next;
        seg = slash ? slash + 1 : NULL;
    }
}

/* One builder for every catalog tree in the explorer - a connect, the reload
   after a statement that changes the catalog, and the system-databases toggle
   all rebuild through it. The root is cataloged from the connection of the slot
   it is built into, and stamped with that slot all the way down: a node that
   does not know its connection answers for slot zero, and the explorer lists
   one connection's objects under another's tree. The open list, when given, is
   re-read through the same slot's handle. */
NG_MAYBE_UNUSED static void ui_tree_build(sqlo_app* a, int slot, const char* title, ui_openlist* open) {
    if (slot < 0 || slot >= a->nLive) { a->treeDirty = 1; return; }
    if (a->live[slot].root) {
        dat_obj_free(a->live[slot].root);
        a->live[slot].root = NULL;
    }
    /* The mark belonged to the tree that is going away: the connection's
       remembered place is the new tree's to earn again. */
    a->live[slot].sel = NULL;
    const char* t = (title && title[0]) ? title
                  : (a->live[slot].db.ci.title[0] ? a->live[slot].db.ci.title : "Object Explorer");
    a->live[slot].root = dat_obj_new(OK_SERVER, t, NULL);
    dat_db_catalog(&a->live[slot].db, a->live[slot].root);
    if (a->live[slot].root) {
        /* The server node starts open - the folders under it are the first thing
           the explorer is for - and loaded, because the catalog above already
           filled them; an unloaded mark would draw the arrow with nothing
           underneath. */
        a->live[slot].root->expanded = 1;
        a->live[slot].root->loaded = 1;
        /* The stamp that binds every node below to this slot's connection: the
           flatten asks it to open a lazy branch, ui_tree_toggle reads it to
           expand one, and the crossover guard counts it when a node answers for
           a connection other than the one whose tree it hangs under. */
        ui_live_own(a->live[slot].root, slot);
        if (open)
            for (int i = 0; i < open->n; i++)
                ui_open_apply(&a->live[slot].db, a->live[slot].root, open->path[i]);
    }
    /* The tree under this slot is new objects: every tab that rides this
       connection re-points at the new root, and the tabs whose trees did not
       move keep theirs - a tab left on the freed root would break the
       completion popup's rule inside the linter. */
    ui_lint_sync(a);
    /* The mark does not ride pointer equality: a free-then-alloc of the same
       size may hand the new root the old address (macOS's allocator does), and
       ui_lint_sync would then see no change and leave the rules stale. The
       tree is new either way - say so. */
    for (int i = 0; i < a->nTab; i++)
        if (a->tab[i].live == slot) a->tab[i].ed.dirty = 1;
    a->treeDirty = 1;
}

/* The catalog tree of the connection that just worked, built by the one builder
   every tree in the explorer uses. The slot is named rather than taken from the
   tab in front: a connect leaves the typing tab on its own connection, and
   building the tree into the slot the front tab rides would put one connection's
   tables under another's root. Nothing is expanded past the root here: the tree
   stays shut until a hand opens it, and the opening of a database carries its
   Tables / Views / Programmability folders with it (see ui_tree_toggle) - the
   table list arrives when it is asked for, not when the connection is made. */
NG_MAYBE_UNUSED static void ui_live_tree(sqlo_app* a, int slot, const char* title) {
    ui_live_sync(a);
    /* A slot that is not open gets no tree: building into a closed or never-open
       slot would put a root where no connection is. */
    if (slot < 0 || slot >= a->nLive) { a->treeDirty = 1; return; }
    ui_tree_build(a, slot, title, NULL);
    /* The fresh tree arrives shut at the connection node: the builder opens the
       server node because a reload re-opens what was open; the first impression
       of a connection that just worked is a reveal instead - the landing
       (ui_conn_landed) opens the node through the same door a hand's click
       takes. The rebuilds that are not a connect (refresh, the system-databases
       toggle) keep the builder's open root: they re-open a tree the reader had,
       not introduce one the reader is watching arrive. */
    if (a->live[slot].root) a->live[slot].root->expanded = 0;
    /* The fresh tree marks nothing: the highlight is the user's to give, by a
       click or a key press on a row. */
    a->treeSel = -1;
    a->nRow = 0;
}
/* Open a connection and make it the one the editor talks to - one door for the
   Connect dialog, a file named on the command line and a scripted session, so
   one connection at a time is a choice, not a fact of the program. Returns the
   slot on success and -1 on failure, with the reason in `err`. An address
   already open is not opened again - see ui_live_find: the connect lands on the
   connection that is open. A file or a server beside them is a different place
   and gets its own tree. */
NG_MAYBE_UNUSED static int ui_live_open(sqlo_app* a, const dat_conninfo* ci, char* err, int errN) {
    if (err && errN > 0) err[0] = 0;
    int at = ui_live_find(a, ci);
    if (at >= 0) { a->curLive = at; return at; }
    /* The none-slot (curLive == SQLO_LIVE_NONE, set by ui_live_sync) is no place
       for a connection: every new connection takes a slot of its own, and a full
       session says so rather than pushing past the cap. */
    int slot = ui_live_spare(a);
    if (slot < 0) {
        if (err) snprintf(err, errN,
            "This session already has %d connections open. Disconnect one first.", SQLO_LIVE_MAX);
        return -1;
    }

    /* Opened somewhere else and moved in afterwards. A failed attempt must leave
       the connection it replaced exactly where it was: a Connect that fails would
       otherwise take a working connection with it. */
    dat_db fresh;
    memset(&fresh, 0, sizeof fresh);
    if (dat_db_open(&fresh, ci, err, errN) != 0) {
        if (err && errN > 0 && !err[0]) snprintf(err, errN, "cannot connect");
        return -1;
    }
    if (slot < a->nLive) {
        dat_db_close(&a->live[slot].db);
        if (a->live[slot].root) { dat_obj_free(a->live[slot].root); a->live[slot].root = NULL; }
        a->live[slot].sel = NULL;
        /* The tabs that ride the connection being replaced drop its tree with
           it; the connect's rebuild re-points them when the new tree arrives.
           (Defensive: ui_live_spare only ever answers a spare slot or -1, so
           this branch is a guard, not a path today.) */
        ui_lint_sync(a);
    } else {
        a->nLive = slot + 1;
        a->live[slot].root = NULL;
    }
    a->live[slot].db = fresh;
    /* The driver was told about the address of `fresh`, which is a local that is
       about to stop existing. Re-stamp it, or the next message the server sends
       writes into a returned stack frame. */
    dat_db_own(&a->live[slot].db);
    /* ...and the same for the errhandler's destination: a client/protocol error
       belongs in the Messages pane beside the server's own errors. */
    a->live[slot].db.cliErrFn = ui_client_err;
    a->live[slot].db.cliErrCtx = a;
    a->curLive = slot;
    return slot;
}
/* Say which slot a tree belongs to, all the way down: the explorer asks the node
   under the pointer which connection to open, and a node that does not know
   cannot answer. */
NG_MAYBE_UNUSED static void ui_live_own(dat_obj* o, int owner) {
    if (!o) return;
    o->owner = owner;
    for (int i = 0; i < o->nchild; i++) ui_live_own(o->child[i], owner);
}
/* Close one connection and take its tree out of the explorer. The slots after it
   move down - the explorer lists them in order and a hole would be a row that
   names nothing - so every owner index below the hole is re-stamped, and every
   tab that was talking to the closed connection says "not connected": its text
   is kept, so the query can be re-opened on a connection by name. */
NG_MAYBE_UNUSED static void ui_live_close(sqlo_app* a, int slot) {
    if (slot < 0 || slot >= a->nLive) return;
    /* The tabs that were on this connection remember it before it goes: the
       capture reads the connection's record while the record is still there,
       so a tab whose connection closed says - and can reopen - the address it
       was working against. */
    for (int i = 0; i < a->nTab; i++)
        if (a->tab[i].live == slot) ui_memo_capture(a, &a->tab[i], slot);
    dat_db_close(&a->live[slot].db);
    if (a->live[slot].root) { dat_obj_free(a->live[slot].root); a->live[slot].root = NULL; }
    a->live[slot].sel = NULL;
    for (int i = slot; i + 1 < a->nLive; i++) a->live[i] = a->live[i + 1];
    /* Every connection that moved down an array slot moved address too, and the driver
       is still pointing at the slot it was opened into. */
    for (int i = slot; i < a->nLive; i++) dat_db_own(&a->live[i].db);
    a->nLive--;
    if (a->nLive < 0) a->nLive = 0;
    for (int i = 0; i < a->nLive; i++) ui_live_own(a->live[i].root, i);
    if (a->curLive >= a->nLive) a->curLive = a->nLive ? a->nLive - 1 : 0;
    /* A tab that was on the connection that closed has no connection. Moving it onto
       whichever one happens to have taken its slot would run its query against a
       server the person never chose; the tab says "not connected" instead, and keeps
       its text so the query can be re-opened on a connection by name. */
    for (int i = 0; i < a->nTab; i++) {
        if (a->tab[i].live == slot) a->tab[i].live = -1;
        else if (a->tab[i].live > slot) a->tab[i].live--;
    }
    /* The tabs' connections moved down a slot or went away: the linter's
       catalog pointer follows each tab to the tree it now rides, or to
       nothing - the freed root is not anyone's to point at. */
    ui_lint_sync(a);
    ui_live_sync(a);
    ui_intelli_close(a);
    ui_carry_clear(a);
    /* The rows the connection left behind are gone with it: nothing stays marked,
       and the mark the user makes next is on a row that exists. */
    a->treeSel = -1;
    a->nRow = 0;
    a->treeDirty = 1;
}
/* Re-read which connection is in front: it is the one the tab in front belongs
   to, and nothing else. Derived rather than remembered, because a remembered
   slot can disagree with the tab after a disconnect shifts the array. A tab
   with no connection talks to the none-slot, which answers "not connected"
   and nothing else. */
NG_MAYBE_UNUSED static void ui_live_sync(sqlo_app* a) {
    ui_tab* t = ui_cur(a);
    a->curLive = (t && t->live >= 0 && t->live < a->nLive) ? t->live : SQLO_LIVE_NONE;
}
/* Give a tab its connection. Called when the tab is made, and when a Connect answers
   the tab that asked for it - never on a click somewhere else, because the binding is
   the tab's identity as much as its text is. */
NG_MAYBE_UNUSED static void ui_tab_bind(sqlo_app* a, ui_tab* t, int live) {
    if (!t || live < 0 || live >= a->nLive) return;
    t->live = live;
    sqlo_ed_set_dialect(&t->ed, dat_db_dialect(&a->live[live].db));
    /* The catalog the tab's queries will run against: the connection's tree,
       or NULL until the tree is loaded - the build re-points it when it is. */
    sqlo_ed_set_catalog(&t->ed, a->live[live].root);
    if (t == ui_cur(a)) ui_live_sync(a);
}
/* The tab a connection that just worked belongs to: the one that was typing, if
   it had no connection of its own. A tab that already rides another connection
   keeps it. Nothing is lost by the typing tab staying where it is - the new
   connection stands in the explorer with its own tree, and its rows carry the
   buttons that open tabs on it. Named once because three things make
   connections - the Connect dialog, a file named on the command line, and a
   scripted session - and a rule written in only one of them is a rule the other
   two break. */
NG_MAYBE_UNUSED static void ui_conn_take(sqlo_app* a, int slot) {
    ui_tab* t = ui_cur(a);
    if (t && t->live >= 0 && t->live < a->nLive && t->live != slot) return;
    ui_tab_bind(a, t, slot);
}
/* A new editor tab for an already open connection. The tab that is typing does
   not move, and no connection makes this tab by itself: the rows that ask for
   it - a table's script button, a database's new-query button - are a hand, and
   the walk in test/scripts/autotab.script holds the line. */
NG_MAYBE_UNUSED static int ui_new_tab_on(sqlo_app* a, int live) {
    int i = ui_new_tab(a, NULL);
    if (i >= 0) ui_tab_bind(a, &a->tab[i], live);
    return i;
}

/* Where a connection that worked leaves the reader: when the connect named a
   database, the explorer opens to it - its node selected, expanded down to
   Tables - and the tab that asked for the connection carries the database it
   landed on, so the toolbar combobox follows the tab in front. The landing opens
   no tab of its own: a connection is not a query - the database's row carries
   the button that opens one, and the combobox USEs the name for the rest. A
   connection that named no database leaves the tree where it was. The Tables
   node of the connection opens either way - ui_conn_tables_open - because the
   table list is the thing one goes to a database for. */
NG_MAYBE_UNUSED static void ui_conn_landed(sqlo_app* a, int slot, const char* dbname) {
    if (slot < 0 || slot >= a->nLive) return;
    /* The connection node opens the way a click would - the reveal the fresh
       tree was built shut for (ui_live_tree). This is the one place every
       connection that worked goes through, so a connect, a reconnect and a
       saved row clicked open all land with the same reveal; a connection that
       failed never reaches here. A node already open is left alone. */
    ui_tree_conn_open(a, slot);
    if (dbname && dbname[0]) {
        /* Where the session actually is, not where the form asked it to be: the
           connect-time guarantee (dat_db_land) makes the two the same name when
           the server honours the ask. An empty curDb (the DB_NAME() question
           went unanswered) falls back to the asked name. */
        const char* landed = a->live[slot].db.curDb[0] ? a->live[slot].db.curDb : dbname;
        ui_tree_show_db(a, slot, landed);
        /* The tab that asked for the connection is the one that rides it, when
           ui_conn_take could bind it, and the database the riding tab landed on
           is the database that tab is on: the toolbar combobox follows the tab
           in front. */
        ui_tab* t = ui_cur(a);
        if (t && t->live == slot) snprintf(t->db, sizeof t->db, "%s", landed);
    }
    ui_conn_tables_open(a, slot, dbname);
}

/* Everything that follows a connection that worked: the saved list, the tree, the
   dialect of every tab, and the two sentences - extracted so a connection is
   adopted through one path, the one place that writes the saved list, builds the
   tree, and re-dialects the tabs. The sentences come in as arguments so the
   caller phrases them: the message line is "Connected.", the status bar reads
   "Connected to X". */
NG_MAYBE_UNUSED static void ui_conn_adopted(sqlo_app* a, const char* msg, const char* status) {
    /* The connection that just worked: ui_live_open made it current. Captured
       here because the tab in front may keep a connection of its own - the tree
       and the dialect below are the new connection's business either way. */
    const int slot = a->curLive;
    /* The record is built from what the connection actually is, not from a form:
       whoever made the connection has already put its fields in `ci`, and a
       second copy of that mapping could put a field in the wrong box. */
    const dat_conninfo ci = ui_db(a).ci;
    /* A connection that worked is the one worth finding again, so this is where
       the list is written - not a "remember this" box to leave ticked. The name
       is kept and the password is not: dat_conn_serialize has no key for it. */
    {
        dat_connrec cr;
        int keep = 1;
        memset(&cr, 0, sizeof cr);
        if (ci.kind == DB_TSQL) {
            cr.type = DAT_CONNT_TSQL;
            /* The mode the connection was made with, by the same number the form
               and the file use - not a reading of the user box: a SQL Server
               login typed without a user name would be remembered as a Windows
               login. */
            cr.auth = ci.auth;
            cr.port = ci.port;
            cr.encrypt = ci.encrypt;
            snprintf(cr.server, sizeof cr.server, "%s", ci.server);
            snprintf(cr.database, sizeof cr.database, "%s", ci.database);
            snprintf(cr.user, sizeof cr.user, "%s", ci.user);
            keep = ci.server[0] != 0;
        } else {
            cr.type = DAT_CONNT_SQLITE;
            snprintf(cr.file, sizeof cr.file, "%s", ci.file);
            /* A record without a file is not a place to come back to: a SQLite
               connection always writes to one, and a row offering an empty name
               would be a row that fails tomorrow. */
            if (!cr.file[0]) keep = 0;
        }
        int dropped = 0;
        if (keep) dat_conn_remember(&a->conns, cr, &dropped);
        if (keep && ui_conn_write(a) == 0 && dropped) {
            char line[NG_MSG_MAX];
            snprintf(line, sizeof line,
                     "Only the %d most recent connections are kept; the oldest one was dropped.", NG_CONN_MAX);
            ui_msg_add(a, line, 1);
        }
    }

    ui_carry_clear(a);
    ui_intelli_close(a);
    ui_live_tree(a, slot, ci.title);
    /* Only the tabs that are on this connection change what they expect to be
       typed: re-dialecting a tab reading another server would colour its
       keywords to the wrong language. */
    ui_live_sync(a);
    for (int i = 0; i < a->nTab; i++)
        if (a->tab[i].live == slot) sqlo_ed_set_dialect(&a->tab[i].ed, dat_db_dialect(&a->live[slot].db));
    ui_msg_add(a, msg, 2);
    if (status && status[0]) ui_status(a, "%s", status);
}

/* Take the dialog's fields as a connection request. On failure the dialog stays
   up with the reason printed in it: the name typed is still in the box, so the
   correction is an edit rather than a reopen. */
/* The saved record, as the connection layer wants it. A saved record carries no
   password - the file has no field for one and the reader refuses a line that
   tries to add one - so a record converted this way is only enough to connect
   with a server authentication that needs none (Windows auth) or with a file
   (SQLite). Everything else goes through the dialog, where the password belongs. */
NG_MAYBE_UNUSED static void ui_conn_rec_ci(const dat_connrec* r, dat_conninfo* ci) {
    /* Built on top of the defaults rather than on zeroed memory: `dat_conninfo`
       holds things a saved file says nothing about - the row limit is the one
       that matters - and a zeroed one of those is the number zero, which is how
       a saved SQLite connection ended up with a root and nothing under it. */
    dat_conninfo_default(ci);
    ci->kind = (r->type == DAT_CONNT_TSQL) ? DB_TSQL : DB_SQLITE;
    ci->auth = (r->auth == DAT_CONNA_WIN) ? DAT_CONNA_WIN : DAT_CONNA_SQL;
    ci->port = r->port;
    ci->encrypt = r->encrypt;
    snprintf(ci->server, sizeof ci->server, "%s", r->server);
    snprintf(ci->database, sizeof ci->database, "%s", r->database);
    snprintf(ci->file, sizeof ci->file, "%s", r->file);
    /* Windows authentication carries no secret to type, so the user field stays
       empty, which is also how the dialog says "this half of the form". */
    if (r->auth == DAT_CONNA_SQL) snprintf(ci->user, sizeof ci->user, "%s", r->user);
    dat_conn_title(ci, ci->title, (int)sizeof ci->title);
}
/* The saved connections that are not open, at the bottom of the explorer: drawn
   back, with a plug on the row's right edge that opens them. This is where a
   connection made before is found again - the explorer already lists the open
   ones, and a list of the closed ones somewhere else would be a second place to
   look for the same thing. A file is named, not pathed: the pane is 280 px wide,
   and "/home/anne/projects/scratch/one.db" is mostly directories. The path is
   what a person checks when the name is not enough, so it is the row's tooltip
   (ui_tree_tip), read from the record rather than copied into the node. */
NG_MAYBE_UNUSED static void ui_off_free(sqlo_app* a) {
    for (int i = 0; i < a->nOff; i++) dat_obj_free(a->offRoot[i]);
    a->nOff = 0;
}
/* Which saved record this row stands for - an index into a->conns, which is what
   the click and the context menu both need. Not the row's place in the greyed
   list: the list leaves out the saved connections that are open. */
NG_MAYBE_UNUSED static int ui_off_index(const sqlo_app* a, const dat_obj* o) {
    if (!o || o->kind != OK_OFFCONN) return -1;
    for (int i = 0; i < a->nOff; i++) if (a->offRoot[i] == o) return a->offRec[i];
    return -1;
}
NG_MAYBE_UNUSED static void ui_off_build(sqlo_app* a) {
    ui_off_free(a);
    for (int i = 0; i < a->conns.n && a->nOff < NG_CONN_MAX; i++) {
        dat_conninfo ci;
        ui_conn_rec_ci(&a->conns.r[i], &ci);
        /* Open already means it is in the explorer as its own tree; showing it
           twice - once live, once greyed - would be a list that contradicts
           itself. */
        if (ui_live_find(a, &ci) >= 0) continue;
        char lab[NG_NAME_MAX];
        dat_conn_label(&a->conns.r[i], lab, (int)sizeof lab);
        if (a->conns.r[i].type == DAT_CONNT_SQLITE) {
            /* the file's own name: the last piece of the path, on either separator,
               because a Windows path saved on one machine is read on another */
            const char* sep = strrchr(lab, '/');
            const char* wsep = strrchr(lab, '\\');
            if (wsep && (!sep || wsep > sep)) sep = wsep;
            snprintf(lab, sizeof lab, "%s", sep ? sep + 1 : lab);
        }
        dat_obj* o = dat_obj_new(OK_OFFCONN, lab, NULL);
        if (!o) continue;
        /* No "(disconnected)" beside the name: the row is drawn back and carries a
           plug that says what clicking it would do. */
        o->owner = SQLO_LIVE_NONE;      /* no connection owns it: nothing to expand */
        a->offRoot[a->nOff] = o;
        a->offRec[a->nOff] = i;         /* the record, not the row's place in the list */
        a->nOff++;
    }
}
/* Does this saved record need a password? Only SQL Server authentication does: a file
   needs no secret, and Windows auth is the server's own logon, which is why the form
   has no user box in that half at all. */
NG_MAYBE_UNUSED static int ui_off_needs_password(const dat_connrec* r) {
    return r->type == DAT_CONNT_TSQL && r->auth == DAT_CONNA_SQL;
}
/* The click on a disconnected row. Either the record is complete and it connects, or
   the one thing the record cannot hold - the password - is missing and the dialog
   opens with the record in it and the caret in that box. */
NG_MAYBE_UNUSED static void ui_off_open(sqlo_app* a, int i) {
    if (i < 0 || i >= a->conns.n) return;
    const dat_connrec* r = &a->conns.r[i];
    if (ui_off_needs_password(r)) {
        ui_action(a, ACT_CONNECT);                  /* the dialog, ... */
        if (a->modal.kind == MODAL_CONNECT) {
            ui_conn_fill(a, i);                     /* ... already filled */
            a->modal.foc = F_PASS;                  /* ... at the box that is empty */
            ui_status(a, "That connection needs its password");
        }
        return;
    }
    dat_conninfo ci;
    ui_conn_rec_ci(r, &ci);
    char err[NG_MSG_MAX] = "";
    int wasOpen = ui_live_find(a, &ci) >= 0;
    int slot = ui_live_open(a, &ci, err, (int)sizeof err);
    ui_bzero(ci.password, sizeof ci.password);
    if (slot < 0) {
        ui_msg_add(a, err, 1);
        ui_status(a, "Connection failed");
        return;
    }
    ui_conn_take(a, slot);
    char status[NG_MSG_MAX];
    snprintf(status, sizeof status, "Connected to %s", ci.title);
    ui_conn_adopted(a, "Connected.", status);
    ui_conn_landed(a, slot, ci.database);
    if (a->live[slot].db.kind == DB_TSQL) {
        char enc[NG_MSG_MAX], line[NG_MSG_MAX + 32];
        dat_enc_sentence(ci.encrypt, a->live[slot].db.encryptedOn, enc, (int)sizeof enc);
        snprintf(line, sizeof line, "Encryption: %s", enc);
        ui_msg_add(a, line, a->live[slot].db.encryptedOn == 0 && ci.encrypt == NG_ENC_REQUIRE);
    }
    (void)wasOpen;
}
/* ---- the Database box as a combobox ---------------------------
   The form's Database box is the reusable combobox (libs/ui/ui_combobox.h):
   editable, so any database name can still be typed, and the arrow asks the
   server for its list of NON-system databases. The rule for "system" is the
   one the explorer already uses - sql_tds_catalog hides the databases the
   server numbered 1..4 unless the server root says otherwise - because the
   list here is built by the same catalog query with showSysDbs left at its
   default.

   The ask is asynchronous: dbopen blocks, and a blocked UI thread is a frozen
   dialog, so the connect runs on a short-lived worker thread and the UI thread
   reads the answer only at frame boundaries (ui_conn_db_poll, called from
   ui_frame). The worker touches nothing but its own snapshot (dbFetchCi) and
   its own buffers; the handover is one atomic flag, published after the last
   byte of the answer is written. FreeTDS' DB-Library is not documented as
   thread-safe against a second connection being opened on another thread at
   the same instant; the window this opens is the price of an unfrozen dialog,
   and a connect is the one moment the program is expected to be idle.

   Success: the list populates the combobox and the list expands by itself.
   Failure: the reason goes on the form's error line and into the Messages
   pane; the box stays as it was. The value in the box, typed or picked, is
   what Connect sends as dat_conninfo.database (see ui_connect_apply). */
/* The combobox's item pool: the widget holds an array of strings, so the names
   live in the store and the pool points into it. The store is static because
   the widget must not outlive the frame that filled it.

   The pool is ONE SERVER'S answer, and it carries the address it was fetched
   for: a form re-addressed to another server must not expand it - that is the
   reported bug, a dialog addressed to the second server wearing the first
   server's database names. The address is stamped when an ask starts and
   checked wherever the list is about to be shown - ui_conn_db_fresh below. */
static char dbPoolStore[UI_COMBO_MAX][NG_NAME_MAX];
static const char* dbPool[UI_COMBO_MAX];
static int  dbPoolN;                             /* how much of it is filled    */
static char dbPoolAddr[NG_NAME_MAX + 12];        /* "server|port" it answers for */

/* The form's server box, trimmed: the address every key, stamp and ask is
   measured by, asked once so the three cannot disagree about the spelling. */
static void ui_conn_db_server(sqlo_app* a, char* out, int n) {
    snprintf(out, (size_t)n, "%s", a->modal.f[F_SERVER].v);
    ui_trim(out);
}

/* The form's own address as a key: the trimmed server and the parsed port the
   ask would use, spelled the same way everywhere one is written or compared, so
   "host" and "host:0" name the same server and never disagree. */
static void ui_conn_db_formkey(sqlo_app* a, char* out, int n) {
    ui_modal* m = &a->modal;
    char server[NG_NAME_MAX];
    ui_conn_db_server(a, server, (int)sizeof server);
    int port = 0;
    const char* p = m->f[F_PORT].v;
    while (*p == ' ') p++;
    if (*p) {
        long v = 0; int ok = 1;
        for (; *p; p++) {
            if (*p < '0' || *p > '9') { ok = 0; break; }
            v = v * 10 + (*p - '0');
            if (v > 65535) { ok = 0; break; }
        }
        if (ok && v > 0) port = (int)v;
    }
    snprintf(out, n, "%s|%d", server, port);
}

/* The pooled list goes: whatever it holds is not this form's answer anymore. */
static void ui_conn_db_clear(sqlo_app* a) {
    dbPoolN = 0;
    dbPoolAddr[0] = 0;
    ui_combo_close(&a->modal.dbc);
    ui_combo_set_items(&a->modal.dbc, (const char* const*)dbPool, 0);
}

/* The pooled list belongs to the server it was fetched for. When the form now
   addresses another one, the list goes with the old address: the arrow asks
   again, and nothing is expanded that the form cannot answer for. A form with
   no address of its own keeps the list - there is no second server to mistake
   it for, and "the last list this session fetched" stands for that case. */
static void ui_conn_db_fresh(sqlo_app* a) {
    char server[NG_NAME_MAX];
    ui_conn_db_server(a, server, (int)sizeof server);
    if (!server[0]) return;
    char key[NG_NAME_MAX + 12];
    ui_conn_db_formkey(a, key, (int)sizeof key);
    if (!strcmp(key, dbPoolAddr)) return;
    ui_conn_db_clear(a);
}

/* The stamp the harness' `dbpop` uses: the list it hands over is the list of
   the server the form is addressed to, exactly as a worker's answer is. */
NG_MAYBE_UNUSED static void ui_conn_db_stamp(sqlo_app* a) {
    ui_conn_db_formkey(a, dbPoolAddr, (int)sizeof dbPoolAddr);
}

#ifdef DAT_WITH_TDS
#include <stdatomic.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

/* The worker's private world: a snapshot of the request, and the buffers its
   answer is written into. The UI thread reads the buffers only after
   dbFetchDone says they are complete. */
static dat_conninfo dbFetchCi;
static char dbFetchBuf[8192];        /* database names, newline-joined        */
static char dbFetchErr[NG_MSG_MAX];  /* why the server could not be reached   */
static _Atomic int dbFetchDone;      /* the worker's last word                */
static int dbFetchOn;                /* the UI's answer: a worker is running  */

static void ui_conn_db_job(void) {
    dat_db db; memset(&db, 0, sizeof db);
    char err[NG_MSG_MAX]; err[0] = 0;
    if (dat_db_open(&db, &dbFetchCi, err, (int)sizeof err) != 0) {
        snprintf(dbFetchErr, sizeof dbFetchErr, "%s", err[0] ? err : "cannot connect");
    } else {
        dat_obj* root = dat_obj_new(OK_SERVER, "databases", NULL);
        if (!root) {
            snprintf(dbFetchErr, sizeof dbFetchErr, "the database list could not be built");
        } else {
            /* showSysDbs is left at its default (0): the catalog query hides the
               server-numbered system databases itself, which is the rule the
               explorer lists by. */
            dat_db_catalog(&db, root);
            size_t used = 0;
            for (int i = 0; i < root->nchild; i++) {
                dat_obj* d = root->child[i];
                if (d->kind != OK_DATABASE) continue;
                size_t l = strlen(d->name);
                if (used + l + 2 >= sizeof dbFetchBuf) break;   /* the list is capped */
                memcpy(dbFetchBuf + used, d->name, l);
                used += l;
                dbFetchBuf[used++] = '\n';
                dbFetchBuf[used] = 0;
            }
            dat_obj_free(root);
        }
        dat_db_close(&db);
    }
    /* The answer is written and this worker's last read of the snapshot is done:
       wipe the password out of it before the flag says the answer is ready, or the
       secret waits in a static until the next ask overwrites it. */
    ui_bzero(dbFetchCi.password, sizeof dbFetchCi.password);
    /* after the last byte of the answer: the flag is the handover */
    atomic_store(&dbFetchDone, 1);
}

#ifdef _WIN32
static DWORD WINAPI ui_conn_db_thr(void* p) { (void)p; ui_conn_db_job(); return 0; }
static int ui_conn_db_spawn(void) {
    HANDLE h = CreateThread(NULL, 0, ui_conn_db_thr, NULL, 0, NULL);
    if (!h) return -1;
    /* detached: the answer travels by dbFetchDone, not by the handle */
    CloseHandle(h);
    return 0;
}
#else
static void* ui_conn_db_thr(void* p) { (void)p; ui_conn_db_job(); return NULL; }
static int ui_conn_db_spawn(void) {
    pthread_t t;
    if (pthread_create(&t, NULL, ui_conn_db_thr, NULL) != 0) return -1;
    pthread_detach(t);
    return 0;
}
#endif
#endif /* DAT_WITH_TDS */

/* The answer applied - by the frame poll below in production, and by the test
   harness' `dbpop` so the populate-and-expand path is covered without a
   server. The list goes into the combobox and the list opens. */
NG_MAYBE_UNUSED static void ui_conn_db_applist(sqlo_app* a, const char* text) {
    ui_modal* m = &a->modal;
    if (m->kind != MODAL_CONNECT) return;
    dbPoolN = 0;
    const char* p = text;
    while (*p && dbPoolN < UI_COMBO_MAX) {
        const char* nl = strchr(p, '\n');
        int len = nl ? (int)(nl - p) : (int)strlen(p);
        if (len > 0) {
            int n = len < NG_NAME_MAX - 1 ? len : NG_NAME_MAX - 1;
            memcpy(dbPoolStore[dbPoolN], p, (size_t)n);
            dbPoolStore[dbPoolN][n] = 0;
            dbPool[dbPoolN] = dbPoolStore[dbPoolN];
            dbPoolN++;
        }
        if (!nl) break;
        p = nl + 1;
    }
    m->err[0] = 0;
    ui_combo_set_items(&m->dbc, (const char* const*)dbPool, dbPoolN);
    ui_combo_open(&m->dbc);      /* the list expands by itself on success */
    ui_status(a, "Pick the database to open on");
}

/* Has the worker an answer the UI thread has not taken yet? The desktop loop
   asks this on every clean iteration: only a frame applies the answer (the
   ui_conn_db_poll below), and a loop that skips clean frames would otherwise
   never draw the list the worker just fetched. Zero in the builds without the
   TDS layer - there is no worker to ask. */
NG_MAYBE_UNUSED static int ui_conn_db_pending(void) {
#ifdef DAT_WITH_TDS
    return atomic_load(&dbFetchDone) ? 1 : 0;
#else
    return 0;
#endif
}

/* Once a frame: read the worker's answer, if it has one. Everything the
   answer changes happens here, on the UI thread, at a frame boundary. */
NG_MAYBE_UNUSED static void ui_conn_db_poll(sqlo_app* a) {
#ifdef DAT_WITH_TDS
    if (!atomic_load(&dbFetchDone)) return;
    atomic_store(&dbFetchDone, 0);
    dbFetchOn = 0;
    ui_modal* m = &a->modal;
    /* The question may have left while it was being answered: a closed dialog,
       or one switched to the file half, takes its answer with it. */
    if (m->kind != MODAL_CONNECT || m->type != CONN_T_TSQL) return;
    if (dbFetchErr[0]) {
        /* The address was asked and the list never came: whatever is pooled is
           not this server's answer, so it goes with the failed ask - a later
           arrow press must ask again, not expand a former server's names. */
        ui_conn_db_clear(a);
        snprintf(m->err, sizeof m->err, "Could not read the database list: %s", dbFetchErr);
        ui_msg_add(a, m->err, 1);
        ui_status(a, "The database list could not be read");
        return;
    }
    ui_conn_db_applist(a, dbFetchBuf);
#else
    (void)a;
#endif
}

/* The arrow press. The fields the ask needs are checked first - a server with
   no address is a question with no answer, and the ring goes to the box that
   is missing. With SQL Server authentication the user name is required; the
   password is not (an empty sa password is legal, and refusing it here would
   guess at a server's policy). */
NG_MAYBE_UNUSED static void ui_conn_db_arrow(sqlo_app* a) {
    ui_modal* m = &a->modal;
    m->err[0] = 0;
    char server[NG_NAME_MAX];
    ui_conn_db_server(a, server, (int)sizeof server);
    if (!server[0]) {
        snprintf(m->err, sizeof m->err, "A server address is required.");
        m->foc = F_SERVER;
        return;
    }
    /* the port by the same rule Connect uses: blank, or 1..65535 */
    int port = 0;
    {
        const char* p = m->f[F_PORT].v;
        while (*p == ' ') p++;
        if (*p) {
            long n = 0; int ok = 1;
            for (; *p; p++) {
                if (*p < '0' || *p > '9') { ok = 0; break; }
                n = n * 10 + (*p - '0');
                if (n > 65535) { ok = 0; break; }
            }
            if (!ok || n <= 0) {
                snprintf(m->err, sizeof m->err, "The port must be blank, or a number from 1 to 65535.");
                m->foc = F_PORT;
                return;
            }
            port = (int)n;
        }
    }
    (void)port;   /* only the ask uses it; the validation runs in every build */
    if (m->auth == CONN_A_SQL && !m->f[F_USER].v[0]) {
        snprintf(m->err, sizeof m->err, "A user name is required.");
        m->foc = F_USER;
        return;
    }
#ifndef DAT_WITH_TDS
    snprintf(m->err, sizeof m->err, "SQL Server support is not compiled into this build.");
#else
    if (dbFetchOn) { ui_status(a, "Already asking that server for its list"); return; }
    dat_conninfo_default(&dbFetchCi);
    dbFetchCi.kind = DB_TSQL;
    snprintf(dbFetchCi.server, sizeof dbFetchCi.server, "%s", server);
    dbFetchCi.port = port;
    dbFetchCi.auth = (m->auth == CONN_A_WIN) ? DAT_CONNA_WIN : DAT_CONNA_SQL;
    dbFetchCi.encrypt = m->enc;
    /* the box's text rides along as the default database the ask connects as */
    snprintf(dbFetchCi.database, sizeof dbFetchCi.database, "%s", m->dbc.fld.v);
    if (dbFetchCi.auth == DAT_CONNA_SQL) {
        snprintf(dbFetchCi.user, sizeof dbFetchCi.user, "%s", m->f[F_USER].v);
        snprintf(dbFetchCi.password, sizeof dbFetchCi.password, "%s", m->f[F_PASS].v);
    }
    dbFetchErr[0] = 0;
    dbFetchBuf[0] = 0;
    atomic_store(&dbFetchDone, 0);
    if (ui_conn_db_spawn() != 0) {
        snprintf(m->err, sizeof m->err, "the database list could not be asked for.");
        /* No worker will run, and none will wipe the snapshot: the password this
           ask copied has no further use, so it goes now rather than waiting for
           the next ask to overwrite it. */
        ui_bzero(dbFetchCi.password, sizeof dbFetchCi.password);
        return;
    }
    dbFetchOn = 1;
    /* the list this ask will bring belongs to the address the form holds: the
       stamp moves with the ask, so a pooled list from another server is shown
       no more (ui_conn_db_fresh reads it back wherever the list is used) */
    ui_conn_db_formkey(a, dbPoolAddr, (int)sizeof dbPoolAddr);
    ui_status(a, "Asking the server for its database list...");
#endif
}

/* A press on the Database box. The arrow strip toggles the list: open, it
   collapses; shut with a list already fetched, it expands - the same toggle
   the toolbar's box makes. Shut with no list, the arrow is still the ask: it
   validates the fields and fetches the catalog, and the answer populates and
   expands when it arrives. The box itself takes the caret and the ring, like
   every other box of the form: the list also opens from a typed draft or from
   Down, and a press on the open box away from the arrow is a caret press, not
   a toggle. The list's rows are answered before the viewmodel (ui_combo_press
   reads a->combo, which points here while the dialog is up). */
NG_MAYBE_UNUSED static void ui_conn_db_press(sqlo_app* a, int mx, int my) {
    (void)my;
    ui_modal* m = &a->modal;
    ui_combo* c = &m->dbc;
    m->foc = F_DB;
    m->err[0] = 0;
    c->focused = 1;
    int arrowX = c->fld.x + c->bw - (NG_ICON_SIZE + 12);
    if (mx >= arrowX) {
        /* the arrow column: open collapses, shut-with-a-list expands,
           shut-with-nothing asks. The pooled list is shown only while the form
           still addresses the server it was fetched for. ui_combo_click is the
           box's own toggle, so the dialog and the toolbar answer the chevron
           the same way. */
        ui_conn_db_fresh(a);
        if (c->open || c->n > 0) { ui_combo_click(c, mx, my); return; }
        ui_conn_db_arrow(a);
        return;
    }
    ui_field_hit(a, &c->fld, mx);
    a->dragF = &c->fld;
}

/* The form opens on the combobox: the list the form's own server fetched (a
   pooled list fetched for another server does not ride in - ui_conn_db_fresh),
   the value the F_DB slot was seeded with, and the keyboard pointed at the box
   when its list is clicked (ui_combo_press reads a->combo). */
NG_MAYBE_UNUSED static void ui_conn_db_init(sqlo_app* a) {
    ui_modal* m = &a->modal;
    ui_combo_init(&m->dbc, (const char* const*)dbPool, dbPoolN, NULL,
                  UI_COMBO_EDITABLE | UI_COMBO_FOCUS_BORDER);
    m->dbc.animSlot = UI_ANIM_COMBO_DBC;   /* the pool slot the list's ramp owns */
    m->dbc.clip = ui_field_clip;
    snprintf(m->dbc.fld.lab, sizeof m->dbc.fld.lab, "Database");
    ui_field_putv(&m->dbc.fld, m->f[F_DB].v);
    a->combo = &m->dbc;
    ui_conn_db_fresh(a);
}

NG_MAYBE_UNUSED static void ui_memo_fill(sqlo_app* a, const dat_conninfo* ci) {
    ui_modal* m = &a->modal;
    /* The remembered login, minus the one thing no memory can fill: the form
       opens with the server, port, account and database already in their boxes
       and the password box empty. A fresh session opens the form on Windows
       authentication, which hides the two boxes a server login needs, so the
       mode comes from the memory and the visible set is laid out again. */
    char port[16];
    port[0] = 0;
    if (ci->port > 0) snprintf(port, sizeof port, "%d", ci->port);
    ui_field_putv(&m->f[F_SERVER], ci->server);
    ui_field_putv(&m->f[F_PORT], port);
    ui_field_putv(&m->f[F_USER], ci->user);
    ui_field_putv(&m->f[F_PASS], "");
    ui_field_putv(&m->f[F_DB], ci->database);
    m->auth = CONN_A_SQL;
    ui_conn_db_init(a);
    ui_modal_vis(m);
}

/* The tab that remembers a connection, asked to run a query on it: open the
   remembered connection, or bring up the form that fills the one box no memory
   can fill. 0 means the connection is open and the query can run; 1 means the
   form is up and the query waits behind the answer; -1 means the connection was
   refused and the reason is in the Messages pane. The remembered record is
   never rewritten here - a query that reconnects is not a query that saves. */
NG_MAYBE_UNUSED static int ui_memo_connect(sqlo_app* a, int idx) {
    if (idx < 0 || idx >= a->nTab) return -1;
    ui_tab* t = &a->tab[idx];
    if (!t->hasMemo) return -1;
    const dat_conninfo* ci = &t->memo;
    /* Already open is not a question: the tab rides the connection that is
       there, by the same rule the Connect form's own answer follows. */
    int at = ui_live_find(a, ci);
    if (at >= 0) { ui_tab_bind(a, t, at); return 0; }
    /* A SQL Server login typed without a password is the one case the program
       cannot finish on its own: the form opens with everything the tab
       remembers in it, at the box no memory can fill, and the execution waits
       for the answer. */
    if (ci->kind == DB_TSQL && ci->auth == DAT_CONNA_SQL) {
        ui_modal_open(a, MODAL_CONNECT, idx);
        ui_memo_fill(a, ci);
        a->execTab = idx;
        ui_status(a, "Reconnecting to the connection this query remembers.");
        return 1;
    }
    char err[NG_MSG_MAX] = "";
    int slot = ui_live_open(a, ci, err, (int)sizeof err);
    if (slot < 0) {
        ui_msg_add(a, err[0] ? err : "The connection this query remembers could not be opened.", 1);
        ui_status(a, "Connection failed");
        return -1;
    }
    ui_conn_take(a, slot);
    char status[NG_MSG_MAX];
    snprintf(status, sizeof status, "Connected to %s", ci->title);
    ui_conn_adopted(a, "Connected.", status);
    ui_conn_landed(a, slot, ci->database);
    return 0;
}

NG_MAYBE_UNUSED static void ui_connect_apply(sqlo_app* a) {
    ui_modal* m = &a->modal;
    m->err[0] = 0;      /* the complaint belongs to the attempt, not to the form:
                           a successful Connect must not leave last attempt's
                           sentence on screen or in the state the harness reads */
    dat_conninfo ci;
    dat_conninfo_default(&ci);
    if (m->type == CONN_T_TSQL) {
        ci.kind = DB_TSQL;
        snprintf(ci.server, sizeof ci.server, "%s", m->f[F_SERVER].v);
        /* The Database box is the combobox now: the value Connect
           sends is the box's text - typed, picked from the list, or seeded. */
        snprintf(ci.database, sizeof ci.database, "%s", m->dbc.fld.v);
        ci.encrypt = m->enc;
        /* The form's Authentication control is the record's, by the same number
           (DAT_CONNA_*): in the Windows half the boxes below it do not exist, so
           a SQL Server half with an empty user box stays SQL Server
           authentication rather than becoming a Windows login by accident. */
        ci.auth = (m->auth == CONN_A_WIN) ? DAT_CONNA_WIN : DAT_CONNA_SQL;
        /* The port is read here rather than passed through as text: the field can
           hold anything, and "143a" or "99999" reaching the wire would be a
           connection to somewhere the user did not type. Blank means "ask the
           server, or use the default", which is what port 0 means everywhere
           below this. */
        {
            const char* p = m->f[F_PORT].v;
            while (*p == ' ') p++;
            if (!*p) ci.port = 0;
            else {
                long n = 0;
                int ok = 1;
                for (; *p; p++) {
                    if (*p < '0' || *p > '9') { ok = 0; break; }
                    n = n * 10 + (*p - '0');
                    if (n > 65535) { ok = 0; break; }
                }
                if (!ok || n <= 0) {
                    snprintf(m->err, sizeof m->err, "The port must be blank, or a number from 1 to 65535.");
                    m->foc = F_PORT;
                    return;
                }
                ci.port = (int)n;
            }
        }
        if (m->auth == CONN_A_SQL) {
            snprintf(ci.user, sizeof ci.user, "%s", m->f[F_USER].v);
            snprintf(ci.password, sizeof ci.password, "%s", m->f[F_PASS].v);
        }
        ui_trim(ci.server);
        if (!ci.server[0]) {
            snprintf(m->err, sizeof m->err, "A server address is required.");
            m->foc = F_SERVER;
            return;
        }
    } else {
        ci.kind = DB_SQLITE;
        snprintf(ci.file, sizeof ci.file, "%s", m->f[F_FILE].v);
        ui_trim(ci.file);
    }
    /* Not the address, not the path: the sentence that says what kind of
       connection this is and which end of it you are at. See dat_conn_title. */
    dat_conn_title(&ci, ci.title, (int)sizeof ci.title);
    /* Already open is not the same as failing to open it again. The tree is where
       the open connections are listed, so the answer to "connect to the one that
       is already there" is to point at it: its expanded branches, its lazily-read
       columns and its prepared state are kept. Same rule, same reasoning, as a
       file named twice in the tab strip. */
    char err[NG_MSG_MAX] = "";
    int wasOpen = ui_live_find(a, &ci) >= 0;
    int slot = ui_live_open(a, &ci, err, (int)sizeof err);
    ui_bzero(ci.password, sizeof ci.password);
    if (slot < 0) {
        /* Refused rather than worked around: making room by closing a connection
           destroys a tree somebody had open, and doing it silently to answer a
           click on Connect is not a decision the click made. */
        snprintf(m->err, sizeof m->err, "%s", err);
        ui_msg_add(a, err, 1);
        ui_status(a, a->nLive >= SQLO_LIVE_MAX && !wasOpen ? "Too many connections open" : "Connection failed");
        return;
    }
    if (wasOpen) {
        /* The connection exists and is in the explorer. It does not take over the
           tab that is typing: that tab has a connection of its own. */
        ui_modal_close(a);
        /* The database the form asked for is applied to the connection that is
           open, or the refusal is said: a reconnect that reuses an open connection
           must not leave the session in the old database while the record says
           otherwise. The USE is the same batch the toolbar's pick runs, and every
           tab riding this connection follows it. */
        if (ci.database[0] && a->live[slot].db.connected &&
            strcmp(a->live[slot].db.curDb, ci.database)) {
            char sql[NG_NAME_MAX + 16];
            dat_db_use_sql(ci.database, sql, (int)sizeof sql);
            if (sql[0]) {
                static dat_setlist wsets;
                dat_sets_clear(&wsets);
                int n = dat_db_exec(&a->live[slot].db, sql, &wsets);
                if (n < 0) n = 0;
                int refused = 0;
                for (int i = 0; i < n; i++)
                    if (wsets.r[i].isError && !refused) {
                        refused = 1;
                        ui_msg_add(a, wsets.r[i].msg[0] ? wsets.r[i].msg : "Query error.", 1);
                    }
                dat_sets_clear(&wsets);
                if (!refused)
                    for (int i = 0; i < a->nTab; i++)
                        if (a->tab[i].live == slot)
                            snprintf(a->tab[i].db, sizeof a->tab[i].db, "%s", a->live[slot].db.curDb);
            }
        }
        ui_live_sync(a);
        ui_status(a, "Already connected to %s", ci.title);
        ui_msg_add(a, "That connection is already open - the explorer is showing it.", 0);
        return;
    }
    ui_modal_close(a);
    /* A tab has one connection for its life, so a second connection is a second
       tab - and two tabs may name the same server, each with its own query. */
    ui_conn_take(a, slot);
    char status[NG_MSG_MAX];
    snprintf(status, sizeof status, "Connected to %s", ci.title);
    ui_conn_adopted(a, "Connected.", status);
    ui_conn_landed(a, slot, ci.database);
    /* The level the form asked for is not the level the server agreed to, and the
       connection's own record holds the second. One line in the Messages panel is
       what makes the dialog's Encryption control worth having: without it the
       control changes what reaches the wire and tells nobody what arrived. SQLite
       has no such question. */
    if (a->live[slot].db.kind == DB_TSQL) {
        char enc[NG_MSG_MAX];
        dat_enc_sentence(ci.encrypt, a->live[slot].db.encryptedOn, enc, (int)sizeof enc);
        char line[NG_MSG_MAX + 32];
        snprintf(line, sizeof line, "Encryption: %s", enc);
        ui_msg_add(a, line, a->live[slot].db.encryptedOn == 0 && ci.encrypt == NG_ENC_REQUIRE);
    }
}

/* The dialog's buttons are nodes (built once, ui_build), and their widths are
   measured the way the layout engine measures an auto-sized node: the label in
   the button's own face/em between UI_MODAL_BTNPAD of padding, floored at
   72 px ("OK" at 34 px is a target the pointer misses). One measurement, so
   the panel is measured from the numbers the nodes are placed with. */
NG_MAYBE_UNUSED static int ui_modal_btn_widths(sqlo_app* a, ui_modal* m) {
    int total = 0;
    for (int i = 0; i < m->nbtn; i++) {
        char id[24];
        snprintf(id, sizeof id, "conn.btn.%d", i);
        ui_vm* bn = ui_node(a, id);
        m->bw[i] = bn
            ? ng_max(72, ui_vm_measure_w(&a->vm, m->label[i],
                                         NG_FONT_UI, NG_UI_FONT_SIZE, UI_MODAL_BTNPAD))
            : ng_max(72, ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE,
                                         m->label[i], 0) + UI_MODAL_BTNPAD);
        total += m->bw[i];
    }
    return total;
}

/* The measurement half of the modal layout: the panel's own size from its
   contents - width, height, button widths, the wrapped subtitle and, for the
   connect form, the row gap the height squeeze landed on. No x or y is written
   here; that is ui_place_modal's half, so a measurement cannot drift from the
   placement that consumes it. Every number is an integer because a half-pixel
   border antialiases differently at each phase, and the screenshot hashes are
   the regression test. */
NG_MAYBE_UNUSED static void ui_modal_measure(sqlo_app* a, ui_modal* m,
                                             int pad, int gap, int bh,
                                             int lh2, int lht, int cap,
                                             int* pw, int* ph, int* rowGap) {
    /* A form dialog is measured by its rows - label, box, repeat - rather than by
       its sentences. The width does not hug the text either: a panel sized to its
       title would give a server address a box 60 px wide. */
    if (m->kind == MODAL_CONNECT) {
        const int fh = 24, labGap = 4;
        *rowGap = 12;
        /* the buttons are measured by the same rule as every other dialog's */
        ui_modal_btn_widths(a, m);
        int pw0 = ng_min(470, cap);
        if (pw0 < 320) pw0 = ng_min(320, ng_max(a->w - 20, 200));
        int qWf = ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_TITLE, m->q, 0);
        pw0 = ng_max(pw0, qWf + 2 * pad);
        if (pw0 > cap) pw0 = cap;

        int rows = 1 + m->nVis + (m->type == CONN_T_TSQL ? 2 : 1);
        /* The SQLite half carries the file-mode selector's row above its one box;
           the server half carries the authentication and encryption rows under
           its address. Every row is counted here so the panel is measured for the
           rows it will actually draw. */
        /* The title band, the rows, a line for a refusal, the buttons: no line for
           a key legend, and no list above the form - the saved connections live
           in the Object Explorer, where the open ones already are. A window
           shorter than the form gives its room back out of the space between the
           rows, down to 4 px: every box, both segmented controls and both buttons
           stay on screen at 560 px of window height, and a window that short is
           ordinary. What is never given up is a row itself. A form that dropped
           its address box to fit is a form that cannot be answered. */
        int ph0;
        for (;;) {
            ph0 = 18 + lht + 14
               + rows * (lh2 + labGap + fh) + (rows - 1) * (*rowGap)
               + (m->err[0] ? 16 + lh2 : 0) + NG_MODAL_BTNGAP + bh + 18;
            if (*rowGap <= 4 || ph0 <= a->h - 60) break;
            *rowGap -= 2;
        }
        *pw = pw0; *ph = ph0;
        return;
    }

    /* The path box is measured like the connect form - a label and a box, then
       the offers - rather than like the question dialogs: its content is a text
       field, and a panel sized to its title would give a file path a box 60 px
       wide. */
    if (m->kind == MODAL_PATH) {
        const int fh = 24, labGap = 4;
        ui_modal_btn_widths(a, m);
        int pw0 = ng_min(520, cap);
        if (pw0 < 320) pw0 = ng_min(320, ng_max(a->w - 20, 200));
        int qWp = ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_TITLE, m->q, 0);
        /* The panel is also made wide enough for the sentence it is currently
           refusing with: a reason longer than the panel is cut mid-word, and
           measuring it here means the sentence can never outrun the box. */
        int eW = m->err[0] ? ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1, m->err, 0) : 0;
        pw0 = ng_max(pw0, ng_max(qWp, eW) + 2 * pad);
        if (pw0 > cap) pw0 = cap;

        m->recH = lh2 + 4;

        int rows = 1;
        /* A refusal gets a line of its own, and the panel grows by it. Under the
           offers that line goes below the last row; when there is nothing to
           offer it goes under the box - and either way the panel has to make
           room, or the reason prints over the "Tab: recent  Enter: save" hint. */
        int errBlock = m->err[0] ? 6 + lh2 : 0;
        int recBlock = (m->nRec ? 4 + lh2 + 4 + m->nRec * m->recH : 0) + errBlock;
        *ph = 18 + lht + 14 + rows * (lh2 + labGap + fh)
            + recBlock + 16 + NG_MODAL_BTNGAP + bh + 18;
        *pw = pw0;
        return;
    }

    /* The Options dialog: three labelled seg controls, one row each, and the
       buttons. The width hugs the widest track - the one with the most cells or
       the longest words - plus its label; the rows are the title band, three
       label+control rows and the button row. */
    if (m->kind == MODAL_OPTIONS) {
        const int fh = 24, labGap = 4, rgap = 12;
        ui_modal_btn_widths(a, m);
        int pw0 = ng_min(470, cap);
        if (pw0 < 320) pw0 = ng_min(320, ng_max(a->w - 20, 200));
        int trackW = 0;
        for (int g = 0; g < 3; g++) {
            int n = ui_opt_count(g), cell = 0;
            for (int i = 0; i < n; i++)
                cell = ng_max(cell, ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE,
                                                    ui_opt_names(g)[i], 0));
            trackW = ng_max(trackW, (cell + UI_MODAL_SEGPAD) * n);
        }
        int qW = ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_TITLE, m->q, 0);
        pw0 = ng_max(pw0, ng_max(trackW, qW) + 2 * pad);
        if (pw0 > cap) pw0 = cap;
        *pw = pw0;
        *ph = 18 + lht + 14 + 3 * (lh2 + labGap + fh) + 2 * rgap
            + NG_MODAL_BTNGAP + bh + 18;
        *rowGap = rgap;
        return;
    }

    /* The question dialogs: measured from the title, the subtitle and the buttons. */
    int qW = ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_TITLE, m->q, 0);
    int sW = ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1, m->sub, 0);

    int total = ui_modal_btn_widths(a, m);
    total += gap * (m->nbtn - 1);

    int pw0 = ng_max(total + 2 * pad, ng_max(qW, sW) + 2 * pad);
    if (pw0 > cap) pw0 = cap;
    if (pw0 < 320) pw0 = ng_min(320, a->w - 20);
    int nsub = 0;
    if (m->sub[0]) {
        /* wrapped through a copy: ui_wrap2 clears its output before it reads its
           input, so handing it the same buffer for both erases the sentence */
        char raw[NG_LABEL_MAX];
        snprintf(raw, sizeof raw, "%s", m->sub);
        ui_wrap2(a, raw, pw0 - 2 * pad, m->sub, (int)sizeof m->sub,
                 m->sub2, (int)sizeof m->sub2);
        nsub = 1 + (m->sub2[0] != 0);
    }
    *ph = 18 + lht + (nsub ? 4 + nsub * lh2 : 0) + 12 + NG_MODAL_BTNGAP + bh + 18;
    *pw = pw0;
}

/* The field set this frame draws and lays out. A press that changes a choice
   starts the panel's height ramp on the same clock as its pill slide; while
   the panel is contracting the form answers with its new set from the first
   frame, and while it is growing the old set keeps its place on top and swaps
   in on the last one - a row that arrives while the panel is still shrinking
   reads as the panel losing a row. The height target is measured from the new
   state either way; hRamp is this frame's reading (0 none, 1 contracting, 2
   growing), computed by ui_place_modal before the readers below. */
NG_MAYBE_UNUSED static void ui_modal_drawset(const ui_modal* m,
                                             const int** vis, int* nvis, int* type) {
    if (m->hRamp == 2) { *vis = m->swapVis; *nvis = m->swapNVis; *type = m->swapType; }
    else               { *vis = m->vis;     *nvis = m->nVis;     *type = m->type; }
}

/* Copy the laid-out rectangles onto the form's nodes. The layout writes each
   control's rectangle once - into the dialog struct, where the measurement, the
   harness and the keyboard read it - and onto the node, where the view model's
   hit test, hover and click read it. One rectangle per control, one reader each:
   paint, press and release read the one rectangle instead of placing the
   control three different ways. The nodes are built once (ui_build); this only
   moves them, the way the find bar's geometry does (ui_find_geom). */
#define MODAL_PLACE(n, px, py, pw, ph) do { ui_vm* _n = (n); if (_n) { \
        ui_vm_move_abs(_n, px, py, pw, ph); \
        _n->x = px; _n->y = py; _n->cw = pw; _n->ch = ph; } } while (0)

NG_MAYBE_UNUSED static void ui_modal_nodes(sqlo_app* a, ui_modal* m) {
    int conn = (m->kind == MODAL_CONNECT);
    const int* vis; int nVis; int type;
    ui_modal_drawset(m, &vis, &nVis, &type);
    int tsql = conn && type == CONN_T_TSQL;
    char id[24];
    ui_vm* n;
    /* the dialog's own buttons: every kind has them, the count varies */
    for (int i = 0; i < UI_MODAL_MAXB; i++) {
        snprintf(id, sizeof id, "conn.btn.%d", i);
        n = ui_node(a, id);
        if (!n) continue;
        n->visible = (i < m->nbtn);
        MODAL_PLACE(n, m->bx[i], m->by, m->bw[i], m->bh);
    }
    /* the form's four segmented controls - one node each, wearing the track's
       rectangle, the union of its segments (the segments are contiguous:
       n * cell) - and the file's Browse button */
    for (int g = 0; g < 4; g++) {
        int on = (g == 0) ? conn : (g == 1 || g == 2) ? tsql : (conn && !tsql);
        /* The form answers from the state it is becoming - the field rule below -
           so a control the new set has is hit-testable at the place the last frame
           will give it, from the ramp's first frame, even while the panel draws the
           press's leftover. The paint checks the drawn set (ui_draw_connseg), so a
           control the leftover does not have keeps its place without a pixel of
           its own. */
        if (m->hRamp) {
            int ntsql = conn && m->type == CONN_T_TSQL;
            int non = (g == 0) ? conn : (g == 1 || g == 2) ? ntsql : (conn && !ntsql);
            if (non) on = 1;
        }
        snprintf(id, sizeof id, "conn.%s",
                 g == 0 ? "type" : (g == 1 ? "auth" : (g == 2 ? "enc" : "fmode")));
        n = ui_node(a, id);
        if (!n) continue;
        n->visible = on;
        if (g == 0)      MODAL_PLACE(n, m->rx[0], m->ry, 2 * m->rw[0], m->rh);
        else if (g == 1) MODAL_PLACE(n, m->ax[0], m->ay, 2 * m->aw[0], m->ah);
        else if (g == 2) MODAL_PLACE(n, m->ex[0], m->ey, 3 * m->ew[0], m->eh);
        else             MODAL_PLACE(n, m->fx[0], m->fy, 2 * m->fw[0], m->fh);
    }
    n = ui_node(a, "conn.browse");
    if (n) { n->visible = conn && m->brOn; MODAL_PLACE(n, m->brX, m->brY, m->brW, m->brH); }
    /* the Options dialog's three segmented controls: placed - and only placed -
       while it is the open dialog, at the rectangles ui_place_modal laid and the
       labels and the clicks read back */
    for (int g = 0; g < 3; g++) {
        snprintf(id, sizeof id, "opt.seg.%d", g);
        n = ui_node(a, id);
        if (!n) continue;
        n->visible = (m->kind == MODAL_OPTIONS);
        MODAL_PLACE(n, m->ox[g], m->oy[g], ui_opt_count(g) * m->ow[g], m->oh);
    }
    /* the form's boxes: the node is the hit band the pointer answers on - four px
       taller than the glyph row, because a pointer on the border of a box means
       the box (ui_field_hot's rule, one reader) */
    for (int i = 0; i < UI_MODAL_MAXF; i++) {
        int on = 0;
        for (int vi = 0; vi < nVis; vi++) if (vis[vi] == i) on = 1;
        /* The growing ramp draws the press's leftover, but the form answers from
           the state it is becoming: a box the new set adds is hit-testable at the
           rectangle the last frame will give it, from the ramp's first frame. The
           node has no paint of its own - the draw walks the drawset - so making it
           visible moves no pixel. */
        if (!on && m->hRamp)
            for (int vi = 0; vi < m->nVis; vi++) if (m->vis[vi] == i) on = 1;
        snprintf(id, sizeof id, "conn.f%d", i);
        n = ui_node(a, id);
        if (!n) continue;
        n->visible = conn && on;
        MODAL_PLACE(n, m->f[i].x, m->f[i].y - 4, m->f[i].w, m->f[i].h + 4);
    }
}

/* Lay out one row set: every field in vis wears the rectangle its row in the walk
   gives it, and the address's port drags the auth and encryption rows with it.
   Returns the y after the last row laid. ui_place_modal runs it for the state the
   form is becoming - the final geometry the boxes answer on - and, while a growing
   ramp still draws the press's leftover, again for that leftover, so the drawn
   boxes keep the place the press left them while the new ones wait underneath. */
NG_MAYBE_UNUSED static int ui_modal_fieldrows(sqlo_app* a, ui_modal* m,
                                              const int* vis, int nVis, int dType,
                                              int x0, int fw, int lh2, int labGap,
                                              int fh, int rowGap, int cellGap, int y) {
    for (int vi = 0; vi < nVis; vi++) {
        ui_field* f = &m->f[vis[vi]];
        f->x = x0; f->w = fw; f->y = y + lh2 + labGap; f->h = fh;
        /* the Database box wears this rectangle as the combobox:
           the layout is where the geometry is recorded once, and the click,
           key and paint paths all read it back from here */
        if (vis[vi] == F_DB)
            ui_combo_layout(a->txt, a->spr, &m->dbc, f->x, f->y, f->w, f->h);
        if (m->brOn && vis[vi] == F_FILE) {
            f->w = fw - m->brW - cellGap;
            m->brX = x0 + f->w + cellGap; m->brY = f->y; m->brH = f->h;
        }
        y += lh2 + labGap + fh + rowGap;
        /* The two controls go under the address and its port rather than at the
           end of the form: authentication decides whether the boxes below it exist,
           and both belong to the server half, not to the database box. */
        if (vis[vi] == F_PORT && dType == CONN_T_TSQL) {
            int aw0 = ui_conn_pairw(a, ui_conn_authName);
            m->ax[0] = x0; m->aw[0] = aw0;
            m->ax[1] = x0 + aw0; m->aw[1] = aw0;
            m->ay = y + lh2 + labGap; m->ah = fh;
            y += lh2 + labGap + fh + rowGap;
            /* Encryption, next to it, for the same reason: it decides whether the
               server will answer at all. The cells are the library's own words
               (ng_encName), so the control shows exactly the word that reaches
               FreeTDS - there is no third vocabulary here to drift. */
            int ew0 = 0;
            for (int i = 0; i < 3; i++) {
                int w1 = ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, ng_encName[i], 0);
                if (w1 > ew0) ew0 = w1;
            }
            ew0 += UI_MODAL_SEGPAD;
            for (int i = 0; i < 3; i++) {
                m->ex[i] = x0 + i * ew0; m->ew[i] = ew0;
            }
            m->ey = y + lh2 + labGap; m->eh = fh;
            y += lh2 + labGap + fh + rowGap;
        }
    }
    return y;
}

/* The placement half: put the measured panel on the window - ui_modal_place
   centres it and lays its buttons along the bottom right - and lay the contents
   against the numbers ui_modal_measure produced. */
NG_MAYBE_UNUSED static void ui_place_modal(sqlo_app* a) {
    ui_vm* d = ui_node(a, "modal");
    if (!d) return;
    ui_modal* m = &a->modal;
    d->visible = (m->kind != MODAL_NONE);
    if (!d->visible) return;
    ui_vm_move_abs(d, 0, 0, a->w, a->h);

    const int pad = 22, gap = 10, bh = 26;
    int lh2 = ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1);
    int lht = ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_TITLE);
    int pw = 0, ph = 0, rowGap = 0;
    ui_modal_measure(a, m, pad, gap, bh, lh2, lht, a->w - 60, &pw, &ph, &rowGap);
    /* The height ramp: while an armed press's pill slide is still traveling,
       the panel's content height rides it from the height the press left to
       the height the current state measures - same t0, same q, so the panel
       and the pill start and land together on the NG_POPUP_EXPAND_MS family.
       The top block keeps its place under the panel's top and the button row
       its place above the panel's bottom (ui_modal_place anchors both off the
       placed height); only the empty body between them stretches. Only the
       type and the auth presses arm the ramp - they pick the boxes, and the
       boxes are the height - and the target is measured from the current state
       every frame, so a re-armed press and a validation line arriving
       mid-flight ride one curve from wherever the panel stands. Equal heights
       interpolate to nothing and the draw's clip is the safety net that never
       engages. */
    if (m->kind == MODAL_CONNECT && m->hSeg >= 0) {
        int q = ng_expand_q(&m->seg[m->hSeg].slide, a->nowMs);
        m->hRamp = (q < 256 && m->hFrom > 0) ? (ph > m->hFrom ? 2 : 1) : 0;
        if (m->hRamp) ph = (int)(m->hFrom + (ph - m->hFrom) * (q / 256.0) + 0.5);
    } else {
        m->hRamp = 0;
    }
    /* errY is recorded before the placement moves hy, so the harness measures the
       line this form actually paints, rather than a stale one left behind by a
       file dialog. */
    if (m->kind == MODAL_CONNECT) m->errY = m->hy;
    ui_modal_place(a, m, pw, ph, pad, gap, bh, lh2);

    if (m->kind == MODAL_CONNECT) {
        /* The set this frame lays out and the type its rows belong to: the
           state's own, or the press's leftover while the panel is still
           growing (the swap invariant, ui_modal_drawset). The height target
           was measured from the new state either way. */
        const int* vis; int nVis; int dType;
        ui_modal_drawset(m, &vis, &nVis, &dType);
        const int fh = 24, labGap = 4, cellGap = 4;
        int y = m->py + 18 + lht + 14;
        int x0 = m->px + pad, fw = pw - 2 * pad;

        /* the connection type: two cells, sized from the longer label so the pair
           reads as one control rather than two buttons that happen to touch */
        int cw = ui_conn_pairw(a, ui_conn_typeName);
        m->rx[0] = x0; m->rw[0] = cw;
        m->rx[1] = x0 + cw; m->rw[1] = cw;   /* contiguous: the track is one piece */
        m->ry = y + lh2 + labGap; m->rh = fh;
        y += lh2 + labGap + fh + rowGap;

        /* The button belongs to the file's row, and the row is the file's row only
           in the SQLite half. It takes its room out of the box, so the pair is
           exactly as wide as the box was and the panel never learns there was a
           change: a dialog that grows when a type is clicked is a dialog whose
           other half moves. */
        /* The Browse button belongs to the form the state is becoming, not to the
           leftover the ramp still draws: the harness and the Tab ring ask whether
           this half of the form has a file to pick, and that is the state's answer,
           not the leftover's. */
        m->brOn = (m->type == CONN_T_SQLITE);
        m->brW = m->brOn
               ? ng_max(64, ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE,
                                                "Browse", 0) + UI_MODAL_SEGPAD)
               : 0;
        if (!m->brOn) m->selBr = 0;      /* the stop left the ring with the button */

        /* The file-mode selector: above the file's row, in the file half only.
           New File first, the order the question is asked in, and the cells sized
           from the longer label the way the type control's are, so the pair reads
           as one control rather than two buttons that happen to touch. */
        if (dType == CONN_T_SQLITE) {
            int cw2 = ui_conn_pairw(a, ui_conn_fileModeName);
            m->fx[0] = x0; m->fw[0] = cw2;
            m->fx[1] = x0 + cw2; m->fw[1] = cw2;
            m->fy = y + lh2 + labGap; m->fh = fh;
            y += lh2 + labGap + fh + rowGap;
        }

        /* The state's own rows are laid out first, at the place the last frame will
           give them: the boxes the form is becoming answer from there, from the
           ramp's first frame, so a click that names a box lands on the box it names
           and not on the scrim behind a still-growing panel. */
        int yFields = y;
        ui_modal_fieldrows(a, m, m->vis, m->nVis, m->type,
                           x0, fw, lh2, labGap, fh, rowGap, cellGap, yFields);
        /* While a growing ramp still draws the press's leftover, the leftover's own
           boxes keep the place the press left them: the drawn form and the hit test
           disagree only where the form is mid-swap, and the swap invariant's
           "grows, swaps on the last frame" keeps its pixels. */
        if (m->hRamp && (nVis != m->nVis || dType != m->type))
            ui_modal_fieldrows(a, m, vis, nVis, dType,
                               x0, fw, lh2, labGap, fh, rowGap, cellGap, yFields);
    } else if (m->kind == MODAL_PATH) {
        const int fh = 24, labGap = 4;
        int x0 = m->px + pad, fw = pw - 2 * pad;
        int y = m->py + 18 + lht + 14;
        ui_field* f = &m->f[F_FILE];
        f->x = x0; f->w = fw; f->y = y + lh2 + labGap; f->h = fh;
        y += lh2 + labGap + fh;
        /* Every one of these y's is the TOP of a line of text, not its baseline:
           the label therefore needs a whole line (lh2) of its own under the box,
           and the rows start a line below that - share the band and the two lines
           print on top of each other. */
        m->recLabY = m->nRec ? f->y + f->h + 4 : 0;
        m->recX = m->px + 16; m->recW = m->pw - 32;
        for (int i = 0; i < m->nRec; i++) { m->recY[i] = m->recLabY + lh2 + 4 + i * m->recH; }
        m->errY = m->err[0] ? (m->nRec ? m->recY[m->nRec - 1] + m->recH + 6
                                       : f->y + f->h + 10) : 0;
    } else if (m->kind == MODAL_OPTIONS) {
        /* The three controls: a label line and the track under it, one row each,
           cells sized from the longest word the way the form's pairs are. The
           rectangles are the ones the nodes, the clicks and the labels read. */
        const int fh = 24, labGap = 4, rgap = 12;
        int x0 = m->px + pad;
        int y = m->py + 18 + lht + 14;
        for (int g = 0; g < 3; g++) {
            int n = ui_opt_count(g), cell = 0;
            for (int i = 0; i < n; i++)
                cell = ng_max(cell, ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE,
                                                    ui_opt_names(g)[i], 0));
            cell += UI_MODAL_SEGPAD;
            m->ox[g] = x0; m->ow[g] = cell;
            m->oy[g] = y + lh2 + labGap; m->oh = fh;
            y += lh2 + labGap + fh + rgap;
        }
    }
    ui_modal_nodes(a, m);
}

/* Which offer the pointer is on, or -1. One test, used by the row that lights up
   and by the click that answers: a highlight on one row and an answer on the one
   beside it is a pointer that lies. The band tested is the rectangle the layout
   laid out (recX, recH tall at recY-2) - the same one the highlight fills. */
static int ui_path_hot(const sqlo_app* a, int mx, int my)
{
    const ui_modal* m = &a->modal;
    if (m->kind != MODAL_PATH) return -1;
    for (int i = 0; i < m->nRec; i++)
        if (my >= m->recY[i] - 2 && my < m->recY[i] - 2 + m->recH &&
            mx >= m->recX && mx < m->recX + m->recW) return i;
    return -1;
}

/* ---- the dialog's grow-from-centre reveal -------------------------------
   The dialog opens by growing out of its own centre: the whole surface -
   panel, fields, buttons, text - is drawn through a scale that walks from
   NG_MODAL_GROW_FROM to 1 over NG_POPUP_EXPAND_MS, ease-out-cubic, quantized
   to the 1/256 grid, started by the openers (ui_modal_open, ui_modal_open_path)
   and read here. The content scales with the panel; nothing uncovers it by a
   clip. Every mapped coordinate answers to one rule - a point walks toward
   the centre as the scale shrinks (p' = c + (p - c) * s), an extent shrinks
   with it (w' = w * s) - and the int APIs take the mapped number rounded to
   whole pixels; text quantized to whole pixels is text that jitters a pixel
   or two on the way up, the accepted cost of scaling glyphs with the panel.
   Hit-testing keeps the panel's final geometry throughout: the fields and
   buttons answer from the first frame, and Escape and the scrim's cancel
   never change. A landed ramp - or one never started - draws every coordinate
   it always did, because s is exactly 1 and every mapper returns its input. */
#define NG_MODAL_GROW_FROM 0.6f   /* the dialog starts at 60% of its final size */

/* The dialog's current scale: on = the ramp is running, s = the scale, cx/cy
   the panel's centre. Built per frame from the ramp the openers started. The
   tag is named so ui_misc.h can forward-declare it for ui_draw_field. */
typedef struct ui_modal_xf { int on; float s; int cx, cy; } ui_modal_xf;

NG_MAYBE_UNUSED static ui_modal_xf ui_modal_xf_get(sqlo_app* a) {
    ui_modal_xf x;
    x.on = 0; x.s = 1.0f; x.cx = 0; x.cy = 0;
    const ui_modal* m = &a->modal;
    if (!m->anim.active || m->pw <= 0 || m->ph <= 0) return x;
    int q = ng_expand_q(&m->anim, a->nowMs);
    if (q >= 256) return x;
    x.on = 1;
    x.s = NG_MODAL_GROW_FROM + (1.0f - NG_MODAL_GROW_FROM) * ((float)q / 256.0f);
    x.cx = m->px + m->pw / 2;
    x.cy = m->py + m->ph / 2;
    return x;
}
/* The mappings. The float forms feed the float primitives (rects, glyph
   origins); the int forms quantize for the APIs that take whole pixels. The
   extent form serves widths and heights alike - the rule is the same for
   both, and one name keeps the two from drifting apart. */
NG_MAYBE_UNUSED static float ui_xf_x(const ui_modal_xf* x, float v) {
    return x->on ? (float)x->cx + (v - (float)x->cx) * x->s : v;
}
NG_MAYBE_UNUSED static float ui_xf_y(const ui_modal_xf* x, float v) {
    return x->on ? (float)x->cy + (v - (float)x->cy) * x->s : v;
}
NG_MAYBE_UNUSED static float ui_xf_w(const ui_modal_xf* x, float v) {
    return x->on ? v * x->s : v;
}
NG_MAYBE_UNUSED static int ui_xf_xi(const ui_modal_xf* x, int v) {
    return (int)(ui_xf_x(x, (float)v) + 0.5f);
}
NG_MAYBE_UNUSED static int ui_xf_yi(const ui_modal_xf* x, int v) {
    return (int)(ui_xf_y(x, (float)v) + 0.5f);
}
NG_MAYBE_UNUSED static int ui_xf_wi(const ui_modal_xf* x, int v) {
    return (int)(ui_xf_w(x, (float)v) + 0.5f);
}

NG_MAYBE_UNUSED static void ui_draw_modal(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    ng_gpu* g = a->gpu;
    ui_modal* m = &a->modal;

    /* the scrim fades in on the same ramp the panel grows on; a landed ramp -
       or one never started - wears the scrim's own alpha */
    ng_color sc = th_scrim;
    int mq = ng_expand_q(&m->anim, a->nowMs);
    if (m->anim.active && mq < 256)
        sc.a = (unsigned)((th_scrim.a * (unsigned)mq + 128) / 256);
    ng_gpu_rect(g, self->x, self->y, self->cw, self->ch, sc);
    /* the dialog is a frost popup surface like every menu and list: the scrim
       dims the window and the panel seats on it with the twelve-step shadow -
       a flat panel on a dimmed window looks pasted on. The panel and everything
       in it grow out of the centre as one scaled surface (ui_modal_xf) - no
       clip uncovers it, and the button nodes wear the same scale through their
       own onDraw. */
    ui_modal_xf xf = ui_modal_xf_get(a);
    ui_skin_popup(g, ui_xf_xi(&xf, m->px), ui_xf_yi(&xf, m->py),
                  ui_xf_wi(&xf, m->pw), ui_xf_wi(&xf, m->ph), 6);

    int lh2 = ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1);
    int lht = ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_TITLE);
    int y = m->py + 18;
    ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_TITLE,
                   ui_xf_xi(&xf, m->px + 22), ui_xf_yi(&xf, y), m->q,
                   th_text_bright, ui_xf_wi(&xf, m->pw - 44));
    y += lht + 4;
    if (m->kind != MODAL_CONNECT && m->sub[0]) {
        ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                       ui_xf_xi(&xf, m->px + 22), ui_xf_yi(&xf, y), m->sub,
                       th_text_dim, ui_xf_wi(&xf, m->pw - 44));
        y += lh2;
        if (m->sub2[0]) {
            ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                           ui_xf_xi(&xf, m->px + 22), ui_xf_yi(&xf, y), m->sub2,
                           th_text_dim, ui_xf_wi(&xf, m->pw - 44));
            y += lh2;
        }
    } else if (m->kind == MODAL_PATH) {
        ui_draw_field(a, g, &m->f[F_FILE], m->selRec < 0 && m->foc == F_FILE, &xf);
        /* The paths this session has used. Drawn as lines of text with a marker,
           not as buttons: a button row of six 500 px-wide labels would be a
           taller panel than the dialog, and the target that matters is the line
           the pointer is already over. */
        if (m->nRec) {
            ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                           ui_xf_xi(&xf, m->px + 22), ui_xf_yi(&xf, m->recLabY),
                           "Recently used", th_text_faint, ui_xf_wi(&xf, m->pw - 44));
            for (int i = 0; i < m->nRec; i++) {
                const char* pth = a->recent[m->rec[i]];
                int hot = (i == m->selRec) || (ui_path_hot(a, a->mx, a->my) == i);
                if (hot)
                    ng_gpu_rect(g, ui_xf_x(&xf, m->recX), ui_xf_y(&xf, m->recY[i] - 2),
                                  ui_xf_w(&xf, m->recW), ui_xf_w(&xf, m->recH),
                                  i == m->selRec ? th_accent_dim : th_panel_hi);
                ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                               ui_xf_xi(&xf, m->px + 22), ui_xf_yi(&xf, m->recY[i]), pth,
                               hot ? th_text_bright : th_text_dim, ui_xf_wi(&xf, m->pw - 44));
            }
        }
        if (m->err[0])
            ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                           ui_xf_xi(&xf, m->px + 22), ui_xf_yi(&xf, m->errY),
                           m->err, th_err, ui_xf_wi(&xf, m->pw - 44));
    } else if (m->kind == MODAL_CONNECT) {
        /* The set this frame draws: the state's own, or the press's leftover
           while the panel is still growing (the swap invariant). */
        const int* vis; int nVis; int dType;
        ui_modal_drawset(m, &vis, &nVis, &dType);
        int tsql = (dType == CONN_T_TSQL);
        /* The safety net: while the height ramp travels, the body is clipped
           to the panel's own rect. The layout keeps every row inside the panel,
           so the clip should never visibly engage - it is here for the frame
           where content would briefly reach past the panel and read as the
           dialog losing its border. */
        int clipped = (m->hRamp != 0);
        if (clipped) {
            ng_gpu_clip_push(g);
            ng_gpu_clip_intersect(g, ui_xf_xi(&xf, m->px), ui_xf_yi(&xf, m->py),
                                  ui_xf_wi(&xf, m->pw), ui_xf_wi(&xf, m->ph));
        }
        ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                       ui_xf_xi(&xf, m->rx[0]), ui_xf_yi(&xf, m->ry - lh2 - 4),
                       "Connection type", th_text_dim, 400);
        /* the selector's label, in the file half only: a label for a control that
           is not on screen is the control's absence drawn twice */
        if (!tsql)
            ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                           ui_xf_xi(&xf, m->fx[0]), ui_xf_yi(&xf, m->fy - lh2 - 4),
                           "Database file mode", th_text_dim, 400);
        for (int vi = 0; vi < nVis; vi++) {
            /* the Database box is the combobox: drawn below, last,
               so its open list hangs over everything the panel drew */
            if (vis[vi] == F_DB) continue;
            ui_draw_field(a, g, &m->f[vis[vi]], vis[vi] == m->foc, &xf);
        }
        if (tsql) {
            ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                           ui_xf_xi(&xf, m->ax[0]), ui_xf_yi(&xf, m->ay - lh2 - 4),
                           "Authentication", th_text_dim, 400);
            ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                           ui_xf_xi(&xf, m->ex[0]), ui_xf_yi(&xf, m->ey - lh2 - 4),
                           "Encryption", th_text_dim, 400);
        }
        if (m->err[0])
            ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                           ui_xf_xi(&xf, m->px + 22), ui_xf_yi(&xf, m->hy),
                           m->err, th_err, ui_xf_wi(&xf, m->pw - 44));
        if (tsql) {
            /* The Database box: the combobox's own label and box. The geometry
               was laid out by ui_place_modal this frame; the caret is held solid
               by the same clock every other box blinks on. The list is NOT drawn
               here: this node's children - the Connect/Cancel buttons - paint
               after it, so a list drawn with the box would hang under them. The
               open list is the overlay's (ui_draw_modaldb_list, src/ui_misc.h),
               after the whole view model, above the buttons - the same order the
               hit test and the keys already give the list (ui_combo_press routes
               list presses first, ui_modal_key lets Esc and Enter answer it). */
            ui_combo* dbc = &m->dbc;
            dbc->focused = (m->foc == F_DB);
            ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                           ui_xf_xi(&xf, dbc->fld.x), ui_xf_yi(&xf, dbc->fld.y - lh2 - 4),
                           dbc->fld.lab, th_text_dim, ui_xf_wi(&xf, dbc->bw));
            /* the box through a mapped copy: the widget reads the field's own
               rectangle, and the copy keeps the real one for the hit test, the
               keys and the caret (final geometry, the established rule). */
            ui_combo cb = *dbc;
            cb.fld.x = ui_xf_xi(&xf, dbc->fld.x);
            cb.fld.y = ui_xf_yi(&xf, dbc->fld.y);
            cb.fld.w = ui_xf_wi(&xf, dbc->fld.w);
            cb.fld.h = ui_xf_wi(&xf, dbc->fld.h);
            cb.bw = ui_xf_wi(&xf, dbc->bw);
            cb.bh = ui_xf_wi(&xf, dbc->bh);
            ui_combo_paint_box(g, a->txt, a->spr, &cb, dbc->focused && ui_caret_on(a));
        }
        if (clipped) ng_gpu_clip_pop(g);
    } else if (m->kind == MODAL_OPTIONS) {
        /* The three controls' labels: the row's own line, above the track the
           node paints (ui_draw_optseg), in the dim ink the form's labels wear. */
        static const char* const optLab[3] = { "Theme", "Default script case",
                                               "Animated transitions" };
        for (int k = 0; k < 3; k++)
            ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                           ui_xf_xi(&xf, m->ox[k]), ui_xf_yi(&xf, m->oy[k] - lh2 - 4),
                           optLab[k], th_text_dim, 400);
    }
}

/* ---- the form's controls, as view-model nodes ----------------------------
   The four segmented controls, the Browse button and the dialog's buttons are
   nodes built once (ui_build) and placed each frame (ui_modal_nodes): the view
   model does the hit test, the hover and the click, and the node's rectangle is
   the laid-out one. The segmented controls are one node each - the track's
   rectangle - and paint themselves through the segment widget
   (libs/ui/ui_seg.h): dark rounded track, lighter pill with the accent glow on
   the segment that is on, the pill sliding between segments on the shared
   ramp when the choice changes. The look the widget draws is the reference's,
   at the app's sizes, in the theme's tokens. */
NG_MAYBE_UNUSED static void ui_draw_connseg(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    ui_modal* m = &a->modal;
    /* The control paints only when the set this frame draws has its row: the
       growing ramp keeps the press's leftover on top, and a control the
       leftover does not have is hit-testable but unseen until the last frame
       swaps it in - the rule the form's boxes answer by. A control the
       leftover does have keeps its drawn place while the new set waits
       underneath it. */
    int dtsql = (m->hRamp == 2) ? (m->swapType == CONN_T_TSQL)
                                : (m->type == CONN_T_TSQL);
    int shown = (self->tagIdx == 0) ? 1 : (self->tagIdx == 3) ? !dtsql : dtsql;
    if (!shown) return;
    const char* const* labels;
    int n, on;
    switch (self->tagIdx) {
        case 0:  labels = ui_conn_typeName;     n = 2; on = m->type; break;
        case 1:  labels = ui_conn_authName;     n = 2; on = m->auth; break;
        case 2:  labels = ng_encName;           n = 3; on = m->enc;  break;
        default: labels = ui_conn_fileModeName; n = 2; on = m->fmode; break;
    }
    (void)on;   /* the widget reads the choice off the slide state it holds */
    /* the node is a view-model child of the dialog and paints itself here, so
       it wears the dialog's grow-from-centre scale too: the segmented controls
       grow with the panel they sit on. The hit test reads the FINAL rectangle -
       the established rule for a dialog's controls - and the paint the mapped
       one. */
    ui_modal_xf xf = ui_modal_xf_get(a);
    int x = ui_xf_xi(&xf, self->x), y = ui_xf_yi(&xf, self->y);
    int w = ui_xf_wi(&xf, self->cw), h = ui_xf_wi(&xf, self->ch);
    int lh = ui_xf_wi(&xf, ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE));
    int hover = ui_seg_hit(self->x, self->y, self->cw, self->ch, n, a->mx, a->my);
    ui_seg_draw(a->gpu, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE,
                x, y, w, h, labels, n, &m->seg[self->tagIdx], hover,
                a->nowMs, lh);
}
NG_MAYBE_UNUSED static void ui_draw_connbrowse(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    int hot = (self->state & VM_HOVER) != 0;
    int lh = ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE);
    ui_modal_xf xf = ui_modal_xf_get(a);   /* the dialog's grow */
    ui_skin_button(a->gpu, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE,
                     ui_xf_xi(&xf, self->x), ui_xf_yi(&xf, self->y),
                     ui_xf_wi(&xf, self->cw), ui_xf_wi(&xf, self->ch), "Browse",
                     a->modal.selBr, hot, 0, ui_xf_wi(&xf, lh));
}
NG_MAYBE_UNUSED static void ui_draw_connbtn(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    ui_modal* m = &a->modal;
    int i = self->tagIdx;
    int hot = (self->state & VM_HOVER) != 0;
    int lh = ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE);
    ui_modal_xf xf = ui_modal_xf_get(a);   /* the dialog's grow */
    ui_skin_button(a->gpu, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE,
                   ui_xf_xi(&xf, self->x), ui_xf_yi(&xf, self->y),
                   ui_xf_wi(&xf, self->cw), ui_xf_wi(&xf, self->ch), m->label[i],
                   i == m->sel, hot, i == m->def, ui_xf_wi(&xf, lh));
}

/* The answers, on the release where everything in the dialog answers (the
   form's boxes are the exception, and take the caret on the press -
   ui_press_connfield below). Each writes the one piece of state it owns and
   clears the error. */
/* The release on a segmented control: the widget's hit test says which segment
   the pointer meant, the form's own answer is written - the same piece of state
   and the same side effects the cell always had - and the slide state starts
   walking the pill from the segment it leaves to the one it takes. A press on
   the track outside every segment is not a segment's answer. */
NG_MAYBE_UNUSED static void ui_click_connseg(ui_vm* self, int mx, int my, int press) {
    (void)press;
    sqlo_app* a = (sqlo_app*)self->tag;
    ui_modal* m = &a->modal;
    int n = (self->tagIdx == 2) ? 3 : 2;
    int i = ui_seg_hit(self->x, self->y, self->cw, self->ch, n, mx, my);
    if (i < 0) return;
    /* The height ramp is armed by the presses that change the boxes the form
       shows - the type and the auth - on the same clock as that press's pill
       slide: ui_seg_slide_set below starts it at the same nowMs, so the panel
       and the pill share one t0. hFrom is the content height the last placed
       frame wore, hSeg the slide the height rides, and the swap set is the one
       this press is about to leave behind - the set the panel keeps on top
       while it grows and swaps in on the last frame. The enc and the fmode
       presses decide what the form asks, not how much room it takes, and arm
       no ramp: a validation line arriving mid-flight (it adds height) must not
       stretch the panel for a press that never changed the height. A press on
       the segment already on starts no slide and no ramp. */
    int cur = (self->tagIdx == 0) ? m->type : (self->tagIdx == 1) ? m->auth
            : (self->tagIdx == 2) ? m->enc : m->fmode;
    if (i != cur) {
        if (self->tagIdx == 0 || self->tagIdx == 1) {
            m->hFrom = m->ph;
            m->hSeg = self->tagIdx;
            m->swapType = m->type;
            m->swapNVis = m->nVis;
            for (int vi = 0; vi < m->nVis; vi++) m->swapVis[vi] = m->vis[vi];
        }
    }
    switch (self->tagIdx) {
        case 0:
            m->type = i;
            ui_combo_close(&m->dbc);   /* the database list belongs to the server half */
            ui_modal_vis(m);
            break;
        case 1: m->auth = i; ui_modal_vis(m); break;   /* the auth half decides the user and password boxes */
        case 2: m->enc = i; break;
        /* The choice stays for the life of the dialog: it decides which dialog
           the Browse button asks for, and a press on it is a decision about the
           form, not about a field. */
        default: m->fmode = i; break;
    }
    m->err[0] = 0;
    if (ui_seg_slide_set(&m->seg[self->tagIdx], i, a->nowMs))
        ui_anim_reg(UI_ANIM_SEG_C0 + self->tagIdx, a->nowMs, NG_POPUP_EXPAND_MS);
}
/* The Options dialog's three controls: the same node rule as the form's four -
   the node carries the track's rectangle, the widget draws it, the view model
   hits and clicks it - with the drafts as the state they answer into. */
NG_MAYBE_UNUSED static void ui_draw_optseg(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    ui_modal* m = &a->modal;
    if (m->kind != MODAL_OPTIONS) return;
    int g = self->tagIdx;
    int n = ui_opt_count(g);
    /* the widget reads the choice off the slide state it holds; the draft is
       what the OK writes, and the slide is what the pill shows */
    ui_modal_xf xf = ui_modal_xf_get(a);
    int x = ui_xf_xi(&xf, self->x), y = ui_xf_yi(&xf, self->y);
    int w = ui_xf_wi(&xf, self->cw), h = ui_xf_wi(&xf, self->ch);
    int lh = ui_xf_wi(&xf, ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE));
    int hover = ui_seg_hit(self->x, self->y, self->cw, self->ch, n, a->mx, a->my);
    ui_seg_draw(a->gpu, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE,
                x, y, w, h, ui_opt_names(g), n, &m->segOpt[g], hover,
                a->nowMs, lh);
}
NG_MAYBE_UNUSED static void ui_click_optseg(ui_vm* self, int mx, int my, int press) {
    (void)press;
    sqlo_app* a = (sqlo_app*)self->tag;
    ui_modal* m = &a->modal;
    if (m->kind != MODAL_OPTIONS) return;
    int g = self->tagIdx;
    int i = ui_seg_hit(self->x, self->y, self->cw, self->ch, ui_opt_count(g), mx, my);
    if (i < 0) return;
    if (g == 0) m->optT = i; else if (g == 1) m->optC = i; else m->optA = i;
    if (ui_seg_slide_set(&m->segOpt[g], i, a->nowMs))
        ui_anim_reg(UI_ANIM_SEG_O0 + g, a->nowMs, NG_POPUP_EXPAND_MS);
}
NG_MAYBE_UNUSED static void ui_click_connbrowse(ui_vm* self, int mx, int my, int press) {
    (void)mx; (void)my; (void)press;
    ui_conn_browse((sqlo_app*)self->tag);
}
NG_MAYBE_UNUSED static void ui_click_connbtn(ui_vm* self, int mx, int my, int press) {
    sqlo_app* a = (sqlo_app*)self->tag;
    (void)mx; (void)my; (void)press;
    ui_action(a, a->modal.act[self->tagIdx]);
}

/* A press on a box of the form: the caret belongs where the button went down, and
   the drag that follows it belongs to ui_mouse_move (dragF), as everywhere else. */
NG_MAYBE_UNUSED static void ui_press_connfield(ui_vm* self, int mx, int my) {
    sqlo_app* a = (sqlo_app*)self->tag;
    ui_modal* m = &a->modal;
    int slot = self->tagIdx;
    /* the Database box is the combobox: its press is the widget's -
       caret, toggle, or the arrow's ask - not the plain field's */
    if (m->kind == MODAL_CONNECT && slot == F_DB) { ui_conn_db_press(a, mx, my); return; }
    ui_field* f = &m->f[slot];
    m->foc = slot;
    m->err[0] = 0;
    ui_field_hit(a, f, mx);
    if (a->dblClick) ui_field_word_select(f);
    a->dragF = f;
}

/* One box of a form. The view scrolls to keep the caret in sight: a field that
   silently stops echoing what you type is a field that looks broken. */
NG_MAYBE_UNUSED static void ui_draw_field(sqlo_app* a, ng_gpu* g, ui_field* f, int focused,
                                          const struct ui_modal_xf* xf) {
    int lh2 = ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1);
    ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                   ui_xf_xi(xf, f->x), ui_xf_yi(xf, f->y - lh2 - 4),
                   f->lab, th_text_dim, ui_xf_wi(xf, f->w));
    ng_gpu_round(g, ui_xf_x(xf, f->x), ui_xf_y(xf, f->y),
                   ui_xf_w(xf, f->w), ui_xf_w(xf, f->h), 4.0f * xf->s, th_bg, th_bg,
                   focused ? th_accent : th_border, focused ? 2 : 1);

    /* the field's own skin (text, caret, selection) reads the rectangle, so it
       gets the mapped one - a stack copy, no allocator - and the field the keys,
       the hit test and the caret state read keeps the final geometry. The scroll
       is measured on the real field first; the painter's record of where it put
       the text and the caret comes back to the real field, because that record
       is what the state assertions read. */
    if (!f->viewKnown) ui_fieldui_view(a->txt, f);
    ui_field fs = *f;
    fs.x = ui_xf_xi(xf, f->x);
    fs.y = ui_xf_yi(xf, f->y);
    fs.w = ui_xf_wi(xf, f->w);
    fs.h = ui_xf_wi(xf, f->h);
    ui_field_paint(a, g, &fs, focused);
    f->drawX = fs.drawX; f->drawW = fs.drawW; f->caretX = fs.caretX;
}
/* (the find bar draws ui_field_paint directly, unscaled: it is not a dialog) */

/* A box of text in the dialog takes the caret as the button goes down, the same
   arrangement the editor has: a caret that waits for the release cannot be dragged
   with, and a name in a box is fixed by selecting part of it and typing over it.
   Everything else in the dialog answers on the release, where moving off is a way
   of taking the answer back: the buttons, the paths the box is offering, the
   saved connections. So a press on one of those does nothing at all, and a press
   that misses every box does nothing. */
/* Whether the pointer is inside this text box. The band is 4 px taller than the
   glyph row because that is what the box is: the border is drawn around the text,
   and a pointer on the border of a box means the box. The same rule answers the
   press that places the caret, the drag that follows it, and the cursor. */
NG_MAYBE_UNUSED static int ui_field_hot(const ui_field* f, int mx, int my) {
    return f->w > 0 && mx >= f->x && mx < f->x + f->w && my >= f->y - 4 && my < f->y + f->h;
}
/* Which text box the pointer is over, if any: the find bar's pattern box, or one
   of the open dialog's visible boxes. Nothing else in this program is text you
   can type in - the grid's cells are chosen, not edited - so this is the whole
   of the question the I-beam answers. */
NG_MAYBE_UNUSED static ui_field* ui_field_under(sqlo_app* a, int mx, int my) {
    if (a->findActive) {
        /* Both boxes, from the one layout the bar ran this frame (ui_place_findbar
           calls ui_find_geom): the hit test reads the box the layout made, never
           a width guessed from the bar's. */
        if (ui_field_hot(&a->findF, mx, my)) return &a->findF;
        if (ui_field_hot(&a->replF, mx, my)) return &a->replF;
    }
    if (a->modal.kind != MODAL_NONE) {
        ui_modal* m = &a->modal;
        /* A dialog that has not been laid out has no rectangle to trust, and the
           last one's numbers would name a box that is not on screen. */
        if (m->ph <= 0) return NULL;
        if (m->kind == MODAL_PATH) {
            if (ui_path_hot(a, mx, my) >= 0) return NULL;       /* an offer is an answer, not a draft */
            if (ui_field_hot(&m->f[F_FILE], mx, my)) return &m->f[F_FILE];
            return NULL;
        }
        /* The visible field set belongs to the Connect form - the one dialog
           that has a field set. The other kinds leave the set and the box
           rectangles the last form laid behind, and ui_place_modal gives every
           open dialog a height, so the guard above cannot catch them: without
           this rule a pointer over another dialog's controls answers the form
           that is no longer open. */
        if (m->kind == MODAL_CONNECT) {
            for (int vi = 0; vi < m->nVis; vi++) {
                ui_field* f = &m->f[m->vis[vi]];
                if (ui_field_hot(f, mx, my)) return f;
            }
        }
    }
    return NULL;
}
NG_MAYBE_UNUSED static void ui_press_modal(ui_vm* self, int mx, int my) {
    sqlo_app* a = (sqlo_app*)self->tag;
    ui_modal* m = &a->modal;
    if (m->kind == MODAL_PATH) {
        if (ui_path_hot(a, mx, my) >= 0) return;              /* an offer answers on the release */
        ui_field* f = &m->f[F_FILE];
        if (!ui_field_hot(f, mx, my)) return;
        if (m->selRec >= 0) {
            /* the pointer asked for the box, so the box takes the offer: the name
               arrives selected and the next character typed replaces it, rather than
               running on the end of a path nobody meant to type */
            snprintf(f->v, sizeof f->v, "%s", a->recent[m->rec[m->selRec]]);
            ui_field_select_all(f);
        }
        m->selRec = -1; m->foc = F_FILE; m->err[0] = 0;
        ui_field_hit(a, f, mx);
        if (a->dblClick) ui_field_word_select(f);
        a->dragF = f;
    }
    /* The connect form's press is not here: its boxes are nodes (ui_press_connfield)
       and its cells, Browse button and dialog buttons answer on the release, where
       a press does nothing at all. */
}

NG_MAYBE_UNUSED static void ui_click_modal(ui_vm* self, int mx, int my, int press) {
    sqlo_app* a = (sqlo_app*)self->tag;
    (void)press;
    ui_modal* m = &a->modal;
    /* A release that ends a selection in one of this dialog's boxes ends the
       selection, and it answers nothing: the pointer left the box, not the
       question. */
    if (a->dragF && a->dragF >= m->f && a->dragF < m->f + UI_MODAL_MAXF) {
        a->dragF = NULL;
        return;
    }
    /* The buttons, the segmented controls, Browse and the form's boxes answer as
       nodes (ui_click_connbtn and friends); what is left here is the path dialog's
       own hand - its offers and its box are not nodes - and the scrim. */
    if (m->kind == MODAL_PATH) {
        int hot = ui_path_hot(a, mx, my);
        if (hot >= 0) {
            /* an offer is an answer, not a draft: it names the path and asks the
               same question the box was opened for */
            snprintf(m->f[F_FILE].v, sizeof m->f[F_FILE].v, "%s", a->recent[m->rec[hot]]);
            m->f[F_FILE].caret = (int)strlen(m->f[F_FILE].v);
            m->f[F_FILE].a0 = -1;
            m->err[0] = 0;
            ui_path_apply(a);
            return;
        }
        ui_field* f = &m->f[F_FILE];
        /* the band 4 px above the box counts as the box: that is where the label's
           last pixels are, and a label you cannot click to reach its box is a
           label that teases */
        if (ui_field_hot(f, mx, my)) {
            /* The press normally did this already. The release only has to catch a
               pointer that went down somewhere else in the panel and came up in the
               box, which is a click on the box like any other. */
            if (a->dragF != f) {
                if (m->selRec >= 0) {
                    /* the pointer asked for the box, so the box takes the offer: the
                       name arrives selected and the next character typed replaces it,
                       rather than running on the end of a path nobody meant to type */
                    snprintf(f->v, sizeof f->v, "%s", a->recent[m->rec[m->selRec]]);
                    ui_field_select_all(f);
                }
                m->selRec = -1; m->foc = F_FILE; m->err[0] = 0;
                ui_field_hit(a, f, mx);
                if (a->dblClick) ui_field_word_select(f);
            }
            return;
        }
        if (mx < m->px || mx >= m->px + m->pw || my < m->py || my >= m->py + m->ph)
            ui_action(a, ACT_MODAL_CANCEL);
        return;
    }
    /* a press on the scrim is the answer that changes nothing */
    if (mx < m->px || mx >= m->px + m->pw || my < m->py || my >= m->py + m->ph)
        ui_action(a, ACT_MODAL_CANCEL);
}

/* The dialog owns the keyboard while it is up - including swallowing shortcuts,
   so Ctrl+W behind it cannot queue a second question underneath the first. */
/* The Tab ring in the Connect form, as stops rather than as hand-written cases:
   the boxes this form actually has, then the Browse button in the half that has
   one. A ring written as cases is a ring where a stop can end up unreachable, and
   the only way to notice is to press Tab fifteen times. */
NG_MAYBE_UNUSED static int ui_conn_stops(ui_modal* m, int* kind, int* idx) {
    int n = 0;
    for (int i = 0; i < m->nVis; i++) { kind[n] = 0; idx[n] = m->vis[i]; n++; }
    if (m->brOn) { kind[n] = 1; idx[n] = 0; n++; }
    return n;
}
NG_MAYBE_UNUSED static int ui_conn_stop_at(ui_modal* m) {
    /* the button is asked about first: while it is the stop, foc still names the
       box the ring came from (the box keeps its own focus ring so the form does not
       look empty), and a scan that asked about the box first would answer "the box"
       for a ring that is not there */
    if (m->brOn && m->selBr) return m->nVis;
    for (int i = 0; i < m->nVis; i++) if (m->vis[i] == m->foc) return i;
    return -1;
}
NG_MAYBE_UNUSED static void ui_conn_stop_set(ui_modal* m, int k, int i) {
    m->selBr = 0;
    if (k == 0) m->foc = i;
    else        m->selBr = 1;
}

NG_MAYBE_UNUSED static int ui_modal_key(sqlo_app* a, int key, int mods) {
    ui_modal* m = &a->modal;
    if (key == UI_KEY_ESC) {
        /* the topmost thing goes first: the Database list, when it is
           open, shuts before the form does - the same order the non-dialog
           paths use. A second Esc cancels the form itself. */
        if (m->kind == MODAL_CONNECT && m->dbc.open) { ui_combo_close(&m->dbc); return 1; }
        ui_action(a, ACT_MODAL_CANCEL); return 1;
    }
    /* Enter means the default button, except in the path box with an offer marked,
       in the connect form with the Browse button marked, or with the Database
       list open: there Enter means that thing. Connecting to a file nobody chose
       would be answering a question nobody asked, and an open list answers Enter
       with its marked row - the list is the topmost thing on the form. */
    if (key == UI_KEY_ENTER &&
        !((m->kind == MODAL_PATH && m->selRec >= 0) ||
          (m->kind == MODAL_CONNECT && m->selBr) ||
          (m->kind == MODAL_CONNECT && m->dbc.open)))
        { ui_action(a, m->act[m->def]); return 1; }

    if (m->kind == MODAL_PATH) {
        /* Tab and the arrows walk between the box and the offers. There is
           nothing else to tab through: the two buttons are what Enter and Esc
           already reach. */
        if (key == UI_KEY_TAB || key == UI_KEY_DOWN || key == UI_KEY_UP) {
            int back = (key == UI_KEY_UP || ((key == UI_KEY_TAB) && (mods & UI_SHIFT))) ? 1 : 0;
            if (!m->nRec) { m->selRec = -1; m->foc = F_FILE; return 1; }
            int at = (m->selRec < 0) ? (back ? m->nRec - 1 : -1) : m->selRec;
            m->selRec = back ? (at <= 0 ? -1 : at - 1)
                             : (at + 1 >= m->nRec ? -1 : at + 1);
            m->foc = F_FILE;
            return 1;
        }
        ui_field* f = &m->f[F_FILE];
        if (m->selRec >= 0) {
            /* Enter or Space on a marked offer answers with it. */
            if (key == UI_KEY_ENTER || key == UI_KEY_SPACE) {
                snprintf(f->v, sizeof f->v, "%s", a->recent[m->rec[m->selRec]]);
                f->caret = (int)strlen(f->v);
                f->a0 = -1;
                m->err[0] = 0;
                ui_path_apply(a);
                return 1;
            }
            /* A command that edits the box - select-all, Backspace, an arrow, a
               paste - takes the offer out of the list and into the box, selected:
               the name is kept where it can be edited, and the next character
               typed replaces it. A character typed straight over an offer is a new
               answer rather than an edit of an old one, so it replaces the box. */
            int printable = (mods & UI_CTRL) ? 0
                            : ((key == UI_KEY_SPACE) || (key >= 33 && key != UI_KEY_ESC));
            if (printable) {
                f->v[0] = 0; f->caret = 0; f->a0 = -1;
            } else {
                snprintf(f->v, sizeof f->v, "%s", a->recent[m->rec[m->selRec]]);
                ui_field_select_all(f);
            }
            m->selRec = -1; m->foc = F_FILE; m->err[0] = 0;
        }
        /* Anything that changes the box is a new answer, and the reason for the
           last refusal goes with the answer it belonged to. */
        m->err[0] = 0;
        /* and everything a box of text does: the arrows, the words inside it,
           Backspace, Delete, the clipboard. One function, shared with the Connect
           form and the find bar - see ui_field_key. */
        ui_field_key(a, f, key, mods);
        return 1;
    }
    if (m->kind == MODAL_CONNECT) {
        /* In a form, Tab belongs to the fields. One focus ring shared between the
           boxes and the buttons reads as a single control with strange geometry,
           and Enter / Esc reach the buttons anyway. */
        if (key == UI_KEY_TAB) {
            int sh = (mods & UI_SHIFT) ? 1 : 0;
            int kind[UI_MODAL_MAXF + 2], idx[UI_MODAL_MAXF + 2];
            int n = ui_conn_stops(m, kind, idx);
            int at = ui_conn_stop_at(m);
            if (!n) return 1;
            /* ui_modal_vis keeps the ring on a box this form actually has, so `at`
               is normally found. When it is not - a form that opened with nothing
               focused - Tab goes to the first stop rather than wrapping forward
               from an index that was never the first, which is how a form would
               otherwise open with its second box focused. */
            if (at < 0) { ui_conn_stop_set(m, kind[0], idx[0]); return 1; }
            int nx = (at + (sh ? n - 1 : 1)) % n;
            ui_conn_stop_set(m, kind[nx], idx[nx]);
            return 1;
        }
        /* The button is a stop like any other: Enter or Space presses it, the
           arrows leave it. A control the pointer can press and the keyboard cannot
           reach is half a control. */
        if (m->selBr) {
            if (key == UI_KEY_ENTER || key == UI_KEY_SPACE) { ui_conn_browse(a); return 1; }
            if (key == UI_KEY_UP) { m->selBr = 0; m->foc = m->nVis ? m->vis[m->nVis - 1] : -1; return 1; }
            if (key == UI_KEY_DOWN) { m->selBr = 0; m->foc = m->nVis ? m->vis[0] : -1; return 1; }
        }
        ui_field* f = (m->foc >= 0) ? &m->f[m->foc] : NULL;
        if (m->foc == F_DB) {
            /* The Database box is a combobox: its keys are the
               widget's - Down opens, the arrows walk the open list, Enter
               picks the marked row (Enter with the list shut never reaches
               here: the form's default button took it above). The caret keys
               are the field's own. Tab never reaches here (the ring took it
               above); Esc-when-shut falls to the cancel at the top. */
            if (key == UI_KEY_BACKSPACE || key == UI_KEY_DELETE ||
                (key >= 32 && key != UI_KEY_TAB))
                m->err[0] = 0;
            ui_combo_key(a->txt, &m->dbc, key, mods);
            return 1;
        }
        if (f) {
            /* any keystroke that can change the text retires the complaint */
            if (key == UI_KEY_BACKSPACE || key == UI_KEY_DELETE ||
                (key >= 32 && key != UI_KEY_TAB && key != UI_KEY_ESC && key != UI_KEY_ENTER)) {
                m->err[0] = 0;
                /* typing into the box while the button is the stop is the keyboard
                   answering the file question itself: the stop moves back to the box */
                m->selBr = 0;
            }
            ui_field_key(a, f, key, mods);
        }
        return 1;
    }

    (void)mods;
    if (key == UI_KEY_TAB || key == UI_KEY_RIGHT)
        { m->sel = (m->sel + 1) % m->nbtn; return 1; }
    if (key == UI_KEY_LEFT)
        { m->sel = (m->sel + m->nbtn - 1) % m->nbtn; return 1; }
    if (key == UI_KEY_SPACE) { ui_action(a, m->act[m->sel]); return 1; }
    return 1;
}

/* Closing a tab that holds work nobody has written out asks first: the copy in
   the unsaved folder keeps the work safe, but it is a promise of a backup, not
   a decision to throw the work away - the person chooses between writing it out
   (Save As...), letting it go (Don't Save) or keeping the tab (Cancel). The X
   on the tab, Ctrl+W, the tab's context menu and Close Other Tabs all come
   through here, and none of them decides on its own. A tab with nothing in it
   has nothing to ask about and closes in silence, as does a tab whose text is
   already in a file - there is no unsaved work to lose. Quitting is the one
   gesture that asks nothing: hot exit backs every dirty tab up on the way out. */
NG_MAYBE_UNUSED static void ui_try_close_tab(sqlo_app* a, int i) {
    if (i < 0 || i >= a->nTab) return;
    if (a->modal.kind != MODAL_NONE) return;
    ui_tab* t = &a->tab[i];
    /* The blank rule is the backup store's own - ui_text_blank, the same
       function the writer asks - so a tab that holds nothing gets no question,
       and a tab that is only marked dirty is not asked about either: there is
       no work to lose. The question is also spent while a Don't save any is
       being carried out: the answer was given for this tab and for every tab
       the batch still holds, so the funnel closes them in silence, copy and
       all - the same path a blank tab takes. */
    if (t->modified && !ui_text_blank(sqlo_ed_text(&t->ed)) && !a->closeAllDiscard) {
        ui_modal_open(a, MODAL_UNSAVED, i); return;
    }
    /* No question: the copy - if one was ever taken - goes with the tab, and a
       tab with something leaves a copy whether or not its dirty flag was ever
       set. */
    ui_bak_delete(a, &a->tab[i]);
    ui_close_tab(a, i);
}
/* The batch closings - the File menu's Close All, the tab menu's Close All
   Tabs to the Right, and Close Other Tabs - walk closeAllNext, one tab at a
   time, and the walk is not a second close: every tab in the queue goes
   through ui_try_close_tab above, the one funnel the X, Ctrl+W also go
   through, so a question, a backup and a silence cannot disagree about which
   rule a tab is under. A tab with nothing to ask about goes in silence and
   the next tab takes its place at the same index. A tab with work in it is
   made current first - the question belongs to a tab the person can see, and
   the app asks about the tab it is showing - and then the walk stops with the
   question open: the answer (Don't Save, Don't save any, or a written file)
   closes the tab and the walk resumes at the same index, the next tab's place;
   a Cancel ends the walk and keeps the tab. A walk with a protected tab
   (closeAllKeep, Close Other Tabs) steps past it - that tab is the one that
   stays, dirty or not, and is never asked about. A Don't save any on hold
   (closeAllDiscard) spends the question for the rest of the walk: every tab
   it still holds goes the way Don't Save answered that one, copy and all.
   The queue is spent when its head runs past the last tab. */
NG_MAYBE_UNUSED static void ui_close_all_step(sqlo_app* a) {
    while (a->closeAllNext >= 0) {
        int i = a->closeAllNext;
        if (i >= a->nTab) { a->closeAllNext = -1; a->closeAllKeep = -1; break; }
        /* Close Other Tabs walks with a protected tab - the one in front, the
           one the menu was opened on. The walk steps past it; ui_close_tab
           steps the protection down with the tabs before it, so it follows the
           tab and not the slot. The protected tab is never asked about: it is
           the tab that stays. */
        if (i == a->closeAllKeep) { a->closeAllNext++; continue; }
        ui_tab* t = &a->tab[i];
        /* A Don't save any on hold spends the question for the whole walk: the
           branch below is the question's, and under the answer every tab -
           blank or bearing work - goes the way Don't Save answered that one.
           The funnel knows the answer too (ui_try_close_tab), so the tab and
           its copy cannot be retired by two different rules. */
        if (!a->closeAllDiscard && t->modified && !ui_text_blank(sqlo_ed_text(&t->ed))) {
            if (a->cur != i) ui_tab_select(a, i);
            ui_try_close_tab(a, i);      /* the question opens; the walk waits */
            return;
        }
        ui_try_close_tab(a, i);          /* silence or the spent answer: the tab goes, the queue stays */
    }
}
/* Quitting backs up first, asks nothing: every dirty tab's text and memory of
   its connection is in the unsaved folder before the process ends, and the next
   start recreates the tabs from it. Empty tabs contribute nothing. */
NG_MAYBE_UNUSED static void ui_try_quit(sqlo_app* a) {
    if (a->modal.kind != MODAL_NONE) return;
    ui_bak_flush(a);
    a->quit = 1;
}
