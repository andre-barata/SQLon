/* SQLon - ui_input.h
   pointer and keyboard, routed to the node that owns them. One TU, included
   by ui.h; a section may call what is defined above it. */

/* ------------------------------------------------------------- input ------ */
NG_MAYBE_UNUSED static void ui_resize(sqlo_app* a, int w, int h) {
    if (w < 200 || h < 200) return;
    a->w = w; a->h = h;
    int body = ng_max(h - NG_MENUBAR_H - NG_TOOLBAR_H - NG_STATUSBAR_H - NG_TABBAR_H,
                        200);
    a->explorerW = ng_clamp(a->explorerW, 140, ng_max(w - 400, 160));
    if (!a->resultsSet) {
        /* Nobody has moved this splitter, so the height is the same fraction of the
           body it was when the window was made. A window dragged from 800 px tall to
           600 kept a 250 px panel that had been a third of the taller one, so the
           answer that had been proportional came out more than half the window. */
        a->resultsH = ng_max(body / 3, 120);
    } else {
        a->resultsH = ng_clamp(a->resultsH, 80, ng_max(body - 120, 100));
    }
}

NG_MAYBE_UNUSED static void ui_mouse_move(sqlo_app* a, int x, int y) {
    /* stage 4: the desktop loop draws a frame when the picture is stale. A move
       that changed nothing - the pointer slid inside one widget's highlight, or
       across a region that draws the same at every pixel - is not a new picture,
       and redrawing it costs a full frame plus whatever the frost cache charges
       for it. So the move answers itself: the hover, the cursor, the hand-drawn
       combobox row and the tree's tooltip row are compared against what the last
       frame saw, and dirty is raised only where one of them moved. A ramp still
       travelling is the loop's business (ui_anim_live), not this flag's.

       What is compared is every state a painter reads off the pointer: the
       viewmodel's hover and the cursor, the open combobox's row, the tab
       strip's hot tab and arrows, the context menu's band and submenu, the
       completion list's row, the minimap's preview, the explorer's row button
       and its tooltip, and the path dialog's offer row - plus the drags, which
       are a picture that moves with the pointer by definition. Each hand-drawn
       state is kept in the app (or in the widget) and compared here; a move
       that lands on the state the last frame painted raises nothing. */
    a->mx = x; a->my = y;
    int hovBefore = a->vm.hovered;
    int curBefore = a->cursor;
    int chg = 0;
    /* the open combobox list highlights the row under the pointer, the way the
       context menu and the completion list do - the rows are hand-drawn, so the
       highlight is a read-back of the pointer, not a viewmodel hover */
    if (a->combo && a->combo->open) {
        int row = ui_combo_row_at(a->combo, x, y);
        if (row != a->combo->hover) { a->combo->hover = row; chg = 1; }
    }
    /* A box of text the pointer went down in stays the pointer's for the whole
       drag, and moving extends the selection to wherever the pointer gets to -
       including out of the box, where the caret stops at the end of the text
       rather than following the pointer into the panel beside it. */
    if (a->dragF) {
        /* The box can be taken away while the button is still down: the dialog
           answered, the bar closed. A drag on a box that is no longer on screen is a
           drag on nothing - and it would go on swallowing every move the pointer
           makes, so the rest of the window would stop answering the pointer too. */
        if (a->dragF == &a->findF || a->dragF == &a->replF) {
            if (!a->findActive) a->dragF = NULL;
        }
        else if (a->modal.kind == MODAL_NONE) a->dragF = NULL;
    }
    if (a->dragF) { ui_field_drag(a, a->dragF, x); a->dirty = 1; return; }
    if (a->dragBar != BAR_NONE) {
        /* The thumb follows the pointer rather than the pointer following the
           thumb; the offset it names is then handed to whoever owns the scroll,
           which clamps it to the content that actually exists. */
        ui_tab* t = ui_cur(a);
        if (a->dragBar == BAR_ED_V || a->dragBar == BAR_ED_H) {
            if (t) {
                ui_bar* b = (a->dragBar == BAR_ED_V) ? &a->edBar : &a->edHBar;
                int coord = b->horiz ? x : y;
                if (a->dragBar == BAR_ED_V)
                    t->ed.scrollY = ui_bar_scroll(b, coord, a->barGrab,
                                                  t->ed.nVis * t->ed.lineH, b->h);
                else
                    t->ed.scrollX = ui_bar_scroll(b, coord, a->barGrab,
                                                  sqlo_ed_content_w(&t->ed), sqlo_ed_text_w(&t->ed));
                sqlo_ed_scroll(&t->ed, 0, 0);      /* clamps to the real geometry */
            }
        } else if (a->dragBar == BAR_GRID_V || a->dragBar == BAR_GRID_H) {
            ui_bar* b = (a->dragBar == BAR_GRID_V) ? &a->gridBar : &a->gridHBar;
            int coord = b->horiz ? x : y;
            if (a->dragBar == BAR_GRID_V)
                a->gridScrollY = ui_bar_scroll(b, coord, a->barGrab,
                                               (t ? ui_set(t)->nrows : 0) * NG_TREE_ROW_H,
                                               ui_grid_body_h(a));
            else
                a->gridScrollX = ui_bar_scroll(b, coord, a->barGrab, ui_grid_content_w(a),
                                               (int)(ui_node(a, "results") ? ui_node(a, "results")->cw : 0));
            ui_grid_clamp(a);
        } else if (a->dragBar == BAR_MSG_V) {
            ui_vm* mn = ui_node(a, "results");
            a->msgScroll = ng_max(
                ui_bar_scroll(&a->msgBar, y, a->barGrab,
                              t ? ui_msg_total_h(t) : 0, mn ? (int)mn->ch : 0), 0);
        }
    } else if (a->msgDrag) {
        /* the mark in the messages pane follows the pointer, as far as the pane
           goes: past its edges the range stops at the first or last letter
           rather than running into the panel beside it */
        ui_vm* mn = ui_node(a, "results");
        ui_tab* mt = ui_cur(a);
        if (mn && mt) {
            int px = ng_clamp(x, mn->x, mn->x + mn->cw - 1);
            int py = ng_clamp(y, mn->y, mn->y + mn->ch - 1);
            int mi, li, ch;
            if (ui_msg_hit(a, mn, px, py, &mi, &li, &ch))
                a->msgSelB = ui_msg_flat0(mt, mi) + li + ch;
        }
    } else if (a->dragMM) {
        /* the picture is dragged: the pane follows the pointer rather than the
           pointer following the pane, which is what the bars do for the same
           reason - a handle that lags behind the hand reads as broken */
        ui_tab* t = ui_cur(a);
        if (t) {
            t->ed.scrollY = sqlo_ed_mm_scroll(&t->ed, a->mmY, a->mmH, (float)y);
            sqlo_ed_scroll(&t->ed, 0, 0);
        }
    } else if (a->dragRow >= 0) {
        if (!a->dragMoved &&
            (ng_abs(x - a->dragPX) > SQLO_CARRY_START_PX ||
             ng_abs(y - a->dragPY) > SQLO_CARRY_START_PX))
            a->dragMoved = 1;
    } else if (a->dragCol >= 0) {
        ui_col_resize_move(a, x);
    } else if (a->dragSplit == 0) {
        ui_vm* b = ui_node(a, "body");
        if (b) a->explorerW = ng_clamp(x - b->x, 140, ng_max(b->cw - 320, 160));
    } else if (a->dragSplit == 1) {
        ui_vm* b = ui_node(a, "rightcol");
        if (b) { a->resultsH = ng_clamp(b->y + b->ch - y, 80, ng_max(b->ch - 120, 100));
                 a->resultsSet = 1; }
    } else if (a->dragText) {
        ui_tab* t = ui_cur(a);
        ui_vm* n = ui_node(a, "editor");
        if (t && n) {
            /* the pointer may leave the widget mid-drag: the selection follows it
               as far as the widget goes rather than stopping at its border */
            int px = ng_clamp(x, n->x, n->x + n->cw - 1);
            int py = ng_clamp(y, n->y, n->y + n->ch - 1);
            int lh = ng_max(t->ed.lineH, 1);
            if (y < n->y) sqlo_ed_scroll(&t->ed, 0, -lh);
            else if (y >= n->y + n->ch) sqlo_ed_scroll(&t->ed, 0, lh);
            sqlo_ed_drag(&t->ed, px - n->x, py - n->y);
            sqlo_ed_ensure_visible(&t->ed);
        }
    }
    /* a drag in progress is a picture that moves with the pointer: the bars, the
       selection, the carry and the resizes all ride on it, so every move of one
       is a frame (the gating below is for the plain hover, not for these) */
    if (a->dragBar != BAR_NONE || a->msgDrag || a->dragMM || a->dragRow >= 0 ||
        a->dragCol >= 0 || a->dragSplit >= 0 || a->dragText) chg = 1;
    /* A menu bar that is already open follows the pointer: sliding from one title
       to the next puts the first dropdown away and brings the second out. Once a
       menu is open the bar is being read, not crossed. What does NOT open is a
       menu raised by a pointer merely crossing the bar on its way to the window's
       close button: with nothing open, the bar stays quiet until a click asks. */
    if (a->openMenu >= 0 && a->modal.kind == MODAL_NONE &&
        a->dragBar == BAR_NONE && a->dragCol < 0 && a->dragSplit < 0 && !a->dragText &&
        a->dragRow < 0) {   /* a pointer carrying a name is crossing the bar, not reading it */
        int hit = ui_vm_hit(&a->vm, x, y);
        if (hit >= 0 && a->vm.n[hit].onClick == ui_click_menu_bar &&
            a->vm.n[hit].tagIdx != a->vm.n[a->openMenu].tagIdx) {
            a->lastMenu = a->vm.n[hit].tagIdx;   /* Esc and Alt go to what is showing */
            ui_open_menu(a, a->vm.n[hit].tagIdx);
            chg = 1;
        }
    }
    ui_vm_hover(&a->vm, x, y, ng_max(a->dt, 0.0001f));
    if (a->vm.hovered != hovBefore) chg = 1;
    /* the cursor is the pointer's own picture: it is measured here rather than
       left to the frame, or a move that skips the frame would leave the old one
       on screen - and a move that changes it is a frame's worth of change */
    ui_update_cursor(a);
    if (a->cursor != curBefore) chg = 1;

    /* The hand-drawn pointer states: the tab strip's hot tab and arrows, the
       context menu's hover band and submenu, the completion list's row, the
       minimap's preview, the explorer's row button and its tooltip, and the
       path dialog's offer row. Every one of them is read off a->mx/a->my by
       the painter at draw time, so each is compared against what the last move
       saw: a move that lands on the same state raises nothing, and one that
       moves the picture raises exactly one frame. The states a frame updates
       itself (the vm's hover crossfade, a tooltip's delay) are not raised here
       - they travel on the frame that is already owed. */

    /* the tab strip: the hot tab (its band, and the close X on it) and the two
       scroll arrows. The geometry the hit test reads is the one the last frame
       painted with, so the comparison is against what was painted. */
    {
        int ht = -1;
        ui_vm* tn = ui_node(a, "tabs");
        if (tn && y >= tn->y && y < tn->y + tn->ch) {
            int cb = 0;
            int h = ui_tab_hit(a, x, &cb);   /* the close box rides the tab, not the move */
            ht = (h == -2) ? -1 : h;   /* an arrow is not a tab */
        }
        if (ht != a->hoverTab) chg = 1;
        if (ui_strip_arrow(&a->tabStrip, x, y) != a->tabStrip.hot) chg = 1;
        if (ui_strip_arrow(&a->setStrip, x, y) != a->setStrip.hot) chg = 1;
    }
    /* the context menu: the hover band, the submenu's row, and the submenu's
       own open state - the panel opens off the pointer at draw time
       (ui_ctx_sub_update), so the move predicts what the next frame will do. */
    if (a->ctx.kind != CTX_NONE) {
        int ph = ui_ctx_contains(a, x, y) ? ui_ctx_row_at(a, y) : -1;
        int onPanel = ui_ctx_sub_contains(a, x, y);
        int pred = a->ctx.subOf;
        if (ph >= 0 && a->ctx.it[ph].nsub > 0 && a->ctx.it[ph].sub) pred = ph;
        else if (!onPanel) pred = -1;
        int fh = ph;
        if (fh < 0 && pred >= 0 && onPanel) fh = pred;
        int sh = (pred >= 0 && onPanel) ? ui_ctx_sub_row_at(a, y) : -1;
        if (pred != a->ctx.subOf || fh != a->ctx.hovSeen ||
            sh != a->ctx.shovSeen) chg = 1;
        a->ctx.hovSeen = fh; a->ctx.shovSeen = sh;
    }
    /* the completion list: the row the pointer highlights. The painter reads
       the row off the pointer and writes it to inl.sel, so a move onto another
       row of the list is a picture that moved; a move off the list changes
       nothing the painter would write. */
    if (a->inl.on && a->inl.n > 0) {
        int lh = ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE);
        int row = ng_max(lh + 6, NG_MENU_ITEM_H);
        if (x >= a->inl.x && x < a->inl.x + a->inl.w &&
            y >= a->inl.y && y < a->inl.y + a->inl.n * row) {
            int hov = (y - a->inl.y) / row;
            if (hov < a->inl.n && hov != a->inl.sel) chg = 1;
        }
    }
    /* the minimap's hover preview rides the pointer's own line, so every move
       over the strip is a picture that moved */
    if (a->mmOn && ui_mm_grab(a, x, y)) chg = 1;
    /* the explorer's row button and its tooltip: the button's hot light and the
       tooltip that explains the row are both drawn off the pointer, and the row
       under it is not the viewmodel's hover (the pane is one node). A move to
       another row - on or off the button - is a picture that moved: the light
       and the tooltip travel with it. */
    if (a->vm.hovered >= 0 && a->vm.hovered < a->vm.count &&
        !strcmp(a->vm.n[a->vm.hovered].id, "explorer")) {
        int row = ui_tree_row_at(a, y);
        int btn = 0;
        if (row >= 0 && row < a->nRow) {
            dat_obj* o = a->row[row];
            if (o && ui_tree_act_btn(o) >= 0) {
                ui_vm* pane = &a->vm.n[a->vm.hovered];
                int bx, by, bw, bh;
                ui_tree_act_rect(pane, pane->y + 2 + (float)(row * NG_TREE_ROW_H - a->treeScroll),
                                 NG_TREE_ROW_H, &bx, &by, &bw, &bh);
                btn = (x >= bx && x < bx + bw && y >= by && y < by + bh);
            }
        }
        if (row != a->treeHotRow || btn != a->treeHotBtn) chg = 1;
        a->treeHotRow = row; a->treeHotBtn = btn;
    }
    /* the path dialog's offer rows: the row under the pointer lights, and the
       light is read off the pointer at draw time */
    if (a->modal.kind == MODAL_PATH) {
        int hot = ui_path_hot(a, x, y);
        if (hot != a->modal.recHot) chg = 1;
        a->modal.recHot = hot;
    }
    if (chg) a->dirty = 1;
}
/* The combobox list is hand-drawn over whatever sits behind it, so its rows are
   not viewmodel nodes and the tree's hit test cannot find them. The press is
   answered here the way the context menu's rows are: a row picks, a press
   outside dismisses, a press on the box itself is left to the release (that is
   where the toggle belongs, or the press that closed the list would be
   reopened by the release that toggles it). Returns 1 when the pick consumed
   the press and nothing behind the list should see it. */
NG_MAYBE_UNUSED static int ui_combo_press(sqlo_app* a, int x, int y) {
    ui_combo* c = a->combo;
    if (!c || !c->open) return 0;
    /* The connect form's list is drawn above the form's own buttons, so a press
       aimed at Connect or Cancel lands inside the list's rows. Answering it with
       a row pick swaps the database the form holds for whichever row sits under
       the pointer (round 10: the form said teste, the session landed on
       Northwind) and the button never fires at all. The form's controls answer
       their own press, so they win wherever they are under the pointer; a row is
       a row only where no control of the dialog is. */
    if (a->modal.kind == MODAL_CONNECT) {
        int hit = ui_vm_hit(&a->vm, x, y);
        if (hit >= 0 && a->vm.n[hit].onClick &&
            !strncmp(a->vm.n[hit].id, "conn.", 5)) return 0;
    }
    int row = ui_combo_row_at(c, x, y);
    int onBox = x >= c->fld.x && x < c->fld.x + c->bw &&
                y >= c->fld.y && y < c->fld.y + c->bh;
    if (row >= 0) { ui_combo_pick(c, row); return 1; }
    if (!onBox) ui_combo_close(c);
    return row >= 0;
}

NG_MAYBE_UNUSED static void ui_mouse_press(sqlo_app* a, int x, int y, int btn) {
    a->dirty = 1;   /* stage 4: something changed; the desktop loop draws again */
    a->mx = x; a->my = y;
    if (a->modal.kind != MODAL_NONE && btn != 0) return;   /* no context menu behind a dialog */
    if (btn != 0) {
        /* right button: the context menu owns the point, and any open menu bar
           dropdown is dismissed */
        ui_close_menu(a);
        ui_ctx_target(a, x, y);
        return;
    }
    if (a->ctx.kind != CTX_NONE) {
        /* the submenu state is read off the pointer before the press is
           answered, so a click on a child row lands on the panel the pointer
           opened even in the frame the panel first appears */
        ui_ctx_sub_update(a);
        int i = ui_ctx_contains(a, x, y) ? ui_ctx_row_at(a, y) : -1;
        {
            /* a child row carries the same act and payload the flat row it
               replaced carried; a press inside the panel but off a row is a
               press that dismisses, the way the parent panel's padding is */
            int si = ui_ctx_sub_contains(a, x, y) ? ui_ctx_sub_row_at(a, y) : -1;
            const ui_menuitem* it = (i >= 0) ? &a->ctx.it[i]
                                 : (si >= 0) ? &a->ctx.it[a->ctx.subOf].sub[si] : NULL;
            int act = it ? it->act : ACT_NONE;
            const char* data = it ? it->data : NULL;
            /* A tree menu is a question about the row it was opened from, so its
               two universal items ride that row's connection and never the one in
               front. New Query: the window is bound to this row's connection and
               made current, so what is typed runs there - the connection never makes
               the tab by itself, this is the hand the row offers (a database row
               also stamps the database it names, as its own button does). Refresh:
               this row's catalog is the one re-read. From anywhere else - Ctrl+N,
               the toolbar, F5 - the window rides the connection in front, as before.
               A row with no live connection of its own falls through to the old
               front-connection behavior. */
            if (a->ctx.kind == CTX_TREE &&
                a->ctx.idx >= 0 && a->ctx.idx < a->nRow) {
                const dat_obj* o = a->row[a->ctx.idx];
                int slot = ui_owner_slot(a, o);
                if (act == ACT_NEW_QUERY && slot >= 0) {
                    ui_ctx_close(a);
                    if (o->kind == OK_DATABASE) ui_new_query_on(a, o);
                    else ui_new_query_on_conn(a, slot);
                    return;
                }
                if (act == ACT_REFRESH && slot >= 0) {
                    ui_ctx_close(a);
                    ui_refresh_slot(a, slot);
                    return;
                }
            }
            ui_ctx_close(a);                    /* a click outside only dismisses */
            if (act == ACT_DB_USE) { if (data) ui_db_use(a, data); }
            else if (act != ACT_NONE) ui_action(a, act);
            return;
        }
    }
    /* the combobox answers the press before the viewmodel does: its list is
       drawn over other nodes, and a pick or a dismiss decided here never
       reaches the widget behind it */
    if (ui_combo_press(a, x, y)) return;
    /* the completion list answers it the same way and for the same reason: its
       rows are drawn over the editor, and a pick decided here is the Tab pick -
       it commits the row and consumes the press, so no caret lands behind the
       list and the outside click that would shut the list never runs
       (ui_intelli_press) */
    if (ui_intelli_press(a, x, y)) return;
    /* the second press of a double click is already a double click: leaving that
       until the release puts a caret at the point for a frame first */
    a->dblClick = (a->nowMs - a->lastClickMs < NG_DBLCLICK_MS &&
                   ng_abs(x - a->lastClickX) < 6 && ng_abs(y - a->lastClickY) < 6);
    /* The hand-decorated window answers the pointer itself before any widget
       does: a press on the chrome strip drags the window (and a double click
       toggles the maximize), and the edges and corners resize it - the corners
       even over the strip, the way a decorated window's do. The strip's own
       controls (menu titles, window buttons) and any live scroll bar keep
       their presses; a host with no window of its own leaves sqlo_win_hook
       NULL and none of this runs. */
    if (a->winChrome && a->modal.kind == MODAL_NONE && a->ctx.kind == CTX_NONE &&
        a->openMenu < 0 && !ui_win_chrome_hit(a, x, y)) {
        /* the bands are surface pixels (ui_winzone.h); the pointer and the
           window size are logical units, so both convert here - once, at the
           one place that asks, and the cursor path asks the same way */
        float sc = a->scale > 0.0f ? a->scale : 1.0f;
        int z = ui_win_zone_at((int)(x * sc + 0.5f), (int)(y * sc + 0.5f),
                               (int)(a->w * sc + 0.5f), (int)(a->h * sc + 0.5f));
        ui_vm* st = ui_node(a, "title");
        int onStrip = st && st->visible && y >= st->y && y < st->y + st->ch;
        int corner = (z == UI_WINZONE_NW || z == UI_WINZONE_NE ||
                      z == UI_WINZONE_SW || z == UI_WINZONE_SE);
        if (z >= 0 && (corner || !onStrip) && !ui_win_bar_under(a, x, y)) {
            if (sqlo_win_hook) sqlo_win_hook(UI_WIN_RESIZE, z);
            return;
        }
        if (onStrip) {
            if (a->dblClick) { if (sqlo_win_hook) sqlo_win_hook(UI_WIN_MAX, 0); }
            else if (sqlo_win_hook) sqlo_win_hook(UI_WIN_DRAG, 0);
            return;
        }
    }
    int hit = ui_vm_hit(&a->vm, x, y);
    if (a->openMenu >= 0) {
        int inside = ui_vm_contains(&a->vm.n[a->openMenu], x, y);
        /* A press on another menu title is left open for the release to handle:
           that is where the toggle decision belongs, and closing here would have
           the press dismiss the very menu the release is about to reopen. */
        if (!inside && !(hit >= 0 && a->vm.n[hit].onClick == ui_click_menu_bar)) ui_close_menu(a);
    }
    /* the strip is part of the editor's rectangle but not part of its text */
    if (ui_press_minimap(a, x, y)) return;
    if (hit >= 0) {
        ui_vm* n = &a->vm.n[hit];
        ui_col_resize_begin(a, n, x);
        switch (n->tagKind) {
            case TAGK_SPLITV: a->dragSplit = 0; break;
            case TAGK_SPLITH: a->dragSplit = 1; break;
            case TAGK_EDITOR: {
                /* a press on a bar belongs to the bar: no caret move, no selection,
                   and - because the viewmodel never sees the press - no row selection
                   when the release comes back over the pane */
                if (ui_press_bars(a, x, y)) return;
                a->focus = UI_FOCUS_EDITOR;
                break;
            }
            case TAGK_TREE:
                a->focus = UI_FOCUS_TREE;
                ui_carry_press(a, x, y);        /* a name can be picked up off a row */
                break;
            case TAGK_GRID:
                if (ui_press_bars(a, x, y)) return;
                /* the pane under the pointer is the grid or the messages, and the
                   messages pane answers the press with the start of a mark */
                if (a->bottomTab == 1) { ui_press_messages(n, x, y); break; }
                a->focus = UI_FOCUS_GRID;
                break;
            case TAGK_FIND:   a->focus = UI_FOCUS_FIND; break;
            case TAGK_COMBO:
                a->focus = UI_FOCUS_COMBO;
                a->combo = (ui_combo*)n->tag;
                break;
            default: break;
        }
        if (n->onClick == ui_click_menu_bar) a->lastMenu = n->tagIdx;
    }
    ui_vm_click(&a->vm, x, y, 1);
}
NG_MAYBE_UNUSED static void ui_mouse_release(sqlo_app* a, int x, int y, int btn) {
    a->dirty = 1;   /* stage 4: something changed; the desktop loop draws again */
    a->mx = x; a->my = y;
    if (btn != 0) return;
    a->dblClick = (a->nowMs - a->lastClickMs < NG_DBLCLICK_MS &&
                   ng_abs(x - a->lastClickX) < 6 && ng_abs(y - a->lastClickY) < 6);
    ui_vm_click(&a->vm, x, y, 0);
    /* The release lands in whichever pane the pointer got to, and the viewmodel hands a
       release only to the node that took the press - so a carry that began in the
       explorer and ended in the query reaches no handler at all. This is where it is
       finished. */
    if (a->dragMoved == 1) ui_carry_drop(a, x, y);
    ui_carry_clear(a);
    a->lastClickMs = a->nowMs; a->lastClickX = x; a->lastClickY = y;
    a->dragSplit = -1;
    a->dragCol = -1;
    a->dragBar = BAR_NONE;
    a->dragMM = 0;
    a->dragText = 0;
    a->msgDrag = 0;
    a->dragF = NULL;
    a->dblClick = 0;
}
NG_MAYBE_UNUSED static void ui_wheel(sqlo_app* a, int x, int y, int lines, int cols) {
    a->dirty = 1;   /* stage 4: something changed; the desktop loop draws again */
    /* An open combobox list answers the wheel before anything else does (phase
       37): the list is drawn over the editor, the grid or a dialog, and a
       pointer over its rows is reading candidates, not scrolling what is behind
       them. Both doors: the combo that holds the pointer (a->combo, set by the
       press on the box) and the Connect form's own box, which the modal owns
       even while a->combo points elsewhere. Checked before the modal's claim on
       the window: the list belongs to the dialog, and its rows scroll inside
       it. */
    {
        ui_combo* cands[2]; int nc = 0;
        if (a->combo) cands[nc++] = a->combo;
        if (&a->modal.dbc != a->combo) cands[nc++] = &a->modal.dbc;
        for (int i = 0; i < nc; i++)
            if (ui_combo_list_hot(cands[i], x, y)) { ui_combo_wheel(cands[i], lines); return; }
    }
    if (a->modal.kind != MODAL_NONE) return;   /* the dialog has the window */
    int hit = ui_vm_hit(&a->vm, x, y);
    if (hit < 0) return;
    ui_vm* n = &a->vm.n[hit];
    switch (n->tagKind) {
        case TAGK_EDITOR: {
            ui_tab* t = ui_cur(a);
            if (!t) break;
            if (lines) sqlo_ed_recalc(&t->ed);
            sqlo_ed_scroll(&t->ed, -cols * ng_max(t->ed.charW, 1) * 4,
                           -lines * ng_max(t->ed.lineH, 1) * 3);
            break;
        }
        case TAGK_GRID: {
            ui_tab* t = ui_cur(a);
            if (a->bottomTab == 1) {            /* the pane is showing messages */
                if (!t) break;
                ui_scroll_wheel(&a->msgScroll, lines, NG_TREE_ROW_H,
                                  ui_msg_total_h(t), n->ch);
                break;
            }
            if (!t || ui_set(t)->ncols <= 0) break;
            if (a->gridDirty) ui_grid_measure(a);
            int rh = NG_TREE_ROW_H;
            ui_scroll_wheel(&a->gridScrollY, lines, rh, ui_set(t)->nrows * rh,
                              n->ch - rh - 4);
            a->gridScrollX = ng_max(a->gridScrollX - cols * 40, 0);
            /* The wheel moved the scroll, so clamp it here as the drag and the sort
               do. Without this a grid whose columns fit its pane still scrolls: the
               content slides left out of the viewport, the horizontal bar stays off
               (content <= view), and the columns it hid are out of reach - a few
               notches past the end leave an empty grid. */
            ui_grid_clamp(a);
            break;
        }
        case TAGK_TREE: {
            ui_scroll_wheel(&a->treeScroll, lines, NG_TREE_ROW_H,
                              a->nRow * NG_TREE_ROW_H, n->ch);
            break;
        }
        case TAGK_MESSAGES: {
            ui_tab* t = ui_cur(a);
            if (!t) break;
            ui_scroll_wheel(&a->msgScroll, lines, NG_TREE_ROW_H,
                              ui_msg_total_h(t), n->ch);
            break;
        }
        /* A row of tabs answers the wheel over itself. The pointer has to be on the
           row, because the wheel means "the thing under my hand": the query tabs and
           the answers are two different rows and one wheel turn cannot move both. */
        case TAGK_TABS:
            ui_strip_move(&a->tabStrip, -lines * NG_TAB_W / 2);
            break;
        case TAGK_SETTABS:
            ui_strip_move(&a->setStrip, -lines * a->setStrip.step / 2);
            break;
        default: break;
    }
}

/* map a key + modifier combination to a command (SSMS's bindings, plus the
   handful of editor shortcuts everyone assumes) */
NG_MAYBE_UNUSED static int ui_shortcut(int key, int mods) {
    if (key == UI_KEY_F5) return ACT_EXECUTE;
    if (!(mods & UI_CTRL)) return ACT_NONE;
    if (mods & UI_ALT) return ACT_NONE;
    if ((mods & UI_SHIFT)) {
        if (key == UI_KEY_LETTER('m')) return ACT_COLLAPSE_ALL;
        if (key == UI_KEY_LETTER('r')) return ACT_REFRESH;
        if (key == UI_KEY_LETTER('s')) return ACT_SAVE_AS;
        if (key == UI_KEY_CHAR('='))   return ACT_FONT_BIGGER;   /* Ctrl++ */
        if (key == UI_KEY_CHAR('+'))   return ACT_FONT_BIGGER;   /* a key that is '+' */
        if (key == UI_KEY_CHAR('_'))   return ACT_FONT_SMALLER;  /* Ctrl+_ : the same key */
        if (key == UI_KEY_PAD_PLUS)    return ACT_FONT_BIGGER;
        if (key == UI_KEY_PAD_MINUS)   return ACT_FONT_SMALLER;
        return ACT_NONE;
    }
    switch (key) {
        case UI_KEY_LETTER('r'): return ACT_EXECUTE;
        case UI_KEY_LETTER('n'): return ACT_NEW_QUERY;
        case UI_KEY_LETTER('w'): return ACT_CLOSE_TAB;
        case UI_KEY_LETTER('o'): return ACT_OPEN;
        case UI_KEY_LETTER('z'): return ACT_UNDO;
        case UI_KEY_LETTER('y'): return ACT_REDO;
        case UI_KEY_LETTER('x'): return ACT_CUT;
        case UI_KEY_LETTER('c'): return ACT_COPY;
        case UI_KEY_LETTER('v'): return ACT_PASTE;
        case UI_KEY_LETTER('a'): return ACT_SELECT_ALL;
        case UI_KEY_LETTER('f'): return ACT_FIND;
        case UI_KEY_LETTER('h'): return (mods & UI_SHIFT) ? ACT_REPLACE_ALL : ACT_REPLACE_OPEN;
        case UI_KEY_SPACE:     return (mods & UI_CTRL) ? ACT_COMPLETE : ACT_NONE;
        case UI_KEY_LETTER('k'): return ACT_COMMENT;
        case UI_KEY_LETTER('m'): return ACT_TOGGLE_FOLD;
        case UI_KEY_CHAR('-'):   return ACT_FONT_SMALLER;
        case UI_KEY_CHAR('='):   return ACT_FONT_BIGGER;
        case UI_KEY_CHAR('0'):   return ACT_FONT_DEFAULT;
        case UI_KEY_PAD_PLUS:    return ACT_FONT_BIGGER;
        case UI_KEY_PAD_MINUS:   return ACT_FONT_SMALLER;
        case UI_KEY_PAD_0:       return ACT_FONT_DEFAULT;
        default: return ACT_NONE;
    }
}

/* map a key press to an editor cursor move; returns 0 if the key is not one */
NG_MAYBE_UNUSED static int ui_ed_move(int key, int mods, ed_move* out) {
    switch (key) {
        case UI_KEY_LEFT:   *out = (mods & UI_CTRL) ? ED_WORD_LEFT  : ED_LEFT;      return 1;
        case UI_KEY_RIGHT:  *out = (mods & UI_CTRL) ? ED_WORD_RIGHT : ED_RIGHT;     return 1;
        case UI_KEY_UP:     *out = ED_UP;            return 1;
        case UI_KEY_DOWN:   *out = ED_DOWN;          return 1;
        case UI_KEY_HOME:   *out = (mods & UI_CTRL) ? ED_DOC_START  : ED_HOME;      return 1;
        case UI_KEY_END:    *out = (mods & UI_CTRL) ? ED_DOC_END    : ED_END;       return 1;
        case UI_KEY_PGUP:   *out = ED_PAGE_UP;       return 1;
        case UI_KEY_PGDN:   *out = ED_PAGE_DOWN;     return 1;
        default: return 0;
    }
}
/* Returns 1 when the keystroke changed the text. Whether the text changed is
   exactly what decides if the completion popup may open (ui_intelli_sync). */
NG_MAYBE_UNUSED static int ui_edit_key(sqlo_app* a, ui_tab* t, int key, int mods) {
    /* the popup owns navigation and Tab while it is open */
    if (a->inl.on && ui_intelli_key(a, key, mods)) return 0;
    int viewH = 0;
    ui_vm* n = ui_node(a, "editor");
    if (n) viewH = n->ch;
    ed_move m;
    if (ui_ed_move(key, mods, &m)) {
        sqlo_ed_move(&t->ed, m, (mods & UI_SHIFT) ? 1 : 0, viewH);
        sqlo_ed_ensure_visible(&t->ed);
        return 0;                                   /* the caret moved, the text did not */
    }
    switch (key) {
        case UI_KEY_ENTER:
        case UI_KEY_TAB:
            if (key == UI_KEY_TAB && (mods & UI_SHIFT)) { sqlo_ed_untab(&t->ed); ui_tab_dirty(a, t); }
            else if (key == UI_KEY_TAB) { sqlo_ed_tab(&t->ed); ui_tab_dirty(a, t); }
            else { ui_edit_group(a, t, 0); sqlo_ed_newline(&t->ed); ui_tab_dirty(a, t); }
            sqlo_ed_ensure_visible(&t->ed);
            break;
        case UI_KEY_BACKSPACE: sqlo_ed_backspace(&t->ed); ui_tab_dirty(a, t); sqlo_ed_ensure_visible(&t->ed); break;
        case UI_KEY_DELETE:    sqlo_ed_delete(&t->ed); ui_tab_dirty(a, t); break;
        default: return 0;
    }
    return 1;
}
NG_MAYBE_UNUSED static void ui_tree_key(sqlo_app* a, int key) {
    if (a->treeDirty) ui_tree_flatten(a);
    if (a->nRow == 0) return;
    /* Nothing is marked until the user marks it: the first key press takes the
       starting row instead of moving a mark nobody can see - the grid's rule for
       its own selection (ui_grid_key), followed here so both panes answer a key
       into an empty selection the same way. */
    if (a->treeSel < 0) {
        ui_tree_mark(a, 0);
        ui_vm* n0 = ui_node(a, "explorer");
        if (n0) ui_scroll_keep(&a->treeScroll, 0, NG_TREE_ROW_H, n0->ch);
        return;
    }
    if (key == UI_KEY_DOWN) a->treeSel = ng_clamp(a->treeSel + 1, 0, a->nRow - 1);
    else if (key == UI_KEY_UP) a->treeSel = ng_clamp(a->treeSel - 1, 0, a->nRow - 1);
    else if (key == UI_KEY_RIGHT) {
        dat_obj* o = a->row[ng_clamp(a->treeSel, 0, a->nRow - 1)];
        if (ui_can_expand(o->kind) && !o->expanded) ui_tree_toggle(a, o);
        else if (a->treeSel + 1 < a->nRow) a->treeSel++;
    } else if (key == UI_KEY_LEFT) {
        dat_obj* o = a->row[ng_clamp(a->treeSel, 0, a->nRow - 1)];
        if (ui_can_expand(o->kind) && o->expanded) ui_tree_toggle(a, o);
    } else if (key == UI_KEY_ENTER || key == UI_KEY_RIGHT) {
        dat_obj* o = a->row[ng_clamp(a->treeSel, 0, a->nRow - 1)];
        if (o->kind == OK_TABLE || o->kind == OK_VIEW) ui_script_select(a, o);
    }
    /* The mark moved: the connection the marked row hangs under keeps it as the
       place its tree comes back to when a tab switch asks for it. */
    ui_tree_remember(a);
    /* keep the selection on screen */
    ui_vm* n = ui_node(a, "explorer");
    if (n) ui_scroll_keep(&a->treeScroll, a->treeSel * NG_TREE_ROW_H,
                            NG_TREE_ROW_H, n->ch);
}
NG_MAYBE_UNUSED static void ui_grid_key(sqlo_app* a, int key, int mods) {
    ui_tab* t = ui_cur(a);
    if (!t || ui_set(t)->ncols <= 0) return;
    ui_vm* n = ui_node(a, "results");
    int rows = ui_set(t)->nrows;
    if (a->selRow < 0) { a->selRow = 0; a->selCol = 1; return; }
    if (key == UI_KEY_DOWN) a->selRow = ng_clamp(a->selRow + 1, 0, rows - 1);
    else if (key == UI_KEY_UP) a->selRow = ng_clamp(a->selRow - 1, 0, rows - 1);
    else if (key == UI_KEY_RIGHT) a->selCol = ng_clamp(a->selCol + 1, 1, ui_set(t)->ncols);
    else if (key == UI_KEY_LEFT) a->selCol = ng_clamp(a->selCol - 1, 1, ui_set(t)->ncols);
    else if (key == UI_KEY_PGDN) a->selRow = ng_clamp(a->selRow + (n ? n->ch / NG_TREE_ROW_H : 10), 0, rows - 1);
    else if (key == UI_KEY_PGUP) a->selRow = ng_clamp(a->selRow - (n ? n->ch / NG_TREE_ROW_H : 10), 0, rows - 1);
    else if (key == UI_KEY_HOME) a->selRow = (mods & UI_CTRL) ? 0 : a->selRow;
    else if (key == UI_KEY_END) a->selRow = (mods & UI_CTRL) ? rows - 1 : a->selRow;
    else return;
    /* scroll to keep the selection visible */
    if (n) {
        int rh = NG_TREE_ROW_H, hh = rh + 4;
        ui_scroll_keep(&a->gridScrollY, a->selRow * rh, rh, n->ch - hh);
        int x = 0;
        for (int c = 0; c < a->selCol; c++) x += a->colW[c];
        int bodyW = n->cw;
        if (x < a->gridScrollX) a->gridScrollX = x;
        else if (x + a->colW[ng_clamp(a->selCol, 0, a->ncols)] > a->gridScrollX + bodyW)
            a->gridScrollX = x + a->colW[ng_clamp(a->selCol, 0, a->ncols)] - bodyW;
        /* keep-if-visible set the offset above the range when a column narrower
           than the pane is reached; clamp it, as every other mover does */
        ui_grid_clamp(a);
    }
}
/* The grid's copy is the grid's: the row the row-number gutter chose (selCol
   still 0 - the grid draws no cell border for it, and that is what marks the
   pick as a whole row rather than a cell) copies whole, and a chosen cell
   copies alone. Ctrl+C and Ctrl+Ins both come through here, so either hand on
   the keyboard copies the same selection. A click past the last column leaves
   selCol at -1 - that is a spot on a row, not a cell, so it copies the row
   too, as a spreadsheet does. */
NG_MAYBE_UNUSED static void ui_grid_copy_key(sqlo_app* a) {
    if (a->selRow < 0) return;
    ui_action(a, a->selCol >= 1 ? ACT_COPY_CELL : ACT_COPY_ROW);
}
/* The modifier bit that a key of its own owns, or 0 for a key that is merely
   pressed together with some modifiers. */
NG_MAYBE_UNUSED static int ui_mod_of_key(int key) {
    switch (key) {
        case UI_KEY_SHIFT: return UI_SHIFT;
        case UI_KEY_CTRL:  return UI_CTRL;
        case UI_KEY_ALT:   return UI_ALT;
        default:           return 0;
    }
}
NG_MAYBE_UNUSED static void ui_key(sqlo_app* a, int key, int mods, int press) {
    a->dirty = 1;   /* stage 4: something changed; the desktop loop draws again */
    /* The mask a key event carries is the host's idea of what is held at that
       moment, and a key-release names the modifier being released as still held -
       X11's KeyRelease state includes the key that just changed. Copying that
       mask meant the app went on believing Shift was down after the user let go,
       so a mouse drag begun after a Shift+arrow selection kept extending from the
       anchor the keyboard had left behind. A modifier key therefore sets and
       clears its own bit here, and a->mods is driven by those self-keys alone:
       every other key leaves it alone and passes its own mask straight to the
       shortcut and focus handlers, so a transient phantom mask - the Ctrl|Alt
       an AltGr keydown carries on Windows - cannot leak into other consumers
       (mouse selection reads a->mods for Shift). */
    int own = ui_mod_of_key(key);
    if (own) a->mods = press ? (a->mods | own) : (a->mods & ~own);
    if (!press) return;
    /* A dialog owns the keyboard until it is answered. Everything below -
       including the shortcuts that would open a second question behind the
       first - stops here. */
    if (a->modal.kind != MODAL_NONE) { ui_modal_key(a, key, mods); return; }
    ui_tab* t = ui_cur(a);

    /* shortcuts first: they work whatever has focus */
    int act = ui_shortcut(key, mods);
    /* ...except the four that name a piece of text, when the keyboard is in the
       find box. There Ctrl+A selects the pattern, not the document behind the bar,
       and Ctrl+C takes the part of it marked. A shortcut going to the editor
       instead would mark the whole query, and the next character typed would
       replace every word of it - while the errand was one letter in a search. */
    /* ...and the combobox's editable box, for the same reason: a Ctrl+A in the
       box marks the box's text, not the query behind it. */
    if ((ui_focus_is_find(a->focus) ||
         (a->focus == UI_FOCUS_COMBO && a->combo && (a->combo->flags & UI_COMBO_EDITABLE))) &&
        (act == ACT_SELECT_ALL || act == ACT_COPY || act == ACT_CUT || act == ACT_PASTE))
        act = ACT_NONE;
    /* With the grid holding the keyboard, Ctrl+C is the grid's copy - the
       chosen cell or the chosen whole row - not the editor's selection
       hiding behind the results pane. Without this, Ctrl+C on a chosen cell
       copied whatever the query had marked, or said "Nothing selected". */
    if (act == ACT_COPY && a->focus == UI_FOCUS_GRID) {
        ui_grid_copy_key(a);
        return;
    }
    if (act != ACT_NONE) { ui_action(a, act); return; }

    if (key == UI_KEY_ESC) {
        /* one press closes the topmost thing, popup first - and a name in mid-air is
           the topmost thing there is, because it is what the pointer is holding. */
        if (a->dragRow >= 0 && a->dragMoved) { ui_carry_cancel(a); return; }
        if (a->ctx.kind != CTX_NONE) { ui_ctx_close(a); return; }
        if (a->inl.on) { ui_intelli_close(a); return; }
        if (a->combo && a->combo->open) { ui_combo_close(a->combo); return; }
        if (a->openMenu >= 0) { ui_close_menu(a); return; }
        if (a->findActive) { a->findActive = 0; a->focus = UI_FOCUS_EDITOR; return; }
        return;
    }
    if (key == UI_KEY_F1) { ui_action(a, ACT_HELP); return; }
    if (key == UI_KEY_F2) { ui_action(a, ACT_FIND); return; }
    if (key == UI_KEY_F3) { ui_action(a, ACT_FIND_NEXT); return; }
    if (key == UI_KEY_F6 && (mods & UI_SHIFT)) {
        /* Shift+F6 draws a one-pixel red line inside every quad. The frame is a pile
           of rectangles of nearly the same colour, and the pile is the design - so
           the only way to ask "why is that quad there, and why is that one 900
           pixels wide" is to make the rectangles visible. Shift, because F6 alone
           already means something, and this is the rarer question of the two. */
        a->gpu->outline = !a->gpu->outline;
        return;
    }
    if (key == UI_KEY_F6) {
        a->hudOn = !a->hudOn;
        /* Pressing the key starts the measurement. Without this the first window
           after the key is turned on divides counters running since the program
           started by the three frames this window has seen, and the overlay's
           first numbers are wrong by two orders of magnitude - the opposite of what
           an overlay is for. */
        if (a->hudOn) {
            ng_gpu_stats_reset(a->gpu);
            a->hudFrames = 0; a->hudWindow = 0.0;
            a->hudAccFrame = 0.0;
            /* The CPU percentage is measured, not averaged, and a measurement needs
               a baseline: the clock is read here so the first window closes against
               the moment the key was pressed. */
            a->hudPct = 0.0;
            if (a->hudCpuRead) a->hudCpuBaseMs = a->hudCpuRead();
            for (int k = 0; k < HUD_KINDS; k++) { a->hudSum[k] = 0; a->hudShow[k] = 0; }
            hud_counters(a->gpu, a->hudLast);
        }
        return;
    }
    /* F6 and not F3: F3 is find-next, which is a key people use and which no
       debugging overlay should take. F6 is free, and the overlay is the kind of
       thing only the person who reported a slow frame ever presses. */
    if (key == UI_KEY_INS && !ui_focus_is_find(a->focus) &&
        !(a->focus == UI_FOCUS_COMBO && a->combo && (a->combo->flags & UI_COMBO_EDITABLE))) {
        /* the other keyboard's copy/paste, for people whose left hand is already
           on the block: Ctrl+Ins copies, Shift+Ins pastes, Ctrl+Shift+Ins cuts.
           Checked here rather than in ui_shortcut because Shift+Ins carries no
           Ctrl at all and ui_shortcut bails out on that. */
        if ((mods & UI_SHIFT) && (mods & UI_CTRL)) { ui_action(a, ACT_CUT); return; }
        if (mods & UI_SHIFT)                       { ui_action(a, ACT_PASTE); return; }
        if (mods & UI_CTRL) {
            /* the same rule as Ctrl+C above: in the grid, Ctrl+Ins copies
               the chosen cell or row, not the editor's mark */
            if (a->focus == UI_FOCUS_GRID) { ui_grid_copy_key(a); return; }
            ui_action(a, ACT_COPY); return;
        }
        return;
    }

    if (ui_focus_is_find(a->focus)) {
        /* Enter means "find the next one" in the pattern box and "replace this one"
           in the replacement box - the one thing each box is for. Tab walks between
           the two rather than leaving the bar, because the pair is one errand.
           Everything else is what it means in a box of text: arrows, words,
           Backspace, Delete, the clipboard. */
        ui_field* f = (a->focus == UI_FOCUS_FIND) ? &a->findF : &a->replF;
        if (key == UI_KEY_ENTER) {
            if (a->focus == UI_FOCUS_FIND) ui_find_next(a);
            else ui_replace_one(a);
            return;
        }
        if (key == UI_KEY_TAB) {
            a->focus = (a->focus == UI_FOCUS_FIND) ? UI_FOCUS_REPLACE : UI_FOCUS_FIND;
            return;
        }
        if (ui_field_key(a, f, key, mods)) { a->findAt = 0; return; }
        return;
    }
    if (a->focus == UI_FOCUS_TREE) { ui_tree_key(a, key); return; }
    if (a->focus == UI_FOCUS_GRID) { ui_grid_key(a, key, mods); return; }
    /* The combobox owns its keys while it holds the keyboard: arrows and Enter
       walk and pick the open list, the editable box's caret keys are the field's
       own. Tab returns 0 - focus walks belong to the host's model, and the
       combobox leaves the walk alone. */
    if (a->focus == UI_FOCUS_COMBO && a->combo) { ui_combo_key(a->txt, a->combo, key, mods); return; }
    /* The messages pane is read-only: the shortcuts above (Ctrl+C among them)
       are its whole keyboard, and a letter or Backspace must not reach the
       editor behind it. */
    if (a->focus == UI_FOCUS_MSGS) return;
    if (!t) return;
    int typed = ui_edit_key(a, t, key, mods);
    ui_intelli_sync(a, typed);
}
NG_MAYBE_UNUSED static void ui_char(sqlo_app* a, unsigned cp) {
    a->dirty = 1;   /* stage 4: something changed; the desktop loop draws again */
    if (cp < 32 || cp == 127) return;
    /* A character delivered while Ctrl is held is not typing; it is the other half
       of a shortcut. A letter under Ctrl arrives as a control code and the line
       above drops it, but a digit or sign has no control form, so Ctrl+0 and
       Ctrl+= reach here as '0' and '='. Without this the size resets and the query
       gains a character it never had. Shift is not in the test - holding Shift is
       how half the characters on the keyboard are typed. Ctrl+Alt is not either:
       that is how AltGr arrives on Windows, so a character under Ctrl+Alt is
       typing (@, €, | on the DE layout). No shortcut conflict is possible -
       ui_shortcut bails out on any UI_ALT combo - so this cannot steal a binding. */
    if ((a->mods & UI_CTRL) && !(a->mods & UI_ALT)) return;
    if (a->modal.kind != MODAL_NONE) {
        /* typing goes to the box on screen, not to the editor behind the scrim */
        if (a->modal.kind == MODAL_CONNECT || a->modal.kind == MODAL_PATH) {
            ui_modal* m = &a->modal;
            if (m->kind == MODAL_PATH && m->selRec >= 0) {
                /* typed straight over an offer: the box starts again with this
                   character, because a path nobody typed is not a draft of the
                   path they are */
                ui_field* f = &m->f[F_FILE];
                f->v[0] = 0; f->caret = 0; f->a0 = -1;
                m->selRec = -1; m->foc = F_FILE;
            }
            if (m->kind == MODAL_CONNECT && m->selBr)
                /* a character is the box answering for itself, so the ring moves
                   back to the box rather than staying on the button */
                m->selBr = 0;
            if (m->kind == MODAL_CONNECT && m->foc == F_DB) {
                /* the Database box is a combobox: the character edits
                   its text, and the filtered list opens and follows behind it */
                ui_combo_char(a->txt, &m->dbc, cp);
                m->err[0] = 0;
                return;
            }
            if (m->foc >= 0) {
                ui_field_insert(&m->f[m->foc], cp);
                ui_field_view(a, &m->f[m->foc]);
            }
            m->err[0] = 0;
        }
        return;
    }
    if (ui_focus_is_find(a->focus)) {
        /* at the caret, not at the end of what is already there: a box you can
           only append to is a box you cannot fix a typo in */
        ui_field* f = (a->focus == UI_FOCUS_FIND) ? &a->findF : &a->replF;
        ui_field_insert(f, cp);
        ui_field_view(a, f);
        a->findAt = 0;
        return;
    }
    /* a typed character in the combobox is the box answering for itself: into
       the value, and the filtered list opens behind it */
    if (a->focus == UI_FOCUS_COMBO && a->combo) { ui_combo_char(a->txt, a->combo, cp); return; }
    ui_tab* t = ui_cur(a);
    if (!t || a->focus != UI_FOCUS_EDITOR) return;
    char u8[5];
    int n = ng_u8_encode(u8, cp);
    ui_edit_group(a, t, 0);
    sqlo_ed_insert(&t->ed, u8, n);
    ui_tab_dirty(a, t);
    sqlo_ed_ensure_visible(&t->ed);
    ui_intelli_sync(a, 1);
}

/* ---- stage 4: is anything still moving? ----------------------------------
   The desktop loop draws a frame only when something changed or something is
   still moving. The input handlers above cover "something changed"; this is
   the second half, read off the same state the draw reads. A picture that is
   about to change on its own - a ramp still travelling, a hover cross-fade
   still running, a tooltip's delay not yet up, the database list's worker not
   yet answered - keeps the loop drawing until it settles, so a settled surface
   costs the loop nothing, the way it costs the eye nothing. Every ng_expand
   ramp here is a window in the pool (libs/ui/ui_anim_pool.h): the widgets that
   start them register there, and the scan below replaces the hand-enumerated
   list, so the gate no longer names widgets one by one. A ramp that has landed reads
   as quiet: the pool's windows quantize on the same 1/256 grid ng_expand_q
   caps at 256, and the draw clips nothing past it. */
NG_MAYBE_UNUSED static int ui_anim_live(sqlo_app* a, double nowMs) {
    /* every ng_expand ramp in the program: the context menu and its submenu,
       the tree's reveal, the dialog's grow, the menu bar's dropdown, the two
       database lists and every segment pill - the same set the headless
       harness's shot_settle waits for, read off the pool the widgets register
       with instead of off fields this function enumerates. */
    if (ui_anim_pool_live(nowMs)) return 1;
    /* the viewmodel's hover cross-fades: a fade whose ramped progress has not
       reached the state bit it is heading for is a picture about to change.
       (The dropdowns' ramps are the pool's - one slot, UI_ANIM_VM_DROP, by
       ui_open_menu's one-dropdown-at-a-time rule.) */
    for (int i = 0; i < a->vm.count; i++) {
        const ui_vm* n = &a->vm.n[i];
        int q = (int)(n->hoverT * 256.0f + 0.5f);
        if (q != ((n->state & VM_HOVER) ? 256 : 0)) return 1;
        q = (int)(n->downT * 256.0f + 0.5f);
        if (q != ((n->state & VM_DOWN) ? 256 : 0)) return 1;
    }
    /* the tooltip's delay: the pointer settled on a control, the box has not
       come up, and only a frame brings it up (ui_update_tip) - a loop that
       skipped frames would never show it. */
    ui_vm* tip = ui_node(a, "tip");
    if (tip && !tip->visible && a->tipFor >= 0 &&
        a->nowMs - a->tipAtMs < NG_TIP_DELAY_MS) return 1;
    /* the database list's worker: its answer is applied by a frame
       (ui_conn_db_poll), and a loop that skips frames would never draw it. */
    if (ui_conn_db_pending()) return 1;
    return 0;
}

/* The caret's blink phase right now, for the desktop loop's dirty flag: -1
   when no caret is on screen, else sqlo_caret_on's answer for the clock the
   host passes. The loop compares it against the phase it last drew and draws
   again when the answer flips - the blink is a continuous animator, and a loop
   that skipped its ticks would freeze the caret mid-blink. The two places a
   caret is drawn ask it the same way: a focused text box (the dialog's fields
   and the find bar, on the app's hold clock - the dialog's database box reads
   the same clock through ui_caret_on), and the document's own caret while the
   keyboard is in the editor, on the tab's hold clock. */
NG_MAYBE_UNUSED static int ui_caret_phase(sqlo_app* a, double nowMs) {
    if (a->caretSolid) return 1;
    if (ui_focused_field(a)) return sqlo_caret_on(nowMs, a->caretHoldMs, 0);
    if (a->focus == UI_FOCUS_EDITOR) {
        ui_tab* t = ui_cur(a);
        if (t) return sqlo_caret_on(nowMs, t->ed.caretHoldUntil, 0);
    }
    return -1;
}
