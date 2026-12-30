/* SQLon - ui_action.h
   the commands: tabs, execute, files, scripting, the dispatch. One TU,
   included by ui.h; a section may call what is defined above it. */

/* ---------------------------------------------------------- commands ------ */
NG_MAYBE_UNUSED static int ui_new_tab(sqlo_app* a, const char* text) {
    if (a->nTab >= a->capTab) {
        int cap = a->capTab ? a->capTab * 2 : 4;
        a->tab = (ui_tab*)realloc(a->tab, sizeof(ui_tab) * (size_t)cap);
        memset(a->tab + a->capTab, 0, sizeof(ui_tab) * (size_t)(cap - a->capTab));
        a->capTab = cap;
    }
    ui_tab* t = &a->tab[a->nTab];
    memset(t, 0, sizeof(*t));
    t->set = NULL; t->nSet = 0; t->setShown = -1;
    /* No hot-exit number is claimed here: a tab claims one the first time it
       becomes dirty (ui_bak_write), so a start that reads the unsaved folder
       back finds every number free for the backups it is restoring. */
    sqlo_ed_init(&t->ed, a->txt, dat_db_dialect(&ui_db(a)));
    t->ed.caretSolid = a->caretSolid;   /* the blink is a property of the run, not of the tab */
    /* an untouched tab still carries the run's font (Ctrl+-), not a default of
       its own */
    if (a->fontEm && a->fontEm != t->ed.em) { t->ed.em = a->fontEm; sqlo_ed_metrics(&t->ed); }
    /* A new tab starts on the connection in front of it, not on the first one. */
    t->live = a->nLive ? a->curLive : -1;
    /* The linter's schema rules read this tab's connection's tree - the same
       tree the explorer shows. A tab made before its connection's tree is
       loaded carries NULL, and the build re-points it when it arrives. */
    if (t->live >= 0 && t->live < a->nLive && a->live[t->live].root)
        sqlo_ed_set_catalog(&t->ed, a->live[t->live].root);
    snprintf(t->title, sizeof(t->title), "SQLQuery%d", a->nTab + 1);
    if (text && *text) { sqlo_ed_set_text(&t->ed, text); ui_tab_dirty(a, t); }
    a->cur = a->nTab;
    a->nTab++;
    return a->cur;
}
NG_MAYBE_UNUSED static void ui_close_tab(sqlo_app* a, int i) {
    if (i < 0 || i >= a->nTab) return;
    /* A batch close's protected tab (Close Other Tabs) steps down with the tabs
       before it: the queue promises every tab but that one, and the tab the
       promise is for moves when a tab in front of it goes. A walk without a
       protected tab (closeAllKeep -1) never touches it here. */
    if (a->closeAllNext >= 0 && i < a->closeAllKeep) a->closeAllKeep--;
    sqlo_ed_free(&a->tab[i].ed);
    dat_results_free(a->tab[i].set, a->tab[i].nSet);
    free(a->tab[i].set); a->tab[i].set = NULL; a->tab[i].nSet = 0;
    for (int k = i; k + 1 < a->nTab; k++) a->tab[k] = a->tab[k + 1];
    a->nTab--;
    if (a->cur >= a->nTab) a->cur = a->nTab - 1;
    /* whichever tab is left is now the one in front, so the editor is aimed at that
       tab's connection rather than the closed one's. Synced unconditionally, and
       that is the point: a front tab with no connection of its own must aim the
       editor at the none-slot, and a session with no tabs at all at nothing - a
       conditional sync would leave the closed tab's connection in front of an
       unconnected tab, and the query typed there would run on a connection the
       person is not looking at. */
    ui_live_sync(a);
    /* the tab at that index is now a different tab, so the row re-shows what is
       current rather than leaving it under the arrow it slid past */
    a->tabStrip.lastItem = -2;
    ui_grid_view_reset(a);
}
NG_MAYBE_UNUSED static void ui_sql_refresh(sqlo_app* a);
NG_MAYBE_UNUSED static int ui_sql_changes_catalog(const char* sql, int dialect);

NG_MAYBE_UNUSED static void ui_execute(sqlo_app* a) {
    ui_tab* t = ui_cur(a);
    if (!t) return;
    if (!ui_db(a).connected) {
        /* A tab that remembers a connection opens it itself: the Connect form
           opens pre-filled with what the tab remembers, and the query waits for
           the answer - or, when no password is wanted, the connection opens and
           the query runs at once. A tab with nothing remembered keeps the old
           answer. */
        if (t->hasMemo) {
            int idx = a->cur;
            int r = ui_memo_connect(a, idx);
            if (r == 1) return;      /* the form is up; execution continues when it is answered */
            if (r < 0) return;       /* refused: the reason is in the Messages pane */
            /* The connection is open. The tab that asked is the one that runs,
               and the tab array is re-read rather than trusted to have stayed
               where it was. */
            ui_tab_select(a, idx);
            t = ui_cur(a);
        } else {
            a->bottomTab = 1;
            ui_msg_add(a, "Not connected. Use Connection > Connect.", 1);
            ui_status(a, "Not connected");
            return;
        }
    }
    const char* sql = sqlo_ed_text(&t->ed);
    /* Not on the stack. See `sets` below. */
    static char sel[NG_SQL_MAXLEN / 4];
    int baseLine = 0;
    /* like SSMS: a selection means "run just this" - and the engine then numbers
       lines from the start of the selection, which the messages must undo */
    if (sqlo_ed_has_sel(&t->ed) && sqlo_ed_sel_text(&t->ed, sel, (int)sizeof(sel)) > 0) {
        sql = sel;
        sqlo_ed_recalc(&t->ed);
        size_t lo = ng_min(t->ed.doc.caret, t->ed.doc.selAnchor);
        baseLine = ed_line_of(&t->ed, (int)lo);
    }
    if (!sql[0]) { ui_status(a, "Nothing to execute"); return; }
    sqlo_ed_set_error_line(&t->ed, -1);

    /* Not on the stack, and neither is the selection buffer above: eight results
       at once is a frame spent inside a call into the engine, which recurses on
       the shape of the query. Static rather than malloc'd because there is no
       answer to give when malloc fails, and the peak is the same either way -
       it just stops being the stack's. One execution at a time is what a console
       is, and nothing re-enters: the rows are moved into the tab (which zeroes
       the source) and everything left over is reset on the way out, so the
       buffer never carries a row between executions. */
    static dat_setlist sets;      /* zeroed by the compiler; clear() no-ops on that */
    dat_sets_clear(&sets);
    double t0 = ng_now_ms();
    /* A batch can end in another database than it started in (USE is one of its
       statements), and the tab is what the toolbar combobox follows: the
       database before the batch runs is remembered so the tab can be told what
       changed. */
    char dbBefore[NG_NAME_MAX];
    snprintf(dbBefore, sizeof dbBefore, "%s", ui_db(a).curDb);
    int n = dat_db_exec(&ui_db(a), sql, &sets);
    double ms = ng_now_ms() - t0;
    if (n < 0) n = 0;
    if (strcmp(dbBefore, ui_db(a).curDb))
        snprintf(t->db, sizeof t->db, "%s", ui_db(a).curDb);
    /* The only way a batch ends before its last statement is a refused allocation,
       and a statement that never ran is the worst thing a console can leave quiet. */
    if (sets.stopped)
        ui_msg_add(a, "The batch stopped early: this program could not hold any more answers from it.", 1);

    /* A re-run replaces the answer. A set nobody can reach is rows still held. */
    dat_results_free(t->set, t->nSet);
    free(t->set);
    t->set = NULL; t->nSet = 0; t->setShown = -1;

    /* The row sets are counted before anything is moved, because they are what the
       results tabs are labelled by: "result 2 of 3" has to be true when it is said. */
    /* The kept answers are bounded (a fixed number of tab nodes); the batch is
       not: extra answers are counted and said aloud rather than kept out of
       reach - an answer with no tab is an answer nobody can ask for. */
    int want = 0, extra = 0;
    for (int i = 0; i < n; i++)
        if (sets.r[i].isResult && !sets.r[i].isError) { if (want < UI_SET_TABS) want++; else extra++; }
    if (want > 0) t->set = (dat_result*)calloc((size_t)want, sizeof(dat_result));

    t->nMsg = 0;
    int shown = 0;
    for (int i = 0; i < n; i++) {
        if (sets.r[i].isError) {
            ui_msg_add(a, sets.r[i].msg[0] ? sets.r[i].msg : "Query error.", 1);
            int ln = sets.r[i].errLine > 0 ? baseLine + sets.r[i].errLine - 1
                                         : dat_db_msg_line(sets.r[i].msg[0] ? sets.r[i].msg : 0, baseLine);
            t->msg[t->nMsg - 1].line = ln;
            if (ln >= 0) sqlo_ed_set_error_line(&t->ed, ln);   /* first one wins */
        } else if (sets.r[i].isResult) {
            if (t->set && shown < want) {
                t->set[shown] = sets.r[i];
                memset(&sets.r[i], 0, sizeof(dat_result));
                t->nSet = shown + 1;
                if (shown == 0) t->setShown = 0;
                char m[NG_MSG_MAX];
                int said = ui_rows_said(&t->set[shown]);
                if (want > 1)
                    snprintf(m, sizeof(m), "(%d row%s returned) - result %d of %d",
                             said, said == 1 ? "" : "s", shown + 1, want);
                else
                    snprintf(m, sizeof(m), "(%d row%s returned)", said, said == 1 ? "" : "s");
                ui_msg_add(a, m, 0);
                shown++;
            } else {
                char m[NG_MSG_MAX];
                snprintf(m, sizeof(m), "(%d row%s returned) - result %d of %d, not kept",
                         sets.r[i].nrows, sets.r[i].nrows == 1 ? "" : "s", i + 1, n);
                /* Two ways an answer is not kept, and they are not the same colour:
                   the row ran out of tabs, or this program ran out of memory. */
                ui_msg_add(a, m, t->set ? 0 : 1);
            }
        } else {
            char m[NG_MSG_MAX];
            if (sets.r[i].msg[0]) snprintf(m, sizeof(m), "%s", sets.r[i].msg);
            else if (sets.r[i].affectedKnown) snprintf(m, sizeof(m), "(%d row%s affected)",
                                                     sets.r[i].rowsAffected, sets.r[i].rowsAffected == 1 ? "" : "s");
            else snprintf(m, sizeof(m), "Command completed successfully.");
            ui_msg_add(a, m, 2);
        }
    }
    if (n == 0) ui_msg_add(a, "The command completed successfully.", 2);
    /* An answer that was not kept is not an error - the statement ran and the
       engine answered; what fell short is the row of tabs. */
    if (extra > 0) {
        char m[NG_MSG_MAX];
        snprintf(m, sizeof(m), "This batch answered %d result sets; the answer row keeps the first %d.",
                 want + extra, want);
        ui_msg_add(a, m, 0);
    }
    /* the explorer must not go stale under you - but a statement that failed
       changed nothing, so a failed CREATE does not earn a reload */
    int failed = 0;
    for (int i = 0; i < n; i++) if (sets.r[i].isError) failed = 1;
    if (!failed && ui_sql_changes_catalog(sql, dat_db_dialect(&ui_db(a)))) ui_sql_refresh(a);
    dat_sets_clear(&sets);

    t->elapsedMs = ms;
    t->ran = 1;
    /* A batch that answered and then failed lands on Messages: the sentence
       saying which statement broke is the part that needs looking at. The answer
       is still one click (or Ctrl+L) away. */
    if (failed)                 a->bottomTab = 1;
    else if (t->nSet > 0)       a->bottomTab = 0;
    else                        a->bottomTab = (t->nMsg > 0) ? 1 : 0;
    a->selRow = a->selCol = -1;
    a->sortCol = 0;
    a->gridDirty = 1;
    ui_grid_clear_widths(a);
    a->gridScrollY = a->gridScrollX = 0;
    a->msgScroll = 0;
    /* Running a query does not move the keyboard: focus stays in the editor;
       Ctrl+L / the mouse take you to the grid when you want it. */
    a->focus = UI_FOCUS_EDITOR;
    int errs = 0;
    for (int i = 0; i < t->nMsg; i++) if (t->msg[i].kind == 1) errs++;
    /* The elapsed time is said once, at the right end of the same bar; the left
       half is the answer sentence, in the same words the result tabs use. */
    char sent[NG_LABEL_MAX];
    if (t->nSet > 0) {
        ui_answer_sentence(t, sent, sizeof sent);
        ui_status(a, "%s%s", sent, errs ? " - the batch also reported an error" : "");
    } else {
        ui_status(a, "%s - %d message%s", errs ? "Query failed" : "Command completed",
                  t->nMsg, t->nMsg == 1 ? "" : "s");
    }
}
/* "Connect" opens the dialog rather than connecting with whatever the last
   connection was. */
NG_MAYBE_UNUSED static void ui_disconnect_slot(sqlo_app* a, int slot) {
    /* One of them, not all of them: a Disconnect means "this one". The toolbar
       says which one is in front; a row's button says which one that row is. */
    if (slot < 0 || slot >= a->nLive) return;
    int n = a->nLive;
    ui_live_close(a, slot);
    if (a->nLive) {
        char line[NG_MSG_MAX];
        snprintf(line, sizeof line, "Disconnected - %d connection%s still open.",
                 n - a->nLive, n - a->nLive == 1 ? "" : "s");
        ui_msg_add(a, line, 0);
    } else {
        ui_msg_add(a, "Disconnected.", 2);
    }
    ui_status(a, a->nLive ? "Disconnected" : "Disconnected - nothing connected");
}
NG_MAYBE_UNUSED static void ui_disconnect(sqlo_app* a) {
    ui_disconnect_slot(a, a->curLive);
}
NG_MAYBE_UNUSED static void ui_sql_refresh(sqlo_app* a) {
    if (!ui_db(a).connected) return;
    /* What was open is recorded before the tree it points into is freed, and
       the builder re-opens it through the connection in front. */
    ui_openlist open; open.n = 0;
    if (ui_root(a)) ui_open_record(ui_root(a), "", &open);
    ui_tree_free(a);                     /* completion points into this tree too */
    /* The rebuild goes through the builder that stamps: the new root is
       cataloged from the connection in front and stamped with its slot all the
       way down - without the stamp, nodes answer for slot zero. */
    ui_tree_build(a, a->curLive, NULL, &open);
}

NG_MAYBE_UNUSED static void ui_refresh(sqlo_app* a) {
    if (!ui_db(a).connected) { ui_status(a, "Not connected"); return; }
    ui_sql_refresh(a);
    /* The rows are new objects now, so nothing stays marked until the user
       marks a row again. */
    a->treeSel = -1;
    ui_status(a, "Object explorer refreshed");
}
/* Refresh answered for the connection the row it was asked from belongs to, and
   that connection alone: this slot's catalog is the one re-read, the other open
   connections' trees are left as they were, and what was open re-opens through
   this slot's own handle - the one builder every tree uses, stamped with this
   slot. The front connection's own refresh (F5, the toolbar) still goes through
   ui_refresh above. */
NG_MAYBE_UNUSED static void ui_refresh_slot(sqlo_app* a, int slot) {
    if (slot < 0 || slot >= a->nLive || !a->live[slot].db.connected) {
        ui_status(a, "Not connected"); return;
    }
    /* The rows below this root are going away, so the completion list and a carry
       that points into them go too - the rule ui_tree_free already follows. */
    ui_carry_clear(a);
    ui_intelli_close(a);
    ui_openlist open; open.n = 0;
    if (a->live[slot].root) ui_open_record(a->live[slot].root, "", &open);
    ui_tree_build(a, slot, NULL, &open);
    /* The rows the selection pointed at are new objects now, when they were this
       connection's; another connection's selection still marks its own row. */
    if (slot == a->curLive) a->treeSel = -1;
    ui_status(a, "Object explorer refreshed");
}
/* Show or hide the system databases under one server node. The state lives on the
   open connection (dat_db), never on the node - a rebuilt node carries no memory
   of its own. Only the connection that was right-clicked changes, and the flag is
   session view state: nothing persists it, a reconnect hides them again. */
NG_MAYBE_UNUSED static void ui_toggle_sysdbs(sqlo_app* a) {
    if (a->treeSel < 0 || a->treeSel >= a->nRow) return;
    dat_obj* o = a->row[a->treeSel];
    if (!o || o->kind != OK_SERVER) return;
    int slot = o->owner;
    if (slot < 0 || slot >= a->nLive) return;
    dat_db* db = &a->live[slot].db;
    if (db->kind != DB_TSQL) return;
    db->showSysDbs = !db->showSysDbs;
    /* The rows below the root are going away, so the completion list and a carry
       that points into them go too - the rule ui_tree_free already follows. */
    ui_carry_clear(a);
    ui_intelli_close(a);
    /* What was open stays open where the rebuild can re-ask for it: the builder
       re-opens the recorded branches through this slot's own connection, never
       through another connection's catalog. */
    ui_openlist open; open.n = 0;
    if (a->live[slot].root) ui_open_record(a->live[slot].root, "", &open);
    /* The one builder every tree uses: cataloged from this slot's connection and
       stamped with this slot all the way down, so the nodes below answer for
       this connection and not the one in front. */
    ui_tree_build(a, slot, db->ci.title[0] ? db->ci.title : "Object Explorer", &open);
    /* The rows the selection pointed at are new objects now: nothing stays marked,
       and the next click or key press is what marks one. */
    if (slot == a->curLive) a->treeSel = -1;
    ui_status(a, db->showSysDbs ? "System databases shown" : "System databases hidden");
}

/* Statements that change the catalog: after one, the explorer re-reads without a
   manual Refresh. Only levels already loaded are re-read, so one statement cannot
   turn the catalog into a full scan. The test runs through the real lexer, so
   CREATE inside a string or a comment is not a schema change. */
NG_MAYBE_UNUSED static int ui_sql_changes_catalog(const char* sql, int dialect) {
    static const char* ddl[] = { "CREATE", "ALTER", "DROP", "TRUNCATE", "RENAME" };
    dat_tok tok[192];
    size_t len = strlen(sql), at = 0;
    while (at < len) {
        int n = dat_sql_lex(sql, at, len, dialect, tok, (int)(sizeof tok / sizeof tok[0]));
        if (n <= 0) break;
        for (int i = 0; i < n; i++) {
            if (tok[i].kind != T_WORD) continue;
            int tl = tok[i].b - tok[i].a;
            for (int k = 0; k < (int)(sizeof ddl / sizeof ddl[0]); k++)
                if (tl == (int)strlen(ddl[k]) && ng_ci_eq(sql + tok[i].a, ddl[k], tl)) return 1;
        }
        size_t next = (size_t)tok[n - 1].b;
        if (next <= at) break;                   /* no progress: stop, do not spin */
        at = next;
    }
    return 0;
}
NG_MAYBE_UNUSED static void ui_clip(sqlo_app* a, int act) {
    ui_tab* t = ui_cur(a);
    if (!t) return;
    /* Not on the stack, for the reason given in ui_execute: this is the whole
       query at once. The host copies out of this before the call returns, so
       nothing outlives the frame either way. */
    static char buf[NG_SQL_MAXLEN];
    if (act == ACT_COPY || act == ACT_CUT) {
        /* The keyboard in the messages pane copies the mark there, not the
           query behind it - and cutting is only a copy, because the pane is
           read-only. */
        if (a->focus == UI_FOCUS_MSGS) {
            int n = ui_msg_sel_text(a, t, buf, (int)sizeof(buf));
            if (n <= 0) { ui_status(a, "Nothing selected"); return; }
            sqlo_clip_copy(buf);
            ui_status(a, "Selection copied to the clipboard");
            return;
        }
        int n = sqlo_ed_sel_text(&t->ed, buf, (int)sizeof(buf));
        if (n <= 0) { ui_status(a, "Nothing selected"); return; }
        sqlo_clip_copy(buf);
        if (act == ACT_CUT) { sqlo_ed_delete(&t->ed); ui_tab_dirty(a, t); }
        ui_status(a, act == ACT_CUT ? "Selection cut" : "Selection copied to the clipboard");
        return;
    }
    char* txt = sqlo_clip_paste();
    if (!txt) { ui_status(a, "Clipboard is empty"); return; }
    ng_str s; ng_str_init(&s);
    for (char* p = txt; *p; p++) if (*p != '\r') ng_str_putc(&s, *p);
    free(txt);
    ui_edit_group(a, t, 1);          /* a paste is always one undo step */
    sqlo_ed_insert(&t->ed, ng_str_c(&s), (int)s.len);
    ng_str_free(&s);
    ui_tab_dirty(a, t);
    a->focus = UI_FOCUS_EDITOR;
    ui_status(a, "Pasted from the clipboard");
}
NG_MAYBE_UNUSED static void ui_find_next(sqlo_app* a) {
    ui_tab* t = ui_cur(a);
    if (!t || !a->findF.v[0]) { a->findActive = 1; a->focus = UI_FOCUS_FIND; return; }
    a->findActive = 1;
    int s, e;
    if (sqlo_ed_find(&t->ed, a->findF.v, a->findAt, &s, &e, a->findCase)) {
        t->ed.doc.selAnchor = (size_t)s;
        t->ed.doc.caret = (size_t)e;
        a->findAt = (e > a->findAt) ? e : a->findAt + 1;
        if (a->findAt > (int)t->ed.doc.len) a->findAt = 0;
        sqlo_ed_ensure_visible(&t->ed);
        a->focus = UI_FOCUS_EDITOR;
        ui_status(a, "Found \"%s\"", a->findF.v);
    } else {
        a->findAt = 0;
        ui_status(a, "\"%s\" not found", a->findF.v);
    }
}
/* Does the byte range hold the pattern, under the same case rule the search uses?
   The rule lives in editor.h's ed_bytes_match - the search and the Replace
   button must not fold differently. */
NG_MAYBE_UNUSED static int ed_range_is(const char* doc, int s, int e, const char* needle, int matchCase) {
    return ed_bytes_match(doc, s, e, needle, matchCase);
}
/* Replace the one match that is currently selected, then move to the next.

   A button named Replace must not write over text it never showed as a match:
   the selection has to be the pattern - byte for byte under the case rule - or
   nothing is written and the search walks to the next occurrence instead. */
NG_MAYBE_UNUSED static void ui_replace_one(sqlo_app* a) {
    ui_tab* t = ui_cur(a);
    if (!t || !a->findF.v[0]) { a->findActive = 1; a->focus = UI_FOCUS_FIND; return; }
    a->findActive = 1;
    int s = (int)ng_min(t->ed.doc.caret, t->ed.doc.selAnchor);
    int e = (int)ng_max(t->ed.doc.caret, t->ed.doc.selAnchor);
    if (s == e || !ed_range_is(t->ed.doc.s, s, e, a->findF.v, a->findCase)) {
        /* The search speaks first: ui_find_next writes its own status sentence,
           so a message set before it is lost - the sentence that matters here,
           that nothing was written, comes after. */
        ui_find_next(a);
        ui_status(a, "Nothing selected that matches - jumped to the next one");
        a->focus = UI_FOCUS_REPLACE;   /* the keyboard stays with the person who
                                          pressed Replace */
        return;
    }
    ui_edit_group(a, t, 1);                  /* one replace, one undo step */
    t->ed.doc.selAnchor = (size_t)s; t->ed.doc.caret = (size_t)e;
    ng_doc_insert(&t->ed.doc, a->replF.v, strlen(a->replF.v));
    t->ed.dirty = 1; ui_tab_dirty(a, t);
    a->findAt = s + (int)strlen(a->replF.v);
    /* Where the replacement text itself contains the pattern, the next search starts
       after what was just written rather than inside it, so a replace cannot feed on
       its own output. */
    int s2, e2;
    if (sqlo_ed_find(&t->ed, a->findF.v, a->findAt, &s2, &e2, a->findCase)) {
        t->ed.doc.selAnchor = (size_t)s2; t->ed.doc.caret = (size_t)e2;
        a->findAt = e2;
        sqlo_ed_ensure_visible(&t->ed);
        a->focus = UI_FOCUS_REPLACE;
        ui_status(a, "Replaced - next \"%s\" selected", a->findF.v);
    } else {
        a->focus = UI_FOCUS_REPLACE;
        sqlo_ed_clear_sel(&t->ed);
        ui_status(a, "Replaced - no more \"%s\"", a->findF.v);
    }
}
/* Every remaining match, in one undo step: the group coalesces the run of edits
   into one record, so this is one Ctrl+Z. */
NG_MAYBE_UNUSED static void ui_replace_all(sqlo_app* a) {
    ui_tab* t = ui_cur(a);
    if (!t || !a->findF.v[0]) { a->findActive = 1; a->focus = UI_FOCUS_FIND; return; }
    a->findActive = 1;
    int rl = (int)strlen(a->replF.v);
    ui_edit_group(a, t, 1);
    int at = 0, n = 0, capped = 0;
    for (;;) {
        int s, e;
        if (!sqlo_ed_find(&t->ed, a->findF.v, at, &s, &e, a->findCase)) break;
        t->ed.doc.selAnchor = (size_t)s; t->ed.doc.caret = (size_t)e;
        ng_doc_insert(&t->ed.doc, a->replF.v, (size_t)rl);
        at = s + rl;                       /* past what was just written, never into it */
        if (++n >= UI_REPLACE_MAX) { capped = 1; break; }
    }
    t->ed.dirty = 1; ui_tab_dirty(a, t);
    sqlo_ed_clear_sel(&t->ed);
    a->findAt = 0;
    a->focus = UI_FOCUS_REPLACE;
    if (capped) ui_status(a, "Replaced %d - stopped at %d, the pattern is inside the replacement",
                          n, UI_REPLACE_MAX);
    else if (n)  ui_status(a, "Replaced %d%s \"%s\"", n, n == 1 ? "" : "s", a->findF.v);
    else         ui_status(a, "\"%s\" not found", a->findF.v);
}
NG_MAYBE_UNUSED static void ui_comment(sqlo_app* a) {
    ui_tab* t = ui_cur(a);
    if (!t) return;
    sqlo_ed_toggle_comment(&t->ed);
    ui_tab_dirty(a, t);
}
/* The paths this session has used, newest first, no duplicates; the Open and Save
   box offers them under its text field. Session-only on purpose - a persisted
   list would be one more file to go unreadable or wrong. */
NG_MAYBE_UNUSED static void ui_recent_add(sqlo_app* a, const char* path) {
    if (!path || !path[0]) return;
    char hold[NG_RECENT_LEN];
    for (int i = 0; i < a->nRecent; i++)
        if (dat_path_same(a->recent[i], path)) {     /* used again: it goes to the front,
                                                  which is what "recent" means */
            memcpy(hold, a->recent[i], sizeof hold);
            for (int j = i; j > 0; j--) memcpy(a->recent[j], a->recent[j - 1], sizeof a->recent[0]);
            memcpy(a->recent[0], hold, sizeof hold);
            return;
        }
    if (a->nRecent < NG_RECENT_MAX) a->nRecent++;
    for (int i = a->nRecent - 1; i > 0; i--)
        memcpy(a->recent[i], a->recent[i - 1], sizeof a->recent[0]);
    snprintf(a->recent[0], sizeof a->recent[0], "%s", path);
}

/* Read a file into a new tab. 0 means the tab exists; 1 means nothing was
   created and `err`, if given, holds the sentence that says why. The reason is
   handed to the caller rather than only shown in a message box because the
   caller may be a dialog that has to stay open with the reason inside it. */
NG_MAYBE_UNUSED static int ui_open_file(sqlo_app* a, const char* path, char* err, int errSz) {
    return ui_open_into(a, path, -1, err, errSz);
}

/* The same question with a choice about the tab: `into` >= 0 puts the text in the
   tab named, anything else appends one. The read happens before either, so a
   failure leaves every tab exactly as it was. */
NG_MAYBE_UNUSED static int ui_open_into(sqlo_app* a, const char* path, int into, char* err, int errSz) {
    if (!path || !path[0]) {
        if (err) snprintf(err, errSz, "No file name given.");
        ui_status(a, "No file name given");
        return 1;
    }
    /* One tab per file: a name already open goes to the tab that holds it, since
       with two tabs on one file saving either makes the other a lie. The
       comparison is between the files the names answer to, not the spellings -
       `dat_path_same` folds working directory, `.` and `..`, separator direction
       and case where the platform ignores it, without asking the filesystem
       anything, so it answers about a file that does not exist yet and says "two
       files" about a symlink and its target. Not an error either way: the file
       is in front of you, which is what was asked for. */
    for (int i = 0; i < a->nTab; i++) {
        if (!a->tab[i].path[0] || !dat_path_same(a->tab[i].path, path)) continue;
        ui_tab_select(a, i);
        ui_msg_add(a, "That file was already open; its tab is now in front.", 2);
        ui_status(a, "%s was already open - its tab is in front", path);
        return 0;
    }

    static char buf[NG_SQL_MAXLEN + 1];      /* not on the stack: NG_SQL_MAXLEN is
                                                  the editor's own limit */
    /* Read the file before the tab exists: a name that turns out to be a folder,
       or a file that is not there, must not leave an empty window behind with a
       new number in its title. */
    int used = 0;
    if (dat_file_read(path, buf, sizeof buf, &used)) {
        /* Which line says what: the Messages panel names the file; the status bar
           says what went wrong without the name; the path box, when there is one,
           has the name right above the sentence. */
        char m[NG_MSG_MAX];
        snprintf(m, sizeof m, "Could not read %s - the file is missing, or that name is a folder.",
                 path);
        ui_msg_add(a, m, 1);
        ui_status(a, "Could not read that file - it is missing, or it is a folder");
        if (err) snprintf(err, errSz, "No file to open there - it is missing, or that name is a folder.");
        return 1;
    }
    /* The name outlives the call: `path` is the text field of a dialog this
       function then closes, and closing it clears the box. The name is taken
       first, for the tab and for the list, and the dialog is shut last. */
    char name[NG_PATH_MAX];
    snprintf(name, sizeof name, "%s", path);
    int tab;
    if (into >= 0 && into < a->nTab) {
        tab = into;
        sqlo_ed_set_text(&a->tab[tab].ed, buf);
        ui_tab_select(a, tab);
    } else {
        tab = ui_new_tab(a, buf);
    }
    ui_tab* t = &a->tab[tab];
    snprintf(t->path, sizeof t->path, "%s", name);
    char base[NG_NAME_MAX];
    ng_path_base(name, base, sizeof base);
    char stem[NG_NAME_MAX];
    ng_stem(base, stem, sizeof stem);
    snprintf(t->title, sizeof t->title, "%s", stem);
    t->modified = 0;
    /* The tab's text is the file's text now: the hot-exit backup it carried is a
       copy of work that has been written out, so it is retired. */
    ui_bak_delete(a, t);
    ui_recent_add(a, name);
    ui_msg_add(a, used >= (int)sizeof buf - 1 ? "File opened, but it was truncated." : "File opened.",
               used >= (int)sizeof buf - 1 ? 1 : 2);
    ui_status(a, "Opened %s - %d byte%s%s", name, used, used == 1 ? "" : "s",
              used >= (int)sizeof buf - 1 ? " (truncated at the query limit)" : "");
    a->focus = UI_FOCUS_EDITOR;
    return 0;
}

/* A file named on the command line goes into the tab the app starts with, rather
   than next to it. Only that tab is ever consumed, and only while it is still
   untouched - no path, no bytes, nothing modified - so a second file gets a tab
   of its own and the program cannot overwrite work it was not given. A bad name
   leaves the empty tab alone: the reason goes to the Messages panel and the
   status bar, and the console still starts. */
NG_MAYBE_UNUSED static int ui_open_arg(sqlo_app* a, const char* path, char* err, int errSz) {
    int virgin = a->nTab == 1 && !a->tab[0].path[0] && !a->tab[0].modified &&
                 a->tab[0].ed.doc.len == 0;
    return ui_open_into(a, path, virgin ? 0 : -1, err, errSz);
}

/* Write a tab to a path - everything that saves comes through here. 0 means the
   bytes are there and the tab knows the name; 1 means nothing was written and
   `err` says why, in the sentence the dialog will show. */
NG_MAYBE_UNUSED static int ui_save_file(sqlo_app* a, int tab, const char* path, char* err, int errSz) {
    if (tab < 0 || tab >= a->nTab || !path || !path[0]) {
        if (err) snprintf(err, errSz, "No file name given.");
        return 1;
    }
    ui_tab* t = &a->tab[tab];
    /* The name is copied out before it is copied in: the caller may hand this
       function the tab's own buffer, and snprintf with the same string in and
       out is not safe. */
    char name[NG_PATH_MAX];
    snprintf(name, sizeof name, "%s", path);
    const char* txt = sqlo_ed_text(&t->ed);
    if (dat_file_write(path, txt, strlen(txt))) {
        char m[NG_MSG_MAX];
        snprintf(m, sizeof m, "Could not write %s - the folder is not there, or the file is locked.",
                 path);
        ui_msg_add(a, m, 1);
        ui_status(a, "Could not write it - the folder is not there, or the file is locked");
        if (err) snprintf(err, errSz, "Could not write it - the folder is not there, or the file is locked.");
        return 1;
    }
    snprintf(t->path, sizeof t->path, "%s", name);
    /* The strip names the file the tab holds: a Save As gives the title the stem
       of the file just written. No title in this program is chosen by a person. */
    char base[NG_NAME_MAX]; ng_path_base(name, base, sizeof base);
    ng_stem(base, t->title, sizeof t->title);
    t->modified = 0;
    /* Save As wrote the work out: the hot-exit backup has done its job and is
       retired, so the next start does not offer the tab twice. */
    ui_bak_delete(a, t);
    ui_recent_add(a, name);
    ui_status(a, "Saved %s", name);
    return 0;
}

/* The path box. One dialog answers both questions - "which file do you want to
   read" and "where should this go" - because the widget answering them is the
   same. Seeding matters as much as the box: Save arrives with the tab's own path
   or a name for it; Open arrives empty, and a box that starts full invites Enter
   on something not meant. */
NG_MAYBE_UNUSED static void ui_modal_open_path(sqlo_app* a, int ask, const char* path) {
    ui_modal* m = &a->modal;
    m->kind = MODAL_PATH;
    /* the kind changed - the connect form's Browse button lands here mid-form:
       its pill windows go quiet with the form, the way the gate's kind guards
       read them (libs/ui/ui_anim_pool.h) */
    ui_anim_stop_range(UI_ANIM_SEG_C0, UI_ANIM_SEG_O2);
    /* the path box is an opener of its own (it seeds the field and the offers
       the generic one does not), so it starts the grow-from-center ramp here
       too - the one place every dialog passes through is the paint. */
    ng_expand_start(&m->anim, a->nowMs);
    ui_anim_reg(UI_ANIM_MODAL, a->nowMs, NG_POPUP_EXPAND_MS);
    m->ask = ask;
    m->tab = a->cur;
    m->sel = 0; m->def = 0; m->nbtn = 2;
    /* Two buttons either way, and the writing question's buttons are the save
       pair: the box is being asked for a name to write, whoever the writer is. */
    const ui_menuitem* mi = (ask == PATH_ASK_OPEN) ? ui_modal_openbtn : ui_modal_save;
    for (int i = 0; i < m->nbtn; i++) {
        m->act[i] = mi[i].act;
        snprintf(m->label[i], sizeof m->label[i], "%s", mi[i].label);
    }
    snprintf(m->q, sizeof m->q, "%s",
             ask == PATH_ASK_OPEN ? "Open a query file" : "Save query to file");
    m->sub[0] = m->sub2[0] = 0;
    m->err[0] = 0;
    m->nF = UI_MODAL_MAXF;
    char seed[NG_PATH_MAX];
    seed[0] = 0;
    if (path && path[0]) snprintf(seed, sizeof seed, "%s", path);
    else if (ask == PATH_ASK_SAVE) {
        ui_tab* t = (a->cur >= 0 && a->cur < a->nTab) ? &a->tab[a->cur] : NULL;
        if (t && t->path[0]) snprintf(seed, sizeof seed, "%s", t->path);
        /* the tab's own name, without an extension: ui_path_apply is the one
           place that decides a query file ends in .sql, and a dialog that guesses
           it as well turns a twice-decided name into "notes.sql.sql" */
        else if (t) snprintf(seed, sizeof seed, "%s", t->title);
    }
    ui_form_field_init(a, F_FILE, "Path", seed, 0);
    /* A name that is there is selected, exactly as a rename selects it: whatever
       is typed replaces it. An empty box is not given a selection: an empty range
       would leave the first character typed sitting there selected, so the second
       character would eat it. */
    if (m->f[F_FILE].v[0]) m->f[F_FILE].a0 = 0;
    m->foc = F_FILE; m->defF = F_FILE;
    m->nRec = 0;
    if (ask == PATH_ASK_OPEN)
        for (int i = 0; i < a->nRecent && m->nRec < UI_RECENT_MAX; i++) m->rec[m->nRec++] = i;
    m->selRec = -1;
    m->recHot = -1;   /* no offer row is lit until a move says so (ui_mouse_move
                        compares against it; record 0 is a real row, so the
                        "nothing yet" answer has to be one record 0 is not) */
    ui_intelli_close(a);
    ui_ctx_close(a);
    ui_close_menu(a);
    a->focus = UI_FOCUS_NONE;
}

/* The answer, whoever produced it: typed into the box, clicked from a recent
   path, or named by the operating system's own picker. `path` is in and out -
   a name written without an extension gets one here, the one place that decides
   a query file ends in .sql. Returns 0 when the file was read or written, 1 with
   `err` holding the reason when it was not.

   Separate from the box because the box is not part of every answer: the picker
   hands back a name and the file action follows. */
NG_MAYBE_UNUSED static int ui_path_answer(sqlo_app* a, int ask, int tab,
                                            char* path, int pathSz,
                                            char* err, int errSz) {
    if (ask == PATH_ASK_OPEN)
        /* the caller's buffer is read here, before anything can close over it */
        return ui_open_file(a, path, err, errSz);
    size_t l = strlen(path);
    /* A name with no room left for ".sql" is written under the name it has rather
       than clipped to make room: half a path names a different file. */
    if (l >= 4 && strcmp(path + l - 4, ".sql") && (int)l + 5 <= pathSz)
        snprintf(path + l, (size_t)(pathSz - (int)l), ".sql");
    return ui_save_file(a, tab, path, err, errSz);
}

/* Take the box as an answer. On failure the dialog stays open with the reason in
   it and the text still in the field - the same rule the connect form follows,
   and for the same reason: the name that was typed is the thing to correct. */
NG_MAYBE_UNUSED static void ui_path_apply(sqlo_app* a) {
    ui_modal* m = &a->modal;
    if (m->kind != MODAL_PATH) return;
    char path[NG_PATH_MAX];
    snprintf(path, sizeof path, "%s", m->f[F_FILE].v);
    ui_trim(path);
    if (!path[0]) {
        snprintf(m->err, sizeof m->err,
                 m->ask == PATH_ASK_SAVE ? "Name the file to write." : "Name the file to open.");
        m->foc = F_FILE; m->selRec = -1;
        return;
    }
    if (ui_path_answer(a, m->ask, m->tab, path, (int)sizeof path, m->err, sizeof m->err)) {
        m->foc = F_FILE; m->selRec = -1;
        return;
    }
    /* The unsaved question's Save As wrote the file: read the pending answer
       before the box goes - the tab is clean now and its copy is retired, so
       the question is answered and the tab closes. A Save As that came from the
       menu, not from the question, has no pending answer and closes nothing. */
    int closeTab = a->closeTab;
    a->closeTab = -1;
    ui_modal_close(a);
    if (closeTab >= 0 && closeTab < a->nTab) {
        ui_try_close_tab(a, closeTab);
        /* A batch close waiting on this Save As resumes at the same index -
           the tab that was asked about is gone, and the next tab took its
           place. A menu Save As has no pending answer and wakes no walk. */
        if (a->closeAllNext >= 0) ui_close_all_step(a);
    }
}

/* The operating system's own picker, when the host has one. The path it hands
   back goes through the same apply as a typed one, so there is exactly one code
   path that opens or writes a file, whoever named it. */
/* The picker named a file. Nothing else about a pick differs from a typed name,
   so it goes to the same answer, and no path box is opened: the name is not in
   question, and a box opened afterwards takes its question from wherever the
   last dialog left it.

   A refusal does open the box, seeded with the name the picker gave and the
   reason under it, asking the question the picker was asked. */
NG_MAYBE_UNUSED static void ui_path_picked(sqlo_app* a, int ask, const char* path) {
    char io[NG_PATH_MAX];
    snprintf(io, sizeof io, "%s", path ? path : "");
    ui_trim(io);
    if (!io[0]) return;                    /* nothing was named: nothing to do */
    char err[NG_MSG_MAX];
    err[0] = 0;
    int tab = (a->cur >= 0 && a->cur < a->nTab) ? a->cur : 0;
    if (!ui_path_answer(a, ask, tab, io, (int)sizeof io, err, sizeof err)) {
        /* The unsaved question's Save As wrote the file through the shell: the
           pending answer is read before anything else goes, and the tab - clean
           now, its copy retired - closes with the question answered. */
        int closeTab = a->closeTab;
        a->closeTab = -1;
        /* Closed, if a box is open: the first name may have been refused and the
           person tried the shell again - leaving the refusal up after the second
           name worked would show a refusal of a name that has been written. */
        if (a->modal.kind == MODAL_PATH) ui_modal_close(a);
        if (closeTab >= 0 && closeTab < a->nTab) {
            ui_try_close_tab(a, closeTab);
            /* as in ui_path_apply: the batch close waiting on this Save As
               resumes where the written file left off. */
            if (a->closeAllNext >= 0) ui_close_all_step(a);
        }
        return;
    }
    ui_modal_open_path(a, ask, io);
    snprintf(a->modal.err, sizeof a->modal.err, "%s", err);
    a->modal.foc = F_FILE;
}

NG_MAYBE_UNUSED static void ui_path_native(sqlo_app* a, int ask) {
    char io[NG_PATH_MAX];
    io[0] = 0;
    ui_tab* t = (a->cur >= 0 && a->cur < a->nTab) ? &a->tab[a->cur] : NULL;
    if (t && t->path[0]) snprintf(io, sizeof io, "%s", t->path);
    else if (ask == PATH_ASK_SAVE && t) snprintf(io, sizeof io, "%s", t->title);
    /* Recorded as asked, because the shell's dialog belongs to the operating
       system and cannot be screenshotted - what can be pinned is the question
       this program put to it. */
    snprintf(a->pickSeed, sizeof a->pickSeed, "%s", io);
    int r = sqlo_path_pick(ask == PATH_ASK_OPEN ? SQLO_PICK_OPEN : SQLO_PICK_SAVE,
                           ask == PATH_ASK_OPEN ? "Open a query file" : "Save query to file",
                           io, io, (int)sizeof io);
    if (r == 1) { ui_path_picked(a, ask, io); return; }
    /* The search was given up on: nothing is written, and the tab the unsaved
       question asked about stays open with its work and its copy. A batch close
       waiting on that Save As ends here too - the queue cannot walk past a tab
       the person kept. */
    if (r == 0) { a->closeTab = -1; a->closeAllNext = -1; a->closeAllKeep = -1; }
    /* No shell to ask on this build (or a name too long to hold): the caller
       draws its own box. It seeds itself - Save keeps the name the tab already
       has, Open starts empty: "which file do you want" is not "which file do you
       have". */
    if (r < 0) ui_modal_open_path(a, ask, ask == PATH_ASK_SAVE ? io : NULL);
}

/* The grid's view state belongs to the result set on screen, not to the window:
   switching tabs resets it, so a sort set in one tab never rides over into the
   next with the arrow drawn on a column nobody clicked. */
NG_MAYBE_UNUSED static void ui_grid_view_reset(sqlo_app* a) {
    a->sortCol = 0; a->sortDir = 1;
    a->selRow = a->selCol = -1;
    a->gridScrollX = a->gridScrollY = 0;
    a->dragCol = -1;
    a->gridDirty = 1;
}
NG_MAYBE_UNUSED static void ui_script_selected(sqlo_app* a) {
    if (a->treeSel < 0 || a->treeSel >= a->nRow) { ui_status(a, "Select an object in Object Explorer first"); return; }
    dat_obj* o = a->row[a->treeSel];
    if (o->kind != OK_TABLE && o->kind != OK_VIEW) { ui_status(a, "Only tables and views can be scripted"); return; }
    /* Every generated script opens a tab of its own, never the one in front: the
       script is about the marked object, and it gets a window bound to that
       object's connection, whatever tab was typing. */
    ui_tab* t = ui_new_tab_slot(a, ui_owner_slot(a, o));
    if (!t) return;
    ng_str q; ng_str_init(&q);
    /* The dialect is the table's connection's, not the one in front: the script
       names this table's objects and TOP's spelling is that server's. The tab it
       lands in was just bound to the same owner, so the text and the window it
       runs in are written by one connection. */
    dat_db* ask = ui_owner_db(a, o);
    dat_db_sql_select_top(&q, o->database, o->schema, o->name, dat_db_dialect(ask), 100);
    dat_sql_case(&q, a->optCase, dat_db_dialect(ask));
    sqlo_ed_set_text(&t->ed, ng_str_c(&q));
    ng_str_free(&q);
    ui_tab_dirty(a, t);
    a->focus = UI_FOCUS_EDITOR;
    ui_status(a, "Scripted SELECT for %s", o->name);
}
NG_MAYBE_UNUSED static void ui_about(sqlo_app* a) {
    ui_msg_add(a, "SQLon - a small, fast SQL editor", 0);
    /* the renderer this binary was compiled with (SQLO_GPU_D3D11 is the
       Windows default; everything else is the OpenGL backend) */
#if defined(SQLO_GPU_D3D11)
    ui_msg_add(a, "Direct3D 11, RGFW, stb_truetype, SQLite"
#else
    ui_msg_add(a, "OpenGL 3.3 core, RGFW, stb_truetype, SQLite"
#endif
#ifdef DAT_WITH_TDS
                  ", FreeTDS"
#endif
                  , 0);
    a->bottomTab = 1;
    ui_status(a, "SQLon");
}
NG_MAYBE_UNUSED static void ui_help(sqlo_app* a) {
    ui_msg_add(a, "Ctrl+R executes, Ctrl+F finds, F5 refreshes the explorer.", 0);
    ui_msg_add(a, "Drag a word in the editor to select it; double-click selects the word.", 0);
    ui_msg_add(a, "Click a column header to sort the result grid.", 0);
    a->bottomTab = 1;
}
/* "Script Select..." and the row button's top-1000: the text opens in a new
   query window rather than writing into the one being typed in. The menu's four
   statement rows and the clipboard door ride through here. */
NG_MAYBE_UNUSED static void ui_script_table_as(sqlo_app* a, int kind) {
    if (a->treeSel < 0 || a->treeSel >= a->nRow) return;
    dat_obj* o = a->row[a->treeSel];
    /* Columns are lazy: a table that was never expanded still scripts, so the
       columns are asked for here and now. The loaded flag lives on the node, the
       answer lives on a server - a flag cleared before the ask covers both the
       never-expanded and the asked-through-another-connection cases, and the ask
       goes to the node's owner, not whichever connection is in front. */
    /* The table's own connection, named once: the columns are asked through it, the
       script is written in its dialect, and the window the script lands in rides
       it. The connection in front is not consulted. */
    dat_db* ask = ui_owner_db(a, o);
    const dat_obj* cols = dat_script_cols(o);
    if (!cols || cols->nchild == 0) {
        o->loaded = 0;
        dat_db_expand(ask, o);
    }
    ng_str q; ng_str_init(&q);
    dat_db_sql_script_as(&q, o, kind, dat_db_dialect(ask));
    dat_sql_case(&q, a->optCase, dat_db_dialect(ask));
    ui_tab* t = ui_new_tab_slot(a, ui_owner_slot(a, o));
    if (t) { sqlo_ed_set_text(&t->ed, ng_str_c(&q)); ui_tab_dirty(a, t); }
    ng_str_free(&q);
    static const char* names[] = { "SELECT", "INSERT", "UPDATE", "DELETE",
                                   "SELECT TOP 100", "SELECT (all rows)" };
    ui_status(a, "Scripted %s for %s in a new query window", names[kind], o->name);
}

/* A statement shape from the Tables folder, where nothing is named yet. The prompts the
   template leaves behind are each one word, so the person fills them in by double-clicking
   one and typing over it - which is the reason they are spelled with underscores. */
NG_MAYBE_UNUSED static void ui_table_template(sqlo_app* a, int kind) {
    ng_str q; ng_str_init(&q);
    dat_db_sql_template(&q, kind);
    /* The template's words are the same in both dialects, so the case pass reads
       the TSQL keyword list; the _word_ placeholders inside are the template's
       own slot names and dat_sql_case leaves them alone. */
    dat_sql_case(&q, a->optCase, NG_DIALECT_TSQL);
    /* The shape is generic, but the window it lands in is the Tables folder row's
       answer: the folder's own connection, not the one in front. A folder with no live
       connection of its own falls back to the front, as before. */
    const dat_obj* o = (a->treeSel >= 0 && a->treeSel < a->nRow) ? a->row[a->treeSel] : NULL;
    ui_tab* t = ui_new_tab_slot(a, ui_owner_slot(a, o));
    if (t) { sqlo_ed_set_text(&t->ed, ng_str_c(&q)); ui_tab_dirty(a, t); }
    ng_str_free(&q);
    static const char* names[] = { "CREATE TABLE", "UPDATE", "DROP TABLE" };
    ui_status(a, "%s template in a new query window", names[kind]);
}

/* "Script Select..." and its siblings, to the clipboard instead of to a tab: the
   same bytes ui_script_table_as would put in a window. No tab opens - the
   clipboard is the whole answer. The row under the pointer is the selected row,
   and the columns are asked for lazily exactly as ui_script_table_as asks them,
   so the two doors cannot answer with different text. */
NG_MAYBE_UNUSED static void ui_script_to_clip(sqlo_app* a, int kind) {
    if (a->treeSel < 0 || a->treeSel >= a->nRow) {
        ui_status(a, "Select an object in Object Explorer first"); return;
    }
    dat_obj* o = a->row[a->treeSel];
    if (o->kind != OK_TABLE && o->kind != OK_VIEW) {
        ui_status(a, "Only tables and views can be scripted"); return;
    }
    dat_db* ask = ui_owner_db(a, o);
    const dat_obj* cols = dat_script_cols(o);
    if (!cols || cols->nchild == 0) {
        o->loaded = 0;
        dat_db_expand(ask, o);
    }
    ng_str q; ng_str_init(&q);
    dat_db_sql_script_as(&q, o, kind, dat_db_dialect(ask));
    dat_sql_case(&q, a->optCase, dat_db_dialect(ask));
    sqlo_clip_copy(ng_str_c(&q));
    ng_str_free(&q);
    static const char* names[] = { "SELECT", "INSERT", "UPDATE", "DELETE" };
    ui_status(a, "Copied %s script for %s", names[kind], o->name);
}

/* Programmability's four items, both objects and both doors: a fresh CREATE
   skeleton, or - for Modify - the object's definition asked of the server, with
   the skeleton and one explanatory comment line standing in when the server has
   nothing to give (permissions, or a generation that does not answer the query).
   A folder (New) takes the skeleton as it stands, an object (Modify) asks for its
   definition first. The window the text lands in rides the row's own connection. */
NG_MAYBE_UNUSED static void ui_programmability(sqlo_app* a, int modify, int toClip) {
    if (a->treeSel < 0 || a->treeSel >= a->nRow) {
        ui_status(a, "Select an object in Object Explorer first"); return;
    }
    dat_obj* o = a->row[a->treeSel];
    if (o->kind != OK_PROC && o->kind != OK_FUNC &&
        o->kind != OK_PROCS && o->kind != OK_FUNCS) {
        ui_status(a, "Only stored procedures and functions can be scripted"); return;
    }
    int isFunc = (o->kind == OK_FUNC || o->kind == OK_FUNCS);
    int tmpl = isFunc ? SQL_TMPL_FUNC : SQL_TMPL_PROC;
    ng_str q; ng_str_init(&q);
    int got = 0;
    if (modify && (o->kind == OK_PROC || o->kind == OK_FUNC))
        got = dat_db_object_definition(ui_owner_db(a, o), o, &q);
    if (!got) {
        /* The server gave nothing to read: the skeleton stands in, and - for a
           Modify - says so in one comment line over its own head. */
        if (modify) dat_db_sql_modify_fallback(&q, tmpl);
        else dat_db_sql_template(&q, tmpl);
        /* the skeleton only: a definition the server answered with is the person's
           own text and keeps the case it was written in */
        dat_sql_case(&q, a->optCase, NG_DIALECT_TSQL);
    }
    if (toClip) {
        sqlo_clip_copy(ng_str_c(&q));
        if (modify && got)   ui_status(a, "Copied the definition of %s", o->name);
        else if (modify)     ui_status(a, "Copied a skeleton for %s - the server had no definition", o->name);
        else                 ui_status(a, "Copied a new %s", isFunc ? "user defined function" : "stored procedure");
    } else {
        ui_tab* t = ui_new_tab_slot(a, ui_owner_slot(a, o));
        if (t) { sqlo_ed_set_text(&t->ed, ng_str_c(&q)); ui_tab_dirty(a, t); }
        if (modify && got)   ui_status(a, "The definition of %s in a new query window", o->name);
        else if (modify)     ui_status(a, "No definition for %s; a fresh skeleton is in a new query window", o->name);
        else                 ui_status(a, "A new %s is in a new query window", isFunc ? "user defined function" : "stored procedure");
    }
    ng_str_free(&q);
}

/* "Script Alter Table..." / "Script Alter View...": the ALTER door, both
   destinations. A table's ALTER is a shape - SQL Server stores no definition
   text for a table - so the script is the table's name under ALTER TABLE with
   its current columns commented out underneath, the columns asked for lazily
   through the table's own connection. A view's ALTER is its definition: the same
   fetch the Modify door rides (sp_helptext on SQL Server, sqlite_master on
   SQLite), rewritten ALTER VIEW over the body, with a fresh skeleton over the
   head when the server has nothing to give. */
NG_MAYBE_UNUSED static void ui_script_alter(sqlo_app* a, int toClip) {
    if (a->treeSel < 0 || a->treeSel >= a->nRow) {
        ui_status(a, "Select an object in Object Explorer first"); return;
    }
    dat_obj* o = a->row[a->treeSel];
    if (o->kind != OK_TABLE && o->kind != OK_VIEW) {
        ui_status(a, "Only tables and views can be scripted"); return;
    }
    dat_db* ask = ui_owner_db(a, o);
    ng_str q; ng_str_init(&q);
    int got = 1;
    if (o->kind == OK_VIEW) {
        got = dat_db_object_definition(ask, o, &q);
        if (!got) dat_db_sql_view_alter_fallback(&q, o, dat_db_dialect(ask));
    } else {
        const dat_obj* cols = dat_script_cols(o);
        if (!cols || cols->nchild == 0) {
            o->loaded = 0;
            dat_db_expand(ask, o);
        }
        dat_db_sql_alter_table(&q, o, dat_db_dialect(ask));
        dat_sql_case(&q, a->optCase, dat_db_dialect(ask));
    }
    if (toClip) {
        sqlo_clip_copy(ng_str_c(&q));
        if (o->kind == OK_TABLE) ui_status(a, "Copied the ALTER shape for %s", o->name);
        else if (got)            ui_status(a, "Copied the ALTER of %s", o->name);
        else                     ui_status(a, "Copied a skeleton for %s - the server had no definition", o->name);
    } else {
        ui_tab* t = ui_new_tab_slot(a, ui_owner_slot(a, o));
        if (t) { sqlo_ed_set_text(&t->ed, ng_str_c(&q)); ui_tab_dirty(a, t); }
        if (o->kind == OK_TABLE) ui_status(a, "Scripted the ALTER shape for %s in a new query window", o->name);
        else if (got)            ui_status(a, "The ALTER of %s in a new query window", o->name);
        else                     ui_status(a, "No definition for %s; a fresh skeleton is in a new query window", o->name);
    }
    ng_str_free(&q);
}

/* "Script Create Table...": the table's own CREATE TABLE, both destinations.
   The same lazy column ask the ALTER row makes, and the same generator both
   doors write: dat_db_sql_create over the table's own target. Tables only: a
   view's door is the ALTER row's. */
NG_MAYBE_UNUSED static void ui_script_create(sqlo_app* a, int toClip) {
    if (a->treeSel < 0 || a->treeSel >= a->nRow) {
        ui_status(a, "Select an object in Object Explorer first"); return;
    }
    dat_obj* o = a->row[a->treeSel];
    if (o->kind != OK_TABLE) {
        ui_status(a, "Only tables can be scripted as a CREATE TABLE"); return;
    }
    dat_db* ask = ui_owner_db(a, o);
    const dat_obj* cols = dat_script_cols(o);
    if (!cols || cols->nchild == 0) {
        o->loaded = 0;
        dat_db_expand(ask, o);
    }
    ng_str q; ng_str_init(&q);
    dat_db_sql_create(&q, o, dat_db_dialect(ask));
    dat_sql_case(&q, a->optCase, dat_db_dialect(ask));
    if (toClip) {
        sqlo_clip_copy(ng_str_c(&q));
        ui_status(a, "Copied the CREATE TABLE for %s", o->name);
    } else {
        ui_tab* t = ui_new_tab_slot(a, ui_owner_slot(a, o));
        if (t) { sqlo_ed_set_text(&t->ed, ng_str_c(&q)); ui_tab_dirty(a, t); }
        ui_status(a, "The CREATE TABLE for %s in a new query window", o->name);
    }
    ng_str_free(&q);
}

NG_MAYBE_UNUSED static const char* ui_cell(sqlo_app* a, int row, int col) {
    ui_tab* t = ui_cur(a);
    if (!t || row < 0 || col < 1 || row >= ui_set(t)->nrows || col > ui_set(t)->ncols) return NULL;
    return ui_set(t)->cell[(size_t)row * ui_set(t)->ncols + (col - 1)];
}

/* The editor's text size, changed while running.

   The steps are the sizes the mono face is actually baked at: the text layer
   draws *some* glyph for any request (find_size() picks the nearest), so a
   control putting a number on screen must not offer numbers it cannot draw. The
   size is the window's rather than the tab's, and ui_new_tab hands it to
   whatever opens next. */
NG_MAYBE_UNUSED static void ui_font_set(sqlo_app* a, int em, const char* said) {
    if (em == a->fontEm) { ui_status(a, "%s", said); return; }
    a->fontEm = em;
    for (int i = 0; i < a->nTab; i++) {
        a->tab[i].ed.em = em;
        sqlo_ed_metrics(&a->tab[i].ed);       /* row height, character width, gutter */
        sqlo_ed_ensure_visible(&a->tab[i].ed);
    }
    /* the results grid does not follow - it is a grid of the engine's rows, not
       the query text - so the sentence says which of the two panels changed */
    ui_status(a, "%s", said);
}
NG_MAYBE_UNUSED static void ui_font_step(sqlo_app* a, int dir) {
    char said[96];
    int em = ng_text_step_size(a->txt, NG_FONT_MONO, a->fontEm, dir);
    if (em == a->fontEm)
        snprintf(said, sizeof said, "editor font is already %d px, the %s the text is drawn at",
                 em, dir > 0 ? "largest size" : "smallest size");
    else snprintf(said, sizeof said, "editor font %d px", em);
    ui_font_set(a, em, said);
}
NG_MAYBE_UNUSED static void ui_font_reset(sqlo_app* a) {
    char said[96];
    int em = NG_EDITOR_FONT_SIZE;
    snprintf(said, sizeof said, em == a->fontEm ? "editor font is already %d px"
                                                : "editor font back to %d px", em);
    ui_font_set(a, em, said);
}

NG_MAYBE_UNUSED static void ui_action(sqlo_app* a, int act) {
    ui_tab* t = ui_cur(a);
    switch (act) {
        case ACT_FONT_BIGGER:   ui_font_step(a, +1); break;
        case ACT_FONT_SMALLER:  ui_font_step(a, -1); break;
        case ACT_FONT_DEFAULT:  ui_font_reset(a); break;
        case ACT_NEW_QUERY:     ui_new_tab(a, NULL); ui_status(a, "New query window"); break;
        case ACT_SCRIPT_SEL:    ui_script_table_as(a, SQL_SCRIPT_SELECT); break;
        case ACT_SCRIPT_INS:    ui_script_table_as(a, SQL_SCRIPT_INSERT); break;
        case ACT_SCRIPT_UPD:    ui_script_table_as(a, SQL_SCRIPT_UPDATE); break;
        case ACT_SCRIPT_DEL:    ui_script_table_as(a, SQL_SCRIPT_DELETE); break;
        case ACT_SCRIPT_SEL_CLIP: ui_script_to_clip(a, SQL_SCRIPT_SELECT); break;
        case ACT_SCRIPT_INS_CLIP: ui_script_to_clip(a, SQL_SCRIPT_INSERT); break;
        case ACT_SCRIPT_UPD_CLIP: ui_script_to_clip(a, SQL_SCRIPT_UPDATE); break;
        case ACT_SCRIPT_DEL_CLIP: ui_script_to_clip(a, SQL_SCRIPT_DELETE); break;
        case ACT_NEW_PROC_TAB:  ui_programmability(a, 0, 0); break;
        case ACT_NEW_PROC_CLIP: ui_programmability(a, 0, 1); break;
        case ACT_MOD_PROC_TAB:  ui_programmability(a, 1, 0); break;
        case ACT_MOD_PROC_CLIP: ui_programmability(a, 1, 1); break;
        case ACT_NEW_FUNC_TAB:  ui_programmability(a, 0, 0); break;
        case ACT_NEW_FUNC_CLIP: ui_programmability(a, 0, 1); break;
        case ACT_MOD_FUNC_TAB:  ui_programmability(a, 1, 0); break;
        case ACT_MOD_FUNC_CLIP: ui_programmability(a, 1, 1); break;
        case ACT_SCRIPT_ALT_TAB:  ui_script_alter(a, 0); break;
        case ACT_SCRIPT_ALT_CLIP: ui_script_alter(a, 1); break;
        case ACT_SCRIPT_CREATE_TAB:  ui_script_create(a, 0); break;
        case ACT_SCRIPT_CREATE_CLIP: ui_script_create(a, 1); break;
        /* the row's SELECT to the clipboard: the same builder the eye button
           writes; no tab opens */
        case ACT_COPY_SCRIPT: {
            if (a->treeSel < 0 || a->treeSel >= a->nRow) {
                ui_status(a, "Select an object in Object Explorer first"); break;
            }
            dat_obj* o = a->row[a->treeSel];
            if (o->kind != OK_TABLE && o->kind != OK_VIEW) {
                ui_status(a, "Only tables and views can be scripted"); break;
            }
            ng_str q; ng_str_init(&q);
            ui_table_script_text(a, &q, o);
            sqlo_clip_copy(ng_str_c(&q));
            ng_str_free(&q);
            ui_status(a, "Copied script for %s", o->name);
            break;
        }
        /* A greyed connection in the explorer: which one is decided by the row
           under the pointer - the selected row when the menu is open, the same
           rule the table items use. */
        case ACT_OFF_CONNECT: {
            int i = ui_off_index(a, (a->treeSel >= 0 && a->treeSel < a->nRow) ? a->row[a->treeSel] : NULL);
            if (i >= 0) ui_off_open(a, i);
            break;
        }
        case ACT_OFF_FORGET: {
            int i = ui_off_index(a, (a->treeSel >= 0 && a->treeSel < a->nRow) ? a->row[a->treeSel] : NULL);
            if (i >= 0) { ui_conn_remove(a, i); a->treeDirty = 1; }
            break;
        }
        case ACT_TMPL_CREATE:   ui_table_template(a, SQL_TMPL_CREATE); break;
        case ACT_TMPL_UPDATE:   ui_table_template(a, SQL_TMPL_UPDATE); break;
        case ACT_TMPL_DROP:     ui_table_template(a, SQL_TMPL_DROP); break;
        case ACT_SORT_ASC:      ui_grid_sort_dir(a, a->selCol, 1); break;
        case ACT_SORT_DESC:     ui_grid_sort_dir(a, a->selCol, -1); break;
        case ACT_COPY_CELL: {
            const char* c = ui_cell(a, a->selRow, a->selCol);
            if (c) { sqlo_clip_copy(c); ui_status(a, "Copied cell"); }
            break;
        }
        case ACT_COPY_ROW: {
            ui_tab* rt = ui_cur(a);
            if (!rt || a->selRow < 0 || a->selRow >= ui_set(rt)->nrows) break;
            ng_str s; ng_str_init(&s);
            for (int c = 1; c <= ui_set(rt)->ncols; c++) {
                const char* v = ui_cell(a, a->selRow, c);
                if (c > 1) ng_str_putc(&s, '\t');
                if (v) ng_str_puts(&s, v);
            }
            sqlo_clip_copy(ng_str_c(&s));
            ng_str_free(&s);
            ui_status(a, "Copied row");
            break;
        }
        case ACT_COPY_COLNAME: {
            ui_tab* ct = ui_cur(a);
            if (ct && a->selCol >= 1 && a->selCol <= ui_set(ct)->ncols) {
                sqlo_clip_copy(ui_set(ct)->colName[a->selCol - 1]);
                ui_status(a, "Copied column name");
            }
            break;
        }
        case ACT_CLOSE_OTHER: {
            /* The same queue Close All walks, started around the tab in front:
               every tab but that one is in the walk, and the walk is the one
               funnel - a dirty tab is made current and asked, a blank or saved
               one goes in silence, and the answer resumes the walk at the same
               index. The protection is the index of the tab in front; the walk
               steps it down as the tabs before it close, so what stays is the
               tab, not the slot it happened to have when the menu opened. */
            if (a->modal.kind != MODAL_NONE) break;
            int before = a->nTab;
            a->closeAllKeep = (a->cur >= 0 && a->cur < a->nTab) ? a->cur : -1;
            a->closeAllNext = 0;
            ui_close_all_step(a);
            a->gridDirty = 1;
            /* A tab with unsaved text stops the walk with its question open, so
               the count is only the answer when no question stands. */
            if (a->modal.kind != MODAL_NONE)
                ui_status(a, "Closing other tabs: one of them has unsaved text");
            else
                ui_status(a, "Closed %d other tab%s", before - a->nTab,
                           (before - a->nTab) == 1 ? "" : "s");
            break;
        }
        case ACT_CLOSE_TAB:     ui_try_close_tab(a, a->cur); break;
        /* The two batch closings. Each starts a queue (closeAllNext) and walks
           it one tab at a time through ui_close_all_step, the funnel ui_try_close_tab
           belongs to: a silent tab goes in silence, an unsaved one is made current
           and asked about, and the walk waits for the answer. The status is the
           count only when no question stands - the same rule Close Other Tabs
           answers by, for the same reason. */
        case ACT_CLOSE_ALL: {
            if (a->modal.kind != MODAL_NONE) break;
            int before = a->nTab;
            a->closeAllKeep = -1;        /* every tab is in the walk; none is protected */
            a->closeAllNext = 0;
            ui_close_all_step(a);
            a->gridDirty = 1;
            if (a->modal.kind != MODAL_NONE)
                ui_status(a, "Closing all tabs: one of them has unsaved text");
            else
                ui_status(a, "Closed %d tab%s", before - a->nTab,
                           (before - a->nTab) == 1 ? "" : "s");
            break;
        }
        case ACT_CLOSE_RIGHT: {
            if (a->modal.kind != MODAL_NONE) break;
            int before = a->nTab;
            /* The tab in front is the one the menu was opened on - the right
               click that opened it made it current - and it stays: the queue
               starts past it, and no tab is protected (the clicked tab is out
               of the walk by its start, not by a shield). When every tab to its
               right is gone, the tab left in front is the one the menu was
               opened on. */
            a->closeAllKeep = -1;
            a->closeAllNext = a->cur + 1;
            ui_close_all_step(a);
            a->gridDirty = 1;
            if (a->modal.kind != MODAL_NONE)
                ui_status(a, "Closing tabs to the right: one of them has unsaved text");
            else
                ui_status(a, "Closed %d tab%s to the right", before - a->nTab,
                           (before - a->nTab) == 1 ? "" : "s");
            break;
        }
        case ACT_OPEN:          ui_path_native(a, PATH_ASK_OPEN); break;
        case ACT_SAVE_AS:       ui_path_native(a, PATH_ASK_SAVE); break;
        /* the path box's two answers. Both go through ui_path_apply, which is the
           one place that decides whether the name in the box is usable - so the
           button, the Enter key and a click on a recent path cannot disagree. */
        case ACT_OPEN_OK: case ACT_SAVE_PATH: ui_path_apply(a); break;
        case ACT_EXIT:          ui_try_quit(a); break;
        /* The two decisions of the unsaved tab's question; Cancel is the modal's
           own ACT_MODAL_CANCEL. Both check they are answering for, so a stray
           call cannot close a tab that never asked. */
        case ACT_CLOSE_SAVE: {
            /* Save As...: the question makes way for the Save As flow, which
               asks about the tab the question was about. The tab closes only
               when the file was written - ui_path_apply and ui_path_picked read
               the pending answer (a->closeTab) and close it on success. */
            if (a->modal.kind != MODAL_UNSAVED) break;
            int i = a->modal.tab;
            if (i < 0 || i >= a->nTab) { ui_modal_close(a); break; }
            ui_modal_close(a);
            ui_tab_select(a, i);
            a->closeTab = i;
            ui_path_native(a, PATH_ASK_SAVE);
            break;
        }
        case ACT_CLOSE_DISCARD: {
            /* Don't Save: the tab goes now, and the copy of the work being thrown
               away goes with it. */
            if (a->modal.kind != MODAL_UNSAVED) break;
            int i = a->modal.tab;
            ui_modal_close(a);
            if (i >= 0 && i < a->nTab) {
                ui_bak_delete(a, &a->tab[i]);
                ui_close_tab(a, i);
                /* A batch close waiting on this question resumes at the same
                   index - the tab is gone and the next tab took its place. */
                if (a->closeAllNext >= 0) ui_close_all_step(a);
            }
            break;
        }
        case ACT_CLOSE_DISCARD_ALL: {
            /* Don't save any: the tab the question asked about goes now - the
               copy goes with it - and the batch queue still holding tabs finishes
               under the spent answer: every tab it walks through is discarded
               with its copy, no question raised, and the walk runs to its end in
               this same press. With no queue behind the question this is Don't
               Save with a longer name. */
            if (a->modal.kind != MODAL_UNSAVED) break;
            int i = a->modal.tab;
            ui_modal_close(a);
            a->closeAllDiscard = 1;
            if (i >= 0 && i < a->nTab) {
                ui_bak_delete(a, &a->tab[i]);
                ui_close_tab(a, i);
            }
            /* The walk on hold resumes under the spent answer and runs to its
               end - no question can open while it walks, so the answer is spent
               the moment it returns. */
            if (a->closeAllNext >= 0) ui_close_all_step(a);
            a->closeAllDiscard = 0;
            break;
        }
        case ACT_CONNECT:       ui_modal_open(a, MODAL_CONNECT, -1); break;
        case ACT_CONNECT_OK: {
            /* The waiting execute, if one is waiting: F5 on a tab that remembers
               a connection opens this form pre-filled, and the query runs when
               the form is answered - and only when it worked. */
            int exec = a->execTab;
            if (a->modal.kind == MODAL_CONNECT) ui_connect_apply(a);
            if (exec >= 0 && a->modal.kind == MODAL_NONE) {
                a->execTab = -1;
                ui_tab_select(a, exec);
                ui_execute(a);
            }
            break;
        }
        case ACT_MODAL_CANCEL:
            /* A Cancel inside a batch close ends the queue: the tab the question
               was about keeps its work and its copy, and so does everything
               behind it. The queue is read before the box goes, because the box
               closing is what forgets the pending answer. */
            if (a->closeAllNext >= 0 &&
                (a->modal.kind == MODAL_UNSAVED ||
                 (a->modal.kind == MODAL_PATH && a->closeTab >= 0))) {
                a->closeAllNext = -1;
                a->closeAllKeep = -1;   /* the protection ends with the walk */
            }
            ui_modal_close(a);
            break;
        case ACT_UNDO:          if (t && sqlo_ed_undo(&t->ed)) { ui_tab_dirty(a, t); ui_status(a, "Undo"); } break;
        case ACT_REDO:          if (t && sqlo_ed_redo(&t->ed)) { ui_tab_dirty(a, t); ui_status(a, "Redo"); } break;
        case ACT_CUT: case ACT_COPY: case ACT_PASTE: ui_clip(a, act); break;
        case ACT_FIND:          a->findActive = 1; a->focus = UI_FOCUS_FIND; break;
        case ACT_FIND_NEXT:     ui_find_next(a); break;
        case ACT_REPLACE:       ui_replace_one(a); break;
        case ACT_REPLACE_ALL:   ui_replace_all(a); break;
        case ACT_REPLACE_OPEN:  a->findActive = 1; a->focus = UI_FOCUS_REPLACE; break;
        case ACT_COMPLETE:      ui_intelli_open(a, 1); break;
        case ACT_SELECT_ALL:
            if (t && a->focus == UI_FOCUS_MSGS) {
                /* the whole pane is the document here */
                a->msgSelA = 0;
                a->msgSelB = t->nMsg ? ui_msg_flat0(t, t->nMsg) - 1 : -1;
                break;
            }
            if (t) { sqlo_ed_select_all(&t->ed); a->focus = UI_FOCUS_EDITOR; }
            break;
        case ACT_INDENT:        if (t) { sqlo_ed_tab(&t->ed); ui_tab_dirty(a, t); } break;
        case ACT_OUTDENT:       if (t) { sqlo_ed_untab(&t->ed); ui_tab_dirty(a, t); } break;
        case ACT_TOGGLE_FOLD:   if (t) { sqlo_ed_fold_toggle_line(&t->ed, sqlo_ed_line_of_byte(&t->ed, (int)t->ed.doc.caret)); ui_status(a, "Fold toggled"); } break;
        case ACT_COLLAPSE_ALL:  if (t) { sqlo_ed_fold_all(&t->ed, 1); ui_status(a, "All folds collapsed"); } break;
        case ACT_COMMENT:       ui_comment(a); break;
        case ACT_EXECUTE:       ui_execute(a); break;
        case ACT_SHOW_RESULTS:  a->bottomTab = 0; break;
        case ACT_SHOW_MSGS:     a->bottomTab = 1; break;
        case ACT_SCRIPT_SELECT: ui_script_selected(a); break;
        case ACT_DISCONNECT:    ui_disconnect(a); break;
        case ACT_REFRESH:       ui_refresh(a); break;
        case ACT_SHOW_SYSDBS:   ui_toggle_sysdbs(a); break;
        case ACT_HELP:          ui_help(a); break;
        case ACT_ABOUT:         ui_about(a); break;
        case ACT_OPTIONS:       ui_modal_open_options(a); break;
        case ACT_OPTIONS_OK: {
            /* the drafts become the settings: options.ini is written, the palette
               and the transition switch take them at once, and the glyph atlas
               re-bakes on the new scheme's curve (ui_theme_flip), while the view
               model's node colours - copied at build, not read at draw - are
               re-seeded by the rebuild below, so the theme switch is live. A
               refusal to write is said in the messages; the settings still apply
               for this session. */
            ui_modal* m = &a->modal;
            a->optTheme = m->optT; a->optCase = m->optC; a->optAnim = m->optA;
            char optPath[NG_PATH_MAX];
            ui_opt_path(optPath, (int)sizeof optPath);
            ui_optrec rec;
            rec.theme = a->optTheme; rec.scase = a->optCase; rec.anim = a->optAnim;
            char optText[512], optWhy[NG_MSG_MAX];
            if (ui_opt_save(optPath, &rec, optText, (int)sizeof optText,
                            optWhy, (int)sizeof optWhy) != 0)
                ui_msg_add(a, optWhy, 1);
            ui_theme_flip(a->txt, a->optTheme == OPT_THEME_LIGHT);
            ng_anim_set(a->optAnim == OPT_ANIM_OFF);
            /* the scheme changed under a picture that is still the old one:
               raise the flag so the next frame redraws every pixel with the new
               paper and inks. Without it the switch rides on whatever input
               happens to arrive next, and an exposed strip between the switch and
               the next frame keeps the erase's paper, not a stale frame's. */
            a->dirty = 1;
            a->modal.kind = MODAL_NONE;
            /* the dialog is gone without a ui_modal_close: the pill windows
               go quiet with it, as the gate's MODAL_OPTIONS guard read them */
            ui_anim_stop_range(UI_ANIM_SEG_C0, UI_ANIM_SEG_O2);
            ui_vm_init(&a->vm, a->gpu, a->txt, a->spr);
            a->vm.app = a;
            ui_build(a);
            ui_status(a, "Options applied");
            break;
        }
        case ACT_MIN: case ACT_MAX: case ACT_CLOSE_WND:
            /* the strip's window buttons ask the host, which owns the window
               system's answer; with no host (the headless harness, the tests)
               the flag the dump reads still moves */
            if (sqlo_win_hook) {
                if (act == ACT_MIN) sqlo_win_hook(UI_WIN_MIN, 0);
                else if (act == ACT_MAX) sqlo_win_hook(UI_WIN_MAX, 0);
                else sqlo_win_hook(UI_WIN_CLOSE, 0);
            } else {
                a->maximized = (act == ACT_MAX) ? !a->maximized : a->maximized;
                if (act == ACT_CLOSE_WND) ui_try_quit(a);
            }
            break;
        default: break;
    }
}

/* one click handler for every plain command button (toolbar, title bar, the
   Results/Messages switch): the command lives in the node's tagIdx */
NG_MAYBE_UNUSED static void ui_click_action(ui_vm* self, int mx, int my, int press) {
    sqlo_app* a = (sqlo_app*)self->tag;
    (void)mx; (void)my; (void)press;
    if (getenv("SQLO_CLICKDBG")) fprintf(stderr, "click: kind=%d idx=%d rect=%d,%d %dx%d\n", self->tagKind, self->tagIdx, self->x, self->y, self->w, self->h);
    ui_action(a, self->tagIdx);
}
