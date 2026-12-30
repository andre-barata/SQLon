/*
SQLon - ui.h
The application layer: window state, the layout tree, the widgets it hosts
(object explorer, query tabs, editor, results grid, messages), the commands
behind menus/toolbar/shortcuts, and input routing. Shared verbatim by the
desktop build and the headless screenshot harness - those differ only in where
events come from (RGFW vs a script) and where pixels go (window vs PNG).

Rules this file sticks to:
  * the layout tree is built once; widgets that come and go (tabs, menus, the
    find bar) are drawn by a handful of custom nodes or pre-created overlay
    nodes, so the arena never churns while you work
  * the paint path allocates nothing; only actions (execute, connect, close a
    tab) allocate, and each frees what it replaced
  * nothing here names a window system: the clipboard goes through the two
    hooks declared below, which each host implements
*/
#ifndef SQLO_UI_H
#define SQLO_UI_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#include "ng_config.h"
#include "ng_common.h"
#include "ui_viewmodel.h"
#include "editor.h"
#include "dat_db.h"
#include "ui_options.h"   /* the Options dialog's record: theme, script case, transitions */
#include "dat_conn.h"
#include "ui_field.h"
#include "ui_fieldui.h"
#include "ui_skin.h"
#include "ui_scroll.h"
#include "ui_scrollbar.h"
#include "ui_strip.h"
#include "ui_anim_pool.h"  /* every ng_expand ramp's window; the gate scans it (ui_anim_live) */
#include "ui_combobox.h"
#include "ui_seg.h"
#include "ui_winzone.h"

/* Tabs the answer row can hold. It is a node count, not an answer count: the batch
   keeps every answer it produced (see dat_setlist), and a batch with more answers
   than this says so in the messages rather than losing one quietly. */
#define UI_SET_TABS      32
#define UI_MAX_MSGS     128      /* messages kept per tab               */
#define UI_FINDBAR_W  560    /* the find bar has one width, see ui_place_findbar */
#define UI_FINDBAR_H   74    /* two rows: the pattern above, the replacement below */
#define UI_REPLACE_MAX 10000 /* a replacement that contains its own pattern would
                                otherwise replace the document for as long as the
                                program runs; this is where it stops and says so */
#define UI_BOTTOMTAB_H  26
/* The row of tabs one batch's answers are switched with. Same height as the row
   above it so the two read as one strip of tabs rather than two widgets. */
#define UI_SETTAB_H     26
/* The chrome strip's height is the menu row's metric family, not a system
   metric: one menu-item row plus its breathing room, the same way the tab and
   toolbar rows are sized off NG_TABBAR_H / NG_TOOLBAR_H. */
#define UI_TITLEBAR_H   (NG_MENU_ITEM_H + 6)

#include "ui_keycodes.h"

/* commands: one id per thing the menus, toolbar and shortcuts can all do */
enum {
    ACT_NONE = 0,
    ACT_NEW_QUERY, ACT_CLOSE_TAB, ACT_OPEN, ACT_SAVE_AS, ACT_EXIT,
    ACT_UNDO, ACT_REDO, ACT_CUT, ACT_COPY, ACT_PASTE, ACT_FIND, ACT_FIND_NEXT, ACT_COMPLETE,
    ACT_REPLACE, ACT_REPLACE_ALL, ACT_REPLACE_OPEN,
    ACT_SELECT_ALL, ACT_INDENT, ACT_OUTDENT, ACT_TOGGLE_FOLD, ACT_COLLAPSE_ALL,
    ACT_EXECUTE, ACT_SHOW_RESULTS, ACT_SHOW_MSGS, ACT_SCRIPT_SELECT, ACT_COMMENT,
    ACT_CONNECT, ACT_DISCONNECT, ACT_REFRESH,
    ACT_SCRIPT_SEL, ACT_SCRIPT_INS, ACT_SCRIPT_UPD, ACT_SCRIPT_DEL,
    /* the same SELECT a table's row button writes into a tab, put on the
       clipboard instead: the Copy item a table's right-click offers beside its
       scripts. No tab opens for it - the clipboard is the whole answer. */
    ACT_COPY_SCRIPT,
    /* The two things a saved-but-shut connection in the explorer answers to: open it,
       or stop remembering it. */
    ACT_OFF_CONNECT, ACT_OFF_FORGET,
    /* what the server node's context menu toggles: the system databases the
       catalogue hides until this says otherwise */
    ACT_SHOW_SYSDBS,
    /* the same three statements, from the Tables folder rather than from a table: the
       folder has no name to fill in, so the table's name is a prompt like any other */
    ACT_TMPL_CREATE, ACT_TMPL_UPDATE, ACT_TMPL_DROP,
    ACT_COPY_CELL, ACT_COPY_ROW, ACT_COPY_COLNAME, ACT_SORT_ASC, ACT_SORT_DESC, ACT_CLOSE_OTHER,
    /* the editor's text size. Not a setting of the file - of the eyes reading it -
       so it belongs to the window and every tab inherits it. */
    ACT_FONT_BIGGER, ACT_FONT_SMALLER, ACT_FONT_DEFAULT,
    ACT_MIN, ACT_MAX, ACT_CLOSE_WND,
    ACT_HELP, ACT_ABOUT,
    /* the Options dialog: the Edit-menu row and the toolbar button open it, its
       OK commits the drafts and writes options.ini */
    ACT_OPTIONS, ACT_OPTIONS_OK,
    /* what the buttons of a modal dialog answer with */
    ACT_MODAL_CANCEL,
    ACT_CONNECT_OK, ACT_OPEN_OK, ACT_SAVE_PATH,
    /* a row of the database dropdown: run `USE [the row's name]` as its own
       batch. The name rides in the menu item's data, so the action id alone is
       only the marker that says the row was a database pick. */
    ACT_DB_USE,
    /* what the unsaved tab's question answers with: write the work out (Save
       As...), let it go (Don't Save), or let it go and every tab the batch
       queue still holds goes with it without asking again (Don't save any).
       Cancel is the modal's own ACT_MODAL_CANCEL - the question's last
       button. */
    ACT_CLOSE_SAVE, ACT_CLOSE_DISCARD,
    /* the two batch closings: every tab (the File menu's Close All), and every
       tab to the right of the one in front (the tab menu's Close All Tabs to
       the Right). Neither is a second close: both are a queue of
       ui_try_close_tab calls, so an unsaved tab in the queue asks its own
       question - the tab made current first, so the question is asked about a
       tab the person can see - and a Cancel ends the queue where it stands. */
    ACT_CLOSE_ALL, ACT_CLOSE_RIGHT,
    /* the question's fourth answer: the tab asked about goes now, and the
       batch queue still holding tabs finishes without asking about any of
       them - their copies go with the tabs. With no queue behind the question
       (the X on a single tab) it is Don't Save with a longer name. */
    ACT_CLOSE_DISCARD_ALL,
    /* The clipboard half of the table statements: "Script Select..." and its
       three siblings each open a panel of two doors - a new query window (the
       tab acts above, unchanged, are that door) or the clipboard with the same
       bytes. Added after everything above so no existing id moves. */
    ACT_SCRIPT_SEL_CLIP, ACT_SCRIPT_INS_CLIP, ACT_SCRIPT_UPD_CLIP, ACT_SCRIPT_DEL_CLIP,
    /* Programmability, both objects and both doors: a fresh CREATE skeleton or
       the object's definition asked of the server, written to a new query
       window or to the clipboard. The row the menu was opened on says which -
       the folder offers New, the object offers Modify. */
    ACT_NEW_PROC_TAB, ACT_NEW_PROC_CLIP,
    ACT_MOD_PROC_TAB, ACT_MOD_PROC_CLIP,
    ACT_NEW_FUNC_TAB, ACT_NEW_FUNC_CLIP,
    ACT_MOD_FUNC_TAB, ACT_MOD_FUNC_CLIP,
    /* "Script Alter Table..." / "Script Alter View...", the table's and the view's
       own ALTER doors: a table's is a shape over its current columns (SQL Server
       stores no table definition to fetch), a view's is the definition asked of
       the server and rewritten ALTER over its head. Both answer to the two
       destinations the statement rows answer to. */
    ACT_SCRIPT_ALT_TAB, ACT_SCRIPT_ALT_CLIP,
    /* "Script Create Table...", the table's own CREATE TABLE beside the ALTER
       row: the exact table the row was opened on - its target, its columns with
       their sizes - in the same two doors. Tables only: a view's definition is
       the ALTER door's, and the folder keeps the template it always had. */
    ACT_SCRIPT_CREATE_TAB, ACT_SCRIPT_CREATE_CLIP
};

/* what a custom / overlay node is, so input can be routed by identity */
enum { TAGK_NONE = 0, TAGK_TREE, TAGK_GRID, TAGK_EDITOR, TAGK_TABS, TAGK_MESSAGES,
       TAGK_SPLITV, TAGK_SPLITH, TAGK_FIND, TAGK_DROPDOWN, TAGK_TIP, TAGK_MODAL,
       TAGK_SETTABS,
       /* a reusable combobox node (libs/ui/ui_combobox.h); tag points at the
          ui_combo. Added last so no existing tagKind number moves. */
       TAGK_COMBO,
       /* one of the chrome strip's three window buttons (min / max / close);
          input routes the press to the host, not to a widget */
       TAGK_WINBTN };

/* ---- scroll bars -----------------------------------------------------------
   The widget and its geometry live in libs/ui/ui_scrollbar.h; what stays here is
   the app's own list of which bar a drag has hold of. */
enum { BAR_NONE = -1, BAR_ED_V, BAR_ED_H, BAR_GRID_V, BAR_GRID_H, BAR_MSG_V };


enum { UI_FOCUS_EDITOR = 0, UI_FOCUS_TREE, UI_FOCUS_GRID, UI_FOCUS_FIND, UI_FOCUS_REPLACE,
       UI_FOCUS_NONE,
       /* The messages pane: added AFTER UI_FOCUS_NONE on purpose - the scripts
          pin NONE's number in `expect focus <n>`. The pane is read-only; the
          keyboard sitting here means Ctrl+C copies the marked messages. */
       UI_FOCUS_MSGS,
       /* The combobox: same rule - added after NONE, so the pinned
          numbers hold. A click on a TAGK_COMBO node puts the keyboard here;
          keys and chars route through a->combo while it stands. */
       UI_FOCUS_COMBO };

/* Is the keyboard in one of the find bar's two boxes? Asked this way so that a new box
   on that bar cannot be forgotten by a check that answers for the pattern box
   alone (`a->focus == UI_FOCUS_FIND`). */
NG_MAYBE_UNUSED static int ui_focus_is_find(int f) { return f == UI_FOCUS_FIND || f == UI_FOCUS_REPLACE; }

/* UI_FOCUS_NONE stays last, on purpose: two scripts assert "nothing here has
   the caret" as `expect focus <number>`, so inserting a state after NONE would
   silently redefine what they assert. Adding before it is fine as long as the
   scripts are read and their numbers re-pinned - which is what adding
   UI_FOCUS_REPLACE did. */

/* The cursor the UI wants under the pointer. The choice lives here rather than
   in the host so that the headless harness can see it too (it is printed by
   `dump`), and the host only has to map it onto a system cursor. */
enum { SQLO_CUR_ARROW = 0, SQLO_CUR_IBEAM, SQLO_CUR_SIZE_WE, SQLO_CUR_SIZE_NS,
       SQLO_CUR_HAND, SQLO_CUR_SIZE_NWSE, SQLO_CUR_SIZE_NESW, SQLO_CUR_COUNT };

typedef struct { char text[NG_MSG_MAX]; int kind; int line; } ui_msg;   /* 0 info, 1 error, 2 ok;
                                                                            line = 0-based editor line, -1 */

/* one row of a menu, whether it sits in the menu bar or in a context menu.
   label "" is a separator; act ACT_NONE draws the row dimmed. */
/* data is the row's payload where the label alone is not enough: the database
dropdown's rows carry the name the USE will name, which is not always the label
(the tree's database nodes can carry a path in the label). NULL everywhere
else; the builder zeroes it so a stale row from the last menu cannot leak. */
typedef struct ui_menuitem {
    const char* label; int act; const char* key; int icon; const char* data;
    /* A submenu row's child rows: a fixed array the builder owns (static
       storage - the paint path allocates nothing), opened to the right of the
       row when the pointer lands on it. The menu bar's and the dialog's rows
       leave both zero: only the context menu opens them. */
    const struct ui_menuitem* sub; int nsub;
} ui_menuitem;

/* what was right-clicked, so the menu can be built from it */
enum { CTX_NONE = 0, CTX_TREE, CTX_GRID_CELL, CTX_GRID_HDR, CTX_TAB, CTX_EDITOR };
#define UI_CTX_MAX 20
typedef struct {
    ui_menuitem it[UI_CTX_MAX];
    int n;
    int x, y, w, h;
    int keyW;                 /* width of the measured shortcut column  */
    int kind, idx;            /* target kind, and its tree row / column  */
    /* The submenu: which row is expanded (an index into it[], -1 while
       nothing is) and where its child panel sits. The child rows live on the
       item itself; the panel is measured and placed when the row opens, so
       draw, press and dismiss all read the one rectangle. */
    int subOf;                /* expanded row's index in it[], -1 = none */
    int subX, subY, subW, subH;   /* the child panel's rect */
    int subKeyW;              /* the child panel's measured shortcut column */
    /* What the next frame will light, predicted by the move (ui_mouse_move
       compares against these to decide whether a move is a picture that moved):
       the parent band's row, the child panel's row, and subOf above as the open
       state the prediction stands on. -1 = none. */
    int hovSeen, shovSeen;
    /* expand-from-origin ramps (stage 3): the menu grows out of the click
       point it was opened at, the child panel out of its parent row's top
       edge - both fixed-size, both read off the app's clock. */
    ng_expand anim, subAnim;
} ui_ctxmenu;

/* The completion popup. Rows are rebuilt on every keystroke, so like the
   context menu it is drawn by hand rather than as viewmodel nodes. Which names
   appear, and in what order, is decided by dat_sql_complete() in dat_sql.h and
   tested there; this struct only holds what is on screen. */
#define UI_INTELLI_MAX   40                       /* rows on screen        */
#define UI_INTELLI_OBJ   240                      /* catalog names scanned */
#define UI_INTELLI_TABLES 64                      /* catalog levels a keystroke may open */
#define UI_INTELLI_MINW  170
#define UI_INTELLI_MAXW  420
#define UI_INTELLI_EDGE  7
#define UI_INTELLI_GAP   14                       /* name to owner         */
typedef struct {
    dat_cand   it[UI_INTELLI_MAX];
    int         n, total, sel;
    int         on;
    int         x, y, w, h;
    int         start, end;       /* the word in the document it replaces */
    int         kind;             /* dat_qkind the list was built for    */
    char        qual[NG_NAME_MAX];
    /* the word the popup was dismissed at: accepted or pushed away with Escape.
       Until the word changes, auto-open stays quiet - otherwise committing
       "BusinessEntityID" with Tab reopens a popup for the word it just typed,
       and Escape would be ignored one keystroke later. */
    char        last[NG_NAME_MAX];
} ui_intelli;

typedef struct {
    sqlo_editor ed;
    char     title[NG_NAME_MAX];
    /* Where this query came from and where Save As writes it, empty until a file
       is named. It is kept beside the title rather than instead of it: the tab says
       "orders", the status line and the dialog say "build/orders.sql", and a Save
       As on a tab that has a path is offered that path to start from. */
    char     path[NG_PATH_MAX];
    int      modified;
    /* Hot exit. `bak` is this tab's number in the unsaved folder, 0 when the tab
       has never been dirty or the folder is not there; the backup is written the
       moment the tab becomes dirty (ui_tab_dirty) and retired by a Save As that
       wrote the work out or a close that took the tab away. The two hashes say
       when a rewrite would change nothing. `memo` is the connection this tab last
       ran on - never a password - so a tab that comes back from a backup can be
       told what to open when something is asked of it. */
    int      bak;
    int      bakLen;
    unsigned bakHash;
    unsigned bakMetaHash;
    int      hasMemo;
    dat_conninfo memo;
    /* Which open connection this query runs against. A tab keeps its own answer
       because a window with two servers open is exactly where "run this" has two
       meanings; the toolbar names the number, and picking a table from another
       connection's tree moves it - running a query elsewhere with a name from a
       tree asks about a table that is not there. -1 until a connection is open. */
    int      live;
    /* The database this tab last ran USE against on its connection.
       The toolbar's database combobox shows the current tab's database, so two
       tabs on one connection can sit on different databases without either
       forgetting the other's. Empty until a USE names one; then it tracks the
       connection's curDb, which is the same thing the server answers. */
    char     db[NG_NAME_MAX];
    /* The row sets the last execution returned, in server order. One batch can answer
       with more than one table - `select 1; select 2;` is two - and the grid shows
       one at a time, so a second answer must be reachable, not a line in the
       messages. Heap-allocated: a set is ~13 KB before its rows, so a tab that ran
       one query pays for one. NULL when nothing has run. */
    dat_result* set;
    int      nSet;                /* row sets held, in execution order   */
    int      setShown;            /* which of them the grid draws, -1 none */
    ui_msg   msg[UI_MAX_MSGS];
    int      nMsg;
    double   elapsedMs;
    int      ran;                 /* executed at least once           */
    double   lastEditMs;          /* for grouping a run of keystrokes into one undo step */
    /* Column widths the user dragged, per tab: two tabs can be showing different
       result sets, and a width remembered for one must not be applied to the
       other. 0 = measure it from the data. */
    int      colUser[NG_MAX_COLS + 1];
} ui_tab;


/* ---- the sections of this file, in the order they were written in it. -----
   ui.h is the application layer and these are its parts. The split is mechanical
   and the order is not free: a section may call what is defined above it. The
   screenshots say a reshuffle did not move a pixel.

   Seven files rather than twenty-one: the fifteen sections under 300 lines of
   code are the sections of ui_misc.h, in the order they are named below. */
#include "ui_misc.h"
#include "ui_backup.h"
#include "ui_grid.h"
#include "ui_modal.h"
#include "ui_conn.h"
#include "ui_action.h"
#include "ui_layout.h"
#include "ui_input.h"

#endif /* SQLO_UI_H */
