/* SQLon - tests for the host layer's file plumbing: UTF-8 <-> UTF-16, the
   path helpers, and the one place the program talks to the C library's file open.
   These decide whether a file called 日本語.sql can be saved at all, and none of
   them is visible in a screenshot - the failure mode is "the file is not there".

   The Windows branch of dat_file_open cannot run here, so the conversion it
   depends on is tested directly, codepoint by codepoint; the same helpers are
   exercised against the real file system on this platform. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>

#define SQLO_HOST_IMPL
#include "host.h"

/* this platform's path separator, as a string literal so it can be
   concatenated into an expected path */
#ifdef _WIN32
#define SEPSTR "\\"
#else
#define SEPSTR "/"
#endif

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---------------------------------------------------------------- utf <-> */
static void test_convert(void) {
    unsigned short w[64];
    char u[256];
    unsigned cp;

    /* the decoder's arithmetic, one case per branch */
    struct { const char* in; unsigned cp; int bytes; } dec[] = {
        {"A",            'A',      1},
        {"\xc3\xa9",     0xE9,     2},   /* é */
        {"\xe2\x88\x92", 0x2212,   3},   /* − */
        {"\xe6\x97\xa5", 0x65E5,   3},   /* 日 */
        {"\xf0\x9f\x92\xa9", 0x1F4A9, 4},/* 💩 */
    };
    for (unsigned i = 0; i < sizeof(dec)/sizeof(dec[0]); i++) {
        CHECK(dat_utf8_next(dec[i].in, &cp) == dec[i].bytes && cp == dec[i].cp,
              "decode %s: got cp=%x", dec[i].in, cp);
    }

    /* every kind of bad byte sequence becomes U+FFFD and consumes one byte, so
       a truncated file cannot make the decoder read past the NUL */
    struct { const char* in; const char* why; } bad[] = {
        {"\x80",       "stray continuation"},
        {"\xc3",       "truncated 2-byte"},
        {"\xe6\x97",   "truncated 3-byte"},
        {"\xc0\xaf",   "over-long '/'"},
        {"\xed\xa0\x80", "surrogate D800"},
        {"\xf4\x90\x80\x80", "past U+10FFFF"},
    };
    for (unsigned i = 0; i < sizeof(bad)/sizeof(bad[0]); i++) {
        CHECK(dat_utf8_next(bad[i].in, &cp) == 1 && cp == 0xFFFD,
              "decode %s (%s): got cp=%x", bad[i].in, bad[i].why, cp);
    }

    CHECK(dat_utf8_next("", &cp) == 0, "decode of an empty string consumes nothing");

    /* UTF-8 -> UTF-16, including the surrogate pair for an astral codepoint */
    int n = dat_utf8_to_utf16("a", w, 64);
    CHECK(n == 1 && w[0] == 'a', "ascii to utf16");
    n = dat_utf8_to_utf16("\xe2\x88\x92", w, 64);
    CHECK(n == 1 && w[0] == 0x2212, "U+2212 is one unit");
    n = dat_utf8_to_utf16("\xf0\x9f\x92\xa9", w, 64);
    CHECK(n == 2 && w[0] == 0xD83D && w[1] == 0xDCA9, "U+1F4A9 is a pair, got %04x %04x", w[0], w[1]);
    n = dat_utf8_to_utf16("data/\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.db", w, 64);
    CHECK(n == 11 && w[5] == 0x65E5 && w[6] == 0x672C && w[7] == 0x8A9E,
          "a non-ASCII file name converts, got n=%d", n);

    /* a destination that is too small returns what fitted, never overruns: the
       caller's buffer is fixed and the render path has no allocator to grow it */
    n = dat_utf8_to_utf16("\xf0\x9f\x92\xa9\xf0\x9f\x92\xa9", w, 1);
    CHECK(n == 0, "no room for a pair writes nothing, got %d", n);
    n = dat_utf8_to_utf16("\xe2\x88\x92\xf0\x9f\x92\xa9", w, 2);   /* room for one unit only */
    CHECK(n == 1 && w[0] == 0x2212, "half a pair is not written, got %d", n);

    /* and back again. Round-tripping is what the dialog's answer depends on. */
    const char* cases[] = { "plain.sql", "a/b\\c.sql", "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.sql",
                            "\xf0\x9f\x92\xa9.sql", "" };
    for (unsigned i = 0; i < sizeof(cases)/sizeof(cases[0]); i++) {
        int wn = dat_utf8_to_utf16(cases[i], w, 64);
        w[wn] = 0;                       /* the UTF-16 form is NUL-terminated,
                                            which is what the dialog hands back */
        dat_utf16_to_utf8(w, u, sizeof u);
        CHECK(!strcmp(u, cases[i]), "round trip \"%s\" -> \"%s\" (n=%d)", cases[i], u, wn);
    }

    /* an unpaired surrogate is an error in the dialog's answer, not a character:
       it must not smuggle a codepoint that UTF-8 forbids */
    w[0] = 0xD800; w[1] = 0;
    dat_utf16_to_utf8(w, u, sizeof u);
    CHECK((unsigned char)u[0] == 0xEF && (unsigned char)u[1] == 0xBF && (unsigned char)u[2] == 0xBD,
          "an unpaired surrogate becomes U+FFFD, got %02x", (unsigned char)u[0]);

    /* a conversion that would not fit is a refusal, not a shortened path: half a
       name points at a different file, and a caller that only looks at the return
       value cannot tell a truncation from an answer */
    char small[8]; small[0] = 'x';
    int wrote = dat_utf16_to_utf8(w, small, 3);   /* no room for U+FFFD at all */
    CHECK(wrote == -1, "a buffer too small for U+FFFD says so, got %d", wrote);
    CHECK(small[0] == 0, "and leaves nothing behind that could be read as a name");
    wrote = dat_utf16_to_utf8(w, small, 4);
    CHECK(wrote == 3 && (unsigned char)small[3] == 0, "with room it writes 3 bytes and a NUL, got %d", wrote);
    static const unsigned short empty[1] = { 0 };
    CHECK(dat_utf16_to_utf8(empty, small, sizeof small) == 0, "an empty UTF-16 string is empty");
}

/* ------------------------------------------------------------------ paths - */
static void test_paths(void) {
    char out[128];

    struct { const char* in; const char* base; const char* stem; const char* dir; } p[] = {
        {"build/out.sql",              "out.sql",     "out",     "build"},
        {"C:\\Users\\a\\My Query.sql", "My Query.sql","My Query","C:\\Users\\a"},
        {"note",                       "note",        "note",    ""},
        {"dir/",                       "",            "",        "dir"},
        {".gitignore",                 ".gitignore",  ".gitignore", ""},
        {"a.b.c.sql",                  "a.b.c.sql",   "a.b.c",   ""},
        {"/x.sql",                     "x.sql",       "x",       ""},
    };
    char a[128], b[128];
    for (unsigned i = 0; i < sizeof(p)/sizeof(p[0]); i++) {
        ng_path_base(p[i].in, a, sizeof a);
        CHECK(!strcmp(a, p[i].base), "base(\"%s\") = \"%s\", want \"%s\"", p[i].in, a, p[i].base);
        ng_stem(a, b, sizeof b);   /* never the same buffer as its input:
                                        snprintf with source and destination
                                        overlapping is not defined */
        CHECK(!strcmp(b, p[i].stem), "stem(\"%s\") = \"%s\", want \"%s\"", p[i].in, b, p[i].stem);
        dat_path_dir(p[i].in, out, sizeof out);
        CHECK(!strcmp(out, p[i].dir), "dir(\"%s\") = \"%s\", want \"%s\"", p[i].in, out, p[i].dir);
    }

    dat_path_join("build", "x.sql", out, sizeof out);
    CHECK(!strcmp(out, "build" SEPSTR "x.sql"), "a dir with no separator gets this platform's: \"%s\"", out);
    dat_path_join("a/b", "x.sql", out, sizeof out);
    CHECK(!strcmp(out, "a/b/x.sql"), "join follows a posix dir: \"%s\"", out);
    dat_path_join("C:\\Users\\a", "x.sql", out, sizeof out);
    CHECK(!strcmp(out, "C:\\Users\\a\\x.sql"), "join follows a windows dir: \"%s\"", out);
    dat_path_join("C:\\a", "\\x.sql", out, sizeof out);
    CHECK(!strcmp(out, "C:\\a\\x.sql"), "join keeps the syntax that was used: \"%s\"", out);
    dat_path_join("build/", "x.sql", out, sizeof out);
    CHECK(!strcmp(out, "build/x.sql"), "join does not double the separator: \"%s\"", out);
    dat_path_join("", "x.sql", out, sizeof out);
    CHECK(!strcmp(out, "x.sql"), "join with no dir is the name: \"%s\"", out);
    dat_path_join("/", "x.sql", out, sizeof out);
    CHECK(!strcmp(out, "/x.sql"), "join keeps a root: \"%s\"", out);
}

/* ------------------------------------------------------------------- file - */
/* Deleting and stat-ing a name the C library has to interpret: on Windows the
   plain remove()/stat() entries are the ANSI ones, so they see a mangled UTF-8
   name and work on the wrong file - or none. The app goes through dat_file_open,
   which converts first; the test must follow the same rule or fail on a
   limitation of its own helpers. */
static void remove_named(const char* path) {
#ifdef _WIN32
    wchar_t w[NG_PATH_MAX];
    if (dat_utf8_to_utf16(path, (unsigned short*)w, (int)sizeof w) >= 0) _wremove(w);
#else
    remove(path);
#endif
}
static int exists_named(const char* path) {
    FILE* f = dat_file_open(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

static void test_file(void) {
    const char* path = "test_host_\xc3\xa9\xc3\xa8.txt";   /* éè: the file name is the test */
    const char* text = "SELECT 1;\nSELECT 2;\n";           /* \n must stay \n in the bytes */
    char buf[128];
    int used = 0;

    remove_named(path);
    CHECK(dat_file_write(path, text, strlen(text)) == 0, "write a non-ASCII path");
    CHECK(exists_named(path), "the file exists under the name it was given");

    CHECK(dat_file_read(path, buf, sizeof buf, &used) == 0, "read it back");
    CHECK(used == (int)strlen(text) && !memcmp(buf, text, used), "the bytes are the bytes");
    /* text mode on Windows would turn every \n into \r\n and every read would
       be two bytes longer than the write */
    CHECK(!strchr(buf, '\r'), "no carriage returns crept in");

    /* a read into a small buffer truncates at the limit and says how much */
    char tiny[8];
    CHECK(dat_file_read(path, tiny, sizeof tiny, &used) == 0, "read into 8 bytes");
    CHECK(used == 7 && tiny[7] == 0, "truncated at cap-1 with a NUL, got %d", used);

    /* a NUL inside the file stays a byte, and used counts it: the editor's
       length is not strlen of the document */
    const char* bin = "ab\0cd";
    CHECK(dat_file_write(path, bin, 5) == 0, "write a NUL byte");
    CHECK(dat_file_read(path, buf, sizeof buf, &used) == 0 && used == 5,
          "read back 5 bytes with an embedded NUL, got %d", used);
    CHECK(buf[2] == 0 && buf[3] == 'c', "the NUL is still there");

    remove_named(path);
    CHECK(dat_file_read(path, buf, sizeof buf, &used) != 0, "a missing file is reported, not empty");
    CHECK(dat_file_read("/no/such/dir/x", buf, sizeof buf, &used) != 0, "a missing directory is reported");

    /* writing over an existing file replaces it rather than appending: a Save
       twice must not double the query */
    CHECK(dat_file_write(path, text, strlen(text)) == 0, "write again");
    CHECK(dat_file_read(path, buf, sizeof buf, &used) == 0 && used == (int)strlen(text),
          "the second write replaced the first, got %d bytes", used);
    remove_named(path);
}

/* a path longer than the buffer is refused rather than silently clipped into a
   different file name */
static const char deep2utf8[] = "abcdefg";
static void test_long(void) {
    char deep[NG_PATH_MAX + 64];
    memset(deep, 'a', sizeof deep - 1);
    deep[sizeof deep - 1] = 0;
    char out[NG_PATH_MAX];
    /* the path helpers must not run off either */
    ng_path_base(deep, out, sizeof out);
    CHECK(strlen(out) == NG_PATH_MAX - 1, "base clips into the buffer, got %d", (int)strlen(out));
    CHECK(out[NG_PATH_MAX - 1] == 0, "the clipped name is terminated");
    static const unsigned short one[1] = { 0 };
    CHECK(dat_utf16_to_utf8(one, out, 0) == 0, "a zero-size destination writes nothing");

    /* the whole name, or none of it. 400 code units will not fit in NG_PATH_MAX
       bytes however they are encoded, so this is the dialog's "the user picked a
       path we cannot hold" case. */
    static unsigned short wide[NG_PATH_MAX + 40];
    for (int i = 0; i < NG_PATH_MAX + 39; i++) wide[i] = (unsigned short)'a';
    wide[NG_PATH_MAX + 39] = 0;
    memset(out, 'z', sizeof out);
    CHECK(dat_utf16_to_utf8(wide, out, (int)sizeof out) == -1,
          "a name wider than the buffer is refused, not clipped");
    CHECK(out[0] == 0, "a refused conversion leaves an empty buffer, got '%c'", out[0]);

    /* the UTF-16 form is terminated by the converter: every caller hands the
       buffer to _wfopen or OPENFILENAMEW, which read until they find a zero, and a
       stack buffer with no zero in it is not a short path but the next variable */
    unsigned short w[64];
    int nw = dat_utf8_to_utf16("caf\xc3\xa9.sql", w, 64);   /* c a f U+E9 . s q l */
    CHECK(nw == 8 && w[nw] == 0, "the wide form is NUL-terminated by the converter, got n=%d", nw);
    nw = dat_utf8_to_utf16(deep2utf8, w, 4);          /* 7 characters, room for 3 */
    CHECK(nw == 3 && w[nw] == 0, "a clipped wide conversion still ends, got n=%d", nw);
}

/* The command line, as UTF-8. On Windows it is read from the wide command line
   rather than argv (argv there is the ANSI code page); the wide case is exercised
   by running the built program under wine, not here - what this checks is that
   the argument table is built, the strings survive, and too many arguments is a
   refusal. */
static void test_argv(void) {
    static char store[SQLO_ARGV_MAX][NG_PATH_MAX];
    char* out[SQLO_ARGV_MAX];
    char* fake[] = { (char*)"sqlon", (char*)"orders.sql", (char*)"caf\xc3\xa9.sql" };

#ifdef _WIN32
    /* The capacity question must be asked of the real command line here: on Windows
       sqlo_host_argv ignores argv[] and re-reads the wide one, so three fake names
       are not three names. Under wine this program is that line, leaving "no room
       at all" as the only refusal this harness can provoke. */
    CHECK(sqlo_host_argv(3, fake, store, out, 0) == -1, "no room at all is a refusal");
#else
    CHECK(sqlo_host_argv(3, fake, store, out, 2) == -1, "more arguments than fit is a refusal");
    CHECK(sqlo_host_argv(3, fake, store, out, 0) == -1, "no room at all is a refusal");
#endif

    int n = sqlo_host_argv(3, fake, store, out, SQLO_ARGV_MAX);
#ifdef _WIN32
    CHECK(n >= 1, "the wide command line is read, got %d arguments", n);
    for (int i = 0; i < n; i++) CHECK(out[i] == store[i], "argument %d points into the store", i);
#else
    CHECK(n == 3, "every argument comes back, got %d", n);
    CHECK(!strcmp(out[0], "sqlon"), "the program names itself: %s", out[0]);
    CHECK(!strcmp(out[1], "orders.sql"), "a plain name is untouched: %s", out[1]);
    CHECK(!strcmp(out[2], "caf\xc3\xa9.sql"), "a UTF-8 name is untouched: %s", out[2]);
    CHECK(out[2] == fake[2], "on a UTF-8 system the bytes are handed through, not copied");
#endif
}

/* ------------------------------------------------- the same file, spelled twice -- */
/* Two tabs on one file is a data-loss shape: whichever saves last wins, and the
   other tab goes stale without saying anything. The rule that stops it compares
   the files two names answer to rather than the bytes typed, so the folding is
   pinned here - including the one case it deliberately does not fold. */
static void test_path_same(void) {
    struct { const char* a, *b; int same; } t[] = {
        {"build/files/x.sql", "build/files/x.sql",   1},
        {"build/files/x.sql", "build/./files/x.sql", 1},
        {"build/files/x.sql", "build/files/sub/../x.sql", 1},
        {"build/files/x.sql", "build//files/x.sql",  1},
        {"build/files/x.sql", "build/files/x.sql/",  1},
        {"build/files",       "build/files/",        1},
        {"build/files/x.sql", "build/files/y.sql",   0},
        {"build/files/x.sql", "build/other/x.sql",   0},
        {"build/files/x.sql", "build/filesx.sql",    0},
        {"build/files/x.sql", "build/files/x.sql2",  0},
        {"x.sql",             ".",                   0},   /* "." is the working directory */
        {"",                  "x.sql",               0},
        {"x.sql",             "",                    0},
        {".",                 ".",                   1},
    };
    for (unsigned i = 0; i < sizeof(t)/sizeof(t[0]); i++) {
        int got = dat_path_same(t[i].a, t[i].b);
        CHECK(got == t[i].same, "same(\"%s\", \"%s\") = %d, want %d", t[i].a, t[i].b, got, t[i].same);
    }
#ifdef _WIN32
    /* The two things only Windows has to fold: the case, and a separator that
       leans the other way when the picker names the file rather than the person. */
    CHECK(dat_path_same("C:\\Dir\\X.SQL", "c:/dir/x.sql"),
          "Windows folds case and the direction of the separator");
    CHECK(dat_path_same("C:\\a\\..\\b", "C:/b"), "a .. is folded on Windows too");
    CHECK(!dat_path_same("C:\\a\\b", "D:/a/b"), "a different drive is a different file");
#else
    CHECK(dat_path_same("/", "//"), "the root is one directory however it is written");
    CHECK(dat_path_same("/a/../../b", "/b"), "a .. above the root stops at the root");
    CHECK(!dat_path_same("/Build/files/x.sql", "/build/files/x.sql"),
          "this platform has case, and folding it would merge two different files");
#endif

    /* A relative name and the same name written out from the root are one file:
       that is the picker's answer against the command line's - two spellings of
       one file, which a byte-for-byte compare would call two. */
    char cwd[NG_PATH_MAX];
#ifdef _WIN32
    wchar_t wcw[NG_PATH_MAX];
    DWORD w = GetCurrentDirectoryW(NG_PATH_MAX, wcw);
    CHECK(w > 0 && w < NG_PATH_MAX, "the working directory is readable, %lu", (unsigned long)w);
    CHECK(dat_utf16_to_utf8((const unsigned short*)wcw, cwd, sizeof cwd) >= 0,
          "the working directory fits in UTF-8");
#else
    CHECK(getcwd(cwd, sizeof cwd) != NULL, "the working directory is readable");
#endif
    char full[NG_PATH_MAX * 2];
    int clen = (int)strlen(cwd);
    snprintf(full, sizeof full, "%s%sbuild/files/x.sql", cwd, (clen && cwd[clen-1] == SEPSTR[0]) ? "" : SEPSTR);
    CHECK(dat_path_same("build/files/x.sql", full),
          "a relative name and that name written out in full answer to one file: \"%s\"", full);

    /* Too long to hold is a refusal, and a refusal is never read as "the same". */
    static char big[NG_PATH_MAX * 4];
    memset(big, 'a', sizeof big - 1); big[sizeof big - 1] = 0;
    char nb[NG_PATH_MAX];
    CHECK(dat_path_norm(big, nb, (int)sizeof nb) < 0, "a name too long to normalise is refused");
    CHECK(!dat_path_same(big, big), "two names that will not fit are not claimed to be one file");
}

/* ---------------------------------------------------------------- sprites -- */
/* Two sheets, and one rule decides which one an icon comes from. The pixels prove the
   rule holds at the one scale the screenshot session happens to ask about; this states
   it at every scale, including the awkward one in between where the two sheets are
   equally wrong and the nearer one has to be chosen on purpose. */
static void test_sprite_sheet_choice(void) {
    CHECK(!ng_sprites_2x(1.0f), "a 1x display is asked for the 16 px sheet");
    CHECK(!ng_sprites_2x(0.0f), "a display that says nothing is 1x, not 0x");
    CHECK(!ng_sprites_2x(1.4f), "1.4x: an icon is 22 device px, the 16 px sheet is nearer");
    CHECK(ng_sprites_2x(1.5f), "1.5x: an icon is 24 device px, half the 32 px sheet is nearer");
    CHECK(ng_sprites_2x(2.0f), "2x is asked for the 32 px sheet");
    CHECK(ng_sprites_2x(3.0f), "3x is asked for the 32 px sheet too - it is the sheet we have");

    /* the cell is read off the sheet, not assumed: an icon is 16 logical pixels
       whichever sheet it came from, and confusing the two is a 32 px icon in a 16 px row */
    CHECK(NG_ICON_SIZE == 16, "an icon is 16 logical px on screen");
    CHECK(NG_ICON_SHEET_COLS == 8, "both sheets are 8 columns wide");
    CHECK(128 % NG_ICON_SHEET_COLS == 0 && 128 / NG_ICON_SHEET_COLS == NG_ICON_SIZE,
          "the 16 px sheet is 8 cells of %d texels", NG_ICON_SIZE);
    CHECK(256 % NG_ICON_SHEET_COLS == 0 && 256 / NG_ICON_SHEET_COLS == 2 * NG_ICON_SIZE,
          "the 2x sheet is 8 cells of %d texels", 2 * NG_ICON_SIZE);

    /* The titlebar's mark is a pair of full-colour cells, and the same rule
       decides which one it comes from: the deciding number is device pixels.
       At 1.5x the 24-unit mark is 36 device pixels, and the 48 px cell
       minified to those is nearer them than the 24 px cell stretched is. */
    CHECK(NG_TITLE_ICON_SZ == 24, "the titlebar's mark is 24 logical px");
    CHECK(!ng_logo_2x(1.0f), "a 1x display is handed the 24 px mark at 1:1");
    CHECK(!ng_logo_2x(0.0f), "a display that says nothing is 1x, not 0x");
    CHECK(!ng_logo_2x(1.4f), "1.4x: the mark is 33.6 device px, the 24 px cell is nearer");
    CHECK(ng_logo_2x(1.5f), "1.5x: the mark is 36 device px, the 48 px cell minified is nearer");
    CHECK(ng_logo_2x(2.0f), "2x is handed the 48 px mark at 1:1");
    CHECK(ng_logo_2x(3.0f), "3x is handed the 48 px cell too - it is the cell we have");
}

/* ------------------------------------------------- the driver's conf file -- */
/* Two rules, and neither one is about the words in the file: a person who set
   FREETDSCONF themselves is not overwritten, and a file that already says what we
   would write is not written again. Both are checked by asking what the file and the
   environment say afterwards, because that is the state the driver reads. */
static void test_tds_conf(void) {
    const char* path = "test_host_freetds.conf";
    const char* text = "[global]\n\tenable tls v1.1 = yes\n";
    const char* text2 = "[global]\n\tenable tls v1.1 = yes\n\tenable tls v1 = yes\n";
    const char* saved = getenv("FREETDSCONF");
    char saveBuf[512];
    int had = saved && saved[0];
    if (had) snprintf(saveBuf, sizeof saveBuf, "%s", saved);

#ifdef _WIN32
#define SETCONF(v) do { char eq[560]; snprintf(eq, sizeof eq, "FREETDSCONF=%s", (v)); _putenv(eq); } while (0)
#define UNSETCONF() _putenv("FREETDSCONF=")
#else
#define SETCONF(v) setenv("FREETDSCONF", (v), 1)
#define UNSETCONF() unsetenv("FREETDSCONF")
#endif
    remove_named(path);
    UNSETCONF();
    CHECK(sqlo_tds_conf_prepare(path, text, (int)strlen(text)) == 0, "write it when there is none");
    CHECK(exists_named(path), "the file is on disk");
    CHECK(getenv("FREETDSCONF") && !strcmp(getenv("FREETDSCONF"), path),
          "the driver is pointed at it");
    CHECK(sqlo_tds_conf_prepare(path, text, (int)strlen(text)) == 0, "again is not an error");
    /* "Only written when it differs" cannot be checked by reading the file back -
       the bytes match either way. A read-only file separates the cases: identical
       words must answer 0 (nothing attempted), different words -1 (a write
       attempted and refused). One answer each way, and the second also proves the
       write path is real rather than always skipped. */
    chmod(path, 0444);
    CHECK(sqlo_tds_conf_prepare(path, text, (int)strlen(text)) == 0,
          "identical words are not rewritten, even when the file cannot be written");
    CHECK(sqlo_tds_conf_prepare(path, text2, (int)strlen(text2)) == -1,
          "different words do try to write, and say so when they cannot");
    chmod(path, 0644);
    CHECK(sqlo_tds_conf_prepare(path, text2, (int)strlen(text2)) == 0, "different words are written");
    char buf[256]; int used = 0;
    CHECK(dat_file_read(path, buf, sizeof buf, &used) == 0 && used == (int)strlen(text2)
          && !memcmp(buf, text2, (size_t)used), "the file says the new words");

    /* Theirs, not ours: a file that exists but is not the one we were pointed at must
       survive, because someone who maintains a freetds.conf knows their network. */
    remove_named(path);
    UNSETCONF();
    SETCONF("/somewhere/else/freetds.conf");
    CHECK(sqlo_tds_conf_prepare(path, text, (int)strlen(text)) == 1, "a set FREETDSCONF is reported, not fixed");
    CHECK(!exists_named(path), "and no file was written behind it");
    CHECK(!strcmp(getenv("FREETDSCONF"), "/somewhere/else/freetds.conf"), "the variable still says theirs");
    CHECK(sqlo_tds_conf_prepare(0, text, (int)strlen(text)) == -1, "no path is refused");
    CHECK(sqlo_tds_conf_prepare(path, text, 0) == -1, "no words are refused");
    UNSETCONF();
    if (had) SETCONF(saveBuf);
    remove_named(path);
}

int main(void) {
    test_convert();
    test_paths();
    test_path_same();
    test_file();
    test_long();
    test_argv();
    test_sprite_sheet_choice();
    test_tds_conf();
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
