/* SQLon - tests for the live connection slots (src/ui_conn.h): which slot a
   new connection takes, and the states around that choice. The
   slots are the application layer's, not a library's, so the suite includes ui.h
   the way the headless harness does - and links the engine and UI archives with
   it - and drives ui_live_open and ui_live_sync directly.
 *
   The state these tests are built around is what a disconnect leaves behind: a
   tab whose connection closed keeps its text and says "not connected" (live =
   -1), ui_live_sync puts the front tab on the none-slot (curLive ==
   SQLO_LIVE_NONE), and other connections are still open. Connecting from that
   state must not take the none-slot as a live slot: the cap holds at
   SQLO_LIVE_MAX, and a "not connected" tab must not find a live database in
   the slot that answers "not connected" with nothing.
   The one-connection-per-address rule the none-slot guard sits beside must
   still work.

   The suite also carries the find bar's button bound: ui_click_findbtn
   indexes its three-entry action table by the node's tagIdx, and a node
   reusing the handler with any other index must fire no action rather than
   read past the table. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>              /* unlink, rmdir: the scratch folder's files */

#define SQLO_HOST_IMPL
#include "host.h"
#include "ui.h"

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* the two clipboard hooks ui.h takes from a host: this suite never cuts or copies */
char* sqlo_clip_paste(void) { return NULL; }
void sqlo_clip_copy(const char* t) { (void)t; }

static sqlo_app A;

/* a clean session, and whatever the last test opened is closed with it: an
   unclosed sqlite handle is a leak the sanitizer suite would name */
static void app_reset(void) {
    for (int i = 0; i < A.nLive; i++) {
        if (A.live[i].root) { dat_obj_free(A.live[i].root); A.live[i].root = NULL; }
        dat_db_close(&A.live[i].db);
    }
    memset(&A, 0, sizeof A);
}

/* one file connection in the scratch folder, as ui_live_open takes it */
static int open_file(const char* name, char* err, int errN) {
    dat_conninfo ci;
    dat_conninfo_default(&ci);
    ci.kind = DB_SQLITE;
    snprintf(ci.file, sizeof ci.file, "test_live_scratch/%s", name);
    return ui_live_open(&A, &ci, err, errN);
}

/* the state a disconnect leaves: one tab in front, its connection gone */
static void go_connection_less(void) {
    static ui_tab t;
    memset(&t, 0, sizeof t);
    t.live = -1;
    A.tab = &t;
    A.nTab = 1;
    A.cur = 0;
    ui_live_sync(&A);            /* the same call the close runs */
}

/* ------------------------------------------------ the none-slot is not taken -- */
static void test_none_slot_not_taken(void) {
    char err[NG_MSG_MAX] = "";
    app_reset();
    /* two connections open: the state the reachable sequence starts from */
    CHECK(open_file("one.db", err, sizeof err) == 0, "first open: %s", err);
    CHECK(open_file("two.db", err, sizeof err) == 1, "second open: %s", err);
    CHECK(A.nLive == 2, "two are open");

    go_connection_less();
    CHECK(A.curLive == SQLO_LIVE_NONE, "the front tab is on the none-slot");

    /* a new connection from that state takes a slot of its own, inside the cap -
       not the none-slot, which would push nLive past SQLO_LIVE_MAX and hand
       every "not connected" tab a database to run against */
    int slot = open_file("mem.db", err, sizeof err);
    CHECK(slot >= 0 && slot < SQLO_LIVE_MAX, "the new connection gets a real slot (%d): %s", slot, err);
    CHECK(slot == 2, "and it is the spare slot, not the one in front (%d)", slot);
    CHECK(A.nLive == 3, "nLive counts it once (n=%d)", A.nLive);
    CHECK(!A.live[SQLO_LIVE_NONE].db.connected, "the none-slot holds no connection");
    CHECK(A.curLive == slot, "the editor is on the new connection");
    CHECK(A.tab[0].live == -1, "the connection-less tab is still connection-less");
}

/* ------------------------------------------------------------- the cap holds -- */
static void test_cap_held(void) {
    char err[NG_MSG_MAX] = "";
    app_reset();
    for (int i = 0; i < SQLO_LIVE_MAX; i++) {
        char name[32];
        snprintf(name, sizeof name, "cap%d.db", i);
        CHECK(open_file(name, err, sizeof err) == i, "open %d: %s", i, err);
    }
    CHECK(A.nLive == SQLO_LIVE_MAX, "the cap is %d (n=%d)", SQLO_LIVE_MAX, A.nLive);

    go_connection_less();
    CHECK(A.curLive == SQLO_LIVE_NONE, "the front tab is on the none-slot");

    /* a ninth connection is refused - and the refusal is the cap's, not a slot
       past the end of the array that would let the tenth through */
    int slot = open_file("over.db", err, sizeof err);
    CHECK(slot == -1, "a ninth connection is refused (%d)", slot);
    CHECK(err[0] != 0, "and the refusal says why: %s", err);
    CHECK(A.nLive == SQLO_LIVE_MAX, "and the cap holds (n=%d)", A.nLive);
    CHECK(!A.live[SQLO_LIVE_NONE].db.connected, "the none-slot is still empty");
}

/* ------------------------------------- the replace rule still works, and the
   stored record keeps no password: what a live slot holds is what a core dump
   of a long-lived session would find */
static void test_replace_and_scrub(void) {
    char err[NG_MSG_MAX] = "";
    app_reset();
    /* a connection opened with a password in it: sqlite never spends it, and
       the record must not keep it either (dat_db_open zeroes the copy) */
    dat_conninfo ci;
    dat_conninfo_default(&ci);
    ci.kind = DB_SQLITE;
    snprintf(ci.file, sizeof ci.file, "test_live_scratch/pw.db");
    snprintf(ci.password, sizeof ci.password, "hunter2");
    CHECK(ui_live_open(&A, &ci, err, sizeof err) == 0, "open: %s", err);
    CHECK(A.live[0].db.connected, "and the connection is connected");
    CHECK(A.live[0].db.ci.password[0] == 0, "the live record keeps no password");

    /* a second file is a different place: its own slot */
    CHECK(open_file("mem.db", err, sizeof err) == 1, "the second file takes the spare slot: %s", err);
    CHECK(A.nLive == 2 && A.curLive == 1, "two are open, the editor on the new one");

    /* a file already open is that connection, not a second one: two trees saying
       the same file cannot be told apart, so the connect lands on the one that
       is open - the rule the none-slot guard sits beside */
    CHECK(open_file("mem.db", err, sizeof err) == 1, "the second open of the same file: %s", err);
    CHECK(A.nLive == 2, "the pair is one connection (n=%d)", A.nLive);
    CHECK(A.curLive == 1, "and it is in the same slot");
    CHECK(A.live[1].db.ci.password[0] == 0, "and the record keeps no password");
}

/* ------------------------------------- the find bar's button handler: the
   bar's three buttons are built with tagIdx 0..2, and the handler indexes its
   action table with that index. A node reusing the handler with any other
   index must read nothing past the table - on a session with no search term
   the three real buttons each raise the bar (the no-term branch every one of
   them shares), which is what a fired action looks like here; an index outside
   the table must leave the session untouched. */
static void test_findbtn_bound(void) {
    ui_vm node;
    app_reset();
    memset(&node, 0, sizeof node);
    node.tag = &A;
    node.tagIdx = 3;                  /* one past the table's end */
    ui_click_findbtn(&node, 0, 0, 1);
    CHECK(!A.findActive, "tagIdx 3 fires nothing");
    node.tagIdx = -1;
    ui_click_findbtn(&node, 0, 0, 1);
    CHECK(!A.findActive, "tagIdx -1 fires nothing");
    for (int idx = 0; idx < 3; idx++) {
        node.tagIdx = idx;
        A.findActive = 0;
        A.focus = 0;
        ui_click_findbtn(&node, 0, 0, 1);
        CHECK(A.findActive && A.focus == UI_FOCUS_FIND,
              "tagIdx %d still fires its action", idx);
    }
}

/* --------------------------------------------- the linter's catalog wiring:
   the schema rules read the connection's tree through the tab that rides it,
   and the tree is freed or rebuilt underneath them. A tab made before the tree
   is loaded carries NULL until the build; a rebuild re-points every tab at the
   new root; a freed tree or a closed connection clears the pointer - the
   completion popup's rule, for the editor. A stale root here is a dangling
   pointer the linter would read on the next recalc. */
static void test_lint_catalog_wiring(void) {
    char err[NG_MSG_MAX] = "";
    app_reset();
    /* a tab made before the tree is loaded carries no catalog */
    CHECK(open_file("lint.db", err, sizeof err) == 0, "open: %s", err);
    int tab = ui_new_tab(&A, NULL);
    CHECK(tab == 0 && A.nTab == 1, "the tab is made (%d)", tab);
    CHECK(A.live[0].root == NULL, "no tree yet: the connection has none");
    CHECK(A.tab[0].ed.lintCatalog == NULL, "and the tab carries no catalog");

    /* the tree arrives: the build's sync hands it to the tab */
    ui_tree_build(&A, 0, NULL, NULL);
    CHECK(A.live[0].root != NULL, "the tree is built");
    CHECK(A.tab[0].ed.lintCatalog == A.live[0].root, "the tab carries the connection's tree");

    /* the rebuild: new objects under the same slot - the tab follows the new
       root, and the move marks the editor dirty so the rules re-run. The new
       root is NOT compared by address: free-then-alloc of the same size may
       hand back the same block (macOS's allocator does), and the contract is
       the tab following the slot's live root, not the address moving. */
    A.tab[0].ed.dirty = 0;
    ui_tree_build(&A, 0, NULL, NULL);
    CHECK(A.live[0].root != NULL, "the rebuild left a root");
    CHECK(A.tab[0].ed.lintCatalog == A.live[0].root, "the tab follows to the new root");
    CHECK(A.tab[0].ed.dirty, "re-pointing marked the editor dirty");

    /* the free: the pointer goes with the tree - the popup's rule */
    ui_tree_free(&A);
    CHECK(A.live[0].root == NULL, "the tree is freed");
    CHECK(A.tab[0].ed.lintCatalog == NULL, "tree freed: the linter's pointer is cleared");

    /* a tab that rides no connection carries nothing */
    ui_tree_build(&A, 0, NULL, NULL);
    A.tab[0].live = -1;
    ui_lint_sync(&A);
    CHECK(A.tab[0].ed.lintCatalog == NULL, "a connection-less tab carries no catalog");

    /* the close: the connection goes and the tab that rode it rides nothing */
    A.tab[0].live = 0;
    ui_lint_sync(&A);
    CHECK(A.tab[0].ed.lintCatalog == A.live[0].root, "re-bound to the tree");
    ui_live_close(&A, 0);
    CHECK(A.tab[0].live == -1, "the tab rides nothing now");
    CHECK(A.tab[0].ed.lintCatalog == NULL, "closed connection: the catalog is cleared");

    /* the tab array ui_new_tab allocated goes with it, editor and all: an
       unclosed malloc is a leak the sanitizer suite would name */
    sqlo_ed_free(&A.tab[0].ed);
    free(A.tab); A.tab = NULL; A.nTab = A.capTab = 0;
}

int main(void) {
    mkdir("test_live_scratch", 0777);   /* sqlite creates the file, not the folder */
    test_none_slot_not_taken();
    test_cap_held();
    test_replace_and_scrub();
    test_findbtn_bound();
    test_lint_catalog_wiring();
    app_reset();
    /* the scratch folder goes away with the files in it: a run that leaves one
       behind is a run that reads yesterday's databases tomorrow */
    remove("test_live_scratch/one.db");
    remove("test_live_scratch/two.db");
    remove("test_live_scratch/pw.db");
    remove("test_live_scratch/mem.db");
    remove("test_live_scratch/over.db");
    remove("test_live_scratch/lint.db");
    for (int i = 0; i < SQLO_LIVE_MAX; i++) {
        char name[48];
        snprintf(name, sizeof name, "test_live_scratch/cap%d.db", i);
        remove(name);
    }
    rmdir("test_live_scratch");
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}