/* SQLon - tests for the connection list: what goes into the file, what comes
   back out of it, and what never goes in.
 *
   A screenshot cannot show the file on disk a week later, on another machine,
   with one line longer than a buffer: a saved connection that comes back as a
   different connection, an entry that silently falls off the end, and - the one
   worth the most - a password that outlives the session that typed it. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>              /* rmdir: the scratch folder the disk test makes */
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

#define SQLO_HOST_IMPL
#include "dat_conn.h"

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* The clock the data layer's query timings call (ng_now_ms, declared in
   ng_config.h). The app provides it from src/host.h; a suite that links the
   whole data TU brings its own copy - the arrangement test_db.c uses. */
double ng_now_ms(void) {
#ifdef _WIN32
    static LARGE_INTEGER freq;
    static int inited = 0;
    LARGE_INTEGER t;
    if (!inited) { QueryPerformanceFrequency(&freq); inited = 1; }
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
#endif
}

static dat_connrec rec_sqlite(const char* file) {
    dat_connrec r;
    memset(&r, 0, sizeof r);
    r.type = DAT_CONNT_SQLITE;
    snprintf(r.file, sizeof r.file, "%s", file);
    return r;
}
static dat_connrec rec_server(const char* server, const char* db, const char* user, int auth) {
    dat_connrec r;
    memset(&r, 0, sizeof r);
    r.type = DAT_CONNT_TSQL;
    r.auth = auth;
    snprintf(r.server, sizeof r.server, "%s", server);
    snprintf(r.database, sizeof r.database, "%s", db);
    snprintf(r.user, sizeof r.user, "%s", user);
    return r;
}

/* ------------------------------------------------------------------ label -- */
static void test_label(void) {
    char lab[NG_LABEL_MAX];

    dat_connrec a = rec_server("tcp:lab01,1433", "SQLon demo", "sa", DAT_CONNA_SQL);
    dat_conn_label(&a, lab, sizeof lab);
    CHECK(!strcmp(lab, "tcp:lab01,1433 \xc2\xb7 SQLon demo"), "server and database: '%s'", lab);

    dat_connrec b = rec_server("lab01", "", "", DAT_CONNA_WIN);
    dat_conn_label(&b, lab, sizeof lab);
    CHECK(!strcmp(lab, "lab01"), "server with no database named: '%s'", lab);

    dat_connrec c = rec_server("localhost\\SQLEXPRESS", "master", "sa", DAT_CONNA_SQL);
    dat_conn_label(&c, lab, sizeof lab);
    CHECK(!strcmp(lab, "localhost\\SQLEXPRESS \xc2\xb7 master"), "an instance name survives: '%s'", lab);

    /* a file is called by its path: there is no other name for it */
    dat_connrec d = rec_sqlite("/home/ab/orders.db");
    dat_conn_label(&d, lab, sizeof lab);
    CHECK(!strcmp(lab, "/home/ab/orders.db"), "a file: '%s'", lab);
}

/* ------------------------------------------------------------- the same one -- */
static void test_same(void) {
    dat_connrec a = rec_server("lab01", "demo", "sa", DAT_CONNA_SQL);
    dat_connrec b = rec_server("lab01", "demo", "readonly", DAT_CONNA_SQL);
    dat_connrec c = rec_server("lab01", "other", "sa", DAT_CONNA_SQL);
    dat_connrec d = rec_server("lab02", "demo", "sa", DAT_CONNA_SQL);
    CHECK(dat_conn_same(&a, &b), "the login is not part of the address");
    CHECK(!dat_conn_same(&a, &c), "another database on it is another connection");
    CHECK(!dat_conn_same(&a, &d), "another server is another connection");

    dat_connrec e = rec_sqlite("/x/orders.db");
    dat_connrec f = rec_sqlite("/x/orders.db");
    dat_connrec g = rec_sqlite("/y/orders.db");
    CHECK(dat_conn_same(&e, &f), "the same file");
    CHECK(!dat_conn_same(&e, &g), "the same name in another folder");
    CHECK(!dat_conn_same(&e, &a), "a file and a server are not the same kind of thing");
}

/* --------------------------------------------------------------- remember -- */
static void test_remember(void) {
    dat_connl l;
    memset(&l, 0, sizeof l);

    int dropped = 0;
    dat_conn_remember(&l, rec_sqlite("/one.db"), &dropped);
    dat_conn_remember(&l, rec_sqlite("/two.db"), &dropped);
    dat_conn_remember(&l, rec_sqlite("/three.db"), &dropped);
    CHECK(l.n == 3 && !strcmp(l.r[0].file, "/three.db"), "newest first");
    CHECK(dropped == 0, "nothing fell off a list of three");

    /* used again: the row moves, it does not multiply */
    dat_conn_remember(&l, rec_sqlite("/one.db"), &dropped);
    CHECK(l.n == 3, "reusing a connection does not add a row (n=%d)", l.n);
    CHECK(!strcmp(l.r[0].file, "/one.db"), "the row that moved is the one used");
    CHECK(!strcmp(l.r[1].file, "/three.db") && !strcmp(l.r[2].file, "/two.db"),
          "the rest keeps its order");

    /* the same server and database, reached with another login, is one row */
    dat_connrec m1 = rec_server("lab01", "demo", "sa", DAT_CONNA_SQL);
    dat_connrec m2 = rec_server("lab01", "demo", "other", DAT_CONNA_WIN);
    dat_conn_remember(&l, m1, &dropped);
    dat_conn_remember(&l, m2, &dropped);
    CHECK(l.n == 4, "one row for one address (n=%d)", l.n);

    /* the cap: the oldest goes, and the caller is told, because a connection that
       disappeared from the file is something the person should be able to learn */
    memset(&l, 0, sizeof l);
    for (int i = 0; i < NG_CONN_MAX; i++) {
        char name[64];
        snprintf(name, sizeof name, "/db%02d.db", i);
        dat_conn_remember(&l, rec_sqlite(name), &dropped);
    }
    CHECK(l.n == NG_CONN_MAX, "the list holds %d", NG_CONN_MAX);
    CHECK(dropped == 0, "filling the list drops nothing");
    dat_conn_remember(&l, rec_sqlite("/new.db"), &dropped);
    CHECK(l.n == NG_CONN_MAX, "one more still holds %d (n=%d)", NG_CONN_MAX, l.n);
    CHECK(dropped == 1, "the oldest is reported as gone");
    CHECK(!strcmp(l.r[0].file, "/new.db"), "the new one is first");
    CHECK(strcmp(l.r[NG_CONN_MAX - 1].file, "/db00.db") != 0, "the oldest is not in the list");

    /* and forget */
    dat_conn_forget(&l, 0);
    CHECK(l.n == NG_CONN_MAX - 1 && strcmp(l.r[0].file, "/new.db") != 0, "forgetting a row shifts the rest up");
    dat_conn_forget(&l, 99);        /* out of range: nothing moves, nothing crashes */
    dat_conn_forget(&l, -1);
    CHECK(l.n == NG_CONN_MAX - 1, "a row that is not there cannot be removed");
}

/* ------------------------------------------------------------------- text -- */
static void test_text(void) {
    dat_connl l, back;
    char text[NG_CONN_FILE_MAX], why[NG_MSG_MAX];
    memset(&l, 0, sizeof l);

    int dropped = 0;
    /* widest thing each field can be asked to hold: a path with a space and
       non-ASCII in it, an instance name with a backslash, a database with a space */
    dat_connrec w1 = rec_server("localhost\\SQLEXPRESS,1433", "SQLon demo", "sa", DAT_CONNA_WIN);
    dat_connrec w2 = rec_sqlite("/home/ab/\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.db");
    dat_connrec w3 = rec_server("tcp:lab01,1433", "", "", DAT_CONNA_SQL);
    dat_conn_remember(&l, w1, &dropped);
    dat_conn_remember(&l, w2, &dropped);
    dat_conn_remember(&l, w3, &dropped);

    int n = dat_conn_serialize(&l, text, (int)sizeof text);
    CHECK(n > 0, "the list serializes (%d bytes)", n);
    CHECK(!dat_conn_parse(text, &back, why, sizeof why), "and parses back: %s", why);
    CHECK(back.n == 3, "three records come back (n=%d)", back.n);
    CHECK(back.r[0].type == DAT_CONNT_TSQL && !strcmp(back.r[0].server, "tcp:lab01,1433"),
          "the newest is first, with its address");
    CHECK(back.r[0].auth == DAT_CONNA_SQL, "authentication round trips");
    CHECK(back.r[1].type == DAT_CONNT_SQLITE &&
          !strcmp(back.r[1].file, "/home/ab/\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.db"),
          "a path with anything outside ASCII in it round trips");
    CHECK(back.r[2].type == DAT_CONNT_TSQL && !strcmp(back.r[2].database, "SQLon demo"),
          "a database with a space in it round trips");
    CHECK(!strcmp(back.r[2].user, "sa"), "the login round trips");
    CHECK(back.r[2].auth == DAT_CONNA_WIN, "Windows authentication round trips");

    /* The claim the whole file is built on. The header says the word - a file
       that does not explain itself invites someone to add the missing key - so
       what is checked is that no key is ever written with that name. */
    CHECK(strstr(text, "password=") == NULL, "no key named password is ever written");
    CHECK(strstr(text, "pwd=") == NULL, "nor an abbreviation of one");
    l.r[0] = rec_server("lab01", "demo", "sa", DAT_CONNA_SQL);
    n = dat_conn_serialize(&l, text, (int)sizeof text);
    CHECK(n > 0 && strstr(text, "hunter2") == NULL, "a login is written; a password never is");

    /* a file that is longer than this program reads keeps what fits and says so */
    char tiny[128];
    CHECK(dat_conn_serialize(&l, tiny, (int)sizeof tiny) == -1,
          "a buffer too small is refused rather than truncated");

    /* CRLF, comments, blank lines, and a key this version has never heard of */
    const char* hand =
        "# my connections, edited by hand\r\n"
        "\r\n"
        "[connection]\r\n"
        "type=sqlserver\r\n"
        "server=server04\r\n"
        "database=Wide World Importers\r\n"
        "engine=5.7\r\n"          /* not this program's key: ignored, entry kept */
        "\r\n"
        "[connection]\r\n"
        "file= /both/kinds.db \r\n"
        "type=sqlite\r\n";
    CHECK(dat_conn_parse(hand, &back, why, sizeof why) == 0, "a hand-edited file reads: %s", why);
    CHECK(back.n == 2, "both entries are there (n=%d)", back.n);
    CHECK(!strcmp(back.r[0].database, "Wide World Importers"), "a value keeps its spaces");
    CHECK(back.r[1].type == DAT_CONNT_SQLITE && !strcmp(back.r[1].file, "/both/kinds.db"),
          "a value is trimmed: '%s'", back.r[1].file);

    /* no type= at all: a server= can only mean a server */
    CHECK(dat_conn_parse("[connection]\nserver=h1\ndatabase=d1\n", &back, why, sizeof why) == 0,
          "a record with no type reads");
    CHECK(back.n == 1 && back.r[0].type == DAT_CONNT_TSQL, "the kind is inferred from the fields");

    /* an entry that names nothing is not an entry */
    CHECK(dat_conn_parse("[connection]\ntype=sqlite\n", &back, why, sizeof why) == 0, "an empty record parses");
    CHECK(back.n == 0, "and is dropped: a row that opens nothing is not a connection");
    CHECK(dat_conn_parse("[connection]\ntype=sqlserver\nuser=sa\n", &back, why, sizeof why) == 0, "so is a login with no server");
    CHECK(back.n == 0, "dropped too");
}

/* -------------------------------------------------------------- what it says -- */
static void test_refusals(void) {
    dat_connl back;
    char why[NG_MSG_MAX];

    /* a value too long for its buffer: that record goes, the rest stays */
    char big[600];
    memset(big, 'x', sizeof big - 1);
    big[sizeof big - 1] = 0;
    char text[2048];
    snprintf(text, sizeof text,
             "[connection]\ntype=sqlite\nfile=%s\n[connection]\ntype=sqlite\nfile=/good.db\n", big);
    int rc = dat_conn_parse(text, &back, why, sizeof why);
    CHECK(rc == -1, "a value too long is reported");
    CHECK(back.n == 1, "and the rest of the file is still read (n=%d)", back.n);
    CHECK(!strcmp(back.r[0].file, "/good.db"), "the entry that fits is the one that stays");
    CHECK(why[0] != 0, "with a reason: %s", why);

    /* someone typed a password into the file */
    rc = dat_conn_parse("[connection]\ntype=sqlserver\nserver=s\npassword=hunter2\n", &back, why, sizeof why);
    CHECK(rc == -1, "a password in the file is not silently accepted");
    CHECK(back.n == 1, "the connection is still usable (n=%d)", back.n);
    CHECK(back.r[0].user[0] == 0, "and the secret is not read into any field");
    CHECK(strstr(why, "password") != NULL, "the reason says what was refused: %s", why);

    /* a line that is not a key=value pair */
    rc = dat_conn_parse("[connection]\nserver=s\nnonsense here\n", &back, why, sizeof why);
    CHECK(rc == -1 && back.n == 1, "a stray line is skipped, the entry kept");
    CHECK(why[0] != 0, "and named: %s", why);

    /* more records in the file than the list holds */
    char many[NG_CONN_FILE_MAX];
    int n = 0;
    for (int i = 0; i < NG_CONN_MAX + 4; i++)
        n += snprintf(many + n, sizeof(many) - (size_t)n, "[connection]\ntype=sqlite\nfile=/d%02d.db\n", i);
    rc = dat_conn_parse(many, &back, why, sizeof why);
    CHECK(rc == -1, "more than %d records is reported", NG_CONN_MAX);
    CHECK(back.n == NG_CONN_MAX, "and the first %d are kept (n=%d)", NG_CONN_MAX, back.n);
    CHECK(why[0] != 0, "with a reason: %s", why);
}

/* ----------------------------------------------------------------- on disk -- */
static void test_disk(void) {
    dat_connl l, back;
    char text[NG_CONN_FILE_MAX], why[NG_MSG_MAX];
    memset(&l, 0, sizeof l);
    int dropped = 0;
    dat_connrec s1 = rec_server("lab01", "demo", "sa", DAT_CONNA_SQL);
    dat_connrec s2 = rec_sqlite("./orders.db");
    dat_conn_remember(&l, s1, &dropped);
    dat_conn_remember(&l, s2, &dropped);

    /* the folder does not exist before the first save: a connection file that
       needs someone to create its folder is a connection file that never appears */
    const char* path = "test_conn_scratch/connections.ini";
    rmdir("test_conn_scratch");
    CHECK(dat_conn_load(path, &back, text, (int)sizeof text, why, sizeof why) == 2,
          "no file yet is not an error");
    CHECK(back.n == 0, "and the list is empty");

    CHECK(dat_conn_save(path, &l, text, (int)sizeof text, why, sizeof why) == 0,
          "the first save creates the folder and the file: %s", why);
    CHECK(dat_conn_load(path, &back, text, (int)sizeof text, why, sizeof why) == 0,
          "and reads back: %s", why);
    CHECK(back.n == 2 && back.r[0].type == DAT_CONNT_SQLITE, "in the order it was written");

    /* a refusal leaves the old file alone: the caller still has its list, and so
       does the disk */
    char tiny[16];
    CHECK(dat_conn_save(path, &l, tiny, (int)sizeof tiny, why, sizeof why) == -1,
          "a buffer too small refuses the write");
    CHECK(dat_conn_load(path, &back, text, (int)sizeof text, why, sizeof why) == 0 && back.n == 2,
          "and the file that was there is still there");

    /* the config folder, with the override that keeps a test out of a home directory */
    char dir[NG_PATH_MAX], file[NG_PATH_MAX];
    setenv("SQLO_CONFIG_DIR", "test_conn_scratch", 1);
    CHECK(dat_config_dir(dir, sizeof dir) == 0 && !strcmp(dir, "test_conn_scratch"),
          "SQLO_CONFIG_DIR decides the folder: '%s'", dir);
    CHECK(dat_config_file(file, sizeof file, "connections.ini") == 0 &&
          !strcmp(file, "test_conn_scratch/connections.ini"),
          "and the file inside it: '%s'", file);
    CHECK(dat_config_file(file, 12, "connections.ini") == -1,
          "a folder name that does not fit is refused, not cut");
    unsetenv("SQLO_CONFIG_DIR");
    /* without the override the platform's convention decides, and it must not be empty */
    CHECK(dat_config_dir(dir, sizeof dir) == 0 && dir[0], "a default folder is found: '%s'", dir);

    /* the whole trip through the real folder the app uses */
    setenv("SQLO_CONFIG_DIR", "test_conn_scratch", 1);
    dat_config_file(file, sizeof file, "connections.ini");
    CHECK(dat_conn_save(file, &l, text, (int)sizeof text, why, sizeof why) == 0,
          "saving to the config folder: %s", why);
    CHECK(dat_conn_load(file, &back, text, (int)sizeof text, why, sizeof why) == 0 && back.n == 2,
          "and loading it back");
    unsetenv("SQLO_CONFIG_DIR");

    remove(path);
    rmdir("test_conn_scratch");
}

/* ------------------------------------------------------------ port, encrypt -- */
/* A record built here holds what the code that builds one in the program holds: a
   level named, not a memset. That distinction is the first of these tests, not an
   afterthought - see the check on a record nobody gave a level to. */
static dat_connrec rec_level(dat_connrec r, int port, int enc) {
    r.port = port; r.encrypt = enc; return r;
}

static void test_port_enc(void) {
    dat_connl l, back;
    char text[NG_CONN_FILE_MAX], why[NG_MSG_MAX];

    /* A port that is not the default is written and read back as a number; the wire
       half of that is asserted against live servers. Keys are looked for at the
       start of a line: the file's prose header names both keys, and a search that
       ignores that reports a key present in a file that has none. */
    memset(&l, 0, sizeof l); memset(&back, 0, sizeof back);
    dat_connrec p1 = rec_level(rec_server("lab01", "demo", "sa", DAT_CONNA_SQL), 1433, NG_ENC_REQUIRE);
    dat_conn_remember(&l, p1, 0);
    int n = dat_conn_serialize(&l, text, (int)sizeof text);
    CHECK(n > 0 && strstr(text, "\nport=1433\n") != NULL, "a port is written: %s", text);
    CHECK(!dat_conn_parse(text, &back, why, sizeof why), "and parses back: %s", why);
    CHECK(back.n == 1 && back.r[0].port == 1433, "and comes back as the same port");
    CHECK(back.r[0].encrypt == NG_ENC_REQUIRE, "and the level beside it is the same level");

    /* The default port is not written. A file in which every entry says port=1433 is a
       file in which the entry that means something else stops standing out. */
    memset(&l, 0, sizeof l); memset(&back, 0, sizeof back);
    dat_connrec p2 = rec_level(rec_server("lab02", "", "", DAT_CONNA_WIN), 0, NG_ENC_REQUEST);
    dat_conn_remember(&l, p2, 0);
    n = dat_conn_serialize(&l, text, (int)sizeof text);
    CHECK(n > 0 && strstr(text, "\nport=") == NULL, "no port line for the default: %s", text);
    CHECK(!dat_conn_parse(text, &back, why, sizeof why) && back.r[0].port == 0,
          "and no line means the default: %s", why);

    /* The two levels that are not the default round trip by the name FreeTDS is
       handed. `request` itself is the third of the three and is tested below, because
       it is the one that is never written. */
    static const struct { const char* word; int want; } lv[] = {
        { "off", NG_ENC_OFF }, { "require", NG_ENC_REQUIRE },
    };
    for (int i = 0; i < 2; i++) {
        memset(&l, 0, sizeof l); memset(&back, 0, sizeof back);
        dat_connrec r = rec_level(rec_server("lab03", "", "", DAT_CONNA_SQL), 0, lv[i].want);
        dat_conn_remember(&l, r, 0);
        n = dat_conn_serialize(&l, text, (int)sizeof text);
        char want[32]; snprintf(want, sizeof want, "\nencrypt=%s\n", lv[i].word);
        CHECK(n > 0 && strstr(text, want) != NULL, "%s is written by that name", lv[i].word);
        CHECK(!dat_conn_parse(text, &back, why, sizeof why) && back.n == 1
              && back.r[0].encrypt == lv[i].want, "%s reads back: %s", lv[i].word, why);
    }

    /* request is not written, because it is what the library uses when nothing is
       said - and a file written before encryption was a field says nothing at all.
       Reading that absence as `off` would quietly downgrade every connection saved
       before this key existed, the one mistake a format change can make on its own. */
    memset(&l, 0, sizeof l); memset(&back, 0, sizeof back);
    dat_connrec r0 = rec_level(rec_server("lab04", "", "", DAT_CONNA_SQL), 0, NG_ENC_REQUEST);
    dat_conn_remember(&l, r0, 0);
    n = dat_conn_serialize(&l, text, (int)sizeof text);
    CHECK(n > 0 && strstr(text, "\nencrypt=") == NULL, "the default level is not written: %s", text);
    CHECK(!dat_conn_parse(text, &back, why, sizeof why)
          && back.r[0].encrypt == NG_ENC_REQUEST,
          "a file with no encrypt line means the default, not off: %s", why);

    /* The same answer from a file this program did not write: hand-typed, key by key,
       with nothing said about encryption. */
    memset(&back, 0, sizeof back);
    CHECK(!dat_conn_parse("[connection]\ntype=sqlserver\nserver=h\nauth=sql\n",
                           &back, why, sizeof why)
          && back.n == 1 && back.r[0].encrypt == NG_ENC_REQUEST,
          "a hand-written entry with no encryption line: %s", why);

    /* A Windows-auth entry that also names a user. The record keeps what the file
       says - a hand-edited file is read the way it was written, not corrected -
       and the mode is what decides the login: dat_db_open hands dblib the
       network-auth flag for auth=windows, which empties the account after
       freetds.conf has been read, so a stray user= line cannot quietly turn the
       entry into a SQL Server login. */
    memset(&back, 0, sizeof back);
    CHECK(!dat_conn_parse("[connection]\ntype=sqlserver\nserver=h\nauth=windows\nuser=sa\n",
                           &back, why, sizeof why)
          && back.n == 1 && back.r[0].auth == DAT_CONNA_WIN
          && !strcmp(back.r[0].user, "sa"),
          "auth=windows beside a user= line keeps both as written: %s", why);

    /* Refused, not corrected. Each of these names an entry someone wrote by hand;
       guessing a level or a port for them connects somewhere they did not type. */
    static const struct { const char* text; const char* what; } bad[] = {
        { "[connection]\ntype=sqlserver\nserver=h\nport=143a\n", "a port that is not a number" },
        { "[connection]\ntype=sqlserver\nserver=h\nport=65536\n", "a port past the end of the range" },
        { "[connection]\ntype=sqlserver\nserver=h\nport=-1\n", "a negative port" },
        { "[connection]\ntype=sqlserver\nserver=h\nport=\n", "a port with nothing after the sign" },
        { "[connection]\ntype=sqlserver\nserver=h\nencrypt=strict\n", "a level this program will not ask for" },
        { "[connection]\ntype=sqlserver\nserver=h\nencrypt=yes\n", "a level that is not a level" },
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        memset(&back, 0, sizeof back); why[0] = 0;
        int rc = dat_conn_parse(bad[i].text, &back, why, sizeof why);
        CHECK(rc == -1, "%s is refused", bad[i].what);
        CHECK(back.n == 0, "%s drops the entry rather than connecting elsewhere", bad[i].what);
        CHECK(why[0] != 0, "%s is said out loud", bad[i].what);
    }

    /* One host, two ports: two servers. A list that folded them together would let a
       tab opened on one be pointed at the other. */
    dat_connrec x = rec_server("lab05", "demo", "sa", DAT_CONNA_SQL); x.port = 1433;
    dat_connrec y = rec_server("lab05", "demo", "sa", DAT_CONNA_SQL); y.port = 1444;
    dat_connrec z = rec_server("lab05", "demo", "sa", DAT_CONNA_SQL); z.port = 1433;
    CHECK(!dat_conn_same(&x, &y), "one host on two ports is not one connection");
    CHECK(dat_conn_same(&x, &z), "and the same host and port is");
    /* The level is not part of the address: it says how the trip is made. */
    dat_connrec e = rec_server("lab05", "demo", "sa", DAT_CONNA_SQL);
    e.port = 1433; e.encrypt = NG_ENC_REQUIRE;
    CHECK(dat_conn_same(&x, &e), "the encryption level is not part of the address");
}

int main(void) {
    test_port_enc();
    test_label();
    test_same();
    test_remember();
    test_text();
    test_refusals();
    test_disk();
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
