/* ============== hot-exit backups. No prompt, no lost work. ==============
   A console that asks "save your changes?" when a tab closes has already lost
   the argument: the answer is always yes-or-no under time pressure, and the
   work is gone either way the moment the process is killed. This section is
   the other answer - VS Code's and Notepad++'s hot exit. Every tab that holds
   text nobody has written out keeps a copy of it on the disk, written the
   moment the tab becomes dirty, and the next start reads the folder back and
   gives every tab its text, its name and its star. Nothing asks; nothing is
   lost; the only way a backup leaves the disk is a Save As that wrote the
   work out, or a close that took the tab away.

   The store is one folder under the config directory - `SQLO_CONFIG_DIR`
   moves it, which is how the test scripts point a session at a folder they
   made and counted - with two files per tab:

     unsaved/tNNNN.sql   the text, a file of its own, so an editor can be
                         pointed at a backup and the editor's own diff can
                         read it;
     unsaved/tNNNN.ini   the sidecar: the tab's title, the path it was last
                         Save As'd to, and the connection it last ran on -
                         server, database, user, port, encryption, auth mode.
                         Never the password: the saved-connection file's
                         promise, kept here too.

   Writes go through a temporary name and a rename, so a crash caught between
   two files leaves either the old pair or the new one, never half of one.
   The numbers are the tab's own id, kept on the tab (`bak`), so a tab and its
   backup are one thing for as long as the tab lives; ids are never reissued
   within a session, and a backup whose number is already taken by a live tab
   is not overwritten. */

/* The folder every backup lives in. Built from the config directory on every
   call rather than kept: the config directory is found once at startup, and a
   session that cannot find one keeps its backups nowhere, which the `bakDirOk`
   flag says out loud instead of a path that was never made. */
#define UI_BAK_MAX   64                       /* backups restored per start */

NG_MAYBE_UNUSED static void ui_bak_dir(sqlo_app* a, char* out, int n) {
    snprintf(out, (size_t)n, "%s/unsaved", a->cfgDir);
}

NG_MAYBE_UNUSED static void ui_bak_path(sqlo_app* a, int id, char* out, int n, const char* ext) {
    char dir[NG_PATH_MAX];
    ui_bak_dir(a, dir, (int)sizeof dir);
    snprintf(out, (size_t)n, "%s/t%04d%s", dir, id, ext);
}

/* FNV-1a over the text: the skip check below compares hashes, not the document,
   because a keystroke that changes nothing must not rewrite the disk. */
NG_MAYBE_UNUSED static unsigned ui_str_hash(const char* s) {
    unsigned h = 2166136261u;
    for (; *s; s++) { h ^= (unsigned char)*s; h *= 16777619u; }
    return h ? h : 1u;
}

/* Take a tab's backup off the disk and off the tab. Two callers retire one: a
   Save As that wrote the work out, and a close that took the tab away. Either
   way the next start has no business recreating it. */
NG_MAYBE_UNUSED static void ui_bak_delete(sqlo_app* a, ui_tab* t) {
    if (!t || !t->bak) return;
    char path[NG_PATH_MAX], meta[NG_PATH_MAX];
    ui_bak_path(a, t->bak, path, (int)sizeof path, ".sql");
    ui_bak_path(a, t->bak, meta, (int)sizeof meta, ".ini");
    remove(path);
    remove(meta);
    t->bak = 0;
    /* the skip check compares these: a tab that claims a new number later
       starts from "nothing written", not from the hashes of the backup that
       is no longer there */
    t->bakLen = 0; t->bakHash = 0; t->bakMetaHash = 0;
}

/* The connection a tab last ran on, captured into its memory. Called when the
   connection closes - a tab that was on it keeps the address even after the
   slot goes - and whenever a backup is written while the tab is connected, so
   a crash mid-session leaves the backup with the server the query was aimed
   at. The password is not taken: dat_db_open zeroes what it is handed, and
   the disk never sees a secret even if that ever changes. */
NG_MAYBE_UNUSED static void ui_memo_capture(sqlo_app* a, ui_tab* t, int slot) {
    if (!t || slot < 0 || slot >= a->nLive) return;
    if (!a->live[slot].db.connected) return;
    dat_conninfo ci = a->live[slot].db.ci;
    ci.password[0] = 0;
    t->memo = ci;
    t->hasMemo = 1;
}

/* Whitespace is not work: the backup store's own rule, and the question a
   closing tab asks by. A tab that holds nothing has nothing to promise and
   nothing to lose - the writer leaves no claim for it, the close asks it no
   question - and both ask this one function so the two cannot disagree. */
NG_MAYBE_UNUSED static int ui_text_blank(const char* s) {
    for (; *s; s++)
        if ((unsigned char)*s > ' ') return 0;
    return 1;
}

/* Does a live tab already hold this backup number? The writer walks past
   numbers a restored tab holds, and the restorer leaves numbers a live tab
   holds alone - the same question, asked here once. */
NG_MAYBE_UNUSED static int ui_bak_taken(const sqlo_app* a, int id) {
    for (int k = 0; k < a->nTab; k++) if (a->tab[k].bak == id) return 1;
    return 0;
}

/* One tab's backup: the text as a file of its own, the sidecar beside it.
   Whitespace is not work - a tab typed into and emptied again leaves no claim
   on the next start, and its old backup goes with it. A tab whose text and
   whose sidecar both read the same as the last write is not rewritten: the
   per-keystroke call below is cheap exactly because most keystrokes change
   one of the two, and the rename pair is only paid for when something moved.
   A write that fails drops the claim: a backup that cannot be written is not
   a backup, and the star stays in the strip without a promise behind it. */
NG_MAYBE_UNUSED static void ui_bak_write(sqlo_app* a, ui_tab* t) {
    if (!t || !a->bakDirOk) return;
    /* The connection in front of the tab, if there is one, is the memory: a
       tab that typed while connected remembers the server without being asked. */
    if (t->live >= 0 && t->live < a->nLive && a->live[t->live].db.connected)
        ui_memo_capture(a, t, t->live);

    if (ui_text_blank(sqlo_ed_text(&t->ed))) { ui_bak_delete(a, t); return; }
    const char* text = sqlo_ed_text(&t->ed);

    /* The number is claimed here, the first time the tab has something to
       write: a tab that is never dirty never claims one, so the start that
       reads the unsaved folder back finds every number free for the backups
       it is restoring. A number a live tab already holds is walked past -
       the only way one can be held is by a restored tab, and its own backup
       is the one being written. */
    if (!t->bak) {
        int id = a->bakNext;
        while (id < UI_BAK_MAX && ui_bak_taken(a, id)) id++;
        if (id >= UI_BAK_MAX) return;   /* the numbers are spent: the work stays in memory */
        t->bak = id;
        a->bakNext = id + 1;
    }

    char meta[NG_MSG_MAX * 2];
    int n = snprintf(meta, sizeof meta,
        "title=%s\n"
        "path=%s\n"
        "kind=%s\n"
        "server=%s\n"
        "database=%s\n"
        "file=%s\n"
        "user=%s\n"
        "port=%d\n"
        "encrypt=%d\n"
        "auth=%s\n"
        "modified=1\n",
        t->title, t->path,
        t->hasMemo && t->memo.kind == DB_TSQL    ? "tsql"   :
        t->hasMemo && t->memo.kind == DB_SQLITE ? "sqlite" : "none",
        t->hasMemo ? t->memo.server   : "",
        t->hasMemo ? t->memo.database : "",
        /* The SQLite address is the file, and the file is the whole record: a
           tab that remembers a file and comes back without it remembers a
           connection to nowhere - the execute that should reopen the file has
           no name to open. TSQL carries no file; the line is written empty so
           the sidecar's shape is one shape for every kind. */
        t->hasMemo ? t->memo.file     : "",
        t->hasMemo ? t->memo.user     : "",
        t->hasMemo ? t->memo.port     : 0,
        t->hasMemo ? t->memo.encrypt  : NG_ENC_REQUEST,
        t->hasMemo && t->memo.auth == DAT_CONNA_WIN ? "win" : "sql");

    unsigned th = ui_str_hash(text);
    unsigned mh = ui_str_hash(meta);
    if ((int)strlen(text) == t->bakLen && th == t->bakHash && mh == t->bakMetaHash)
        return;                                  /* nothing moved: nothing to pay for */

    char path[NG_PATH_MAX];
    ui_bak_path(a, t->bak, path, (int)sizeof path, ".sql");
    char metapath[NG_PATH_MAX];
    ui_bak_path(a, t->bak, metapath, (int)sizeof metapath, ".ini");
    if (dat_file_replace(path, text, strlen(text)) ||
        dat_file_replace(metapath, meta, (size_t)n)) {
        t->bak = 0;
        remove(path);
        remove(metapath);
        return;
    }
    t->bakLen = (int)strlen(text);
    t->bakHash = th;
    t->bakMetaHash = mh;
}

/* The one place a tab becomes dirty. Every "the text changed" site calls this
   instead of setting `modified` itself, so the hot-exit backup is written at
   every one of them and cannot be forgotten at a new one: the text is on the
   disk the moment it is in memory, and a crash between two keystrokes loses
   the gap, not the work. */
NG_MAYBE_UNUSED static void ui_tab_dirty(sqlo_app* a, ui_tab* t) {
    if (!t) return;
    t->modified = 1;
    ui_bak_write(a, t);
}

/* Refresh every backed-up tab's copy before the session ends, so what the
   disk holds is the last keystroke and not the last one that happened to
   dirty the tab. Tabs that were never dirty are left alone - no text, no
   claim, nothing to write. */
NG_MAYBE_UNUSED static void ui_bak_flush(sqlo_app* a) {
    for (int i = 0; i < a->nTab; i++)
        if (a->tab[i].bak) ui_bak_write(a, &a->tab[i]);
}

/* The next start's first job: read the unsaved folder and give every backup
   back its tab. The tab comes back with its text, its name, its path and its
   star - modified from the first frame, because the work in it was never
   written anywhere the user chose - and it remembers the connection it last
   ran on, so a query asked of it can open that connection itself.

   The backups stay on the disk: they are the copy that survives this session's
   own ending, and only a Save As that writes the work out, or a close that
   takes the tab away, retires one.

   Order is the tab number, oldest first, so a session comes back as it was
   left; a backup whose sidecar is missing or unreadable is still restored -
   the text is the work - and one whose number a live tab already holds is
   left alone. */
NG_MAYBE_UNUSED static void ui_bak_restore(sqlo_app* a) {
    if (!a->bakDirOk) return;
    char dir[NG_PATH_MAX];
    ui_bak_dir(a, dir, (int)sizeof dir);
    char names[UI_BAK_MAX][NG_PATH_MAX];
    int n = 0;
    if (dat_dir_scan(dir, names, UI_BAK_MAX, &n)) return;   /* no folder: nothing to restore */
    /* the filesystem's order is not an order; the tab numbers sort into the
       order the session was left in */
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && strcmp(names[j - 1], names[j]) > 0; j--) {
            char tmp[NG_PATH_MAX];
            memcpy(tmp, names[j - 1], sizeof tmp);
            memcpy(names[j - 1], names[j], sizeof tmp);
            memcpy(names[j], tmp, sizeof tmp);
        }
    for (int i = 0; i < n; i++) {
        /* only tNNNN.sql claims a backup; anything else in the folder is left
           for the person who put it there */
        int id = -1;
        if (sscanf(names[i], "t%04d.sql", &id) != 1 || id < 1 || id >= UI_BAK_MAX) continue;
        /* the number must be the whole name: "t7x.sql" is somebody else's file */
        char want[NG_PATH_MAX];
        snprintf(want, sizeof want, "t%04d.sql", id);
        if (strcmp(names[i], want)) continue;
        /* a number a live tab already holds is not this session's to reissue */
        if (ui_bak_taken(a, id)) continue;

        char path[NG_PATH_MAX], metapath[NG_PATH_MAX];
        ui_bak_path(a, id, path, (int)sizeof path, ".sql");
        ui_bak_path(a, id, metapath, (int)sizeof metapath, ".ini");
        static char text[NG_SQL_MAXLEN + 1];
        int used = 0;
        if (dat_file_read(path, text, (int)sizeof text, &used)) continue;   /* unreadable: skip */

        char title[NG_NAME_MAX] = "";
        char mpath[NG_PATH_MAX] = "";
        dat_conninfo ci;
        dat_conninfo_default(&ci);
        ci.kind = DB_NONE;
        int haveMemo = 0;
        static char buf[NG_MSG_MAX * 2];
        if (!dat_file_read(metapath, buf, (int)sizeof buf, &used)) {
            for (char* line = buf; line && *line; ) {
                char* nl = strchr(line, '\n');
                if (nl) *nl = 0;
                char* cr = strchr(line, '\r');
                if (cr) *cr = 0;
                char* eq = strchr(line, '=');
                if (eq) {
                    *eq = 0;
                    const char* v = eq + 1;
                    if      (!strcmp(line, "title"))    snprintf(title, sizeof title, "%s", v);
                    else if (!strcmp(line, "path"))    snprintf(mpath, sizeof mpath, "%s", v);
                    else if (!strcmp(line, "kind")) {
                        if      (!strcmp(v, "tsql"))   { ci.kind = DB_TSQL;   haveMemo = 1; }
                        else if (!strcmp(v, "sqlite")) { ci.kind = DB_SQLITE; haveMemo = 1; }
                    }
                    else if (!strcmp(line, "server"))   snprintf(ci.server, sizeof ci.server, "%s", v);
                    else if (!strcmp(line, "database")) snprintf(ci.database, sizeof ci.database, "%s", v);
                    else if (!strcmp(line, "file"))     snprintf(ci.file, sizeof ci.file, "%s", v);
                    else if (!strcmp(line, "user"))     snprintf(ci.user, sizeof ci.user, "%s", v);
                    else if (!strcmp(line, "port"))     ci.port = atoi(v);
                    else if (!strcmp(line, "encrypt")) ci.encrypt = atoi(v);
                    else if (!strcmp(line, "auth"))    ci.auth = !strcmp(v, "win") ? DAT_CONNA_WIN : DAT_CONNA_SQL;
                }
                line = nl ? nl + 1 : NULL;
            }
        }

        int idx = ui_new_tab(a, NULL);
        if (idx < 0) break;
        ui_tab* t = &a->tab[idx];
        if (text[0]) sqlo_ed_set_text(&t->ed, text);
        t->modified = 1;
        if (title[0]) snprintf(t->title, sizeof t->title, "%s", title);
        if (mpath[0]) snprintf(t->path, sizeof t->path, "%s", mpath);
        if (haveMemo) {
            dat_conn_title(&ci, ci.title, (int)sizeof ci.title);
            t->memo = ci;
            t->hasMemo = 1;
        }
        t->bak = id;
        if (a->bakNext <= id) a->bakNext = id + 1;
        t->bakLen = used;
        t->bakHash = ui_str_hash(text);
        /* the sidecar's own hash is not kept: the next write rebuilds it from
           the sidecar it is about to write, and a mismatch is a write, which
           is the safe half of the two ways it can go */
        t->bakMetaHash = 0;
    }
    ui_live_sync(a);
    a->tabStrip.lastItem = -2;
}