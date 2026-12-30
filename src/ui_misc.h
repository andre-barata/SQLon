/* SQLon - ui_misc.h
   the fifteen ui.h sections too small to be files of their own (under ~400 code
   lines each; the four big ones - ui_modal, ui_conn, ui_action, ui_input - stayed
   files). One translation unit, included by ui.h in the order ui.h used, nowhere
   else: functions are static and a section may call what is defined above it, so
   the small sections precede the four big files - which
   costs forward declarations, named below where their types exist. */

/* A memset the compiler is not allowed to delete: the stack copies of a typed
   password must go away even on the paths that never read them again. A plain
   memset on a dead local is free to vanish; the volatile walk is not. Spelled
   here because glibc's explicit_bzero is not in the mingw headers. Defined ahead
   of the first section so every section after it - the modal's, the connection's -
   can reach it. */
static void ui_bzero(void* p, size_t n) {
    volatile unsigned char* v = (volatile unsigned char*)p;
    while (n--) *v++ = 0;
}

/* ==== dialogs and modals ==== */
/* A question that stops the console until it is answered - so far, closing a tab
   with unsaved edits, or quitting with several. One frame serves both: a scrim
   that owns the pointer, a panel and a button row measured from their own text.
   Modality comes from the view model, not a flag: the scrim is a full-window
   overlay added last and the hit test walks back to front, so the pointer cannot
   reach below; the keyboard is gated separately, a keystroke skipping the hit
   test. The dialog grows out of its own centre over NG_POPUP_EXPAND_MS and the
   scrim fades in on the same ramp; the harness settles the ramp before every
   shot (shot_settle), so the timed reveal costs the session nothing. */
#define UI_RECENT_MAX NG_RECENT_MAX
/* Four buttons: the unsaved question is the only dialog that carries four
   (Save As... / Don't Save / Don't save any / Cancel); the forms and path box
   declare two and the opener gives them two. The count is also the node count
   the build lays out once - a dialog that shows three wears the fourth hidden. */
#define UI_MODAL_MAXB 4
/* The dialog numbers are the test protocol's as much as the code's: 2 was the
   quit dialog, which hot exit replaced with silent backups, and stays here
   reserved so the numbers the scripts assert on never move under it. 1 is the
   unsaved-tab question again - closing a tab is the person's decision, and the
   number 1 belongs to it. */
enum { MODAL_NONE = 0, MODAL_UNSAVED, MODAL_QUIT, MODAL_CONNECT, MODAL_PATH,
       MODAL_OPTIONS };   /* the Options dialog; appended at the end so the numbers
                            the scripts assert on never move under it */
/* the two questions a path box answers */
enum { PATH_ASK_OPEN = 0, PATH_ASK_SAVE = 1 };

/* A one-line text box inside a dialog, deliberately not the editor: a form field
   needs a caret, insertion, backspace, arrows, Home/End, clipboard and selection,
   and none of the editor's folds, wrapping, gutter or undo. The caret blinks as
   in the editor - it marks which of the panel's boxes the keyboard works on -
   and stays solid NG_CARET_HOLD_MS after anything moved it, so it never winks
   out under the hand that is editing. */
/* The box itself - value, caret, selection - is ui_field, in libs/ui/ui_field.h,
   so the Connect form's five boxes, the path box and the find bar edit text the
   same way. What stays here is the window-bound part: measuring, drawing, and
   turning a key code into a call. The limit is UI_FIELD_MAX, same header. */

/* Field slots are fixed, so a value survives the type toggle changing which
   fields are on screen. */
enum { F_FILE = 0, F_SERVER, F_PORT, F_USER, F_PASS, F_DB, UI_MODAL_MAXF };
/* SQL Server first. The order is the order the control is drawn in, and the
   question this one answers is "which server am I talking to" - so the product
   whose name the user is most likely to have typed is the one on the left. */
enum { CONN_T_TSQL = 0, CONN_T_SQLITE };
enum { CONN_A_SQL = 0, CONN_A_WIN };
/* The SQLite half's file-mode selector: which of the two things a file name is.
   New File is the first cell - the order the question is asked in - while Open
   Existing is the default: the box the selector sits above is seeded with a
   name that is already there, and the least surprising answer for a name that
   is there is to open it. It decides which dialog Browse asks for; Connect
   itself opens SQLite's normal way, which creates a name that is not there and
   opens one that is. */
enum { CONN_FMODE_NEW = 0, CONN_FMODE_OPEN, UI_CONN_FMODE_N };

/* ---- a row of things wider than the row it sits in ---------------------
   The query tab strip and result-set tab row outgrow the window; the offset,
   arrow and press machinery that owns them now lives in libs/ui/ui_strip.h
   (ui_strip_*), like the scroll bars' in libs/ui/ui_scrollbar.h. */

typedef struct {
    int    kind;
    int    tab;                            /* tab the question is about, -1 = all */
    char   q[NG_LABEL_MAX];              /* the question, one line             */
    char   sub[NG_LABEL_MAX];            /* what is at risk, wrapped to two    */
    char   sub2[NG_LABEL_MAX];
    int    act[UI_MODAL_MAXB];
    char   label[UI_MODAL_MAXB][NG_NAME_MAX];
    int    nbtn, sel, def;
    int    px, py, pw, ph;                 /* the panel, inside the overlay      */
    /* The grow-from-center ramp: started by every opener
       (ui_modal_open, ui_modal_open_path), read by the paint that scales the
       panel and everything in it out of the centre. Fixed size, no allocator,
       like every animation state here. */
    ng_expand anim;
    int    bx[UI_MODAL_MAXB], bw[UI_MODAL_MAXB], by, bh, hy;

    /* the form dialogs (so far: "Connect to Database") */
    ui_field f[UI_MODAL_MAXF];
    int    nF, foc, defF;                  /* foc indexes f[], -1 = nothing. defF is
                                              the box Enter edits in a form; -1 means
                                              Enter presses the default button. */
    int    type;                           /* CONN_T_SQLITE or CONN_T_TSQL       */
    int    auth;                           /* CONN_A_SQL or CONN_A_WIN           */
    int    enc;                            /* NG_ENC_*: asked for, not negotiated */
    int    vis[UI_MODAL_MAXF], nVis;       /* which f[] entries the type shows   */
    char   err[NG_MSG_MAX];              /* the last failed attempt, in place  */
    int    rx[2], rw[2], ry, rh;           /* the "Connection type" control      */
    int    ax[2], aw[2], ay, ah;           /* the "Authentication" control       */
    int    ex[3], ew[3], ey, eh;           /* the "Encryption" control           */

    /* the path box (MODAL_PATH): which question it is answering, and the paths
       this session has already read or written, offered under the box */
    int    ask;                            /* PATH_ASK_OPEN or PATH_ASK_SAVE     */
    int    nRec;                           /* how many rec[] entries are in use  */
    int    rec[UI_RECENT_MAX];             /* indices into a->recent[], nearest first */
    int    recY[UI_RECENT_MAX];            /* where each offer line was drawn    */
    int    recX, recW;                     /* the band an offer answers on: the
                                              highlight, hover and click all use
                                              this one rectangle - or rows light
                                              up where a click does nothing */
    int    errY;                           /* the refusal, in its own line       */
    int    recLabY;                        /* the line above the offers          */
    int    recH;                           /* the height of one offer line       */
    int    selRec;                         /* -1 = the box itself, else an index into rec[] */
    int    recHot;                         /* the offer row under the pointer, -1 = none;
                                              ui_mouse_move compares against it, so every
                                              opener seeds it (ui_modal_open_path does) */

    /* The SQLite half of the Connect form asks for a file name, so a button beside
       the box asks the system for one; the SQL Server half has none (a server is
       not a file), so brOn says which half has one. selBr is the keyboard ring
       stop that makes it a button rather than a picture of one. */
    int    brOn, brX, brY, brW, brH;
    int    selBr;

    /* The SQLite half's New File / Open Existing pair, above the file's box:
       fx/fw are the two cells (New File first, the order on screen), fy/fh the
       row they sit on. `fmode` names the half chosen - CONN_FMODE_NEW or
       CONN_FMODE_OPEN, the latter the default every time the form opens. It
       decides which dialog Browse asks for; Connect itself opens SQLite's
       normal way, which creates a name that is not there and opens one that is. */
    int    fmode;
    int    fx[2], fw[2], fy, fh;           /* the "New File / Open Existing" control */

    /* The form's four segmented controls (type, auth, enc, fmode), one slide
       state each (libs/ui/ui_seg.h): the segment the pill shows as on and the
       ramp it slides on when the choice changes. Seeded by ui_modal_open, moved
       by the click that answers the control, read by the paint. Fixed size,
       no allocator, like every animation state here. */
    ui_seg_slide seg[4];

    /* The Options dialog (MODAL_OPTIONS): the three draft choices its controls
       answer with - theme, default script case, animated transitions - each with
       its own slide state, and the three controls' rectangles: track x, cell
       width, y; the height is shared. Seeded by ui_modal_open_options from the
       app's settings, moved by the clicks that answer the controls, read by the
       paint; the OK copies the drafts onto the app and writes options.ini. */
    int    optT, optC, optA;               /* the drafts, OPT_* values */
    ui_seg_slide segOpt[3];
    int    ox[3], ow[3], oy[3], oh;

    /* The height ramp: the type and the auth presses pick the boxes the form
       shows, and the boxes are the height, so those presses also start a ramp
       on the panel's content height, riding that press's pill slide - the same
       t0, the same q, the NG_POPUP_EXPAND_MS family - so the panel and the pill
       start and land together. hFrom is the content height the ramp left, hSeg
       the slide it rides (-1 when no press has armed one). The top block keeps
       its place under the panel's top and the button row its place above the
       panel's bottom (ui_modal_place anchors both); only the empty body between
       them stretches. The enc and the fmode presses decide what the form asks,
       not how much of it there is, and arm no ramp: a validation line arriving
       mid-flight (it adds height) must not stretch the panel for a press that
       never changed the height. hRamp is this frame's reading - 0 no ramp,
       1 contracting, 2 growing - computed by ui_place_modal before the draw and
       the node placement read it. The swap fields are the set the press left
       behind: contracting answers with the new set on the first frame, growing
       keeps this set on top until the last one. Fixed size, no allocator, like
       the slides. */
    int    hFrom;                        /* the content height the ramp left, px */
    int    hSeg;                         /* the slide the height rides, -1 none  */
    int    hRamp;                        /* this frame's reading: 0/1/2          */
    int    swapType;                     /* the set the press left behind          */
    int    swapNVis;
    int    swapVis[UI_MODAL_MAXF];

    /* The Database box: an editable combobox wearing the F_DB slot's
       rectangle. Its items live in ui_conn.h's pool and its text (dbc.fld) is
       what Connect sends as the default database; m->f[F_DB] keeps the value the
       form was seeded with, and the two are seeded together. */
    ui_combo dbc;
} ui_modal;


/* ==== application state ==== */
/* The connections this session has open, several at once, each with its catalog
   tree beside it in the explorer - the only place they are all visible together.
   SQLO_LIVE_MAX caps the open ones, not the saved (`conns`, bigger); reaching the
   cap is refused in the messages rather than by quietly closing a tree. */
#define SQLO_LIVE_MAX 8
typedef struct {
    dat_db   db;
    dat_obj* root;               /* this connection's catalog tree, owned here */
    /* The node this connection's tree comes back to when a tab switch asks for
       it: the row the user last marked inside it, its root until then. A mark
       is a pointer into the tree above, so it is cleared wherever that tree is
       freed or rebuilt - the connection keeps the place, never the node of a
       tree that is gone. Slots shift when a connection closes, and the shift
       moves these structs with it: identity is the connection, not the slot. */
    dat_obj* sel;
} sqlo_live;

typedef struct sqlo_app {
    ui_vmroot vm;
    ng_gpu*   gpu;
    ng_text*  txt;
    ng_sprites* spr;
    ng_sprites* logo;          /* the titlebar's app icon: one full-colour cell */
    int       w, h;
    /* Device pixels per logical pixel, from the display. The layout works in
       logical units and the pointer arrives in them; the window's own grab
       bands (ui_winzone.h) are measured in pixels of the surface, so the one
       place that asks the bands converts through this number. The hosts set it
       (desktop: the monitor's scale; harness: 1) and ui_init starts it at 1,
       so a zeroed app can never band against a scale of nothing. */
    float     scale;
    double    nowMs;
    float     dt;
    /* The profiling overlay, on F6. Debug only, off at startup and never turned on
       by a script: it must not move a pixel of a screenshot or land where the
       contrast passes measure. Only the host knows the frame time and the machine's
       CPU clock, so it hands the numbers in through ui_hud_note and hudCpuRead;
       the overlay reads them and says nothing about them. */
    int       hudOn;
    double    hudMsFrame;               /* average frame span over the current window */
    double    hudPct;                   /* cpu%: the process's CPU time over wall time,
                                           measured over the window that just closed */
    double    hudCpuBaseMs;             /* process CPU ms when the current window began */
    double  (*hudCpuRead)(void);        /* host: the process's CPU time in ms; NULL: not measured */
    int       hudFrames;                /* frames in the window in progress */
    /* The batcher's five counters, as a running per-frame average. Indexed by kind:
       0 quads, 1 flushes, 2 state breaks, 3 scissor changes, 4 rounded rounds. */
    long      hudLast[5], hudSum[5], hudSelf[5], hudShow[5];
    double    hudAccFrame;              /* sum over the window in progress */
    double    hudWindow;                /* when the current window began */
    /* Which box has the keyboard decides where the caret is drawn, and it must stay
       solid a moment after any move. Watching the state (box, caret, text, mark)
       makes the hold cover a caret moved by key, click, drag, double click or a
       form filled from a saved connection - each would otherwise need its own
       call, and one would be forgotten. */
    double    caretHoldMs;
    /* SQLO_CARET_SOLID: the caret stays lit instead of blinking. The headless
       harness owns its clock (it counts frames) and measures the blink by sweeping
       `caretOn` and asserting the period; a suite driving the real binary owns no
       clock - its screenshot lands when the frame budget runs out, at an arbitrary
       blink phase. An x11 pair comparing a held key against the same number of taps
       failed on a loaded machine over two pixels of caret: waiting for the picture
       to stop changing cannot fix a picture correct now and wrong a second later. */
    int     caretSolid;
    ui_field* caretWasF;
    int     caretWas, caretWasLen, caretWasSel;
    /* the same diff, for the document's caret: which tab, where its caret sits,
       where its selection is anchored */
    ui_tab* caretWasTab;
    int     caretWasEd, caretWasAnchor;

    /* connection and object explorer */
    /* The open connections, and the one the editor, grid and completion list talk
       to. A tab names its slot (`ui_tab.live`) and never changes it: one tab, one
       connection for the tab's life. The slot in front is derived from that tab
       (ui_live_sync), not remembered; `curLive` can name the slot past the last
       open one - the none-connection a tab whose connection was closed talks to. */
    sqlo_live  live[SQLO_LIVE_MAX + 1];
    int        nLive;
    int        curLive;
    dat_obj*  row[NG_MAX_TREE];/* flattened visible explorer rows   */
    int        nRow, treeScroll, treeSel, treeDirty;
    /* The expand reveal: the ramp that uncovers the children block a click just
       opened, from the parent's foot
       (ui_draw_tree); treeAnimNode names the node whose block is animating,
       NULL when no ramp runs. A collapse does not run the ramp - it snaps,
       like every other closing surface: ui_tree_toggle kills any ramp in
       flight, the flatten has already dropped the block's rows and the rows
       below have already snapped up under them. The node is only ever
       compared, never dereferenced, so a tree that goes away mid-ramp (a
       disconnect) ends the ramp quietly. */
    ng_expand  treeAnim;
    dat_obj*   treeAnimNode;
    /* Set by ui_tab_start when the app opens on tabs it restored: the first
       frame aims the explorer at the tab in front, once - the highlight a click
       on that tab would make, without the click. Spent by the frame that reads
       it, so no later frame follows a tree nobody asked about. */
    int        openFollow;
    /* The crossover guard: a node whose stamp names a different connection than
       the tree it hangs under is counted here (ui_tree_flatten_rec). Objects of
       one connection listed in another's tree is what this counts, and every
       headless script walk fails on a count above zero at the end of its run -
       the explorer is not allowed to show what it cannot prove. */
    int        ownBad;
    /* The saved connections that are not open, as rows at the bottom of the
       explorer. Rebuilt with the tree, because the saved list changes (a connection
       made, one forgotten) at the same moments the tree is redrawn anyway. */
    dat_obj*  offRoot[NG_CONN_MAX];
    /* Which saved record each row above stands for. Not the same numbering: the rows
       skip the saved connections that are open, so the row list and the saved list
       part company as soon as one of them is connected - and a click that used the
       row's place in one as an index into the other would open the wrong server. */
    int        offRec[NG_CONN_MAX];
    int        nOff;

    /* query tabs */
    ui_tab*    tab;
    int        nTab, capTab, cur;
    /* hot exit. cfgDir is the config directory the unsaved folder hangs off,
       found once at startup; bakDirOk says whether that folder could be made -
       a session without one keeps its backups nowhere and says so out loud
       rather than writing to a path that was never made. bakNext is the next
       backup number to hand out. execTab is the tab whose execute waits behind
       the Connect form - a remembered connection that needs a password - and
       -1 when no execute is waiting. closeTab is the tab the unsaved question
       asked about whose Save As is still pending, and -1 when none is. */
    char       cfgDir[NG_PATH_MAX];
    int        bakDirOk;
    int        bakNext;
    int        execTab;
    int        closeTab;
    /* The batch-close queue's head: the tab index a Close All / Close tabs to
       the Right / Close Other Tabs walk is at, and -1 when no walk is running.
       A dirty tab at the head stops the walk with its question open; the answer
       closes the tab and the walk resumes at the same index, the next tab's
       place. */
    int        closeAllNext;
    /* The queue's protected tab: the index Close Other Tabs keeps - every tab
       but that one is in the walk. -1 when the walk protects nothing (Close
       All, Close tabs to the Right). The walk steps it down as the tabs before
       it close, so the protection follows the tab, not the slot. */
    int        closeAllKeep;
    /* Set by the question's Don't save any: the walk on hold finishes without
       asking - every tab it still holds is discarded with its copy, the way
       Don't Save answered that one tab. Spent the moment the walk runs on. */
    int        closeAllDiscard;
    int        fontEm;          /* the editor's text size, one of the sizes the
                                   mono face is baked at (see NG_MONO_SIZES) */

    /* panels */
    int        explorerW, resultsH;
    /* Whether the results panel's height is one a person asked for. Until the splitter
       is dragged, the height is this program's guess - a third of the body - and a
       window that changes size should keep the guess rather than the number it was made
       from. After a drag the number is the person's, and a resize keeps it. */
    int        resultsSet;
    int        dragSplit;         /* -1 none, 0 vertical, 1 horizontal  */
    int        dragText;          /* a drag-selection is in progress      */
    ui_field* dragF;            /* and which box of text this drag is selecting in */
    /* A name being carried from the explorer to the query. The payload is the name
       and the icon, copied when the press went down: the tree can be rebuilt under a
       held button (a Refresh, a reconnect, a save-to-file), and a carry that goes on
       pointing at a node that has been freed is a crash with a table name in it. */
    int        dragRow;           /* the row the press went down on, -1 for none     */
    int        dragKind;          /* and what kind of object that was                */
    int        dragMoved;         /* 0 near the press, 1 carrying, -1 cancelled      */
    int        dragPX, dragPY;    /* where the press went down                       */
    /* what the drop leaves in the query. The longest thing dat_script_target can
       write is schema.table.column: three names, each already clamped to NG_NAME_MAX
       by dat_obj_new when the catalog built the node, plus the quotes and the dots.
       Four widths is that arithmetic, so the name cannot be cut on the way in. */
    char       dragName[NG_NAME_MAX * 4];
    int        carryX, carryY, carryW, carryH;/* the chip as drawn, for the stat     */
    int        cursor;            /* SQLO_CUR_* the frame asked the host for */
    int        mx, my;            /* last known pointer position        */
    int        mods;              /* modifiers of the newest event      */
    int        hoverTab;
    int        dblClick;          /* the release being handled is a double click */
    int        lastMenu;          /* menu index of the last menu bar click */
    double     lastClickMs; int lastClickX, lastClickY;
    int        bottomTab;         /* 0 results, 1 messages              */
    int        focus;
    int        showTitleBar;      /* the chrome strip is drawn at all */
    int        winChrome;         /* the window is decorated by hand: strip carries
                                    the icon, the menus and the window buttons,
                                    and the host answers drag / resize / min */
    int        winDrag;           /* host-driven window move (1) or resize (2+zone);
                                    the cursor rides it, ui_update_cursor reads it */
    int        maximized;

    /* The Options dialog's settings: theme, default script case and whether
       reveals animate (ui_options.h's OPT_* values). Loaded from options.ini
       before the view model is built, applied to the palette and the transition
       switch with them, and written by the dialog's OK. */
    int        optTheme;
    int        optCase;
    int        optAnim;

    /* tooltips */
    int        tipFor;            /* node the pending tooltip belongs to */
    int        tipRow;            /* ...and the row within it, if the node is a list */
    int        tipBtn;            /* ...and whether the row's right-edge button is
                                     what the box explains: the box then sits with
                                     the button, not with the row's left edge */
    double     tipAtMs;           /* when the pointer settled on it        */

    /* What the last move saw on the explorer's rows: the row under the pointer,
       and whether the pointer was on that row's action button. ui_mouse_move
       compares against these - the row's button light and its tooltip are drawn
       off the pointer, and the pane is one viewmodel node, so the hover alone
       cannot tell a move between rows apart. Zero-initialised and safe so: the
       first frame ever paints with the pointer at (0,0), off the pane, so no
       row is lit and (0,0) is what a fresh app "saw". */
    int        treeHotRow, treeHotBtn;

    /* results grid */
    int        colW[NG_MAX_COLS + 1];   /* [0] is the row-number column */
    int        ncols, gridScrollY, gridScrollX, selRow, selCol;
    /* the end of each scroll range, recorded by the clamp that uses it */
    int        gridMaxX, gridMaxY;
    /* the band the rows were drawn into, recorded by the painter that drew them.
       The bars are laid over the pane, so "is this bar sitting on a row of data"
       is a question about the two rectangles the drawing spent - not about the
       layout formula, which would agree with itself. */
    int        gridBodyY, gridBodyH;
    /* the same two numbers for the editor: what the text was actually drawn into, as
       opposed to the node that holds it. The row bar's placement is checked against
       these rather than against the layout formula, because a formula that agrees with
       itself proves nothing about where the painter stopped. */
    int        edBodyY, edBodyH;
    int        sortCol, sortDir;
    /* A scrollbar the editor owns, not the window. Its geometry is computed while
       drawing and read by the input code the next frame. */
    ui_bar edBar, edHBar;           /* the editor owns its two offsets, so it owns both bars */
    /* the two rows of tabs, and what each of them has been scrolled to. Both ask the
       same questions of the same helper, because a strip that scrolls in one place
       and a strip that silently runs out of window in another is two bugs wearing one
       costume. */
    ui_strip tabStrip, setStrip;
    ui_bar gridBar, gridHBar;       /* the results grid likewise owns a pair */
    ui_bar msgBar;                  /* the messages list scrolls one way only */
    int    dragBar;                 /* BAR_NONE, or which thumb this drag holds */
    int    barGrab;                 /* where in the thumb the pointer grabbed it */

    /* The minimap strip as it was painted. The hover preview, the press, the
       cursor and the harness all ask this one rectangle, so the strip cannot
       answer a click somewhere the picture is not. */
    float  mmX, mmY, mmW, mmH;
    int    mmOn;                    /* the strip was drawn this frame */
    int    mmRows;                  /* bars it painted, capped by its own height */
    float  mmPrevY, mmPrevH;        /* the rectangle a press under the pointer
                                       would produce, -1 when the pointer is away */
    int    dragMM;                  /* this drag is moving the picture, not the caret */

    /* Column widths the user dragged */
    int        dragCol;           /* colW index being dragged, -1 for none */
    int*       rowOrd;
    int        rowOrdCap;
    int        gridDirty;
    int        msgScroll;
    /* The messages pane's own selection: a flat byte range over the pane's text
       (the messages joined by '\n'), -1 when nothing is marked. msgDrag says the
       button is still down and the range is following the pointer; msgClickX/Y
       are where the press landed, so a release that never moved is a click (it
       jumps to the error's line) and one that did is a selection. */
    int        msgSelA, msgSelB;
    int        msgDrag;
    int        msgClickX, msgClickY;

    /* find. The pattern is a box of text like any other: same caret, selection,
       keystrokes. */
    ui_field findF, replF;
    int        findActive, findCase, findAt;
    /* The bar's widgets are view-model nodes (find.pat, find.repl, find.chk,
       find.b0..find.b2, find.close), placed by ui_find_geom each frame; their
       rectangles live on the nodes, not in a hand-laid array here. The boxes
       stay ui_field: same caret, selection and keystrokes as every other box. */

    /* chrome */
    char       status[NG_LABEL_MAX];   /* what the last action did; the status
                                            bar's left cell draws it - see
                                            ui_update_labels */
    int        openMenu;          /* node index of the open dropdown, -1 */
    ui_ctxmenu ctx;             /* the open context menu, kind CTX_NONE = none */
    ui_intelli inl;             /* the completion popup                     */
    /* The combobox that holds the keyboard, NULL when none does: a
       click on a TAGK_COMBO node points here, keys and typed characters route
       through the widget while a->focus == UI_FOCUS_COMBO. The app's owners
       are the Connect form's Database box and the toolbar's database box;
       the headless harness also drives a test-only demo node. */
    ui_combo* combo;
    /* The toolbar's database combobox: the database the tab in front
       is working in, picked from the connection's catalog. The items are the
       explorer's own database nodes (the connect built them, Refresh rebuilds
       them); with a connection that names no database level - the memory demo -
       the list falls back to the database a USE has named, so the box is never
       empty while connected. The box draws inside its toolbar node; the open
       list is an overlay (ui_draw_tooldb_list) drawn after the view model. */
    ui_combo toolDb;
    char     toolDbPool[UI_COMBO_MAX][NG_NAME_MAX];
    const char* toolDbItem[UI_COMBO_MAX];
    int      toolDbN;
    ui_modal   modal;           /* the open question, kind MODAL_NONE = none */
    /* Paths this session has read or written, most recent first; the Open and Save
       box offers them under its text field - a query console reopens the same few
       files all day, and typing a path out every time is the complaint the box
       otherwise deserves. */
    char       recent[NG_RECENT_MAX][NG_RECENT_LEN];
    int        nRecent;
    /* Connections worth offering again: ones this program has connected to, most
       recent first, in one plain-text file that holds no password. Unlike the paths
       above, this list outlives the session, so the file's path is kept here -
       empty when no place to keep one could be found. */
    dat_connl conns;
    char       connFile[NG_PATH_MAX];
    char       pickSeed[NG_PATH_MAX];  /* the starting name the last Browse asked
                                            the shell for - empty when the box held
                                            a database with no file */
    int        intelliAuto;     /* pop up while typing, as well as on demand */
    /* ---- dirty-flag rendering ---------------------------------------------
       The desktop loop draws a frame only when something changed: every input
       handler raises this, the caret's blink and the ramps still in flight
       raise it through ui_caret_phase and ui_anim_live, and the loop clears it
       after the frame it bought. A clean iteration skips the frame whole - no
       clear, no draw, no swap - and the window keeps the last picture the
       compositor already holds. The headless harness never reads it: it drives
       its own frames off its own clock, so the screenshots capture the same
       pictures whether or not this flag exists. */
    int        dirty;
    int        quit;
} sqlo_app;

/* The current connection, and its tree. Macros over the slot index rather than fields,
   on purpose: a pointer to a slot outlives the tab switch that changed which slot is
   current, and a place that wants the current one should ask for it every time. */
#define ui_db(a)   ((a)->live[(a)->curLive].db)
#define ui_root(a) ((a)->live[(a)->curLive].root)
/* The slot that is not a connection. `live[]` has one more slot than can be open, and
   it is always empty, so a tab with no connection has somewhere honest to point at
   rather than at whichever connection happens to be in slot 0. */
#define SQLO_LIVE_NONE SQLO_LIVE_MAX

/* The connection slot a tree row's owner names: -1 when the row belongs to no
   open connection - a saved one, or none at all. Every path that asks whose
   connection a row belongs to asks it here: a row answered by whichever
   connection happens to be in front is a query that fails somewhere the person
   is not looking. */
NG_MAYBE_UNUSED static int ui_owner_slot(const sqlo_app* a, const dat_obj* o) {
    if (!o || o->owner < 0 || o->owner >= a->nLive) return -1;
    return o->owner;
}
/* The database the row's connection carries - the one a script is written in
   and a column list is asked through - and the connection in front when the row
   names none. One answer for every path that needs "the row's connection". */
NG_MAYBE_UNUSED static dat_db* ui_owner_db(sqlo_app* a, const dat_obj* o) {
    int slot = ui_owner_slot(a, o);
    return slot >= 0 ? &a->live[slot].db : &ui_db(a);
}

/* clipboard hooks, implemented by whichever host embeds this */
char* sqlo_clip_paste(void);                  /* malloc'd UTF-8, or NULL   */
void  sqlo_clip_copy(const char* text);

/* the widgets reference each other (a menu item runs an action, a tab close
   button closes a tab), so the entry points are declared up front */
NG_MAYBE_UNUSED static void ui_action(sqlo_app* a, int act);
NG_MAYBE_UNUSED static int  ui_new_tab(sqlo_app* a, const char* text);
NG_MAYBE_UNUSED static void ui_close_tab(sqlo_app* a, int i);
NG_MAYBE_UNUSED static void ui_grid_measure(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_grid_stream(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_intelli_close(sqlo_app* a);
/* hot exit: the backup section (ui_backup.h, included after this one) needs the
   tab funnel and the live sync; this section's own dirty sites need the funnel. */
NG_MAYBE_UNUSED static void ui_live_sync(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_tab_dirty(sqlo_app* a, ui_tab* t);
NG_MAYBE_UNUSED static void ui_intelli_sync(sqlo_app* a, int typed);
NG_MAYBE_UNUSED static int  ui_intelli_open(sqlo_app* a, int onDemand);
NG_MAYBE_UNUSED static int  ui_intelli_key(sqlo_app* a, int key, int mods);
NG_MAYBE_UNUSED static void ui_intelli_draw(sqlo_app* a);
NG_MAYBE_UNUSED static int  ui_menu_width(sqlo_app* a, const ui_menuitem* mi, int n, int* keyWout);
NG_MAYBE_UNUSED static void ui_modal_open(sqlo_app* a, int kind, int tab);
NG_MAYBE_UNUSED static void ui_modal_close(sqlo_app* a);
NG_MAYBE_UNUSED static int  ui_modal_key(sqlo_app* a, int key, int mods);
NG_MAYBE_UNUSED static void ui_conn_db_init(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_conn_db_poll(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_try_close_tab(sqlo_app* a, int i);
NG_MAYBE_UNUSED static void ui_try_quit(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_recent_add(sqlo_app* a, const char* path);
NG_MAYBE_UNUSED static void ui_path_apply(sqlo_app* a);
NG_MAYBE_UNUSED static int ui_open_file(sqlo_app* a, const char* path, char* err, int errSz);
NG_MAYBE_UNUSED static int ui_open_into(sqlo_app* a, const char* path, int into, char* err, int errSz);
NG_MAYBE_UNUSED static int ui_open_arg(sqlo_app* a, const char* path, char* err, int errSz);
NG_MAYBE_UNUSED static int ui_save_file(sqlo_app* a, int tab, const char* path, char* err, int errSz);
NG_MAYBE_UNUSED static void ui_grid_view_reset(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_ctx_close(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_close_menu(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_field_view(sqlo_app* a, ui_field* f);
NG_MAYBE_UNUSED static void ui_field_hit(sqlo_app* a, ui_field* f, int mx);
NG_MAYBE_UNUSED static void ui_field_drag(sqlo_app* a, ui_field* f, int mx);
NG_MAYBE_UNUSED static int  ui_field_key(sqlo_app* a, ui_field* f, int key, int mods);
NG_MAYBE_UNUSED static void ui_field_paint(sqlo_app* a, ng_gpu* g, ui_field* f, int focused);
struct ui_modal_xf; /* opaque here; the dialog's grow-from-centre scale (ui_conn.h) */
NG_MAYBE_UNUSED static void ui_draw_field(sqlo_app* a, ng_gpu* g, ui_field* f, int focused,
                                          const struct ui_modal_xf* xf);
NG_MAYBE_UNUSED static void ui_connect_apply(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_conn_init(sqlo_app* a);
NG_MAYBE_UNUSED static int  ui_conn_write(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_conn_fill(sqlo_app* a, int i);
NG_MAYBE_UNUSED static void ui_conn_remove(sqlo_app* a, int i);
NG_MAYBE_UNUSED static void ui_tree_free(sqlo_app* a);
NG_MAYBE_UNUSED static int  ui_conn_same(const dat_conninfo* a, const dat_conninfo* b);
NG_MAYBE_UNUSED static int  ui_live_find(const sqlo_app* a, const dat_conninfo* ci);
NG_MAYBE_UNUSED static int  ui_live_spare(const sqlo_app* a);
NG_MAYBE_UNUSED static void ui_live_own(dat_obj* o, int owner);
NG_MAYBE_UNUSED static void ui_live_close(sqlo_app* a, int slot);
NG_MAYBE_UNUSED static void ui_live_sync(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_tab_bind(sqlo_app* a, ui_tab* t, int live);
NG_MAYBE_UNUSED static int  ui_new_tab_on(sqlo_app* a, int live);
/* A new tab for the connection named by slot: bound to it when the slot is
   open, and to the connection in front when it is not - the rule every window
   a row or a menu opens follows, asked here once so the doors cannot drift
   apart about which connection a new window belongs to. */
NG_MAYBE_UNUSED static ui_tab* ui_new_tab_slot(sqlo_app* a, int slot) {
    int i = (slot >= 0 && slot < a->nLive) ? ui_new_tab_on(a, slot)
                                           : ui_new_tab(a, NULL);
    return (i >= 0) ? &a->tab[i] : NULL;
}
NG_MAYBE_UNUSED static void ui_conn_take(sqlo_app* a, int slot);
/* The saved connections that are not open, as greyed rows at the bottom of the
   explorer. Defined with the connection code, declared here because the tree that
   shows them is laid out above it. */
NG_MAYBE_UNUSED static void ui_off_build(sqlo_app* a);
NG_MAYBE_UNUSED static int  ui_off_index(const sqlo_app* a, const dat_obj* o);
/* A saved record as the connection layer wants it, so a memo can be compared with
   the saved list. Defined with the connection code, declared here because the tree
   that follows a disconnected tab to its saved row is laid out above it. */
NG_MAYBE_UNUSED static void ui_conn_rec_ci(const dat_connrec* r, dat_conninfo* ci);
NG_MAYBE_UNUSED static void ui_disconnect_slot(sqlo_app* a, int slot);
NG_MAYBE_UNUSED static void ui_off_open(sqlo_app* a, int i);
NG_MAYBE_UNUSED static void ui_tab_select(sqlo_app* a, int i);
/* The execute the row's eye button ends with: defined in the action section,
   above this one in the include order the other way round, declared here so the
   button and the Run key ask the same door. */
NG_MAYBE_UNUSED static void ui_execute(sqlo_app* a);

NG_MAYBE_UNUSED static void ui_init(sqlo_app* a, ng_gpu* gpu, ng_text* txt,
                                           ng_sprites* spr, ng_sprites* logo, int w, int h);
NG_MAYBE_UNUSED static void ui_free(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_resize(sqlo_app* a, int w, int h);
NG_MAYBE_UNUSED static void ui_frame(sqlo_app* a, double nowMs, float dt);
NG_MAYBE_UNUSED static void ui_draw(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_mouse_move(sqlo_app* a, int x, int y);
NG_MAYBE_UNUSED static void ui_mouse_press(sqlo_app* a, int x, int y, int btn);
NG_MAYBE_UNUSED static void ui_mouse_release(sqlo_app* a, int x, int y, int btn);
NG_MAYBE_UNUSED static void ui_wheel(sqlo_app* a, int x, int y, int lines, int cols);
NG_MAYBE_UNUSED static void ui_key(sqlo_app* a, int key, int mods, int press);
NG_MAYBE_UNUSED static void ui_char(sqlo_app* a, unsigned cp);
NG_MAYBE_UNUSED static void ui_window_title(sqlo_app* a, char* out, int outSz);

/* Forward declarations for functions that live in the files included after this
   one - declared here, not at the top, because their signatures use the dialog
   and state types the sections above define. */
NG_MAYBE_UNUSED static void ui_grid_locate(sqlo_app* a, int mx, int my, int* row, int* col);
NG_MAYBE_UNUSED static int  ui_grid_col_edge(sqlo_app* a, int x, int y);
NG_MAYBE_UNUSED static void ui_build(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_place_menu(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_place_findbar(sqlo_app* a);

NG_MAYBE_UNUSED static void ui_caret_tick(sqlo_app* a);
NG_MAYBE_UNUSED static ui_field* ui_field_under(sqlo_app* a, int mx, int my);
NG_MAYBE_UNUSED static void ui_place_modal(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_draw_modal(ui_vm* self, void* appv);
NG_MAYBE_UNUSED static void ui_press_modal(ui_vm* self, int mx, int my);
NG_MAYBE_UNUSED static void ui_click_modal(ui_vm* self, int mx, int my, int press);
/* The connect form's controls, as view-model nodes built once in ui_build and
   placed each frame by ui_place_modal (ui_conn.h): the view model hits, hovers
   and clicks them. The four segmented controls are one node each - the track's
   rectangle - and paint themselves through the segment widget (libs/ui/ui_seg.h);
   the Browse button and the dialog's buttons paint their own cell. Nine
   callbacks, defined with the dialog's other painting in ui_conn.h. */
NG_MAYBE_UNUSED static void ui_draw_connseg(ui_vm* self, void* appv);
NG_MAYBE_UNUSED static void ui_draw_connbrowse(ui_vm* self, void* appv);
NG_MAYBE_UNUSED static void ui_draw_connbtn(ui_vm* self, void* appv);
NG_MAYBE_UNUSED static void ui_click_connseg(ui_vm* self, int mx, int my, int press);
NG_MAYBE_UNUSED static void ui_click_connbrowse(ui_vm* self, int mx, int my, int press);
NG_MAYBE_UNUSED static void ui_click_connbtn(ui_vm* self, int mx, int my, int press);
NG_MAYBE_UNUSED static void ui_press_connfield(ui_vm* self, int mx, int my);
NG_MAYBE_UNUSED static void ui_draw_resultspane(ui_vm* self, void* appv);
NG_MAYBE_UNUSED static void ui_click_resultspane(ui_vm* self, int mx, int my, int press);
NG_MAYBE_UNUSED static void ui_click_action(ui_vm* self, int mx, int my, int press);
NG_MAYBE_UNUSED static void ui_click_settab(ui_vm* self, int mx, int my, int press);

/* ==== helpers ==== */
/* The scroll bar widget lives in libs/ui/ui_scrollbar.h. */
NG_MAYBE_UNUSED static int ui_icon_for(dat_objkind k) {
    switch (k) {
        case OK_SERVER: case OK_PROGRAMMABILITY: return SPR_LOGO_CONSOLE;
        /* A connection that is shut is still a connection: the same mark as an open
           one, drawn back by the alpha the row paints it with. The folder default
           below would make these rows look like containers of something. */
        case OK_OFFCONN:                         return SPR_LOGO_CONSOLE;
        case OK_DATABASE: case OK_DATABASES:      return SPR_DATABASE;
        case OK_TABLE:                            return SPR_TABLE;
        case OK_VIEW:                             return SPR_VIEW;
        case OK_COLUMN:                           return SPR_COLUMN;
        case OK_KEY: case OK_CONSTRAINT:          return SPR_KEY;
        case OK_INDEX:                            return SPR_INDEX;
        case OK_PROC:                             return SPR_PROCEDURE;
        case OK_FUNC:                             return SPR_FUNCTION;
        case OK_TRIGGER:                          return SPR_SCRIPT;
        case OK_FOLDER: case OK_SCHEMA: case OK_TYPES: case OK_TYPE: return SPR_SCRIPT;
        default:                                  return SPR_FOLDER;
    }
}

NG_MAYBE_UNUSED static int ui_can_expand(dat_objkind k) {
    switch (k) {
        case OK_SERVER: case OK_DATABASES: case OK_DATABASE: case OK_SCHEMA:
        case OK_TABLE: case OK_VIEW:
        case OK_TABLES: case OK_VIEWS: case OK_COLUMNS: case OK_KEYS: case OK_INDEXES:
        case OK_CONSTRAINTS: case OK_TRIGGERS: case OK_PROGRAMMABILITY:
        case OK_PROCS: case OK_FUNCS: case OK_TYPES: case OK_FOLDER:
            return 1;
        default: return 0;
    }
}
NG_MAYBE_UNUSED static ui_tab* ui_cur(sqlo_app* a) {
    return (a->cur >= 0 && a->cur < a->nTab) ? &a->tab[a->cur] : NULL;
}
/* The set the grid shows. A tab that has never run, or whose batch answered with
   commands rather than tables, has none; rather than make every reader test for
   that, they all read one empty set that nobody owns. */
static dat_result ui_noSet;
NG_MAYBE_UNUSED static dat_result* ui_set(ui_tab* t) {
    if (!t || !t->set || t->setShown < 0 || t->setShown >= t->nSet) return &ui_noSet;
    return &t->set[t->setShown];
}
/* One sentence names the answer, in one place: the status line. A number repeated
   across the panel is read by nobody, so the sentence - the same whether you
   arrived by F5 or by clicking a result tab - is the one the eye reaches for; the
   truncation note rides along too: a warning has to reach the eye with the
   sentence. */
/* How many rows an answer has - different from how many the program holds. A
   windowed answer knows both: pageTotal is the answer's size, nrows the window it
   looks through; pageTotal 0 means "nothing to distinguish", not "no rows".
   Sentences name the answer, not the window: a grid showing 1000 rows of a
   five-thousand-row query is a whole answer a screenful at a time, and calling it
   "1000 rows" would be the understatement of the year. */
NG_MAYBE_UNUSED static int ui_rows_said(const dat_result* r) {
    return r->pageTotal > r->nrows ? r->pageTotal : r->nrows;
}

NG_MAYBE_UNUSED static void ui_answer_sentence(ui_tab* t, char* out, int n) {
    const dat_result* r = ui_set(t);
    int rows = ui_rows_said(r);
    if (r->ncols <= 0) { snprintf(out, (size_t)n, "No results returned"); return; }
    if (t->nSet > 1)
        snprintf(out, (size_t)n, "Result %d of %d - %d row%s", t->setShown + 1, t->nSet,
                 rows, rows == 1 ? "" : "s");
    else
        snprintf(out, (size_t)n, "%d row%s", rows, rows == 1 ? "" : "s");
    if (r->truncated && r->pageTotal < 0) {
        size_t used = strlen(out);
        if ((int)used < n) snprintf(out + used, (size_t)(n - (int)used), "%s", " - truncated at the row limit");
    }
}

/* A button's own width: padding, icon, gap, and the label it may grow to. The
   Results / Messages tabs are content-sized: a tab does not slide when a count
   gains a digit. */
/* A result-set tab's width. No sprite, so no icon column - just the padding it was
   given, sized to the widest sentence the row can ever say, so a tab does not move
   when the batch earns a second answer. */
NG_MAYBE_UNUSED static int ui_settab_w(sqlo_app* a, const char* label) {
    int tw = a->txt ? (int)ng_text_width(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, label, 0)
                    : (int)strlen(label) * 7;
    return 10 + tw + 10;
}
NG_MAYBE_UNUSED static int ui_btn_w(sqlo_app* a, const char* label) {
    int tw = a->txt ? (int)ng_text_width(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, label, 0)
                    : (int)strlen(label) * 7;   /* before the font exists: a guess that fits */
    return 8 + NG_ICON_SIZE + 6 + tw + 8;
}
/* Undo grouping. A run of keystrokes collapses into one step, which is what
   makes "undo" delete a whole word rather than a letter; the run ends after
   NG_UNDO_GAP_MS of idle time, and commands such as paste always stand on
   their own. */
NG_MAYBE_UNUSED static void ui_edit_group(sqlo_app* a, ui_tab* t, int ownStep) {
    if (ownStep || a->nowMs - t->lastEditMs > NG_UNDO_GAP_MS) sqlo_ed_new_undo_group(&t->ed);
    t->lastEditMs = a->nowMs;
}
NG_MAYBE_UNUSED static ui_vm* ui_node(sqlo_app* a, const char* id) {
    return ui_vm_by_id(&a->vm, id);
}
NG_MAYBE_UNUSED static void ui_status(sqlo_app* a, const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    vsnprintf(a->status, sizeof(a->status), fmt, ap);
    va_end(ap);
}
/* One status channel, and no second one kept in case someone wants it: a channel
   that nothing calls and nothing reads is dead weight, not a feature. */
NG_MAYBE_UNUSED static void ui_msg_add(sqlo_app* a, const char* text, int kind) {
    ui_tab* t = ui_cur(a);
    if (!t || !text) return;
    if (t->nMsg >= UI_MAX_MSGS) {
        int keep = UI_MAX_MSGS / 2;
        memmove(t->msg, t->msg + (t->nMsg - keep), sizeof(ui_msg) * (size_t)keep);
        t->nMsg = keep;
    }
    snprintf(t->msg[t->nMsg].text, sizeof(t->msg[t->nMsg].text), "%s", text);
    t->msg[t->nMsg].kind = kind;
    t->msg[t->nMsg].line = -1;
    t->nMsg++;
}
/* Where a client/protocol error (FreeTDS' errhandler) goes: the Messages pane,
   in the same voice as a server error, instead of only stderr where nobody
   watching the window ever sees it. Set as cliErrFn on every live connection. */
NG_MAYBE_UNUSED static void ui_client_err(void* ctx, const char* text) {
    ui_msg_add((sqlo_app*)ctx, text, 1);
}

/* ==== tree view - the object explorer ==== */
NG_MAYBE_UNUSED static void ui_tree_flatten_rec(sqlo_app* a, int slot, dat_obj* n) {
    if (!n || a->nRow >= NG_MAX_TREE) return;
    /* The stamp on a node names the connection it belongs to, and the slot passed
       down is the connection whose tree the node hangs under. A node whose stamp
       does not match is a crossover in the making - it would answer for another
       connection's catalog - so it is counted instead of quietly listed: the
       guard fails a script walk that ends with the count above zero. */
    if (n->owner != slot) a->ownBad++;
    a->row[a->nRow++] = n;
    if (!n->expanded) return;
    /* The node says which connection owns it, and that is the connection asked. Asking
       the current one instead reads another server's tables into this tree the first
       time a branch below a second connection is opened. */
    if (!n->loaded) {
        if (n->owner >= 0 && n->owner < a->nLive) dat_db_expand(&a->live[n->owner].db, n);
        n->loaded = 1;
    }
    for (int i = 0; i < n->nchild; i++) ui_tree_flatten_rec(a, slot, n->child[i]);
}
/* Every open connection's tree, in the order they were opened. The explorer is the one
   place all of them are visible together, which is why the connections live here rather
   than behind a switcher: a list you have to open to see what you are connected to does
   not tell you what you are connected to. */
NG_MAYBE_UNUSED static void ui_tree_flatten(sqlo_app* a) {
    a->nRow = 0;
    for (int i = 0; i < a->nLive; i++)
        if (a->live[i].root) ui_tree_flatten_rec(a, i, a->live[i].root);
    /* Then the ones that are saved and shut: the explorer is where connections are
       looked for, open or not, and the greyed row is the way back to a server that is
       one click away rather than a form to fill in. */
    ui_off_build(a);
    for (int i = 0; i < a->nOff && a->nRow < NG_MAX_TREE; i++)
        a->row[a->nRow++] = a->offRoot[i];
    a->treeDirty = 0;
}

/* The mark is the user's, and it belongs to the connection whose tree the marked
   row hangs under: that connection keeps the node as the place its tree comes
   back to when a tab switch asks for it (ui_tree_follow). Rows that hang under no
   live connection - the greyed saved ones - mark without being remembered: a
   saved record has no tree to come back to. */
NG_MAYBE_UNUSED static void ui_tree_remember(sqlo_app* a) {
    if (a->treeSel < 0 || a->treeSel >= a->nRow || !a->row[a->treeSel]) return;
    int slot = ui_owner_slot(a, a->row[a->treeSel]);
    if (slot >= 0) a->live[slot].sel = a->row[a->treeSel];
}
NG_MAYBE_UNUSED static void ui_tree_mark(sqlo_app* a, int row) {
    a->treeSel = row;
    ui_tree_remember(a);
}
NG_MAYBE_UNUSED static int ui_tree_row_at(sqlo_app* a, int my) {
    ui_vm* n = ui_node(a, "explorer");
    if (!n || a->treeDirty) ui_tree_flatten(a);
    int row = (my - n->y + a->treeScroll) / NG_TREE_ROW_H;
    if (row < 0 || row >= a->nRow) return -1;
    return row;
}
/* The button on the right edge of a row: the plug on a connection's row -
   Disconnect when open, Connect when a saved one is shut - the document on a
   database's row, and the eye on a table's. Drawn rather than hidden in a click
   on the name because the name already says which object this is, and what the
   object answers is only useful next to the thing that answers it. One rect
   function serves painter and click alike: a button whose picture and target are
   measured apart misses. */
#define SQLO_TREE_ACT_PAD  8            /* gap from the pane's right edge        */
#define SQLO_TREE_ACT_HIT  4            /* the target is wider than the picture  */
NG_MAYBE_UNUSED static int ui_tree_act_btn(const dat_obj* o) {
    if (o->kind == OK_OFFCONN) return SPR_CONNECT;
    if (o->kind == OK_SERVER)  return SPR_DISCONNECT;
    /* A database carries the new-query document: the button that opens an empty
       query window bound to that database - the same carry the table's eye gives,
       with no script written into the window. */
    if (o->kind == OK_DATABASE) return SPR_NEWQUERY;
    /* A table or a view carries the eye: the button that writes its SELECT
       TOP 1000 into a tab of its own. A click on the name is for looking at the
       tree. */
    if (o->kind == OK_TABLE || o->kind == OK_VIEW) return SPR_VIEWDATA;
    return -1;                        /* nothing else in the tree is a connection */
}
NG_MAYBE_UNUSED static void ui_tree_act_rect(const ui_vm* self, float yy, int rh,
                                               int* x, int* y, int* w, int* h) {
    *w = NG_ICON_SIZE + 2 * SQLO_TREE_ACT_HIT;
    *h = rh;
    *x = self->x + self->cw - SQLO_TREE_ACT_PAD - NG_ICON_SIZE - SQLO_TREE_ACT_HIT;
    *y = (int)yy;
}
/* Did the note beside this row's name get drawn? The same decision the painter
   makes, in one place so a script can ask it. */
/* How much width a row's name has: the pane, less the indent, the icon, the right
   margin and the button that holds the edge. Asked by the painter, and by anything
   that has to know whether a name was cut. */
NG_MAYBE_UNUSED static int ui_tree_room(const ui_vm* pane, const dat_obj* o) {
    float px = pane->x + 6 + o->depth * NG_TREE_INDENT + NG_TREE_INDENT + NG_ICON_SIZE + 6;
    int room = pane->x + pane->cw - (int)px - 12
             - (ui_tree_act_btn(o) >= 0 ? SQLO_TREE_ACT_PAD + NG_ICON_SIZE + SQLO_TREE_ACT_HIT : 0);
    return room < 8 ? 0 : room;
}
/* The note a row paints: the detail for every kind - a row count, a "UNIQUE",
   a saved file's path - and for a column the type alone. The catalogue's detail
   carries a trailing ", not null" note that eats the room the tree is short of,
   and the nullability is a fact the column's own flag carries for the scripts
   anyway: the tree paints "varchar(50)", the detail stays "varchar(50), not
   null" for the script builders. Spelled into the caller's buffer - the paint
   path carries no allocator - and a column's detail is bounded by NG_NAME_MAX,
   so the buffer holds the whole type. */
NG_MAYBE_UNUSED static const char* ui_tree_note_text(const dat_obj* o,
                                                     char* buf, int cap) {
    if (o->kind == OK_COLUMN && o->detail[0]) {
        dat_col_type_into(buf, (size_t)cap, o);
        return buf;
    }
    return o->detail;
}
/* How much of that the name actually gets: the note is measured first and takes
   wnote + 10, so "was the name cut" cannot be answered against ui_tree_room alone -
   `sqlite_autoindex_t1_1` fits the pane, but not once `UNIQUE` has had its say.
   Asked by the painter and the hover alike. */
NG_MAYBE_UNUSED static int ui_tree_name_room(sqlo_app* a, const ui_vm* pane, const dat_obj* o) {
    int room = ui_tree_room(pane, o);
    char note[NG_NAME_MAX];
    const char* np = ui_tree_note_text(o, note, (int)sizeof note);
    if (room == 0 || !np[0]) return room;
    int wnote = ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1, np, 0);
    if (wnote + 10 + 8 >= room) return room;          /* the note itself will not fit */
    return room - wnote - 10;
}
NG_MAYBE_UNUSED static int ui_tree_note_drawn(sqlo_app* a, int row) {
    if (row < 0 || row >= a->nRow) return 0;
    dat_obj* o = a->row[row];
    char note[NG_NAME_MAX];
    const char* np = ui_tree_note_text(o, note, (int)sizeof note);
    if (!np[0]) return 1;                             /* nothing to draw, nothing lost */
    ui_vm* n = ui_node(a, "explorer");
    if (!n) return 0;
    int room = ui_tree_room(n, o);
    if (room == 0) return 0;
    int wnote = ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1, np, 0);
    return wnote + 10 + 8 < room;
}
/* What a row needs when the pointer rests on it: the part that did not fit. Two
   cases: a saved file is named rather than pathed (the pane is 280 px, a path is
   mostly directories), so hovering gives the path back; and a name wider than the
   pane is cut with no sign - two rows cut to the same beginning are
   indistinguishable - so hovering says the whole thing. Read from the record, not
   stored on the node: rows are rebuilt from the saved list, and a stored copy could
   disagree with it. */
NG_MAYBE_UNUSED static const char* ui_tree_tip(sqlo_app* a, int row, char* out, int cap) {
    if (row < 0 || row >= a->nRow) return NULL;
    dat_obj* o = a->row[row];
    /* The button on the row's right edge says what it does before it is pressed:
       the plug on a connection row says Connect or Disconnect, the eye on a table
       row says the query it writes - each in its own word. The hover has to be on
       the button itself - the rest of the row is the name's, and a name that fits
       is its own whole answer (the rule below). The hover asks the one function
       that measures the button - the painter's rect and the click's rect - because
       a hover that measured the button apart from the drawing would explain a
       button the pointer is not on. */
    if (ui_tree_act_btn(o) >= 0) {
        ui_vm* pane = ui_node(a, "explorer");
        if (pane) {
            int bx, by, bw, bh;
            ui_tree_act_rect(pane, pane->y + 2 + (float)(row * NG_TREE_ROW_H - a->treeScroll),
                             NG_TREE_ROW_H, &bx, &by, &bw, &bh);
            if (a->mx >= bx && a->mx < bx + bw && a->my >= by && a->my < by + bh) {
                a->tipBtn = 1;
                if (o->kind == OK_OFFCONN) { snprintf(out, (size_t)cap, "Connect"); return out; }
                if (o->kind == OK_SERVER)  { snprintf(out, (size_t)cap, "Disconnect"); return out; }
                if (o->kind == OK_DATABASE) { snprintf(out, (size_t)cap, "new query"); return out; }
                snprintf(out, (size_t)cap, "select top 1000 rows");
                return out;
            }
        }
    }
    int rec = ui_off_index(a, o);
    /* A saved file is named rather than pathed, and the path is the thing a person
       checks when the name is not enough. That row always fits, so the cut check
       below would never answer for it and the path would never be readable. */
    if (rec >= 0 && a->conns.r[rec].type == DAT_CONNT_SQLITE) {
        snprintf(out, (size_t)cap, "%s", a->conns.r[rec].file);
        return out;
    }
    /* Every other row needs the hover only when the drawer had to cut it - a saved
       server, a key like sqlite_autoindex_t1_1, any name wider than the pane (two
       rows cut to the same beginning are indistinguishable). A row that fits gets
       no box: its name is already the whole answer. */
    ui_vm* pane = ui_node(a, "explorer");
    if (!pane) return NULL;
    int room = ui_tree_name_room(a, pane, o);
    if (ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, o->name, 0) <= room)
        return NULL;
    snprintf(out, (size_t)cap, "%s", o->name);
    return out;
}
/* One row of the explorer, drawn at its place in the flattened list: the
   selection band, the chevron, the icon, the name, the note and the row's
   right-edge button. i is the row's index in the flattened list, and yoff is
   the expand ramp's rows-below follow offset: 0 everywhere else. */
NG_MAYBE_UNUSED static void ui_tree_row_draw(sqlo_app* a, ui_vm* self, dat_obj* o, int i,
                                             float yoff) {
    int rh = NG_TREE_ROW_H;
    int lh = ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE);
    float yy = self->y + 2 + (float)(i * rh - a->treeScroll) + yoff;
    if (yy > self->y + self->ch) return;
    if (yy + rh < self->y) return;
    ng_gpu* g = a->gpu;
    float indent = self->x + 6 + o->depth * NG_TREE_INDENT;
    if (i == a->treeSel) ui_skin_row(g, self->x, yy, self->cw, rh);
    if (ui_can_expand(o->kind)) {
        /* The chevron turns with the ramp its block rides. The node whose
           reveal ramp is in flight draws the shut glyph - the one its shut
           rows always drew -
           turned by the ramp's own progress q, the same ease-out-cubic curve
           and the same 1/256 grid, so the arrow and the children arrive
           together; the sheet's two chevrons are exact quarter turns of one
           another about the cell centre, so the turn lands on the down glyph's
           geometry. The rotation is CPU-side vertex math (ng_gpu_tex_rot): no
           shader, no second backend path, and a node with no ramp in flight -
           a landed ramp, a shut node, a settled tree - draws the glyph straight
           from the sheet, byte for byte what it always drew. A collapse kills
           the ramp (ui_tree_toggle), so the arrow snaps back the way the rows
           do. The ramp's node is compared, never dereferenced, the way the
           clip's comparison above is: a tree that goes away mid-ramp reveals
           instantly instead of turning a freed arrow. */
        float iy = yy + (rh - NG_ICON_SIZE) / 2;
        int q = 256;
        if (o->expanded && a->treeAnim.active && a->treeAnimNode == o)
            q = ng_expand_q(&a->treeAnim, a->nowMs);
        if (q < 256 && a->spr && a->spr->tex && a->spr->cols > 0 && a->spr->cell > 0) {
            int scx = (SPR_CHEVRON_RIGHT % a->spr->cols) * a->spr->cell;
            int scy = (SPR_CHEVRON_RIGHT / a->spr->cols) * a->spr->cell;
            float half = (float)NG_ICON_SIZE * 0.5f;
            /* a quarter turn - 90°, right-to-down - in radians over the ramp's
               1/256 grid. Spelled out, not M_PI: the strict-POSIX test TUs do
               not get M_PI from glibc's math.h, and the turn is the same turn
               in every translation unit that turns a chevron. */
            double ang = (double)q * (3.14159265358979323846 / 2.0) / 256.0;
            ng_gpu_tex_rot(g, a->spr->tex, scx, scy, a->spr->cell, a->spr->cell,
                           indent + half, iy + half, half, half,
                           (float)cos(ang), (float)sin(ang),
                           (ng_color){th_icon.r, th_icon.g, th_icon.b, 200}, NG_T_RGBA, NG_BLEND_PREMUL);
        } else {
            ng_sprites_draw(g, a->spr, o->expanded ? SPR_CHEVRON_DOWN : SPR_CHEVRON_RIGHT,
                              indent, iy, (ng_color){th_icon.r, th_icon.g, th_icon.b, 200});
        }
    }
    float ix = indent + NG_TREE_INDENT;
    /* A connection that is shut is drawn back, icon and name both: the row is an
       offer, not a fact about what is running, and the alpha says so before the
       words "(disconnected)" do. */
    int off = (o->kind == OK_OFFCONN);
    /* The tree keeps the console+prompt mark for connection roots, one quad:
       the cylinder stays the shell/titlebar mark. The icon ink is 235 lit,
       110 shut. */
    ng_sprites_draw(g, a->spr, ui_icon_for(o->kind), ix, yy + (rh - NG_ICON_SIZE) / 2,
                      off ? (ng_color){th_icon.r, th_icon.g, th_icon.b, 110}
                          : (ng_color){th_icon.r, th_icon.g, th_icon.b, 235});
    ng_color c = (o->kind == OK_COLUMN || o->kind == OK_KEY || o->kind == OK_INDEX ||
                    o->kind == OK_CONSTRAINT || o->kind == OK_TYPE) ? th_text_dim : th_text;
    if (off) c = th_text_faint;
    float px = ix + NG_ICON_SIZE + 6;
    /* The button holds its ground at the right edge, so the text gives way to it
       rather than running under it: a name that disappears behind a plug icon reads
       as a name that ends with a plug icon. */
    int abtn = ui_tree_act_btn(o);
    int room = ui_tree_room(self, o);
    if (room == 0) return;
    /* The note gets the room first, the name what is left. Measured the other
       way round, a long name silently deleted the one word saying whether the
       connection is open - and it happens on the long names, where being shut
       is hardest to tell. */
    int room2 = 0, wnote = 0;
    char note[NG_NAME_MAX];
    const char* np = ui_tree_note_text(o, note, (int)sizeof note);
    if (np[0]) {
        wnote = ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1, np, 0);
        if (wnote + 10 + 8 < room) { room2 = wnote; room = ui_tree_name_room(a, self, o); }
    }
    ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, px, yy + (rh - lh) / 2,
                   o->name, c, room);
    if (abtn >= 0) {
        int bx, by, bw, bh;
        ui_tree_act_rect(self, yy, rh, &bx, &by, &bw, &bh);
        int hot = a->mx >= bx && a->mx < bx + bw && a->my >= by && a->my < by + bh;
        /* The light is on the button, not on the row. Lighting the row says the
           row is the control, which is what the name click is not: the name says
           which connection this is, and only the plug does anything. */
        if (hot) ng_gpu_rect(g, (float)bx, (float)by, (float)bw, (float)bh, th_panel_hi);
        ng_sprites_draw(g, a->spr, abtn, (float)(bx + SQLO_TREE_ACT_HIT),
                          yy + (rh - NG_ICON_SIZE) / 2,
                          hot ? (ng_color){th_icon.r, th_icon.g, th_icon.b, 255}
                              : (ng_color){th_icon.r, th_icon.g, th_icon.b, 150});
    }
    if (room2 > 0) {
        int w2 = ng_text_width(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, o->name, room);
        float dx = px + w2 + 10;
        {
            int lh2 = ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1);
            ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1, dx, yy + (rh - lh2) / 2,
                           np, th_text_faint, room2);
        }
    }
}
/* How many rows the node's subtree lays out below the node itself: each child
   one row, and the child's own subtree when that child stands open. This is
   the block a click uncovers, walked the same way the flatten walks it, and
   one count is all the reveal's clip needs. */
NG_MAYBE_UNUSED static int ui_tree_block_rows(dat_obj* n) {
    int k = 0;
    for (int i = 0; i < n->nchild; i++) {
        k += 1;
        if (n->child[i]->expanded) k += ui_tree_block_rows(n->child[i]);
    }
    return k;
}
NG_MAYBE_UNUSED static void ui_draw_tree(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    ng_gpu* g = a->gpu;
    ng_gpu_rect(g, self->x, self->y, self->cw, self->ch, th_bg_dim);
    if (a->treeDirty) ui_tree_flatten(a);
    int rh = NG_TREE_ROW_H;
    /* A click that opens a node uncovers its children block - the parent's foot
       to the last descendant's foot - with a clip whose bottom edge walks down
       over NG_POPUP_EXPAND_MS,
       ease-out-cubic, quantized to the 1/256 grid; the rows below the block are
       already at their final places from the first frame, drawn unclipped, and
       only the block rides the clip. A click that closes snaps - there is no
       retract ramp: ui_tree_toggle has killed any ramp in flight, the flatten
       has dropped the block's rows and the rows below sit at their final places
       from the first frame after the click. The geometry is recomputed every
       frame from the node and the scroll, never stored, so a resize mid-ramp
       re-aims the clip with the pane instead of stretching old pixels.
       Hit-testing keeps the final rows throughout (ui_tree_row_at reads the
       flatten, not the ramp), so a click lands on the row it sees. A landed
       ramp is not clipped at all, and the node is only compared, never
       dereferenced - a tree that goes away mid-ramp reveals instantly. */
    int trow = -1, tblock = 0, tvis = 0, tclip = 0;
    float ttop = 0;
    if (a->treeAnim.active && a->treeAnimNode) {
        int q = ng_expand_q(&a->treeAnim, a->nowMs);
        if (q < 256) {
            for (int i = 0; i < a->nRow; i++)
                if (a->row[i] == a->treeAnimNode) { trow = i; break; }
            if (trow >= 0) {
                tblock = ui_tree_block_rows(a->treeAnimNode);
                ttop = (float)(self->y + 2 + (trow + 1) * rh - a->treeScroll);
                tvis = (tblock * rh * q + 128) / 256;
            }
        }
    }
    for (int i = 0; i < a->nRow; i++) {
        /* The rows below the expanding block ride its bottom edge: they sit
           where the collapse left them - tblock*rh above their final
           places - and walk down to those places as the block uncovers, so the
           list stays connected to the block instead of snapping ahead of it and
           leaving a gap under the half-opened section. The offset is the block's
           own visible height minus its full height, on the ramp's quantized grid,
           so a resting frame is bit-identical and the follow lands exactly on the
           final geometry. A collapse never rides: the ramp is dead by the time
           the rows snap up under it. */
        float roff = (trow >= 0 && i > trow + tblock)
                   ? (float)(tvis - tblock * rh) : 0.0f;
        float yy = self->y + 2 + (float)(i * rh - a->treeScroll) + roff;
        if (yy > self->y + self->ch) break;
        if (yy + rh < self->y) continue;
        /* The clip covers the children block and nothing below it.
           The rows trow+1 .. trow+tblock ride the walking clip, and a block
           that has not begun to uncover draws nothing yet; every row outside
           the block is already final. The push rides the first row of the
           block that is in the pane, wherever the skips above take it; the pop
           rides the first row past the block. */
        if (trow >= 0 && i > trow && i <= trow + tblock) {
            if (tvis < 1) continue;               /* not uncovered yet */
            if (!tclip) {
                ng_gpu_clip_push(g);
                ng_gpu_clip_intersect(g, self->x, (int)ttop, self->cw, tvis);
                tclip = 1;
            }
        } else if (tclip) {
            ng_gpu_clip_pop(g);
            tclip = 0;
        }
        ui_tree_row_draw(a, self, a->row[i], i, roff);
    }
    if (tclip) ng_gpu_clip_pop(g);
}
/* The script a table's right edge answers with: the same bytes whether they land
   in a tab (the row's button) or on the clipboard (the copy action the harness
   still drives). One
   builder, so the two can never drift apart. The dialect is the node's own
   connection's - a node answers for the connection it belongs to, and a script
   written for another engine's table is a script with brackets SQLite does not
   know. */
NG_MAYBE_UNUSED static void ui_table_script_text(sqlo_app* a, ng_str* q, const dat_obj* o) {
    dat_db* db = ui_owner_db(a, o);
    dat_db_sql_select_top(q, o->database, o->schema, o->name, dat_db_dialect(db), 1000);
    dat_sql_case(q, a->optCase, dat_db_dialect(db));
}
NG_MAYBE_UNUSED static void ui_script_select(sqlo_app* a, const dat_obj* o) {
    /* Every generated script opens a tab of its own, never the one in front: the
       button on a table's row is a question asked about that table, and the
       answer gets a window of its own - the same policy the table menu's Script
       rows follow. No tab is reused, so no tab is ever written into behind the
       reader's back, and the new tab is bound to the table's own connection:
       the query is written where it will run. */
    ui_tab* t = ui_new_tab_slot(a, ui_owner_slot(a, o));
    if (!t) return;
    ng_str q; ng_str_init(&q);
    ui_table_script_text(a, &q, o);
    sqlo_ed_set_text(&t->ed, ng_str_c(&q));
    ng_str_free(&q);
    ui_tab_dirty(a, t);
    a->focus = UI_FOCUS_EDITOR;
    ui_status(a, "Scripted SELECT TOP 1000 for %s", o->name);
    /* The button's answer is the rows, not the text: the script runs the moment
       the tab opens, through the same execute the Run button and F5 ask for - a
       query that is only written is a query the reader has to run by hand, and
       the button was asked for the answer. The execute keeps its own rules for
       the tabs it finds unconnected: the memory reconnect, or the sentence that
       says so. */
    ui_execute(a);
}
/* The database row's right-edge button: an empty query window that belongs to
   that database. The tab carries the row's connection the same way the table's
   eye carries the table's - bound to the row's own slot, dialect set, free to
   run the moment it is typed in - and remembers the database's name, so the
   toolbar's combobox reads the database the window was opened for. The window is
   truly empty: no script, no dirty star, no copy on the hot-exit disk. An empty
   tab is not work, and the backup rule leaves it alone. */
NG_MAYBE_UNUSED static void ui_new_query_on(sqlo_app* a, const dat_obj* o) {
    ui_tab* t = ui_new_tab_slot(a, ui_owner_slot(a, o));
    if (!t) return;
    snprintf(t->db, sizeof t->db, "%s", o->name);
    a->focus = UI_FOCUS_EDITOR;
    ui_status(a, "New query window");
}
/* The door a connection's own row offers through its menu. A window that rides
   that connection and is made current, so what is typed into it runs there: the
   connection root's row button is the plug that shuts the connection, and the
   menu is where the opening lives. The database box is left to the connection's
   own current database - a connection row's name is the connection's title, not
   a database, and stamping it into the box would put a sentence where a database
   name belongs. No tab is made by the connection itself; this is a hand. */
NG_MAYBE_UNUSED static void ui_new_query_on_conn(sqlo_app* a, int slot) {
    ui_new_tab_slot(a, slot);
    a->focus = UI_FOCUS_EDITOR;
    ui_status(a, "New query window");
}
/* Is this x on this row's chevron - the arrow that opens the node, not the name that
   opens a query? The press asks before carrying a name, the release before scripting
   a SELECT: one question, one answer, because two copies of "where the arrow is" is
   how a press begins a carry over the pixel that means "open this instead". */
NG_MAYBE_UNUSED static int ui_tree_chevron(sqlo_app* a, const dat_obj* o, int mx) {
    ui_vm* n = ui_node(a, "explorer");
    if (!n || !ui_can_expand(o->kind)) return 0;
    return (float)mx < n->x + 6 + (float)o->depth * NG_TREE_INDENT + NG_TREE_INDENT;
}
/* Open or shut one tree node. Opening a server database opens its Tables folder
   in the same movement: the table list is the thing one goes to a database for.
   Views and Programmability arrive with the same answer and are marked loaded,
   but stay shut until the reader opens them - the tree leads with the tables,
   not the whole catalog. Scoped to the server kind: a file or demo connection
   keeps opening one branch per click, which is what the scripted sessions
   assert. */
NG_MAYBE_UNUSED static void ui_tree_toggle(sqlo_app* a, dat_obj* o) {
    o->expanded = !o->expanded;
    a->treeDirty = 1;
    /* Only opening runs the ramp - it uncovers the children block from the
       parent's foot down, the rows below it already at their final places and
       riding its bottom edge. Closing snaps, like every other closing surface:
       the flatten has already dropped the block's rows and the rows below have
       already snapped up, so any ramp in flight is killed here rather than
       replayed backwards. The
       ramp replays on every open - the clock is stamped every iteration
       (main_desktop.c), so t0 is the click's own - and a node toggled mid-ramp
       takes the ramp over: only one node's block animates at a time, so the
       previous block simply lands. */
    if (o->expanded) {
        ng_expand_start(&a->treeAnim, a->nowMs);
        ui_anim_reg(UI_ANIM_TREE, a->nowMs, NG_POPUP_EXPAND_MS);
        a->treeAnimNode = o;
    } else {
        a->treeAnim.active = 0;    /* a shutting tree never animates */
        ui_anim_stop(UI_ANIM_TREE);
        a->treeAnimNode = NULL;
    }
    if (!o->expanded || o->kind != OK_DATABASE) return;
    if (o->owner < 0 || o->owner >= a->nLive) return;
    dat_db* db = &a->live[o->owner].db;
    if (db->kind != DB_TSQL) return;
    /* The folders arrive with the database's first expand; do it now if the
       click is the one that opens a database never opened before. */
    if (!o->loaded) { dat_db_expand(db, o); o->loaded = 1; }
    for (int i = 0; i < o->nchild; i++) {
        dat_obj* c = o->child[i];
        if (c->kind != OK_TABLES && c->kind != OK_VIEWS && c->kind != OK_PROGRAMMABILITY) continue;
        /* Only Tables opens with the database; the other folders are loaded
           with it (the one answer above already filled them) but stay shut,
           opening on their own click. */
        if (c->kind == OK_TABLES) c->expanded = 1;
        if (!c->loaded) { dat_db_expand(db, c); c->loaded = 1; }
    }
}
/* The connection node opens the way a click would when a connection lands. The
   fresh tree is built shut at the connection
   node (ui_live_tree), and the landing opens it through ui_tree_toggle - the
   same door a hand's click takes - so the children block uncovers on the
   expand ramp with the chevron turning on the same progress, instead of the
   whole tree appearing on the first frame. A node that is already open is
   left exactly where it was: a landing that finds its tree open opens nothing
   and starts nothing. The ramp state is the tree's own (treeAnim,
   treeAnimNode); no second clock, no second animation. */
NG_MAYBE_UNUSED static void ui_tree_conn_open(sqlo_app* a, int slot) {
    if (slot < 0 || slot >= a->nLive || !a->live[slot].root) return;
    dat_obj* o = a->live[slot].root;
    if (o->expanded) return;
    ui_tree_toggle(a, o);
}
/* The plug button's action in one place. The button's own click answers through
   it, and a double-click on the root row answers through it too: the two gestures
   say the same thing about a connection, and one code path is the only way to
   keep them from drifting apart - a second copy of the open/close logic is two
   chances to disagree about what the plug does. */
NG_MAYBE_UNUSED static void ui_tree_plug(sqlo_app* a, dat_obj* o) {
    if (o->kind == OK_OFFCONN) {
        int i = ui_off_index(a, o);
        if (i >= 0) ui_off_open(a, i);
    } else if (o->owner >= 0 && o->owner < a->nLive) {
        ui_disconnect_slot(a, o->owner);
    }
}
/* The button's action in one place, the plug's, the document's and the eye's
   together: the click handler asks this, and only this, about whatever button a
   row carries. A connection's plug connects or disconnects; a database's
   document opens an empty window bound to that database; a table's eye writes
   the table's SELECT into a tab of its own and runs it. One door for all, because the click
   handler and the tooltip ask the same question and two copies of it are two
   chances to disagree. */
NG_MAYBE_UNUSED static void ui_tree_act(sqlo_app* a, dat_obj* o) {
    if (o->kind == OK_TABLE || o->kind == OK_VIEW) { ui_script_select(a, o); return; }
    if (o->kind == OK_DATABASE) { ui_new_query_on(a, o); return; }
    ui_tree_plug(a, o);
}
NG_MAYBE_UNUSED static void ui_click_tree(ui_vm* self, int mx, int my, int press) {
    sqlo_app* a = (sqlo_app*)self->tag;
    (void)press;
    int row = ui_tree_row_at(a, my);
    a->focus = UI_FOCUS_TREE;
    /* A press that became a carry is not a click, wherever it was let go - including
       back in the tree, which is where a carry that found no query ends up. Scripting
       a SELECT there would answer a question the pointer never asked. */
    if (a->dragMoved) return;
    if (row < 0) { a->treeSel = -1; return; }
    dat_obj* o = a->row[row];
    /* Selecting a row never changes the tab you are typing in. The tree holds every
       open connection at once, so a click in one of them says which object you are
       looking at, not which connection your query should start asking. */
    /* The button on the row's right edge, asked before the name: on a shut row both do
       the same thing, and on an open row a click on the name must never close a
       connection - that click is for looking at the tree. */
    int abtn = ui_tree_act_btn(o);
    if (abtn >= 0) {
        int bx, by, bw, bh;
        ui_tree_act_rect(self, (float)(self->y + 2 + row * NG_TREE_ROW_H - a->treeScroll),
                         NG_TREE_ROW_H, &bx, &by, &bw, &bh);
        if (mx >= bx && mx < bx + bw && my >= by && my < by + bh) {
            ui_tree_mark(a, row);
            ui_tree_act(a, o);
            return;
        }
        /* The root row's other door: a double-click on the root is the plug's
           gesture by another route, and it answers through the same code above -
           connect a shut one, close an open one. Only the root: a double-click
           lower in the tree is still the branch's own, expand or shut, because
           that is the gesture the tree has always had below its roots. */
        if (a->dblClick && o->depth == 0) {
            ui_tree_mark(a, row);
            ui_tree_plug(a, o);
            return;
        }
    }
    /* A shut connection's name is not a way to connect - only the plug on the row's
       right edge is, the rule an open connection already follows: the name says which
       connection this is, the button says what happens to it. A row that connects
       when you meant to look at it connects before you decided. */
    if (ui_off_index(a, o) >= 0) { ui_tree_mark(a, row); return; }
    if (ui_tree_chevron(a, o, mx) || a->dblClick) {
        if (ui_can_expand(o->kind)) ui_tree_toggle(a, o);
    }
    /* A table's name does not script a SELECT: the eye on the row's right
       edge does that, and a click on the name is for looking at the tree - the
       row still marks, as every other row's click does. */
    ui_tree_mark(a, row);
}

/* ==== messages pane ==== */
/* A message is not always one line: a server error arrives as its header and its
   body ("Msg 15009, ...\nThe object '...' does not exist..."). These helpers say
   how tall a message is and where its pieces are, so the painter, the click
   mapping, the scroll bar and the wheel all agree on one geometry. */
NG_MAYBE_UNUSED static int ui_msg_nlines(const ui_msg* m) {
    int n = 1;
    for (const char* p = m->text; *p; p++) if (*p == '\n') n++;
    return n;
}
NG_MAYBE_UNUSED static int ui_msg_total_h(const ui_tab* t) {
    int h = 0;
    for (int i = 0; i < t->nMsg; i++) h += ui_msg_nlines(&t->msg[i]) * NG_TREE_ROW_H;
    return h;
}
/* The flat offset of message i in the pane's text: the messages joined by '\n',
   the same text Ctrl+C copies. */
NG_MAYBE_UNUSED static int ui_msg_flat0(const ui_tab* t, int i) {
    int f = 0;
    for (int k = 0; k < i && k < t->nMsg; k++) f += (int)strlen(t->msg[k].text) + 1;
    return f;
}
/* Which message and which byte of it is under a point. Returns 0 when the point
   is past the last message. The line arithmetic is the painter's, run backwards. */
NG_MAYBE_UNUSED static int ui_msg_hit(sqlo_app* a, const ui_vm* self, int mx, int my,
                                      int* outMsg, int* outLine, int* outCh) {
    ui_tab* t = ui_cur(a);
    if (!t || t->nMsg == 0 || !a->txt) return 0;   /* no font, no hit test */
    int yTop = (int)self->y + 6 - a->msgScroll;
    int cum = 0;
    for (int i = 0; i < t->nMsg; i++) {
        int h = ui_msg_nlines(&t->msg[i]) * NG_TREE_ROW_H;
        if (my < yTop + cum + h || i == t->nMsg - 1) {
            *outMsg = i;
            int nl = ui_msg_nlines(&t->msg[i]);
            int k = (my - (yTop + cum)) / NG_TREE_ROW_H;
            if (k < 0) k = 0;
            if (k >= nl) k = nl - 1;
            const char* s = t->msg[i].text;
            const char* ln = s;
            for (int j = 0; j < k; j++) {
                const char* q = strchr(ln, '\n');
                if (!q) { ln = s + strlen(s); break; }
                ln = q + 1;
            }
            /* the byte where this line begins inside the message: the hit test
               knows the letter, the caller needs the line */
            *outLine = (int)(ln - s);
            int off = ng_text_hit_x(a->txt, NG_FONT_MONO, NG_GRID_FONT_SIZE, ln,
                                    (float)(mx - (self->x + 32)));
            int len = (int)strlen(ln);
            *outCh = off > len ? len : off;
            return 1;
        }
        cum += h;
    }
    return 0;
}
/* The marked text, in the pane's own voice: the selected bytes of every message,
   the '\n' between messages kept when the mark spans it. Snaps to UTF-8 letter
   boundaries so a mark begun mid-letter cannot copy half of one. */
NG_MAYBE_UNUSED static int ui_msg_sel_text(sqlo_app* a, ui_tab* t, char* buf, int cap) {
    if (!t || t->nMsg == 0 || a->msgSelB < 0) return 0;
    int lo = a->msgSelA, hi = a->msgSelB;
    if (lo > hi) { int z = lo; lo = hi; hi = z; }
    int o = 0, f = 0;
    for (int i = 0; i < t->nMsg; i++) {
        const char* s = t->msg[i].text;
        int len = (int)strlen(s);
        int cs = lo - f, ce = hi - f;
        if (cs < 0) cs = 0;
        if (ce > len) ce = len;
        while (cs > 0 && ((unsigned char)s[cs] & 0xC0) == 0x80) cs--;
        while (ce > cs && ce < len && ((unsigned char)s[ce] & 0xC0) == 0x80) ce++;
        for (int k = cs; k < ce && o < cap - 1; k++) buf[o++] = s[k];
        int sep = f + len;                 /* the '\n' that ends this message */
        if (i + 1 < t->nMsg && lo <= sep && sep < hi && o < cap - 1) buf[o++] = '\n';
        f += len + 1;
    }
    buf[o] = 0;
    return o;
}
/* The pixel x of a byte offset inside one drawn line: the same advance walk the
   painter and the hit test use, so the highlight ends where the letter ends. */
NG_MAYBE_UNUSED static float ui_msg_line_x(sqlo_app* a, const char* s, float x0, int bytes) {
    float pen = 0;
    for (int i = 0; i < bytes && s[i]; ) {
        int used = 0;
        pen = ng_text_pen_advance(a->txt, NG_FONT_MONO, NG_GRID_FONT_SIZE, s + i, pen, &used);
        i += used > 0 ? used : 1;
    }
    return x0 + pen;
}
NG_MAYBE_UNUSED static void ui_draw_messages(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    ng_gpu* g = a->gpu;
    ui_tab* t = ui_cur(a);
    ng_gpu_rect(g, self->x, self->y, self->cw, self->ch, th_bg);
    if (!t || t->nMsg == 0) {
        ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, self->x + 12, self->y + 12,
                       "No messages.", th_text_faint, self->cw - 24);
        return;
    }
    int lh = NG_TREE_ROW_H;
    int lineH = ng_text_line_height(a->txt, NG_FONT_MONO, NG_GRID_FONT_SIZE);
    int slo = a->msgSelA, shi = a->msgSelB;
    if (slo > shi) { int z = slo; slo = shi; shi = z; }
    int hasSel = a->msgSelB >= 0 && shi > slo && a->txt;
    int yTop = (int)self->y + 6 - a->msgScroll;
    int cum = 0;
    for (int i = 0; i < t->nMsg; i++) {
        int nl = ui_msg_nlines(&t->msg[i]);
        int hh = nl * lh;
        float yy = (float)(yTop + cum);
        if (yy > self->y + self->ch) break;
        if (yy + hh < self->y) { cum += hh; continue; }
        int icon = t->msg[i].kind == 1 ? SPR_ERROR : (t->msg[i].kind == 2 ? SPR_CHECK : SPR_INFO);
        ng_color c = t->msg[i].kind == 1 ? th_err : (t->msg[i].kind == 2 ? th_ok : th_text);
        ng_sprites_draw(g, a->spr, icon, self->x + 8, yy + (lh - NG_ICON_SIZE) / 2,
                          (ng_color){th_icon.r, th_icon.g, th_icon.b, 230});
        const char* s = t->msg[i].text;
        int f0 = ui_msg_flat0(t, i);          /* the message's flat start */
        int k = 0;
        for (;;) {
            const char* q = strchr(s, '\n');
            int len = q ? (int)(q - s) : (int)strlen(s);
            float ty = yy + (float)(k * lh + (lh - lineH) / 2);
            if (ty + lineH >= self->y && ty <= self->y + self->ch) {
                if (hasSel) {
                    /* the marked part of this line, drawn under the letters */
                    int ls = f0 + (int)(s - t->msg[i].text);
                    int le = ls + len;
                    int m0 = slo > ls ? slo : ls, m1 = shi < le ? shi : le;
                    if (m1 > m0) {
                        /* the mark may start mid-line; the highlight still runs
                           from the mark's start, not the line's */
                        float hx = ui_msg_line_x(a, s, self->x + 32, m0 - ls);
                        float hw = (shi >= le) ? (float)(self->x + self->cw - 8 - hx)
                                               : ui_msg_line_x(a, s, self->x + 32, m1 - ls) - hx;
                        if (hw > 0) ng_gpu_rect(g, (int)hx, (int)ty - 1,
                                                (int)(hw + 2), lineH + 2, th_sel);
                    }
                }
                ng_text_draw(g, a->txt, NG_FONT_MONO, NG_GRID_FONT_SIZE,
                               self->x + 32, ty, s, c, self->cw - 40);
            }
            if (!q) break;
            s = q + 1; k++;
        }
        cum += hh;
    }
    ui_bar_calc(&a->msgBar, (int)(self->x + self->cw - UI_BAR_W), (int)self->y, (int)self->ch, 0,
                ui_msg_total_h(t), (int)self->ch, a->msgScroll);
    ui_bar_draw(a->gpu, &a->msgBar, a->dragBar == BAR_MSG_V);
}
/* The press that begins a mark: the anchor lands under the pointer and the old
   mark goes away, the way every other selection in the program begins. */
NG_MAYBE_UNUSED static void ui_press_messages(ui_vm* self, int mx, int my) {
    sqlo_app* a = (sqlo_app*)self->tag;
    a->focus = UI_FOCUS_MSGS;
    a->msgClickX = mx; a->msgClickY = my;
    a->msgDrag = 1;
    int mi, ch;
    int li;
    if (ui_msg_hit(a, self, mx, my, &mi, &li, &ch))
        a->msgSelA = a->msgSelB = ui_msg_flat0(ui_cur(a), mi) + li + ch;
    else
        a->msgSelA = a->msgSelB = -1;
}
NG_MAYBE_UNUSED static void ui_click_messages(ui_vm* self, int mx, int my, int press) {
    (void)mx; (void)press;          /* onClick only ever fires on release */
    sqlo_app* a = (sqlo_app*)self->tag;
    ui_tab* t = ui_cur(a);
    a->focus = UI_FOCUS_MSGS;                  /* the pane holds the keyboard: Ctrl+C is its copy */
    if (!t) return;
    /* A press that moved is a mark being drawn, not a click: the release must not
       also jump the caret, or every selection would drag the editor along. */
    if (a->msgDrag && (ng_abs(mx - a->msgClickX) > 4 || ng_abs(my - a->msgClickY) > 4))
        return;
    int row, ch;
    int li;
    if (!ui_msg_hit(a, self, mx, my, &row, &li, &ch)) return;
    int ln = t->msg[row].line;
    if (ln < 0) return;
    /* an error you can only read is half a feature: click it and the caret goes
       to the line that raised it */
    sqlo_ed_goto_line(&t->ed, ln);
    a->focus = UI_FOCUS_EDITOR;
    ui_status(a, "Line %d", ln + 1);
}

/* ==== tabs ==== */
/* The strip row machinery lives in libs/ui/ui_strip.h. */
NG_MAYBE_UNUSED static void ui_draw_tabstrip(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    ng_gpu* g = a->gpu;
    /* The strip is th_panel, flat, with th_border hairlines top and bottom, as the
       prototype settled on. The chrome above measured 1.00 against the previous
       fill - same colour, nothing between - so the window's top read as one band;
       a colour step alone would be 1.15, but with the hairline the boundary
       measures 1.47 toolbar-to-rule and 1.41 rule-to-strip - the currency this
       theme already spends on the gutter rule (1.18) and grid header rule (1.60).
       All four numbers from tools/contrast.py on the shot. */
    ng_gpu_rect(g, self->x, self->y, self->cw, self->ch, th_panel);
    ng_gpu_rect(g, self->x, self->y, self->cw, 1, th_border);
    int lh = ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE);
    /* The row scrolls, and it scrolls to wherever the current tab is: a tab you
       switch to is not allowed to be off the end of the strip you are looking at. */
    ui_strip_geom(&a->tabStrip, self->x, self->y, self->cw, self->ch, a->nTab * NG_TAB_W);
    a->tabStrip.step = NG_TAB_W;
    if (a->cur >= 0 && a->cur < a->nTab)
        /* in the row's own space: where the tab is drawn when the row is not
           scrolled, which is one arrow's width in from the row's edge */
        ui_strip_follow(&a->tabStrip, a->cur,
                        self->x + a->tabStrip.aw + a->cur * NG_TAB_W, NG_TAB_W);
    else
        a->tabStrip.lastItem = -2;
    a->tabStrip.hot = ui_strip_arrow(&a->tabStrip, a->mx, a->my);
    ng_gpu_clip_push(g);
    ng_gpu_clip_intersect(g, self->x + a->tabStrip.aw, self->y,
                            self->cw - 2 * a->tabStrip.aw, self->ch);
    float x = (float)ui_strip_x(&a->tabStrip);
    for (int i = 0; i < a->nTab; i++) {
        int wdt = NG_TAB_W;
        /* a tab entirely past the end costs nothing; one partly past is drawn and
           clipped, so it reads as continuing rather than as ending */
        if (x >= self->x + self->cw) break;
        int act = (i == a->cur);
        int hot = (a->hoverTab == i);
        ng_color bg = act ? th_tab_active : (hot ? th_panel_hi : th_tab_idle);
        ng_gpu_rect(g, x, self->y + 3, wdt, self->ch - 3, bg);
        if (act) ng_gpu_rect(g, x, self->y + 3, wdt, 2, th_accent);
        ng_gpu_rect(g, x, self->y + 3, 1, self->ch - 3, th_border);
        char label[NG_NAME_MAX + 8];
        snprintf(label, sizeof(label), "%s%s", a->tab[i].title, a->tab[i].modified ? " *" : "");
        ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, x + 12, self->y + (self->ch - lh) / 2,
                       label, act ? th_text_bright : th_text_dim, wdt - 34);
        ng_sprites_draw(g, a->spr, SPR_CLOSE_X, x + wdt - 22, self->y + (self->ch - 14) / 2,
                          hot ? th_text : th_text_faint);
        x += wdt;
    }
    ng_gpu_clip_pop(g);
    /* The arrows go down last, over the tabs. The clip above already keeps a tab
       between the two arrows, and this makes the buttons the top layer of the
       strip anyway: a tab that ever escaped the clip - a hover background, a
       sprite, a future draw that forgets it - lands under an arrow, not over it,
       and the scroll buttons stay pressable where they are drawn. */
    for (int k = 0; k < 2; k++)
        if (a->tabStrip.aw) ui_strip_arrow_draw(a->gpu, a->txt, &a->tabStrip, k, a->tabStrip.hot == k);
    ng_gpu_rect(g, self->x, self->y + self->ch - 1, self->cw, 1, th_border);
}
/* -2 means the pointer is on an arrow, not on a tab. Returning -1 for both would
   make a press on an arrow look like a press on nothing, which is how a scroll
   button ends up doing nothing while the tab under it changes. */

/* The row of result-set tabs paints its own arrows and takes its own clicks; both
   are the query tab strip's functions, so "scroll this row" means the same thing in
   either place. */
NG_MAYBE_UNUSED static void ui_draw_setstrip(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    (void)self;
    for (int k = 0; k < 2; k++)
        if (a->setStrip.aw) ui_strip_arrow_draw(a->gpu, a->txt, &a->setStrip, k, a->setStrip.hot == k);
}
NG_MAYBE_UNUSED static void ui_click_setstrip(ui_vm* self, int mx, int my, int press) {
    (void)press;
    /* the empty part of the row, and the arrows that overlay its ends */
    sqlo_app* a = (sqlo_app*)self->tag;
    ui_strip_press(&a->setStrip, mx, my);
}

NG_MAYBE_UNUSED static int ui_tab_hit(sqlo_app* a, int mx, int* closeBox) {
    ui_vm* n = ui_node(a, "tabs");
    *closeBox = 0;
    if (!n) return -1;
    if (ui_strip_arrow(&a->tabStrip, mx, a->my) >= 0) return -2;
    for (int i = 0; i < a->nTab; i++) {
        int x0 = ui_strip_x(&a->tabStrip) + i * NG_TAB_W;
        if (mx >= x0 && mx < x0 + NG_TAB_W) {
            if (mx >= x0 + NG_TAB_W - 26) *closeBox = 1;
            return i;
        }
    }
    return -1;
}
/* Open the branches above a node so that it is a row like any other. The walk goes
   through every child, expanded or not - the mark may sit under a branch a hand has
   since shut - and the nodes on the path that finds it are opened. Nothing is loaded
   here: a node that was never loaded stays that way, and the flatten's own ask is
   the only one made. Returns 1 when the tree holds the node. */
static int ui_tree_open_to(dat_obj* o, dat_obj* want) {
    if (!o) return 0;
    if (o == want) return 1;
    for (int i = 0; i < o->nchild; i++)
        if (ui_tree_open_to(o->child[i], want)) {
            if (ui_can_expand(o->kind)) o->expanded = 1;
            return 1;
        }
    return 0;
}
/* The explorer row of the greyed saved connection that stands for this address:
   the place a shut connection keeps in the explorer, and the root a disconnected
   tab comes back to. The saved list is rebuilt with the tree, so the rows are
   asked for after the flatten; the memo match is asked before it, so a tab whose
   connection the saved list does not hold - or one that is open under a tree of
   its own - flattens nothing and changes no highlight. -1 when there is no such
   row. */
static int ui_off_row_of(sqlo_app* a, const dat_conninfo* ci) {
    int rec = -1;
    for (int i = 0; i < a->conns.n; i++) {
        dat_conninfo rc;
        ui_conn_rec_ci(&a->conns.r[i], &rc);
        if (ui_live_find(a, &rc) >= 0) continue;   /* open: it has a tree, not a greyed row */
        if (ui_conn_same(&rc, ci)) { rec = i; break; }
    }
    if (rec < 0) return -1;
    a->treeDirty = 1;
    ui_tree_flatten(a);
    dat_obj* want = NULL;
    for (int i = 0; i < a->nOff; i++) if (a->offRec[i] == rec) { want = a->offRoot[i]; break; }
    if (!want) return -1;
    for (int k = 0; k < a->nRow; k++) if (a->row[k] == want) return k;
    return -1;
}
/* The explorer follows the tab: a tab switch restores the tree under the connection
   the new tab rides - the node that connection was last marked at, or its root when
   it was never marked. Only highlight and reveal: no statement is run, no catalog is
   asked for (the branches above a mark were loaded when the mark was made, and a
   shut branch opens without a query). A tab whose connection is not live comes back
   to its connection's row too: the greyed saved row the shut connection left in the
   explorer - the connection's root while it is down - which is the tab's memo that
   says which one. A tab that remembers nothing, or a connection the saved list does
   not hold, follows no tree: nothing is built, opened or run to fill the absence. */
NG_MAYBE_UNUSED static void ui_tree_follow(sqlo_app* a) {
    int slot = a->curLive;
    if (slot < 0 || slot >= a->nLive) {
        ui_tab* t = ui_cur(a);
        if (!t || !t->hasMemo) return;
        int row = ui_off_row_of(a, &t->memo);
        if (row < 0) return;
        a->treeSel = row;
        ui_vm* n = ui_node(a, "explorer");
        if (n) ui_scroll_keep(&a->treeScroll, row * NG_TREE_ROW_H, NG_TREE_ROW_H, n->ch);
        return;
    }
    dat_obj* root = a->live[slot].root;
    if (!root) return;
    dat_obj* want = a->live[slot].sel;
    if (want && !ui_tree_open_to(root, want)) { a->live[slot].sel = NULL; want = NULL; }
    a->treeDirty = 1;
    ui_tree_flatten(a);
    dat_obj* mark = want ? want : root;
    int row = -1;
    for (int i = 0; i < a->nRow; i++) if (a->row[i] == mark) { row = i; break; }
    if (row < 0) return;
    a->treeSel = row;
    ui_vm* n = ui_node(a, "explorer");
    if (n) ui_scroll_keep(&a->treeScroll, row * NG_TREE_ROW_H, NG_TREE_ROW_H, n->ch);
}
/* Show a tab and aim the editor at the connection that tab belongs to. Every way of
   changing tab - a click, the tab menu, a close that leaves the neighbour - goes
   through here, because the toolbar's right-hand end names a connection and would
   otherwise be naming the one the last tab left behind. */
NG_MAYBE_UNUSED static void ui_tab_select(sqlo_app* a, int i) {
    if (i < 0 || i >= a->nTab) return;
    a->cur = i;
    ui_live_sync(a);
    ui_tree_follow(a);                /* the tree comes back with the connection */
    ui_grid_view_reset(a);               /* the new tab has its own columns and order */
}

NG_MAYBE_UNUSED static void ui_click_tabstrip(ui_vm* self, int mx, int my, int press) {
    sqlo_app* a = (sqlo_app*)self->tag;
    (void)my; (void)press;
    /* one thing per press: an arrow that pages by a screen hides the tab you were
       looking at, which is the tab you were using as your place in the file */
    if (ui_strip_press(&a->tabStrip, mx, my)) return;
    int close = 0;
    int i = ui_tab_hit(a, mx, &close);
    if (i < 0) return;
    if (close) ui_try_close_tab(a, i);
    else ui_tab_select(a, i);
}

/* ==== splitters ==== */
NG_MAYBE_UNUSED static void ui_draw_split_v(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    int hot = (a->vm.hovered == self->myIndex) || a->dragSplit == 0;
    ng_gpu_rect(a->gpu, self->x, self->y, self->cw, self->ch, th_panel_bot);
    ng_gpu_rect(a->gpu, self->x + self->cw / 2, self->y, 1, self->ch, hot ? th_accent : th_border_soft);
}
NG_MAYBE_UNUSED static void ui_draw_split_h(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    int hot = (a->vm.hovered == self->myIndex) || a->dragSplit == 1;
    ng_gpu_rect(a->gpu, self->x, self->y, self->cw, self->ch, th_panel_bot);
    ng_gpu_rect(a->gpu, self->x, self->y + self->ch / 2, self->cw, 1, hot ? th_accent : th_border_soft);
}

/* ==== editor node - the drawing half; the model it draws is editor.h ==== */
NG_MAYBE_UNUSED static int ui_mm_grab(sqlo_app* a, int x, int y);
NG_MAYBE_UNUSED static void ui_draw_editor(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    ui_tab* t = ui_cur(a);
    if (!t) return;
    /* The strip takes its width from the text column, so the column has to be
       measured with the strip already subtracted - otherwise the last characters
       of every line hide behind the picture of the file. */
    /* The row bar gets a band of its own at the bottom of the editor, as the grid's
       does. Whether the band is wanted is a question about the lines, not
       the bar (a line wider than the text column), so it is decidable before drawing:
       this asks the column's width last frame rather than the bar's on/off flag, so
       band and bar don't each wait for the other. The band is charged to the draw -
       viewH shrinks with it - and scroll range, on-screen caret and minimap viewport
       all ask that number, so the last line can be scrolled out from under the band. */
    int bodyH = (int)self->ch;
    if (sqlo_ed_content_w(&t->ed) > sqlo_ed_text_w(&t->ed)) bodyH -= UI_BAR_W;
    if (bodyH < 0) bodyH = 0;
    a->edBodyY = (int)self->y; a->edBodyH = bodyH;
    int mmW = sqlo_ed_mm_w(&t->ed, self->cw, bodyH);
    sqlo_ed_draw(&t->ed, a->gpu, self->x, self->y, self->cw - mmW, bodyH,
                 a->focus == UI_FOCUS_EDITOR, a->nowMs);
    /* Two bars, because the editor scrolls two ways: a long line (wide INSERT,
       generated script, wrap off) needs a way past the right edge beyond the wheel.
       The vertical bar runs the body - the band the text is drawn into - and its
       thumb is a fraction of that band. */
    {
        int content = t->ed.nVis * t->ed.lineH, view = bodyH;
        int hcontent = sqlo_ed_content_w(&t->ed), hview = sqlo_ed_text_w(&t->ed);
        ui_bar_calc(&a->edBar, (int)(self->x + self->cw - UI_BAR_W), (int)self->y, bodyH, 0,
                    content, view, t->ed.scrollY);
        ui_bar_calc(&a->edHBar, (int)self->x, (int)(self->y + bodyH),
                    (int)self->cw - (a->edBar.on ? UI_BAR_W : 0), 1, hcontent, hview, t->ed.scrollX);
        ui_bar_draw(a->gpu, &a->edBar, a->dragBar == BAR_ED_V);
        ui_bar_draw(a->gpu, &a->edHBar, a->dragBar == BAR_ED_H);
    }
    /* The strip sits between the text and the vertical bar. It is painted after
       the editor so the picture is not underlaid by the text's own background, and
       its rectangle is recorded for the pointer, which is asked the frame after it
       was drawn - the same arrangement the bars use. */
    a->mmOn = 0; a->mmRows = 0;
    if (mmW > 0) {
        a->mmX = self->x + self->cw - mmW - (a->edBar.on ? UI_BAR_W : 0);
        a->mmY = self->y;
        a->mmW = mmW;
        a->mmH = bodyH;
        a->mmOn = 1;
        int over = ui_mm_grab(a, a->mx, a->my);
        a->mmRows = sqlo_ed_mm_draw(&t->ed, a->gpu, a->mmX, a->mmY, a->mmW, a->mmH,
                                    over ? (float)a->my : -1.0f, &a->mmPrevY, &a->mmPrevH);
    }
}
/* Does this point belong to the minimap? One function, because the hover
   preview, the press that jumps, the cursor that says "this is a handle" and the
   number the harness prints cannot each have their own idea of where the strip is. */
NG_MAYBE_UNUSED static int ui_mm_grab(sqlo_app* a, int x, int y) {
    return a->mmOn && x >= (int)a->mmX && x < (int)(a->mmX + a->mmW) &&
           y >= (int)a->mmY && y < (int)(a->mmY + a->mmH);
}
/* A press in the strip moves the pane, not the caret. The picture is a way to get
   somewhere; a caret dropped into it would be a caret placed on a line the pointer
   never saw. */
NG_MAYBE_UNUSED static int ui_press_minimap(sqlo_app* a, int x, int y) {
    if (a->modal.kind != MODAL_NONE || !ui_mm_grab(a, x, y)) return 0;
    ui_tab* t = ui_cur(a);
    if (!t) return 0;
    a->dragMM = 1;
    t->ed.scrollY = sqlo_ed_mm_scroll(&t->ed, a->mmY, a->mmH, (float)y);
    sqlo_ed_scroll(&t->ed, 0, 0);            /* clamps to the real geometry */
    return 1;
}
/* A press that lands on any of the app's bars belongs to that bar: no caret move,
   no selection, no text drag, no column resize. Returns 1 when a bar took it.
   The geometry tested is the one painted on the previous frame, which is the same
   geometry the drawing put the thumb at. */
NG_MAYBE_UNUSED static int ui_press_bars(sqlo_app* a, int x, int y) {
    ui_bar* bars[5] = { &a->edBar, &a->edHBar, &a->gridBar, &a->gridHBar, &a->msgBar };
    int ids[5] = { BAR_ED_V, BAR_ED_H, BAR_GRID_V, BAR_GRID_H, BAR_MSG_V };
    for (int i = 0; i < 5; i++) {
        ui_bar* b = bars[i];
        int g = ui_bar_grab(b, x, y);
        if (g < 0) continue;
        int coord = b->horiz ? x : y;
        int start = b->horiz ? b->x : b->y;
        if (g == 0) { a->dragBar = ids[i]; a->barGrab = coord - (start + b->t0); return 1; }
        a->dragBar = BAR_NONE;
        a->dragMM = 0;
        int view = b->horiz ? ng_max(b->w, 1) : ng_max(b->h, 1);
        int dir = (coord < start + b->t0) ? -1 : 1;
        int page = ng_max(view * 3 / 4, 1);      /* most of a screen, so text above is still in reach */
        switch (ids[i]) {
            case BAR_ED_V: case BAR_ED_H: {
                ui_tab* t = ui_cur(a);
                if (t) sqlo_ed_scroll(&t->ed, ids[i] == BAR_ED_H ? dir * page : 0,
                                      ids[i] == BAR_ED_V ? dir * page : 0);
                break;
            }
            case BAR_MSG_V: a->msgScroll = ng_max(a->msgScroll + dir * page, 0); break;
            default:
                a->gridScrollY = ng_max(a->gridScrollY + dir * page, 0);
                a->gridScrollX = ng_max(a->gridScrollX + dir * page, 0);
                break;
        }
        return 1;
    }
    return 0;
}

/* ==== drag and carry ==== */
/* A name picked up from the explorer and let go in the query. Carriable rows: those
   the tree draws with a name of their own, not the collections holding them -
   folders are structure (dropping "Columns" into a query answers nothing), and the
   server root's words are a sentence about a connection ("SQLite (memory)"), not an
   identifier anybody can type. */
NG_MAYBE_UNUSED static int ui_can_carry(dat_objkind k) {
    switch (k) {
        case OK_DATABASE: case OK_SCHEMA: case OK_TABLE: case OK_VIEW:
        case OK_COLUMN: case OK_KEY: case OK_INDEX: case OK_CONSTRAINT:
        case OK_TRIGGER: case OK_PROC: case OK_FUNC: case OK_TYPE:
            return 1;
        default: return 0;
    }
}
/* Put the name down. `dragMoved` is a tri-state - 0 near the press it went down on, 1
   travelling, -1 cancelled with Escape - and this is the zero it returns to. */
NG_MAYBE_UNUSED static void ui_carry_clear(sqlo_app* a) {
    a->dragRow = -1; a->dragMoved = 0; a->dragKind = 0; a->dragName[0] = 0;
    a->carryW = a->carryH = 0;
}
/* The table or view a column, key, index, constraint or trigger belongs to. The tree
   has no parent pointer, but the flattened rows are in document order with a depth,
   which is the same fact in a shape the pointer has already reached. Collection rows are
   stepped over: they hold things, they do not own them. */
NG_MAYBE_UNUSED static dat_obj* ui_obj_owner(sqlo_app* a, int row) {
    if (row < 0 || row >= a->nRow) return NULL;
    dat_obj* o = a->row[row];
    int d = o->depth;
    for (int j = row - 1; j >= 0; j--) {
        dat_obj* p = a->row[j];
        if (p->depth >= d) continue;
        if (p->kind == OK_TABLE || p->kind == OK_VIEW) return p;
        d = p->depth;
    }
    return NULL;
}
/* The name a drop leaves is the same name the "Script as ..." items generate: one
   quoting rule (dat_quote_ident) and one qualification rule (dat_script_target),
   shared rather than repeated - a dropped name reading differently from the generated
   statement would be the app saying two things about one object. A column is named
   through its table: one level deeper, same two rules. */
NG_MAYBE_UNUSED static void ui_carry_name(sqlo_app* a, int row, char* out, int outSz) {
    if (row < 0 || row >= a->nRow) { out[0] = 0; return; }
    dat_obj* o = a->row[row];
    /* The dropped object's connection names it: one connection's table quoted
       with another's quoting rule is a name the server will not find. */
    int dialect = dat_db_dialect(ui_owner_db(a, o));
    ng_str q; ng_str_init(&q);
    dat_obj* owner = (o->kind == OK_TABLE || o->kind == OK_VIEW) ? NULL : ui_obj_owner(a, row);
    if (owner) {
        dat_script_target(&q, owner, dialect);
        ng_str_putc(&q, '.');
        dat_quote_ident(&q, o->name, dialect);
    } else dat_script_target(&q, o, dialect);
    snprintf(out, (size_t)outSz, "%s", ng_str_c(&q));
    ng_str_free(&q);
}
/* Where a carried name would land: the editor's text, and nothing else - not the
   grid, messages or picture. The gutter counts as text (the drop lands on the line
   the pointer is level with); the minimap does not (dropping on a picture of the
   file is dropping on a map). The chip's frame, cursor and harness all ask this one
   function, so the highlight cannot promise a landing the release refuses. */
NG_MAYBE_UNUSED static ui_vm* ui_carry_target(sqlo_app* a, int x, int y) {
    if (a->modal.kind != MODAL_NONE) return NULL;
    int hit = ui_vm_hit(&a->vm, x, y);
    if (hit < 0) return NULL;
    ui_vm* n = &a->vm.n[hit];
    if (n->tagKind != TAGK_EDITOR) return NULL;
    if (ui_mm_grab(a, x, y)) return NULL;
    return n;
}
/* How far the pointer has to move before a press on a name is a carry rather than a
   click. A click that wobbles has to keep its SELECT, and a drag that means to travel
   moves further than a wobble. */
#define SQLO_CARRY_START_PX 4
NG_MAYBE_UNUSED static void ui_carry_press(sqlo_app* a, int x, int y) {
    ui_carry_clear(a);
    int row = ui_tree_row_at(a, y);
    if (row < 0) return;
    dat_obj* o = a->row[row];
    if (!ui_can_carry(o->kind)) return;
    if (ui_tree_chevron(a, o, x)) return;   /* that pixel says "open this", not "take this" */
    a->dragRow = row; a->dragKind = o->kind;
    a->dragPX = x; a->dragPY = y;
    ui_carry_name(a, row, a->dragName, (int)sizeof a->dragName);
}
/* The name goes where the pointer let go: caret to the release point, name at the
   caret - the same two steps a click and a typed word take, so the undo journal,
   syntax colouring and caret-visible scrolling already know what to do. The
   completion list is put away, not refreshed - the name arrived whole - and letting
   go outside the query does nothing, as always. */
NG_MAYBE_UNUSED static void ui_carry_drop(sqlo_app* a, int x, int y) {
    ui_vm* n = ui_carry_target(a, x, y);
    if (!n || !a->dragName[0]) return;
    ui_tab* t = ui_cur(a);
    if (!t) return;
    a->focus = UI_FOCUS_EDITOR;
    ui_intelli_close(a);
    sqlo_ed_click(&t->ed, x - (int)n->x, y - (int)n->y, 0);
    /* Its own undo group: the keystroke before it was in another pane, and undoing a
       dropped name should take the name away and leave what was being typed alone. */
    ui_edit_group(a, t, 1);
    sqlo_ed_insert(&t->ed, a->dragName, (int)strlen(a->dragName));
    ui_tab_dirty(a, t);
    sqlo_ed_ensure_visible(&t->ed);
    sqlo_ed_hold_caret(&t->ed, a->nowMs);
}
/* Escape puts the name back. `dragMoved` goes to -1 rather than 0 so the release knows
   this press was a carry that was cancelled: it must not drop, and it must not fall
   back into the click that scripts a SELECT. */
NG_MAYBE_UNUSED static void ui_carry_cancel(sqlo_app* a) {
    if (a->dragRow < 0) return;
    a->dragMoved = -1;
    a->dragName[0] = 0;
}
/* The name travels as a chip under the pointer: the object's own icon, the name the
   drop will leave, and a border that lights up over the one place it can be let go.
   Framed rather than bare text, because words painted across three panes read as a
   rendering fault - the lesson the context-menu arrows already taught. */
NG_MAYBE_UNUSED static void ui_carry_draw(sqlo_app* a) {
    a->carryW = a->carryH = 0;
    if (a->dragRow < 0 || a->dragMoved != 1) return;
    ng_gpu* g = a->gpu;
    int lh = ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE);
    int pad = 7, gap = 6;
    int nameW = ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, a->dragName, 320);
    int w = pad + NG_ICON_SIZE + gap + nameW + pad;
    int h = ng_max(lh, NG_ICON_SIZE) + 2 * pad;
    int x = a->mx + 14, y = a->my + 14;
    if (x + w > a->w) x = ng_max(a->w - w, 0);      /* the whole chip stays on screen */
    if (y + h > a->h) y = ng_max(a->h - h, 0);
    int land = ui_carry_target(a, a->mx, a->my) != NULL;
    ng_gpu_round(g, x, y, w, h, 4, th_panel_top, th_panel_top,
                   land ? th_accent : th_border, 1);
    /* the chip follows the kind's mark - the console glyph for connection
       roots - in the row's tints */
    ng_sprites_draw(g, a->spr, ui_icon_for((dat_objkind)a->dragKind),
                      x + pad, y + (h - NG_ICON_SIZE) / 2,
                      land ? th_text : th_text_faint);
    ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, x + pad + NG_ICON_SIZE + gap,
                   y + (h - lh) / 2, a->dragName, land ? th_text_bright : th_text_dim,
                   w - 2 * pad - NG_ICON_SIZE - gap);
    a->carryX = x; a->carryY = y; a->carryW = w; a->carryH = h;
}

NG_MAYBE_UNUSED static void ui_press_editor(ui_vm* self, int mx, int my) {
    sqlo_app* a = (sqlo_app*)self->tag;
    ui_tab* t = ui_cur(a);
    if (!t) return;
    ui_intelli_close(a);          /* a click moves the caret somewhere else */
    a->focus = UI_FOCUS_EDITOR;
    if (a->dblClick) { sqlo_ed_double_click(&t->ed, mx - self->x, my - self->y); return; }
    int fold = sqlo_ed_fold_at(&t->ed, mx - self->x, my - self->y);
    if (fold >= 0) { sqlo_ed_toggle_fold(&t->ed, fold); return; }
    /* caret lands on the button going down, and the drag can start from there;
       the release only ends the drag (see ui_click_editor) */
    sqlo_ed_click(&t->ed, mx - self->x, my - self->y, (a->mods & UI_SHIFT) ? 1 : 0);
    sqlo_ed_ensure_visible(&t->ed);
    a->dragText = 1;
}
/* The release does nothing for the editor beyond ending the drag: everything a
   click would do already happened on the press. */
NG_MAYBE_UNUSED static void ui_click_editor(ui_vm* self, int mx, int my, int press) {
    sqlo_app* a = (sqlo_app*)self->tag;
    (void)mx; (void)my; (void)press;
    a->dragText = 0;
}

/* ==== find panel ==== */
/* The bar's three buttons, in node tagIdx order: 0 Replace, 1 Replace all, 2 Find.
   One table because the layout measures the labels, the draw prints them and the
   two must never disagree about which word a node carries. */
static const char* const ui_find_btn_lab[3] = { "Replace", "Replace all", "Find" };

/* Lay the bar out once a frame and write the answer into the widget nodes and the
   two text boxes. The nodes are placed once here; the view model does the
   hit test, the hover and the click, and the draw reads the rectangles back off
   them. The bar itself keeps its fixed 560x74 (ui_place_findbar); only the inside
   is laid out. */
NG_MAYBE_UNUSED static void ui_find_geom(sqlo_app* a, ui_vm* self) {
    /* An overlay child is placed by the layout from its ax/ay; writing the
       rectangle as well is what lets this frame's hover and draw read it - the
       next layout lands on the same numbers. */
#define FIND_PLACE(n, px, py, pw, ph) do { ui_vm* _n = (n); if (_n) { \
        ui_vm_move_abs(_n, px, py, pw, ph); \
        _n->x = px; _n->y = py; _n->cw = pw; _n->ch = ph; } } while (0)
    int x = self->x + 16;
    int y1 = self->y + 12, y2 = self->y + 42;

    /* row 2: Replace: [text]      [Replace] [Replace all] - the buttons are measured
       from their own labels and pushed against the right edge, so a wider label or a
       wider font moves the boxes rather than overlapping them. The buttons are placed
       first, because the boxes are sized against what is left over. */
    int bw[3];
    for (int i = 0; i < 3; i++)
        bw[i] = 16 + ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, ui_find_btn_lab[i], 0);
    int right = self->x + self->cw - 16;
    /* row 1, at the same right edge: the Find button over Replace, the close box
       over Replace all, both the height of the buttons under them. The bar's way
       out by pointer is a control that says close. */
    int closeX = right - 22;
    int findX = closeX - 8 - bw[2];
    int repAllX = right - bw[1];
    int repX = repAllX - 8 - bw[0];
    FIND_PLACE(ui_node(a, "find.close"), closeX, y1 - 4, 22, 22);
    FIND_PLACE(ui_node(a, "find.b2"), findX, y1 - 4, bw[2], 22);
    FIND_PLACE(ui_node(a, "find.b1"), repAllX, y2 - 4, bw[1], 22);
    FIND_PLACE(ui_node(a, "find.b0"), repX, y2 - 4, bw[0], 22);

    /* row 1: Find: [pattern]  [x] Match case   .........   [Find] [x]
       The pattern box is measured against the square, label and hint, so a control
       added to this row takes width from the box instead of drawing over it. A
       box's node is the hit band ui_field_hot answers to: four px above the
       border, because a pointer on the border of a box means the box. */
    int labW = ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, "Find:", 0);
    int chkLabW = ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, "Match case", 0);
    a->findF.x = x + labW + 8; a->findF.y = y1 - 4; a->findF.h = 22;
    a->findF.w = ng_max(findX - 12 - (NG_ICON_SIZE + 20 + chkLabW + 14) - a->findF.x, 120);
    int chkX = a->findF.x + a->findF.w + 14, chkY = y1 - 2;
    FIND_PLACE(ui_node(a, "find.pat"), a->findF.x, a->findF.y - 4, a->findF.w, a->findF.h + 4);
    FIND_PLACE(ui_node(a, "find.chk"), chkX, chkY, NG_ICON_SIZE + 4, NG_ICON_SIZE + 4);

    int rlabW = ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, "Replace:", 0);
    a->replF.x = x + rlabW + 8; a->replF.y = y2 - 4; a->replF.h = 22;
    a->replF.w = ng_max(repX - 12 - a->replF.x, 120);
    FIND_PLACE(ui_node(a, "find.repl"), a->replF.x, a->replF.y - 4, a->replF.w, a->replF.h + 4);
#undef FIND_PLACE
}

/* The bar's own painting: the panel, the two labels, the two boxes and the hint.
   The widgets paint themselves (ui_draw_find* below) - the view model paints a
   node's children after the node, so they land over the panel in the order the bar
   always drew them, and none of the rectangles overlap, so the order cannot show. */
NG_MAYBE_UNUSED static void ui_draw_findbar(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    ng_gpu* g = a->gpu;
    ng_gpu_rect(g, self->x, self->y, self->cw, self->ch, (ng_color){0, 0, 0, 90});
    ng_gpu_round(g, self->x + 4, self->y + 4, self->cw - 8, self->ch - 8, 5,
                   th_panel_top, th_panel_bot, th_border, 1);
    int x = self->x + 16;
    int y1 = self->y + 12, y2 = self->y + 42;

    ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, x, y1, "Find:", th_text_dim, 60);
    ng_gpu_rect(g, a->findF.x, a->findF.y, a->findF.w, a->findF.h, th_bg);
    ng_gpu_round(g, a->findF.x, a->findF.y, a->findF.w, a->findF.h, 3,
                   (ng_color){0, 0, 0, 0}, (ng_color){0, 0, 0, 0},
                   a->focus == UI_FOCUS_FIND ? th_accent : th_border, 1);
    /* the box's rectangle goes onto the field, because the click test and the
       caret measurement both need it and neither should guess it */
    ui_field_paint(a, g, &a->findF, a->focus == UI_FOCUS_FIND);

    /* the second row */
    ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, x, y2, "Replace:", th_text_dim, 90);
    ng_gpu_rect(g, a->replF.x, a->replF.y, a->replF.w, a->replF.h, th_bg);
    ng_gpu_round(g, a->replF.x, a->replF.y, a->replF.w, a->replF.h, 3,
                   (ng_color){0, 0, 0, 0}, (ng_color){0, 0, 0, 0},
                   a->focus == UI_FOCUS_REPLACE ? th_accent : th_border, 1);
    ui_field_paint(a, g, &a->replF, a->focus == UI_FOCUS_REPLACE);

    /* the hint is measured and pushed up against the Find button, not placed at a
       guessed offset, and dropped when the bar is too narrow - half a sentence reads
       worse than none. It does not say how to close the bar: the bar has a control
       for that. */
    const char* hint = "Enter: next / replace";
    int hintW = ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, hint, 0);
    ui_vm* fn = ui_node(a, "find.find");
    ui_vm* cn = ui_node(a, "find.chk");
    int hx = (fn ? fn->x : self->x + self->cw) - 12 - hintW;
    int afterChk = (cn ? cn->x + 20 +
                          ng_text_advance(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, "Match case", 0)
                       : 0) + 18;
    if (hx >= afterChk)
        ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, hx, y1, hint, th_text_faint, hintW);
}

/* One of the bar's three buttons. The skin is ui_skin_box's - a gradient the view
   model's flat colour mix cannot draw, and a hover that answers at once, the way
   the baselines were recorded with - so the node paints itself; the hit rect, the
   hover state and the click are the node's. The label sits on the row's baseline,
   which is what the boxes' text sits on: a label centred in its own 22 px frame
   would sit 4 px below the words it is next to. */
NG_MAYBE_UNUSED static void ui_draw_findbtn(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    int hot = (self->state & VM_HOVER) != 0;
    ui_skin_box(a->gpu, self->x, self->y, self->cw, self->ch, hot, 3);
    ng_text_draw(a->gpu, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE,
                 self->x + 8, self->y + 4, ui_find_btn_lab[self->tagIdx],
                 hot ? th_text : th_text_dim, self->cw - 16);
}

/* Match case: the square and its label. */
NG_MAYBE_UNUSED static void ui_draw_findchk(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    ng_sprites_draw(a->gpu, a->spr, a->findCase ? SPR_CHECKBOX : SPR_BOX,
                    (float)self->x, (float)self->y, (ng_color){th_icon.r, th_icon.g, th_icon.b, 220});
    ng_text_draw(a->gpu, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE,
                 self->x + 20, self->y + 2, "Match case", th_text_dim, 90);
}

/* Close: the same frame as the buttons, with the cross the tabs use. */
NG_MAYBE_UNUSED static void ui_draw_findclose(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    int hot = (self->state & VM_HOVER) != 0;
    ui_skin_box(a->gpu, self->x, self->y, self->cw, self->ch, hot, 3);
    ng_sprites_draw(a->gpu, a->spr, SPR_CLOSE_X,
                    self->x + (self->cw - NG_ICON_SIZE) / 2,
                    self->y + (self->ch - NG_ICON_SIZE) / 2,
                    hot ? th_text : th_text_dim);
}

/* The buttons answer on the release, as everywhere else; the view model refuses a
   release outside the node the press began in. */
NG_MAYBE_UNUSED static void ui_click_findbtn(ui_vm* self, int mx, int my, int press) {
    sqlo_app* a = (sqlo_app*)self->tag;
    (void)mx; (void)my; (void)press;
    static const int act[3] = { ACT_REPLACE, ACT_REPLACE_ALL, ACT_FIND_NEXT };
    /* The three buttons of the bar are built with tagIdx 0..2; the bound is
       there so a node reusing this handler with any other index reads nothing
       past the table - a wrong index fires no action, not a neighbour's. */
    if (self->tagIdx >= 0 && self->tagIdx < 3) ui_action(a, act[self->tagIdx]);
}

/* The square toggles on the press: it is under the finger when it ticks. */
NG_MAYBE_UNUSED static void ui_press_findchk(ui_vm* self, int mx, int my) {
    sqlo_app* a = (sqlo_app*)self->tag;
    (void)mx; (void)my;
    a->findCase = !a->findCase;
    a->findAt = 0;
    ui_status(a, a->findCase ? "Find matches case" : "Find ignores case");
}

/* The bar's one way out by pointer. The keyboard goes back to the editor, the
   way Esc hands it back: a focus left pointing at a box that is no longer drawn
   is a state nothing on screen can account for. */
NG_MAYBE_UNUSED static void ui_click_findclose(ui_vm* self, int mx, int my, int press) {
    sqlo_app* a = (sqlo_app*)self->tag;
    (void)mx; (void)my; (void)press;
    a->findActive = 0; a->focus = UI_FOCUS_EDITOR;
}

/* The pattern box takes the caret as the button goes down, the way the editor beside
   it does. A caret that waits for the release cannot be dragged with, and the arrows
   and Backspace that fix a pattern are worth nothing if the pointer cannot put the
   caret where the typo is. tagIdx says which box: 0 the pattern, 1 the replacement. */
NG_MAYBE_UNUSED static void ui_press_findfield(ui_vm* self, int mx, int my) {
    sqlo_app* a = (sqlo_app*)self->tag;
    ui_field* f = self->tagIdx ? &a->replF : &a->findF;
    a->focus = self->tagIdx ? UI_FOCUS_REPLACE : UI_FOCUS_FIND;
    ui_field_hit(a, f, mx);
    if (a->dblClick) ui_field_word_select(f);
    a->dragF = f;
}
/* The release hands the focus back to the box the press was in: the press puts
   the pointer where it is, and a release that names one box unconditionally moves
   it back. The view model only brings a release to the node the press began in,
   so the node's own index is the answer; re-reading the rectangles here could
   disagree with the press. */
NG_MAYBE_UNUSED static void ui_click_findfield(ui_vm* self, int mx, int my, int press) {
    sqlo_app* a = (sqlo_app*)self->tag;
    (void)mx; (void)my; (void)press;
    a->focus = self->tagIdx ? UI_FOCUS_REPLACE : UI_FOCUS_FIND;
}

/* ==== menu bar ==== */
typedef struct { const char* id; const char* title; const ui_menuitem* items; int n; } ui_menudef;

static const ui_menuitem ui_mi_file[] = {
    {"New Query", ACT_NEW_QUERY, "Ctrl+N", SPR_NEWQUERY, NULL, NULL, 0},
    {"Open...",  ACT_OPEN,      "Ctrl+O", SPR_OPEN, NULL, NULL, 0},
    {"Close Tab", ACT_CLOSE_TAB, "Ctrl+W", SPR_CLOSE_X, NULL, NULL, 0},
    {"Close All", ACT_CLOSE_ALL, "", SPR_CLOSE_X, NULL, NULL, 0},
    {"", ACT_NONE, "", -1, NULL, NULL, 0},
    {"Save As...", ACT_SAVE_AS, "Ctrl+Shift+S", SPR_SAVE, NULL, NULL, 0},
    {"", ACT_NONE, "", -1, NULL, NULL, 0},
    {"Exit", ACT_EXIT, "Alt+F4", SPR_STOP, NULL, NULL, 0}
};
static const ui_menuitem ui_mi_edit[] = {
    {"Undo", ACT_UNDO, "Ctrl+Z", SPR_UNDO, NULL, NULL, 0},
    {"Redo", ACT_REDO, "Ctrl+Y", SPR_REDO, NULL, NULL, 0},
    {"", ACT_NONE, "", -1, NULL, NULL, 0},
    {"Cut", ACT_CUT, "Ctrl+X", SPR_CUT, NULL, NULL, 0},
    {"Copy", ACT_COPY, "Ctrl+C", SPR_COPY, NULL, NULL, 0},
    {"Paste", ACT_PASTE, "Ctrl+V", SPR_PASTE, NULL, NULL, 0},
    {"", ACT_NONE, "", -1, NULL, NULL, 0},
    {"Find", ACT_FIND, "Ctrl+F", SPR_FIND, NULL, NULL, 0},
    {"Find Next", ACT_FIND_NEXT, "F3", SPR_FIND, NULL, NULL, 0},
    {"Replace...", ACT_REPLACE_OPEN, "Ctrl+H", SPR_FIND, NULL, NULL, 0},
    {"Replace All", ACT_REPLACE_ALL, "Ctrl+Shift+H", SPR_FIND, NULL, NULL, 0},
    {"Select All", ACT_SELECT_ALL, "Ctrl+A", SPR_SELECTALL, NULL, NULL, 0},
    {"", ACT_NONE, "", -1, NULL, NULL, 0},
    {"Make Text Bigger", ACT_FONT_BIGGER, "Ctrl++", -1, NULL, NULL, 0},
    {"Make Text Smaller", ACT_FONT_SMALLER, "Ctrl+-", -1, NULL, NULL, 0},
    {"Default Text Size", ACT_FONT_DEFAULT, "Ctrl+0", -1, NULL, NULL, 0},
    {"", ACT_NONE, "", -1, NULL, NULL, 0},
    {"Options...", ACT_OPTIONS, "", SPR_OPTIONS, NULL, NULL, 0}
};
static const ui_menuitem ui_mi_query[] = {
    {"Execute", ACT_EXECUTE, "Ctrl+R", SPR_EXECUTE, NULL, NULL, 0},
    {"", ACT_NONE, "", -1, NULL, NULL, 0},
    {"Results to Grid", ACT_SHOW_RESULTS, "", SPR_RESULTS, NULL, NULL, 0},
    {"Results to Messages", ACT_SHOW_MSGS, "", SPR_MESSAGES, NULL, NULL, 0},
    {"", ACT_NONE, "", -1, NULL, NULL, 0},
    {"Script Selected Object", ACT_SCRIPT_SELECT, "", SPR_SCRIPT, NULL, NULL, 0},
    {"Toggle Fold", ACT_TOGGLE_FOLD, "Ctrl+M", SPR_CHEVRON_DOWN, NULL, NULL, 0},
    {"Collapse All", ACT_COLLAPSE_ALL, "Ctrl+Shift+M", SPR_CHEVRON_RIGHT, NULL, NULL, 0},
    {"Toggle Comment", ACT_COMMENT, "Ctrl+K", SPR_COMMENT, NULL, NULL, 0}
};
static const ui_menuitem ui_mi_conn[] = {
    {"Connect", ACT_CONNECT, "", SPR_CONNECT, NULL, NULL, 0},
    {"Disconnect", ACT_DISCONNECT, "", SPR_DISCONNECT, NULL, NULL, 0},
    {"", ACT_NONE, "", -1, NULL, NULL, 0},
    {"Refresh", ACT_REFRESH, "", SPR_REFRESH, NULL, NULL, 0}
};
static const ui_menuitem ui_mi_help[] = {
    {"Help", ACT_HELP, "F1", SPR_HELP, NULL, NULL, 0},
    {"About SQLon", ACT_ABOUT, "", SPR_INFO, NULL, NULL, 0}
};
/* A menu's item count is the array's length, spelled by the compiler, so a count
   cannot drift when an item is added. `menumatches` in the harness keeps the
   source, the shortcut table and the measured width equal. */
#define UI_MI_N(arr) ((int)(sizeof(arr) / sizeof((arr)[0])))
static const ui_menudef ui_menus[] = {
    {"menu.file", "File",       ui_mi_file,  UI_MI_N(ui_mi_file)},
    {"menu.edit", "Edit",       ui_mi_edit,  UI_MI_N(ui_mi_edit)},
    {"menu.query","Query",      ui_mi_query, UI_MI_N(ui_mi_query)},
    {"menu.conn", "Connection", ui_mi_conn,  UI_MI_N(ui_mi_conn)},
    {"menu.help", "Help",       ui_mi_help,  UI_MI_N(ui_mi_help)},
};
#define UI_N_MENUS ((int)(sizeof(ui_menus)/sizeof(ui_menus[0])))

NG_MAYBE_UNUSED static void ui_open_menu(sqlo_app* a, int menuIdx);
NG_MAYBE_UNUSED static void ui_close_menu(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_ctx_close(sqlo_app* a);
NG_MAYBE_UNUSED static void ui_grid_sort_dir(sqlo_app* a, int col, int dir);

NG_MAYBE_UNUSED static void ui_click_menu_item(ui_vm* self, int mx, int my, int press) {
    sqlo_app* a = (sqlo_app*)self->tag;
    (void)mx; (void)my; (void)press;
    int act = self->tagIdx;
    ui_close_menu(a);
    if (act != ACT_NONE) ui_action(a, act);
}
/* The menu titles are a toggle: a second click on the title that already owns
   the dropdown closes it. openMenu holds a *node* index while tagIdx is the index
   into ui_menus[] - two different index spaces, never compared directly. */
NG_MAYBE_UNUSED static void ui_click_menu_bar(ui_vm* self, int mx, int my, int press) {
    sqlo_app* a = (sqlo_app*)self->tag;
    (void)mx; (void)my; (void)press;
    int want = self->tagIdx;
    if (a->openMenu >= 0 && a->vm.n[a->openMenu].tagIdx == want) ui_close_menu(a);
    else ui_open_menu(a, want);
}

/* ------------------------------------------------- hand-decorated window ---- */
/* The window has no frame of its own: the chrome strip at the top of the
   surface wears the title, the menus and - on desktop - the three window
   buttons, and the pointer's own bands at the edges and corners resize. The
   UI decides which of those a press or a hover is; the host decides what the
   window system does about it. One pointer, one function: sqlo_win_hook is
   set by the desktop host at startup and stays NULL everywhere else (the
   headless harness, the tests), where the strip is a picture only and the
   window buttons answer as before. */
enum { UI_WIN_MIN = 0, UI_WIN_MAX, UI_WIN_DRAG, UI_WIN_RESIZE, UI_WIN_CLOSE };
NG_MAYBE_UNUSED static void (*sqlo_win_hook)(int op, int arg);

/* one of the strip's own controls - a menu title or a window button - is under
   the pointer. Those answer as nodes; everything else on the strip is the
   window's to drag, and the bands are the window's to resize. */
NG_MAYBE_UNUSED static int ui_win_chrome_hit(sqlo_app* a, int x, int y) {
    int h = ui_vm_hit(&a->vm, x, y);
    if (h < 0) return 0;
    ui_vm* n = &a->vm.n[h];
    return n->tagKind == TAGK_WINBTN || n->onClick == ui_click_menu_bar;
}

/* a live scroll bar keeps its own band: the resize zones run under the grid's
   and the editor's thumbs on the right edge, and a press meant for a thumb
   must not become a resize. */
NG_MAYBE_UNUSED static int ui_win_bar_under(sqlo_app* a, int x, int y) {
    return ui_bar_grab(&a->edBar, x, y) >= 0 || ui_bar_grab(&a->edHBar, x, y) >= 0 ||
           ui_bar_grab(&a->gridBar, x, y) >= 0 || ui_bar_grab(&a->gridHBar, x, y) >= 0 ||
           ui_bar_grab(&a->msgBar, x, y) >= 0;
}

/* What the window system's own hit test should answer for one point of the
   surface, in the units the layout speaks. The desktop host asks this from
   WM_NCHITTEST (main_desktop.c) and maps the answer onto the HT codes, so the
   shell's move/size loops - the ones Snap Assist, the snap layouts and
   FancyZones ride inside - start on a press here the way they start on any
   decorated window's. The rules are the press path's rules (ui_mouse_press's
   hand-decorated block) asked in the same units, so the hit test and the
   press can never disagree about where a band or the strip ends:
     - the strip's own controls (menu titles, window buttons) and any live
       scroll bar keep their presses - UI_WINHIT_NONE;
     - a modal, a context menu or an open menu keeps them too - the same gate
       the press path wears;
     - an edge or corner band, corners winning over the strip, answers a
       UI_WINZONE_* for the host's HT code;
     - the strip's draggable field answers UI_WINHIT_CAPTION.
   Everything else is UI_WINHIT_NONE: the point is the client's, and the press
   goes through as it always did. */
#define UI_WINHIT_NONE    (-2)
#define UI_WINHIT_CAPTION (-1)
NG_MAYBE_UNUSED static int ui_win_hit_at(sqlo_app* a, int x, int y) {
    if (!a->winChrome || a->modal.kind != MODAL_NONE || a->ctx.kind != CTX_NONE ||
        a->openMenu >= 0) return UI_WINHIT_NONE;
    if (ui_win_chrome_hit(a, x, y)) return UI_WINHIT_NONE;
    /* the bands are surface pixels (ui_winzone.h); the point and the window
       size are logical units, so both convert here - the same conversion the
       press path and the cursor path make */
    float sc = a->scale > 0.0f ? a->scale : 1.0f;
    int z = ui_win_zone_at((int)(x * sc + 0.5f), (int)(y * sc + 0.5f),
                           (int)(a->w * sc + 0.5f), (int)(a->h * sc + 0.5f));
    ui_vm* st = ui_node(a, "title");
    int onStrip = st && st->visible && y >= st->y && y < st->y + st->ch;
    int corner = (z == UI_WINZONE_NW || z == UI_WINZONE_NE ||
                  z == UI_WINZONE_SW || z == UI_WINZONE_SE);
    if (z >= 0 && (corner || !onStrip) && !ui_win_bar_under(a, x, y)) return z;
    if (onStrip) return UI_WINHIT_CAPTION;
    return UI_WINHIT_NONE;
}

/* The custom-frame road's hit answer - the app-provided hook the window proc's
   WM_NCHITTEST asks for one point of the surface, so the WndProc stays decoupled
   from the UI's geometry (the same contract ui_win_hit_at carries for the narrow
   and system roads, argued there). The custom frame wears no ring: the client IS
   the whole window, so the bands live inside it. In the surface's logical units,
   with the band width handed in (the custom frame's 4 px sizing band, thin by
   the operator's call so the top edge's cursor reads as one resize line and not
   a mix across the title row):
     - a modal, a context menu or an open menu mutes the whole answer, and the
       strip's own controls (menu titles, window buttons) keep their press - the
       same gates ui_win_hit_at wears, so a button is never a dead zone;
     - the four corners answer their UI_WINZONE_* corner, the west/east/south
       edges their edge zone, and the top edge its N zone (the top-edge resize
       the recipe asks for);
     - inside the bands, the strip's draggable field answers UI_WINHIT_CAPTION -
       the strip drags the window, the corners and edges resize it;
     - everything else is UI_WINHIT_NONE: the client's, and the press goes
       through as it always did.
   Unlike ui_win_hit_at the top band is a resize, not the caption: the caption is
   the strip below the top band, so the top edge keeps resizing the way a
   decorated window's does - thinly, the outermost 4 px - while the strip's
   middle still drags. */
NG_MAYBE_UNUSED static int sqlo_win_ui_hit(sqlo_app* a, int x, int y, int band) {
    if (!a->winChrome || a->modal.kind != MODAL_NONE || a->ctx.kind != CTX_NONE ||
        a->openMenu >= 0) return UI_WINHIT_NONE;
    if (ui_win_chrome_hit(a, x, y)) return UI_WINHIT_NONE;
    int west = x < band, east = x >= a->w - band;
    int north = y < band, south = y >= a->h - band;
    if (north) {
        if (west) return UI_WINZONE_NW;
        if (east) return UI_WINZONE_NE;
        return UI_WINZONE_N;
    }
    if (south) {
        if (west) return UI_WINZONE_SW;
        if (east) return UI_WINZONE_SE;
        return UI_WINZONE_S;
    }
    if (west)  return UI_WINZONE_W;
    if (east)  return UI_WINZONE_E;
    ui_vm* st = ui_node(a, "title");
    if (st && st->visible && y >= st->y && y < st->y + st->ch) return UI_WINHIT_CAPTION;
    return UI_WINHIT_NONE;
}

/* The chrome strip's per-frame geometry: one node, two pictures. With the
   window decorated by hand (or the harness's titlebar 1) the strip is the
   title row - icon, menus, window buttons - at UI_TITLEBAR_H; with titlebar 0
   it collapses to the menu bar exactly (NG_MENUBAR_H row, 4/6 padding,
   gap 2, the SQLite hint at the right) and the icon and the window buttons
   hide, so the headless session's menu shots keep their pixels. ui_update_
   labels calls this once a frame, before the view model lays the tree out. */
NG_MAYBE_UNUSED static void ui_title_geom(sqlo_app* a) {
    ui_vm* t = ui_node(a, "title");
    if (!t) return;
    int menus = a->showTitleBar;
    int chrome = menus && a->winChrome;
    /* the strip is the one row the chrome lives in, always: `titlebar 0` wears
       the menu-bar picture, `titlebar 1` (or a hand-decorated window) the
       title picture - neither hides the row, because the menus ride it either
       way */
    t->visible = 1;
    t->h = menus ? UI_TITLEBAR_H : NG_MENUBAR_H;
    t->bg = menus ? th_title_bg : th_panel_top;
    t->padL = menus ? 8 : 4;
    t->padR = 6;
    t->gap = menus ? 4 : 2;
    /* the strip drags the window only when a host is listening, and only takes
       input then: in menu-bar mode a press on the bar's empty space is the
       nothing it always was */
    t->dragsWindow = a->winChrome;
    t->interactive = a->winChrome;
    ui_vm* n = ui_node(a, "title.icon");
    if (n) n->visible = menus;
    n = ui_node(a, "menu.hint");
    if (n) n->visible = !menus;
    n = ui_node(a, "title.min"); if (n) n->visible = chrome;
    n = ui_node(a, "title.max");
    if (n) { n->visible = chrome; n->tip = a->maximized ? "Restore" : "Maximize"; }
    n = ui_node(a, "title.close"); if (n) n->visible = chrome;
}
NG_MAYBE_UNUSED static void ui_open_menu(sqlo_app* a, int menuIdx) {
    /* already open on this menu: it stays open and its ramp keeps running - a
       re-open must not restart the grow (the combobox's open guards the same
       way, and the context menu is rebuilt per click, so neither needs more). */
    if (a->openMenu >= 0 && a->vm.n[a->openMenu].tagIdx == menuIdx) return;
    ui_close_menu(a);
    ui_ctx_close(a);
    if (menuIdx < 0 || menuIdx >= UI_N_MENUS) return;
    char id[64];
    snprintf(id, sizeof(id), "drop.%d", menuIdx);
    int idx = -1;
    for (int i = 0; i < a->vm.count; i++) if (!strcmp(a->vm.n[i].id, id)) { idx = i; break; }
    if (idx < 0) return;
    a->vm.n[idx].visible = 1;
    a->openMenu = idx;
    /* The dropdown grows out of the title's edge from here - the ramp is
       stamped off the app's clock, so the harness' virtual one frames the
       same reveal every run. */
    ng_expand_start(&a->vm.n[idx].anim, a->nowMs);
    ui_anim_reg(UI_ANIM_VM_DROP, a->nowMs, NG_POPUP_EXPAND_MS);
    /* Place it now, not in the frame's ui_place_menu pass: an absolutely placed
       node takes its box from ax/ay at compute time, and ui_place_menu writes
       those after compute - so a dropdown opened between frames would draw at
       its birthplace (0,0), on top of the File title, for exactly one frame
       before the placement pass caught up. The title button's box is settled
       from the last compute, so placing here feeds the next compute the right
       coordinates. */
    ui_place_menu(a);
}
NG_MAYBE_UNUSED static void ui_close_menu(sqlo_app* a) {
    if (a->openMenu >= 0) {
        a->vm.n[a->openMenu].visible = 0;
        a->vm.n[a->openMenu].anim.active = 0;   /* a closed surface never animates */
        ui_anim_stop(UI_ANIM_VM_DROP);          /* and never keeps the loop drawing */
    }
    a->openMenu = -1;
}

/* ==== context menu ==== */
/* Same rows, measured shortcut column and icons as the menu bar - but built at open
   time, since what you get depends on what you right-clicked. Drawn by hand rather
   than as viewmodel nodes: the item count changes with the target and the node arena
   is fixed, so rebuilding a child list per right click would chew through it. The
   measurements are the menu bar's, so the two cannot drift. */
#define CTX_PAD   5
#define CTX_GAP   8                     /* icon to label, as in the dropdowns  */
#define CTX_EDGE 12                     /* label inset from the panel edge     */
#define CTX_COLGAP 16                   /* label column to shortcut column     */
#define CTX_MINW 150

/* Width a menu of these items needs: longest label plus the icon column every label
   starts after, the shortcut column and row padding, measured with the drawing font.
   Menu-bar dropdowns and context menus share this so they cannot drift apart. */
NG_MAYBE_UNUSED static int ui_menu_width(sqlo_app* a, const ui_menuitem* mi, int n, int* keyWout) {
    int labW = 0, keyW = 0;
    for (int i = 0; i < n; i++) {
        const ui_menuitem* it = &mi[i];
        if (!it->label[0]) continue;                    /* separator */
        int lw = (int)ng_text_width(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, it->label, 0);
        /* Every label starts after the icon column, with or without an icon - the
           rows line up (see the dropdown builder); a cut label reads as a name. */
        lw += NG_ICON_SIZE + CTX_GAP;
        if (lw > labW) labW = lw;
        if (it->key[0]) {
            int kw = (int)ng_text_width(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1, it->key, 0);
            if (kw > keyW) keyW = kw;
        }
    }
    if (keyWout) *keyWout = keyW;
    return ng_max(2 * CTX_EDGE + labW + (keyW ? CTX_COLGAP + keyW : 0), CTX_MINW);
}

/* The two destinations a scripted statement answers to, one level down from the
   row that names the statement: a new query window - the door ui_script_table_as
   already is - or the clipboard with the same bytes. Static storage: the paint
   path allocates nothing. The child rows carry the acts, so a click on one
   dispatches exactly what the flat row it replaced dispatched, plus its door. */
static const ui_menuitem ui_sub_script_sel[] = {
    {"To New Tab", ACT_SCRIPT_SEL, "", SPR_SCRIPT, NULL, NULL, 0},
    {"To Clipboard", ACT_SCRIPT_SEL_CLIP, "", SPR_COPY, NULL, NULL, 0}
};
static const ui_menuitem ui_sub_script_ins[] = {
    {"To New Tab", ACT_SCRIPT_INS, "", SPR_SCRIPT, NULL, NULL, 0},
    {"To Clipboard", ACT_SCRIPT_INS_CLIP, "", SPR_COPY, NULL, NULL, 0}
};
static const ui_menuitem ui_sub_script_upd[] = {
    {"To New Tab", ACT_SCRIPT_UPD, "", SPR_SCRIPT, NULL, NULL, 0},
    {"To Clipboard", ACT_SCRIPT_UPD_CLIP, "", SPR_COPY, NULL, NULL, 0}
};
static const ui_menuitem ui_sub_script_del[] = {
    {"To New Tab", ACT_SCRIPT_DEL, "", SPR_SCRIPT, NULL, NULL, 0},
    {"To Clipboard", ACT_SCRIPT_DEL_CLIP, "", SPR_COPY, NULL, NULL, 0}
};
/* The two doors for the ALTER row. One pair serves both object kinds - the row
   the menu was opened on says table or view, and the builder answers for the
   kind: a table's ALTER is a shape over its current columns (the server stores
   no table definition to fetch), a view's is the definition fetched and
   rewritten ALTER over its head. */
static const ui_menuitem ui_sub_script_alt[] = {
    {"To New Tab", ACT_SCRIPT_ALT_TAB, "", SPR_SCRIPT, NULL, NULL, 0},
    {"To Clipboard", ACT_SCRIPT_ALT_CLIP, "", SPR_COPY, NULL, NULL, 0}
};
/* The two doors for the CREATE row, tables only: the table's own CREATE TABLE -
   the exact target and columns the row was opened on, sizes and nullability
   included - where the folder's Create Table item is the shape with nothing
   named. The row sits beside the ALTER row and answers the same two doors. */
static const ui_menuitem ui_sub_script_create[] = {
    {"To New Tab", ACT_SCRIPT_CREATE_TAB, "", SPR_SCRIPT, NULL, NULL, 0},
    {"To Clipboard", ACT_SCRIPT_CREATE_CLIP, "", SPR_COPY, NULL, NULL, 0}
};
/* The same two doors for Programmability's four items. The acts name the object
   and the door; the row the menu was opened on says what the text is - a folder
   answers a fresh skeleton, an object its definition - so the child rows stay
   two words apiece and the dispatch stays one table. */
static const ui_menuitem ui_sub_new_proc[] = {
    {"To New Tab", ACT_NEW_PROC_TAB, "", SPR_SCRIPT, NULL, NULL, 0},
    {"To Clipboard", ACT_NEW_PROC_CLIP, "", SPR_COPY, NULL, NULL, 0}
};
static const ui_menuitem ui_sub_mod_proc[] = {
    {"To New Tab", ACT_MOD_PROC_TAB, "", SPR_SCRIPT, NULL, NULL, 0},
    {"To Clipboard", ACT_MOD_PROC_CLIP, "", SPR_COPY, NULL, NULL, 0}
};
static const ui_menuitem ui_sub_new_func[] = {
    {"To New Tab", ACT_NEW_FUNC_TAB, "", SPR_SCRIPT, NULL, NULL, 0},
    {"To Clipboard", ACT_NEW_FUNC_CLIP, "", SPR_COPY, NULL, NULL, 0}
};
static const ui_menuitem ui_sub_mod_func[] = {
    {"To New Tab", ACT_MOD_FUNC_TAB, "", SPR_SCRIPT, NULL, NULL, 0},
    {"To Clipboard", ACT_MOD_FUNC_CLIP, "", SPR_COPY, NULL, NULL, 0}
};

NG_MAYBE_UNUSED static int ui_ctx_build(sqlo_app* a, int kind, int idx, ui_menuitem* out) {
    int n = 0;
/* the parameters are underscored: bare names like `act` or `key` would be
   substituted into out[n].act / out[n].key and produce out[n].ACT_COPY */
#define CTX_ADD(_l, _a, _k, _ic) if (n < UI_CTX_MAX) { \
    out[n].label = (_l); out[n].act = (_a); out[n].key = (_k); out[n].icon = (_ic); out[n].data = NULL; \
    out[n].sub = NULL; out[n].nsub = 0; n++; }
#define CTX_SEP() if (n < UI_CTX_MAX) { \
    out[n].label = ""; out[n].act = ACT_NONE; out[n].key = ""; out[n].icon = -1; out[n].data = NULL; \
    out[n].sub = NULL; out[n].nsub = 0; n++; }
/* A row that opens a submenu instead of acting: the children ride with it,
   and the bound is the widget's own - UI_CTX_MAX rows at every level. */
#define CTX_SUB(_l, _ic, _subs) if (n < UI_CTX_MAX) { \
    int _ns = (int)(sizeof(_subs) / sizeof((_subs)[0])); \
    if (_ns > UI_CTX_MAX) _ns = UI_CTX_MAX; \
    out[n].label = (_l); out[n].act = ACT_NONE; out[n].key = ""; out[n].icon = (_ic); \
    out[n].data = NULL; out[n].sub = (_subs); out[n].nsub = _ns; n++; }
    switch (kind) {
        case CTX_TREE: {
            dat_obj* o = (idx >= 0 && idx < a->nRow) ? a->row[idx] : NULL;
            if (!o) break;
            /* A connection that is saved and shut. Its menu is short because there is
               nothing of it to look at until it is open: two items, one to open it and
               one to stop remembering it. The second is the only way to empty the list:
               the Connect dialog carries no such control. */
            if (o->kind == OK_OFFCONN) {
                CTX_ADD("Connect", ACT_OFF_CONNECT, "", SPR_CONNECT)
                /* No icon: this item does not act on the connection, it deletes the
                   memory of it, and there is no picture for that. */
                CTX_ADD("Forget this connection", ACT_OFF_FORGET, "", -1)
                break;
            }
            if (o->kind == OK_TABLE || o->kind == OK_VIEW) {
                /* The four statements, the ALTER and - over a table only - the
                   CREATE, each a row that opens its two destinations to the
                   right: a new query window or the clipboard, the bytes from
                   the generators (dat_db_sql_script_as for the statements,
                   dat_db_sql_alter_table and the view's own fetched definition
                   for the ALTER row, dat_db_sql_create for the CREATE row).
                   The row's eye button still answers
                   SELECT TOP 1000 on its own, and the menu offers nothing the
                   button does not. */
                CTX_SUB("Script Select...", SPR_SCRIPT, ui_sub_script_sel)
                CTX_SUB("Script Insert...", SPR_SCRIPT, ui_sub_script_ins)
                CTX_SUB("Script Update...", SPR_SCRIPT, ui_sub_script_upd)
                CTX_SUB("Script Delete...", SPR_SCRIPT, ui_sub_script_del)
                /* The ALTER door: a table keeps no definition text on the server,
                   so its row scripts a shape over the table's current columns;
                   a view's row scripts the definition the server carries, ALTER
                   over its head. */
                CTX_SUB(o->kind == OK_TABLE ? "Script Alter Table..." : "Script Alter View...",
                        SPR_SCRIPT, ui_sub_script_alt)
                /* The CREATE door beside it, tables only: the table's own CREATE
                   TABLE, the exact object the row was opened on. */
                if (o->kind == OK_TABLE)
                    CTX_SUB("Script Create Table...", SPR_SCRIPT, ui_sub_script_create)
                CTX_SEP()
            }
            /* The folder's own menu. A table node knows its columns, so the items above
               can write a statement about it; a folder knows nothing to write about, and
               so offers the shape of the statement with every name left blank. */
            if (o->kind == OK_TABLES) {
                CTX_ADD("Create Table", ACT_TMPL_CREATE, "", SPR_SCRIPT)
                CTX_ADD("Update Rows", ACT_TMPL_UPDATE, "", SPR_SCRIPT)
                CTX_ADD("Drop Table", ACT_TMPL_DROP, "", SPR_SCRIPT)
                CTX_SEP()
            }
            /* Programmability: the folder offers a fresh CREATE shape, the object
               its own definition asked of the server - each row opens the same two
               destinations the table statements answer to. Only a SQL Server
               connection grows these folders (SQLite's Programmability node stays
               empty), so the menu answers what the tree can actually hold. */
            if (o->kind == OK_PROCS)
                CTX_SUB("New stored procedure", SPR_PROCEDURE, ui_sub_new_proc)
            if (o->kind == OK_PROC)
                CTX_SUB("Modify stored procedure", SPR_PROCEDURE, ui_sub_mod_proc)
            if (o->kind == OK_FUNCS)
                CTX_SUB("New user defined function", SPR_FUNCTION, ui_sub_new_func)
            if (o->kind == OK_FUNC)
                CTX_SUB("Modify user defined function", SPR_FUNCTION, ui_sub_mod_func)
            CTX_ADD("New Query", ACT_NEW_QUERY, "Ctrl+N", SPR_NEWQUERY)
            CTX_ADD("Refresh", ACT_REFRESH, "", SPR_REFRESH)
            /* The server node of a TSQL connection: the catalogue hides the system
               databases until this says otherwise, and the label says which way the
               next press goes. Not offered on a file connection - there is nothing
               there the server marked as a system database, and the rule the rest of
               this menu follows is to not offer a control with no job. */
            if (o->kind == OK_SERVER && o->owner >= 0 && o->owner < a->nLive &&
                a->live[o->owner].db.kind == DB_TSQL) {
                CTX_SEP()
                CTX_ADD(a->live[o->owner].db.showSysDbs ? "Hide system databases"
                                                        : "Show system databases",
                        ACT_SHOW_SYSDBS, "", -1)
            }
            break;
        }
        case CTX_GRID_CELL:
            CTX_ADD("Copy", ACT_COPY_CELL, "Ctrl+C", SPR_COPY)
            CTX_ADD("Copy Row", ACT_COPY_ROW, "", SPR_COPY)
            break;
        case CTX_GRID_HDR:
            CTX_ADD("Sort Ascending", ACT_SORT_ASC, "", SPR_SORT_ASC)
            CTX_ADD("Sort Descending", ACT_SORT_DESC, "", SPR_SORT_DESC)
            CTX_SEP()
            CTX_ADD("Copy Column Name", ACT_COPY_COLNAME, "", SPR_COPY)
            break;
        case CTX_TAB:
            CTX_ADD("New Query", ACT_NEW_QUERY, "Ctrl+N", SPR_NEWQUERY)
            CTX_ADD("Open...", ACT_OPEN, "Ctrl+O", SPR_OPEN)
            CTX_SEP()
            CTX_ADD("Close", ACT_CLOSE_TAB, "Ctrl+W", SPR_CLOSE_X)
            CTX_ADD("Close Other Tabs", ACT_CLOSE_OTHER, "", SPR_CLOSE_X)
            CTX_ADD("Close All", ACT_CLOSE_ALL, "", SPR_CLOSE_X)
            CTX_ADD("Close All Tabs to the Right", ACT_CLOSE_RIGHT, "", SPR_CLOSE_X)
            break;
        case CTX_EDITOR:
            CTX_ADD("Cut", ACT_CUT, "Ctrl+X", SPR_CUT)
            CTX_ADD("Copy", ACT_COPY, "Ctrl+C", SPR_COPY)
            CTX_ADD("Paste", ACT_PASTE, "Ctrl+V", SPR_PASTE)
            CTX_SEP()
            CTX_ADD("Select All", ACT_SELECT_ALL, "Ctrl+A", SPR_SELECTALL)
            CTX_ADD("Execute", ACT_EXECUTE, "Ctrl+R", SPR_EXECUTE)
            CTX_ADD("Toggle Comment", ACT_COMMENT, "Ctrl+K", SPR_COMMENT)
            break;
        default: break;
    }
#undef CTX_ADD
#undef CTX_SEP
#undef CTX_SUB
    return n;
}

/* the shortcut column takes exactly what the longest shortcut needs, so long
   labels keep the rest of the row instead of being cut short - same rule the
   menu-bar dropdowns use, computed here in pixels rather than percentages */
NG_MAYBE_UNUSED static void ui_ctx_measure(sqlo_app* a) {
    int rows = 0, seps = 0;
    for (int i = 0; i < a->ctx.n; i++) {
        if (!a->ctx.it[i].label[0]) seps++;
        else rows++;
    }
    a->ctx.keyW = 0;
    a->ctx.w = ui_menu_width(a, a->ctx.it, a->ctx.n, &a->ctx.keyW);
    a->ctx.h = rows * NG_MENU_ITEM_H + seps * (CTX_PAD + 1) + 2 * CTX_PAD;
}

/* which row of the menu is at this y; -1 for a separator or outside */
NG_MAYBE_UNUSED static int ui_ctx_row_at(sqlo_app* a, int my) {
    int y = a->ctx.y + CTX_PAD;
    for (int i = 0; i < a->ctx.n; i++) {
        const ui_menuitem* it = &a->ctx.it[i];
        int hh = it->label[0] ? NG_MENU_ITEM_H : (CTX_PAD + 1);
        if (my >= y && my < y + hh) return it->label[0] ? i : -1;
        y += hh;
    }
    return -1;
}
NG_MAYBE_UNUSED static int ui_ctx_contains(sqlo_app* a, int x, int y) {
    return a->ctx.kind != CTX_NONE && x >= a->ctx.x && x < a->ctx.x + a->ctx.w &&
           y >= a->ctx.y && y < a->ctx.y + a->ctx.h;
}
/* the y row i starts at, walking the heights the draw loop walks */
NG_MAYBE_UNUSED static int ui_ctx_row_top(sqlo_app* a, int i) {
    int y = a->ctx.y + CTX_PAD;
    for (int k = 0; k < i && k < a->ctx.n; k++)
        y += a->ctx.it[k].label[0] ? NG_MENU_ITEM_H : (CTX_PAD + 1);
    return y;
}
/* the child panel's rect, the submenu's own hit test - the same shape as the
   parent's contains/row_at pair, over the rectangle ui_ctx_sub_open placed */
NG_MAYBE_UNUSED static int ui_ctx_sub_contains(sqlo_app* a, int x, int y) {
    return a->ctx.subOf >= 0 && x >= a->ctx.subX && x < a->ctx.subX + a->ctx.subW &&
           y >= a->ctx.subY && y < a->ctx.subY + a->ctx.subH;
}
/* which child row is at this y; -1 for a separator or outside the rows */
NG_MAYBE_UNUSED static int ui_ctx_sub_row_at(sqlo_app* a, int y) {
    const ui_menuitem* sub = a->ctx.it[a->ctx.subOf].sub;
    int ns = ng_min(a->ctx.it[a->ctx.subOf].nsub, UI_CTX_MAX);
    int yy = a->ctx.subY + CTX_PAD;
    for (int i = 0; i < ns; i++) {
        int hh = sub[i].label[0] ? NG_MENU_ITEM_H : (CTX_PAD + 1);
        if (y >= yy && y < yy + hh) return sub[i].label[0] ? i : -1;
        yy += hh;
    }
    return -1;
}
/* measure and place the child panel of the row that just opened: the width the
   parent menu is measured with (so a child row cannot read differently from a
   parent row), hung off the parent's right edge, level with the row's top -
   and turned back to the parent's left side at the window edge, the same turn
   the parent menu takes at its own. Clamped inside the window both ways. */
NG_MAYBE_UNUSED static void ui_ctx_sub_open(sqlo_app* a, int row) {
    ui_ctxmenu* c = &a->ctx;
    const ui_menuitem* sub = c->it[row].sub;
    int ns = ng_min(c->it[row].nsub, UI_CTX_MAX);   /* the bound is per level */
    if (!sub || ns <= 0) { c->subOf = -1; return; }
    int rows = 0, seps = 0;
    for (int i = 0; i < ns; i++) { if (!sub[i].label[0]) seps++; else rows++; }
    c->subKeyW = 0;
    c->subW = ui_menu_width(a, sub, ns, &c->subKeyW);
    c->subH = rows * NG_MENU_ITEM_H + seps * (CTX_PAD + 1) + 2 * CTX_PAD;
    int sx = c->x + c->w;
    if (sx + c->subW + 2 > a->w) sx = c->x - c->subW;   /* over the edge: flip left */
    c->subX = ng_clamp(sx, 2, ng_max(a->w - c->subW - 2, 2));
    c->subY = ng_clamp(ui_ctx_row_top(a, row), 2, ng_max(a->h - c->subH - 2, 2));
    c->subOf = row;
    /* The child panel grows out of its parent row's top edge - the
       same ramp, stamped here and only here: a row the pointer stays on does
       not restart it (the caller only opens what is not open). */
    ng_expand_start(&c->subAnim, a->nowMs);
    ui_anim_reg(UI_ANIM_CTX_SUB, a->nowMs, NG_POPUP_EXPAND_MS);
}
/* the submenu's open state, read off the pointer: a row with children opens
   its panel when the pointer lands on it, the panel stays open while the
   pointer reads it, and anything else - another row, out of the menu, gone -
   closes it. One row is expanded at a time; the state is fixed-size and the
   frame loop, not the allocator, decides what is open. */
NG_MAYBE_UNUSED static void ui_ctx_sub_update(sqlo_app* a) {
    ui_ctxmenu* c = &a->ctx;
    if (c->kind == CTX_NONE) { c->subOf = -1; return; }
    int hov = ui_ctx_contains(a, a->mx, a->my) ? ui_ctx_row_at(a, a->my) : -1;
    if (hov >= 0 && c->it[hov].nsub > 0 && c->it[hov].sub) {
        if (c->subOf != hov) ui_ctx_sub_open(a, hov);
        return;
    }
    if (hov < 0 && ui_ctx_sub_contains(a, a->mx, a->my)) return;  /* reading the panel */
    c->subOf = -1;
}
NG_MAYBE_UNUSED static void ui_ctx_close(sqlo_app* a) {
    a->ctx.kind = CTX_NONE; a->ctx.n = 0; a->ctx.subOf = -1;
    a->ctx.hovSeen = -1; a->ctx.shovSeen = -1;
    a->ctx.anim.active = 0; a->ctx.subAnim.active = 0;
    ui_anim_stop(UI_ANIM_CTX); ui_anim_stop(UI_ANIM_CTX_SUB);
}
NG_MAYBE_UNUSED static void ui_ctx_open(sqlo_app* a, int kind, int idx, int x, int y) {
    int n = ui_ctx_build(a, kind, idx, a->ctx.it);
    if (!n) { ui_ctx_close(a); return; }
    a->ctx.kind = kind; a->ctx.idx = idx; a->ctx.n = n;
    a->ctx.subOf = -1;      /* a fresh menu: no row is expanded yet */
    a->ctx.hovSeen = -1; a->ctx.shovSeen = -1;   /* nothing lit until a move says so */
    /* The menu grows out of the click point it was opened at, and the
       fresh menu has no child ramp of its own yet. */
    ng_expand_start(&a->ctx.anim, a->nowMs);
    ui_anim_reg(UI_ANIM_CTX, a->nowMs, NG_POPUP_EXPAND_MS);
    a->ctx.subAnim.active = 0;
    ui_anim_stop(UI_ANIM_CTX_SUB);   /* the fresh menu's child ramp never ran */
    ui_ctx_measure(a);
    /* the pointer lands just inside the first row, and the menu turns back at the
       window edge rather than being cut off by it */
    a->ctx.x = ng_clamp(x + 1, 2, ng_max(a->w - a->ctx.w - 2, 2));
    a->ctx.y = ng_clamp(y + 1, 2, ng_max(a->h - a->ctx.h - 2, 2));
    ui_close_menu(a);
}

/* --------------------------------------------------- the database dropdown --- */
/* Picking a database is a USE, run as its own batch through the same executor a
   script goes through - so the engine's own answer decides (a server that refuses
   the switch says so in the messages), and the USE sync moves
   dat_db.curDb, which the toolbar label reads. The label itself is untouched
   pixels: the dropdown opens from a click on it, and nothing about the toolbar
   changes until an answer arrives. */
NG_MAYBE_UNUSED static void ui_db_use(sqlo_app* a, const char* name) {
    if (!a || !name || !name[0]) return;
    if (!ui_db(a).connected) {
        a->bottomTab = 1;
        ui_msg_add(a, "Not connected. Use Connection > Connect.", 1);
        ui_status(a, "Not connected");
        return;
    }
    /* USE [name], the closing bracket doubled so a name holding one still names
       the one database - the spelling the reader understands, and the
       one dat_db_use_sql builds for the connect-time guarantee too, so the batch
       a switch carries cannot drift between the two doors. */
    char sql[NG_NAME_MAX + 16];
    dat_db_use_sql(name, sql, (int)sizeof sql);
    if (!sql[0]) {
        ui_msg_add(a, "The database name is too long to switch to.", 1);
        return;
    }

    /* static, like ui_execute's: a dat_setlist is too big for a frame that also
       calls into the engine, and one execution at a time is what a console is */
    static dat_setlist sets;
    dat_sets_clear(&sets);
    int n = dat_db_exec(&ui_db(a), sql, &sets);
    if (n < 0) n = 0;
    int failed = 0;
    for (int i = 0; i < n; i++) {
        if (sets.r[i].isError) {
            ui_msg_add(a, sets.r[i].msg[0] ? sets.r[i].msg : "Query error.", 1);
            failed = 1;
        } else if (sets.r[i].isResult) {
            /* a USE answers with no rows; anything else here is the engine being
               asked about more than switched - said, not hidden */
            char m[NG_MSG_MAX];
            snprintf(m, sizeof(m), "(%d row%s returned)", sets.r[i].nrows,
                     sets.r[i].nrows == 1 ? "" : "s");
            ui_msg_add(a, m, 0);
        } else {
            ui_msg_add(a, sets.r[i].msg[0] ? sets.r[i].msg : "Command completed successfully.", 2);
        }
    }
    if (n == 0) ui_msg_add(a, "The command completed successfully.", 2);
    if (!failed) {
        char st[NG_LABEL_MAX];
        snprintf(st, sizeof(st), "Switched to database %s", name);
        ui_status(a, "%s", st);
    }
    dat_sets_clear(&sets);
}

/* ---- the toolbar's database combobox --------------------------
   The combobox beside the status label shows the database the tab in front is
   working in and picking one switches it: USE [name] runs as its own batch
   (ui_db_use), the tab remembers the database it ended
   on (ui_tab.db), and the explorer highlights and opens the database's node. */

/* The one app the toolbar combobox belongs to. ui_combo carries no user
   pointer, and the pick callback needs the app to switch its database; this
   process holds one app (the harness' A, the desktop's), and ui_tooldb_sync
   re-stamps it every frame. */
static sqlo_app* s_toolDbApp;

/* The database the toolbar shows for the tab in front: the tab's own last USE,
   else the connection's curDb (the two agree whenever a USE ran; the tab's
   answer is the one that survives a second tab switching under it). */
NG_MAYBE_UNUSED static const char* ui_curdb(sqlo_app* a) {
    ui_tab* t = ui_cur(a);
    if (t && t->db[0]) return t->db;
    return ui_db(a).curDb;
}

/* Point the explorer at one database of a connection: select its row and open
   it down to its Tables node - the movement a click on the row would make,
   without the click. Returns 1 when the node was found and shown. */
NG_MAYBE_UNUSED static int ui_tree_show_db(sqlo_app* a, int slot, const char* name) {
    if (slot < 0 || slot >= a->nLive || !a->live[slot].root || !name || !name[0]) return 0;
    dat_obj* dbn = NULL;
    for (int i = 0; i < a->live[slot].root->nchild; i++) {
        dat_obj* o = a->live[slot].root->child[i];
        if (o->kind == OK_DATABASE && o->name[0] && !strcmp(o->name, name)) { dbn = o; break; }
    }
    if (!dbn) return 0;
    /* open it the way ui_tree_toggle would: the database's folders arrive with
       its first expand; Tables opens with it, the rest stay shut */
    if (!dbn->expanded) {
        dbn->expanded = 1;
        dat_db* db = &a->live[slot].db;
        if (db->kind == DB_TSQL) {
            if (!dbn->loaded) { dat_db_expand(db, dbn); dbn->loaded = 1; }
            for (int i = 0; i < dbn->nchild; i++) {
                dat_obj* c = dbn->child[i];
                if (c->kind == OK_TABLES) { c->expanded = 1; }
                if (!c->loaded) { dat_db_expand(db, c); c->loaded = 1; }
            }
        }
    }
    a->treeDirty = 1;
    ui_tree_flatten(a);
    for (int i = 0; i < a->nRow; i++) if (a->row[i] == dbn) {
        ui_tree_mark(a, i);
        ui_vm* n = ui_node(a, "explorer");
        if (n) {
            /* scroll the row into view: the tree draws row i at y + 2 + i*rh -
               treeScroll, so this keeps that offset inside the panel */
            int top = 2 + i * NG_TREE_ROW_H;
            if (top < a->treeScroll)
                a->treeScroll = top;
            else if (top + NG_TREE_ROW_H > a->treeScroll + (int)n->ch)
                a->treeScroll = top + NG_TREE_ROW_H - (int)n->ch;
            if (a->treeScroll < 0) a->treeScroll = 0;
        }
        return 1;
    }
    return 0;
}

/* The Tables node opens with the connection, whatever kind of connection it is:
   the table list is the thing one goes to a database for - the same reading
   ui_tree_toggle gives a hand's click on a database row - and a connection that
   worked leaves the explorer already showing it instead of a shut node the
   reader has to open first. SQLite's folders hang straight off the connection
   node; SQL Server's hang off the database node the session landed in, and the
   name the server answered with is the one that finds it. The expand asks the
   engine for the table list exactly once - the loaded flag does that - the same
   ask a click would make, so no extra round trip is spent.

   Offline roots are not connections: a saved-and-shut record has no session to
   ask and no tree of its own until it opens, so there is no Tables node here to
   open. It gets this treatment the moment ui_off_open connects it, through the
   same landing below - and a connection made through the dialog's already-open
   branch keeps the tree exactly as the reader left it: nothing is established
   there, so nothing is moved. */
NG_MAYBE_UNUSED static void ui_conn_tables_open(sqlo_app* a, int slot, const char* dbname) {
    if (slot < 0 || slot >= a->nLive || !a->live[slot].root) return;
    dat_db* db = &a->live[slot].db;
    dat_obj* root = a->live[slot].root;
    if (db->kind == DB_SQLITE) {
        /* one connection node, folders straight off it: the Tables folder is
           the one that opens */
        for (int i = 0; i < root->nchild; i++) {
            dat_obj* o = root->child[i];
            if (o->kind != OK_TABLES) continue;
            if (!o->loaded) { dat_db_expand(db, o); o->loaded = 1; }
            o->expanded = 1;
        }
        a->treeDirty = 1;
        ui_tree_flatten(a);
        return;
    }
    if (db->kind != DB_TSQL) return;
    /* the database the session is in: the name the server gave when it could be
       asked, else the name the form asked for. A session that answers neither
       has no database to open to, and nothing here says otherwise. */
    const char* want = db->curDb[0] ? db->curDb : (dbname && dbname[0] ? dbname : NULL);
    if (!want) return;
    for (int i = 0; i < root->nchild; i++) {
        dat_obj* d = root->child[i];
        if (d->kind != OK_DATABASE || !d->name[0] || strcmp(d->name, want)) continue;
        if (!d->expanded) {
            d->expanded = 1;
            if (!d->loaded) { dat_db_expand(db, d); d->loaded = 1; }
        }
        for (int k = 0; k < d->nchild; k++) {
            dat_obj* c = d->child[k];
            if (c->kind != OK_TABLES) continue;
            /* the folders arrive with the database's first expand; the one ask
               above already filled Tables, and this only opens it */
            if (!c->loaded) { dat_db_expand(db, c); c->loaded = 1; }
            c->expanded = 1;
        }
        a->treeDirty = 1;
        ui_tree_flatten(a);
        return;
    }
}

/* Switch the tab in front to a database: the USE runs as its own batch
   (messages and status included); when the connection says it
   switched, the tab remembers it and the explorer follows. A refused USE leaves
   the old database standing, and nothing moves. */
NG_MAYBE_UNUSED static void ui_tooldb_use(sqlo_app* a, const char* name) {
    if (!a || !name || !name[0]) return;
    ui_db_use(a, name);
    if (strcmp(ui_db(a).curDb, name)) return;   /* refused: the old name stands */
    ui_tab* t = ui_cur(a);
    if (t) snprintf(t->db, sizeof t->db, "%s", name);
    ui_tree_show_db(a, a->curLive, name);
}

static void ui_tooldb_select(ui_combo* c, int index) {
    sqlo_app* a = s_toolDbApp;
    if (!a || index < 0 || index >= c->n) return;
    ui_tooldb_use(a, c->item[index]);
}

/* One name into the toolbar box's pool: the pool holds the strings and the item
   list points into it, and the cap is the pool's own. Every name the box shows
   goes in through here - the catalog's databases, the database a USE has said,
   the name a shut connection remembers - so the three answers cannot disagree
   about how a name is stored. */
NG_MAYBE_UNUSED static void ui_tooldb_add(sqlo_app* a, const char* name) {
    if (a->toolDbN >= UI_COMBO_MAX) return;
    snprintf(a->toolDbPool[a->toolDbN], NG_NAME_MAX, "%s", name);
    a->toolDbItem[a->toolDbN] = a->toolDbPool[a->toolDbN];
    a->toolDbN++;
}

/* Rebuild the list from the explorer's catalog and put the box on the current
   database. Runs every frame (ui_update_labels): the catalog changes with the
   connection, and the current database with the tab in front. */
NG_MAYBE_UNUSED static void ui_tooldb_sync(sqlo_app* a) {
    s_toolDbApp = a;
    ui_combo* c = &a->toolDb;
    a->toolDbN = 0;
    dat_obj* root = ui_root(a);
    if (root) {
        for (int i = 0; i < root->nchild && a->toolDbN < UI_COMBO_MAX; i++) {
            dat_obj* o = root->child[i];
            if (o->kind != OK_DATABASE || !o->name[0]) continue;
            ui_tooldb_add(a, o->name);
        }
    }
    const char* cur = ui_curdb(a);
    /* A catalog that lists no databases still answers the box: the database a
       USE has said. */
    if (!a->toolDbN && cur && cur[0] && ui_db(a).connected) ui_tooldb_add(a, cur);
    ui_combo_set_items(c, a->toolDbItem, a->toolDbN);
    c->sel = -1;
    for (int i = 0; i < a->toolDbN; i++)
        if (!strcmp(a->toolDbItem[i], cur)) { c->sel = i; break; }
    ui_field_set(&c->fld, cur ? cur : "");
}

/* The mirror of ui_tooldb_sync for the frames the connection is down: the box
   says what the tab remembers and nothing else. A SQL Server tab's remembered
   database is the box's answer - the name a reconnect will ask for - and a file's
   has no database to name, so the box is empty. Like the sync above it runs every
   frame (ui_update_labels), and unlike the sync it reads the tab's memory rather
   than the live catalog: there is no live catalog to read. */
NG_MAYBE_UNUSED static void ui_tooldb_offline(sqlo_app* a) {
    s_toolDbApp = a;
    ui_combo* c = &a->toolDb;
    a->toolDbN = 0;
    const char* memo = "";
    ui_tab* t = ui_cur(a);
    if (t && t->hasMemo && t->memo.kind == DB_TSQL) memo = t->memo.database;
    if (memo[0]) ui_tooldb_add(a, memo);
    ui_combo_set_items(c, a->toolDbItem, a->toolDbN);
    c->sel = memo[0] ? 0 : -1;
    ui_field_set(&c->fld, memo[0] ? memo : "");
}

/* The box in the toolbar node; the list is the overlay's (ui_draw below). */
NG_MAYBE_UNUSED static void ui_draw_toolcombo(ui_vm* self, void* appv) {
    sqlo_app* a = (sqlo_app*)appv;
    ui_combo* c = &a->toolDb;
    int bh = NG_TOOLBAR_H - 12;
    int by = self->y + (self->ch - bh) / 2;
    ui_combo_layout(a->txt, a->spr, c, self->x, by, self->cw, bh);
    ui_combo_paint_box(a->gpu, a->txt, a->spr, c, 0);
}

/* The open list, drawn after the whole view model so it hangs over the editor
   the way the context menu does. */
NG_MAYBE_UNUSED static void ui_draw_tooldb_list(sqlo_app* a) {
    if (!a->toolDb.open) return;
    ui_combo_paint_list(a->gpu, a->txt, &a->toolDb);
}

/* The Connect dialog's own Database list, for the same reason as the toolbar's:
   the dialog's Connect/Cancel buttons are children of the modal node, and paint
   after the node's onDraw, so a list drawn with the box (inside the node,
   ui_draw_modal) would hang under them. The box draws in the dialog's node; the
   open list draws here, after the whole view model - above the buttons, which is
   the order the hit test and the keys already give the list (ui_combo_press
   routes list presses first, ui_modal_key lets Esc and Enter answer the list
   before the form). Guarded twice over: only while the connect dialog is up, and
   only while its list is open - a closed dialog never draws its list. */
NG_MAYBE_UNUSED static void ui_draw_modaldb_list(sqlo_app* a) {
    if (a->modal.kind != MODAL_CONNECT || !a->modal.dbc.open) return;
    /* The list is its own popup surface with its own expand ramp, and it can
       only be opened while the dialog has landed (the box it hangs from is
       the dialog's, and the dialog's grow is a 300 ms tail) - so it draws at
       its final geometry and does not inherit the dialog's scale. */
    ui_combo_paint_list(a->gpu, a->txt, &a->modal.dbc);
}

/* One click on the box: it toggles, a row picks (the press handler routes picks
   through ui_combo_press while the list is open, which lands here through the
   select callback). No connection, no list - the status says why. The node's
   tag is the combobox itself (the press handler's a->combo reads it), so the
   app comes from the one the frame stamped: ui_tooldb_sync re-stamps it every
   frame, and a click before the first frame has nothing to click for. */
NG_MAYBE_UNUSED static void ui_click_tooldb(ui_vm* self, int mx, int my, int press) {
    (void)self; (void)mx; (void)my; (void)press;   /* onClick only ever fires on release */
    sqlo_app* a = s_toolDbApp;
    if (!a) return;
    if (!ui_db(a).connected) {
        ui_status(a, "Not connected - the database list comes from the connection");
        return;
    }
    ui_combo_click(&a->toolDb, mx, my);
}

/* decide what a right click landed on and open that menu */
NG_MAYBE_UNUSED static void ui_ctx_target(sqlo_app* a, int x, int y) {
    int hit = ui_vm_hit(&a->vm, x, y);
    if (hit < 0) { ui_ctx_close(a); return; }
    /* the hit is whatever leaf is deepest - a grid cell's text node, a label
       inside a panel. Walk up to the surface that owns the area, because that is
       the thing the menu has to describe. */
    while (hit >= 0) {
        int k = a->vm.n[hit].tagKind;
        if (k == TAGK_TREE || k == TAGK_GRID || k == TAGK_EDITOR || k == TAGK_TABS ||
            k == TAGK_SETTABS) break;
        hit = a->vm.n[hit].parent;      /* the root's parent is -1 (see ui_vm_init) */
    }
    if (hit < 0) { ui_ctx_close(a); return; }
    ui_vm* n = &a->vm.n[hit];
    switch (n->tagKind) {
        case TAGK_TREE: {
            int row = ui_tree_row_at(a, y);
            if (row >= 0) ui_tree_mark(a, row);              /* the menu acts on what you clicked */
            ui_ctx_open(a, CTX_TREE, row, x, y);
            break;
        }
        case TAGK_SETTABS:
            ui_ctx_close(a);          /* the row scrolls; it has nothing to say about a selection */
            break;
        case TAGK_TABS: {
            int close = 0, ti = ui_tab_hit(a, x, &close);
            if (ti >= 0) { ui_tab_select(a, ti); ui_ctx_open(a, CTX_TAB, ti, x, y); }
            else ui_ctx_close(a);
            break;
        }
        case TAGK_GRID: {
            int row = -1, col = -1;
            ui_grid_locate(a, x, y, &row, &col);
            if (row < 0 && col > 0) { a->selCol = col; ui_ctx_open(a, CTX_GRID_HDR, col, x, y); }
            else if (row >= 0) { a->selRow = row; a->selCol = col; ui_ctx_open(a, CTX_GRID_CELL, col, x, y); }
            else ui_ctx_close(a);
            break;
        }
        case TAGK_EDITOR:
            a->focus = UI_FOCUS_EDITOR;
            ui_ctx_open(a, CTX_EDITOR, -1, x, y);
            break;
        default: ui_ctx_close(a); break;
    }
}

/* one panel's rows: the hover band, the icon, the label, the shortcut column
   and - on a row that carries children - the arrow that says so. The parent
   panel and the submenu panel draw through this one loop, so a child row can
   never read differently from a parent row; the measurements arrive as
   arguments because the two panels measure themselves separately. */
NG_MAYBE_UNUSED static void ui_ctx_rows(ng_gpu* g, sqlo_app* a, int x, int y0, int w,
                                        const ui_menuitem* it, int n, int colKeyW, int hov) {
    int lh = ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE);
    int y = y0 + CTX_PAD;
    for (int i = 0; i < n; i++) {
        if (!it[i].label[0]) {
            ng_gpu_rect(g, x + 6, y + CTX_PAD / 2, w - 12, 1, th_gridline);
            y += CTX_PAD + 1;
            continue;
        }
        /* a row that opens a submenu is an offer, not a command: bright like
           the rows that act, with the arrow instead of a shortcut */
        int act = (it[i].act != ACT_NONE) || it[i].nsub > 0;
        if (i == hov) ui_skin_row(g, x, y, w, NG_MENU_ITEM_H);
        float tx = x + CTX_EDGE;
        if (it[i].icon >= 0) {
            ng_sprites_draw(g, a->spr, it[i].icon, tx, y + (NG_MENU_ITEM_H - NG_ICON_SIZE) / 2,
                              act ? th_text : th_text_faint);
            tx += NG_ICON_SIZE + CTX_GAP;
        }
        int keyW = it[i].key[0] ? colKeyW : 0;
        ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, tx,
                       y + (NG_MENU_ITEM_H - lh) / 2, it[i].label,
                       act ? th_text_bright : th_text_dim,
                       x + w - tx - keyW - 2 * CTX_EDGE);
        if (it[i].key[0]) {
            int kw = ng_text_width(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1, it[i].key, 0);
            ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                           x + w - CTX_EDGE - kw, y + (NG_MENU_ITEM_H - lh) / 2,
                           it[i].key, th_text_faint, kw + 4);
        }
        if (it[i].nsub > 0 && it[i].sub)
            ng_sprites_draw(g, a->spr, SPR_CHEVRON_RIGHT,
                              x + w - CTX_EDGE - NG_ICON_SIZE,
                              y + (NG_MENU_ITEM_H - NG_ICON_SIZE) / 2, th_text);
        y += NG_MENU_ITEM_H;
    }
}

NG_MAYBE_UNUSED static void ui_ctx_draw(sqlo_app* a) {
    if (a->ctx.kind == CTX_NONE) return;
    ng_gpu* g = a->gpu;
    ui_ctx_sub_update(a);
    int hov = ui_ctx_contains(a, a->mx, a->my) ? ui_ctx_row_at(a, a->my) : -1;
    /* the pointer is reading the child panel: its parent row stays lit, the
       way a menu bar title stays lit while its dropdown is open */
    if (hov < 0 && a->ctx.subOf >= 0 && ui_ctx_sub_contains(a, a->mx, a->my))
        hov = a->ctx.subOf;

    /* The menu grows out of the click point - a clip whose bottom
       edge walks down to the full rect over NG_POPUP_EXPAND_MS, ease-out-cubic,
       quantized. The rows paint where they always paint and the clip uncovers
       them; the band carries the halo on all four sides, and
       a landed ramp is not clipped at all, so the settled pixels are the
       pixels the menu always was. */
    int pclip = 0, pq = ng_expand_q(&a->ctx.anim, a->nowMs);
    /* the frost snapshot goes on before the ramp clip (see ui_skin_popup_body):
       the copy is of the whole target, and the scene hash must not carry the
       ramp's own clip */
    ng_gpu_frost_scene(g, (float)a->ctx.x, (float)a->ctx.y, (float)a->ctx.w, (float)a->ctx.h);
    if (a->ctx.anim.active && pq < 256) {
        ui_skin_expand_clip(g, a->ctx.x, a->ctx.y, a->ctx.w, a->ctx.h, pq);
        pclip = 1;
    }
    ui_skin_popup_body(g, a->ctx.x, a->ctx.y, a->ctx.w, a->ctx.h, 4);
    ui_ctx_rows(g, a, a->ctx.x, a->ctx.y, a->ctx.w, a->ctx.it, a->ctx.n,
                a->ctx.keyW, hov);
    if (pclip) ng_gpu_clip_pop(g);

    /* the child panel, when a row with children is expanded: the same frost
       surface the parent wears, drawn after it so the child rides above */
    if (a->ctx.subOf >= 0) {
        const ui_menuitem* pit = &a->ctx.it[a->ctx.subOf];
        int ns = ng_min(pit->nsub, UI_CTX_MAX);
        int shov = ui_ctx_sub_contains(a, a->mx, a->my) ? ui_ctx_sub_row_at(a, a->my) : -1;
        /* the child grows out of its parent row's top edge, same ramp; the
           frost snapshot goes on before the clip, as above */
        int sclip = 0, sq = ng_expand_q(&a->ctx.subAnim, a->nowMs);
        ng_gpu_frost_scene(g, (float)a->ctx.subX, (float)a->ctx.subY,
                           (float)a->ctx.subW, (float)a->ctx.subH);
        if (a->ctx.subAnim.active && sq < 256) {
            ui_skin_expand_clip(g, a->ctx.subX, a->ctx.subY, a->ctx.subW, a->ctx.subH, sq);
            sclip = 1;
        }
        ui_skin_popup_body(g, a->ctx.subX, a->ctx.subY, a->ctx.subW, a->ctx.subH, 4);
        ui_ctx_rows(g, a, a->ctx.subX, a->ctx.subY, a->ctx.subW, pit->sub, ns,
                    a->ctx.subKeyW, shov);
        if (sclip) ng_gpu_clip_pop(g);
    }
}

/* ==== completion ==== */
/* The linter's schema rules read a connection's catalog tree through the tab
   that rides it, and the tree is freed or rebuilt underneath them: the same
   dangling-pointer hazard the completion list has, and the same rule - tree
   goes, pointer goes. One walk re-points every tab at the root of the
   connection it rides: a tab whose tree was freed, or that rides no
   connection, is cleared to NULL; a tab whose tree did not move keeps its
   pointer and is not marked dirty. Called wherever a tree is freed or
   rebuilt, so no caller has to remember which tabs pointed into it. */
NG_MAYBE_UNUSED static void ui_lint_sync(sqlo_app* a) {
    for (int i = 0; i < a->nTab; i++) {
        const dat_obj* root = (a->tab[i].live >= 0 && a->tab[i].live < a->nLive)
                            ? a->live[a->tab[i].live].root : NULL;
        if (a->tab[i].ed.lintCatalog != root) sqlo_ed_set_catalog(&a->tab[i].ed, root);
    }
}
/* the completion list holds pointers into the catalog, so dropping the tree
   has to drop the popup with it - otherwise the next frame draws freed names */
NG_MAYBE_UNUSED static void ui_tree_free(sqlo_app* a) {
    /* The rows a carry was picked from are going away, so the carry goes with them. The
       name and the icon were copied when the press went down, so nothing here is
       dereferencing freed memory - but a chip still hanging over the window after its
       row has been freed is a picture of an object that no longer exists. */
    ui_carry_clear(a);
    if (ui_root(a)) { dat_obj_free(ui_root(a)); ui_root(a) = NULL; }
    /* The mark pointed into the tree that is going away: the connection keeps its
       remembered place only while the tree holds the node. */
    if (a->curLive >= 0 && a->curLive < a->nLive) a->live[a->curLive].sel = NULL;
    ui_intelli_close(a);
    /* The linter's schema rules point into this tree too: every tab re-reads
       the root of the connection it rides, and the freed one answers NULL. The
       popup's rule above, for the editor's catalog. */
    ui_lint_sync(a);
}

NG_MAYBE_UNUSED static void ui_intelli_close(sqlo_app* a) {
    a->inl.on = 0; a->inl.n = 0; a->inl.sel = -1; a->inl.total = 0;
}
/* closing because the user is done with this word, not because it went away */
NG_MAYBE_UNUSED static void ui_intelli_dismiss(sqlo_app* a, const char* word) {
    ui_intelli_close(a);
    snprintf(a->inl.last, NG_NAME_MAX, "%s", word ? word : "");
}

NG_MAYBE_UNUSED static int ui_intelli_icon(int candKind) {
    switch (candKind) {
        case SC_TABLE:     return SPR_TABLE;
        case SC_VIEW:      return SPR_VIEW;
        case SC_COLUMN:    return SPR_COLUMN;
        case SC_PROCEDURE: return SPR_PROCEDURE;
        case SC_FUNCTION:  return SPR_FUNCTION;
        default:           return -1;              /* keywords carry no icon */
    }
}

/* the catalog, flattened to the array dat_sql_complete() wants. The explorer
   is lazy: a table's columns exist only after it has been opened, so an
   unqualified list offers the columns of tables that are already open, and a
   qualified list opens the one table the qualifier names. */
NG_MAYBE_UNUSED static void ui_intelli_walk(sqlo_app* a, dat_obj* o,
                                              dat_objref* out, int* n, int max, int depth, int* budget) {
    if (*n >= max || depth > 8) return;
    /* The explorer loads a level when the user opens it; completion reads the same
       levels without waiting - an unqualified "Bu" can be a column name, and nothing
       else knows. Bounded, so a huge catalog cannot stall a keystroke; levels stay
       loaded, so the explorer gets them free later. */
    if (!o->loaded && *budget > 0) { dat_db_expand(&ui_db(a), o); o->loaded = 1; (*budget)--; }
    int walk = 1;
    switch (o->kind) {
        case OK_TABLE: case OK_VIEW: {
            if (*n < max) {
                out[*n].name   = o->name;
                out[*n].owner  = NULL;
                out[*n].kind   = (o->kind == OK_TABLE) ? SC_TABLE : SC_VIEW;
                out[*n].detail = NULL;
                out[*n].schema = o->schema;
                (*n)++;
            }
            const dat_obj* cols = dat_script_cols(o);
            if (cols)
                for (int i = 0; i < cols->nchild && *n < max; i++) {
                    out[*n].name   = cols->child[i]->name;
                    out[*n].owner  = o->name;
                    out[*n].kind   = SC_COLUMN;
                    out[*n].detail = cols->child[i]->detail;   /* the type, in the popup's note */
                    out[*n].schema = o->schema;
                    (*n)++;
                }
            walk = 0;                               /* columns are done here */
            break;
        }
        case OK_PROC:
            if (*n < max) {
                out[*n].name   = o->name;
                out[*n].owner  = NULL;
                out[*n].kind   = SC_PROCEDURE;
                out[*n].detail = NULL;
                out[*n].schema = o->schema;
                (*n)++;
            }
            walk = 0;
            break;
        case OK_FUNC:
            /* a function is not a procedure: EXEC must not offer it, and a
               column position may (a scalar user function belongs in a
               predicate), which is what SC_FUNCTION buys */
            if (*n < max) {
                out[*n].name   = o->name;
                out[*n].owner  = NULL;
                out[*n].kind   = SC_FUNCTION;
                out[*n].detail = NULL;
                out[*n].schema = o->schema;
                (*n)++;
            }
            walk = 0;
            break;
        default: break;
    }
    if (!walk) return;
    for (int i = 0; i < o->nchild && *n < max; i++)
        ui_intelli_walk(a, o->child[i], out, n, max, depth + 1, budget);
}

/* Is the qualifier a schema of the catalog rather than an alias or a table?
   "dbo." then means the schema's objects; "p." or "Person." keeps its columns.
   The catalog knows the schema names, the language layer does not, so the app
   makes the call and hands it to dat_sql_complete as q->qualSchema. */
NG_MAYBE_UNUSED static int ui_intelli_is_schema(const dat_qctx* q, const dat_objref* objs, int nobj) {
    if (!q->qualifier[0]) return 0;
    size_t l = strlen(q->qualifier);
    for (int i = 0; i < q->nalias; i++)
        if (strlen(q->aliasName[i]) == l && ng_ci_eq(q->aliasName[i], q->qualifier, (int)l)) return 0;
    for (int i = 0; i < nobj; i++)
        if (objs[i].schema && objs[i].schema[0] &&
            strlen(objs[i].schema) == l && ng_ci_eq(objs[i].schema, q->qualifier, (int)l)) return 1;
    return 0;
}

NG_MAYBE_UNUSED static int ui_intelli_open(sqlo_app* a, int onDemand) {
    ui_tab* t = ui_cur(a);
    ui_vm* en = ui_node(a, "editor");
    if (!t || !en || a->focus != UI_FOCUS_EDITOR) { ui_intelli_close(a); return 0; }

    const char* doc = sqlo_ed_text(&t->ed);
    size_t len = strlen(doc);
    dat_qctx q;
    dat_sql_query_context(doc, len, (size_t)t->ed.doc.caret, t->ed.dialect, &q);
    if (q.inString) { ui_intelli_close(a); return 0; }
    if (!onDemand && !a->intelliAuto) { ui_intelli_close(a); return 0; }
    /* typing a bare word with nothing before it is the one case where a popup
       is more noise than help: only keywords would ever match */
    if (!onDemand && !q.word[0] && !q.qualifier[0]) { ui_intelli_close(a); return 0; }

    dat_objref objs[UI_INTELLI_OBJ];
    int nobj = 0;
    int budget = UI_INTELLI_TABLES;
    if (ui_root(a))
        for (int i = 0; i < ui_root(a)->nchild && nobj < UI_INTELLI_OBJ; i++)
            ui_intelli_walk(a, ui_root(a)->child[i], objs, &nobj, UI_INTELLI_OBJ, 0, &budget);
    q.qualSchema = ui_intelli_is_schema(&q, objs, nobj);

    int total = dat_sql_complete(&q, objs, nobj, t->ed.dialect, a->inl.it, UI_INTELLI_MAX);
    if (total <= 0) { ui_intelli_close(a); return 0; }
    a->inl.total = total;
    a->inl.n = ng_min(total, UI_INTELLI_MAX);
    a->inl.sel = 0;
    a->inl.on = 1;
    a->inl.kind = (int)q.kind;
    snprintf(a->inl.qual, NG_NAME_MAX, "%s", q.qualifier);
    a->inl.start = (int)t->ed.doc.caret - (int)strlen(q.word);
    a->inl.end   = (int)t->ed.doc.caret;

    /* measure: icon + name + owner, then clamp. Every number here is an
       integer, because a fractional left edge shifts the glyph antialiasing of
       the whole popup and the screenshots stop matching. */
    int lh = ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE);
    int row = ng_max(lh + 6, NG_MENU_ITEM_H);
    int widest = 0;
    for (int i = 0; i < a->inl.n; i++) {
        float nw = ng_text_width(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, a->inl.it[i].name, 0);
        float dw = a->inl.it[i].detail[0]
                 ? ng_text_width(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1, a->inl.it[i].detail, 0) : 0;
        int w = UI_INTELLI_EDGE * 2 + NG_ICON_SIZE + 6 + (int)nw;
        if (dw > 0) w += UI_INTELLI_GAP + (int)dw;
        if (w > widest) widest = w;
    }
    widest = ng_clamp(widest, UI_INTELLI_MINW, UI_INTELLI_MAXW);
    int rows = a->inl.n * row + UI_INTELLI_EDGE * 2;
    if (a->inl.total > a->inl.n) rows += lh + 4;
    a->inl.w = widest; a->inl.h = rows;

    float cx, cy;
    sqlo_ed_caret_xy(&t->ed, en->x, en->y, en->cw, en->ch, &cx, &cy);
    int x = (int)cx, y = (int)cy + 1;
    if (x + a->inl.w > a->w - 4) x = a->w - 4 - a->inl.w;
    if (x < 4) x = 4;
    if (y + a->inl.h > a->h - 4) {                   /* no room below: hang it above the line */
        int firstRowY = (int)cy - row;
        if (firstRowY - a->inl.h >= 4) y = firstRowY - a->inl.h;
        else y = ng_max(4, a->h - 4 - a->inl.h);
    }
    a->inl.x = x; a->inl.y = y;
    return 1;
}

/* After every edit and caret move: keep the list if the word is still being typed,
   drop it otherwise - recomputing from the context stops a popup opened for "p."
   staying up after the dot is deleted. `typed` (text changed) is the only thing
   allowed to *open* a popup: arrows, Home/End, PageUp/Down and clicks move through
   words with candidates. A move may still close or refilter a list already up. */
NG_MAYBE_UNUSED static void ui_intelli_sync(sqlo_app* a, int typed) {
    ui_tab* t = ui_cur(a);
    if (!t) { ui_intelli_close(a); return; }
    const char* doc = sqlo_ed_text(&t->ed);
    dat_qctx q;
    dat_sql_query_context(doc, strlen(doc), (size_t)t->ed.doc.caret, t->ed.dialect, &q);
    if (q.inString) { ui_intelli_close(a); return; }
    if (a->inl.last[0]) {
        int same = (int)strlen(q.word) == (int)strlen(a->inl.last) &&
                   ng_ci_eq(q.word, a->inl.last, (int)strlen(q.word));
        if (same) return;                    /* the word it was dismissed at: leave it alone */
        a->inl.last[0] = 0;                  /* on to the next word: auto-open again */
    }
    if (!a->inl.on) {
        if (typed && a->intelliAuto && (q.word[0] || q.qualifier[0])) ui_intelli_open(a, 0);
        return;
    }
    /* the caret left the word, or the qualifier the list belongs to is gone */
    if ((int)t->ed.doc.caret < a->inl.start || (int)t->ed.doc.caret > a->inl.end + NG_NAME_MAX - 2) {
        ui_intelli_close(a); return;
    }
    if (q.kind != (dat_qkind)a->inl.kind || strcmp(q.qualifier, a->inl.qual) != 0) {
        ui_intelli_close(a);
        if (a->intelliAuto) ui_intelli_open(a, 0);
        return;
    }
    /* keep the highlighted name when typing narrows the list: two keystrokes
       must not send the selection back to the top of what is left */
    char keep[NG_NAME_MAX]; keep[0] = 0;
    if (a->inl.sel >= 0 && a->inl.sel < a->inl.n)
        snprintf(keep, NG_NAME_MAX, "%s", a->inl.it[a->inl.sel].name);
    if (a->intelliAuto || q.word[0] || q.qualifier[0]) {
        ui_intelli_open(a, 1);
        if (keep[0])
            for (int i = 0; i < a->inl.n; i++)
                if (!strcmp(a->inl.it[i].name, keep)) { a->inl.sel = i; break; }
    } else ui_intelli_close(a);
}

NG_MAYBE_UNUSED static void ui_intelli_accept(sqlo_app* a) {
    ui_tab* t = ui_cur(a);
    if (!t || !a->inl.on || a->inl.sel < 0 || a->inl.sel >= a->inl.n) return;
    const dat_cand* c = &a->inl.it[a->inl.sel];
    /* select the word, then insert over it: that is the same path a typed
       character takes when there is a selection, so undo and the syntax runs
       need no special case here */
    ui_edit_group(a, t, 0);
    t->ed.doc.selAnchor = (size_t)a->inl.start;
    t->ed.doc.caret     = (size_t)a->inl.end;
    /* A name that is not a bare identifier - a space, a dash, anything the
       servers reject unquoted - goes in delimited, the way the catalog SQL
       delimits it: [Name] on T-SQL, "Name" on SQLite (dat_quote_ident's rule,
       decided here at the key that inserts it). The closer doubles inside the
       name exactly as dat_quote_ident doubles it. A bare identifier stays
       bare; a name too long for the stack buffer stays raw rather than
       truncated. */
    char buf[256];
    size_t nlen = strlen(c->name);
    int need = (nlen == 0);
    for (size_t i = 0; i < nlen && !need; i++) {
        char ch = c->name[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
              (ch >= '0' && ch <= '9') || ch == '_' || ch == '$' || ch == '#'))
            need = 1;
    }
    if (need && nlen + 2 < sizeof buf) {
        char closer = (t->ed.dialect == NG_DIALECT_TSQL) ? ']' : '"';
        buf[0] = (closer == ']') ? '[' : '"';
        size_t o = 1;
        for (size_t i = 0; i < nlen; i++) {
            if (c->name[i] == closer) buf[o++] = closer;
            buf[o++] = c->name[i];
        }
        buf[o++] = closer;
        sqlo_ed_insert(&t->ed, buf, (int)o);
    } else {
        sqlo_ed_insert(&t->ed, c->name, (int)nlen);
    }
    /* a function is never finished by its name alone, and typing the bracket
       is the difference between one keystroke and two */
    if (c->kind == SC_FUNCTION && t->ed.doc.s && t->ed.doc.s[t->ed.doc.caret] != '(') {
        sqlo_ed_insert(&t->ed, "(", 1);
    }
    ui_tab_dirty(a, t);
    sqlo_ed_ensure_visible(&t->ed);
    ui_intelli_dismiss(a, c->name);
}

/* Returns 1 when the popup took the key. The two commit keys belong to the
   popup while the list is open: Tab and Enter both accept the selected row,
   and a press on a row does the same (ui_intelli_press). The modifiers keep
   the editor's own key, the way they always have - shift-tab still outdents,
   shift-enter still starts the line. Escape pushes the list away for the word
   as typed, and once the list is shut Enter is the newline again: the popup
   answers only while it is open. */
NG_MAYBE_UNUSED static int ui_intelli_key(sqlo_app* a, int key, int mods) {
    if (!a->inl.on) return 0;
    switch (key) {
        case UI_KEY_ESC: {
            ui_tab* t = ui_cur(a);
            dat_qctx q;
            q.word[0] = 0;
            if (t) dat_sql_query_context(sqlo_ed_text(&t->ed), strlen(sqlo_ed_text(&t->ed)),
                                          (size_t)t->ed.doc.caret, t->ed.dialect, &q);
            ui_intelli_dismiss(a, q.word);
            return 1;
        }
        case UI_KEY_UP:
            a->inl.sel = (a->inl.sel <= 0) ? a->inl.n - 1 : a->inl.sel - 1; return 1;
        case UI_KEY_DOWN:
            a->inl.sel = (a->inl.sel + 1 >= a->inl.n) ? 0 : a->inl.sel + 1; return 1;
        case UI_KEY_PGUP:
            a->inl.sel = ng_clamp(a->inl.sel - UI_INTELLI_MAX, 0, a->inl.n - 1); return 1;
        case UI_KEY_PGDN:
            a->inl.sel = ng_clamp(a->inl.sel + UI_INTELLI_MAX, 0, a->inl.n - 1); return 1;
        case UI_KEY_TAB:
            if (mods & UI_SHIFT) return 0;           /* shift-tab still outdents */
            ui_intelli_accept(a); return 1;
        case UI_KEY_ENTER:
            if (mods & UI_SHIFT) return 0;           /* shift-enter still starts the line */
            ui_intelli_accept(a); return 1;
        default: return 0;
    }
}

/* The completion list is hand-drawn over the editor, so its rows answer the
   press here the way the combobox's rows do (ui_combo_press): the row under
   the pointer is the row the painter highlights - the same rect and row
   formula ui_intelli_draw reads - the pick is the Tab pick, and the press is
   consumed: the caret is not placed in the editor behind the list, and the
   click that would shut the list from outside never runs. A press off the
   rect is left to whoever is behind it: the editor, which closes the list the
   way a click anywhere else does. Returns 1 when the pick consumed the press. */
NG_MAYBE_UNUSED static int ui_intelli_press(sqlo_app* a, int x, int y) {
    if (!a->inl.on || a->inl.n <= 0) return 0;
    int lh = ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE);
    int row = ng_max(lh + 6, NG_MENU_ITEM_H);
    if (!(x >= a->inl.x && x < a->inl.x + a->inl.w &&
          y >= a->inl.y && y <  a->inl.y + a->inl.n * row)) return 0;
    int hov = (y - a->inl.y) / row;                  /* the rect puts it in range */
    a->inl.sel = hov;
    ui_intelli_accept(a);
    return 1;
}

NG_MAYBE_UNUSED static void ui_intelli_draw(sqlo_app* a) {
    if (!a->inl.on || a->inl.n <= 0) return;
    ng_gpu* g = a->gpu;
    int lh = ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE);
    int row = ng_max(lh + 6, NG_MENU_ITEM_H);
    int hov = (a->mx >= a->inl.x && a->mx < a->inl.x + a->inl.w &&
               a->my >= a->inl.y && a->my <  a->inl.y + a->inl.n * row)
            ? (a->my - a->inl.y) / row : -1;
    if (hov >= 0 && hov < a->inl.n) a->inl.sel = hov;

    ui_skin_panel(g, a->inl.x, a->inl.y, a->inl.w, a->inl.h);
    for (int i = 0; i < a->inl.n; i++) {
        const dat_cand* c = &a->inl.it[i];
        int y = a->inl.y + UI_INTELLI_EDGE + i * row;
        if (i == a->inl.sel) ui_skin_row(g, a->inl.x, y, a->inl.w, row);
        float tx = a->inl.x + UI_INTELLI_EDGE;
        int ic = ui_intelli_icon(c->kind);
        if (ic >= 0) {
            ng_sprites_draw(g, a->spr, ic, tx, y + (row - NG_ICON_SIZE) / 2, th_text_dim);
            tx += NG_ICON_SIZE + 6;
        }
        int detailW = c->detail[0]
            ? (int)ng_text_width(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1, c->detail, 0) : 0;
        int avail = a->inl.x + a->inl.w - (int)tx - UI_INTELLI_EDGE - (detailW ? detailW + UI_INTELLI_GAP : 0);
        ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, tx, y + (row - lh) / 2,
                       c->name, (i == a->inl.sel) ? th_text_bright : th_text, ng_max(avail, 8));
        if (detailW)
            ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                           a->inl.x + a->inl.w - UI_INTELLI_EDGE - detailW, y + (row - lh) / 2,
                           c->detail, th_text_faint, detailW + 4);
    }
    if (a->inl.total > a->inl.n) {
        char more[32];
        snprintf(more, sizeof(more), "+ %d more", a->inl.total - a->inl.n);
        ng_text_draw(g, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1,
                       a->inl.x + UI_INTELLI_EDGE, a->inl.y + a->inl.h - UI_INTELLI_EDGE - lh,
                       more, th_text_faint, a->inl.w - 2 * UI_INTELLI_EDGE);
    }
}

/* ==== frame ==== */
NG_MAYBE_UNUSED static void ui_update_labels(sqlo_app* a) {
    ui_tab* t = ui_cur(a);
    char buf[NG_LABEL_MAX];
    ui_vm* n;

    /* the chrome strip is one node wearing two pictures (menu bar or window
       chrome), and which picture it wears changes with the harness's switches
       mid-run, so its geometry is re-decided every frame here */
    ui_title_geom(a);

    if (ui_db(a).connected) {
        const char* base = ui_db(a).ci.title[0] ? ui_db(a).ci.title : "database";
        /* The toolbar label names the server alone - the database the
           connection is in moved to the combobox beside it. The status bar's
           left cell keeps the fuller sentence: a USE that succeeded named the
           database this connection is in, and the status line still answers both
           "where am I connected" and "what am I working in". */
        if (ui_db(a).curDb[0]) snprintf(buf, sizeof(buf), "Connected: %s - %s", base, ui_db(a).curDb);
        else                   snprintf(buf, sizeof(buf), "Connected: %s", base);
        if ((n = ui_node(a, "st.left")))
            ui_vm_set_textf(n, "%s", a->status[0] ? a->status : buf);
        if ((n = ui_node(a, "tool.connlabel"))) ui_vm_set_textf(n, "Connected: %s", base);
        ui_tooldb_sync(a);
        if ((n = ui_node(a, "menu.hint")))
            ui_vm_set_textf(n, "%s", dat_db_dialect(&ui_db(a)) == NG_DIALECT_TSQL ? "SQL Server" : "SQLite");
    } else {
        if ((n = ui_node(a, "st.left")))
            ui_vm_set_textf(n, "%s", a->status[0] ? a->status : "Not connected");
        /* The sentence that says "not connected" also says who the tab is not
           connected to: the connection the tab remembers, a server at its address
           and a file at its name. A tab that remembers nothing keeps the plain
           sentence. */
        char who[NG_LABEL_MAX];
        who[0] = 0;
        if (t && t->hasMemo) {
            if (t->memo.kind == DB_TSQL) {
                snprintf(who, sizeof who, "%s", t->memo.server);
            } else if (t->memo.kind == DB_SQLITE) {
                const char* f = t->memo.file;
                const char* base = f;
                for (const char* p = f; *p; p++)
                    if (*p == '/' || *p == '\\') base = p + 1;
                snprintf(who, sizeof who, "%s", base);
            }
        }
        if ((n = ui_node(a, "tool.connlabel")))
            ui_vm_set_textf(n, who[0] ? "Not connected - %s" : "Not connected", who);
        ui_tooldb_offline(a);
    }

    if (t) {
        int line, col;
        sqlo_ed_pos(&t->ed, (int)t->ed.doc.caret, &line, &col);
        size_t lo = ng_min(t->ed.doc.caret, t->ed.doc.selAnchor);
        size_t hi = ng_max(t->ed.doc.caret, t->ed.doc.selAnchor);
        if ((n = ui_node(a, "st.mid")))
            /* sqlo_ed_pos is already 1-based */
            ui_vm_set_textf(n, hi > lo ? "Ln %d, Col %d   %d char%s selected"
                                          : "Ln %d, Col %d", line, col,
                              (int)(hi - lo), hi - lo == 1 ? "" : "s");
        if ((n = ui_node(a, "st.right"))) {
            if (t->ran) ui_vm_set_textf(n, "%s - executed in %.0f ms", t->title, t->elapsedMs);
            else        ui_vm_set_textf(n, "%s%s", t->title, t->modified ? " (modified)" : "");
        }
        if ((n = ui_node(a, "bt.results")))
            ui_vm_set_textf(n, "Results");   /* width: the node is VM_UNIT_AUTO */
        if ((n = ui_node(a, "bt.msgs"))) {
            ui_vm_set_textf(n, t->nMsg ? "Messages (%d)" : "Messages", t->nMsg);
            /* the widest sentence this tab can ever say, not the one it says now:
               UI_MAX_MSGS is the cap, so "(128)" is as wide as it gets and the tab
               never moves under a pointer that is on its way to it */
            n->wu = VM_UNIT_PX; n->w = ui_btn_w(a, "Messages (128)");
        }
        /* no bt.info: the count of rows is said once, below. What this row may say
           is how many *messages* it is holding, because that is the tab you have to
           choose between, and a red line you cannot see is a reason you do not get. */
        /* The set tabs say which answer they are, and the one that is drawn says so.
           The count on the right is what makes "Result 2" mean something before it is
           clicked: rows, and which of how many. The row is in the tree whether or not
           this batch earned one, so visibility is part of what the frame decides. */
        int many = t->nSet > 1;
        if ((n = ui_node(a, "settabs"))) n->visible = many;
        ui_vm* srow = ui_node(a, "settab.row");
        if (srow) srow->visible = many;
        int nVis = 0, sumW = 0, shownX = -1, shownW = 0;
        /* content-sized at the widest sentence the row could ever say, so adding an
           answer does not slide the ones already on the row */
        char widest[16];
        snprintf(widest, sizeof widest, "Result %d", UI_SET_TABS);
        int setTabW = ui_settab_w(a, widest);
        for (int i = 0; i < UI_SET_TABS; i++) {
            char sid[VM_ID_MAX];
            snprintf(sid, sizeof sid, "settab.%d", i);
            ui_vm* sn = ui_node(a, sid);
            if (!sn) continue;
            sn->visible = (many && i < t->nSet) ? 1 : 0;
            if (!sn->visible) continue;
            ui_vm_set_textf(sn, "Result %d", i + 1);
            /* content-sized: the row is the thing that scrolls, so a tab may not take
               a share of the row it lives in. */
            sn->wu = VM_UNIT_PX;
            sn->w = setTabW;
            sumW += sn->w; nVis++;
            if (i == t->setShown) { shownX = sn->x; shownW = sn->w; }
            sn->bg = i == t->setShown ? th_tab_active : (ng_color){0, 0, 0, 0};
            sn->fg = i == t->setShown ? th_text_bright : th_text_dim;
        }
        /* More answers than the row can show: the row scrolls with the same helper
           and arrows as the query tabs, to wherever the answer being drawn is - a
           result you are looking at may not sit off the row that names it. The row's
           rectangle is the previous layout's, the scroll bars' bargain. */
        ui_strip* sp = &a->setStrip;
        int prevOff = sp->off;
        if (many && srow) {
            int content = nVis ? sumW + srow->gap * (nVis - 1) : 0;
            ui_strip_geom(sp, srow->x, srow->y, srow->cw, srow->ch, content);
            sp->step = setTabW + srow->gap;  /* one tab per press, whatever a tab is */
            if (shownX >= 0) ui_strip_follow(sp, t->setShown, shownX + prevOff, shownW);
            sp->hot = ui_strip_arrow(sp, a->mx, a->my);
        } else {
            ui_strip_geom(sp, 0, 0, 0, 0, 0);
            sp->hot = -1;
            sp->lastItem = -2;         /* next time there is a row, the answer in it is new */
        }
        if (srow) srow->scrollX = -sp->off;
        /* The row paints no arrows of its own: they belong to the last node of the
           band, drawn after the row and its tabs, so the buttons are the top layer
           of the band whatever the row's tabs do. */
        if (srow) srow->onDraw = NULL;
        if ((n = ui_node(a, "settab.info"))) {
            n->visible = many;
            n->onDraw = ui_draw_setstrip;
            n->align = VM_ALIGN_RIGHT;
            /* Content-sized, not the fixed 260 px the label was built with:
               measured from the widest sentence the label can ever say, the box
               is tight, the row keeps what it can show, and the arrow sits at
               the row's end, hard against the label flush with the band's right. */
            char widestInfo[32];
            snprintf(widestInfo, sizeof widestInfo, "Result %d of %d", UI_SET_TABS, UI_SET_TABS);
            n->wu = VM_UNIT_PX;
            n->w = ng_text_width(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1, widestInfo, 0) + 8;
            /* which of how many, and nothing else: the rows are counted at the
               bottom of the window, and saying them twice in one panel is how a
               number stops being read in either place */
            if (many)
                ui_vm_set_textf(n, "Result %d of %d", t->setShown + 1, t->nSet);
        }
    }
    /* the split nodes carry the sizes the user dragged */
    ui_vm* ex = ui_node(a, "explorer");
    if (ex && ex->w != a->explorerW) ex->w = a->explorerW;
    ui_vm* bo = ui_node(a, "bottom");
    if (bo && bo->h != a->resultsH) bo->h = a->resultsH;
}

/* Tooltips: hold the pointer on a control for NG_TIP_DELAY_MS and a small panel
   appears below it, the way SSMS explains its toolbar. The box is not interactive
   but is the deepest node under the pointer once up, so hits inside it are ignored
   - otherwise it would cancel the hover that produced it and flicker. */
NG_MAYBE_UNUSED static void ui_update_tip(sqlo_app* a) {
    ui_vm* box = ui_node(a, "tip");
    if (!box) return;

    int hov = a->vm.hovered;
    if (hov >= 0 && a->vm.n[hov].tagKind == TAGK_TIP) return;

    const char* tip = (hov >= 0) ? a->vm.n[hov].tip : NULL;
    char rowtip[NG_PATH_MAX];
    int tipRow = -1;
    ui_vm* src = (hov >= 0) ? &a->vm.n[hov] : NULL;
    /* The row's own answer below is the only thing that sets this: every frame
       starts from "not the button's". */
    a->tipBtn = 0;
    /* The Object Explorer is one node holding many rows, so the node's own tooltip
       would be one tooltip for the whole pane. A row is asked instead: the saved
       file whose path the row had to shorten is explained by hovering it. */
    if (hov >= 0 && !strcmp(a->vm.n[hov].id, "explorer")) {
        int row = ui_tree_row_at(a, a->my);
        tip = ui_tree_tip(a, row, rowtip, (int)sizeof rowtip);
        tipRow = row;
    }
    if (!tip || a->openMenu >= 0 || a->vm.pressed >= 0 || a->dragSplit >= 0) {
        box->visible = 0;
        a->tipFor = -1;
        a->tipRow = -1;
        return;
    }
    /* Settling is per row, not per pane: sliding down the tree from one saved file to
       the next has to start the delay again, or a sweep of the pointer would leave a
       tooltip behind for a row nobody stopped at. */
    if (hov != a->tipFor || tipRow != a->tipRow) {
        a->tipFor = hov; a->tipRow = tipRow; a->tipAtMs = a->nowMs; box->visible = 0; return;
    }
    if (a->nowMs - a->tipAtMs < NG_TIP_DELAY_MS) return;

    ui_vm* lbl = ui_node(a, "tiptext");
    if (lbl) ui_vm_set_textf(lbl, "%s", tip);
    /* ink extents, not pen travel: the box hugs what is actually painted, so a
       trailing ')' does not touch the border */
    int tw = ng_text_width(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1, tip, 0) + 2;
    int th = ng_text_line_height(a->txt, NG_FONT_UI, NG_UI_FONT_SIZE - 1);
    int w = tw + 2 * NG_TIP_PAD, hgt = th + 8;
    int x = src->x, y = src->y + src->ch + 3;
    if (a->tipBtn && tipRow >= 0) {
        /* The button's own box, with the button it explains: the right edge flush
           with the button's right edge, three pixels under it - or over it when the
           row sits at the pane's bottom and there is no room below. A box at the
           pane's left edge explaining a button at its right edge is a label a
           hundred pixels from what it labels. */
        int bx, by, bw, bh;
        ui_tree_act_rect(src, src->y + 2 + (float)(tipRow * NG_TREE_ROW_H - a->treeScroll),
                         NG_TREE_ROW_H, &bx, &by, &bw, &bh);
        x = bx + bw - w;
        y = by + bh + 3;
        if (y + hgt > a->h) y = by - hgt - 3;
    } else if (tipRow >= 0) {
        /* the row's own band, not the pane's: a box under the pane would sit a
           hundred rows away from the file it belongs to */
        x = src->x + 6;
        y = src->y + 2 + tipRow * NG_TREE_ROW_H - a->treeScroll + NG_TREE_ROW_H + 3;
    }
    if (x + w > a->w) x = a->w - w;
    if (y + hgt > a->h) y = src->y - hgt - 3;      /* no room below: go above */
    if (y < 0) y = 0;
    ui_vm_move_abs(box, x, y, w, hgt);
    box->visible = 1;
}

/* Which combobox's open list sits under the pointer: the one that
   holds the pointer, and the Connect form's own box, which the modal owns even
   while a->combo points elsewhere. The cursor rules ask this because the list
   is drawn over whatever it hangs above - an editor's I-beam or a grid's arrow
   under the rows would say the list takes text, and it takes picks. */
NG_MAYBE_UNUSED static int ui_combo_list_under(sqlo_app* a, int mx, int my) {
    if (a->combo && ui_combo_list_hot(a->combo, mx, my)) return 1;
    if (a->modal.kind != MODAL_NONE && &a->modal.dbc != a->combo &&
        ui_combo_list_hot(&a->modal.dbc, mx, my)) return 1;
    return 0;
}

/* The chevron under the pointer: the arrow column of whichever box
   holds the pointer - the one a press toggles, or the form's Database box while
   the dialog is up. The cursor rules ask this because the Connect form's field
   rectangle covers the whole box, chevron included, and the field's I-beam must
   not reach past the text well onto a button. The form's box answers only while
   its form is the open one: the box's rectangle belongs to the form, and a
   later dialog would otherwise answer the chevron of a box that is gone. */
NG_MAYBE_UNUSED static int ui_combo_chevron_under(sqlo_app* a, int mx, int my) {
    if (a->combo && ui_combo_chevron_hot(a->combo, mx, my)) return 1;
    if (a->modal.kind == MODAL_CONNECT && &a->modal.dbc != a->combo &&
        ui_combo_chevron_hot(&a->modal.dbc, mx, my)) return 1;
    return 0;
}

/* The overlay popup surfaces under the pointer: the completion popup, the
   context menu and the child panel it opened off a row, the menu bar's
   dropdowns, the tooltip box, and the combobox's open list (folded in here
   so every popup shares one precedence). The cursor rules ask
   this because each of these is drawn over whatever it hangs above - an
   editor's I-beam or a grid's resize arrow under the rows would say the
   surface takes text or a column edge, and it takes picks. The pointer counts
   as "over the popup" anywhere inside the rectangle the painter draws - the
   completion popup's full panel, padding and the "+N more" row included, the
   context menu's child panel while it is open - so the answer never depends on
   which row, if any, the pointer is on. Modals are not popups: the question
   dialogs are surfaces with fields of their own, and their boxes keep the
   I-beam through ui_field_under. */
NG_MAYBE_UNUSED static int ui_popup_under(sqlo_app* a, int mx, int my) {
    /* the completion popup: on and holding rows is the state the painter draws
       in (ui_intelli_draw reads the same two), and the panel's full rect is
       the surface */
    if (a->inl.on && a->inl.n > 0 &&
        mx >= a->inl.x && mx < a->inl.x + a->inl.w &&
        my >= a->inl.y && my < a->inl.y + a->inl.h) return 1;
    /* the context menu, and the child panel opened off its row */
    if (ui_ctx_contains(a, mx, my) || ui_ctx_sub_contains(a, mx, my)) return 1;
    /* the menu bar's dropdown: the node ui_place_menu positioned, the same rect
       the press path hit-tests with (ui_input.h's openMenu clause) */
    if (a->openMenu >= 0 && ui_vm_contains(&a->vm.n[a->openMenu], mx, my)) return 1;
    /* the tooltip box: visible is the state ui_update_tip decided, and the node
       carries the rect it was placed at */
    ui_vm* tip = ui_node(a, "tip");
    if (tip && tip->visible && ui_vm_contains(tip, mx, my)) return 1;
    /* the combobox's open list: the one that holds the pointer, and
       the Connect form's own box */
    if (ui_combo_list_under(a, mx, my)) return 1;
    return 0;
}

/* The borderless window's grab bands: the edges and corners resize, the corners
   even over the chrome strip the way a decorated window's do, and the top band
   over the strip is the window's drag. Returns 1 and writes *out when the
   pointer sits on a band or corner (and not on the strip's own controls); 0
   otherwise. Only the band may claim the cursor: when the pointer is inside the
   client area the widgets below still get their turn. */
NG_MAYBE_UNUSED static int ui_win_band(sqlo_app* a, int* out) {
    if (!a->winChrome || ui_win_chrome_hit(a, a->mx, a->my)) return 0;
#if !defined(_WIN32)
    /* A maximized window is the window manager's to size: the bands would
       promise a resize the WM then refuses, and the drag would fight it. The
       maximize button un-maximizes first, the way a decorated window's does.
       Win32 keeps its native sizing frame and its own zoomed UX. */
    if (a->maximized) return 0;
#endif
    /* the bands are surface pixels (ui_winzone.h); the pointer and the window
       size are logical units, so both convert here - the same conversion the
       press path makes, or the cursor and the press would disagree about where
       a band ends */
    float sc = a->scale > 0.0f ? a->scale : 1.0f;
    int z = ui_win_zone_at((int)(a->mx * sc + 0.5f), (int)(a->my * sc + 0.5f),
                           (int)(a->w * sc + 0.5f), (int)(a->h * sc + 0.5f));
    ui_vm* st = ui_node(a, "title");
    int onStrip = st && st->visible &&
                  a->my >= st->y && a->my < st->y + st->ch;
    int corner = (z == UI_WINZONE_NW || z == UI_WINZONE_NE ||
                  z == UI_WINZONE_SW || z == UI_WINZONE_SE);
    if (!(z >= 0 && (corner || !onStrip))) return 0;
    switch (z) {
        case UI_WINZONE_W: case UI_WINZONE_E: *out = SQLO_CUR_SIZE_WE; break;
        case UI_WINZONE_N: case UI_WINZONE_S: *out = SQLO_CUR_SIZE_NS; break;
        case UI_WINZONE_NW: case UI_WINZONE_SE: *out = SQLO_CUR_SIZE_NWSE; break;
        default: *out = SQLO_CUR_SIZE_NESW; break;
    }
    return 1;
}

NG_MAYBE_UNUSED static void ui_update_cursor(sqlo_app* a) {
    int c = SQLO_CUR_ARROW;
    /* A host-driven window move or resize owns the cursor for as long as it
       runs: on X11 there is no modal loop, so the pointer would otherwise read
       as an ordinary hover while the window rides under it. */
    if (a->winDrag) {
        if (a->winDrag == 1) c = SQLO_CUR_ARROW;
        else switch (a->winDrag - 2) {
            case UI_WINZONE_W: case UI_WINZONE_E: c = SQLO_CUR_SIZE_WE; break;
            case UI_WINZONE_N: case UI_WINZONE_S: c = SQLO_CUR_SIZE_NS; break;
            case UI_WINZONE_NW: case UI_WINZONE_SE: c = SQLO_CUR_SIZE_NWSE; break;
            default: c = SQLO_CUR_SIZE_NESW; break;
        }
    }
    /* a drag in progress owns the cursor: it stays the splitter's (or the text
       caret) even after the pointer has run past the widget it started on */
    else if (a->dragSplit == 0) c = SQLO_CUR_SIZE_WE;
    else if (a->dragSplit == 1) c = SQLO_CUR_SIZE_NS;
    else if (a->dragCol >= 0) c = SQLO_CUR_SIZE_WE;
    else if (a->dragText) c = SQLO_CUR_IBEAM;
    /* A name in mid-air owns the pointer: over the query the I-beam says where it will
       be inserted, over anything else the arrow says it is being held. Checked before
       the bars, so a carry crossing a scroll bar does not pick up that bar's cursor and
       change its meaning halfway across the window. */
    else if (a->dragRow >= 0 && a->dragMoved == 1)
        c = ui_carry_target(a, a->mx, a->my) ? SQLO_CUR_IBEAM : SQLO_CUR_ARROW;
    /* A scroll bar is a handle, not text to select or a column edge to pull wide.
       Checked before the widget switch and while dragging, so the cursor does
       not change kind partway through a drag. */
    else if (a->dragBar != BAR_NONE || a->dragMM || ui_mm_grab(a, a->mx, a->my) ||
             ui_bar_grab(&a->edBar, a->mx, a->my) >= 0 ||
             ui_bar_grab(&a->edHBar, a->mx, a->my) >= 0 ||
             ui_bar_grab(&a->gridBar, a->mx, a->my) >= 0 ||
             ui_bar_grab(&a->gridHBar, a->mx, a->my) >= 0 ||
             ui_bar_grab(&a->msgBar, a->mx, a->my) >= 0) c = SQLO_CUR_ARROW;
    /* An open popup owns the pointer: over its surface the arrow stays the
       arrow, whatever the widget drawn under it would ask for. Checked
       before the grab bands and the widget switch, so the precedence is one
       line and predictable: while the pointer is inside a popup's rectangle
       the arrow wins over the bands, the editor's I-beam and every widget
       cursor; the moment it leaves the rectangle, the bands and the widgets
       answer as before. The title strip's buttons answer the arrow anyway,
       popup or not, so a popup hanging over them changes nothing there. A drag
       in flight still owns the cursor above: the gesture outranks the surface. */
    else if (ui_popup_under(a, a->mx, a->my)) c = SQLO_CUR_ARROW;
    /* The borderless window's grab bands claim the cursor only when the pointer
       is really on one; inside the client area the widgets below decide. */
    else if (ui_win_band(a, &c)) { /* cursor written by the helper */ }
    else if (a->vm.hovered >= 0 && a->vm.hovered < a->vm.count) {
        ui_vm* n = &a->vm.n[a->vm.hovered];
        switch (n->tagKind) {
            case TAGK_SPLITV: c = SQLO_CUR_SIZE_WE; break;
            case TAGK_SPLITH: c = SQLO_CUR_SIZE_NS; break;
            case TAGK_GRID:
                /* only a column edge gets the resize cursor, and where the edges are
                   depends on the horizontal scroll, so this has to be measured */
                if (ui_grid_col_edge(a, a->mx, a->my) >= 0) c = SQLO_CUR_SIZE_WE;
                break;
            case TAGK_EDITOR: {
                /* the gutter holds the line numbers and the fold markers, so only
                   the text area itself gets the I-beam */
                ui_tab* t = ui_cur(a);
                if (t && a->mx - n->x >= (int)t->ed.gutterW) c = SQLO_CUR_IBEAM;
                break;
            }
            default: break;
        }
    }
    /* A text box is the other place a caret belongs - the find bar's pattern
       box, the path box and the Connect form's. Asked after the widget
       switch so a splitter, column edge or scroll bar handle still wins: those are
       not text, and offering to select a thumb is offering the wrong thing. A popup
       under the pointer holds the arrow back too - the surface takes picks, not
       text, wherever it happens to hang over a box. */
    if (c == SQLO_CUR_ARROW && !ui_popup_under(a, a->mx, a->my) &&
        ui_field_under(a, a->mx, a->my) &&
        !ui_combo_chevron_under(a, a->mx, a->my)) c = SQLO_CUR_IBEAM;
    /* The combobox's editable box is the same kind of text area:
       the I-beam over the text it takes, the arrow over the chevron and the
       list - ui_combo_text_hot already holds the arrow column back, because
       fld.w stops short of it. The form's own box joins the one that holds the
       pointer, which is not always the same box - and it answers only while its
       form is the open one, the way ui_field_under's field set does: the box's
       rectangle belongs to the form, and a dialog with no boxes would otherwise
       take the I-beam of the form that is gone. */
    if (c == SQLO_CUR_ARROW && !ui_popup_under(a, a->mx, a->my)) {
        if ((a->combo && ui_combo_text_hot(a->combo, a->mx, a->my)) ||
            (a->modal.kind == MODAL_CONNECT && &a->modal.dbc != a->combo &&
             ui_combo_text_hot(&a->modal.dbc, a->mx, a->my)))
            c = SQLO_CUR_IBEAM;
    }
    a->cursor = c;
}

NG_MAYBE_UNUSED static void ui_frame(sqlo_app* a, double nowMs, float dt) {
    a->nowMs = nowMs;
    a->dt = dt;
    /* The popup ramps read the host's clock off the widget (the
       combobox owns no clock of its own), so the app stamps its two boxes
       once a frame - before the input paths' opens and the draw's progress
       reads get to it. */
    a->toolDb.nowMs = nowMs;
    a->modal.dbc.nowMs = nowMs;
    /* The database list's worker thread publishes its answer behind a
       flag; the UI thread reads it only here, at a frame boundary, so no widget
       state is touched by the thread that did the connecting. */
    ui_conn_db_poll(a);
    ui_caret_tick(a);
    ui_update_labels(a);
    ui_vm_compute(&a->vm, 0, 0, a->w, a->h);
    /* The app just opened on tabs it restored: the tab in front follows its
       connection into the explorer now that the frame has laid the tree out -
       one shot, spent here, so the first frame a person sees is the frame with
       the highlight on it. */
    if (a->openFollow) { a->openFollow = 0; ui_tree_follow(a); }
    ui_grid_stream(a);          /* after layout: it asks whether this frame's scroll is at the end */
    ui_place_menu(a);
    ui_place_findbar(a);
    ui_place_modal(a);
    ui_vm_hover(&a->vm, a->mx, a->my, dt);
    ui_update_tip(a);
    ui_update_cursor(a);
    a->hoverTab = -1;
    ui_vm* tn = ui_node(a, "tabs");
    int close = 0;
    if (tn && a->my >= tn->y && a->my < tn->y + tn->ch) {
        int h = ui_tab_hit(a, a->mx, &close);
        a->hoverTab = (h == -2) ? -1 : h;     /* an arrow under the pointer is not a tab */
    }
}

/* ---- the profiling overlay ---------------------------------------------- */
/* The host measures the frame and hands the wall time in. The CPU percentage is
   the process's own CPU time over the wall time of the window that just closed,
   read from the host's clock once when a window closes - never per frame,
   because a clock read per frame is a syscall per frame. So the percentage is
   what this process consumed of the machine it ran on, the swap included, not
   the card's busy time: a frame held up by the card counts the wait this
   program spent in it. Batcher counters are sampled over a second, not a frame:
   a person reads them, and one frame's draw calls change too fast to read. */
#define HUD_KINDS 5                     /* quads, flushes, state breaks, scissors, rounds */
static const char* const hudName[HUD_KINDS] = { "quads", "draws", "breaks", "scissors", "rounds" };

NG_MAYBE_UNUSED static void hud_counters(ng_gpu* g, long out[HUD_KINDS]) {
    out[0] = g->cQuad; out[1] = g->cFlush; out[2] = g->cStateBreak;
    out[3] = g->cScissor; out[4] = g->cRound;
}

NG_MAYBE_UNUSED static void ui_hud_note(sqlo_app* a, double frameMs) {
    if (a->hudWindow == 0.0) a->hudWindow = a->nowMs;
    a->hudFrames++;
    a->hudAccFrame += frameMs;
    /* Deltas, not totals: the batcher's counters run for the life of the process and
       the profiler resets them, and a reset seen from here is a counter that went
       backwards - which is re-synced rather than believed. */
    long c[HUD_KINDS];
    hud_counters(a->gpu, c);
    for (int k = 0; k < HUD_KINDS; k++) {
        long d = c[k] - a->hudLast[k];
        if (d < 0) d = 0;                       /* somebody reset the counters */
        a->hudLast[k] = c[k];
        /* The overlay draws glyphs, and a glyph is a quad. Without taking its own
           cost back out, the act of reporting the frame makes the frame bigger - the
           overlay would be reporting itself. */
        a->hudSum[k] += a->hudOn ? (d - a->hudSelf[k]) : d;
    }
    /* What is shown is the running average of the window in progress, not of the last
       window that closed: someone pressing the key wants an answer the same second they
       pressed it, and a window that has not finished is not a reason to show zeros. */
    int n = a->hudFrames;
    a->hudMsFrame = a->hudAccFrame / n;
    for (int k = 0; k < HUD_KINDS; k++) a->hudShow[k] = a->hudSum[k] / n;
    if (a->nowMs - a->hudWindow < 1000.0) return;
    /* The CPU percentage is the one number a window measures rather than averages:
       the process's CPU time between this window's beginning and now, over that
       wall time. The read that closes a window becomes the next window's baseline,
       so no frame ever pays for a clock read. */
    if (a->hudOn && a->hudCpuRead) {
        double cpuNow = a->hudCpuRead();
        double dwall  = a->nowMs - a->hudWindow;
        a->hudPct = dwall > 0.0 ? 100.0 * (cpuNow - a->hudCpuBaseMs) / dwall : 0.0;
        a->hudCpuBaseMs = cpuNow;
    }
    a->hudFrames = 0; a->hudAccFrame = 0.0;
    for (int k = 0; k < HUD_KINDS; k++) a->hudSum[k] = 0;
    a->hudWindow = a->nowMs;
}

/* Top left, like a game HUD, because that is where the eye is not looking for its own
   query. It is drawn after every panel and every popup and only before a carried name,
   which goes over everything it passes by decision. */
NG_MAYBE_UNUSED static void ui_hud_draw(sqlo_app* a) {
    if (!a->hudOn) { a->hudSelf[0] = a->hudSelf[1] = a->hudSelf[2] = a->hudSelf[3] = a->hudSelf[4] = 0; return; }
    long before[HUD_KINDS];
    hud_counters(a->gpu, before);

    static const int lh = 16;
    char l1[128], l2[192], l3[128], totbuf[16];
    double pct = a->hudPct;
    snprintf(l1, sizeof l1, "%6.1f fps   %5.2f ms/frame   cpu %5.1f%%",
             a->hudMsFrame > 0.0 ? 1000.0 / a->hudMsFrame : 0.0, a->hudMsFrame, pct);
    snprintf(l2, sizeof l2, "%s %ld  %s %ld  %s %ld  %s %ld  %s %ld",
             hudName[0], a->hudShow[0], hudName[1], a->hudShow[1], hudName[2], a->hudShow[2],
             hudName[3], a->hudShow[3], hudName[4], a->hudShow[4]);
    ui_tab* t = ui_cur(a);
    if (t && ui_set(t)->pageTotal > 0) snprintf(totbuf, sizeof totbuf, "%d", ui_set(t)->pageTotal);
    else snprintf(totbuf, sizeof totbuf, "not counted");
    snprintf(l3, sizeof l3, "nodes %4d/%d   rows %6d of %s",
             a->vm.count, VM_MAX_NODES, t ? ui_set(t)->nrows : 0, totbuf);

    int w = 430, h = 3 * lh + 8;
    ng_gpu_rect(a->gpu, 6, 6, w, h, th_panel);
    ng_gpu_rect(a->gpu, 6, 6, w, 1, th_border);
    ng_gpu_rect(a->gpu, 6, 6 + h, w, 1, th_shadow);
    int y = 10;
    ng_text_draw(a->gpu, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, 12, y, l1, th_text, w - 12); y += lh;
    ng_text_draw(a->gpu, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, 12, y, l2, th_text_faint, w - 12); y += lh;
    ng_text_draw(a->gpu, a->txt, NG_FONT_UI, NG_UI_FONT_SIZE, 12, y, l3, th_text_faint, w - 12);

    long after[HUD_KINDS];
    hud_counters(a->gpu, after);
    for (int k = 0; k < HUD_KINDS; k++) a->hudSelf[k] = after[k] - before[k];
}

NG_MAYBE_UNUSED static void ui_draw(sqlo_app* a) {
    ui_vm_draw(&a->vm, a->nowMs);
    /* The toolbar combobox's open list, over the editor the way a popup is
       - the box itself drew inside the toolbar's own node. The
       connect dialog's own list follows the same split: its box draws in the
       dialog's node, the list here, above the dialog's buttons. */
    ui_draw_tooldb_list(a);
    ui_draw_modaldb_list(a);
    /* drawn last so it is above every panel, the way an OS popup is */
    ui_ctx_draw(a);
    ui_intelli_draw(a);
    ui_hud_draw(a);
    ui_carry_draw(a);        /* last: a carried name goes over everything it passes */
    /* The seam overlay, if anyone asked for it. Here rather than in each caller's frame
       loop because the end of the interface is a fact about the interface, and a second
       place to remember is a place to forget. */
    ng_gpu_draw_outlines(a->gpu);
}

/* ==== lifecycle ==== */
/* The app starts with one window to type in. ui_init cannot make it: the hot-exit
   restore that follows it brings the session's own tabs, and a tab made before
   the restore is an empty SQLQuery1 nobody asked for beside them. Both hosts
   call this right after ui_bak_restore: a restored session has exactly the
   tabs it left with, and a session with nothing to restore has one. */
NG_MAYBE_UNUSED static void ui_tab_start(sqlo_app* a) {
    if (a->nTab == 0) ui_new_tab(a, NULL);
    /* The tabs that exist are the ones this session opens on - restored ones
       when there are any. The explorer follows the tab in front into them on
       the first frame (ui_frame spends openFollow): a restored session comes
       back with the tab it was working on still marked in the tree, and a
       session with nothing to restore follows no tree - a fresh tab remembers
       nothing. So the flag is spent only when the tab in front actually
       remembers a connection: that is the highlight this flag exists for, and
       a session that connects before its first frame is not one that was left
       open. Highlight and reveal only: the follow runs no statement and asks
       no catalog. */
    ui_tab* t = ui_cur(a);
    a->openFollow = (t && t->hasMemo) ? 1 : 0;
}

/* The one theme-flip trigger, used by both places that change the scheme -
   ui_init with the remembered options and the Options dialog's OK: the palette
   flips and the glyph atlas follows with it, because the atlas bakes its gamma
   at init (NG_GAMMA, dark) and the light scheme's curve blends from it toward
   its mirror (NG_GAMMA_LIGHT). The re-bake is one-off - a theme switch, never a frame -
   and ng_text_set_gamma skips a curve the atlas already holds, so an OK that
   leaves the scheme where it was costs nothing, not even the font unpack (the
   gammaV check here answers that before ng_res is asked for anything). The font
   bytes come out of the resource cache for the bake and go back the way they
   came - the host's own discipline: nothing but the bake reads them. */
NG_MAYBE_UNUSED static void ui_theme_flip(ng_text* txt, int light) {
    th_set_theme(light);
    if (!txt || !txt->ready) return;
    double g = th_gamma();
    if (txt->gammaV == g) return;   /* the atlas already holds this curve */
    const ng_res* fu = ng_res_font_ui();
    const ng_res* fm = ng_res_font_mono();
    if (!fu || !fm) return;         /* the fonts unpacked nowhere: the atlas stays as it is */
    ng_text_set_gamma(txt, g, fu->data, fm->data);
    ng_res_release();
}

NG_MAYBE_UNUSED static void ui_init(sqlo_app* a, ng_gpu* gpu, ng_text* txt,
                                           ng_sprites* spr, ng_sprites* logo, int w, int h) {
    memset(a, 0, sizeof(*a));
    a->scale = 1.0f;   /* the hosts overwrite it with the display's own number */
    /* hot exit: the config directory is found once here and the unsaved folder
       is made with it. A session that cannot have one says so out loud -
       bakDirOk - rather than writing backups to a path that was never made.
       execTab starts at "no execute is waiting": the zeroed 0 would name a
       tab. So does closeTab. */
    a->execTab = -1;
    a->closeTab = -1;
    a->ctx.subOf = -1;   /* no context menu is open, so no submenu row is either */
    a->closeAllNext = -1;   /* no batch-close queue until one is started */
    a->closeAllKeep = -1;   /* and no walk protects a tab until one starts */
    a->closeAllDiscard = 0; /* no walk is under a spent Don't save any */
    a->bakNext = 1;   /* ids start at 1: 0 means "no number", and a number 0
                         would be both the sentinel and a claim at once */
    /* The remembered options: theme, default script case and whether reveals
       animate, from the one options.ini in the config directory. Read here -
       after the zeroing above and before the view model is built, since the
       palette seeds the nodes' colours at build and every ramp reads the
       transition switch - and applied to the palette and the switch with it.
       A missing, unreadable or half-written file is silent: the defaults answer
       for it, the way a first run's window.ini does. */
    {
        char optPath[NG_PATH_MAX];
        ui_optrec optRec;
        ui_opt_path(optPath, (int)sizeof optPath);
        char optWhy[NG_MSG_MAX] = "";
        ui_opt_load(optPath, &optRec, optWhy, (int)sizeof optWhy);
        a->optTheme = optRec.theme; a->optCase = optRec.scase; a->optAnim = optRec.anim;
        /* the palette and the glyph atlas take the remembered theme together
           (ui_theme_flip): a light options.ini bakes the light curve before the
           first frame, so no frame is ever drawn with the wrong falloff. */
        ui_theme_flip(txt, optRec.theme == OPT_THEME_LIGHT);
        ng_anim_set(optRec.anim == OPT_ANIM_OFF);
    }
    if (dat_config_dir(a->cfgDir, (int)sizeof a->cfgDir) == 0) {
        char unsaved[NG_PATH_MAX];
        snprintf(unsaved, sizeof unsaved, "%s/unsaved", a->cfgDir);
        a->bakDirOk = (dat_dir_make(unsaved) == 0);
    }
    ui_field_init(&a->findF);
    ui_field_init(&a->replF);
    a->findF.face = NG_FONT_MONO; a->findF.em = NG_GRID_FONT_SIZE;
    /* the toolbar's database combobox: panel-toned and borderless,
       the list filled in every frame from the explorer's catalog */
    ui_combo_init(&a->toolDb, NULL, 0, ui_tooldb_select,
                  UI_COMBO_PANEL_BG | UI_COMBO_BORDERLESS);
    a->toolDb.animSlot = UI_ANIM_COMBO_TOOLDB;  /* the pool slot the list's ramp owns */
    a->intelliAuto = 1;                /* SSMS pops up as you type; Lab can turn it off */
    a->fontEm = NG_EDITOR_FONT_SIZE; /* the size the mono face is baked at, and the
                                          one Ctrl+0 comes back to */
    a->gpu = gpu; a->txt = txt; a->spr = spr; a->logo = logo;
    a->w = w; a->h = h;
    a->explorerW = 280;
    a->resultsH = ng_max((h - NG_MENUBAR_H - NG_TOOLBAR_H - NG_STATUSBAR_H - NG_TABBAR_H) / 3, 120);
    a->resultsSet = 0;
    a->dragSplit = -1;
    a->dragCol = -1;
    a->dragBar = BAR_NONE;
    a->dragMM = 0;
    a->dragText = 0;
    /* A carry is named by row number, and row 0 is the tree's top - so the cleared
       state is not the zeroed one and the memset above cannot be trusted for it. */
    ui_carry_clear(a);
    a->cursor = SQLO_CUR_ARROW;
    a->openMenu = a->lastMenu = -1;
    a->modal.kind = MODAL_NONE;
    a->modal.tab = -1;
    a->focus = UI_FOCUS_EDITOR;
    a->selRow = a->selCol = -1;
    /* The explorer starts with nothing marked: the highlight belongs to a row the
       user pointed at, not to the first row the program built. -1 is the same
       cleared state the click handler uses for empty space (ui_click_tree), so
       painter and click already answer for "no row" without a special case. */
    a->treeSel = -1;
    a->cur = -1;
    a->gridDirty = 1;
    a->treeDirty = 1;
    ui_vm_init(&a->vm, gpu, txt, spr);
    a->vm.app = a;
    ui_build(a);
    /* No tab here: the one window to type in is made after ui_bak_restore
       (ui_tab_start, called by both hosts), so a session that left work behind
       comes back with exactly the tabs it left - and not an empty SQLQuery1
       beside them. */
    ui_conn_init(a);            /* the saved connections, from the file they live in */
    a->focus = UI_FOCUS_EDITOR;
}
NG_MAYBE_UNUSED static void ui_free(sqlo_app* a) {
    for (int i = 0; i < a->nTab; i++) {
        sqlo_ed_free(&a->tab[i].ed);
        dat_results_free(a->tab[i].set, a->tab[i].nSet);
    free(a->tab[i].set); a->tab[i].set = NULL; a->tab[i].nSet = 0;
    }
    free(a->tab); a->tab = NULL; a->nTab = a->capTab = 0;
    free(a->rowOrd); a->rowOrd = NULL; a->rowOrdCap = 0;
    /* Every open connection, not just the one in front: several are open now, and a
       tree left behind each of them is a leak ASan would rightly complain about. */
    for (int i = 0; i < a->nLive; i++) {
        dat_db_close(&a->live[i].db);
        if (a->live[i].root) { dat_obj_free(a->live[i].root); a->live[i].root = NULL; }
    }
    a->nLive = 0;
    ui_tree_free(a);
}
NG_MAYBE_UNUSED static void ui_window_title(sqlo_app* a, char* out, int outSz) {
    ui_tab* t = ui_cur(a);
    if (ui_db(a).connected && ui_db(a).ci.title[0])
        snprintf(out, outSz, "SQLon - %s%s%s", ui_db(a).ci.title,
                 t ? " - " : "", t ? t->title : "");
    else snprintf(out, outSz, "SQLon");
}
