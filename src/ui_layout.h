/* SQLon - ui_layout.h
   the layout tree, built once. One TU, included by ui.h; a section may call
   what is defined above it. */

/* The titlebar's app icon paints itself: ONE full-colour cell - the mark
   composited from the same geometry the .ico wears (res/logo24.png /
   logo48.png, loaded by ng_logo_load) - drawn at NG_TITLE_ICON_SZ logical
   units, 1:1 on a 1x display. The sheet's cells are 16 px coverage sampled
   NEAREST, so stretching one to 24 units is blocky and minifying the 2x
   sheet to 24 aliases; this cell is the mark at the size the titlebar draws
   it. Not a sprite node: the node's onDraw draws it, placement mirroring the
   viewmodel's icon-only branch exactly: the cell centred in the node's
   padded box. Allocation-free, no buffers. */
NG_MAYBE_UNUSED static void ui_draw_titleicon(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    if (!a->logo) return;      /* host has not loaded it: no icon, no crash */
    const int sz = NG_TITLE_ICON_SZ;
    int boxX = self->x + self->padL, boxW = ng_max(self->cw - self->padL - self->padR, 0);
    int innerH = ng_max(self->ch - self->padT - self->padB, 0);
    /* cell 0: the logo "sheet" is one cell - the mark itself */
    ng_sprites_draw_sz(a->gpu, a->logo, 0,
                       (float)(boxX + (boxW - sz) / 2),
                       (float)(self->y + self->padT + (ng_max(innerH, sz) - sz) / 2),
                       (float)sz, (ng_color){255, 255, 255, 255});
}

/* ------------------------------------------------------------- layout ----- */
NG_MAYBE_UNUSED static void ui_build(sqlo_app* a) {
    ui_vmroot* r = &a->vm;
    int root = r->root;
    r->app = a;

    /* ---- chrome strip: one row, two pictures ----
       The app icon, the menu titles and - when the window is decorated by hand
       (a.winChrome) - the three window buttons. The headless harness's
       `titlebar 0` collapses the strip to the old menu bar exactly: ui_title_
       geom (ui_misc.h) re-decides the metrics, the icon's and the buttons'
       visibility every frame, and the dropdown machinery never knows the bar
       moved. The strip's height is UI_TITLEBAR_H, the menu row's metric family
       plus its breathing room. */
    int title = ui_vm_add_panel(r, root, "title", 100, VM_UNIT_PCT, UI_TITLEBAR_H, VM_UNIT_PX,
                                  VM_STACK_H, th_title_bg);
    if (title >= 0) {
        r->n[title].gap = 4; r->n[title].padL = 8; r->n[title].padR = 6;
        r->n[title].dragsWindow = 1;   /* the strip drags the window; the host
                                          reads the drag rect off the viewmodel */
        /* the app's icon: the two-tone lid cylinder, ONE full-colour composite
           cell (ng_logo_load) drawn at NG_TITLE_ICON_SZ - the .ico's own
           picture, crisp at the size the titlebar draws it. Not a sprite node:
           the node's onDraw (ui_draw_titleicon) draws it, placement mirroring
           the viewmodel's icon-only branch. */
        int ic = ui_vm_add_label(r, title, "title.icon", NULL, NG_FONT_UI, NG_UI_FONT_SIZE,
                                 th_accent, NG_TITLE_ICON_SZ, VM_UNIT_PX, 100, VM_UNIT_PCT);
        if (ic >= 0) { r->n[ic].onDraw = ui_draw_titleicon; }
        /* the menu titles, as they were on their own bar: each takes the width
           of its own word, the spacer absorbs the rest */
        for (int m = 0; m < UI_N_MENUS; m++) {
            int tw = (int)ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE,
                                            ui_menus[m].title, 0);
            int b = ui_vm_add_button(r, title, ui_menus[m].id, ui_menus[m].title, -1,
                                       tw + 24, VM_UNIT_PX, 100, VM_UNIT_PCT,
                                       ui_click_menu_bar);
            if (b < 0) continue;
            ui_vm* n = &r->n[b];
            n->bg = (ng_color){0, 0, 0, 0}; n->bgHover = th_panel_hi; n->bgDown = th_accent_down;
            n->border = (ng_color){0, 0, 0, 0}; n->borderW = 0; n->radius = 3;
            n->padL = 10; n->padR = 10;
            n->tag = a; n->tagIdx = m; n->tagKind = TAGK_NONE;
        }
        ui_vm_add_panel(r, title, "title.spacer", 100, VM_UNIT_PCT, 100, VM_UNIT_PCT, VM_STACK_H,
                          (ng_color){0, 0, 0, 0});
        /* the menu bar's own hint rides the strip: shown in menu-bar mode,
           hidden once the window carries its own title */
        int lbl = ui_vm_add_label(r, title, "menu.hint", "SQLite", NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                                    th_text_faint, 200, VM_UNIT_PX, 100, VM_UNIT_PCT);
        if (lbl >= 0) r->n[lbl].align = VM_ALIGN_RIGHT;
        /* the three window buttons: present in the tree always, visible only
           when the host decorates the window by hand. Hit-tested by the
           viewmodel like any button; the OS action is the host's. Their hover
           answer is a heavier glyph stroke, not a background: bgHover is
           cleared and spriteHover carries the 1.5x-stroke cell of the same
           glyph (mkicons' *_h cells). The press flash (bgDown) stays. */
        int b;
        b = ui_vm_add_toolbutton(r, title, "title.min", SPR_WIN_MINIMIZE, "Minimize", NULL);
        if (b >= 0) { r->n[b].tag = a; r->n[b].tagKind = TAGK_WINBTN; r->n[b].tagIdx = ACT_MIN; r->n[b].onClick = ui_click_action;
                      r->n[b].bgHover = (ng_color){0, 0, 0, 0}; r->n[b].spriteHover = SPR_WIN_MINIMIZE_H; }
        b = ui_vm_add_toolbutton(r, title, "title.max", SPR_WIN_MAXIMIZE, "Maximize", NULL);
        if (b >= 0) { r->n[b].tag = a; r->n[b].tagKind = TAGK_WINBTN; r->n[b].tagIdx = ACT_MAX; r->n[b].onClick = ui_click_action;
                      r->n[b].bgHover = (ng_color){0, 0, 0, 0}; r->n[b].spriteHover = SPR_WIN_MAXIMIZE_H; }
        b = ui_vm_add_toolbutton(r, title, "title.close", SPR_WIN_CLOSE, "Close", NULL);
        if (b >= 0) { r->n[b].tag = a; r->n[b].tagKind = TAGK_WINBTN; r->n[b].tagIdx = ACT_CLOSE_WND; r->n[b].onClick = ui_click_action;
                      r->n[b].bgHover = (ng_color){0, 0, 0, 0}; r->n[b].spriteHover = SPR_WIN_CLOSE_H; }
    }

    /* ---- toolbar ---- */
    int tb = ui_vm_add_panel(r, root, "toolbar", 100, VM_UNIT_PCT, NG_TOOLBAR_H, VM_UNIT_PX,
                               VM_STACK_H, th_panel_bot);
    if (tb >= 0) {
        r->n[tb].gap = 3; r->n[tb].padL = 8; r->n[tb].padR = 10;
        struct { const char* id; int icon; int act; const char* tip; } tools[] = {
            {"tool.new",   SPR_NEWQUERY,   ACT_NEW_QUERY,    "New Query (Ctrl+N)"},
            {"tool.exec",  SPR_EXECUTE,    ACT_EXECUTE,      "Execute Queries (F5 or Ctrl+R)"},
            {"tool.grid",  SPR_RESULTS,    ACT_SHOW_RESULTS, "Show Results"},
            {"tool.msgs",  SPR_MESSAGES,   ACT_SHOW_MSGS,    "Show Messages"},
            {"tool.sep0",  -1,             ACT_NONE,         NULL},
            {"tool.conn",  SPR_CONNECT,    ACT_CONNECT,      "Connect to Database"},
            {"tool.disc",  SPR_DISCONNECT, ACT_DISCONNECT,   "Disconnect from Database"},
            {"tool.refr",  SPR_REFRESH,    ACT_REFRESH,      "Refresh Local Cache (Ctrl+Shift+R)"},
            {"tool.find",  SPR_FIND,       ACT_FIND,         "Find in Query (Ctrl+F)"},
            {"tool.sep1",  -1,             ACT_NONE,         NULL},
            {"tool.opt",   SPR_OPTIONS,    ACT_OPTIONS,      "Options"},
        };
        for (unsigned i = 0; i < sizeof(tools) / sizeof(tools[0]); i++) {
            if (tools[i].icon < 0) {          /* a gap between button groups */
                ui_vm_add_panel(r, tb, tools[i].id, 10, VM_UNIT_PX, 100, VM_UNIT_PCT, VM_STACK_H,
                                  (ng_color){0, 0, 0, 0});
                continue;
            }
            int b = ui_vm_add_toolbutton(r, tb, tools[i].id, tools[i].icon, tools[i].tip, ui_click_action);
            if (b < 0) continue;
            r->n[b].tag = a; r->n[b].tagIdx = tools[i].act;
        }
        ui_vm_add_panel(r, tb, "tool.spacer", 100, VM_UNIT_PCT, 100, VM_UNIT_PCT, VM_STACK_H,
                          (ng_color){0, 0, 0, 0});
        int lbl = ui_vm_add_label(r, tb, "tool.connlabel", "Not connected", NG_FONT_UI,
                                    NG_UI_FONT_SIZE, th_text_dim, 320, VM_UNIT_PX, 100, VM_UNIT_PCT);
        if (lbl >= 0) {
            r->n[lbl].align = VM_ALIGN_RIGHT; r->n[lbl].sprite = SPR_DATABASE; r->n[lbl].iconTextGap = 6;
            /* The label names the server only; the database rides in
               the combobox beside it. */
        }
        /* The toolbar's database combobox: borderless, panel-toned,
           rounded; it shows the current tab's database and picking one switches
           it. The box draws in this node; the open list is an overlay drawn
           after the whole view model (ui_draw) so it hangs over the editor.
           The tag is the combobox itself: the press handler reads
           n->tag into a->combo, so the tag is the combobox and nothing else - an
           app pointer here would make that a type-confused pointer. The click
           handler takes the app from the frame's stamp
           (ui_click_tooldb); the label beside it names what the box holds. */
        int dbl = ui_vm_add_label(r, tb, "tool.dblab", "Database:", NG_FONT_UI,
                                  NG_UI_FONT_SIZE, th_text_dim, 74, VM_UNIT_PX,
                                  100, VM_UNIT_PCT);
        if (dbl >= 0) r->n[dbl].align = VM_ALIGN_RIGHT;
        ui_vm_add_custom(r, tb, "tool.dbcombo", 170, VM_UNIT_PX, 100, VM_UNIT_PCT,
                         ui_draw_toolcombo, ui_click_tooldb, &a->toolDb, TAGK_COMBO);
    }

    /* ---- body: explorer | editor / results ---- */
    int body = ui_vm_add(r, root, "body", 100, VM_UNIT_PCT, 100, VM_UNIT_PCT, VM_STACK_H);
    if (body >= 0) {
        r->n[body].gap = 0;
        int ex = ui_vm_add_custom(r, body, "explorer", a->explorerW, VM_UNIT_PX, 100, VM_UNIT_PCT,
                                    ui_draw_tree, ui_click_tree, a, TAGK_TREE);
        (void)ex;
        int sv = ui_vm_add_custom(r, body, "split.v", NG_SPLITTER_W, VM_UNIT_PX, 100, VM_UNIT_PCT,
                                    ui_draw_split_v, NULL, a, TAGK_SPLITV);
        if (sv >= 0) r->n[sv].interactive = 1;
        int right = ui_vm_add(r, body, "rightcol", 100, VM_UNIT_PCT, 100, VM_UNIT_PCT, VM_STACK_V);
        if (right < 0) return;
        ui_vm_add_custom(r, right, "tabs", 100, VM_UNIT_PCT, NG_TABBAR_H, VM_UNIT_PX,
                           ui_draw_tabstrip, ui_click_tabstrip, a, TAGK_TABS);
        int edn = ui_vm_add_custom(r, right, "editor", 100, VM_UNIT_PCT, 100, VM_UNIT_PCT,
                                     ui_draw_editor, ui_click_editor, a, TAGK_EDITOR);
        if (edn >= 0) r->n[edn].onPress = ui_press_editor;
        int sh = ui_vm_add_custom(r, right, "split.h", 100, VM_UNIT_PCT, NG_SPLITTER_W, VM_UNIT_PX,
                                    ui_draw_split_h, NULL, a, TAGK_SPLITH);
        if (sh >= 0) r->n[sh].interactive = 1;
        int bottom = ui_vm_add(r, right, "bottom", 100, VM_UNIT_PCT, a->resultsH, VM_UNIT_PX, VM_STACK_V);
        if (bottom >= 0) {
            int bt = ui_vm_add(r, bottom, "bottomtabs", 100, VM_UNIT_PCT, UI_BOTTOMTAB_H, VM_UNIT_PX, VM_STACK_H);
            if (bt >= 0) {
                r->n[bt].gap = 2; r->n[bt].padL = 6; r->n[bt].padT = 3; r->n[bt].padB = 3;
                /* VM_UNIT_AUTO: the button is as wide as its own label plus the
                   pads and icon column the engine measures it with - the tree's
                   own rule (the Messages tab keeps ui_btn_w: it is sized for the
                   widest count it can ever say, not the one it says now) */
                int b1 = ui_vm_add_button(r, bt, "bt.results", "Results", SPR_RESULTS, 0, VM_UNIT_AUTO,
                                            100, VM_UNIT_PCT, ui_click_action);
                if (b1 >= 0) {
                    ui_vm* n = &r->n[b1];
                    n->bg = (ng_color){0, 0, 0, 0}; n->bgHover = th_panel_hi; n->borderW = 0; n->radius = 3;
                    n->align = VM_ALIGN_LEFT; n->padL = 8; n->padR = 8; n->tag = a; n->tagIdx = ACT_SHOW_RESULTS;
                }
                int b2 = ui_vm_add_button(r, bt, "bt.msgs", "Messages", SPR_MESSAGES, 0, VM_UNIT_PCT,
                                            100, VM_UNIT_PCT, ui_click_action);
                if (b2 >= 0) {
                    ui_vm* n = &r->n[b2];
                    n->bg = (ng_color){0, 0, 0, 0}; n->bgHover = th_panel_hi; n->borderW = 0; n->radius = 3;
                    n->align = VM_ALIGN_LEFT; n->padL = 8; n->padR = 8; n->tag = a; n->tagIdx = ACT_SHOW_MSGS;
                }
                ui_vm_add_panel(r, bt, "bt.spacer", 100, VM_UNIT_PCT, 100, VM_UNIT_PCT, VM_STACK_H,
                                  (ng_color){0, 0, 0, 0});
                /* no count at the right end of this row. The row already says what
                   it is (Results, Messages); the number of rows is said once, in the
                   status bar at the bottom of the window. */
            }
            /* One batch can answer with more than one table - `select 1; select 2;`
               is two - and the row of tabs is what makes the second reachable. The
               tree is built once, so the row is always built and unused tabs taken
               out of it: an invisible node takes no room in the flow and no hit in
               the hit test, so a one-answer batch pays no height. */
            int st = ui_vm_add(r, bottom, "settabs", 100, VM_UNIT_PCT, UI_SETTAB_H, VM_UNIT_PX, VM_STACK_H);
            if (st >= 0) {
                r->n[st].gap = 2; r->n[st].padL = 6; r->n[st].padT = 3; r->n[st].padB = 2;
                r->n[st].visible = 0;
                /* The tabs live in a row of their own, so the row scrolls and clips:
                   `clip` cuts the children's drawing to the row's rectangle and
                   `scrollX` shifts the children, so paint, hover and click all read
                   the same placed rectangles. The arrows are painted on the row's
                   ends by the query tab strip's function, and a press on one reaches
                   the row because nothing else is there. */
                int sr = ui_vm_add_panel(r, st, "settab.row", 0, VM_UNIT_PCT, 100, VM_UNIT_PCT,
                                           VM_STACK_H, (ng_color){0, 0, 0, 0});
                if (sr >= 0) {
                    r->n[sr].gap = 2;
                    r->n[sr].clip = 1;
                    /* an arrow's width kept clear at each end, always, whether or not
                       the row turns out to overflow: a tab that sits under the arrow
                       only when the row happens to overflow is a tab that moves when
                       a ninth answer arrives */
                    r->n[sr].padL = r->n[sr].padR = UI_STRIP_ARROW;
                    r->n[sr].interactive = 1;
                    r->n[sr].tagKind = TAGK_SETTABS;
                    r->n[sr].tag = a;
                    r->n[sr].onDraw = ui_draw_setstrip;
                    r->n[sr].onClick = ui_click_setstrip;
                }
                for (int i = 0; i < UI_SET_TABS; i++) {
                    char sid[VM_ID_MAX];
                    snprintf(sid, sizeof sid, "settab.%d", i);
                    /* no sprite: these switch which answer is drawn, they do not run
                       anything, and the toolbar's play arrow is already saying that */
                    int b = ui_vm_add_button(r, sr, sid, "Result", -1, 0, VM_UNIT_PX,
                                               100, VM_UNIT_PCT, ui_click_settab);
                    if (b < 0) continue;
                    ui_vm* n = &r->n[b];
                    n->visible = 0;
                    n->bg = (ng_color){0, 0, 0, 0}; n->bgHover = th_panel_hi;
                    n->borderW = 0; n->radius = 3;
                    n->align = VM_ALIGN_LEFT; n->padL = 10; n->padR = 10;
                    n->tag = a; n->tagIdx = i;
                    /* the tab reports the row it belongs to: the wheel asks the leaf it
                       hit, and a click or a right click has to know it landed on a row
                       that scrolls before it decides what the pointer meant */
                    n->tagKind = TAGK_SETTABS;
                }
                int stinfo = ui_vm_add_label(r, st, "settab.info", "", NG_FONT_UI,
                                               NG_UI_FONT_SIZE - 1, th_text_faint,
                                               260, VM_UNIT_PX, 100, VM_UNIT_PCT);
                if (stinfo >= 0) r->n[stinfo].visible = 0;
            }
            ui_vm_add_custom(r, bottom, "results", 100, VM_UNIT_PCT, 100, VM_UNIT_PCT,
                               ui_draw_resultspane, ui_click_resultspane, a, TAGK_GRID);
        }

    }

    /* ---- status bar ---- */
    int sb = ui_vm_add_panel(r, root, "statusbar", 100, VM_UNIT_PCT, NG_STATUSBAR_H, VM_UNIT_PX,
                               VM_STACK_H, th_status_bg);
    if (sb >= 0) {
        r->n[sb].gap = 12; r->n[sb].padL = 10; r->n[sb].padR = 10;
        /* 480px, not the 300 the cell had when it only ever said "Connected:
           SQLon demo": it now carries the sentence describing what the last
           action did, and that sentence has a file name in it. The spacer takes
           the difference; the Ln/Col and tab-name cells stay where they were.
           These three widths stay hand-set, not VM_UNIT_AUTO: the measured
           label ("Not connected" is 82 px of ink) does not reproduce the
           recorded cells - the fixed widths are what keep Ln/Col and the tab
           name where the screenshots have them, and a cell that hugged its
           text would resize on every status change. */
        ui_vm_add_label(r, sb, "st.left", "Not connected", NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                          th_status_text, 480, VM_UNIT_PX, 100, VM_UNIT_PCT);
        ui_vm_add_panel(r, sb, "st.spacer", 100, VM_UNIT_PCT, 100, VM_UNIT_PCT, VM_STACK_H,
                          (ng_color){0, 0, 0, 0});
        ui_vm_add_label(r, sb, "st.mid", "", NG_FONT_UI, NG_UI_FONT_SIZE - 1, th_status_text,
                          260, VM_UNIT_PX, 100, VM_UNIT_PCT);
        ui_vm_add_label(r, sb, "st.right", "", NG_FONT_UI, NG_UI_FONT_SIZE - 1, th_status_text,
                          320, VM_UNIT_PX, 100, VM_UNIT_PCT);
    }

    /* ---- overlays: dropdown menus and the find bar (added last so they are
       painted, and therefore hit-tested, above everything else) ---- */
    for (int m = 0; m < UI_N_MENUS; m++) {
        char id[64];
        snprintf(id, sizeof(id), "drop.%d", m);
        int items = ui_menus[m].n;
        int nsep = 0;
        for (int i = 0; i < items; i++) if (!ui_menus[m].items[i].label[0]) nsep++;
        int h = (items - nsep) * NG_MENU_ITEM_H + nsep * 6 + 10;
        int keyWm = 0;
        int menuW = ui_menu_width(a, ui_menus[m].items, items, &keyWm);
        int d = ui_vm_add_abs(r, root, id, 0, 0, menuW, h);
        if (d < 0) continue;
        ui_vm* dn = &r->n[d];
        dn->bg = th_popup; dn->bgHover = th_popup; dn->border = th_border;
        dn->borderW = 1; dn->radius = 4; dn->stack = VM_STACK_V; dn->popup = 1;
        dn->dockTop = 1;   /* hangs under its title: no halo above the panel */
        dn->padT = 5; dn->padB = 5; dn->tagKind = TAGK_DROPDOWN; dn->tagIdx = m;
        for (int i = 0; i < items; i++) {
            const ui_menuitem* it = &ui_menus[m].items[i];
            if (!it->label[0]) {          /* separator: a gap and a hairline */
                ui_vm_add_panel(r, d, "sep", 100, VM_UNIT_PCT, 5, VM_UNIT_PX, VM_STACK_H,
                                  (ng_color){0, 0, 0, 0});
                ui_vm_add_panel(r, d, "sepline", 100, VM_UNIT_PCT, 1, VM_UNIT_PX, VM_STACK_H, th_gridline);
                continue;
            }
            int row = ui_vm_add(r, d, "item", 100, VM_UNIT_PCT, NG_MENU_ITEM_H, VM_UNIT_PX, VM_STACK_H);
            if (row < 0) continue;
            ui_vm* n = &r->n[row];
            n->interactive = 1; n->onClick = ui_click_menu_item;
            n->bg = (ng_color){0, 0, 0, 0}; n->bgHover = th_sel; n->bgDown = th_accent_down;
            n->radius = 0; n->borderW = 0;
            n->tag = a; n->tagKind = TAGK_DROPDOWN; n->tagIdx = it->act;
            int nl = ui_vm_add_label(r, row, "iname", it->label, NG_FONT_UI, NG_UI_FONT_SIZE, th_text,
                                       64, VM_UNIT_PCT, 100, VM_UNIT_PCT);
            int keyPct = 36;
            if (it->key[0]) {
                /* the shortcut column takes exactly what it needs, so long command
                   names keep the rest of the row instead of being cut short.
                   Measured, but spent as a percentage, and it stays that way:
                   a column set to the measured pixels lands 1-2 px off this
                   column's recorded width on every row, and every shortcut in
                   the menu bar's dropdowns shifts with it - the screenshots are
                   the contract, and the percentage is the recorded geometry. */
                int need = ng_text_width(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1, it->key, 0) + CTX_COLGAP;
                keyPct = (int)(100.0f * (float)need / (float)menuW);
                if (keyPct < 20) keyPct = 20;
                if (keyPct > 46) keyPct = 46;
                if (nl >= 0) r->n[nl].w = (float)(100 - keyPct);
            } else if (nl >= 0) {
                /* A row with no shortcut has the whole row for its label. The default
                   column is sized for a shortcut column that is not there, giving 36%
                   of a 150 px Connection menu to nothing and cutting "Disconnect" in
                   half - the panel sits at its floor width and the row still reserved
                   a column for keys that menu never prints. */
                r->n[nl].w = 100;
            }
            if (nl >= 0) {
                r->n[nl].padL = 12;
                r->n[nl].iconTextGap = 8;
                if (it->icon >= 0) r->n[nl].sprite = (short)it->icon;
                /* An item with no icon still starts its label where every other
                   label in this menu starts. The Query menu has both kinds, and an
                   item drawn at the panel edge beside a row of labels indented past
                   an icon reads as a different kind of thing - it is not. */
                else r->n[nl].padL = 12 + NG_ICON_SIZE + CTX_GAP;
                /* items with no action are drawn dimmed (not yet wired up) */
                if (it->act == ACT_NONE) r->n[nl].fg = th_text_faint;
            }
            if (it->key[0]) {
                int kl = ui_vm_add_label(r, row, "ikey", it->key, NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                                           th_text_faint, (float)keyPct, VM_UNIT_PCT, 100, VM_UNIT_PCT);
                if (kl >= 0) { r->n[kl].align = VM_ALIGN_RIGHT; r->n[kl].padR = 12; }
            }
            n->valign = VM_VALIGN_MID;
        }
    }
    int fb = ui_vm_add_abs(r, root, "findbar", 0, 0, UI_FINDBAR_W, UI_FINDBAR_H);
    if (fb >= 0) {
        ui_vm* n = &r->n[fb];
        n->onDraw = ui_draw_findbar; n->interactive = 1; n->clip = 0;
        n->tag = a; n->tagKind = TAGK_FIND;
        /* The bar's widgets are nodes of their own, placed by ui_find_geom each
           frame: the view model does the hit test, the hover and the click, and
           the hand-laid rectangles went with them. The bar's skin is ui_skin_box's
           gradient and its labels sit on the row baseline, which the view model's
           flat mix and centring cannot draw, so each widget node paints itself
           (ui_draw_find*); what the builders give is the rectangle, the wiring and
           the hover state. clip stays off on the bar and its children: the Match
           case label runs past the square's box. */
        int b;
        for (int i = 0; i < 3; i++) {
            char id[16];
            snprintf(id, sizeof id, "find.b%d", i);
            b = ui_vm_add_button(r, fb, id, NULL, -1, 60, VM_UNIT_PX, 22, VM_UNIT_PX,
                                 ui_click_findbtn);
            if (b < 0) continue;
            ui_vm* bn = &r->n[b];
            bn->bg = bn->bgHover = bn->bgDown = (ng_color){0, 0, 0, 0};
            bn->border = (ng_color){0, 0, 0, 0};
            bn->onDraw = ui_draw_findbtn;
            bn->tag = a; bn->tagKind = TAGK_FIND; bn->tagIdx = i;
            bn->visible = 1; bn->clip = 0;
        }
        b = ui_vm_add_checkbox(r, fb, "find.chk", "Match case", NG_ICON_SIZE + 4,
                               NULL);
        if (b >= 0) {
            ui_vm* cn = &r->n[b];
            cn->text = NULL;              /* the bar prints the label on the row baseline */
            cn->onDraw = ui_draw_findchk; cn->onPress = ui_press_findchk;
            cn->tag = a; cn->tagKind = TAGK_FIND;
            cn->visible = 1; cn->clip = 0;
        }
        b = ui_vm_add_button(r, fb, "find.close", NULL, -1, 22, VM_UNIT_PX, 22, VM_UNIT_PX,
                             ui_click_findclose);
        if (b >= 0) {
            ui_vm* cn = &r->n[b];
            cn->bg = cn->bgHover = cn->bgDown = (ng_color){0, 0, 0, 0};
            cn->border = (ng_color){0, 0, 0, 0};
            cn->onDraw = ui_draw_findclose;
            cn->tag = a; cn->tagKind = TAGK_FIND;
            cn->visible = 1; cn->clip = 0;
        }
        /* The two boxes of text: nodes for the hit band and the caret press, the
           text itself stays a ui_field like every other box in the program. */
        for (int i = 0; i < 2; i++) {
            b = ui_vm_add_abs(r, fb, i ? "find.repl" : "find.pat", 0, 0, 120, 26);
            if (b < 0) continue;
            ui_vm* fn = &r->n[b];
            fn->visible = 1; fn->clip = 0; fn->interactive = 1;
            fn->onPress = ui_press_findfield; fn->onClick = ui_click_findfield;
            fn->tag = a; fn->tagKind = TAGK_FIND; fn->tagIdx = i;
        }
    }

    /* the tooltip box: last overlay added, so it paints above every other one */
    int tp = ui_vm_add_abs(r, root, "tip", 0, 0, 120, 22);
    if (tp >= 0) {
        ui_vm* n = &r->n[tp];
        n->bg = th_popup; n->bgHover = th_popup; n->border = th_border;
        n->borderW = 1; n->radius = 3; n->clip = 0; n->tagKind = TAGK_TIP; n->popup = 1;
        n->padL = n->padR = NG_TIP_PAD;
        int tl = ui_vm_add_label(r, tp, "tiptext", "", NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                                   th_text_bright, 100, VM_UNIT_PCT, 100, VM_UNIT_PCT);
        if (tl >= 0) { r->n[tl].valign = VM_VALIGN_MID; r->n[tl].tagKind = TAGK_TIP; }
    }

    /* The question goes on last, over everything including the tooltip: the hit
       test walks children back to front, so this full-window overlay is what
       makes the dialog modal for the pointer. */
    int md = ui_vm_add_abs(r, root, "modal", 0, 0, 0, 0);
    if (md >= 0) {
        ui_vm* n = &r->n[md];
        n->onDraw = ui_draw_modal; n->onClick = ui_click_modal; n->onPress = ui_press_modal;
        n->interactive = 1; n->clip = 0; n->tag = a; n->tagKind = TAGK_MODAL;
        /* The dialog's controls are nodes of their own, built once here: the view
           model does the hit test, the hover and the click, and ui_modal_nodes
           (ui_conn.h) writes each frame's rectangles onto them and decides which
           the open dialog has. Built here, not on open: the arena is fixed at
           startup, and a control that comes and goes with the dialog is a node
           that is visible or hidden, not one that is built or not. The look stays
           ui_skin_button's - each node paints itself (ui_draw_conn*), the way the
           find bar's widgets do. */
        /* The four segmented controls are one node each now (libs/ui/ui_seg.h):
           the node carries the track's rectangle - the union of the control's
           segments - and the widget draws the track, the sliding pill
           and the labels from the modal's own state; the view model does the
           hit test, the hover and the click on the node, and which segment a
           press meant is the widget's hit test (ui_conn.h). One node per
           control is what lets the pill slide across the whole track: a per-cell
           node could not paint a pill that moves between them. */
        static const char* const segId[4] = {
            "conn.type", "conn.auth", "conn.enc", "conn.fmode" };
        for (int g = 0; g < 4; g++) {
            int c = ui_vm_add_abs(r, md, segId[g], 0, 0, 0, 0);
            if (c < 0) continue;
            ui_vm* cn = &r->n[c];
            cn->onDraw = ui_draw_connseg;
            cn->onClick = ui_click_connseg;
            cn->tag = a; cn->tagKind = TAGK_MODAL; cn->tagIdx = g;
            cn->interactive = 1;
            cn->visible = 1; cn->clip = 0;
        }
        int b = ui_vm_add_button(r, md, "conn.browse", NULL, -1,
                                 0, VM_UNIT_PX, 0, VM_UNIT_PX, ui_click_connbrowse);
        if (b >= 0) {
            ui_vm* bn = &r->n[b];
            bn->bg = bn->bgHover = bn->bgDown = (ng_color){0, 0, 0, 0};
            bn->border = (ng_color){0, 0, 0, 0};
            bn->onDraw = ui_draw_connbrowse;
            bn->tag = a; bn->tagKind = TAGK_MODAL;
            bn->visible = 1; bn->clip = 0;
        }
        for (int i = 0; i < UI_MODAL_MAXB; i++) {
            char id[24];
            snprintf(id, sizeof id, "conn.btn.%d", i);
            b = ui_vm_add_button(r, md, id, NULL, -1,
                                 0, VM_UNIT_PX, 0, VM_UNIT_PX, ui_click_connbtn);
            if (b < 0) continue;
            ui_vm* bn = &r->n[b];
            bn->bg = bn->bgHover = bn->bgDown = (ng_color){0, 0, 0, 0};
            bn->border = (ng_color){0, 0, 0, 0};
            bn->onDraw = ui_draw_connbtn;
            bn->tag = a; bn->tagKind = TAGK_MODAL; bn->tagIdx = i;
            bn->visible = 1; bn->clip = 0;
        }
        /* The form's boxes: nodes for the hit band and the caret press, the text
           itself stays a ui_field drawn by the dialog, like every other box. */
        for (int i = 0; i < UI_MODAL_MAXF; i++) {
            char id[24];
            snprintf(id, sizeof id, "conn.f%d", i);
            b = ui_vm_add_abs(r, md, id, 0, 0, 10, 10);
            if (b < 0) continue;
            ui_vm* fn = &r->n[b];
            fn->visible = 1; fn->clip = 0; fn->interactive = 1;
            fn->onPress = ui_press_connfield;
            fn->tag = a; fn->tagKind = TAGK_MODAL; fn->tagIdx = i;
        }
        /* The Options dialog's three segmented controls: one node each, the same
           rule the form's four follow - the node carries the track's rectangle,
           the widget draws it, the view model hits and clicks it. Built hidden:
           ui_modal_nodes places them only while the Options dialog is the open
           one, so a session that never opens it paints none of them and the
           screenshot session's pixels do not move. */
        for (int g = 0; g < 3; g++) {
            char id[24];
            snprintf(id, sizeof id, "opt.seg.%d", g);
            int c = ui_vm_add_abs(r, md, id, 0, 0, 0, 0);
            if (c < 0) continue;
            ui_vm* cn = &r->n[c];
            cn->onDraw = ui_draw_optseg;
            cn->onClick = ui_click_optseg;
            cn->tag = a; cn->tagKind = TAGK_MODAL; cn->tagIdx = g;
            cn->interactive = 1;
            cn->visible = 0; cn->clip = 0;
        }
    }
}

/* dropdowns hang under their menu title; keep them inside the window */
NG_MAYBE_UNUSED static void ui_place_menu(sqlo_app* a) {
    if (a->openMenu < 0) return;
    int m = a->vm.n[a->openMenu].tagIdx;
    ui_vm* btn = ui_node(a, ui_menus[m].id);
    ui_vm* d = &a->vm.n[a->openMenu];
    if (!btn) return;
    int x = btn->x, y = btn->y + btn->ch;
    if (x + d->w > a->w) x = a->w - d->w;
    if (y + d->h > a->h) y = a->h - d->h;
    ui_vm_move_abs(d, x, y, d->w, d->h);
}
/* the find bar floats over the top right corner of the editor, the way SSMS
   docks it. add_abs starts overlays hidden, so this is also what decides that
   the bar exists at all.

   One width, always: a bar that changed shape with the window would leave its
   widgets (this function sizes them; draw and hit test read the result)
   disagreeing in a cramped layout. Fixed width, position clamped into the editor
   instead - a bar
   wider than the editor hangs off its left edge and gets clipped, as a real
   editor does with an overlay. */
NG_MAYBE_UNUSED static void ui_place_findbar(sqlo_app* a) {
    ui_vm* d = ui_node(a, "findbar");
    if (!d) return;
    d->visible = a->findActive;
    if (!a->findActive) return;
    ui_vm* ed = ui_node(a, "editor");
    int ex = ed ? ed->x : 0, ew = ed ? ed->cw : a->w;
    int w = UI_FINDBAR_W;
    int x = ng_max(ex + ew - w - 12, ex + 4);
    if (x + w > a->w) x = ng_max(a->w - w, 0);   /* the window edge is the hard one */
    int y = (ed ? ed->y : 120) + 10;
    ui_vm_move_abs(d, ng_max(x, 0), ng_max(y, 0), w, d->h);
    /* The widgets ride along, off the bar's placed rectangle - the one the draw
       and the hover will read this frame, wherever the bar is this frame. */
    ui_find_geom(a, d);
}

