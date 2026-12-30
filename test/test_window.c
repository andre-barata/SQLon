/* SQLon - tests for window.ini: the remembered position, size and the two
   splitter positions must survive the trip out to the config file and back,
   a record the program did not write must be refused or ignored quietly, and
   a remembered rect must be clamped into the work area or dropped - never
   handed to the layout below the floor ui_resize itself holds (the contract
   test/test_resize.c names). The round trip goes through the real config
   folder with SQLO_CONFIG_DIR pointing a scratch dir at the test, the way
   test_conn.c does, so the file layer - dat_file_read/dat_file_replace and
   the folder they answer to - is exercised, not mocked. */
#include <stdio.h>
#include <string.h>
#define SQLO_HOST_IMPL   /* the host.h implementations ui.h's headers name; as test_resize */
#include "ng_common.h"
#include "ng_config.h"
#include "host.h"
#include "ui.h"
#include "ui_window.h"

/* the two clipboard hooks ui.h takes from a host: this suite never cuts or copies */
char* sqlo_clip_paste(void) { return NULL; }
void sqlo_clip_copy(const char* t) { (void)t; }

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

/* ------------------------------------------ the text round trip, no file -- */
static void test_serialize_parse_roundtrip(void) {
    ui_winrec r, back;
    char text[NG_WIN_FILE_MAX];

    /* the whole record: a rect on a second monitor to the left of the primary
       (negative x - a real place windows live), both splitters dragged */
    memset(&r, 0, sizeof r);
    r.haveRect = 1; r.x = -1920; r.y = 108; r.w = 1280; r.h = 800;
    r.haveSplits = 1; r.explorerW = 420; r.resultsH = 332; r.resultsSet = 1;
    int n = ui_win_serialize(&r, text, (int)sizeof text);
    CHECK(n > 0, "the record serializes (%d bytes)", n);
    CHECK(ui_win_parse(text, &back, NULL, 0) == 0, "and parses back clean");
    CHECK(back.haveRect && back.x == -1920 && back.y == 108 &&
          back.w == 1280 && back.h == 800,
          "the rect comes back the same (%d,%d %dx%d)", back.x, back.y, back.w, back.h);
    CHECK(back.haveSplits && back.explorerW == 420 && back.resultsH == 332 &&
          back.resultsSet == 1,
          "the splits come back the same (%d/%d set=%d)", back.explorerW, back.resultsH, back.resultsSet);

    /* the halves are independent: splits without a rect, rect without splits */
    memset(&r, 0, sizeof r);
    r.haveSplits = 1; r.explorerW = 280; r.resultsH = 250; r.resultsSet = 0;
    n = ui_win_serialize(&r, text, (int)sizeof text);
    CHECK(n > 0 && ui_win_parse(text, &back, NULL, 0) == 0, "a splits-only record round trips");
    CHECK(!back.haveRect && back.haveSplits && back.explorerW == 280 &&
          back.resultsH == 250 && back.resultsSet == 0,
          "and keeps its halves apart (%d/%d set=%d)", back.explorerW, back.resultsH, back.resultsSet);

    /* a buffer too small refuses the write - and the text is not cut */
    char tiny[16];
    CHECK(ui_win_serialize(&r, tiny, (int)sizeof tiny) == -1,
          "a buffer too small refuses the serialize");
}

/* ------------------------------------------------- the file, read and back -- */
static void test_file_roundtrip(void) {
    ui_winrec r, back;
    char text[NG_WIN_FILE_MAX];
    char dir[NG_PATH_MAX], file[NG_PATH_MAX];
    char why[NG_MSG_MAX] = "";

    /* a first run has no file: that is answer 2, not a failure */
    setenv("SQLO_CONFIG_DIR", "test_window_scratch", 1);
    CHECK(dat_config_file(file, (int)sizeof file, "window.ini") == 0 &&
          !strcmp(file, "test_window_scratch/window.ini"),
          "the file answers to the config folder: '%s'", file);
    int rcm = ui_win_load(file, &back, why, (int)sizeof why);
    CHECK(rcm == 2, "a missing file is 'no file', not a failure (%d)", rcm);

    memset(&r, 0, sizeof r);
    r.haveRect = 1; r.x = 60; r.y = 60; r.w = 1280; r.h = 800;
    r.haveSplits = 1; r.explorerW = 420; r.resultsH = 332; r.resultsSet = 1;
    CHECK(ui_win_save(file, &r, text, (int)sizeof text, why, (int)sizeof why) == 0,
          "saving to the config folder: %s", why);
    CHECK(dat_config_dir(dir, (int)sizeof dir) == 0 && !strcmp(dir, "test_window_scratch"),
          "SQLO_CONFIG_DIR decides the folder: '%s'", dir);
    CHECK(ui_win_load(file, &back, why, (int)sizeof why) == 0, "and loading it back: %s", why);
    CHECK(back.haveRect && back.x == 60 && back.y == 60 && back.w == 1280 && back.h == 800 &&
          back.haveSplits && back.explorerW == 420 && back.resultsH == 332 && back.resultsSet == 1,
          "the whole record comes back off the disk (%d,%d %dx%d %d/%d set=%d)",
          back.x, back.y, back.w, back.h, back.explorerW, back.resultsH, back.resultsSet);

    /* a refusal leaves the old file alone: half a window record is worse */
    char tiny[16];
    CHECK(ui_win_save(file, &r, tiny, (int)sizeof tiny, why, (int)sizeof why) == -1,
          "a buffer too small refuses the write");
    CHECK(ui_win_load(file, &back, why, (int)sizeof why) == 0 && back.w == 1280,
          "and the file that was there is still there");

    /* the file is the format it claims: a header comment, a section, key=value */
    char probe[NG_WIN_FILE_MAX];
    int used = 0;
    CHECK(dat_file_read(file, probe, (int)sizeof probe, &used) == 0 && used > 0, "the file reads back");
    CHECK(!strncmp(probe, "#", 1), "it opens with a comment header");
    CHECK(strstr(probe, "[window]") != NULL, "it carries its one section header");
    CHECK(strstr(probe, "x=60\n") != NULL && strstr(probe, "explorerW=420\n") != NULL,
          "and writes the keys a person would look for");

    unsetenv("SQLO_CONFIG_DIR");
    remove(file);
    rmdir("test_window_scratch");
}

/* ------------------------------------------- what a record may not say -- */
static void test_parse_refusals(void) {
    ui_winrec r;
    char why[NG_MSG_MAX];

    CHECK(ui_win_parse("", &r, why, (int)sizeof why) == 2, "nothing to read is 'no file'");
    CHECK(ui_win_parse("# just a comment\n", &r, why, (int)sizeof why) == 0 &&
          !r.haveRect && !r.haveSplits,
          "a comment-only file is understood and remembers nothing");

    CHECK(ui_win_parse("this line is not a pair\n", &r, why, (int)sizeof why) == 1 &&
          why[0], "a keyless line is said out loud");
    CHECK(ui_win_parse("w=wide\n", &r, why, (int)sizeof why) == 1 && !r.haveRect,
          "a value that is not a number is refused (%s)", why);
    CHECK(ui_win_parse("x=1\ny=2\n", &r, why, (int)sizeof why) == 0 && !r.haveRect,
          "a rect missing its w/h remembers nothing, silently");
    CHECK(ui_win_parse("w=1280\nh=800\nx=60\n", &r, why, (int)sizeof why) == 0 && !r.haveRect,
          "and a rect missing y remembers nothing either");
    CHECK(ui_win_parse("w=-5\nh=800\nx=0\ny=0\n", &r, why, (int)sizeof why) == 0 && !r.haveRect,
          "a non-positive size is no rect, silently");
    CHECK(ui_win_parse("explorerW=420\n", &r, why, (int)sizeof why) == 0 && !r.haveSplits,
          "one splitter key without the other remembers nothing");

    /* a key from a later version is skipped, not refused */
    CHECK(ui_win_parse("[window]\nx=60\ny=60\nw=1280\nh=800\nfromTheFuture=9\n",
                       &r, why, (int)sizeof why) == 0 && r.haveRect && r.w == 1280,
          "an unknown key is skipped and the record still lands");
}

/* --------------------------------------- the clamp into the work area -- */
static void test_clamp(void) {
    ui_winrec r;

    /* a rect inside the area is the rect */
    memset(&r, 0, sizeof r);
    r.haveRect = 1; r.x = 60; r.y = 60; r.w = 1280; r.h = 800;
    CHECK(ui_win_clamp(&r, 0, 0, 1920, 1080) == 0 &&
          r.x == 60 && r.y == 60 && r.w == 1280 && r.h == 800,
          "a rect that fits is left alone (%d,%d %dx%d)", r.x, r.y, r.w, r.h);

    /* half off the edge: pulled fully back inside */
    memset(&r, 0, sizeof r);
    r.haveRect = 1; r.x = 1900; r.y = 1000; r.w = 200; r.h = 200;
    CHECK(ui_win_clamp(&r, 0, 0, 1920, 1080) == 0 &&
          r.x == 1720 && r.y == 880,
          "a rect over the edge is clamped inside (%d,%d)", r.x, r.y);

    /* a remembered position on a monitor that is gone: clamped into the area
       the host asked for, never dropped into a hole */
    memset(&r, 0, sizeof r);
    r.haveRect = 1; r.x = -5000; r.y = -5000; r.w = 640; r.h = 480;
    CHECK(ui_win_clamp(&r, 0, 0, 1920, 1080) == 0 && r.x == 0 && r.y == 0,
          "a rect off every edge is pulled to the corner (%d,%d)", r.x, r.y);

    /* the floors ui_resize holds: below them there is no window to remember */
    memset(&r, 0, sizeof r);
    r.haveRect = 1; r.x = 0; r.y = 0; r.w = 199; r.h = 800;
    CHECK(ui_win_clamp(&r, 0, 0, 1920, 1080) == -1, "a width below the floor is dropped");
    memset(&r, 0, sizeof r);
    r.haveRect = 1; r.x = 0; r.y = 0; r.w = 1280; r.h = 199;
    CHECK(ui_win_clamp(&r, 0, 0, 1920, 1080) == -1, "a height below the floor is dropped");
    CHECK(ui_win_clamp(&r, 0, 0, 100, 100) == -1, "a work area too small for any window is refused");

    /* bigger than the area: the area's size, position clamped */
    memset(&r, 0, sizeof r);
    r.haveRect = 1; r.x = 10; r.y = 10; r.w = 3000; r.h = 2000;
    CHECK(ui_win_clamp(&r, 0, 0, 1920, 1080) == 0 && r.w == 1920 && r.h == 1080 &&
          r.x == 0 && r.y == 0,
          "a rect bigger than the area becomes the area (%dx%d)", r.w, r.h);
}

/* ------------------------- the splits land under the contract that owns them -- */
/* ui_resize holds the explorer's and results' floors and ceilings; a loaded
   record must be clamped by it, not trusted - and resultsSet=0 must still
   mean the proportional default. The same app state test_resize.c builds. */
static sqlo_app A;
static void app_init(int w, int h) {
    memset(&A, 0, sizeof A);
    A.w = w; A.h = h;
    A.explorerW = 280;
    A.resultsH = ng_max((h - NG_MENUBAR_H - NG_TOOLBAR_H - NG_STATUSBAR_H - NG_TABBAR_H) / 3, 120);
    A.resultsSet = 0;
}

static void test_splits_land_under_ui_resize(void) {
    ui_winrec r;
    char text[NG_WIN_FILE_MAX];

    /* the full trip: a record with dragged splits, parsed and applied */
    memset(&r, 0, sizeof r);
    r.haveSplits = 1; r.explorerW = 420; r.resultsH = 332; r.resultsSet = 1;
    CHECK(ui_win_serialize(&r, text, (int)sizeof text) > 0, "the splits serialize");

    app_init(1280, 800);
    CHECK(ui_win_parse(text, &r, NULL, 0) == 0, "and parse");
    A.explorerW = r.explorerW; A.resultsH = r.resultsH; A.resultsSet = r.resultsSet;
    ui_resize(&A, 1280, 800);
    CHECK(A.explorerW == 420 && A.resultsH == 332 && A.resultsSet == 1,
          "a roomy window keeps the dragged splits (%d/%d)", A.explorerW, A.resultsH);

    /* a real small window still clamps them, the way it always did */
    ui_resize(&A, 500, 800);
    CHECK(A.explorerW == 160, "a 500px window still clamps the explorer (%d)", A.explorerW);

    /* resultsSet absent means the proportional default, whatever the record said */
    CHECK(ui_win_serialize(&(ui_winrec){ .haveSplits = 1, .explorerW = 300, .resultsH = 999 },
                           text, (int)sizeof text) > 0, "a default-splits record serializes");
    app_init(1280, 800);
    CHECK(ui_win_parse(text, &r, NULL, 0) == 0 && r.resultsSet == 0, "resultsSet reads as 0 when absent");
    A.explorerW = r.explorerW; A.resultsH = r.resultsH; A.resultsSet = r.resultsSet;
    ui_resize(&A, 1280, 800);
    CHECK(A.resultsH == ng_max((800 - NG_MENUBAR_H - NG_TOOLBAR_H - NG_STATUSBAR_H - NG_TABBAR_H) / 3, 120),
          "and the results panel goes back to its fraction (%d)", A.resultsH);
}

int main(void) {
    test_serialize_parse_roundtrip();
    test_file_roundtrip();
    test_parse_refusals();
    test_clamp();
    test_splits_land_under_ui_resize();
    printf("%s: %d checks, %d failures\n", fails ? "FAIL" : "ok", checks, fails);
    return fails ? 1 : 0;
}